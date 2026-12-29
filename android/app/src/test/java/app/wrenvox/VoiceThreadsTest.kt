package app.wrenvox

import java.io.File
import org.junit.Assert.assertEquals
import org.junit.Rule
import org.junit.Test
import org.junit.rules.TemporaryFolder

class VoiceThreadsTest {
    @get:Rule
    val folder = TemporaryFolder()

    private fun threads(table: String, processors: Int = 8): Int {
        File(folder.root, "voice.tsv").writeText(table)
        return voiceThreads(folder.root, processors)
    }

    @Test
    fun `our own voice uses two threads`() {
        assertEquals(2, threads("type\twren1\nsample_rate\t24000\n"))
        assertEquals(2, threads("sample_rate\t24000\ntype\twren1"))
        assertEquals(1, threads("type\twren1\n", processors = 1))
    }

    @Test
    fun `the temporary voice uses up to four`() {
        val piper = "sample_rate\t22050\nid\ta\t14\n"
        assertEquals(4, threads(piper))
        assertEquals(4, threads(piper, processors = 4))
        assertEquals(2, threads(piper, processors = 2))
    }

    /** The core then says what is wrong with the folder. */
    @Test
    fun `a folder without a voice is no error`() {
        assertEquals(4, voiceThreads(folder.root, processors = 8))
    }
}
