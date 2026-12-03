package com.mo7ammed64.cloudtv.engine

import android.content.Context
import android.util.Log
import com.lagradost.cloudstream3.plugins.PluginManager
import fi.iki.elonen.NanoHTTPD
import kotlinx.coroutines.flow.first
import kotlinx.coroutines.runBlocking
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

        fun manifest(context: Context): JSONObject = JSONObject()
            .put("id", "com.mo7ammed64.cloudtv")
            .put("version", "1.0.0")
            .put("name", "CloudTV")
            .put("description", "CloudStream extensions for CloudTV")
            .put("types", JSONArray().put("movie").put("series").put("tv"))
            .put("resources", JSONArray().put("catalog").put("meta").put("stream"))
            .put("idPrefixes", JSONArray().put("cs-"))
            .put("catalogs", HomeCatalogs.catalogs(context))
    }

    private val store = IdStore(context)

    override fun serve(session: IHTTPSession): Response = try {
        runBlocking { route(session) }
    } catch (t: Throwable) {
        Log.e(TAG, "addon request failed", t)
        error(Response.Status.INTERNAL_ERROR, "internal")
    }

    private suspend fun route(session: IHTTPSession): Response {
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

        /* C always appends "&skip=<n>" to a page; a search is asked with the query alone. */
        val search = if (spec.search) {
            if (extra == null || !extra.startsWith("search=")) {
                return error(Response.Status.BAD_REQUEST, "search missing")
            }
            extra.removePrefix("search=")
        } else {
            null
        }
        val skip = if (search == null && extra != null) {
            extra.substringAfter("skip=", "0").substringBefore('&').toIntOrNull() ?: 0
        } else {
            0
        }

        val result = CatalogService.catalog(context, store, spec, search, skip)
        if (!result.answered) return error(Response.Status.SERVICE_UNAVAILABLE, "no provider")
        /* An aggregate with nothing at all is retried by C; one provider with no
           titles of this type is simply a row that does not belong on Home. */
        if (search == null && skip == 0 && result.items.isEmpty() && spec.sourcePlugin == null) {
            return error(Response.Status.SERVICE_UNAVAILABLE, "no provider")
        }
        val metas = JSONArray()
        result.items.forEach { metas.put(it) }
        return json(Response.Status.OK, JSONObject().put("metas", metas))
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

    private suspend fun ready(timeoutMs: Long): Boolean =
        withTimeoutOrNull(timeoutMs) { PluginManager.startupDone.first { it } } != null

    private fun json(status: Response.Status, body: JSONObject): Response =
        newFixedLengthResponse(status, "application/json; charset=utf-8", body.toString())
            .apply { addHeader("Cache-Control", "no-store") }

    private fun error(status: Response.Status, message: String): Response =
        json(status, JSONObject().put("error", message))
}
