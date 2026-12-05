package com.mo7ammed64.cloudtv.engine

import android.content.Context
import android.content.SharedPreferences
import android.util.Log
import com.lagradost.cloudstream3.APIHolder
import com.lagradost.cloudstream3.plugins.ExtensionStore
import com.lagradost.cloudstream3.plugins.InstalledPlugin
import com.lagradost.cloudstream3.plugins.PluginManager
import fi.iki.elonen.NanoHTTPD
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.SupervisorJob
import kotlinx.coroutines.launch
import org.json.JSONArray
import org.json.JSONObject
import java.io.File
import java.security.SecureRandom
import java.util.concurrent.atomic.AtomicBoolean

/**
 * Owns the loopback addon: binds the server, writes the addon file C reads,
 * and follows PluginManager.revision. The fingerprint covers the installed
 * plugins, the Home selection and the loaded providers, so the manifest is
 * rewritten when any of them changes and not on every revision bump.
 */
object EngineBridge {
    private const val TAG = "CloudTV"
    private const val PREFS = "cloudtv_engine"
    private const val PORT = 18477
    private const val ADDON_FILE = "cloudtv_addon.json"

    @JvmField
    val changed = AtomicBoolean(false)

    private var server: LocalAddonServer? = null
    private var lastFingerprint: String? = null
    private var started = false
    @Volatile
    private var worker: CoroutineScope? = null

    fun start(context: Context) {
        if (started) return
        started = true
        val ctx = context.applicationContext
        val prefs = ctx.getSharedPreferences(PREFS, Context.MODE_PRIVATE)
        val token = prefs.getString("token", null)
            ?: randomToken().also { prefs.edit().putString("token", it).apply() }

        val installed = PluginManager.getInstalled(ctx)
        lastFingerprint = fingerprint(ctx, installed)
        /* The server runs even with no extension enabled: the account's favorites still become library
           cards from the phone's own name and poster, and open once an extension is installed. */
        if (startServer(ctx, token)) {
            writeAddon(ctx, prefs, token, prefs.getInt("rev", 0))
            changed.set(true)
        } else {
            deleteAddon(ctx)
        }

        val scope = CoroutineScope(SupervisorJob() + Dispatchers.IO)
        worker = scope
        scope.launch {
            try {
                PluginManager.loadAllInstalled(ctx)
            } catch (t: Throwable) {
                Log.e(TAG, "loading installed extensions failed", t)
            }
        }
        scope.launch {
            PluginManager.revision.collect { onRevision(ctx, prefs, token) }
        }
    }

    private fun onRevision(ctx: Context, prefs: SharedPreferences, token: String) {
        val installed = PluginManager.getInstalled(ctx)
        val now = fingerprint(ctx, installed)
        if (now == lastFingerprint) return
        lastFingerprint = now

        if (server == null && !startServer(ctx, token)) {
            deleteAddon(ctx)
            return
        }
        val rev = prefs.getInt("rev", 0) + 1
        prefs.edit().putInt("rev", rev).apply()
        writeAddon(ctx, prefs, token, rev)
        changed.set(true)
    }

    private fun startServer(ctx: Context, token: String): Boolean {
        stopServer()
        server = try {
            LocalAddonServer(PORT, token, ctx).also { it.start(NanoHTTPD.SOCKET_READ_TIMEOUT, false) }
        } catch (_: Throwable) {
            try {
                LocalAddonServer(0, token, ctx).also { it.start(NanoHTTPD.SOCKET_READ_TIMEOUT, false) }
            } catch (t: Throwable) {
                Log.e(TAG, "the local addon server could not start", t)
                null
            }
        }
        return server != null
    }

    private fun stopServer() {
        try {
            server?.stop()
        } catch (_: Throwable) {
        }
        server = null
    }

    private fun writeAddon(ctx: Context, prefs: SharedPreferences, token: String, rev: Int) {
        val srv = server ?: return
        val url = "http://127.0.0.1:${srv.listeningPort}/$token/$rev/manifest.json"
        val json = JSONObject()
            .put("transportUrl", url)
            .put("manifest", LocalAddonServer.manifest(ctx))
        val dir = File(ctx.filesDir, "data").apply { mkdirs() }
        val dest = File(dir, ADDON_FILE)
        val tmp = File(dir, "$ADDON_FILE.tmp")
        try {
            tmp.writeText(json.toString())
            if (!tmp.renameTo(dest)) {
                dest.delete()
                if (!tmp.renameTo(dest)) {
                    tmp.copyTo(dest, overwrite = true)
                    tmp.delete()
                }
            }
        } catch (t: Throwable) {
            Log.e(TAG, "writing $ADDON_FILE failed", t)
        }
    }

    private fun deleteAddon(ctx: Context) {
        try {
            File(File(ctx.filesDir, "data"), ADDON_FILE).delete()
        } catch (_: Throwable) {
        }
    }

    private fun fingerprint(context: Context, installed: List<InstalledPlugin>): String {
        val home = if (PluginManager.isHomeAll(context)) {
            "all"
        } else {
            ExtensionStore.homeSelected(context).sorted().joinToString(",")
        }
        /* The per-provider catalog ids are made from the loaded providers: a
           fingerprint without them would leave a stale manifest after startup. */
        val providers = APIHolder.allProviders.withLock { APIHolder.allProviders.toList() }
            .map { "${it.sourcePlugin}:${it.name}" }
            .sorted()
            .joinToString(",")
        return installed.sortedBy { it.filePath }
            .joinToString("|") { "${it.internalName}:${it.version}:${it.filePath}:${it.enabled}" } +
            "|home=$home|providers=$providers"
    }

    private fun randomToken(): String {
        val bytes = ByteArray(16)
        SecureRandom().nextBytes(bytes)
        return bytes.joinToString("") { "%02x".format(it) }
    }

    /** The Home source picker's state: the aggregate switch, the chosen extensions, and every enabled one. */
    @JvmStatic
    fun homeSources(context: Context?): String {
        val ctx = context ?: return "{}"
        return try {
            val installed = PluginManager.getInstalled(ctx).filter { it.enabled }
            val selected = JSONArray()
            ExtensionStore.homeSelected(ctx).sorted().forEach { selected.put(it) }
            val items = JSONArray()
            installed.forEach { plugin ->
                items.put(JSONObject().put("id", plugin.internalName).put("name", plugin.name))
            }
            JSONObject()
                .put("all", PluginManager.isHomeAll(ctx))
                .put("selected", selected)
                .put("items", items)
                .toString()
        } catch (t: Throwable) {
            Log.w(TAG, "home sources could not be read", t)
            "{}"
        }
    }

    /** Applies the picker's choice off the drawing thread; the revision then rebuilds Home. */
    @JvmStatic
    fun setHomeSource(context: Context?, internalName: String?) {
        val ctx = context?.applicationContext ?: return
        val scope = worker ?: CoroutineScope(SupervisorJob() + Dispatchers.IO).also { worker = it }
        scope.launch {
            try {
                PluginManager.setHomeSource(ctx, internalName)
            } catch (t: Throwable) {
                Log.w(TAG, "home source could not be set", t)
            }
        }
    }
}
