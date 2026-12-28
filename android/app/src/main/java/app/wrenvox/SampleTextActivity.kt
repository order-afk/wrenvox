package app.wrenvox

import android.app.Activity
import android.content.Intent
import android.os.Bundle
import android.speech.tts.TextToSpeech

/** Turkish on every device, because the voice speaks nothing else. */
const val SAMPLE_TEXT = "İki yüz metre sonra sağa dönün."

/** Gives Android's settings the text for "Listen to an example". */
class SampleTextActivity : Activity() {
    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        setResult(TextToSpeech.LANG_AVAILABLE, Intent().putExtra(TextToSpeech.Engine.EXTRA_SAMPLE_TEXT, SAMPLE_TEXT))
        finish()
    }
}
