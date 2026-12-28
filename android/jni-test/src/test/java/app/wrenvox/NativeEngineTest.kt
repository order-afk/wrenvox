package app.wrenvox

import android.content.res.AssetManager
import java.io.ByteArrayOutputStream
import java.io.File
import java.io.IOException
import java.nio.file.Files
import java.util.Collections
import org.junit.Assert.assertArrayEquals
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertSame
import org.junit.Assert.assertThrows
import org.junit.Assert.assertTrue
import org.junit.Rule
import org.junit.Test
import org.junit.rules.TemporaryFolder

private val repo = File(System.getProperty("repo"))
private val tables = repo.resolve("frontend/data")
private val voice = repo.resolve("bench/out/voice-no-noise")

private fun load(tables: File, voice: File) =
    NativeEngine.load(AssetManager(tables.path.toByteArray()), voice, threads = 1)

private val engine by lazy { load(tables, voice) }

private const val TURN_RIGHT = "Sağa dönün."
private const val TWO_CLAUSES = "Sağa dönün, sonra sola dönün."

class NativeEngineTest {
    @get:Rule
    val temporary = TemporaryFolder()

    /** The audio that the core gives without JNI. */
    private fun wvsay(text: String, rate: Float = 1f): ByteArray {
        val wav = temporary.newFile("$rate.wav")
        // Through a file, because a JVM does not always give arguments to a process as UTF-8.
        val script = temporary.newFile("$rate.sh")
        script.writeText(
            "exec '${System.getProperty("wvsay")}' --data '$tables' --voice '$voice' --out '$wav' --rate $rate '$text'",
        )
        assertEquals(0, ProcessBuilder("bash", script.path).inheritIO().start().waitFor())
        return wav.readBytes().drop(44).toByteArray()  // without the header
    }

    private fun say(text: String, rate: Float = 1f, maxBytes: Int = 8192): ByteArray {
        val audio = ByteArrayOutputStream()
        val ok = engine.speak(text, rate, maxBytes) { pcm, size ->
            assertTrue("$size bytes", size in 2..maxOf(maxBytes, 2) && size % 2 == 0)
            audio.write(pcm, 0, size)
            true
        }
        assertTrue(ok)
        return audio.toByteArray()
    }

    @Test
    fun `sample rate is that of the voice`() {
        assertEquals(22050, engine.sampleRate)
    }

    @Test
    fun `audio is that of the core`() {
        assertArrayEquals(wvsay(TURN_RIGHT), say(TURN_RIGHT))
    }

    @Test
    fun `rate reaches the core`() {
        assertArrayEquals(wvsay(TURN_RIGHT, rate = 2f), say(TURN_RIGHT, rate = 2f))
    }

    @Test
    fun `pieces have at most maxBytes and nothing is lost`() {
        val expected = wvsay(TURN_RIGHT)
        for (maxBytes in listOf(101, 0)) assertArrayEquals(expected, say(TURN_RIGHT, maxBytes = maxBytes))
    }

    @Test
    fun `text without words gives no audio`() {
        for (text in listOf("", "👍")) assertEquals(0, say(text).size)
    }

    @Test
    fun `characters that the strings of JNI cannot hold do no harm`() {
        val expected = wvsay(TURN_RIGHT)
        for (text in listOf("Sağa dönün👍.", "Sağa\u0000 dönün.")) assertArrayEquals(text, expected, say(text))
    }

    @Test
    fun `half of an emoji becomes a question mark, as everywhere in Java`() {
        assertArrayEquals(wvsay("Sağa dönün?"), say("Sağa dönün" + "👍".take(1)))
    }

    @Test
    fun `exception of the sink ends the synthesis and reaches the caller`() {
        val exception = IllegalStateException("from the sink")
        var calls = 0
        val thrown = assertThrows(IllegalStateException::class.java) {
            engine.speak(TWO_CLAUSES, 1f, 512) { _, _ -> if (++calls == 3) throw exception else true }
        }
        assertSame(exception, thrown)
        assertEquals(3, calls)
        assertArrayEquals(wvsay(TURN_RIGHT), say(TURN_RIGHT))
    }

    @Test
    fun `sink that returns false ends the synthesis, which is no failure`() {
        var calls = 0
        assertTrue(engine.speak(TWO_CLAUSES, 1f, 512) { _, _ -> ++calls < 3 })
        assertEquals(3, calls)
    }

    @Test
    fun `cancel from another thread asks the sink once with one sample`() {
        val sizes = ArrayList<Int>()
        val ok = engine.speak(TWO_CLAUSES, 1f, 512) { _, size ->
            sizes += size
            if (sizes.size == 3) Thread { engine.cancel() }.apply { start() }.join()
            sizes.size < 4
        }
        assertTrue(ok)
        assertEquals(listOf(512, 512, 512, 2), sizes)
    }

    @Test
    fun `resetCancel takes back a cancel`() {
        val expected = wvsay(TURN_RIGHT)
        engine.cancel()
        engine.resetCancel()
        assertArrayEquals(expected, say(TURN_RIGHT))
    }

    @Test
    fun `calls from several threads wait for each other`() {
        val expected = wvsay(TURN_RIGHT)
        val spoken = Collections.synchronizedList(ArrayList<ByteArray>())
        List(3) { Thread { spoken += say(TURN_RIGHT) }.apply { start() } }.forEach { it.join() }
        assertEquals(3, spoken.size)
        spoken.forEach { assertArrayEquals(expected, it) }
    }

    @Test
    fun `missing voice folder is named, also with an emoji in its path`() {
        val folder = File("/tmp/böyle bir klasör yok 👍")
        val thrown = assertThrows(IOException::class.java) { load(tables, folder) }
        assertEquals("$folder/voice.tsv: cannot read the file", thrown.message)
    }

    @Test
    fun `missing table is named`() {
        val folder = temporary.newFolder()
        tables.copyRecursively(folder, overwrite = true)
        folder.resolve("units.tsv").delete()
        val thrown = assertThrows(IOException::class.java) { load(folder, voice) }
        assertEquals("units.tsv: cannot read the file", thrown.message)
    }

    @Test
    fun `speak returns false if the synthesis fails`() {
        val broken = temporary.newFolder()
        for (file in voice.listFiles()!!) Files.createSymbolicLink(broken.resolve(file.name).toPath(), file.toPath())
        val lines = voice.resolve("voice.tsv").readLines()
        broken.resolve("voice.tsv").delete()
        // The model has 256 symbols.
        broken.resolve("voice.tsv").writeText(
            lines.joinToString("") { (if (it.startsWith("id\ta\t")) "id\ta\t99999" else it) + "\n" },
        )
        assertFalse(load(tables, broken).speak(TURN_RIGHT, 1f, 8192) { _, _ -> true })
    }
}
