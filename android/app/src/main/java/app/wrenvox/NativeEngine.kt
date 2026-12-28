package app.wrenvox

import android.content.res.AssetManager
import java.io.File
import java.io.IOException

/** The core in libwrenvox.so. It is never freed. */
class NativeEngine private constructor(private val handle: Long) : SpeechEngine {
    override val sampleRate: Int = nativeSampleRate(handle)

    override fun cancel() = nativeCancel(handle)

    override fun resetCancel() = nativeResetCancel(handle)

    override fun speak(text: String, rate: Float, maxBytes: Int, sink: (ByteArray, Int) -> Boolean): Boolean =
        nativeSpeak(handle, text.toByteArray(Charsets.UTF_8), rate, maxBytes, PcmSink(sink))

    companion object {
        init {
            System.loadLibrary("wrenvox")
        }

        /**
         * Loads the tables of the text frontend from [assets] and the voice from [voiceDir], which takes seconds.
         * Throws an IOException with the message of the core.
         */
        fun load(assets: AssetManager, voiceDir: File, threads: Int): NativeEngine {
            val error = arrayOfNulls<ByteArray>(1)
            val handle = nativeLoad(assets, voiceDir.path.toByteArray(Charsets.UTF_8), threads, error)
            if (handle == 0L) throw IOException(error[0]?.toString(Charsets.UTF_8))
            return NativeEngine(handle)
        }

        // jni.cpp. All text is UTF-8 in a ByteArray, because the strings of JNI are not UTF-8.

        /** Returns 0 and sets error[0] if something is missing. */
        @JvmStatic
        private external fun nativeLoad(
            assets: AssetManager, voiceDir: ByteArray, threads: Int, error: Array<ByteArray?>,
        ): Long

        @JvmStatic
        private external fun nativeSampleRate(handle: Long): Int

        @JvmStatic
        private external fun nativeCancel(handle: Long)

        @JvmStatic
        private external fun nativeResetCancel(handle: Long)

        @JvmStatic
        private external fun nativeSpeak(
            handle: Long, text: ByteArray, rate: Float, maxBytes: Int, sink: PcmSink,
        ): Boolean
    }
}

/** The sink of [NativeEngine.speak] without boxed values, for jni.cpp. */
private fun interface PcmSink {
    fun write(pcm: ByteArray, size: Int): Boolean
}
