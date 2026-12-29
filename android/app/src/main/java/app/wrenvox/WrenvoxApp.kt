package app.wrenvox

import android.app.Application
import java.io.File
import java.io.IOException

class WrenvoxApp : Application() {
    /** `adb push` puts the voice into it. Asking for it also creates it. */
    private val voiceFolder: File
        get() = getExternalFilesDir("voice") ?: throw IOException("the external storage is not available")

    /** Threads for the voice that is in the folder now. */
    val threads: Int get() = voiceThreads(voiceFolder, Runtime.getRuntime().availableProcessors())

    /** For the service and the settings screen. The first `prepare()` loads it. */
    val voice = SharedVoice { NativeEngine.load(assets, voiceFolder, threads) }

    /** [Synthesizer.onStopped] of the service. Only T8Test sets it: Android does not give it the service itself. */
    @Volatile
    var onStopped: ((nanos: Long) -> Unit)? = null
}

/**
 * Two for our own voice, which uses them only for the acoustic part: see wren_voice.h. The temporary Piper voice is
 * slower and gets up to four.
 */
internal fun voiceThreads(folder: File, processors: Int): Int {
    val table = File(folder, "voice.tsv")
    val ours = table.canRead() && table.useLines { "type\twren1" in it }
    return minOf(if (ours) 2 else 4, processors)
}
