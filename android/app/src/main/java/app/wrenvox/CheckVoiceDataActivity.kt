package app.wrenvox

import android.app.Activity
import android.content.Intent
import android.os.Bundle
import android.speech.tts.TextToSpeech.Engine

/**
 * Tells Android's settings which languages are installed. They enable "Listen to an example" only if the language of
 * the device is among them, written with three letters each.
 */
class CheckVoiceDataActivity : Activity() {
    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        val languages = Intent()
            .putStringArrayListExtra(Engine.EXTRA_AVAILABLE_VOICES, arrayListOf("tur-TUR"))
            .putStringArrayListExtra(Engine.EXTRA_UNAVAILABLE_VOICES, arrayListOf())
        setResult(Engine.CHECK_VOICE_DATA_PASS, languages)
        finish()
    }
}
