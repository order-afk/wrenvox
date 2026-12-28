package app.wrenvox

import android.app.Application
import java.io.IOException

class WrenvoxApp : Application() {
    /** Threads that the voice uses. */
    val threads = minOf(4, Runtime.getRuntime().availableProcessors())

    /** For the service and the settings screen. The first `prepare()` loads it. */
    val voice = SharedVoice {
        // This also creates the folder, into which `adb push` then puts the voice.
        val folder = getExternalFilesDir("voice") ?: throw IOException("the external storage is not available")
        NativeEngine.load(assets, folder, threads)
    }

    /** [Synthesizer.onStopped] of the service. Only T8Test sets it: Android does not give it the service itself. */
    @Volatile
    var onStopped: ((nanos: Long) -> Unit)? = null
}
