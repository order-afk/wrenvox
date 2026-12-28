package app.wrenvox

import android.media.AudioFormat
import android.speech.tts.SynthesisCallback
import android.speech.tts.TextToSpeech
import android.util.Log
import java.util.concurrent.atomic.AtomicLong
import java.util.concurrent.locks.LockSupport

/**
 * The requests of Android's TextToSpeechService, one after the other.
 *
 * A [stop] does not say which request it is for, and it can come after the next one has begun. But Android marks the
 * callback of a request as stopped before it calls onStop. So the callback is asked, always after the old stop was
 * taken back: then no order of events loses a stop or stops the wrong request.
 */
class Synthesizer(private val voice: SharedVoice) {
    /**
     * Gets the time from [stop] until [speak] returned, for each request that was stopped. There is none if [speak] saw
     * it in the callback before Android called [stop]. Runs on the synthesis thread.
     */
    @Volatile
    var onStopped: ((nanos: Long) -> Unit)? = null

    // System.nanoTime() of the last stop, or 0 if there was none or if it was for another request.
    private val stoppedAt = AtomicLong()

    /** Any thread, no locks. */
    fun stop() {
        stoppedAt.set(System.nanoTime())
        (voice.state as? VoiceState.Ready)?.engine?.cancel()
    }

    /** Returns when all audio was given to [callback] or the request is over. [speechRate] is in percent. */
    fun speak(text: CharSequence, speechRate: Int, callback: SynthesisCallback) {
        val completed = when (val state = awaitVoice()) {
            is VoiceState.Ready -> speak(state.engine, text.toString(), speechRate / 100f, callback)
            is VoiceState.Failed -> {
                callback.error(TextToSpeech.ERROR_NOT_INSTALLED_YET)
                callback.done()  // error() alone does not reach the client
                true
            }
            VoiceState.Loading -> false
        }
        val stop = stoppedAt.getAndSet(0)  // the next request must not take it for its own
        if (!completed && stop != 0L) onStopped?.invoke(System.nanoTime() - stop)
    }

    /**
     * Returns Loading if the request was stopped while it waited. The callback cannot be asked here, because its first
     * question, start(), needs the sample rate of the voice.
     */
    private fun awaitVoice(): VoiceState {
        voice.prepare()  // once more if it has failed
        while (true) {
            val state = voice.state
            if (state != VoiceState.Loading || stoppedAt.get() != 0L) return state
            LockSupport.parkNanos(10_000_000)  // so that stop() needs no lock to end the waiting
        }
    }

    /** Returns false if the callback refused something. Then Android knows why, and nothing more is to be called. */
    private fun speak(engine: SpeechEngine, text: String, rate: Float, callback: SynthesisCallback): Boolean {
        engine.resetCancel()
        if (!accepted { callback.start(engine.sampleRate, AudioFormat.ENCODING_PCM_16BIT, 1) }) return false
        var wanted = true
        val ok = try {
            engine.speak(text, rate, callback.maxBufferSize) { pcm, size ->
                wanted = accepted { callback.audioAvailable(pcm, 0, size) }
                wanted
            }
        } catch (e: Exception) {
            Log.e("wrenvox", "cannot speak", e)
            false
        }
        if (!wanted) return false
        if (!ok) callback.error(TextToSpeech.ERROR_SYNTHESIS)
        return accepted { callback.done() }
    }

    /** Asks the callback. If it accepts, a stop from before the question was for another request. */
    private inline fun accepted(question: () -> Int): Boolean {
        val stop = stoppedAt.get()
        if (question() != TextToSpeech.SUCCESS) return false
        stoppedAt.compareAndSet(stop, 0)  // not a stop that came since
        return true
    }
}
