package app.wrenvox

import android.app.Activity
import android.content.ActivityNotFoundException
import android.content.Intent
import android.os.Bundle
import android.provider.Settings
import android.speech.tts.TextToSpeech
import android.widget.Button
import android.widget.EditText
import android.widget.TextView
import java.util.Locale

/** Shows whether the voice is ready, and speaks a text. It opens from the launcher and from Android's settings. */
class SettingsActivity : Activity() {
    private val voice get() = (application as WrenvoxApp).voice
    private lateinit var stateView: TextView
    private lateinit var tts: TextToSpeech
    private var shown: VoiceState? = null

    private val update = object : Runnable {
        override fun run() {
            show(voice.state)
            stateView.postDelayed(this, 250)
        }
    }

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        setContentView(R.layout.settings)
        stateView = findViewById(R.id.voice_state)
        val text = findViewById<EditText>(R.id.text)
        if (savedInstanceState == null) text.setText(SAMPLE_TEXT)

        // Through Android like any other app, but with Wrenvox also if another engine is chosen in Android's settings.
        val speak = findViewById<Button>(R.id.speak)
        tts = TextToSpeech(this, { status -> speak.isEnabled = status == TextToSpeech.SUCCESS }, packageName)
        speak.setOnClickListener {
            tts.language = Locale.forLanguageTag(Turkish.VOICE)
            // As a string: the engine is in this process and would see how the user goes on typing.
            tts.speak(text.text.toString(), TextToSpeech.QUEUE_FLUSH, null, "settings")
        }
        findViewById<Button>(R.id.system_settings).setOnClickListener { openSystemSettings() }
    }

    override fun onResume() {
        super.onResume()
        voice.prepare()  // again if there was no voice before
        update.run()
    }

    override fun onPause() {
        super.onPause()
        stateView.removeCallbacks(update)
    }

    override fun onDestroy() {
        tts.shutdown()
        super.onDestroy()
    }

    private fun show(state: VoiceState) {
        if (state === shown) return  // a new text would undo the selection of the command
        shown = state
        stateView.text = when (state) {
            VoiceState.Loading -> getString(R.string.voice_loading)
            is VoiceState.Ready -> getString(R.string.voice_ready)
            is VoiceState.Failed -> getString(
                R.string.voice_failed, state.message,
                "adb push bench/out/voice/. /sdcard/Android/data/$packageName/files/voice/",
            )
        }
    }

    private fun openSystemSettings() = try {
        startActivity(Intent("com.android.settings.TTS_SETTINGS"))  // the SDK has no constant for it
    } catch (_: ActivityNotFoundException) {
        startActivity(Intent(Settings.ACTION_SETTINGS))
    }
}
