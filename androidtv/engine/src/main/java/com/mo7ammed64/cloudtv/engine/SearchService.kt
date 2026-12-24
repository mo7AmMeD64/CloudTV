package com.mo7ammed64.cloudtv.engine

import android.util.Log
import com.lagradost.cloudstream3.APIHolder
import com.lagradost.cloudstream3.AnimeSearchResponse
import com.lagradost.cloudstream3.LiveSearchResponse
import com.lagradost.cloudstream3.MainAPI
import com.lagradost.cloudstream3.MovieSearchResponse
import com.lagradost.cloudstream3.SearchResponse
import com.lagradost.cloudstream3.TorrentSearchResponse
import com.lagradost.cloudstream3.TvSeriesSearchResponse
import kotlinx.coroutines.CancellationException
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.TimeoutCancellationException
import kotlinx.coroutines.sync.Semaphore
import kotlinx.coroutines.sync.withPermit
import kotlinx.coroutines.withContext
import kotlinx.coroutines.withTimeout
import org.json.JSONObject

/**
 * Per-provider search, with the same semantics as the phone app's Engine:
 * every loaded provider is an independent source, each has its own page
 * counter and hasNext, and results are never merged or deduped across
 * providers. Failed/timed-out providers answer empty with ok = false.
 */
internal object SearchService {
    private const val TAG = "CloudTV"
    private const val DEFAULT_TIMEOUT_MS = 60_000L

    data class Result(val ok: Boolean, val items: List<JSONObject>, val hasNext: Boolean)

    /* Same provider list as the phone: last registration wins for duplicate names. */
    fun providers(): List<MainAPI> =
        APIHolder.allProviders.withLock { APIHolder.allProviders.toList() }
            .asReversed()
            .distinctBy { it.name }
            .asReversed()

    fun providerNames(): List<String> = providers().map { it.name }

    private val semaphore = Semaphore(4)

    private suspend fun <T> guarded(timeoutMs: Long?, block: suspend () -> T): kotlin.Result<T> =
        try {
            kotlin.Result.success(
                withContext(Dispatchers.IO) {
                    withTimeout(timeoutMs ?: DEFAULT_TIMEOUT_MS) { block() }
                }
            )
        } catch (e: TimeoutCancellationException) {
            kotlin.Result.failure(e)
        } catch (e: CancellationException) {
            throw e
        } catch (t: Throwable) {
            kotlin.Result.failure(t)
        }

    private fun sourceNameFor(declared: String?, providerName: String): String =
        if (declared.isNullOrBlank()) providerName else declared

    @Suppress("DEPRECATION_ERROR")
    private fun withSource(item: SearchResponse, apiName: String): SearchResponse = when {
        item.apiName == apiName -> item
        item is AnimeSearchResponse -> item.copy(apiName = apiName)
        item is MovieSearchResponse -> item.copy(apiName = apiName)
        item is TvSeriesSearchResponse -> item.copy(apiName = apiName)
        item is LiveSearchResponse -> item.copy(apiName = apiName)
        item is TorrentSearchResponse -> item.copy(apiName = apiName)
        else -> item
    }

    private fun stampResults(providerName: String, items: List<SearchResponse>): List<SearchResponse> =
        items
            .filter { it.url.isNotBlank() }
            .map { withSource(it, sourceNameFor(it.apiName, providerName)) }

    @Suppress("DEPRECATION_ERROR")
    private fun itemType(item: SearchResponse): String? =
        Util.typeOf(item.type) ?: when (item) {
            is TvSeriesSearchResponse, is AnimeSearchResponse -> "series"
            is LiveSearchResponse -> "tv"
            is MovieSearchResponse, is TorrentSearchResponse -> "movie"
            else -> null
        }

    private fun toMeta(store: IdStore, providerName: String, item: SearchResponse): JSONObject? {
        val type = itemType(item) ?: return null
        val apiName = sourceNameFor(item.apiName, providerName)
        val id = store.ensureTitle(apiName, type, item.url, item.name)
        val json = JSONObject()
            .put("id", id)
            .put("type", type)
            .put("name", Util.cut(item.name, 256))
            .put("apiName", Util.cut(apiName, 96))
            .put("url", Util.cut(item.url, 1024))
        if (apiName.isNotBlank()) json.put("source", Util.cut(apiName, 64))
        item.posterUrl?.takeIf { it.isNotBlank() }?.let { json.put("poster", Util.cut(it, 512)) }
        Util.yearOf(item)?.let { json.put("releaseInfo", it.toString()) }
        return json
    }

    suspend fun search(store: IdStore, providerName: String, query: String, page: Int): Result {
        val api = providers().firstOrNull { it.name == providerName }
            ?: return Result(false, emptyList(), false)
        val outcome = semaphore.withPermit {
            guarded(api.searchTimeoutMs) { api.search(query, page) }
        }
        return outcome.fold(
            onSuccess = { response ->
                val items = stampResults(api.name, response?.items.orEmpty())
                val metas = items.mapNotNull { toMeta(store, api.name, it) }
                Result(true, metas, response?.hasNext == true)
            },
            onFailure = { t ->
                Log.w(TAG, "search $providerName: ${t.message ?: t.javaClass.simpleName}")
                Result(false, emptyList(), false)
            },
        )
    }
}
