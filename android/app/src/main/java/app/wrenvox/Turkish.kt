package app.wrenvox

import android.speech.tts.TextToSpeech

/** The only language of the engine. */
object Turkish {
    /** The name of the voice. Android accepts Turkish only if the default voice has the same name as the listed one. */
    const val VOICE = "tr-TR"

    /** One of TextToSpeech.LANG_*. Android asks with three letters, "tur" and "TUR", and some apps with two. */
    fun availability(language: String?, country: String?): Int = when {
        !isTurkish(language) -> TextToSpeech.LANG_NOT_SUPPORTED
        isTurkish(country) -> TextToSpeech.LANG_COUNTRY_AVAILABLE
        else -> TextToSpeech.LANG_AVAILABLE
    }

    // The codes of the language and the country have the same letters. ignoreCase does not depend on the locale.
    private fun isTurkish(code: String?) = code.equals("tur", ignoreCase = true) || code.equals("tr", ignoreCase = true)
}
