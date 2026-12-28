package app.wrenvox

import android.speech.tts.SynthesisCallback
import android.speech.tts.SynthesisRequest
import android.speech.tts.TextToSpeech
import android.speech.tts.TextToSpeechService
import android.speech.tts.Voice
import java.util.Locale

/** Wrenvox as a voice of Android. There is one voice, and it speaks every request, whatever language it asks for. */
class WrenvoxService : TextToSpeechService() {
    private lateinit var synthesizer: Synthesizer

    override fun onCreate() {
        val app = application as WrenvoxApp
        app.voice.prepare()
        synthesizer = Synthesizer(app.voice)
        synthesizer.onStopped = { app.onStopped?.invoke(it) }
        super.onCreate()
    }

    override fun onSynthesizeText(request: SynthesisRequest, callback: SynthesisCallback) =
        synthesizer.speak(request.charSequenceText, request.speechRate, callback)

    override fun onStop() = synthesizer.stop()

    override fun onIsLanguageAvailable(language: String?, country: String?, variant: String?) =
        Turkish.availability(language, country)

    // Nothing to load: onCreate has begun to load the only voice.
    override fun onLoadLanguage(language: String?, country: String?, variant: String?) =
        Turkish.availability(language, country)

    override fun onGetLanguage() = arrayOf("tur", "TUR", "")

    override fun onGetVoices() = listOf(
        Voice(
            Turkish.VOICE, Locale.forLanguageTag(Turkish.VOICE), Voice.QUALITY_NORMAL, Voice.LATENCY_NORMAL,
            /* requiresNetworkConnection = */ false, /* features = */ emptySet(),
        ),
    )

    override fun onGetDefaultVoiceNameFor(language: String?, country: String?, variant: String?) =
        if (Turkish.availability(language, country) >= TextToSpeech.LANG_AVAILABLE) Turkish.VOICE else null

    override fun onIsValidVoiceName(name: String?) =
        if (name == Turkish.VOICE) TextToSpeech.SUCCESS else TextToSpeech.ERROR

    override fun onLoadVoice(name: String?) = onIsValidVoiceName(name)
}
