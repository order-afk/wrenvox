package app.wrenvox

import android.util.Log
import java.util.concurrent.atomic.AtomicReference
import kotlin.concurrent.thread

sealed interface VoiceState {
    data object Loading : VoiceState
    class Ready(val engine: SpeechEngine) : VoiceState
    class Failed(val message: String) : VoiceState
}

/** One per process: loading takes seconds, and an engine that is never freed cannot be freed too early. */
class SharedVoice(private val load: () -> SpeechEngine) {
    private val current = AtomicReference<VoiceState?>()  // null until the first prepare()

    /** Loading also before the first [prepare]. Any thread, no locks. */
    val state: VoiceState get() = current.get() ?: VoiceState.Loading

    /** Loads the voice in the background. Does nothing if it is loading or ready, and tries again if it failed. */
    fun prepare() {
        val before = current.get()
        if (before != null && before !is VoiceState.Failed) return
        if (!current.compareAndSet(before, VoiceState.Loading)) return  // another thread was faster
        thread(name = "voice") {
            current.set(
                try {
                    VoiceState.Ready(load())
                } catch (e: Throwable) {  // also an UnsatisfiedLinkError: at Loading, every request would wait forever
                    Log.e("wrenvox", "cannot load the voice", e)
                    VoiceState.Failed(e.message ?: e.toString())
                },
            )
        }
    }
}
