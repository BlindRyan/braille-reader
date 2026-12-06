package io.github.blindryan.braillereader

import kotlin.math.abs
import kotlin.math.hypot

enum class Cue { DARK_ASK, DARK, FLASH_AUTO, CLOSER, BACK, TILT, GLARE, HOLD, FOUND, NONE_FOUND }

/**
 * Decides what (if anything) to tell the user about aiming the camera.
 * Deliberately quiet: one cue at a time, each cue rate-limited, nothing said while
 * things are going well.
 */
class Guidance {
    data class Decision(val cue: Cue?, val capture: Boolean, val darkActive: Boolean, val status: String)

    // Tuning values (fractions of frame width for spacing).
    private val darkLevel = 40f
    private val brightAgain = 60f
    private val minDots = 18
    private val minSpacing = 0.011f
    private val maxSpacing = 0.06f
    private val glareLimit = 0.02f
    private val weakContrast = 4.5f

    private var darkEpisode = false
    private var brightSince = 0L
    private val lastCue = mutableMapOf<Cue, Long>()
    private var prev: FrameStats? = null
    private var stable = 0
    private var hadBraille = false
    private var noBrailleSince = 0L
    private var unstableSince = 0L

    /** False right after a picture is taken, until the scene changes. */
    var armed = true
        private set
    private var armedCenter: Pair<Float, Float>? = null
    private var lostSince = 0L

    fun disarm(at: FrameStats?) {
        armed = false
        armedCenter = at?.let { it.centerX to it.centerY }
        lostSince = 0L
        stable = 0
    }

    fun rearm() {
        armed = true
        armedCenter = null
    }

    private fun allowed(cue: Cue, now: Long, gapMs: Long): Boolean {
        val t = lastCue[cue] ?: 0L
        if (now - t < gapMs) return false
        lastCue[cue] = now
        return true
    }

    fun update(
        s: FrameStats,
        now: Long,
        torchOn: Boolean,
        flashMode: FlashMode,
        detailed: Boolean,
        autoCapture: Boolean,
        live: Boolean,
    ): Decision {
        // --- light
        if (s.brightness < darkLevel && !torchOn) {
            brightSince = 0L
            if (!darkEpisode) {
                darkEpisode = true
                val cue = when (flashMode) {
                    FlashMode.ASK -> Cue.DARK_ASK
                    FlashMode.AUTO -> Cue.FLASH_AUTO
                    FlashMode.NEVER -> Cue.DARK
                }
                return Decision(cue, false, flashMode == FlashMode.ASK, "Too dark")
            }
            return Decision(null, false, flashMode == FlashMode.ASK, "Too dark")
        }
        if (darkEpisode) {
            if (torchOn) {
                darkEpisode = false
            } else if (s.brightness > brightAgain) {
                if (brightSince == 0L) brightSince = now
                if (now - brightSince > 2000) darkEpisode = false
            }
        }
        val darkActive = darkEpisode && !torchOn && flashMode == FlashMode.ASK

        val found = s.dotCount >= minDots && s.dotSpacing > 0f
        // --- re-arm after a capture once the page moves or goes away
        if (!armed) {
            if (!found) {
                if (lostSince == 0L) lostSince = now
                if (now - lostSince > 1500) rearm()
            } else {
                lostSince = 0L
                val c = armedCenter
                if (c != null && hypot(s.centerX - c.first, s.centerY - c.second) > 0.25f) rearm()
            }
        }

        if (!found) {
            prev = null
            stable = 0
            if (hadBraille || noBrailleSince == 0L) noBrailleSince = now
            hadBraille = false
            if (!live && now - noBrailleSince > 6000 && allowed(Cue.NONE_FOUND, now, 10000)) {
                return Decision(Cue.NONE_FOUND, false, darkActive, "No braille found")
            }
            return Decision(null, false, darkActive, "Looking for braille")
        }

        var cue: Cue? = null
        if (!hadBraille) {
            hadBraille = true
            cue = Cue.FOUND
        }

        // --- glare, distance, shadows
        if (s.glare > glareLimit && allowed(Cue.GLARE, now, 6000)) cue = Cue.GLARE
        val sizeOk = s.dotSpacing in minSpacing..maxSpacing
        if (s.dotSpacing < minSpacing && allowed(Cue.CLOSER, now, 3000)) cue = Cue.CLOSER
        if (s.dotSpacing > maxSpacing && allowed(Cue.BACK, now, 3000)) cue = Cue.BACK
        if (sizeOk && s.contrast < weakContrast && allowed(Cue.TILT, now, 8000)) cue = cue ?: Cue.TILT

        // --- steadiness
        val p = prev
        val steady = p != null &&
            hypot(s.centerX - p.centerX, s.centerY - p.centerY) < 0.04f &&
            abs(s.dotSpacing - p.dotSpacing) / s.dotSpacing < 0.12f
        prev = s
        stable = if (steady) stable + 1 else 0
        if (sizeOk && !steady) {
            if (unstableSince == 0L) unstableSince = now
            if (now - unstableSince > 2500 && cue == null && allowed(Cue.HOLD, now, 6000)) cue = Cue.HOLD
        } else {
            unstableSince = 0L
        }

        val capture = !live && autoCapture && armed && sizeOk && stable >= 3 && !darkActive
        val status = when {
            s.dotSpacing < minSpacing -> "Move closer"
            s.dotSpacing > maxSpacing -> "Move back"
            !steady -> "Hold steady"
            else -> "Braille found"
        }
        return Decision(cue, capture, darkActive, status)
    }
}
