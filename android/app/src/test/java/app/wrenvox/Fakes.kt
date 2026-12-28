package app.wrenvox

import android.speech.tts.SynthesisCallback
import android.speech.tts.TextToSpeech
import java.io.ByteArrayOutputStream
import java.util.concurrent.atomic.AtomicBoolean

/** Waits until the voice is ready or has failed. */
fun SharedVoice.awaitLoaded(): VoiceState {
    val end = System.nanoTime() + 5_000_000_000
    while (state is VoiceState.Loading) {
        check(System.nanoTime() < end) { "still loading" }
        Thread.sleep(1)
    }
    return state
}

/** Writes down in [events] what is called on it. Its audio is [audio], whatever the text is. */
class FakeEngine(private val events: MutableList<String> = ArrayList()) : SpeechEngine {
    override val sampleRate = 22050
    val audio = ByteArray(10_000) { (it % 251).toByte() }
    var rate = 0f

    /** Called before each piece with the number of bytes that were given to the sink before it. */
    var beforePiece: (Int) -> Unit = {}

    /** Called at the end. The result is that of [speak]. */
    var atEnd: () -> Boolean = { true }

    private val cancelled = AtomicBoolean()

    override fun cancel() {
        events += "cancel"
        cancelled.set(true)
    }

    override fun resetCancel() {
        events += "resetCancel"
        cancelled.set(false)
    }

    // Like the core, this asks with a single sample after a cancel and goes on if the request is still wanted.
    override fun speak(text: String, rate: Float, maxBytes: Int, sink: (ByteArray, Int) -> Boolean): Boolean {
        events += "speak $text"
        this.rate = rate
        val pcm = ByteArray(maxBytes)  // used again for every piece
        var begin = 0
        while (begin < audio.size) {
            beforePiece(begin)
            if (cancelled.getAndSet(false) && !sink(ByteArray(2), 2)) return true
            val size = minOf(maxBytes, audio.size - begin)
            audio.copyInto(pcm, 0, begin, begin + size)
            if (!sink(pcm, size)) return true
            begin += size
        }
        return atEnd()
    }
}

/** Behaves like Android's PlaybackSynthesisCallback, and writes down in [events] what is called on it. */
class FakeCallback(private val events: MutableList<String> = ArrayList()) : SynthesisCallback {
    val audio = ByteArrayOutputStream()

    /** Set by Android before it calls onStop. From then on, every call returns an error. */
    @Volatile
    var stopped = false

    /** Called in [audioAvailable] as if Android's buffer were full. A stop in it ends the waiting, but not as an error. */
    var whileFull: () -> Unit = {}

    /** Called at the beginning of [done]. */
    var beforeDone: () -> Unit = {}

    private var started = false
    private var done = false

    private fun answer() = if (stopped) TextToSpeech.ERROR else TextToSpeech.SUCCESS

    override fun getMaxBufferSize() = 4000

    override fun start(sampleRateInHz: Int, audioFormat: Int, channelCount: Int): Int {
        events += "start $sampleRateInHz $audioFormat $channelCount"
        check(!started)
        started = !stopped
        return answer()
    }

    override fun audioAvailable(buffer: ByteArray, offset: Int, length: Int): Int {
        events += "audio $length"
        require(length in 1..maxBufferSize)
        check(started)
        if (stopped) return TextToSpeech.ERROR
        audio.write(buffer, offset, length)
        whileFull()
        return TextToSpeech.SUCCESS
    }

    override fun done(): Int {
        beforeDone()
        events += "done"
        done = true
        return answer()
    }

    override fun error() = error(TextToSpeech.ERROR_SYNTHESIS)

    override fun error(errorCode: Int) {
        events += "error $errorCode"
    }

    override fun hasStarted() = started

    override fun hasFinished() = done
}
