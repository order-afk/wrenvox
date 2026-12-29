package app.wrenvox

import android.os.Build
import android.os.Bundle
import android.os.Debug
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
import kotlin.concurrent.thread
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
 * Its synthesis takes longer than the pauses, so that every stop comes during it. Our own voice needs about 0.15 s
 * for each second of audio, and this is about 45 s. The longest sentence is the first: every clause of the Piper voice
 * begins with two chunks of 48 frames, and a short one ends before its first chunk of 64. On the T8 that chunk begins
 * after about 1.3 s, estimated from the numbers in the Phase 2 plan.
 */
private val LONG_TEXT = List(3) { SENTENCES.reversed() }.flatten().joinToString("\n")

/**
 * About 7 seconds with 6 frames for each phone, like the text of Phase 0. Our own voice speaks it without a pause
 * between two clauses, which would be audio that costs no time to compute.
 */
private val SEVEN_SECONDS = SENTENCES[3] + "\n" + SENTENCES[1]

private const val MEMORY_SAMPLE_MS = 200L

/**
 * How fast Wrenvox stops and begins to speak, measured through Android itself like by any other app.
 *
 * scripts/t8_phase2.sh runs [cancel] and [speak] on the tablet with the voice of [EngineContractTest] and writes their
 * rows to docs/measurements/t8-phase2.jsonl. scripts/t8_voice.sh runs [speak], [realTimeFactor] and [cancelAndMemory]
 * with our own voice and writes to t8-phase3a.jsonl. A voice with noise cannot be measured: no two of its runs are
 * equal, and all of them would count as leftover.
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

    /**
     * Stops a long text again and again. It is written to a file: aloud, a fast voice mostly waits in audioAvailable
     * until Android has played something. Android ends that wait before it calls onStop, so [Synthesizer.onStopped]
     * leaves out many of these stops, and the others say nothing about the engine.
     */
    @Test
    fun cancel() = measure("cancel") {
        val undisturbed = speakToEnd(TURN_RIGHT).samples()
        val file = File.createTempFile("cancel", ".wav", app.cacheDir)
        val stops = Collections.synchronizedList(ArrayList<Long>())
        app.onStopped = { stops += it }
        val pauses = Random(8)
        var leftover = 0
        try {
            for (round in 1..ROUNDS) {
                assertEquals(TextToSpeech.SUCCESS, tts.synthesizeToFile(LONG_TEXT, null, file, "long $round"))
                Thread.sleep(pauses.nextLong(MAX_PAUSE_MS + 1))
                // As if a TalkBack user swiped: the next text stops the one before. One for a file would wait for it.
                if (round % 10 != 0) assertEquals(TextToSpeech.SUCCESS, tts.stop())
                else if (!sameAudio(speakToEnd(TURN_RIGHT).samples(), undisturbed)) leftover++
            }
        } finally {
            file.delete()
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
     * Android stops the engine while 500 ms of audio are waiting to be played, so the time to speak a text aloud says
     * nothing about the speed. Writing it to a file does not wait.
     */
    @Test
    fun realTimeFactor() = measure("rtf", SEVEN_SECONDS) {
        speakToEnd(TURN_RIGHT)  // the first run after loading the voice does not count
        val file = File.createTempFile("rtf", ".wav", app.cacheDir)
        try {
            val speech = toEnd(SEVEN_SECONDS) { id -> tts.synthesizeToFile(SEVEN_SECONDS, null, file, id) }
            val audio = nanosOf(speech.pcm.size())
            putMs("audio_ms", audio)
            putRounded("rtf", (speech.pieces.last().arrived - speech.asked) / audio.toDouble())
        } finally {
            file.delete()
        }
    }

    /**
     * [cancel], and then a row with the memory of the process meanwhile. This test runs in it and is counted. If the
     * cancellations fail, the row of the memory has the same error.
     */
    @Test
    fun cancelAndMemory() {
        val base = Debug.getPss()  // in KB; nothing has asked for the voice yet
        var peak = base
        val sampler = thread(name = "memory") {
            try {
                while (true) {
                    peak = max(peak, Debug.getPss())
                    Thread.sleep(MEMORY_SAMPLE_MS)
                }
            } catch (_: InterruptedException) {
                // the end
            }
        }
        val cancelled = runCatching { cancel() }
        sampler.interrupt()
        sampler.join()  // from here on, `peak` can be read
        measure("memory") {
            putMb("base_mb", base)
            putMb("peak_mb", peak)
            putMb("peak_rss_mb", peakRssKb())
            cancelled.getOrThrow()
        }
    }

    /** The highest RSS since the process began. */
    private fun peakRssKb() = File("/proc/self/status").readLines().first { it.startsWith("VmHWM:") }
        .filter { it.isDigit() }.toLong()

    /**
     * Gives the script one row. It gets the beginning of the row before [run], because that is all there is if the
     * process dies.
     */
    private fun measure(mode: String, text: String? = null, run: JSONObject.() -> Unit) {
        val voice = File(app.getExternalFilesDir("voice"), "voice.tsv").readLines().map { it.split("\t") }
            .filter { it.size == 2 }.associate { (key, value) -> key to value }
        val name = when {
            voice["type"] != null -> voice["type"]
            voice["noise_scale"] == "0" && voice["noise_w"] == "0" -> "piper-no-noise"
            else -> "piper"
        }
        val row = JSONObject()
            .put("mode", mode)
            .put("ok", false)
            .put("error", JSONObject.NULL)
            .put("abi", (if (Process.is64Bit()) Build.SUPPORTED_64_BIT_ABIS else Build.SUPPORTED_32_BIT_ABIS).first())
            .put("threads", app.threads)
            .put("chunks", voice["chunks"])
            .put("voice", name)
            .putOpt("trained_steps", voice["trained_steps"]?.toLong())  // the Piper voice has none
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

    private fun JSONObject.putRounded(key: String, value: Double) = put(key, Math.round(value * 10_000) / 10_000.0)

    private fun JSONObject.putMs(key: String, nanos: Long) = putRounded(key, nanos / 1e6)

    private fun JSONObject.putMb(key: String, kb: Long) = putRounded(key, kb / 1024.0)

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

    private fun speakToEnd(text: String) =
        toEnd(text) { id -> tts.speak(text, TextToSpeech.QUEUE_FLUSH, null, id) }

    /** [request] asks Android for the audio of [text] and gives it the id. Returns when all of it is there. */
    private fun toEnd(text: String, request: (id: String) -> Int): Speech {
        val speech = Speech("to the end ${System.nanoTime()}")
        this.speech = speech
        speech.asked = System.nanoTime()
        assertEquals(TextToSpeech.SUCCESS, request(speech.id))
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
