package app.wrenvox

/** What the service needs from the core. The tests of the service use a fake one. */
interface SpeechEngine {
    val sampleRate: Int

    /**
     * Stops the current [speak], or the next one if none is running. That one then asks its sink with a single sample
     * whether the request is still wanted, and goes on if the sink returns true. Any thread, no locks.
     */
    fun cancel()

    /** Takes back a [cancel] that no [speak] has seen yet. */
    fun resetCancel()

    /**
     * Speaks [text] and returns when the last piece was given to [sink] or the request is over. One call at a time; a
     * second one waits.
     *
     * [sink] gets 16-bit PCM and the number of bytes, at most [maxBytes]; false ends the request. The array is used
     * again for the next piece. An exception of [sink] ends the request too and is thrown here.
     *
     * [rate] 2 is twice as fast. Returns false if the synthesis failed. A request that was stopped has not failed.
     */
    fun speak(text: String, rate: Float, maxBytes: Int, sink: (ByteArray, Int) -> Boolean): Boolean
}
