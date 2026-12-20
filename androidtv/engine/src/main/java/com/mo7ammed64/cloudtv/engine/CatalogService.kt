package com.mo7ammed64.cloudtv.engine

import android.content.Context
import com.lagradost.cloudstream3.APIHolder
import com.lagradost.cloudstream3.MainAPI
import com.lagradost.cloudstream3.MainPageData
import com.lagradost.cloudstream3.MainPageRequest
import com.lagradost.cloudstream3.SearchResponse
import com.lagradost.cloudstream3.plugins.PluginManager
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.Deferred
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.SupervisorJob
import kotlinx.coroutines.async
import kotlinx.coroutines.awaitAll
import kotlinx.coroutines.coroutineScope
import kotlinx.coroutines.launch
import kotlinx.coroutines.sync.Semaphore
import kotlinx.coroutines.sync.withPermit
import kotlinx.coroutines.withTimeoutOrNull
import org.json.JSONObject
import java.util.Collections

/**
 * The catalog rows: the aggregate list (every provider's first home page) or
 * one provider's. skip is a direct offset into the list.
 */
internal object CatalogService {
    private const val CACHE_MS = 10 * 60 * 1000L
    private const val PAGE = 60
    private const val SEARCH_LIMIT = 20
    private const val SEARCH_PROVIDER_MS = 8000L
    private const val SEARCH_TOTAL_MS = 10_000L

    data class Result(val items: List<JSONObject>, val answered: Boolean)

    private data class Entry(val rev: Int, val at: Long, val items: List<SearchResponse>)

    private val cache = HashMap<String, Entry>()
    private val semaphore = Semaphore(4)
    private val searchScope = CoroutineScope(SupervisorJob() + Dispatchers.IO)
    /* One fan-out per query: the movie and series search catalogs are asked together. */
    private val searches = HashMap<String, Deferred<List<Answer>>>()

    suspend fun catalog(context: Context, store: IdStore, spec: HomeCatalogs.Spec, search: String?, skip: Int): Result {
        if (spec.search) {
            val query = search ?: return Result(emptyList(), true)
            return searchAll(context, store, spec.type, query)
        }
        val fetched = cachedOrBuild(spec) ?: return Result(emptyList(), false)
        val all = dedupe(fetched, spec.type)
        val from = skip.coerceAtLeast(0)
        if (from >= all.size) return Result(emptyList(), true)
        val end = minOf(from + PAGE, all.size)
        return Result(all.subList(from, end).map { toMeta(store, spec.type, it) }, true)
    }

    private suspend fun cachedOrBuild(spec: HomeCatalogs.Spec): List<SearchResponse>? {
        /* A provider's home page is fetched once for both of its type rows. */
        val key = if (spec.sourcePlugin == null) {
            "aggregate:${spec.type}"
        } else {
            "provider:${spec.sourcePlugin}:${spec.apiName}"
        }
        val rev = PluginManager.revision.value
        synchronized(cache) {
            cache[key]?.takeIf { it.rev == rev && System.currentTimeMillis() - it.at < CACHE_MS }
                ?.let { return it.items }
        }
        val built = (if (spec.sourcePlugin == null) buildAggregate(spec.type) else buildProvider(spec))
            ?: return null
        synchronized(cache) {
            cache[key] = Entry(rev, System.currentTimeMillis(), built)
        }
        return built
    }

    private suspend fun buildAggregate(type: String): List<SearchResponse>? = coroutineScope {
        val providers = APIHolder.allProviders.withLock { APIHolder.allProviders.toList() }
            .filter { it.hasMainPage && (type != "tv" || it.supportedTypes.any { t -> Util.typeOf(t) == "tv" }) }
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
        dedupe(answers.flatMap { it.second }, type)
    }

    private suspend fun buildProvider(spec: HomeCatalogs.Spec): List<SearchResponse>? = coroutineScope {
        val api = APIHolder.allProviders.withLock { APIHolder.allProviders.toList() }
            .firstOrNull {
                it.hasMainPage && it.sourcePlugin == spec.sourcePlugin && it.name == spec.apiName
            } ?: return@coroutineScope null

        val response = semaphore.withPermit {
            try {
                val page = api.mainPage.firstOrNull() ?: MainPageData("", "", false)
                withTimeoutOrNull(8000) {
                    api.getMainPage(1, MainPageRequest(page.name, page.data, page.horizontalImages))
                }
            } catch (_: Throwable) {
                null
            }
        } ?: return@coroutineScope null
        response.items.flatMap { it.list }
    }

    private fun dedupe(items: List<SearchResponse>, type: String): List<SearchResponse> {
        val seen = HashSet<String>()
        return items
            .filter { if (type == "tv") it.type == null || Util.typeOf(it.type) == "tv" else Util.typeOf(it.type) == type }
            .filter { seen.add(Util.dedupeKey(it.name, Util.yearOf(it))) }
    }

    private data class Answer(val api: MainAPI, val answered: Boolean, val items: List<SearchResponse>)

    private suspend fun searchAll(context: Context, store: IdStore, type: String, query: String): Result {
        val names = PluginManager.getInstalled(context).associate { it.filePath to it.name }
        val job = synchronized(searches) {
            searches.getOrPut(query) { searchScope.async { runSearch(query) } }
        }
        val answers = withTimeoutOrNull(SEARCH_TOTAL_MS + 1000) { job.await() } ?: emptyList()
        synchronized(searches) { if (searches[query] === job) searches.remove(query) }

        val seen = HashSet<String>()
        val items = answers.flatMap { answer -> answer.items.map { answer.api to it } }
            .filter { Util.typeOf(it.second.type) == type }
            .filter { seen.add(Util.dedupeKey(it.second.name, Util.yearOf(it.second))) }
            .take(SEARCH_LIMIT)
            .map { (api, item) -> toMeta(store, type, item, names[api.sourcePlugin] ?: api.name) }
        return Result(items, answers.any { it.answered })
    }

    /* Every extension is asked at once and the caller gets what answered by the deadline: search must not
       queue behind Home rows (the shared semaphore) or wait on the slowest extension. */
    private suspend fun runSearch(query: String): List<Answer> {
        val providers = APIHolder.allProviders.withLock { APIHolder.allProviders.toList() }
        val answers = Collections.synchronizedList(ArrayList<Answer>())
        val jobs = providers.map { api ->
            searchScope.launch {
                val items = try {
                    withTimeoutOrNull(SEARCH_PROVIDER_MS) { api.search(query, 1)?.items }
                } catch (_: Throwable) {
                    null
                }
                answers.add(Answer(api, items != null, items ?: emptyList()))
            }
        }
        withTimeoutOrNull(SEARCH_TOTAL_MS) { jobs.forEach { it.join() } }
        jobs.forEach { it.cancel() }
        return synchronized(answers) { answers.toList() }
    }

    private fun toMeta(store: IdStore, type: String, item: SearchResponse, source: String? = null): JSONObject {
        val id = store.ensureTitle(item.apiName, type, item.url, item.name)
        val json = JSONObject()
            .put("id", id)
            .put("type", type)
            .put("name", Util.cut(item.name, 256))
            .put("apiName", Util.cut(item.apiName, 96))
            .put("url", Util.cut(item.url, 1024))
        source?.takeIf { it.isNotBlank() }?.let { json.put("source", Util.cut(it, 64)) }
        item.posterUrl?.takeIf { it.isNotBlank() }?.let { json.put("poster", Util.cut(it, 512)) }
        Util.yearOf(item)?.let { json.put("releaseInfo", it.toString()) }
        return json
    }
}
