package com.mo7ammed64.cloudtv.engine

import com.lagradost.cloudstream3.MovieSearchResponse
import com.lagradost.cloudstream3.SearchResponse
import com.lagradost.cloudstream3.TvSeriesSearchResponse
import com.lagradost.cloudstream3.TvType
import java.net.URLDecoder
import java.security.MessageDigest
import java.text.SimpleDateFormat
import java.util.Date
import java.util.Locale
import java.util.TimeZone

/** Small helpers shared by the engine services. */
internal object Util {

    fun sha256(s: String): String =
        MessageDigest.getInstance("SHA-256").digest(s.toByteArray(Charsets.UTF_8))
            .joinToString("") { "%02x".format(it) }

    /** Colon-free id: C's show_id_of() cuts at the first ':' before the season. */
    fun titleId(apiName: String, type: String, url: String): String {
        val kind = if (type == "movie") "m" else "s"
        return "cs-$kind-" + sha256("$apiName\u0000$type\u0000$url").take(16)
    }

    fun typeOf(type: TvType?): String? = when (type) {
        TvType.Movie, TvType.AnimeMovie, TvType.Documentary -> "movie"
        TvType.TvSeries, TvType.Cartoon, TvType.Anime, TvType.OVA, TvType.AsianDrama -> "series"
        TvType.Live -> "tv"
        else -> null
    }

    fun yearOf(item: SearchResponse): Int? = when (item) {
        is MovieSearchResponse -> item.year
        is TvSeriesSearchResponse -> item.year
        else -> null
    }

    fun dedupeKey(name: String, year: Int?): String {
        val normalized = name.lowercase(Locale.ROOT).replace(Regex("[^\\p{L}\\p{N}]"), "")
        return if (year != null) "$normalized|$year" else normalized
    }

    /** Cuts on a UTF-8 character boundary: no broken names in the TV UI. */
    fun cut(value: String, maxBytes: Int): String {
        if (value.toByteArray(Charsets.UTF_8).size <= maxBytes) return value
        val out = StringBuilder()
        var used = 0
        var i = 0
        while (i < value.length) {
            val cp = value.codePointAt(i)
            val piece = String(Character.toChars(cp))
            val n = piece.toByteArray(Charsets.UTF_8).size
            if (used + n > maxBytes) break
            used += n
            out.append(piece)
            i += Character.charCount(cp)
        }
        return out.toString()
    }

    fun isoTime(epochMs: Long): String {
        val fmt = SimpleDateFormat("yyyy-MM-dd'T'HH:mm:ss.SSS'Z'", Locale.US)
        fmt.timeZone = TimeZone.getTimeZone("UTC")
        return fmt.format(Date(epochMs))
    }

    /** Last path segment, query and fragment removed, URL-decoded. */
    fun fileName(url: String): String {
        var path = url.substringBefore('#').substringBefore('?')
        path = path.substringAfterLast('/')
        val decoded = try {
            URLDecoder.decode(path, "UTF-8")
        } catch (_: Throwable) {
            path
        }
        return cut(decoded, 200)
    }
}
