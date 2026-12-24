package com.mo7ammed64.cloudtv.engine

import android.content.Context
import android.util.Log
import com.lagradost.cloudstream3.AnimeLoadResponse
import com.lagradost.cloudstream3.LiveStreamLoadResponse
import com.lagradost.cloudstream3.MovieLoadResponse
import com.lagradost.cloudstream3.TvSeriesLoadResponse
import com.lagradost.cloudstream3.plugins.PluginManager
import fi.iki.elonen.NanoHTTPD
import kotlinx.coroutines.async
import kotlinx.coroutines.awaitAll
import kotlinx.coroutines.coroutineScope
import kotlinx.coroutines.flow.first
import kotlinx.coroutines.runBlocking
import kotlinx.coroutines.sync.Semaphore
import kotlinx.coroutines.sync.withPermit
import kotlinx.coroutines.withTimeoutOrNull
import org.json.JSONArray
import org.json.JSONObject
import java.security.MessageDigest

/**
 * The loopback addon. Every route is JSON; the token keeps other apps on the TV
 * out, and the rev segment only makes transportUrl change when the plugin set
 * or the Home selection does.
 */
class LocalAddonServer(
    port: Int,
    private val token: String,
    private val context: Context,
) : NanoHTTPD("127.0.0.1", port) {

    companion object {
        const val TAG = "CloudTV"

        fun manifest(context: Context): JSONObject {
            val searchProviders = JSONArray()
            SearchService.providerNames().forEach { searchProviders.put(it) }
            return JSONObject()
                .put("id", "com.mo7ammed64.cloudtv")
                .put("version", "1.0.0")
                .put("name", "CloudTV")
                .put("description", "CloudStream extensions for CloudTV")
                .put("types", JSONArray().put("movie").put("series").put("tv"))
                .put("resources", JSONArray().put("catalog").put("meta").put("stream"))
                .put("idPrefixes", JSONArray().put("cs-"))
                .put("catalogs", HomeCatalogs.catalogs(context))
                .put("searchProviders", searchProviders)
        }
    }

    private val store = IdStore(context)

    override fun serve(session: IHTTPSession): Response = try {
        /* The resolve call is a POST: NanoHTTPD puts its JSON body in the map under "postData". */
        val body = HashMap<String, String>()
        if (session.method == Method.POST) session.parseBody(body)
        runBlocking { route(session, body) }
    } catch (t: Throwable) {
        Log.e(TAG, "addon request failed", t)
        error(Response.Status.INTERNAL_ERROR, "internal")
    }

    private suspend fun route(session: IHTTPSession, body: Map<String, String>): Response {
        /* NanoHTTPD already cut the query string and decoded the path once: a '?' in a search term is literal here. */
        val raw = (session.uri ?: "").removePrefix("/")
        if (!raw.endsWith(".json")) return error(Response.Status.NOT_FOUND, "not found")
        val parts = raw.dropLast(5).split('/')
        if (parts.size < 3) return error(Response.Status.NOT_FOUND, "not found")
        if (!MessageDigest.isEqual(parts[0].toByteArray(), token.toByteArray())) {
            return error(Response.Status.UNAUTHORIZED, "unauthorized")
        }
        parts[1].toIntOrNull() ?: return error(Response.Status.NOT_FOUND, "not found")

        if (parts[2] == "manifest" && parts.size == 3) {
            return json(Response.Status.OK, manifest(context))
        }
        if (parts[2] == "resolve" && parts.size == 3) {
            return resolve(body)
        }
        if (parts[2] == "search" && parts.size == 3) {
            return search(body)
        }
        if (parts.size < 5) return error(Response.Status.NOT_FOUND, "not found")

        val type = parts[3]
        if (type != "movie" && type != "series" && type != "tv") return error(Response.Status.NOT_FOUND, "not found")
        val id = parts[4]
        val extra = if (parts.size > 5) parts.subList(5, parts.size).joinToString("/") else null

        return when (parts[2]) {
            "catalog" -> catalog(type, id, extra)
            "meta" -> meta(type, id)
            "stream" -> stream(type, id)
            else -> error(Response.Status.NOT_FOUND, "not found")
        }
    }

    private suspend fun catalog(type: String, id: String, extra: String?): Response {
        val spec = HomeCatalogs.specs(context).firstOrNull { it.id == id && it.type == type }
            ?: return error(Response.Status.NOT_FOUND, "not found")
        if (!ready(15_000)) return error(Response.Status.SERVICE_UNAVAILABLE, "starting")

        val skip = if (extra != null) {
            extra.substringAfter("skip=", "0").substringBefore('&').toIntOrNull() ?: 0
        } else {
            0
        }

        val result = CatalogService.catalog(store, spec, skip)
        if (!result.answered) return error(Response.Status.SERVICE_UNAVAILABLE, "no provider")
        /* An aggregate with nothing at all is retried by C; one provider with no
           titles of this type is simply a row that does not belong on Home. */
        if (skip == 0 && result.items.isEmpty() && spec.sourcePlugin == null) {
            return error(Response.Status.SERVICE_UNAVAILABLE, "no provider")
        }
        val metas = JSONArray()
        result.items.forEach { metas.put(it) }
        return json(Response.Status.OK, JSONObject().put("metas", metas))
    }

    /** One provider's search page: the phone's per-provider Engine.search semantics in JSON. */
    private suspend fun search(body: Map<String, String>): Response {
        if (!ready(15_000)) return error(Response.Status.SERVICE_UNAVAILABLE, "starting")
        val text = body["postData"] ?: return error(Response.Status.BAD_REQUEST, "body missing")
        val req = try {
            JSONObject(text)
        } catch (_: Throwable) {
            return error(Response.Status.BAD_REQUEST, "bad json")
        }
        val provider = req.optString("provider")
        val query = req.optString("query")
        val page = req.optInt("page", 1)
        if (provider.isBlank() || query.isBlank() || page < 1) {
            return error(Response.Status.BAD_REQUEST, "bad search")
        }
        val result = SearchService.search(store, provider, query, page)
        if (!result.ok) return error(Response.Status.SERVICE_UNAVAILABLE, "no answer")
        val metas = JSONArray()
        result.items.forEach { metas.put(it) }
        return json(
            Response.Status.OK,
            JSONObject().put("metas", metas).put("hasNext", result.hasNext)
        )
    }

    private suspend fun meta(type: String, id: String): Response {
        if (!ready(15_000)) return error(Response.Status.SERVICE_UNAVAILABLE, "starting")
        val result = MetaService.meta(store, type, id)
        return when (result.code) {
            200 -> json(Response.Status.OK, JSONObject().put("meta", result.json))
            404 -> error(Response.Status.NOT_FOUND, "not found")
            else -> error(Response.Status.SERVICE_UNAVAILABLE, "no provider")
        }
    }

    private suspend fun stream(type: String, id: String): Response {
        if (!ready(40_000)) return error(Response.Status.SERVICE_UNAVAILABLE, "starting")
        val result = StreamService.streams(store, type, id)
        return when (result.code) {
            200 -> json(Response.Status.OK, result.json ?: return error(Response.Status.INTERNAL_ERROR, "empty"))
            404 -> error(Response.Status.NOT_FOUND, "not found")
            else -> error(Response.Status.SERVICE_UNAVAILABLE, "no provider")
        }
    }

    /**
     * The library bridge for the cloud sync: a phone favorite (apiName + url, no
     * type) becomes the engine's id, and an id already in the TV's library
     * answers its apiName/url. A favorite whose title was never opened here is
     * loaded once to learn whether it is a film or a series; providers that are
     * gone or slow leave it out (the caller keeps it as a pass-through).
     */
    private suspend fun resolve(body: Map<String, String>): Response {
        if (!ready(15_000)) return error(Response.Status.SERVICE_UNAVAILABLE, "starting")
        val text = body["postData"] ?: return error(Response.Status.BAD_REQUEST, "body missing")
        val req = try {
            JSONObject(text)
        } catch (_: Throwable) {
            return error(Response.Status.BAD_REQUEST, "bad json")
        }
        val items = req.optJSONArray("items") ?: JSONArray()
        val ids = req.optJSONArray("ids") ?: JSONArray()
        val outItems = JSONArray()
        val outIds = JSONArray()
        val pending = ArrayList<Pair<Int, JSONObject>>()

        for (i in 0 until items.length()) {
            val o = items.optJSONObject(i) ?: continue
            val apiName = o.optString("apiName")
            val url = o.optString("url")
            if (apiName.isBlank() || url.isBlank()) continue
            val at = o.optInt("i", i)
            val row = store.findByKey(apiName, url)
            if (row != null) {
                outItems.put(JSONObject().put("i", at).put("id", row.metaId).put("type", row.type))
            } else {
                pending.add(at to o)
            }
        }

        for (i in 0 until ids.length()) {
            val row = store.title(ids.optString(i)) ?: continue
            outIds.put(
                JSONObject()
                    .put("id", row.metaId)
                    .put("apiName", row.apiName)
                    .put("url", row.url)
                    .put("type", row.type)
                    .put("name", row.name)
            )
        }

        if (pending.isNotEmpty()) {
            val semaphore = Semaphore(6)
            val found = coroutineScope {
                pending.map { (at, o) ->
                    async { semaphore.withPermit { resolveOne(at, o) } }
                }.awaitAll()
            }
            for (json in found) if (json != null) outItems.put(json)
        }

        return json(Response.Status.OK, JSONObject().put("items", outItems).put("ids", outIds))
    }

    private suspend fun resolveOne(at: Int, o: JSONObject): JSONObject? {
        val apiName = o.optString("apiName")
        val url = o.optString("url")
        if (apiName.isBlank() || url.isBlank()) return null
        val api = Util.api(apiName)
        val loaded = if (api == null) null else try {
            withTimeoutOrNull(12_000) { api.load(url) }
        } catch (t: Throwable) {
            Log.w(TAG, "resolve $apiName: ${t.message}")
            null
        }
        val type = when (loaded) {
            is TvSeriesLoadResponse, is AnimeLoadResponse -> "series"
            is MovieLoadResponse -> "movie"
            is LiveStreamLoadResponse -> "tv"
            /* The phone's favorite is a valid library entry even while its extension is down or gone:
               the card is added now with the name and poster the phone sent, and opening it tries again. */
            else -> "series"
        }
        val name = o.optString("name").ifBlank { loaded?.name ?: apiName }
        if (loaded == null) Log.w(TAG, "resolve $apiName: kept without loading ${if (api == null) "(no provider)" else url}")
        val id = store.ensureTitle(apiName, type, url, name)
        return JSONObject().put("i", at).put("id", id).put("type", type)
    }

    private suspend fun ready(timeoutMs: Long): Boolean =
        withTimeoutOrNull(timeoutMs) { PluginManager.startupDone.first { it } } != null

    private fun json(status: Response.Status, body: JSONObject): Response =
        newFixedLengthResponse(status, "application/json; charset=utf-8", body.toString())
            .apply { addHeader("Cache-Control", "no-store") }

    private fun error(status: Response.Status, message: String): Response =
        json(status, JSONObject().put("error", message))
}
