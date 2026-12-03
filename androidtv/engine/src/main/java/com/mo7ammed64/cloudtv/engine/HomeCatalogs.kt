package com.mo7ammed64.cloudtv.engine

import android.content.Context
import com.lagradost.cloudstream3.APIHolder
import com.lagradost.cloudstream3.MainAPI
import com.lagradost.cloudstream3.TvType
import com.lagradost.cloudstream3.plugins.ExtensionStore
import com.lagradost.cloudstream3.plugins.PluginManager
import org.json.JSONArray
import org.json.JSONObject

/**
 * The catalogs this addon offers: the aggregate pair, one pair per provider of
 * every extension the user put on Home, and hidden search-only pairs.
 */
internal object HomeCatalogs {
    const val MOVIES = "cloudtv-movies"
    const val SERIES = "cloudtv-series"
    const val LIVE = "cloudtv-live"
    const val SEARCH_MOVIES = "cloudtv-search-movies"
    const val SEARCH_SERIES = "cloudtv-search-series"

    data class Spec(
        val id: String,
        val type: String,
        val name: String,
        val sourcePlugin: String?,
        val apiName: String?,
        val search: Boolean = false,
    )

    fun specs(context: Context): List<Spec> {
        val installed = PluginManager.getInstalled(context).filter { it.enabled }
        val selected = ExtensionStore.homeSelected(context)
        val providers = APIHolder.allProviders.withLock { APIHolder.allProviders.toList() }
            .filter { it.hasMainPage }
        val out = ArrayList<Spec>()

        if (ExtensionStore.homeAll(context)) {
            out.add(Spec(MOVIES, "movie", "CloudTV", null, null))
            out.add(Spec(SERIES, "series", "CloudTV", null, null))
            if (providers.any { it.supportedTypes.contains(TvType.Live) }) {
                out.add(Spec(LIVE, "tv", "CloudTV Live", null, null))
            }
        }
        for (record in installed) {
            if (record.internalName !in selected) continue
            providers.filter { it.sourcePlugin == record.filePath }.forEach { api ->
                for (type in listOf("movie", "series", "tv")) {
                    if (api.supportedTypes.none { Util.typeOf(it) == type }) continue
                    out.add(Spec(providerId(type, api), type, api.name, api.sourcePlugin, api.name))
                }
            }
        }
        if (installed.isNotEmpty()) {
            out.add(Spec(SEARCH_MOVIES, "movie", "CloudTV Search", null, null, true))
            out.add(Spec(SEARCH_SERIES, "series", "CloudTV Search", null, null, true))
        }
        return out
    }

    fun catalogs(context: Context): JSONArray {
        val pageExtra = JSONArray().put(JSONObject().put("name", "skip").put("isRequired", false))
        val searchExtra = JSONArray().put(JSONObject().put("name", "search").put("isRequired", true))
        val catalogs = JSONArray()
        specs(context).forEach { spec ->
            catalogs.put(
                JSONObject()
                    .put("type", spec.type)
                    .put("id", spec.id)
                    .put("name", spec.name)
                    .put("extra", if (spec.search) searchExtra else pageExtra)
            )
        }
        return catalogs
    }

    fun providerId(type: String, api: MainAPI): String {
        val kind = when (type) {
            "movie" -> "m"
            "tv" -> "t"
            else -> "s"
        }
        return "cloudtv-$kind-" + Util.sha256("${api.sourcePlugin ?: ""}\u0000${api.name}").take(16)
    }
}
