package app.wrenvox

import android.speech.tts.TextToSpeech.ERROR_NOT_INSTALLED_YET
import android.speech.tts.TextToSpeech.ERROR_SYNTHESIS
import java.io.IOException
import java.util.Collections
import java.util.concurrent.CountDownLatch
import java.util.concurrent.TimeUnit
import kotlin.concurrent.thread
import org.junit.Assert.assertArrayEquals
import org.junit.Assert.assertEquals
import org.junit.Assert.assertSame
import org.junit.Assert.assertTrue
import org.junit.Rule
import org.junit.Test
import org.junit.rules.Timeout

private const val TURN_RIGHT = "Sağa dönün."

/** What a request without a stop or an error calls, in this order. 2 is ENCODING_PCM_16BIT. */
private val SPOKEN = listOf(
    "resetCancel", "start 22050 2 1", "speak $TURN_RIGHT", "audio 4000", "audio 4000", "audio 2000", "done",
)

class SynthesizerTest {
    @get:Rule
    val timeout = Timeout(10, TimeUnit.SECONDS)  // for a request that waits forever

    private val events: MutableList<String> = Collections.synchronizedList(ArrayList())
    private val stops: MutableList<Long> = Collections.synchronizedList(ArrayList())
    private val engine = FakeEngine(events)
    private val callback = FakeCallback(events)

    private fun synthesizer(voice: SharedVoice) = Synthesizer(voice).apply { onStopped = { stops += it } }

    private fun readySynthesizer() = synthesizer(SharedVoice { engine }.apply { prepare() }.also { it.awaitLoaded() })

    private fun Synthesizer.speak(callback: FakeCallback) = speak(TURN_RIGHT, 100, callback)

    /** What Android does on a thread of its own when a client stops the request of [callback]. */
    private fun Synthesizer.stopLikeAndroid(callback: FakeCallback) = thread {
        callback.stopped = true
        stop()
    }.join()

    @Test
    fun `speaks in pieces that Android accepts`() {
        readySynthesizer().speak(callback)
        assertEquals(SPOKEN, events)
        assertArrayEquals(engine.audio, callback.audio.toByteArray())
        assertEquals(0, stops.size)
    }

    @Test
    fun `speech rate of Android is in percent`() {
        val synthesizer = readySynthesizer()
        for ((percent, rate) in listOf(100 to 1f, 250 to 2.5f, 5 to 0.05f)) {
            synthesizer.speak(TURN_RIGHT, percent, FakeCallback())
            assertEquals(rate, engine.rate, 0f)
        }
    }

    @Test
    fun `stop before the first line`() {
        val synthesizer = readySynthesizer()
        synthesizer.stopLikeAndroid(callback)
        synthesizer.speak(callback)
        // The question comes after the reset: a stop between the two would get no answer.
        assertEquals(listOf("cancel", "resetCancel", "start 22050 2 1"), events)
        assertEquals(1, stops.size)
    }

    @Test
    fun `audioAvailable returns an error`() {
        engine.beforePiece = { if (it == 4000) callback.stopped = true }
        readySynthesizer().speak(callback)
        assertEquals(SPOKEN.take(5), events)  // up to the second piece
    }

    @Test
    fun `stop during the synthesis`() {
        val synthesizer = readySynthesizer()
        engine.beforePiece = {
            if (it == 4000) {
                synthesizer.stopLikeAndroid(callback)
                Thread.sleep(20)
            }
        }
        val begin = System.nanoTime()
        synthesizer.speak(callback)
        val elapsed = System.nanoTime() - begin
        assertEquals(SPOKEN.take(4) + "cancel" + "audio 2", events)
        assertEquals(1, stops.size)
        assertTrue("${stops[0]} ns", stops[0] in 20_000_000..elapsed)
    }

    @Test
    fun `stop while Android's buffer is full`() {
        val synthesizer = readySynthesizer()
        callback.whileFull = { synthesizer.stopLikeAndroid(callback) }
        synthesizer.speak(callback)
        assertEquals(SPOKEN.take(4) + "cancel" + "audio 2", events)
        assertEquals(1, stops.size)
    }

    @Test
    fun `stop after the last piece`() {
        val synthesizer = readySynthesizer()
        callback.beforeDone = { synthesizer.stopLikeAndroid(callback) }
        synthesizer.speak(callback)
        assertEquals(1, stops.size)
    }

    /** Android marked the callback of that request as stopped, and not this one. */
    @Test
    fun `stop for the request before this one`() {
        val synthesizer = readySynthesizer()
        engine.beforePiece = { if (it == 4000) synthesizer.stop() }
        synthesizer.speak(callback)
        assertEquals(SPOKEN.take(4) + "cancel" + "audio 2" + SPOKEN.drop(4), events)
        assertEquals(0, stops.size)
    }

    /** Each of them can come after the end of its request. The time between two requests is not that of a stop. */
    @Test
    fun `stops that come late are not measured`() {
        val synthesizer = readySynthesizer()
        engine.beforePiece = { if (it == 0) synthesizer.stop() else callback.stopped = true }
        synthesizer.speak(callback)
        synthesizer.stop()
        engine.beforePiece = {}
        events.clear()
        synthesizer.speak(FakeCallback(events))
        assertEquals(SPOKEN, events)
        assertEquals(0, stops.size)
    }

    @Test
    fun `voice becomes ready while the request waits`() {
        val voice = SharedVoice {
            Thread.sleep(300)
            engine
        }
        voice.prepare()
        synthesizer(voice).speak(callback)
        assertEquals(SPOKEN, events)
    }

    @Test
    fun `voice that nobody has prepared`() {
        synthesizer(SharedVoice { engine }).speak(callback)
        assertEquals(SPOKEN, events)
    }

    @Test
    fun `stop while the voice is loading`() {
        val mayLoad = CountDownLatch(1)
        val voice = SharedVoice {
            mayLoad.await()
            engine
        }
        val synthesizer = synthesizer(voice)
        thread {
            Thread.sleep(100)
            synthesizer.stopLikeAndroid(callback)
        }
        synthesizer.speak(callback)
        assertSame(VoiceState.Loading, voice.state)
        assertEquals(emptyList<String>(), events)
        assertEquals(1, stops.size)
        assertTrue("${stops[0]} ns", stops[0] in 0..50_000_000)

        thread {
            Thread.sleep(50)
            mayLoad.countDown()
        }
        synthesizer.speak(FakeCallback(events))
        assertEquals("the next request waits again", SPOKEN, events)
    }

    @Test
    fun `stop before the first line while the voice is loading`() {
        val voice = SharedVoice {
            CountDownLatch(1).await()  // forever
            engine
        }
        val synthesizer = synthesizer(voice)
        synthesizer.stopLikeAndroid(callback)
        synthesizer.speak(callback)
        assertEquals(emptyList<String>(), events)
        assertEquals(1, stops.size)
    }

    @Test
    fun `voice has failed`() {
        var loads = 0
        val voice = SharedVoice {
            loads++
            throw IOException("voice.tsv: cannot read the file")
        }
        voice.prepare()
        voice.awaitLoaded()
        synthesizer(voice).speak(callback)
        assertEquals(listOf("error $ERROR_NOT_INSTALLED_YET", "done"), events)
        assertEquals(2, loads)
    }

    @Test
    fun `voice is there at the second attempt, and an old stop does not end the waiting`() {
        var loads = 0
        val synthesizer = synthesizer(
            SharedVoice {
                if (++loads == 1) throw IOException("voice.tsv: cannot read the file")
                Thread.sleep(50)
                engine
            },
        )
        synthesizer.speak(FakeCallback().apply { beforeDone = synthesizer::stop })
        synthesizer.speak(callback)
        assertEquals(SPOKEN, events)
        assertEquals(0, stops.size)
    }

    @Test
    fun `synthesis fails`() {
        val synthesizer = readySynthesizer()
        for (failure in listOf({ false }, { throw IllegalStateException("broken") })) {
            events.clear()
            engine.atEnd = failure
            synthesizer.speak(FakeCallback(events))
            assertEquals(SPOKEN.dropLast(1) + "error $ERROR_SYNTHESIS" + "done", events)
        }
    }
}
