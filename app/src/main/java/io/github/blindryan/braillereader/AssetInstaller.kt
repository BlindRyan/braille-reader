package io.github.blindryan.braillereader

import android.content.Context
import android.content.pm.PackageManager
import android.os.Build
import java.io.File

/** Copies the braille tables and word list out of the APK so liblouis can open them. */
object AssetInstaller {
    @Volatile
    private var ready = false

    @Synchronized
    fun ensure(context: Context): Boolean {
        if (ready) return true
        val prefs = Prefs(context)
        val version = appVersion(context)
        val root = File(context.filesDir, "braille")
        val tables = File(root, "tables")
        val words = File(root, "words_en.txt")
        if (prefs.installedAssets != version || !words.exists()) {
            tables.mkdirs()
            for (name in context.assets.list("tables") ?: emptyArray()) {
                context.assets.open("tables/$name").use { input ->
                    File(tables, name).outputStream().use { input.copyTo(it) }
                }
            }
            context.assets.open("words_en.txt").use { input ->
                words.outputStream().use { input.copyTo(it) }
            }
            prefs.installedAssets = version
        }
        ready = NativeBridge.init(tables.absolutePath, words.absolutePath)
        return ready
    }

    private fun appVersion(context: Context): Long {
        val info = if (Build.VERSION.SDK_INT >= 33) {
            context.packageManager.getPackageInfo(context.packageName, PackageManager.PackageInfoFlags.of(0))
        } else {
            @Suppress("DEPRECATION")
            context.packageManager.getPackageInfo(context.packageName, 0)
        }
        return if (Build.VERSION.SDK_INT >= 28) info.longVersionCode else {
            @Suppress("DEPRECATION")
            info.versionCode.toLong()
        }
    }
}
