package io.github.blindryan.braillereader

import android.content.ClipData
import android.content.ClipboardManager
import android.content.Intent
import android.os.Bundle
import android.widget.Button
import android.widget.TextView
import androidx.activity.ComponentActivity
import androidx.core.content.FileProvider
import java.io.File

class ResultActivity : ComponentActivity() {

    companion object {
        const val EXTRA_TEXT = "text"
        const val EXTRA_BRAILLE = "braille"
        const val EXTRA_SCORE = "score"
    }

    private lateinit var speaker: Speaker
    private lateinit var speakBtn: Button
    private var text = ""
    private var braille = ""
    private var showingBraille = false

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        setContentView(R.layout.activity_result)
        text = intent.getStringExtra(EXTRA_TEXT) ?: ""
        braille = intent.getStringExtra(EXTRA_BRAILLE) ?: ""
        val score = intent.getFloatExtra(EXTRA_SCORE, 1f)

        val textView = findViewById<TextView>(R.id.text)
        textView.text = text
        speaker = Speaker(this)
        speakBtn = findViewById(R.id.speak)
        speaker.onDone = { runOnUiThread { speakBtn.setText(R.string.read_again) } }

        speakBtn.setOnClickListener {
            if (speaker.speaking) {
                speaker.stop()
                speakBtn.setText(R.string.read_again)
            } else {
                speaker.say(text)
                speakBtn.setText(R.string.stop)
            }
        }
        findViewById<Button>(R.id.scanAgain).setOnClickListener { finish() }
        findViewById<Button>(R.id.copy).setOnClickListener {
            val cm = getSystemService(CLIPBOARD_SERVICE) as ClipboardManager
            cm.setPrimaryClip(ClipData.newPlainText("Braille text", text))
            speaker.say(getString(R.string.copied))
        }
        findViewById<Button>(R.id.share).setOnClickListener {
            startActivity(Intent.createChooser(Intent(Intent.ACTION_SEND).setType("text/plain").putExtra(Intent.EXTRA_TEXT, text), null))
        }
        val toggle = findViewById<Button>(R.id.toggleBraille)
        toggle.setOnClickListener {
            showingBraille = !showingBraille
            textView.text = if (showingBraille) braille else text
            toggle.setText(if (showingBraille) R.string.show_text else R.string.show_braille)
        }
        findViewById<Button>(R.id.sharePhoto).setOnClickListener { sharePhoto() }

        // Speak straight away; flag doubtful readings with one word.
        speaker.say(if (score < 0.4f) "Unclear. $text" else text)
    }

    private fun sharePhoto() {
        val f = File(File(cacheDir, "captures"), "last.jpg")
        if (!f.exists()) return
        val uri = FileProvider.getUriForFile(this, "$packageName.files", f)
        val send = Intent(Intent.ACTION_SEND)
            .setType("image/jpeg")
            .putExtra(Intent.EXTRA_STREAM, uri)
            .putExtra(Intent.EXTRA_TEXT, "Braille Reader read: $text")
            .addFlags(Intent.FLAG_GRANT_READ_URI_PERMISSION)
        startActivity(Intent.createChooser(send, null))
    }

    override fun onDestroy() {
        super.onDestroy()
        speaker.shutdown()
    }
}
