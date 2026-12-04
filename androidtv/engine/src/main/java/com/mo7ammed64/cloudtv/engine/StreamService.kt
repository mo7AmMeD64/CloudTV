package com.mo7ammed64.cloudtv.engine

import android.util.Log
import com.lagradost.cloudstream3.APIHolder
import com.lagradost.cloudstream3.LiveStreamLoadResponse
import com.lagradost.cloudstream3.MovieLoadResponse
import com.lagradost.cloudstream3.SubtitleFile
import com.lagradost.cloudstream3.utils.ExtractorLink
import com.lagradost.cloudstream3.utils.ExtractorLinkPlayList
import com.lagradost.cloudstream3.utils.Qualities
import kotlinx.coroutines.withTimeoutOrNull
import org.json.JSONArray
import org.json.JSONObject
import java.util.Collections

/**
 * loadLinks -> Stremio streams. A provider that throws gives an empty list (C may
 * retry); only a missing title or provider is a 404.
 */
internal object StreamService {
    private const val TAG = "CloudTV"
    private const val MAX_LINKS = 80
    private const val MAX_SUBS = 40

    data class Result(val code: Int, val json: JSONObject? = null)

    suspend fun streams(store: IdStore, type: String, id: String): Result {
        val metaId = id.substringBefore(':')
        val title = store.title(metaId) ?: return Result(404)
        val api = APIHolder.getApiFromNameNull(title.apiName) ?: return Result(404)

        val data = if (title.type == "tv") {
            val loaded = try {
                withTimeoutOrNull(15_000) { api.load(title.url) }
            } catch (t: Throwable) {
                Log.w(TAG, "streams ${title.apiName}: ${t.message}")
                null
            }
            /* Live providers use either response; both carry the data loadLinks needs. */
            when (loaded) {
                is LiveStreamLoadResponse -> loaded.dataUrl
                is MovieLoadResponse -> loaded.dataUrl
                else -> return empty()
            }.takeIf { it.isNotBlank() } ?: return empty()
        } else if (title.type == "series") {
            val parts = id.split(':')
            if (parts.size < 3) return empty()
            val season = parts[1].toIntOrNull() ?: return empty()
            val episode = parts[2].toIntOrNull() ?: return empty()
            store.episode(metaId, season, episode)?.data ?: return empty()
        } else {
            title.data ?: return empty()
        }

        val links = Collections.synchronizedList(ArrayList<ExtractorLink>())
        val subs = Collections.synchronizedList(ArrayList<SubtitleFile>())
        try {
            withTimeoutOrNull(40_000) {
                api.loadLinks(
                    data = data,
                    isCasting = false,
                    subtitleCallback = { subs.add(it) },
                    callback = { links.add(it) },
                )
            }
        } catch (t: Throwable) {
            Log.w(TAG, "streams ${title.apiName}: ${t.message}")
        }

        val streams = JSONArray()
        val snapshot = synchronized(links) { links.toList() }
        for (link in snapshot) {
            if (streams.length() >= MAX_LINKS) break
            if (link is ExtractorLinkPlayList) continue
            if (link.url.isBlank() || link.url.length > 4000) continue

            val quality = Qualities.getStringByInt(link.quality)
            val name = if (quality.isEmpty()) api.name else "${api.name} · $quality"
            val description = if (quality.isEmpty()) link.name else "${link.name} · $quality"
            val stream = JSONObject()
                .put("name", Util.cut(name, 256))
                .put("description", Util.cut(description, 512))
                .put("url", link.url)

            val hints = JSONObject()
            val headers = link.getAllHeaders()
            if (headers.isNotEmpty()) {
                val request = JSONObject()
                headers.forEach { (k, v) -> request.put(k, v) }
                hints.put("proxyHeaders", JSONObject().put("request", request))
            }
            Util.fileName(link.url).takeIf { it.isNotEmpty() }?.let { hints.put("filename", it) }
            hints.put("bingeGroup", Util.cut("cloudtv|${api.name}|${link.source}", 96))
            if (hints.length() > 0) stream.put("behaviorHints", hints)

            val subtitles = subtitles(subs)
            if (subtitles.length() > 0) stream.put("subtitles", subtitles)
            streams.put(stream)
        }

        return Result(200, JSONObject().put("streams", streams))
    }

    private fun subtitles(subs: List<SubtitleFile>): JSONArray {
        val out = JSONArray()
        val snapshot = synchronized(subs) { subs.toList() }
        for (sub in snapshot) {
            if (out.length() >= MAX_SUBS) break
            if (!sub.headers.isNullOrEmpty()) continue
            if (sub.url.isBlank() || sub.url.length > 1024) continue
            out.put(
                JSONObject()
                    .put("id", "sub-${out.length() + 1}")
                    .put("url", sub.url)
                    .put("lang", Util.cut(sub.lang.ifBlank { "und" }, 24))
            )
        }
        return out
    }

    private fun empty(): Result =
        Result(200, JSONObject().put("streams", JSONArray()))
}
