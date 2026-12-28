package app.wrenvox

import android.app.Activity
import android.app.Instrumentation.ActivityResult
import android.content.Context
import android.content.Intent
import android.content.pm.PackageManager
import android.media.AudioFormat
import android.speech.tts.TextToSpeech
import android.speech.tts.TextToSpeech.Engine
import android.speech.tts.UtteranceProgressListener
import android.widget.TextView
import androidx.test.core.app.ActivityScenario
import androidx.test.platform.app.InstrumentationRegistry
import java.io.ByteArrayOutputStream
import java.util.Locale
import java.util.concurrent.LinkedBlockingQueue
import java.util.concurrent.TimeUnit
import org.junit.After
import org.junit.Assert.assertEquals
import org.junit.Assert.assertNotEquals
import org.junit.Assert.assertTrue
import org.junit.Before
import org.junit.Test
import org.xmlpull.v1.XmlPullParser

/** Like any other app, but with Wrenvox also if another engine is chosen in Android's settings. */
internal fun connectToWrenvox(context: Context): TextToSpeech {
    val status = LinkedBlockingQueue<Int>()
    val tts = TextToSpeech(context, { status.add(it) }, context.packageName)
    assertEquals(TextToSpeech.SUCCESS, status.poll(30, TimeUnit.SECONDS))
    // Android connects to another engine without an error if it does not find this one.
    assertTrue("Android does not list the engine", tts.engines.any { it.name == context.packageName })
    return tts
}

/** Returns the engine when the voice is loaded. */
internal fun awaitVoice(context: Context): SpeechEngine {
    val voice = (context.applicationContext as WrenvoxApp).voice
    voice.prepare()  // again if there was no voice when the service started
    while (true) {
        when (val state = voice.state) {
            VoiceState.Loading -> Thread.sleep(10)
            is VoiceState.Ready -> return state.engine
            is VoiceState.Failed -> throw AssertionError("no voice: ${state.message}")
        }
    }
}

/**
 * What other apps and Android's settings get from Wrenvox, through Android itself.
 *
 * [speaks] needs a voice on the device that `python tools/prepare_piper_voice.py --out DIR --no-noise` has written. The
 * settings screen shows where to put it.
 */
class EngineContractTest {
    private val context: Context = InstrumentationRegistry.getInstrumentation().targetContext
    private val turkish = Locale.forLanguageTag("tr-TR")
    private lateinit var tts: TextToSpeech

    @Before
    fun connect() {
        tts = connectToWrenvox(context)
    }

    @After
    fun disconnect() = tts.shutdown()

    @Test
    fun supportsOnlyTurkish() {
        assertEquals(TextToSpeech.LANG_COUNTRY_AVAILABLE, tts.setLanguage(turkish))
        assertEquals(TextToSpeech.LANG_AVAILABLE, tts.setLanguage(Locale.forLanguageTag("tr")))
        assertEquals(TextToSpeech.LANG_NOT_SUPPORTED, tts.setLanguage(Locale.US))
    }

    @Test
    fun hasExactlyOneVoice() {
        val voice = tts.voices.single()
        assertEquals("tr-TR", voice.name)
        assertEquals(turkish, voice.locale)
        assertEquals(TextToSpeech.SUCCESS, tts.setVoice(voice))
        assertEquals("tr-TR", tts.voice.name)
    }

    @Test
    fun speaks() {
        awaitVoice(context)
        val format = LinkedBlockingQueue<List<Int>>()
        val audio = ByteArrayOutputStream()
        val end = LinkedBlockingQueue<String>()
        tts.setOnUtteranceProgressListener(object : UtteranceProgressListener() {
            override fun onStart(id: String) = Unit

            override fun onBeginSynthesis(id: String, sampleRate: Int, encoding: Int, channels: Int) {
                format.add(listOf(sampleRate, encoding, channels))
            }

            override fun onAudioAvailable(id: String, pcm: ByteArray) = audio.write(pcm)

            override fun onDone(id: String) {
                end.add("done $id")
            }

            override fun onStop(id: String, interrupted: Boolean) {
                end.add("stopped $id")
            }

            override fun onError(id: String, code: Int) {
                end.add("error $code $id")
            }

            @Deprecated("Android calls the one with a code")
            override fun onError(id: String) = Unit
        })
        assertTrue(tts.setLanguage(turkish) >= TextToSpeech.LANG_AVAILABLE)
        assertEquals(TextToSpeech.SUCCESS, tts.speak("Sağa dönün.", TextToSpeech.QUEUE_FLUSH, null, "turn"))

        assertEquals("done turn", end.poll(2, TimeUnit.MINUTES))
        assertEquals(listOf(22050, AudioFormat.ENCODING_PCM_16BIT, 1), format.single())
        val seconds = audio.size() / 2 / 22050.0
        assertTrue("$seconds s of audio", seconds in 0.4..2.0)
        assertTrue("only silence", audio.toByteArray().any { it.toInt() != 0 })
    }

    /** Android's settings enable "Listen to an example" only if this names the language of the device in this form. */
    @Test
    fun voiceDataIsComplete() {
        val result = ask(Engine.ACTION_CHECK_TTS_DATA)
        assertEquals(Engine.CHECK_VOICE_DATA_PASS, result.resultCode)
        assertEquals(listOf("tur-TUR"), result.resultData.getStringArrayListExtra(Engine.EXTRA_AVAILABLE_VOICES))
        assertEquals(emptyList<String>(), result.resultData.getStringArrayListExtra(Engine.EXTRA_UNAVAILABLE_VOICES))
    }

    @Test
    fun hasASampleText() {
        val result = ask(Engine.ACTION_GET_SAMPLE_TEXT)
        assertEquals(TextToSpeech.LANG_AVAILABLE, result.resultCode)
        assertEquals("İki yüz metre sonra sağa dönün.", result.resultData.getStringExtra(Engine.EXTRA_SAMPLE_TEXT))
    }

    private fun ask(action: String): ActivityResult =
        ActivityScenario.launchActivityForResult<Activity>(Intent(action).setPackage(context.packageName))
            .use { it.result }

    /** Like Android's settings, which take the class name from the meta-data of the service as it is. */
    @Test
    fun androidFindsTheSettingsScreen() {
        val service = context.packageManager.resolveService(
            Intent(Engine.INTENT_ACTION_TTS_SERVICE).setPackage(context.packageName),
            PackageManager.MATCH_DEFAULT_ONLY or PackageManager.GET_META_DATA,
        )!!.serviceInfo
        val name = service.loadXmlMetaData(context.packageManager, Engine.SERVICE_META_DATA).use { xml ->
            while (xml.next() != XmlPullParser.START_TAG) continue
            assertEquals("tts-engine", xml.name)
            xml.getAttributeValue("http://schemas.android.com/apk/res/android", "settingsActivity")
        }
        val intent = Intent().setClassName(context.packageName, name)
        ActivityScenario.launch<Activity>(intent).use { scenario ->
            scenario.onActivity { assertNotEquals("", it.findViewById<TextView>(R.id.voice_state).text.toString()) }
        }
    }
}
