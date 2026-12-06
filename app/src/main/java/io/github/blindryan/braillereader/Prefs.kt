package io.github.blindryan.braillereader

import android.content.Context

enum class Grade { AUTO, CONTRACTED, UNCONTRACTED }
enum class FlashMode { ASK, AUTO, NEVER }
enum class GuideMode { SOUNDS, SHORT, DETAILED }

class Prefs(context: Context) {
    private val sp = context.getSharedPreferences("settings", Context.MODE_PRIVATE)

    var grade: Grade
        get() = Grade.entries[sp.getInt("grade", 0).coerceIn(0, 2)]
        set(v) = sp.edit().putInt("grade", v.ordinal).apply()

    var flashMode: FlashMode
        get() = FlashMode.entries[sp.getInt("flash", 0).coerceIn(0, 2)]
        set(v) = sp.edit().putInt("flash", v.ordinal).apply()

    var guideMode: GuideMode
        get() = GuideMode.entries[sp.getInt("guide", 1).coerceIn(0, 2)]
        set(v) = sp.edit().putInt("guide", v.ordinal).apply()

    var autoCapture: Boolean
        get() = sp.getBoolean("autoCapture", true)
        set(v) = sp.edit().putBoolean("autoCapture", v).apply()

    var liveMode: Boolean
        get() = sp.getBoolean("live", false)
        set(v) = sp.edit().putBoolean("live", v).apply()

    var installedAssets: Long
        get() = sp.getLong("assetsVersion", -1)
        set(v) = sp.edit().putLong("assetsVersion", v).apply()
}
