package com.mo7ammed64.cloudtv.engine

import android.app.Activity
import android.app.AlertDialog
import android.content.Intent
import android.os.Bundle
import android.view.ViewGroup
import android.widget.ArrayAdapter
import android.widget.Button
import android.widget.EditText
import android.widget.LinearLayout
import android.widget.ListView
import android.widget.TextView
import android.widget.Toast
import com.lagradost.cloudstream3.plugins.InstalledPlugin
import com.lagradost.cloudstream3.plugins.PluginManager
import com.lagradost.cloudstream3.plugins.RepositoryData
import com.lagradost.cloudstream3.plugins.RepositoryManager
import com.lagradost.cloudstream3.plugins.SitePlugin
import kotlinx.coroutines.MainScope
import kotlinx.coroutines.cancel
import kotlinx.coroutines.launch

/** The extension manager C opens from Settings > Addons. Plain Views: no Compose. */
class ExtensionsActivity : Activity() {
    companion object {
        private const val REQ_INSTALL_FILE = 1
    }

    private val scope = MainScope()
    private lateinit var title: TextView
    private lateinit var actions: LinearLayout
    private lateinit var list: ListView
    private var repo: RepositoryData? = null
    private var installedScreen = false
    private var plugins: List<SitePlugin> = emptyList()

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        val root = LinearLayout(this).apply {
            orientation = LinearLayout.VERTICAL
            setPadding(dp(24), dp(24), dp(24), dp(24))
        }
        title = TextView(this).apply { textSize = 22f }
        root.addView(title)
        actions = LinearLayout(this).apply {
            orientation = LinearLayout.VERTICAL
            setPadding(0, dp(8), 0, dp(8))
        }
        root.addView(actions)
        list = ListView(this)
        root.addView(list, LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, 0, 1f))
        setContentView(root)
        showRepos()
    }

    override fun onDestroy() {
        scope.cancel()
        super.onDestroy()
    }

    override fun onBackPressed() {
        if (repo != null || installedScreen) showRepos() else super.onBackPressed()
    }

    // ---------------------------------------------------------------- screens

    private fun showRepos() {
        repo = null
        installedScreen = false
        val installed = PluginManager.getInstalled(this)
        title.text = "CloudTV Extensions"
        actions.removeAllViews()
        actionRow(
            "Install from file" to { pickInstallFile() },
            "Installed (${installed.size})" to { showInstalled() },
            "Add repository" to { addRepoDialog() },
            "Update all" to { updateAll() },
        )
        actionRow(
            "All extensions on Home: ${if (PluginManager.isHomeAll(this)) "ON" else "OFF"}" to { toggleHomeAll() },
        )

        val repos = PluginManager.getRepositories(this)
        if (repos.isEmpty()) {
            list.adapter = ArrayAdapter(
                this,
                android.R.layout.simple_list_item_1,
                listOf("No repositories yet. Install a .cs3 file, or add a repository."),
            )
            list.setOnItemClickListener(null)
            return
        }
        list.adapter = ArrayAdapter(this, android.R.layout.simple_list_item_1, repos.map { it.name })
        list.setOnItemClickListener { _, _, position, _ -> openRepo(repos[position]) }
    }

    private fun showInstalled() {
        repo = null
        installedScreen = true
        title.text = "Installed extensions\n" + if (PluginManager.isHomeAll(this)) {
            "All extensions are on Home"
        } else {
            "Only the extensions marked on Home"
        }
        actions.removeAllViews()
        actionRow("Back" to { showRepos() })

        val installed = PluginManager.getInstalled(this)
        if (installed.isEmpty()) {
            list.adapter = ArrayAdapter(
                this,
                android.R.layout.simple_list_item_1,
                listOf("No extensions installed yet. Use Install from file."),
            )
            list.setOnItemClickListener(null)
            return
        }
        val lines = installed.map { plugin ->
            val marks = mutableListOf<String>()
            if (!plugin.enabled) marks.add("disabled")
            if (PluginManager.isHome(this, plugin)) marks.add("on Home")
            "${plugin.name}  v${plugin.version}" + if (marks.isEmpty()) "" else "  (${marks.joinToString(", ")})"
        }
        list.adapter = ArrayAdapter(this, android.R.layout.simple_list_item_1, lines)
        list.setOnItemClickListener { _, _, position, _ -> installedDialog(installed[position]) }
    }

    private fun openRepo(r: RepositoryData) {
        repo = r
        installedScreen = false
        title.text = r.name
        actions.removeAllViews()
        actionRow("Back" to { showRepos() }, "Remove repository" to { removeRepo(r) })
        list.adapter = ArrayAdapter(this, android.R.layout.simple_list_item_1, listOf("Loading…"))
        scope.launch {
            val sites = try {
                RepositoryManager.getRepoPlugins(r)
            } catch (t: Throwable) {
                null
            }
            if (repo?.url != r.url) return@launch
            if (sites == null) {
                toast("Repository did not answer")
                showRepos()
                return@launch
            }
            plugins = sites
            renderPlugins()
        }
    }

    private fun renderPlugins() {
        val r = repo ?: return
        if (plugins.isEmpty()) {
            list.adapter = ArrayAdapter(
                this,
                android.R.layout.simple_list_item_1,
                listOf("This repository has no extensions."),
            )
            list.setOnItemClickListener(null)
            return
        }
        val installed = PluginManager.getInstalled(this).filter { it.repoUrl == r.url }
        val lines = plugins.map { site ->
            val have = installed.firstOrNull { it.internalName == site.internalName }
            val mark = when {
                have == null -> ""
                !have.enabled && site.version > have.version -> "  (disabled, update)"
                !have.enabled -> "  (disabled)"
                site.version > have.version -> "  (update)"
                else -> "  ✓"
            }
            "${site.name}  v${site.version}$mark\n${site.description.orEmpty()}"
        }
        list.adapter = ArrayAdapter(this, android.R.layout.simple_list_item_1, lines)
        list.setOnItemClickListener { _, _, position, _ -> pluginDialog(plugins[position]) }
    }

    // ---------------------------------------------------------------- dialogs

    private fun pluginDialog(site: SitePlugin) {
        val r = repo ?: return
        val installed = PluginManager.getInstalled(this)
            .firstOrNull { it.internalName == site.internalName && it.repoUrl == r.url }
        val choices = mutableListOf<Pair<String, () -> Unit>>()
        choices += (when {
            installed == null -> "Install"
            site.version > installed.version -> "Update"
            else -> "Reinstall"
        }) to { install(site) }
        if (installed != null) {
            choices += (if (installed.enabled) "Disable" else "Enable") to {
                setEnabled(installed, !installed.enabled)
            }
            choices += "Remove" to { confirmRemove(installed) }
        }
        actionDialog("${site.name}  v${site.version}", site.description, choices)
    }

    private fun installedDialog(plugin: InstalledPlugin) {
        val onHome = PluginManager.isHome(this, plugin)
        val message = buildString {
            if (!plugin.enabled) append("This extension is disabled.\n")
            if (PluginManager.isHomeAll(this@ExtensionsActivity)) {
                append("All extensions are on Home. Turning this on adds a second copy of its rows.")
            }
        }
        val choices = listOf(
            (if (plugin.enabled) "Disable" else "Enable") to { setEnabled(plugin, !plugin.enabled) },
            (if (onHome) "Hide from Home" else "Show on Home") to { setHome(plugin, !onHome) },
            "Remove" to { confirmRemove(plugin) },
        )
        actionDialog("${plugin.name}  v${plugin.version}", message.ifBlank { null }, choices)
    }

    /** Explicit buttons instead of a list: every action is reachable with the D-pad. */
    private fun actionDialog(title: String, message: String?, choices: List<Pair<String, () -> Unit>>) {
        val box = LinearLayout(this).apply {
            orientation = LinearLayout.VERTICAL
            setPadding(dp(32), dp(8), dp(32), dp(8))
        }
        choices.forEach { (label, _) ->
            box.addView(
                Button(this).apply { text = label },
                LinearLayout.LayoutParams(
                    ViewGroup.LayoutParams.MATCH_PARENT,
                    ViewGroup.LayoutParams.WRAP_CONTENT,
                ).apply { topMargin = dp(8) },
            )
        }
        val dialog = AlertDialog.Builder(this)
            .setTitle(title)
            .setMessage(message)
            .setView(box)
            .setNegativeButton("Cancel", null)
            .create()
        choices.forEachIndexed { index, choice ->
            box.getChildAt(index).setOnClickListener {
                dialog.dismiss()
                choice.second()
            }
        }
        dialog.setOnShowListener { box.getChildAt(0)?.requestFocus() }
        dialog.show()
    }

    // ---------------------------------------------------------------- actions

    private fun pickInstallFile() {
        val intent = Intent(Intent.ACTION_OPEN_DOCUMENT).apply {
            addCategory(Intent.CATEGORY_OPENABLE)
            type = "*/*"
        }
        try {
            startActivityForResult(intent, REQ_INSTALL_FILE)
        } catch (_: Throwable) {
            toast("No file picker on this device")
        }
    }

    override fun onActivityResult(requestCode: Int, resultCode: Int, data: Intent?) {
        super.onActivityResult(requestCode, resultCode, data)
        if (requestCode != REQ_INSTALL_FILE || resultCode != RESULT_OK) return
        val uri = data?.data ?: return
        toast("Installing…")
        scope.launch {
            val error = try {
                PluginManager.installFile(this@ExtensionsActivity, uri)
            } catch (t: Throwable) {
                t.message ?: "Install failed"
            }
            toast(if (error == null) "Installed" else "Install failed: $error")
            refresh()
        }
    }

    private fun install(site: SitePlugin) {
        val r = repo ?: return
        toast("Installing ${site.name}…")
        scope.launch {
            val error = try {
                PluginManager.install(this@ExtensionsActivity, r, site)
            } catch (t: Throwable) {
                t.message ?: "Install failed"
            }
            toast(if (error == null) "Installed" else "Install failed: $error")
            if (repo?.url == r.url) renderPlugins()
        }
    }

    private fun setEnabled(plugin: InstalledPlugin, enabled: Boolean) {
        scope.launch {
            try {
                PluginManager.setEnabled(this@ExtensionsActivity, plugin, enabled)
                toast(if (enabled) "Enabled" else "Disabled")
                refresh()
            } catch (t: Throwable) {
                toast("Change failed: ${t.message}")
            }
        }
    }

    private fun setHome(plugin: InstalledPlugin, home: Boolean) {
        scope.launch {
            try {
                PluginManager.setHome(this@ExtensionsActivity, plugin, home)
                toast(if (home) "Shown on Home" else "Hidden from Home")
                refresh()
            } catch (t: Throwable) {
                toast("Change failed: ${t.message}")
            }
        }
    }

    private fun toggleHomeAll() {
        val next = !PluginManager.isHomeAll(this)
        scope.launch {
            try {
                PluginManager.setHomeAll(this@ExtensionsActivity, next)
                toast(if (next) "All extensions on Home" else "Only chosen extensions on Home")
                refresh()
            } catch (t: Throwable) {
                toast("Change failed: ${t.message}")
            }
        }
    }

    private fun uninstall(plugin: InstalledPlugin) {
        scope.launch {
            try {
                PluginManager.uninstall(this@ExtensionsActivity, plugin)
                toast("Removed")
                refresh()
            } catch (t: Throwable) {
                toast("Remove failed: ${t.message}")
            }
        }
    }

    private fun confirmRemove(plugin: InstalledPlugin) {
        AlertDialog.Builder(this)
            .setTitle("Remove ${plugin.name}?")
            .setMessage("Its file is deleted.")
            .setPositiveButton("Remove") { _, _ -> uninstall(plugin) }
            .setNegativeButton("Cancel", null)
            .show()
    }

    private fun removeRepo(r: RepositoryData) {
        AlertDialog.Builder(this)
            .setTitle("Remove repository?")
            .setMessage("Its extensions will be removed too.")
            .setPositiveButton("Remove") { _, _ ->
                scope.launch {
                    try {
                        PluginManager.removeRepository(this@ExtensionsActivity, r)
                        toast("Repository removed")
                    } catch (t: Throwable) {
                        toast("Remove failed: ${t.message}")
                    }
                    showRepos()
                }
            }
            .setNegativeButton("Cancel", null)
            .show()
    }

    private fun addRepoDialog() {
        val input = EditText(this).apply { hint = "https://…/repo.json" }
        AlertDialog.Builder(this)
            .setTitle("Add repository")
            .setView(input)
            .setPositiveButton("Add") { _, _ ->
                val text = input.text.toString().trim()
                if (text.isEmpty()) return@setPositiveButton
                scope.launch {
                    val fixed = try {
                        RepositoryManager.parseRepoUrl(text)
                    } catch (t: Throwable) {
                        null
                    }
                    if (fixed == null) {
                        toast("Invalid repository link")
                        return@launch
                    }
                    val parsed = try {
                        RepositoryManager.parseRepository(fixed)
                    } catch (t: Throwable) {
                        null
                    }
                    if (parsed == null) {
                        toast("Repository did not answer or is not a repo.json")
                        return@launch
                    }
                    try {
                        PluginManager.addRepository(
                            this@ExtensionsActivity,
                            RepositoryData(parsed.name, fixed, parsed.iconUrl),
                        )
                        toast("Repository added")
                    } catch (t: Throwable) {
                        toast("Could not add: ${t.message}")
                    }
                    showRepos()
                }
            }
            .setNegativeButton("Cancel", null)
            .show()
    }

    private fun updateAll() {
        toast("Updating…")
        scope.launch {
            val count = try {
                PluginManager.updateAll(this@ExtensionsActivity)
            } catch (t: Throwable) {
                toast("Update failed: ${t.message}")
                return@launch
            }
            toast("$count extension(s) updated")
            refresh()
        }
    }

    // ---------------------------------------------------------------- helpers

    private fun refresh() {
        when {
            repo != null -> renderPlugins()
            installedScreen -> showInstalled()
            else -> showRepos()
        }
    }

    private fun actionRow(vararg buttons: Pair<String, () -> Unit>) {
        val row = LinearLayout(this).apply { orientation = LinearLayout.HORIZONTAL }
        buttons.forEach { (label, action) ->
            row.addView(
                Button(this).apply {
                    text = label
                    setOnClickListener { action() }
                },
                LinearLayout.LayoutParams(
                    ViewGroup.LayoutParams.WRAP_CONTENT,
                    ViewGroup.LayoutParams.WRAP_CONTENT,
                ).apply { marginEnd = dp(12) },
            )
        }
        actions.addView(row)
    }

    private fun toast(message: String) {
        Toast.makeText(this, message, Toast.LENGTH_SHORT).show()
    }

    private fun dp(value: Int): Int = (value * resources.displayMetrics.density).toInt()
}
