package app.wrenvox

import java.io.IOException
import java.util.concurrent.CountDownLatch
import java.util.concurrent.atomic.AtomicInteger
import kotlin.concurrent.thread
import org.junit.Assert.assertEquals
import org.junit.Assert.assertNotEquals
import org.junit.Assert.assertSame
import org.junit.Test

class SharedVoiceTest {
    private val engine = FakeEngine()
    private val loads = AtomicInteger()

    @Test
    fun `loads in the background`() {
        val mayLoad = CountDownLatch(1)
        val voice = SharedVoice {
            mayLoad.await()
            engine
        }
        assertSame(VoiceState.Loading, voice.state)
        voice.prepare()  // would never return if it loaded the voice itself
        assertSame(VoiceState.Loading, voice.state)
        mayLoad.countDown()
        assertSame(engine, (voice.awaitLoaded() as VoiceState.Ready).engine)
    }

    /** Many times, because the two rarely meet. */
    @Test
    fun `two services load it once`() {
        val rounds = 500
        repeat(rounds) {
            val voice = SharedVoice {
                loads.incrementAndGet()
                engine
            }
            val missing = AtomicInteger(2)
            val services = List(2) {
                thread {
                    missing.decrementAndGet()
                    while (missing.get() > 0) Thread.onSpinWait()  // a latch would let them go one after the other
                    voice.prepare()
                }
            }
            services.forEach { it.join() }
            assertSame(engine, (voice.awaitLoaded() as VoiceState.Ready).engine)
            voice.prepare()  // it is ready
            assertSame(engine, (voice.state as VoiceState.Ready).engine)
        }
        assertEquals(rounds, loads.get())
    }

    @Test
    fun `tries again after a failure`() {
        val voice = SharedVoice {
            if (loads.incrementAndGet() == 1) throw IOException("voice.tsv: cannot read the file")
            Thread.sleep(50)
            engine
        }
        voice.prepare()
        assertEquals("voice.tsv: cannot read the file", (voice.awaitLoaded() as VoiceState.Failed).message)
        voice.prepare()
        assertSame("the old failure is gone at once", VoiceState.Loading, voice.state)
        assertSame(engine, (voice.awaitLoaded() as VoiceState.Ready).engine)
        assertEquals(2, loads.get())
    }

    /** Otherwise the state would stay at Loading, and every request would wait forever. */
    @Test
    fun `any error is a failure with a message`() {
        for (error in listOf(UnsatisfiedLinkError("no wrenvox"), IllegalStateException())) {
            val voice = SharedVoice { throw error }
            voice.prepare()
            assertNotEquals("", (voice.awaitLoaded() as VoiceState.Failed).message)
        }
    }
}
