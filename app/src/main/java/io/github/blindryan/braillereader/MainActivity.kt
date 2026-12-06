package io.github.blindryan.braillereader

import android.Manifest
import android.annotation.SuppressLint
import android.content.Intent
import android.content.pm.PackageManager
import android.graphics.BitmapFactory
import android.os.Bundle
import android.os.SystemClock
import android.view.GestureDetector
import android.view.MotionEvent
import android.view.View
import android.view.accessibility.AccessibilityNodeInfo
import android.widget.Button
import android.widget.TextView
import androidx.activity.ComponentActivity
import androidx.activity.result.contract.ActivityResultContracts
import androidx.camera.core.Camera
import androidx.camera.core.CameraSelector
import androidx.camera.core.ImageAnalysis
import androidx.camera.core.ImageCapture
import androidx.camera.core.ImageCaptureException
import androidx.camera.core.ImageProxy
import androidx.camera.core.Preview
import androidx.camera.core.resolutionselector.ResolutionSelector
import androidx.camera.core.resolutionselector.ResolutionStrategy
import androidx.camera.lifecycle.ProcessCameraProvider
import androidx.camera.view.PreviewView
import androidx.core.content.ContextCompat
import androidx.core.view.ViewCompat
import androidx.core.view.accessibility.AccessibilityNodeInfoCompat.AccessibilityActionCompat
import android.util.Size
import java.io.File
import java.util.concurrent.ExecutorService
import java.util.concurrent.Executors

class MainActivity : ComponentActivity() {

    private lateinit var prefs: Prefs
    private lateinit var speaker: Speaker
    private val guidance = Guidance()

    private lateinit var previewView: PreviewView
    private lateinit var status: TextView
    private lateinit var modeBtn: Button
    private lateinit var flashBtn: Button
    private lateinit var readBtn: Button
    private lateinit var permissionPanel: View

    private var camera: Camera? = null
    private var imageCapture: ImageCapture? = null
    private lateinit var analysisExecutor: ExecutorService
    private lateinit var captureExecutor: ExecutorService

    @Volatile private var engineReady = false
    @Volatile private var busy = false
    @Volatile private var liveMode = false
    @Volatile private var grade = Grade.AUTO
    @Volatile private var paused = false

    private var torchOn = false
    private var darkPromptActive = false
    private var lastStats: FrameStats? = null
    private var lastAnalyze = 0L
    private var lastLiveRead = 0L
    private var liveCandidate = ""
    private var liveSpoken = ""

    private val requestPermission =
        registerForActivityResult(ActivityResultContracts.RequestPermission()) { granted ->
            if (granted) {
                permissionPanel.visibility = View.GONE
                startCamera()
            } else {
                permissionPanel.visibility = View.VISIBLE
            }
        }

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        setContentView(R.layout.activity_main)
        prefs = Prefs(this)
        speaker = Speaker(this)
        analysisExecutor = Executors.newSingleThreadExecutor()
        captureExecutor = Executors.newSingleThreadExecutor()

        previewView = findViewById(R.id.preview)
        status = findViewById(R.id.status)
        modeBtn = findViewById(R.id.mode)
        flashBtn = findViewById(R.id.flash)
        readBtn = findViewById(R.id.readNow)
        permissionPanel = findViewById(R.id.permissionPanel)

        setupPreviewGestures()
        readBtn.setOnClickListener { takeSnapshot() }
        modeBtn.setOnClickListener { toggleMode() }
        flashBtn.setOnClickListener { setTorch(!torchOn, announce = true) }
        findViewById<Button>(R.id.settings).setOnClickListener {
            startActivity(Intent(this, SettingsActivity::class.java))
        }
        findViewById<Button>(R.id.allowCamera).setOnClickListener {
            requestPermission.launch(Manifest.permission.CAMERA)
        }

        captureExecutor.execute {
            engineReady = try {
                AssetInstaller.ensure(this)
            } catch (e: Throwable) {
                false
            }
            if (!engineReady) runOnUiThread { speaker.say("Braille engine failed to start.") }
        }

        if (ContextCompat.checkSelfPermission(this, Manifest.permission.CAMERA) == PackageManager.PERMISSION_GRANTED) {
            startCamera()
        } else {
            requestPermission.launch(Manifest.permission.CAMERA)
        }
    }

    override fun onResume() {
        super.onResume()
        paused = false
        liveMode = prefs.liveMode
        grade = prefs.grade
        updateButtons()
        updatePreviewAccessibility()
    }

    override fun onPause() {
        super.onPause()
        paused = true
        speaker.stop()
    }

    override fun onDestroy() {
        super.onDestroy()
        analysisExecutor.shutdown()
        captureExecutor.shutdown()
        speaker.shutdown()
    }

    // ---------------------------------------------------------------- camera

    private fun startCamera() {
        val future = ProcessCameraProvider.getInstance(this)
        future.addListener({
            val provider = future.get()
            val preview = Preview.Builder().build()
            preview.setSurfaceProvider(previewView.surfaceProvider)

            val analysis = ImageAnalysis.Builder()
                .setResolutionSelector(
                    ResolutionSelector.Builder()
                        .setResolutionStrategy(
                            ResolutionStrategy(
                                Size(1280, 960),
                                ResolutionStrategy.FALLBACK_RULE_CLOSEST_HIGHER_THEN_LOWER
                            )
                        )
                        .build()
                )
                .setBackpressureStrategy(ImageAnalysis.STRATEGY_KEEP_ONLY_LATEST)
                .setOutputImageFormat(ImageAnalysis.OUTPUT_IMAGE_FORMAT_YUV_420_888)
                .build()
            analysis.setAnalyzer(analysisExecutor) { image -> analyzeFrame(image) }

            val capture = ImageCapture.Builder()
                .setCaptureMode(ImageCapture.CAPTURE_MODE_MAXIMIZE_QUALITY)
                .setResolutionSelector(
                    ResolutionSelector.Builder()
                        .setResolutionStrategy(ResolutionStrategy.HIGHEST_AVAILABLE_STRATEGY)
                        .build()
                )
                .build()
            imageCapture = capture

            try {
                provider.unbindAll()
                camera = provider.bindToLifecycle(this, CameraSelector.DEFAULT_BACK_CAMERA, preview, analysis, capture)
                camera?.cameraInfo?.torchState?.observe(this) { state ->
                    torchOn = state == androidx.camera.core.TorchState.ON
                    updateButtons()
                }
            } catch (e: Exception) {
                speaker.say("Camera could not start.")
            }
        }, ContextCompat.getMainExecutor(this))
    }

    private fun analyzeFrame(image: ImageProxy) {
        try {
            val now = SystemClock.elapsedRealtime()
            if (!engineReady || busy || paused || now - lastAnalyze < 200) return
            lastAnalyze = now
            val plane = image.planes[0]
            val buf = plane.buffer
            val stats = NativeBridge.analyze(buf, image.width, image.height, plane.rowStride)
            runOnUiThread { onStats(stats) }
            if (liveMode && stats.dotCount >= 18 && now - lastLiveRead > 300) {
                lastLiveRead = now
                buf.rewind()
                val out = NativeBridge.readPlane(buf, image.width, image.height, plane.rowStride, grade)
                runOnUiThread { onLiveResult(out) }
            }
        } catch (_: Throwable) {
        } finally {
            image.close()
        }
    }

    // ---------------------------------------------------------------- guidance

    private fun onStats(s: FrameStats) {
        if (paused || busy) return
        lastStats = s
        val d = guidance.update(
            s, SystemClock.elapsedRealtime(), torchOn, prefs.flashMode,
            prefs.guideMode == GuideMode.DETAILED, prefs.autoCapture, liveMode
        )
        if (d.darkActive != darkPromptActive) {
            darkPromptActive = d.darkActive
            updatePreviewAccessibility()
        }
        if (!liveMode) status.text = d.status
        d.cue?.let { cue(it) }
        if (d.capture) takeSnapshot()
    }

    private fun cue(c: Cue) {
        val mode = prefs.guideMode
        when (c) {
            Cue.DARK_ASK -> {
                speaker.say(getString(R.string.camera_view_dark))
                previewView.performAccessibilityAction(AccessibilityNodeInfo.ACTION_ACCESSIBILITY_FOCUS, null)
            }
            Cue.DARK -> speaker.say("Too dark.")
            Cue.FLASH_AUTO -> setTorch(true, announce = true)
            Cue.FOUND -> speaker.tick()
            else -> when (mode) {
                GuideMode.SOUNDS -> when (c) {
                    Cue.CLOSER -> speaker.high()
                    Cue.BACK -> speaker.low()
                    Cue.TILT -> speaker.pip()
                    Cue.GLARE -> speaker.buzz()
                    else -> {}
                }
                GuideMode.SHORT -> speaker.say(
                    when (c) {
                        Cue.CLOSER -> "Closer"
                        Cue.BACK -> "Back"
                        Cue.TILT -> "Tilt"
                        Cue.GLARE -> "Glare"
                        Cue.HOLD -> "Hold"
                        Cue.NONE_FOUND -> "No braille"
                        else -> ""
                    }
                )
                GuideMode.DETAILED -> speaker.say(
                    when (c) {
                        Cue.CLOSER -> "Move closer."
                        Cue.BACK -> "Move back."
                        Cue.TILT -> "Tilt the phone so the light hits the dots from the side."
                        Cue.GLARE -> "Too much glare. Tilt slightly."
                        Cue.HOLD -> "Hold steady."
                        Cue.NONE_FOUND -> "No braille found yet."
                        else -> ""
                    }
                )
            }
        }
    }

    // ---------------------------------------------------------------- actions

    @SuppressLint("ClickableViewAccessibility")
    private fun setupPreviewGestures() {
        val detector = GestureDetector(this, object : GestureDetector.SimpleOnGestureListener() {
            override fun onDown(e: MotionEvent) = true
            override fun onDoubleTap(e: MotionEvent): Boolean {
                onPreviewActivated()
                return true
            }
        })
        previewView.setOnTouchListener { _, ev -> detector.onTouchEvent(ev) }
        // With TalkBack, a double-tap on the focused camera view arrives as a click.
        previewView.setOnClickListener { onPreviewActivated() }
    }

    private fun onPreviewActivated() {
        if (darkPromptActive) setTorch(true, announce = true) else takeSnapshot()
    }

    private fun updatePreviewAccessibility() {
        val desc = if (darkPromptActive) getString(R.string.camera_view_dark) else getString(R.string.camera_view)
        previewView.contentDescription = desc
        ViewCompat.replaceAccessibilityAction(
            previewView, AccessibilityActionCompat.ACTION_CLICK,
            if (darkPromptActive) "turn on flashlight" else "read now", null
        )
    }

    private fun setTorch(on: Boolean, announce: Boolean) {
        val cam = camera ?: return
        if (!cam.cameraInfo.hasFlashUnit()) {
            if (announce) speaker.say("No flashlight.")
            return
        }
        cam.cameraControl.enableTorch(on)
        torchOn = on
        if (on) darkPromptActive = false
        updateButtons()
        updatePreviewAccessibility()
        if (announce) speaker.say(if (on) "Flashlight on." else "Flashlight off.")
    }

    private fun toggleMode() {
        liveMode = !liveMode
        prefs.liveMode = liveMode
        liveCandidate = ""
        liveSpoken = ""
        updateButtons()
        speaker.say(if (liveMode) "Live mode." else "Snapshot mode.")
    }

    private fun updateButtons() {
        if (!::modeBtn.isInitialized) return
        modeBtn.text = getString(if (liveMode) R.string.mode_live else R.string.mode_snapshot)
        flashBtn.text = getString(if (torchOn) R.string.flash_on else R.string.flash_off)
    }

    // ---------------------------------------------------------------- snapshot

    private fun takeSnapshot() {
        val capture = imageCapture ?: return
        if (busy) return
        if (!engineReady) {
            speaker.say("Still starting. Try again in a moment.")
            return
        }
        busy = true
        guidance.disarm(lastStats)
        speaker.stop()
        speaker.shutterClick()
        status.text = "Reading…"
        capture.takePicture(captureExecutor, object : ImageCapture.OnImageCapturedCallback() {
            override fun onCaptureSuccess(image: ImageProxy) {
                val bytes = try {
                    val buf = image.planes[0].buffer
                    ByteArray(buf.remaining()).also { buf.get(it) }
                } finally {
                    image.close()
                }
                processJpeg(bytes)
            }

            override fun onError(exception: ImageCaptureException) {
                busy = false
                runOnUiThread { speaker.say("Camera error. Try again.") }
            }
        })
    }

    private fun processJpeg(bytes: ByteArray) {
        try {
            val dir = File(cacheDir, "captures").apply { mkdirs() }
            File(dir, "last.jpg").writeBytes(bytes)

            val bounds = BitmapFactory.Options().apply { inJustDecodeBounds = true }
            BitmapFactory.decodeByteArray(bytes, 0, bytes.size, bounds)
            val opts = BitmapFactory.Options().apply {
                inSampleSize = if (maxOf(bounds.outWidth, bounds.outHeight) > 4200) 2 else 1
            }
            val bmp = BitmapFactory.decodeByteArray(bytes, 0, bytes.size, opts)
                ?: throw IllegalStateException("decode")
            val w = bmp.width
            val h = bmp.height
            val gray = ByteArray(w * h)
            val row = IntArray(w)
            for (y in 0 until h) {
                bmp.getPixels(row, 0, w, 0, y, w, 1)
                val o = y * w
                for (x in 0 until w) {
                    val c = row[x]
                    gray[o + x] = (((c shr 16 and 0xFF) * 77 + (c shr 8 and 0xFF) * 150 + (c and 0xFF) * 29) shr 8).toByte()
                }
            }
            bmp.recycle()
            val out = NativeBridge.read(gray, w, h, grade)
            runOnUiThread {
                busy = false
                showResult(out)
            }
        } catch (e: Throwable) {
            runOnUiThread {
                busy = false
                speaker.say("Could not read the picture. Try again.")
            }
        }
    }

    private fun showResult(out: ReadOutcome) {
        if (out.text.isBlank() || out.cells < 2) {
            status.text = "No braille read"
            speaker.say("No braille read. Try again.")
            return
        }
        startActivity(
            Intent(this, ResultActivity::class.java)
                .putExtra(ResultActivity.EXTRA_TEXT, out.text)
                .putExtra(ResultActivity.EXTRA_BRAILLE, out.braille)
                .putExtra(ResultActivity.EXTRA_SCORE, out.score)
        )
    }

    // ---------------------------------------------------------------- live

    private fun onLiveResult(out: ReadOutcome) {
        if (!liveMode || paused) return
        if (out.text.isBlank() || out.score < 0.5f) return
        val key = out.text.lowercase().filter { it.isLetterOrDigit() }
        if (key.isEmpty()) return
        status.text = out.text
        if (key == liveCandidate && key != liveSpoken && !speaker.speaking) {
            liveSpoken = key
            speaker.say(out.text)
        }
        liveCandidate = key
    }
}
