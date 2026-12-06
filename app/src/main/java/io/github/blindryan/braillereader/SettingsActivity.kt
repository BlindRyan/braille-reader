package io.github.blindryan.braillereader

import android.os.Bundle
import android.widget.CheckBox
import android.widget.RadioGroup
import androidx.activity.ComponentActivity

class SettingsActivity : ComponentActivity() {
    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        setContentView(R.layout.activity_settings)
        val prefs = Prefs(this)

        val gradeIds = listOf(R.id.gradeAuto, R.id.gradeContracted, R.id.gradeUncontracted)
        val flashIds = listOf(R.id.flashAsk, R.id.flashAuto, R.id.flashNever)
        val guideIds = listOf(R.id.guideSounds, R.id.guideShort, R.id.guideDetailed)

        val gradeGroup = findViewById<RadioGroup>(R.id.gradeGroup)
        val flashGroup = findViewById<RadioGroup>(R.id.flashGroup)
        val guideGroup = findViewById<RadioGroup>(R.id.guideGroup)
        gradeGroup.check(gradeIds[prefs.grade.ordinal])
        flashGroup.check(flashIds[prefs.flashMode.ordinal])
        guideGroup.check(guideIds[prefs.guideMode.ordinal])

        gradeGroup.setOnCheckedChangeListener { _, id ->
            gradeIds.indexOf(id).takeIf { it >= 0 }?.let { prefs.grade = Grade.entries[it] }
        }
        flashGroup.setOnCheckedChangeListener { _, id ->
            flashIds.indexOf(id).takeIf { it >= 0 }?.let { prefs.flashMode = FlashMode.entries[it] }
        }
        guideGroup.setOnCheckedChangeListener { _, id ->
            guideIds.indexOf(id).takeIf { it >= 0 }?.let { prefs.guideMode = GuideMode.entries[it] }
        }
        val auto = findViewById<CheckBox>(R.id.autoCapture)
        auto.isChecked = prefs.autoCapture
        auto.setOnCheckedChangeListener { _, checked -> prefs.autoCapture = checked }
    }
}
