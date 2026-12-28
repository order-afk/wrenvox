package app.wrenvox

import android.os.Build
import android.os.Bundle
import android.os.Process
import android.speech.tts.TextToSpeech
import android.speech.tts.UtteranceProgressListener
import androidx.test.platform.app.InstrumentationRegistry
import java.io.ByteArrayOutputStream
import java.io.File
import java.nio.ByteBuffer
import java.nio.ByteOrder
import java.util.Collections
import java.util.Locale
import java.util.concurrent.LinkedBlockingQueue
import java.util.concurrent.TimeUnit
import kotlin.math.max
import kotlin.random.Random
import org.json.JSONObject
import org.junit.After
import org.junit.Assert.assertEquals
import org.junit.Assert.assertTrue
import org.junit.Test

private const val ROUNDS = 200

/** Some stops are not measured: Synthesizer.onStopped says why, and one can come before Android begins the request. */
private const val MIN_MEASURED = 150

/** Long enough for a stop during a 64-frame chunk, which takes the longest to stop. See [LONG_TEXT]. */
private const val MAX_PAUSE_MS = 2000L

private const val TURN_RIGHT = "Sağa dönün."

/** From the golden set, from short to long. */
private val SENTENCES = listOf(
    TURN_RIGHT,
    "250 metre sonra kavşağa girin.",
    "Yedi yüz metre sonra Sağa keskin dönün.",
    "Üç yüz metre sonra 1453. Sokak yönünde Sağa dönün",
    "800 m sonra 3. çıkıştan çıkın, ardından sağ şeritte kalın.",
)

/**
 * Much longer than the pauses, so that every stop comes during the synthesis. The longest sentence is the first: every
 * clause begins with two chunks of 48 frames, and a short one ends before its first chunk of 64. On the T8 that chunk
 * begins after about 1.3 s, estimated from the numbers in the Phase 2 plan.
 */
private val LONG_TEXT = SENTENCES.reversed().joinToString("\n")

/**
 * How fast Wrenvox stops and begins to speak, measured through Android itself like by any other app.
 *
 * scripts/t8_phase2.sh runs it on the tablet and writes its rows to docs/measurements/t8-phase2.jsonl. It needs the
 * voice of [EngineContractTest]: with noise no two runs are equal, and all of them would count as leftover.
 */
class T8Test {
    private val instrumentation = InstrumentationRegistry.getInstrumentation()
    private val app = instrumentation.targetContext.applicationContext as WrenvoxApp

    // Connects during the first measurement, so that an error or a crash while the voice is loading has a row too.
    private val connection = lazy {
        connectToWrenvox(app).also {
            sampleRate = awaitVoice(app).sampleRate
            assertTrue(it.setLanguage(Locale.forLanguageTag("tr-TR")) >= TextToSpeech.LANG_AVAILABLE)
            it.setOnUtteranceProgressListener(listener)
        }
    }
    private val tts by connection
    private var sampleRate = 0

    @Volatile
    private var speech = Speech("")

    @After
    fun disconnect() {
        app.onStopped = null
        if (connection.isInitialized()) tts.shutdown()
    }

    /** Like a TalkBack user who swipes: the next text stops the one before. */
    @Test
    fun cancel() = measure("cancel") {
        val undisturbed = speakToEnd(TURN_RIGHT).samples()
        val stops = Collections.synchronizedList(ArrayList<Long>())
        app.onStopped = { stops += it }
        val pauses = Random(8)
        var leftover = 0
        for (round in 1..ROUNDS) {
            assertEquals(TextToSpeech.SUCCESS, tts.speak(LONG_TEXT, TextToSpeech.QUEUE_FLUSH, null, "long $round"))
            Thread.sleep(pauses.nextLong(MAX_PAUSE_MS + 1))
            if (round % 10 == 0 && !sameAudio(speakToEnd(TURN_RIGHT).samples(), undisturbed)) leftover++
        }
        // The last text was spoken to its end, so the synthesis thread has reported every stop.
        val sorted = stops.sorted()
        put("rounds", ROUNDS)
        put("measured", sorted.size)
        if (sorted.isNotEmpty()) {
            // As in wvbench: the median, and the smallest value that at least 95% of the values do not exceed.
            putMs("stop_p50_ms", (sorted[(sorted.size - 1) / 2] + sorted[sorted.size / 2]) / 2)
            putMs("stop_p95_ms", sorted[(sorted.size * 95 + 99) / 100 - 1])
            putMs("stop_max_ms", sorted.last())
        }
        put("leftover", leftover)
        check(sorted.size >= MIN_MEASURED) { "only ${sorted.size} of $ROUNDS stops were measured" }
    }

    @Test
    fun speak() = SENTENCES.forEachIndexed { i, text ->
        measure("speak", text) {
            if (i == 0) speakToEnd(text)  // as in Phase 0, the first run after loading the voice does not count
            val speech = speakToEnd(text)
            putMs("audio_ms", nanosOf(speech.pcm.size()))
            putMs("first_audio_ms", speech.pieces.first().arrived - speech.asked)
            putMs("total_ms", speech.ended - speech.asked)  // until Android has played everything
            putMs("longest_gap_ms", longestGap(speech.pieces))
        }
    }

    /**
     * Gives the script one row. It gets the beginning of the row before [run], because that is all there is if the
     * process dies.
     */
    private fun measure(mode: String, text: String? = null, run: JSONObject.() -> Unit) {
        val voice = File(app.getExternalFilesDir("voice"), "voice.tsv").readLines().map { it.split("\t") }
            .filter { it.size == 2 }.associate { (key, value) -> key to value }
        val noise = voice["noise_scale"] != "0" || voice["noise_w"] != "0"
        val row = JSONObject()
            .put("mode", mode)
            .put("ok", false)
            .put("error", JSONObject.NULL)
            .put("abi", (if (Process.is64Bit()) Build.SUPPORTED_64_BIT_ABIS else Build.SUPPORTED_32_BIT_ABIS).first())
            .put("threads", app.threads)
            .put("chunks", voice["chunks"])
            .put("voice", if (noise) "piper" else "piper-no-noise")
            .putOpt("text", text)
        send("t8_begin", row)
        try {
            row.run()
            row.put("ok", true)
        } catch (e: Throwable) {
            row.put("error", e.message ?: e.toString())
            throw e
        } finally {
            send("t8_row", row)
        }
    }

    /** `am instrument` prints it at once as "INSTRUMENTATION_STATUS: key=row". */
    private fun send(key: String, row: JSONObject) =
        instrumentation.sendStatus(/* in progress */ 2, Bundle().apply { putString(key, row.toString()) })

    private fun JSONObject.putMs(key: String, nanos: Long) = put(key, Math.round(nanos / 100.0) / 10_000.0)

    private fun nanosOf(bytes: Int) = bytes / 2 * 1_000_000_000L / sampleRate

    /** The longest time that a piece came after the audio before it had run out, if the first one is heard at once. */
    private fun longestGap(pieces: List<Piece>): Long {
        var longest = 0L
        var end = pieces.first().arrived
        for (piece in pieces) {
            longest = max(longest, piece.arrived - end)
            end = max(end, piece.arrived) + nanosOf(piece.bytes)
        }
        return longest
    }

    /** The same length, and an SNR over 60 dB. More threads can round differently. */
    private fun sameAudio(audio: List<Short>, undisturbed: List<Short>): Boolean {
        if (audio.size != undisturbed.size) return false
        val signal = undisturbed.sumOf { it.toDouble() * it }
        val noise = audio.zip(undisturbed) { a, b -> (a - b).toDouble() * (a - b) }.sum()
        return signal > noise * 1e6
    }

    private fun speakToEnd(text: String): Speech {
        val speech = Speech("to the end ${System.nanoTime()}")
        this.speech = speech
        speech.asked = System.nanoTime()
        assertEquals(TextToSpeech.SUCCESS, tts.speak(text, TextToSpeech.QUEUE_FLUSH, null, speech.id))
        val end = speech.end.poll(1, TimeUnit.MINUTES) ?: "nothing within a minute"
        check(end == "onDone") { "\"$text\" ended with $end" }
        return speech
    }

    /** A text that is spoken to its end. [Synthesizer] runs in this process, so nothing delays these calls. */
    private class Speech(val id: String) {
        val pcm = ByteArrayOutputStream()
        val pieces = ArrayList<Piece>()
        val end = LinkedBlockingQueue<String>()
        var asked = 0L  // System.nanoTime(), like the other times
        var ended = 0L

        fun samples(): List<Short> {
            val samples = ByteBuffer.wrap(pcm.toByteArray()).order(ByteOrder.nativeOrder()).asShortBuffer()
            return List(samples.remaining()) { samples.get(it) }
        }

        fun end(how: String) {
            ended = System.nanoTime()
            end.add(how)
        }
    }

    private class Piece(val arrived: Long, val bytes: Int)

    private val listener = object : UtteranceProgressListener() {
        /** [speech], or null for a long text. */
        private fun speech(id: String) = speech.takeIf { it.id == id }

        override fun onStart(id: String) = Unit

        override fun onAudioAvailable(id: String, pcm: ByteArray) {
            val speech = speech(id) ?: return
            speech.pieces += Piece(System.nanoTime(), pcm.size)
            speech.pcm.write(pcm)
        }

        override fun onDone(id: String) {
            speech(id)?.end("onDone")
        }

        override fun onStop(id: String, interrupted: Boolean) {
            speech(id)?.end("onStop")
        }

        override fun onError(id: String, code: Int) {
            speech(id)?.end("onError($code)")
        }

        @Deprecated("Android calls the one with a code")
        override fun onError(id: String) = Unit
    }
}
