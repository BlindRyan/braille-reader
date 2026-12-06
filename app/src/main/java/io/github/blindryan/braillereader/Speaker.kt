package io.github.blindryan.braillereader

import android.content.Context
import android.media.AudioAttributes
import android.media.AudioManager
import android.media.MediaActionSound
import android.media.ToneGenerator
import android.os.Build
import android.os.VibrationEffect
import android.os.Vibrator
import android.os.VibratorManager
import android.speech.tts.TextToSpeech
import android.speech.tts.UtteranceProgressListener
import java.util.Locale

/** Speech, short sounds and vibration. */
class Speaker(context: Context) : TextToSpeech.OnInitListener {
    private val tts = TextToSpeech(context.applicationContext, this)
    private var ready = false
    private var pending: String? = null
    private val tones = try {
        ToneGenerator(AudioManager.STREAM_MUSIC, 60)
    } catch (e: RuntimeException) {
        null
    }
    private val shutter = MediaActionSound().apply { load(MediaActionSound.SHUTTER_CLICK) }
    private val vibrator: Vibrator? = if (Build.VERSION.SDK_INT >= 31) {
        (context.getSystemService(Context.VIBRATOR_MANAGER_SERVICE) as? VibratorManager)?.defaultVibrator
    } else {
        @Suppress("DEPRECATION")
        context.getSystemService(Context.VIBRATOR_SERVICE) as? Vibrator
    }

    @Volatile
    var speaking = false
        private set
    var onDone: (() -> Unit)? = null

    override fun onInit(status: Int) {
        if (status != TextToSpeech.SUCCESS) return
        tts.language = Locale.getDefault()
        tts.setAudioAttributes(
            AudioAttributes.Builder()
                .setUsage(AudioAttributes.USAGE_ASSISTANCE_ACCESSIBILITY)
                .setContentType(AudioAttributes.CONTENT_TYPE_SPEECH)
                .build()
        )
        tts.setOnUtteranceProgressListener(object : UtteranceProgressListener() {
            override fun onStart(utteranceId: String?) {
                speaking = true
            }

            override fun onDone(utteranceId: String?) {
                speaking = false
                onDone?.invoke()
            }

            @Deprecated("Deprecated in Java")
            override fun onError(utteranceId: String?) {
                speaking = false
            }

            override fun onStop(utteranceId: String?, interrupted: Boolean) {
                speaking = false
            }
        })
        ready = true
        pending?.let { say(it) }
        pending = null
    }

    fun say(text: String, flush: Boolean = true) {
        if (text.isBlank()) return
        if (!ready) {
            pending = text
            return
        }
        tts.speak(text, if (flush) TextToSpeech.QUEUE_FLUSH else TextToSpeech.QUEUE_ADD, null, "u" + System.nanoTime())
    }

    fun stop() {
        pending = null
        if (ready) tts.stop()
        speaking = false
    }

    fun tick() = tones?.startTone(ToneGenerator.TONE_PROP_BEEP, 60)
    fun high() = tones?.startTone(ToneGenerator.TONE_PROP_ACK, 120)
    fun low() = tones?.startTone(ToneGenerator.TONE_PROP_NACK, 150)
    fun pip() = tones?.startTone(ToneGenerator.TONE_CDMA_PIP, 150)
    fun buzz() = tones?.startTone(ToneGenerator.TONE_SUP_ERROR, 150)

    fun shutterClick() {
        shutter.play(MediaActionSound.SHUTTER_CLICK)
        vibrate(40)
    }

    fun vibrate(ms: Long) {
        try {
            vibrator?.vibrate(VibrationEffect.createOneShot(ms, VibrationEffect.DEFAULT_AMPLITUDE))
        } catch (_: Exception) {
        }
    }

    fun shutdown() {
        tts.stop()
        tts.shutdown()
        tones?.release()
        shutter.release()
    }
}
