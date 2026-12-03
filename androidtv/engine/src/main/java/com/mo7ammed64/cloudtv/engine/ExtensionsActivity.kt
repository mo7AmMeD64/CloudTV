package com.mo7ammed64.cloudtv.engine

import android.app.Activity
import android.app.AlertDialog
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
    private val scope = MainScope()
    private lateinit var title: TextView
    private lateinit var actions: LinearLayout
    private lateinit var list: ListView
    private var repo: RepositoryData? = null
    private var plugins: List<SitePlugin> = emptyList()

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        val root = LinearLayout(this).apply {
            orientation = LinearLayout.VERTICAL
            setPadding(dp(24), dp(24), dp(24), dp(24))
        }
        title = TextView(this).apply { textSize = 22f }
        root.addView(title)
        actions = LinearLayout(this).apply { orientation = LinearLayout.HORIZONTAL }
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
        if (repo != null) showRepos() else super.onBackPressed()
    }

    private fun showRepos() {
        repo = null
        title.text = "CloudTV Extensions"
        actions.removeAllViews()
        addButton("Add repository") { addRepoDialog() }
        addButton("Update all") { updateAll() }
        val repos = PluginManager.getRepositories(this)
        if (repos.isEmpty()) {
            title.text = "CloudTV Extensions\nNo repositories yet"
            list.adapter = null
            return
        }
        list.adapter = ArrayAdapter(this, android.R.layout.simple_list_item_1, repos.map { it.name })
        list.setOnItemClickListener { _, _, position, _ -> openRepo(repos[position]) }
    }

    private fun openRepo(r: RepositoryData) {
        repo = r
        title.text = r.name
        actions.removeAllViews()
        addButton("Back") { showRepos() }
        addButton("Remove repository") { removeRepo(r) }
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

    private fun pluginDialog(site: SitePlugin) {
        val r = repo ?: return
        val installed = PluginManager.getInstalled(this)
            .firstOrNull { it.internalName == site.internalName && it.repoUrl == r.url }
        val actions = if (installed == null) {
            listOf("Install")
        } else {
            listOf(
                if (site.version > installed.version) "Update" else "Reinstall",
                if (installed.enabled) "Disable" else "Enable",
                "Remove",
            )
        }
        AlertDialog.Builder(this)
            .setTitle("${site.name}  v${site.version}")
            .setMessage(site.description.orEmpty())
            .setItems(actions.toTypedArray()) { _, which ->
                when (actions[which]) {
                    "Install", "Update", "Reinstall" -> install(site)
                    "Disable" -> setEnabled(installed!!, false)
                    "Enable" -> setEnabled(installed!!, true)
                    "Remove" -> uninstall(installed!!)
                }
            }
            .setNegativeButton("Close", null)
            .show()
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
                renderPlugins()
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
                renderPlugins()
            } catch (t: Throwable) {
                toast("Remove failed: ${t.message}")
            }
        }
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
            if (repo != null) renderPlugins() else showRepos()
        }
    }

    private fun addButton(label: String, action: () -> Unit) {
        val button = Button(this).apply {
            text = label
            setOnClickListener { action() }
        }
        actions.addView(
            button,
            LinearLayout.LayoutParams(
                ViewGroup.LayoutParams.WRAP_CONTENT,
                ViewGroup.LayoutParams.WRAP_CONTENT,
            ).apply { marginEnd = dp(12) }
        )
    }

    private fun toast(message: String) {
        Toast.makeText(this, message, Toast.LENGTH_SHORT).show()
    }

    private fun dp(value: Int): Int = (value * resources.displayMetrics.density).toInt()
}
