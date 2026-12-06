package io.github.blindryan.braillereader

import java.nio.ByteBuffer

/** Result of reading braille. */
data class ReadOutcome(
    val text: String,
    val braille: String,
    val contracted: Boolean,
    val upsideDown: Boolean,
    val backSide: Boolean,
    val score: Float,
    val cells: Int,
) {
    companion object {
        fun from(a: Array<String>) = ReadOutcome(
            text = a[0].trim(),
            braille = a[1],
            contracted = a[2] == "1",
            upsideDown = a[3] == "1",
            backSide = a[4] == "1",
            score = a[5].toFloatOrNull() ?: 0f,
            cells = a[6].toIntOrNull() ?: 0,
        )
    }
}

/** Quick per-frame numbers used for camera guidance. */
data class FrameStats(
    val brightness: Float,
    val glare: Float,
    val dotCount: Int,
    val dotSpacing: Float,
    val contrast: Float,
    val sharpness: Float,
    val left: Float,
    val top: Float,
    val right: Float,
    val bottom: Float,
) {
    val centerX get() = (left + right) / 2
    val centerY get() = (top + bottom) / 2

    companion object {
        fun from(v: FloatArray) = FrameStats(v[0], v[1], v[2].toInt(), v[3], v[4], v[5], v[6], v[7], v[8], v[9])
    }
}

object NativeBridge {
    init {
        System.loadLibrary("brailleread")
    }

    private external fun nativeInit(tablesDir: String, wordsFile: String): Boolean
    private external fun nativeRead(gray: ByteArray, width: Int, height: Int, grade: Int): Array<String>
    private external fun nativeReadPlane(plane: ByteBuffer, width: Int, height: Int, rowStride: Int, grade: Int): Array<String>
    private external fun nativeAnalyze(plane: ByteBuffer, width: Int, height: Int, rowStride: Int): FloatArray

    fun init(tablesDir: String, wordsFile: String) = nativeInit(tablesDir, wordsFile)
    fun read(gray: ByteArray, width: Int, height: Int, grade: Grade) =
        ReadOutcome.from(nativeRead(gray, width, height, grade.ordinal))

    fun readPlane(plane: ByteBuffer, width: Int, height: Int, rowStride: Int, grade: Grade) =
        ReadOutcome.from(nativeReadPlane(plane, width, height, rowStride, grade.ordinal))

    fun analyze(plane: ByteBuffer, width: Int, height: Int, rowStride: Int) =
        FrameStats.from(nativeAnalyze(plane, width, height, rowStride))
}
