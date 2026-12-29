# Phase 2: Core and Android Service Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Path in repo:** `docs/superpowers/plans/2026-12-28-phase2-core-and-service.md`

**Goal:** Wrenvox speaks Turkish as an Android system voice on the MatePad T8, streams its audio and stops within 100 ms, with the temporary Piper voice.

**Architecture:** A C++ core turns the words of the text frontend into audio, clause by clause and chunk by chunk, and reaches a voice only through a small interface, so that Phase 3 replaces one class. A thin JNI layer and a Kotlin `TextToSpeechService` connect the core to Android. Everything that decides something is tested on the host; the tablet confirms timing and stability.

**Tech Stack:** C++17, CMake, doctest, ONNX Runtime 1.28.2, Android NDK 29.0.14206865, AGP 9.5.3, Kotlin 2.5.0, Gradle 9.9.4, JUnit 4, androidx.test, Python 3.12 (onnx).

**Spec:** `docs/superpowers/specs/2026-12-26-wrenvox-design.md`, sections 5, 6, 9 and 10

**Prerequisite:** Phase 1 is on `main` (#19). Task 1 closes its last open criterion.

## Global Constraints

- `minSdk 24`, `targetSdk 36`, `compileSdk 37.1`. ABIs: `armeabi-v7a`, `arm64-v8a`, `x86`, `x86_64`. One APK per ABI. 64-bit libraries are aligned to 16 KB pages.
- Application ID `app.wrenvox`; debug builds use `app.wrenvox.debug`. Phase 2 builds only debug APKs and publishes nothing.
- No internet permission. The system TTS interface is the only connection to other apps.
- The Piper `fahrettin` voice goes into no APK, no repo and no public CI artifact. The app reads it from `getExternalFilesDir("voice")`, where `adb push` puts it.
- Any setting is saved with `createDeviceProtectedStorageContext()`. Phase 2 has none. `directBootAware` is Phase 3.
- Text goes through JNI as `toByteArray(Charsets.UTF_8)`. `GetStringUTFChars` is not used.
- `onStop` only sets atomic flags and takes no locks. Phase 2 target: p95 ≤ 100 ms from entering `onStop` until `onSynthesizeText` returns.
- Corrections that only the temporary voice needs stay in the Piper files. The text frontend and the golden set do not change for them.
- `docs/measurements/` contains only numbers that came from the device.
- The CI jobs keep their names. New steps go into `qa-gate`.
- Docs, code, comments and commit messages are in English, UI strings in Turkish and English. Talk to the project owner in Turkish. `README.md` stays as it is until the app is ready.

## Review Focus

1. Another app's prompt: `onStop` for the old text of TalkBack arrives while a navigation prompt is already being computed. The prompt is spoken in full (Task 4).
2. A stop between Android creating the request and our first line of code: nothing is spoken and the next request does not wait (Task 6).
3. The first prompt arrives while the voice is still loading, which takes 6 seconds on the T8: it is spoken afterwards, and a stop ends the waiting (Task 6).
4. The voice folder is missing or incomplete: the client gets an error instead of waiting forever, and the settings screen says what to do (Tasks 6 and 7).
5. 4,000 characters without punctuation, or one endless word: memory stays bounded and a stop still works (Task 2).

## What the plan rests on

**From [t8-raw.jsonl](../../measurements/t8-raw.jsonl):** the temporary voice is slow on the T8, so its numbers shape Phase 2. They say nothing about our own model, which needs 0.2018 seconds per second of audio with one thread.

| Fact about `piper` on the T8 | Consequence |
|---|---|
| Real-time factor 3.15 with one thread, 1.33 with four | It gets four threads. The one-thread targets of the spec are for Phase 3 |
| Loading takes 6.1 seconds | Loaded once per process in the background, never freed |
| Four threads need about 6.8 ms per decoded frame; a frame is 11.6 ms of audio and each chunk decodes 24 frames more than it keeps | 24-frame chunks (326 ms for 279 ms of audio) cannot keep up. 48 (490 for 557) and 64 (598 for 743) can |

**From the Android source** (`android10-release` and `main` behave the same):

| Fact | Consequence |
|---|---|
| `PlaybackSynthesisCallback` holds about 500 ms of audio and then blocks | A chunk that takes much longer than 500 ms to compute leaves a gap, so chunks stop growing at 64 frames |
| `stopForApp` marks the callback as stopped **before** it calls `onStop()`, and the next queued request can start in between | "Reset, then ask": reset the flag first, then ask the callback whether this request is still wanted. No order of events can lose a stop or stop the wrong request |
| `error()` only stores the code; `done()` reports it | After an error, always call `done()` as well |
| `setLanguage` fails if the default voice name is not in `onGetVoices()` | Both use exactly `tr-TR` |
| Android's settings enable "Listen to an example" only if `CHECK_TTS_DATA` returned `tur-TUR` | Phase 0 saw the prebuilt engine fail here. Task 7 tests it |

**From trials on a PC** (x86-64, not device numbers):

- The frontend builds with the NDK for all four ABIs. Its tests pass as 32-bit ARM code under `qemu-arm-static`, and all 653 golden inputs give the same text and phones as on x86-64. Only tests with a time limit fail there, because the emulator is slow.
- Chunks of 48, 48, 64, 64, ... frames match the undivided decoder at 130.8 dB.
- The longest decoder step, `/dec/ups.2/ConvTranspose`, takes 11% of the time and hardly uses a second thread. It limits how fast a run can stop. For 64-frame chunks on the T8 that is roughly 100 to 140 ms in the worst case, so p95 will be close to the target. Task 9 has a rule for a miss.
- The voice gives every id at least one frame. Rates above 2 hardly get faster. This goes away with the voice.

## File structure

| Path | Responsibility |
|---|---|
| `core/include/wrenvox/engine.h` | The only public header of the core |
| `core/src/engine.cpp` | Clauses, chunks, pauses, cancellation |
| `core/src/voice.h` | What the engine needs from a voice |
| `core/src/frames.h` | `Frames`, `Slice`, `DecodeWithOverlap`, moved from `bench/src/backend.h` |
| `core/src/ort_session.{h,cpp}` | Opening ONNX Runtime, running and terminating a model, moved from `bench/src/backend_ort.cpp` |
| `core/src/piper_text.{h,cpp}`, `piper_voice.{h,cpp}` | The temporary voice. Deleted after Phase 3 |
| `core/src/wvsay_main.cpp` | Command-line tool: text to ids or to a WAV file |
| `tools/prepare_piper_voice.py` | Writes the voice folder |
| `android/app/src/main/cpp/` | JNI |
| `android/jni-test/` | Tests of the JNI layer on the host |
| `android/app/src/main/java/app/wrenvox/` | Service, request handling, settings |
| `scripts/check_apk.sh`, `scripts/t8_phase2.sh` | APK rules; measuring on the tablet |

**Voice folder** (temporary format, written by `prepare_piper_voice.py`): `acoustic.onnx`, `decoder.onnx`, `piper_map.tsv` and `voice.tsv`. Each line of `voice.tsv` is `key ⇥ value`, or `id ⇥ symbol ⇥ number` for a symbol of the voice:

| Key | Value | Key | Value |
|---|---|---|---|
| `sample_rate` | 22050 | `noise_scale` | 0.667 |
| `hop` | 256 | `length_scale` | 1 |
| `overlap` | 12 | `noise_w` | 0.8 |
| `chunks` | `48 48 64` (the last value repeats) | | |

Public interface (`engine.h`):

```cpp
namespace wrenvox {
class Voice;

// Receives 16-bit mono audio on the thread that called Speak.
class AudioSink {
 public:
  virtual ~AudioSink() = default;
  virtual bool Write(const int16_t* samples, int count) = 0;  // false: this request is over
};

struct SpeakOptions {
  float rate = 1;        // 2 is twice as fast; limited to 0.25 to 4
  int max_write = 4096;  // samples in one Write
};

enum class SpeakResult { kDone, kStopped, kFailed };

class Engine {
 public:
  static std::unique_ptr<Engine> Load(const std::string& voice_dir, std::unique_ptr<Frontend> frontend, int threads,
                                      std::string* error);
  Engine(std::unique_ptr<Frontend> frontend, std::unique_ptr<Voice> voice);  // the tests pass a fake voice
  ~Engine();
  int sample_rate() const;
  // One call at a time; a second one waits. *error is set only for kFailed.
  SpeakResult Speak(std::string_view utf8, const SpeakOptions& options, AudioSink* sink, std::string* error);
  void Cancel();       // any thread, no locks
  void ResetCancel();  // before the sink is asked whether the request is still wanted
};
}
```

---

### Task 1: Text frontend for Android

Closes the open criterion of Phase 1: the tests pass in the `armeabi-v7a` build.

**Files:**
- Modify: `frontend/include/wrenvox/frontend.h`, `frontend/src/{frontend,normalizer}.cpp`, `frontend/src/normalizer.h`, `frontend/CMakeLists.txt`, `.github/workflows/ci.yml`
- Create: `frontend/tests/run_arm32.sh`
- Test: `frontend/tests/test_frontend.cpp`

**Interfaces:**
- Produces:
  - `using TableReader = std::function<bool(const std::string& name, std::string* content)>;`
  - `static std::unique_ptr<Frontend> Frontend::Load(const TableReader& read, std::string* error);` The app reads the tables from its assets this way, without copying them to files. `Load(data_dir, error)` stays and uses it
  - CMake option `WRENVOX_ARM_TESTS`: builds the tests although `ANDROID` is set
  - `frontend/tests/run_arm32.sh`: needs `ANDROID_NDK_HOME` and `qemu-arm-static`, or `qemu-arm` if that does not exist

- [x] **Step 1: Write the tests**
  - A reader that serves the files of `DATA_DIR` gives the same `Process` result as `Load(DATA_DIR)` for `200 m sonra 2. çıkıştan çıkın.`
  - A reader without `units.tsv`: `nullptr`, and `error` contains `units.tsv`.
  - A reader that gives `units.tsv` a line with one column: `nullptr`, and `error` contains `units.tsv:1`.
- [x] **Step 2:** `cmake -S frontend -B build && cmake --build build`. Expected: build error, no matching `Load`.
- [x] **Step 3:** Implement. `Table` in `normalizer.cpp` is the only place that opens a file; it gets the reader instead of the directory. Errors of `Load(data_dir, …)` still contain the full path.
- [x] **Step 4:** `ctest --test-dir build --output-on-failure`. Expected: 9 of 9 PASS.
- [x] **Step 5:** Write `run_arm32.sh`. It configures `build/arm32` with the NDK toolchain, `-DANDROID_ABI=armeabi-v7a -DANDROID_PLATFORM=android-24 -DCMAKE_EXE_LINKER_FLAGS=-static -DCMAKE_CROSSCOMPILING_EMULATOR=… -DWRENVOX_ARM_TESTS=ON`, builds and runs `ctest`. The emulator is `qemu-arm-static` if it exists and `qemu-arm` otherwise: Ubuntu 26.04 has only `qemu-arm`. For Android the tests get `--test-case-exclude=*linear time*,*less than 100 ms*`, and the `wvfront` shell test is left out. Then the script feeds the first column of every `golden/*.tsv` to `wvfront` and `wvfront --ipa` of the host build (first argument) and of the ARM build, and fails on any difference.
- [x] **Step 6:** `frontend/tests/run_arm32.sh build/wvfront`. Expected: 8 of 8 PASS, 653 lines equal in both modes.
- [x] **Step 7:** Add to `qa-gate`: `sudo apt-get install -y qemu-user`, then the script with `ANDROID_NDK_HOME=$ANDROID_HOME/ndk/29.0.14206865`.
- [x] **Step 8:** `git commit -m "run the text frontend tests as 32-bit ARM code"`

### Task 2: Temporary voice: from words to ids

**Files:**
- Create: `tools/prepare_piper_voice.py`, `core/CMakeLists.txt`, `core/src/voice.h`, `core/src/frames.h`, `core/src/piper_text.{h,cpp}`, `core/src/wvsay_main.cpp`
- Modify: `bench/models/prepare.py` (import `skeleton` inside `main`, so that the new tool needs no PyTorch), `bench/src/backend.h`, `bench/CMakeLists.txt`, `frontend/CMakeLists.txt` (no tests and no `wvfront` when it is a subdirectory), `.github/workflows/ci.yml`
- Test: `core/tests/test_piper_text.cpp`, `tools/test_piper_parity.py`

**Interfaces:**
- Consumes: `Word`, `Boundary`, `tools/piper_map.tsv`; `fetch_piper` and `split_piper` of `prepare.py`; `piper_clauses` and `piper_ids` of `piper_listen.py` as the reference
- Produces:
  - `python tools/prepare_piper_voice.py --out DIR [--no-noise]`. `--no-noise` writes 0 for both noise values, so that every run gives the same audio. Only tests use it
  - `frames.h`: `Frames`, `Slice` and `DecodeWithOverlap` exactly as in `backend.h`, in namespace `wrenvox`
  - `voice.h`:

```cpp
struct Clause {
  std::vector<int64_t> ids;
  int pause_ms = 0;  // silence behind it, if another clause follows
};
class Voice {
 public:
  virtual ~Voice() = default;
  virtual int sample_rate() const = 0;
  virtual const std::vector<int>& chunks() const = 0;  // frames of the first, second, ... chunk; the last one repeats
  virtual std::vector<Clause> Prepare(const std::vector<Word>& words) const = 0;
  // Both return false and leave *out alone if they were cancelled, and throw a std::exception if the runtime fails.
  virtual bool RunAcoustic(const Clause& clause, float rate, Frames* out) = 0;
  virtual bool RunDecoder(const Frames& in, int begin, int end, std::vector<float>* out) = 0;
  virtual void Cancel() = 0;       // any thread, no locks
  virtual void ResetCancel() = 0;
};
```

  - `piper_text.h`: `struct PiperTables { … static std::optional<PiperTables> Load(const std::string& voice_dir, std::string* error); };` with every key of `voice.tsv`, and `std::vector<Clause> PiperClauses(const std::vector<Word>& words, const PiperTables& tables)`
  - `wvsay --data DIR --voice DIR --ids`: reads stdin line by line and prints one line per text: the ids with spaces, ` | ` between two clauses

- [x] **Step 1: Write the C++ tests**

| Input | Expected |
|---|---|
| `kâr` | ids `1 0 23 0 22 0 120 0 14 0 122 0 30 0 10 0 2` |
| `Geldin mi? Evet, geldim.` | 3 clauses, pauses 200, 100, 200 ms; the second one is `1 0 120 0 18 0 34 0 61 0 32 0 8 0 2` |
| empty text, `👍` | no clause |
| 300 times `kar ` without a mark | every clause has at most 120 phones and ends with a whole word; pause 0 except after the last one |
| 4,000 times `a` | every clause has at most 120 phones; no phone is lost |
| `voice.tsv` without `hop`; `piper_map.tsv` without `ʃ`; missing folder | `nullopt`; `error` names the file and the key or symbol |

  120 phones is the size that Phase 0 measured (110 phones, 102 MB). The longest clause of the golden set has 61, so no approved sentence is cut. A cut clause ends with a comma, because without a mark the voice cuts off the last sound.

- [x] **Step 2: Write the parity test.** For all 653 golden inputs, which include the 20 sentences that the owner approved by ear, the output of `wvsay --ids` equals `piper_clauses` + `piper_ids` of `piper_listen.py`.
- [x] **Step 3:** See both fail. **Step 4:** Implement: port `piper_clauses`, `piper_phone` and `piper_symbols` one to one, together with the reasons in their comments.
- [x] **Step 5:** `ctest --test-dir build/core --output-on-failure` and `pytest tools/test_piper_parity.py -v`. Expected: PASS, 653 sentences. The tests of `bench` pass unchanged.
- [x] **Step 6:** Add the build and both test runs to `qa-gate`. `git commit -m "add the temporary voice's text adapter to the core"`

### Task 3: Temporary voice: synthesis

**Files:**
- Create: `core/src/ort_session.{h,cpp}`, `core/src/piper_voice.{h,cpp}`
- Modify: `bench/src/backend_ort.cpp`, `bench/CMakeLists.txt` (compiles `core/src/ort_session.cpp`)
- Test: `core/tests/test_piper_voice.cpp`

**Interfaces:**
- Consumes: `Voice`, `PiperTables`, `PiperClauses`, `DecodeWithOverlap`
- Produces:
  - `ort_session.h`: `OpenLibrary`, `ToFrames`, `Model` and `ActiveRun`, moved without a change in behavior
  - `std::unique_ptr<Voice> LoadPiperVoice(const std::string& voice_dir, int threads, std::string* error)`

- [x] **Step 1:** Move the ONNX Runtime code. `ctest --test-dir bench/out/host --output-on-failure`. Expected: PASS without a changed test.
- [x] **Step 2: Write the tests** with a `--no-noise` voice
  - `İki yüz metre sonra sağa dönün.` (71 ids): the decoder in chunks of `chunks()` matches one decoder run over all frames with an SNR over 100 dB.
  - The same sentence at rate 2 has fewer frames than at rate 1, and at rate 0.5 more. All samples are finite.
  - `Cancel` at 10%, 20% and 30% of `RunAcoustic` and of `RunDecoder` over 690 frames: returns false, `*out` is unchanged, the median delay is under 40% of a full run. After `ResetCancel` the result is bit-identical to an undisturbed run.
  - `Cancel` before a run: returns false and computes nothing.
  - Without `decoder.onnx`: `nullptr`, and `error` contains `decoder.onnx`.
- [x] **Step 3:** See them fail. **Step 4:** Implement. `length_scale` is the value of the voice divided by the rate. The `scales` input is `{noise_scale, length_scale, noise_w}`.
- [x] **Step 5:** Tests PASS, also with `-fsanitize=address,undefined`. **Step 6:** `git commit -m "add the temporary voice to the core"`

### Task 4: Streaming engine

Implements section 6 of the spec.

**Files:**
- Create: `core/include/wrenvox/engine.h`, `core/src/engine.cpp`
- Modify: `core/src/wvsay_main.cpp`
- Test: `core/tests/test_engine.cpp`, `core/tests/fake_voice.h`

**Interfaces:**
- Consumes: `Voice`, `Frontend`, `LoadPiperVoice`
- Produces: the public interface above, and `wvsay --data DIR --voice DIR --out FILE.wav [--rate R] [--threads N] "text"`

`FakeVoice` gives 10 frames per id and 256 samples per frame. The value of a sample depends only on its clause and position. It can call a function before each step, which lets a test cancel at an exact moment.

- [x] **Step 1: Write the tests**

| Situation | Expected |
|---|---|
| Two clauses, chunks `{2, 4}` | The audio equals both clauses with the pause between them and none at the end; the first `Write` comes after 2 decoded frames |
| `max_write = 100` | No `Write` has more than 100 samples; nothing is lost |
| A sample of 1.5 or −1.5 | 32767, −32767; it does not wrap around |
| `Write` returns false at the third call | `kStopped`; no further `Write` and no further step of the voice |
| `Cancel` during the acoustic step, during the decoder and between two chunks; the sink then refuses | `kStopped`; at most the one-sample question is written after the cancellation |
| `Cancel` at the same three moments; the sink still accepts | `kDone`; the audio is complete apart from one repeated sample per cancellation |
| `Cancel` before `Speak`, then `ResetCancel` | Speaks normally |
| 200 requests cancelled at random moments (fixed seed), each followed by `Sağa dönün.` | That audio is identical all 200 times |
| Empty text, `👍` | `kDone` without a `Write` |
| The voice throws | `kFailed`, `error` has the message; the next `Speak` works |
| Two threads call `Speak` at once | Both finish; their audio does not mix |
| `rate` 0, −1, NaN, 100 | Treated as 0.25, 0.25, 1, 4 |

- [x] **Step 2:** See them fail.
- [x] **Step 3:** Implement. The flag is checked before and after each step of the voice. After a cancelled step, "reset, then ask":

```cpp
// A stop can belong to a request that was over before this one began. The sink knows: Android marks a request as
// stopped before it calls onStop. The reset comes first, so a stop that arrives after the question is not lost.
bool Engine::StillWanted(AudioSink* sink) {
  ResetCancel();
  return sink->Write(&last_sample_, 1);  // repeating the last sample cannot be heard
}
```

  If it is still wanted, the interrupted step runs again; otherwise the result is `kStopped`.

- [x] **Step 4:** Tests PASS, also with `-fsanitize=address,undefined`, which reports memory leaks as well, and once with `-fsanitize=thread`.
- [x] **Step 5:** `wvsay` writes `200 m sonra 2. çıkıştan çıkın.` to a WAV file; let the project owner compare it with the file of `piper_listen.py`. It must not sound different apart from the voice's normal variation.
- [x] **Step 6:** Add the tests to `qa-gate`. `git commit -m "add the streaming engine"`

### Task 5: Android project and JNI

**Files:**
- Create: `android/{settings.gradle.kts,build.gradle.kts,gradle.properties,gradlew,gradlew.bat}`, `android/gradle/`, `android/app/build.gradle.kts`, `android/app/src/main/AndroidManifest.xml`, `android/app/src/main/cpp/{CMakeLists.txt,jni.cpp}`, `android/app/src/main/java/app/wrenvox/{SpeechEngine,NativeEngine}.kt`, `scripts/check_apk.sh`
- Modify: `.gitignore`, `.github/workflows/ci.yml`
- Test: `scripts/test_check_apk.sh`, `android/jni-test/`

**Interfaces:**
- Consumes: `Engine`, `AudioSink`, `Frontend::Load(const TableReader&, …)`
- Produces:

```kotlin
interface SpeechEngine {
    val sampleRate: Int
    fun cancel()        // any thread, no locks
    fun resetCancel()
    /** Returns false if the synthesis failed. [sink] gets 16-bit PCM and the number of bytes; false ends the request. */
    fun speak(text: String, rate: Float, maxBytes: Int, sink: (ByteArray, Int) -> Boolean): Boolean
}
class NativeEngine private constructor(private val handle: Long) : SpeechEngine {
    companion object {
        /** Throws an IOException with the message of the core. */
        fun load(assets: AssetManager, voiceDir: File, threads: Int): NativeEngine
    }
}
```

  - `scripts/check_apk.sh APK ABI`, exit code 0 if everything below is right

- [x] **Step 1: Write the test of `check_apk.sh`** with small ZIP files and fake `aapt2` and `readelf` commands. It must reject: a file ending in `.onnx`; a library folder of another ABI; `libonnxruntime4j_jni.so`; a missing `libwrenvox.so` or `libonnxruntime.so`; a missing `assets/units.tsv`; any `uses-permission`; a 64-bit library with a `LOAD` alignment below `0x4000`.
- [x] **Step 2:** See it fail, write the script, see it PASS.
- [x] **Step 3:** Create the Gradle project. Take the wrapper and its `distributionSha256Sum` from `bt-gps-deck`. `ndkVersion = "29.0.14206865"`, CMake 3.31.5, JDK 17, `splits.abi` with the four ABIs and no universal APK, CMake target `wrenvox` only. Assets come from `frontend/data`, `jniLibs` from `bench/third_party/runtimes/onnxruntime-android/jni`, without `libonnxruntime4j_jni.so`. If the runtimes are missing, the build stops and names `bench/scripts/fetch_runtimes.sh`.
- [x] **Step 4:** Write `jni.cpp`. No C++ exception leaves it. If the Kotlin sink throws, the synthesis ends and the exception reaches the caller of `speak`.
- [x] **Step 5:** `cd android && ./gradlew assembleDebug`, then `scripts/check_apk.sh` for each APK. Expected: four APKs, exit code 0 each.
- [x] **Step 6:** Add `setup-java` 17, the build and the four checks to `qa-gate`. No APK is uploaded. `git commit -m "add the Android project and the JNI layer"`
- [x] **Step 7 (added at the owner's request):** Test `jni.cpp` and `NativeEngine.kt` on the host JVM with the real core and the `--no-noise` voice: `./gradlew :jni-test:test`. Add it to `qa-gate`.

### Task 6: Request handling

**Files:**
- Create: `android/app/src/main/java/app/wrenvox/{Synthesizer,SharedVoice,Turkish}.kt`
- Test: `android/app/src/test/java/app/wrenvox/{SynthesizerTest,SharedVoiceTest,TurkishTest}.kt` (plain JVM; `SynthesisCallback` is an interface and can be faked)

**Interfaces:**
- Consumes: `SpeechEngine`
- Produces:

```kotlin
sealed interface VoiceState {
    data object Loading : VoiceState
    class Ready(val engine: SpeechEngine) : VoiceState
    class Failed(val message: String) : VoiceState
}
/** One per process: loading takes seconds, and an engine that is never freed cannot be freed too early. */
class SharedVoice(private val load: () -> SpeechEngine) {
    val state: VoiceState          // any thread, no locks
    fun prepare()                  // loads in the background; does nothing if it is loading or ready, tries again if it failed
}
class Synthesizer(private val voice: SharedVoice) {
    fun speak(text: CharSequence, speechRate: Int, callback: SynthesisCallback)   // the synthesis thread
    fun stop()                                                                    // any thread, no locks
    var onStopped: ((nanos: Long) -> Unit)?                                       // from stop() until speak() returned
}
object Turkish {
    const val VOICE = "tr-TR"
    fun availability(language: String?, country: String?): Int
}
```

- [x] **Step 1: Write the tests**

| Situation | Expected |
|---|---|
| Normal request | `resetCancel`, then `start(22050, ENCODING_PCM_16BIT, 1)`, audio in pieces of at most `maxBufferSize` bytes, `done()` once |
| `start` returns an error | The engine is not called; `speak` returns |
| `audioAvailable` returns an error | The sink returns false; no `error()` |
| `stop()` during the synthesis | `cancel()` is called on the engine; `onStopped` gets one value |
| Voice is loading, then ready after 300 ms | The text is spoken |
| Voice is loading, `stop()` after 100 ms | `speak` returns within 50 ms, before the voice is ready |
| Voice failed | `prepare()` once more; if it fails again, `error(ERROR_NOT_INSTALLED_YET)`, then `done()` |
| The engine returns false or throws | `error(ERROR_SYNTHESIS)`, then `done()` |
| `speechRate` 100, 250, 5 | `rate` 1.0, 2.5, 0.05 (the core limits it) |
| `prepare()` from two services | `load` runs once |
| `tur`/`TUR`, `tr`/`TR`, `TUR`/`tur` | `LANG_COUNTRY_AVAILABLE` |
| `tur`/empty, `tur`/`USA`, `tur`/null | `LANG_AVAILABLE` |
| `eng`/`USA`, empty, null | `LANG_NOT_SUPPORTED` |

  `TurkishTest` also runs with `Locale.setDefault(Locale("tr", "TR"))`, where `"TUR".lowercase()` and `"I"` cause mistakes in careless code.

- [x] **Step 2:** See them fail. **Step 3:** Implement. `speak` waits for the voice in steps of 10 ms (`LockSupport.parkNanos`), so `stop` needs no lock to end the waiting.
- [x] **Step 4:** `./gradlew testDebugUnitTest`. Expected: PASS. Add it to `qa-gate`.
- [x] **Step 5:** `git commit -m "add request handling for the speech service"`

### Task 7: System voice

**Files:**
- Create: `android/app/src/main/java/app/wrenvox/{WrenvoxApp,WrenvoxService,CheckVoiceDataActivity,SampleTextActivity,SettingsActivity}.kt`, `android/app/src/main/res/xml/tts_engine.xml`, `android/app/src/main/res/{values,values-tr}/strings.xml`, a plain launcher icon
- Modify: `AndroidManifest.xml`
- Test: `android/app/src/androidTest/java/app/wrenvox/EngineContractTest.kt`

**Interfaces:**
- Consumes: `Synthesizer`, `SharedVoice`, `Turkish`
- Produces: the system voice. `WrenvoxApp.voice: SharedVoice` loads `NativeEngine` from `getExternalFilesDir("voice")` with `min(4, availableProcessors())` threads

| Part | Behavior |
|---|---|
| Service | Exported, action `android.intent.action.TTS_SERVICE`. `onCreate` calls `prepare()`. `onGetVoices` returns one voice, `tr-TR`; `onGetDefaultVoiceNameFor` returns the same name for every Turkish request; `onIsValidVoiceName` and `onLoadVoice` accept only it; `onGetLanguage` returns `tur`, `TUR`, empty |
| `CHECK_TTS_DATA` | `CHECK_VOICE_DATA_PASS`, `EXTRA_AVAILABLE_VOICES` = `tur-TUR`, `EXTRA_UNAVAILABLE_VOICES` empty |
| `GET_SAMPLE_TEXT` | `LANG_AVAILABLE`, `sampleText` = `İki yüz metre sonra sağa dönün.` |
| Settings screen | Platform views, no Compose. Voice state (loading, ready, or the error with the folder and the `adb push` command), a text field with a Speak button that goes through `TextToSpeech` like any other app, and a button that opens Android's text-to-speech settings |

- [x] **Step 1: Write the device test.** Through `TextToSpeech(context, listener, context.packageName)`: `setLanguage(Locale("tr", "TR"))` and `setLanguage(Locale("tr"))` succeed, `Locale.US` is `LANG_NOT_SUPPORTED`, `voices` has exactly `tr-TR`; with a `--no-noise` voice, `Sağa dönün.` ends with `onDone` and gives audio through `onAudioAvailable`.
- [x] **Step 2:** `./gradlew assembleDebugAndroidTest`. Expected: build error. **Step 3:** Implement. **Step 4:** The build passes, `check_apk.sh` still passes, and `qa-gate` builds the device tests.
- [x] **Step 5 (needs the tablet):** Open the app once so that Android creates its folder, then:

```bash
python tools/prepare_piper_voice.py --out bench/out/voice
adb push bench/out/voice/. /sdcard/Android/data/app.wrenvox.debug/files/voice/
```

  Ask the project owner to choose Wrenvox in Android's text-to-speech settings and press "Bir örnek dinle". Expected: the button is enabled and the sentence is spoken.
- [x] **Step 6:** `git commit -m "register Wrenvox as a system voice"`

### Task 8: Measuring on the tablet

**Files:**
- Create: `android/app/src/androidTest/java/app/wrenvox/T8Test.kt`, `scripts/t8_phase2.sh`
- Test: `scripts/test_t8_phase2.sh` (with a fake `adb`, like `bench/tests/test_run_t8.sh`)

**Interfaces:**
- Consumes: `Synthesizer.onStopped`, `EngineContractTest` setup, `docs/measurements/t8-device.txt`
- Produces: `docs/measurements/t8-phase2.jsonl`, one line per run. Both have `mode`, `ok`, `error`, `abi`, `threads`, `chunks`, `voice`:
  - `mode: "cancel"`: `rounds`, `measured`, `stop_p50_ms`, `stop_p95_ms`, `stop_max_ms`, `leftover`
  - `mode: "speak"`, one per sentence: `text`, `audio_ms`, `first_audio_ms`, `total_ms`, `longest_gap_ms`

- [x] **Step 1: Write `T8Test`**
  - **Cancel:** 200 rounds of `speak(long text, QUEUE_FLUSH)` and a pause of 0 to 2000 ms (fixed seed); the next `speak` is the stop, like a TalkBack user who swipes. The pauses are that long and the long text begins with its longest sentence because the first 64-frame chunk, the slowest to stop, begins only after an estimated 1.3 s on the T8. After every tenth round `Sağa dönün.` is spoken to its end. Its PCM must have the length of an undisturbed run and match it with an SNR over 60 dB; anything else counts as `leftover`. Fewer than 150 measured stops is an error, not a good result.
  - **Speak:** five navigation sentences of the golden set, from short to long. `longest_gap_ms` is the longest time that new audio came after the audio before it had run out.
- [x] **Step 2: Write the test of the script:** a lost connection loses no earlier line; a crashed test process gives `ok:false` with the reason from `adb logcat -b crash`; exit code 1 if `stop_p95_ms` > 100, `leftover` > 0 or `ok` is false.
- [x] **Step 3:** See it fail, write the script, see it PASS. It installs the APK of the tablet's ABI, pushes a `--no-noise` voice, runs the tests, appends the lines and puts the normal voice back.
- [x] **Step 4:** `git commit -m "add the Phase 2 measurement for the T8"`

### Task 9: Acceptance on the T8 (needs the tablet)

**Files:**
- Modify: `docs/measurements/t8.md` (new section "Phase 2"), `docs/known-limitations.md`, the spec's Phase 2 row, this plan's checkboxes
- Create: `docs/measurements/t8-phase2.jsonl`

- [ ] **Step 1:** Ask the project owner to connect the T8 and run `scripts/t8_phase2.sh`.
- [ ] **Step 2:** If `stop_p95_ms` is over 100, set `chunks` to `48` and measure again. If it is still over, stop and show the owner the numbers.
- [ ] **Step 3:** If `longest_gap_ms` is over 0, tell the owner how long the gaps are and that they come from the temporary voice. The owner decides whether they are acceptable for Phase 2.
- [ ] **Step 4:** The owner uses Organic Maps with Turkish voice directions and Wrenvox as the system voice, on a route with at least five prompts, one of them with a street name. Expected: every prompt is spoken completely and read correctly.
- [ ] **Step 5:** While Organic Maps speaks, another app speaks or stops its own speech. Expected: no prompt is lost.
- [ ] **Step 6:** Record the numbers and the owner's result. First audio is recorded without a target, because the 200 ms belong to Phase 3a. Peak memory stays "not measured".
- [ ] **Step 7:** `git commit -m "record the Phase 2 results on the T8"`

## Not in this phase

- Word highlighting (`rangeStart`): the temporary voice does not give the duration of its phones. Phase 4.
- Pitch: Android's pitch setting is ignored.
- Speech before the first unlock, voices inside the APK, release signing: Phases 3 to 5.
- `bench/src/istft.{h,cpp}` stays in `bench/`. The temporary voice gives audio, not spectra, so the core needs it only in Phase 3.
- `WC'de`, `.de` and `.uk` in the text frontend: separate small tasks.

## Definition of done

Organic Maps speaks correctly on the T8; 200 rapid cancellations without a crash or leftover audio; `stop_p95_ms` ≤ 100; the frontend tests pass as `armeabi-v7a` code; CI builds and checks APKs for four ABIs.
