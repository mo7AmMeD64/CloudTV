package com.mo7ammed64.cloudtv.engine

import com.lagradost.cloudstream3.APIHolder
import com.lagradost.cloudstream3.MainPageData
import com.lagradost.cloudstream3.MainPageRequest
import com.lagradost.cloudstream3.SearchResponse
import com.lagradost.cloudstream3.plugins.PluginManager
import kotlinx.coroutines.async
import kotlinx.coroutines.awaitAll
import kotlinx.coroutines.coroutineScope
import kotlinx.coroutines.sync.Semaphore
import kotlinx.coroutines.sync.withPermit
import kotlinx.coroutines.withTimeoutOrNull
import org.json.JSONObject

/**
 * One aggregated list per type: every provider's first home page, provider
 * order then position. skip is a direct offset into that list.
 */
internal object CatalogService {
    private const val CACHE_MS = 10 * 60 * 1000L
    private const val PAGE = 60
    private const val SEARCH_LIMIT = 20

    data class Result(val items: List<JSONObject>, val answered: Boolean)

    private data class Entry(val rev: Int, val at: Long, val items: List<SearchResponse>)

    private val cache = HashMap<String, Entry>()
    private val semaphore = Semaphore(4)

    suspend fun catalog(store: IdStore, type: String, search: String?, skip: Int): Result {
        if (search != null) return searchAll(store, type, search)
        val all = cachedOrBuild(type) ?: return Result(emptyList(), false)
        val from = skip.coerceAtLeast(0)
        if (from >= all.size) return Result(emptyList(), true)
        val end = minOf(from + PAGE, all.size)
        return Result(all.subList(from, end).map { toMeta(store, type, it) }, true)
    }

    private suspend fun cachedOrBuild(type: String): List<SearchResponse>? {
        val rev = PluginManager.revision.value
        synchronized(cache) {
            cache[type]?.takeIf { it.rev == rev && System.currentTimeMillis() - it.at < CACHE_MS }
                ?.let { return it.items }
        }
        val built = build(type) ?: return null
        synchronized(cache) {
            cache[type] = Entry(rev, System.currentTimeMillis(), built)
        }
        return built
    }

    private suspend fun build(type: String): List<SearchResponse>? = coroutineScope {
        val providers = APIHolder.allProviders.withLock { APIHolder.allProviders.toList() }
            .filter { it.hasMainPage }
        if (providers.isEmpty()) return@coroutineScope null

        val answers = providers.map { api ->
            async {
                semaphore.withPermit {
                    try {
                        val page = api.mainPage.firstOrNull() ?: MainPageData("", "", false)
                        val response = withTimeoutOrNull(8000) {
                            api.getMainPage(1, MainPageRequest(page.name, page.data, page.horizontalImages))
                        }
                        if (response == null) false to emptyList()
                        else true to response.items.flatMap { it.list }
                    } catch (_: Throwable) {
                        false to emptyList()
                    }
                }
            }
        }.awaitAll()

        if (answers.none { it.first }) return@coroutineScope null
        val seen = HashSet<String>()
        answers.flatMap { it.second }
            .filter { Util.typeOf(it.type) == type }
            .filter { seen.add(Util.dedupeKey(it.name, Util.yearOf(it))) }
    }

    private suspend fun searchAll(store: IdStore, type: String, query: String): Result = coroutineScope {
        val providers = APIHolder.allProviders.withLock { APIHolder.allProviders.toList() }
        val answers = providers.map { api ->
            async {
                semaphore.withPermit {
                    try {
                        val items = withTimeoutOrNull(8000) { api.search(query, 1)?.items }
                        if (items == null) false to emptyList() else true to items
                    } catch (_: Throwable) {
                        false to emptyList()
                    }
                }
            }
        }.awaitAll()

        val seen = HashSet<String>()
        val items = answers.flatMap { it.second }
            .filter { Util.typeOf(it.type) == type }
            .filter { seen.add(Util.dedupeKey(it.name, Util.yearOf(it))) }
            .take(SEARCH_LIMIT)
            .map { toMeta(store, type, it) }
        Result(items, answers.any { it.first })
    }

    private fun toMeta(store: IdStore, type: String, item: SearchResponse): JSONObject {
        val id = store.ensureTitle(item.apiName, type, item.url, item.name)
        val json = JSONObject()
            .put("id", id)
            .put("type", type)
            .put("name", Util.cut(item.name, 256))
        item.posterUrl?.takeIf { it.isNotBlank() }?.let { json.put("poster", Util.cut(it, 512)) }
        Util.yearOf(item)?.let { json.put("releaseInfo", it.toString()) }
        return json
    }
}
