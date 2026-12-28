package app.wrenvox

import android.speech.tts.TextToSpeech.LANG_AVAILABLE
import android.speech.tts.TextToSpeech.LANG_COUNTRY_AVAILABLE
import android.speech.tts.TextToSpeech.LANG_NOT_SUPPORTED
import java.util.Locale
import org.junit.After
import org.junit.Assert.assertEquals
import org.junit.Test
import org.junit.runner.RunWith
import org.junit.runners.Parameterized

/** Everything with the language of the device set to English and to Turkish, where "I" is not the capital of "i". */
@RunWith(Parameterized::class)
class TurkishTest(device: Locale) {
    private val before = Locale.getDefault()

    init {
        Locale.setDefault(device)
    }

    @After
    fun restoreLocale() = Locale.setDefault(before)

    private fun check(expected: Int, vararg requests: Pair<String?, String?>) {
        for ((language, country) in requests) {
            assertEquals("$language/$country", expected, Turkish.availability(language, country))
        }
    }

    @Test
    fun `Turkish as spoken in Turkey`() =
        check(LANG_COUNTRY_AVAILABLE, "tur" to "TUR", "tr" to "TR", "TUR" to "tur")

    @Test
    fun `Turkish without a country or of another one`() =
        check(LANG_AVAILABLE, "tur" to "", "tur" to "USA", "tur" to null)

    @Test
    fun `other languages`() =
        check(LANG_NOT_SUPPORTED, "eng" to "USA", "eng" to "TUR", "" to "", "" to "TUR", null to null, null to "TUR")

    companion object {
        @JvmStatic
        @Parameterized.Parameters(name = "{0}")
        fun devices() = listOf(Locale.US, Locale.forLanguageTag("tr-TR"))
    }
}
