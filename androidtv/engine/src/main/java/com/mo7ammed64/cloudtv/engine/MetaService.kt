package com.mo7ammed64.cloudtv.engine

import android.util.Log
import com.lagradost.cloudstream3.APIHolder
import com.lagradost.cloudstream3.AnimeLoadResponse
import com.lagradost.cloudstream3.DubStatus
import com.lagradost.cloudstream3.Episode
import com.lagradost.cloudstream3.LiveStreamLoadResponse
import com.lagradost.cloudstream3.LoadResponse
import com.lagradost.cloudstream3.MovieLoadResponse
import com.lagradost.cloudstream3.TvSeriesLoadResponse
import kotlinx.coroutines.withTimeoutOrNull
import org.json.JSONArray
import org.json.JSONObject
import java.util.Locale

/**
 * LoadResponse -> Stremio meta. The SQLite cache keeps the last good answer, so a
 * provider that is down does not make C drop the title (503, never 404).
 */
internal object MetaService {
    private const val TAG = "CloudTV"
    private const val CACHE_MS = 24 * 60 * 60 * 1000L
    private const val MAX_VIDEOS = 2000

    data class Result(val code: Int, val json: JSONObject? = null)

    suspend fun meta(store: IdStore, type: String, id: String): Result {
        val title = store.title(id) ?: return Result(404)
        val api = APIHolder.getApiFromNameNull(title.apiName) ?: return Result(404)

        val loaded = try {
            withTimeoutOrNull(15_000) { api.load(title.url) }
        } catch (t: Throwable) {
            Log.w(TAG, "meta ${title.apiName}: ${t.message}")
            null
        }

        if (loaded == null) {
            val cached = store.cachedMeta(id, CACHE_MS)?.let {
                try {
                    JSONObject(it)
                } catch (_: Throwable) {
                    null
                }
            }
            return if (cached != null) Result(200, cached) else Result(503)
        }

        val json = try {
            build(store, id, title, loaded)
        } catch (t: Throwable) {
            Log.w(TAG, "meta ${title.apiName}: could not be read: ${t.message}")
            null
        } ?: return Result(404)

        store.cacheMeta(id, json.toString())
        return Result(200, json)
    }

    private fun build(store: IdStore, metaId: String, title: TitleRow, r: LoadResponse): JSONObject? {
        val json = JSONObject()
            .put("id", metaId)
            .put("type", title.type)
            .put("name", Util.cut(r.name, 256))
            .put("apiName", Util.cut(title.apiName, 96))
            .put("url", Util.cut(title.url, 1024))

        r.posterUrl?.takeIf { it.isNotBlank() }?.let { json.put("poster", Util.cut(it, 512)) }
        (r.backgroundPosterUrl?.takeIf { it.isNotBlank() } ?: r.posterUrl)
            ?.let { json.put("background", Util.cut(it, 512)) }
        r.logoUrl?.takeIf { it.isNotBlank() }?.let { json.put("logo", Util.cut(it, 512)) }
        r.plot?.takeIf { it.isNotBlank() }?.let { json.put("description", Util.cut(it, 1024)) }
        r.year?.let { json.put("releaseInfo", it.toString()) }
        r.score?.let { json.put("imdbRating", String.format(Locale.US, "%.1f", it.toFloat(10))) }
        r.duration?.takeIf { it > 0 }?.let { json.put("runtime", "$it min") }
        r.tags?.takeIf { it.isNotEmpty() }?.let { json.put("genres", JSONArray(it)) }

        when (r) {
            is MovieLoadResponse -> store.setMovieData(metaId, r.dataUrl)
            is LiveStreamLoadResponse -> store.setMovieData(metaId, r.dataUrl)
            is TvSeriesLoadResponse -> json.put("videos", videos(store, metaId, r.episodes))
            is AnimeLoadResponse -> {
                val order = listOf(DubStatus.Subbed, DubStatus.None, DubStatus.Dubbed)
                json.put("videos", videos(store, metaId, order.flatMap { r.episodes[it].orEmpty() }))
            }
            else -> {
                Log.w(TAG, "meta: ${r.javaClass.simpleName} is not a film or a series")
                return null
            }
        }
        return json
    }

    private fun videos(store: IdStore, metaId: String, episodes: List<Episode>): JSONArray {
        if (episodes.size > MAX_VIDEOS) {
            Log.w(TAG, "meta $metaId: ${episodes.size} episodes, keeping $MAX_VIDEOS")
        }
        val out = JSONArray()
        val rows = ArrayList<EpisodeRow>()
        val seen = HashSet<Long>()
        for ((index, ep) in episodes.withIndex()) {
            if (rows.size >= MAX_VIDEOS) break
            val season = ep.season ?: 1
            val episode = ep.episode ?: (index + 1)
            val key = (season.toLong() shl 32) or (episode.toLong() and 0xffffffffL)
            if (!seen.add(key)) continue

            rows.add(
                EpisodeRow(
                    season = season,
                    episode = episode,
                    data = ep.data,
                    name = ep.name,
                    overview = ep.description,
                    thumb = ep.posterUrl,
                    released = ep.date,
                )
            )

            val video = JSONObject()
                .put("id", "$metaId:$season:$episode")
                .put("season", season)
                .put("episode", episode)
                .put("number", episode)
            video.put("name", Util.cut(ep.name?.takeIf { it.isNotBlank() } ?: "Episode $episode", 256))
            ep.description?.takeIf { it.isNotBlank() }?.let { video.put("overview", Util.cut(it, 1024)) }
            ep.date?.let { video.put("released", Util.isoTime(it)) }
            ep.posterUrl?.takeIf { it.isNotBlank() }?.let { video.put("thumbnail", Util.cut(it, 512)) }
            out.put(video)
        }
        store.replaceEpisodes(metaId, rows)
        return out
    }
}
