package com.mo7ammed64.cloudtv.engine

import android.content.ContentValues
import android.content.Context
import android.database.sqlite.SQLiteDatabase
import android.database.sqlite.SQLiteOpenHelper
import java.io.File

internal data class TitleRow(
    val metaId: String,
    val apiName: String,
    val type: String,
    val url: String,
    val name: String,
    val data: String?,
)

internal data class EpisodeRow(
    val season: Int,
    val episode: Int,
    val data: String,
    val name: String?,
    val overview: String?,
    val thumb: String?,
    val released: Long?,
)

internal class IdStore(context: Context) : SQLiteOpenHelper(
    context,
    File(File(context.filesDir, "data").apply { mkdirs() }, "cloudtv_engine.db").absolutePath,
    null,
    1,
) {
    override fun onCreate(db: SQLiteDatabase) {
        db.execSQL(
            """CREATE TABLE titles (
                meta_id TEXT PRIMARY KEY,
                api_name TEXT NOT NULL,
                type TEXT NOT NULL,
                url TEXT NOT NULL,
                name TEXT NOT NULL,
                data TEXT,
                updated INTEGER NOT NULL
            )""".trimIndent()
        )
        db.execSQL("CREATE UNIQUE INDEX titles_key ON titles(api_name, type, url)")
        db.execSQL(
            """CREATE TABLE episodes (
                meta_id TEXT NOT NULL,
                season INTEGER NOT NULL,
                episode INTEGER NOT NULL,
                data TEXT NOT NULL,
                name TEXT,
                overview TEXT,
                thumb TEXT,
                released INTEGER,
                PRIMARY KEY (meta_id, season, episode)
            )""".trimIndent()
        )
        db.execSQL(
            """CREATE TABLE meta_cache (
                meta_id TEXT PRIMARY KEY,
                json TEXT NOT NULL,
                updated INTEGER NOT NULL
            )""".trimIndent()
        )
    }

    override fun onUpgrade(db: SQLiteDatabase, oldVersion: Int, newVersion: Int) = Unit

    fun ensureTitle(apiName: String, type: String, url: String, name: String): String {
        val id = Util.titleId(apiName, type, url)
        writableDatabase.execSQL(
            "INSERT OR IGNORE INTO titles(meta_id, api_name, type, url, name, updated) VALUES(?,?,?,?,?,?)",
            arrayOf<Any?>(id, apiName, type, url, Util.cut(name, 512), System.currentTimeMillis()),
        )
        return id
    }

    fun title(metaId: String): TitleRow? =
        readableDatabase.query(
            "titles", arrayOf("meta_id", "api_name", "type", "url", "name", "data"),
            "meta_id = ?", arrayOf(metaId), null, null, null,
        ).use { c ->
            if (!c.moveToFirst()) null else TitleRow(
                metaId = c.getString(0),
                apiName = c.getString(1),
                type = c.getString(2),
                url = c.getString(3),
                name = c.getString(4),
                data = if (c.isNull(5)) null else c.getString(5),
            )
        }

    /** The title this provider URL was already given an id for, whichever type it was. */
    fun findByKey(apiName: String, url: String): TitleRow? =
        readableDatabase.query(
            "titles", arrayOf("meta_id", "api_name", "type", "url", "name", "data"),
            "api_name = ? AND url = ?", arrayOf(apiName, url), null, null, null, "1",
        ).use { c ->
            if (!c.moveToFirst()) null else TitleRow(
                metaId = c.getString(0),
                apiName = c.getString(1),
                type = c.getString(2),
                url = c.getString(3),
                name = c.getString(4),
                data = if (c.isNull(5)) null else c.getString(5),
            )
        }

    fun setMovieData(metaId: String, data: String) {
        val values = ContentValues().apply {
            put("data", data)
            put("updated", System.currentTimeMillis())
        }
        writableDatabase.update("titles", values, "meta_id = ?", arrayOf(metaId))
    }

    fun replaceEpisodes(metaId: String, episodes: List<EpisodeRow>) {
        val db = writableDatabase
        db.beginTransaction()
        try {
            db.delete("episodes", "meta_id = ?", arrayOf(metaId))
            episodes.forEach { ep ->
                db.execSQL(
                    "INSERT OR REPLACE INTO episodes(meta_id, season, episode, data, name, overview, thumb, released) VALUES(?,?,?,?,?,?,?,?)",
                    arrayOf<Any?>(metaId, ep.season, ep.episode, ep.data, ep.name, ep.overview, ep.thumb, ep.released),
                )
            }
            db.setTransactionSuccessful()
        } finally {
            db.endTransaction()
        }
    }

    fun episode(metaId: String, season: Int, episode: Int): EpisodeRow? =
        readableDatabase.query(
            "episodes", arrayOf("season", "episode", "data", "name", "overview", "thumb", "released"),
            "meta_id = ? AND season = ? AND episode = ?", arrayOf(metaId, season.toString(), episode.toString()),
            null, null, null,
        ).use { c ->
            if (!c.moveToFirst()) null else EpisodeRow(
                season = c.getInt(0),
                episode = c.getInt(1),
                data = c.getString(2),
                name = if (c.isNull(3)) null else c.getString(3),
                overview = if (c.isNull(4)) null else c.getString(4),
                thumb = if (c.isNull(5)) null else c.getString(5),
                released = if (c.isNull(6)) null else c.getLong(6),
            )
        }

    fun cacheMeta(metaId: String, json: String) {
        writableDatabase.execSQL(
            "INSERT OR REPLACE INTO meta_cache(meta_id, json, updated) VALUES(?,?,?)",
            arrayOf<Any?>(metaId, json, System.currentTimeMillis()),
        )
    }

    fun cachedMeta(metaId: String, maxAgeMs: Long): String? =
        readableDatabase.query(
            "meta_cache", arrayOf("json"), "meta_id = ? AND updated > ?",
            arrayOf(metaId, (System.currentTimeMillis() - maxAgeMs).toString()), null, null, null,
        ).use { c -> if (c.moveToFirst()) c.getString(0) else null }
}
