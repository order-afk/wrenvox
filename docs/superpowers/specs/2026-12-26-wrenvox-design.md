# Wrenvox: Turkish Speech Engine Design

- **Status:** License and repo name approved. Voice names (Poyraz, Esin) are proposals
- **Date:** 26 December 2026
- **Path in repo:** `docs/superpowers/specs/2026-12-26-wrenvox-design.md`
- **Language rule:** Docs, code, comments and commit messages are in English. Turkish appears only as language data (test inputs, expected readings, lexicon). Talk to the project owner in Turkish.

## 1. Purpose

A fully offline, lightweight, non-robotic Turkish speech engine that runs as an Android system voice. It has two voices: Poyraz (male) and Esin (female). Navigation apps, TalkBack and any other app that uses the system voice share the same engine.

The reference device is the Huawei MatePad T8 (KOB2-W09, 2 GB RAM, 8 × Cortex-A53, Android 10). If the engine is not fluent on the T8, no phase counts as done.

### Goals (on the T8, with our own model)

| Metric | Target |
|---|---|
| Time to first audio, navigation sentence | 200 ms or less |
| Time to produce 1 second of audio on one core | 0.30 seconds or less |
| Time from `onStop` until synthesis has ended (p95) | 30 ms or less |
| Peak memory of the engine process | 100 MB or less |
| APK per ABI, both voices included | 25 MB or less |
| Correct readings on the navigation test set | 100% |

### Non-goals (v1)

- Voice cloning, emotion tags, cloud synthesis
- An English voice. The core is language-independent; English comes later as a separate language module.
- Resolving homographs from context, such as "yazma" (manuscript / "don't write"). The lexicon's default reading is used.
- iOS and desktop. The C++ core is written to be portable but is not packaged for them in v1.

### Failures even if everything runs

- Speaking a wrong distance, exit number or time
- The next item starting late when a TalkBack user swipes
- Shipping a voice whose source or permission is unclear

## 2. Decisions

| Decision | Choice | Source |
|---|---|---|
| Turkish first, English later | Yes | Project owner |
| 32-bit and 64-bit, old and new devices | Yes | Project owner |
| Voice names from the first draft | Dropped, they belong to real people | Project owner |
| Voices | Poyraz and Esin, designed from scratch | Requested by the owner, names proposed |
| Own text frontend, no eSpeak | Yes | Proposal |
| Own small model, with a temporary Piper voice during development | Yes | Proposal |
| Runtime | ONNX Runtime 1.28.2, see section 5.3 | Phase 0 benchmark, approved by the project owner |
| Model size | S, 2.2 million parameters, see section 5.3 | Project owner, after the Phase 0 benchmark |
| Oldest Android version | 7.0 (`minSdk 24`), see section 5.4 | Project owner |
| License for code and model | Apache-2.0 | Project owner |
| Repo name | `wrenvox` | Project owner |
| Application ID | `app.wrenvox` | Approved together with the repo name |
| Training environment | Only free services: Kaggle, with Colab as the backup | Project owner |

## 3. Approaches considered

| Approach | Pros | Cons |
|---|---|---|
| **A. Fine-tune Piper for Turkish** | Fastest start | Borderline speed on the T8, high memory, eSpeak's reading errors and its GPL dependency |
| **B. Own text frontend + small model (chosen)** | We control speed, memory, readings and licensing | Needs data generation and training |
| **C. Statistical synthesis (RHVoice style)** | Lightest | Robotic sound, which contradicts the main goal |

To lower the risk of B, the engine first runs end to end with a temporary Piper voice. The model is swapped afterwards.

## 4. Measurements behind the design

Measured on a 2.3 GHz Xeon with one thread. They show ratios, not absolute T8 values.

| Finding | Result | Effect on the design |
|---|---|---|
| Share of Piper's time spent in the decoder | 74% | The decoder will be iSTFT-based |
| Untrained iSTFT decoder doing the same job | 10-16× faster | The speed budget can be verified before training |
| Untrained full skeletons: S 2.2 M, M 5.2 M, L 9.0 M parameters | About 25×, 13× and 8× faster than Piper | Phase 0 measures these three sizes |
| ncnn vs ONNX Runtime, same models (x86) | ncnn 1.5-2.1× **slower** | The size advantage is not enough by itself; the T8 benchmark decides |
| Converting Piper's decoder to ncnn | Worked, output matches at 60 dB SNR | ncnn is a real candidate |
| Piper's dynamic int8 build | 3.4× **slower** | int8 is not the default and is not used without an ARM measurement |
| Piper peak memory (Python, long sentence) | About 320 MB | Sentence splitting and a memory limit are required |
| Splitting the Piper graph in two and decoding in chunks | First audio in 234 ms instead of 872 ms on a 7.3 s sentence | Streaming works with the temporary voice too |
| 12 frames of overlap between chunks | 124 dB SNR, no audible seam | Overlap is 12 frames for Piper |
| Share of those 234 ms spent in the acoustic part | 202 ms | Long sentences are split at clause boundaries |
| Terminating ONNX Runtime from outside during a run | Median 2 ms, worst 16 ms | Cancelling in the middle of a long computation is possible |
| `armeabi-v7a` library size | ncnn 3.2 MB, ONNX Runtime 15.4 MB | ncnn is preferred if speeds are close |

For apps that send digits and abbreviations, the current eSpeak-based reading turns `200 m` into "iki yüz me", `2. çıkış` into "iki çıkış" and `No: 12/3` into "on iki üç". It also loses the palatal k that separates `kâr` from `kar`. Organic Maps already sends distances and exits as words ("İki yüz metre sonra"), so the main risk there is street names and road numbers.

## 5. Architecture

```text
text
  │
  ▼
[1] Turkish text frontend (C++)     normalization → phones + stress
  │                                 each word keeps its position in the original text
  ▼
[2] Acoustic model                  phones → durations + intermediate frames   (cancellable)
  │
  ▼
[3] iSTFT decoder                   frames → audio, chunk by chunk             (cancellable)
  │
  ▼
[4] Android TextToSpeechService     PCM streaming, word position callbacks
```

### 5.1 Text frontend

- Written in C++17 with Python bindings. **The code that prepares training data is the same code that runs on the device.** Two separate implementations drift apart over time and feed the model wrong input.
- Prosona's `TurkishNumbers`, `RomanNumerals` and abbreviation tables are the behavioral baseline and are ported to C++. That code is GPL-3.0 in Prosona. The folder's history shows no outside contributions, so the owner can publish their own code here under Apache-2.0.
- Rules and lexicon live in TSV files that can be edited without knowing the code.
- Scope: cardinals, ordinals, decimals, times, dates, phone numbers, units, currency, percentages, addresses, abbreviations, spelled acronyms, Roman numerals, suffix harmony after an apostrophe, common foreign names.
- Phones: palatal/velar distinction for l and k-g, long vowels, behavior of ğ, word stress (final syllable by default, exceptions by rule and lexicon).
- Case conversion uses its own table. Leaving it to the system locale breaks `I/ı` and `İ/i`.
- A small adapter maps our phones to Piper's set for the temporary voice. It is deleted after Phase 3.

### 5.2 Voice model

- A small deterministic model: phones → durations and pitch → frames → spectrum. It has ConvNeXt-style blocks, an iSTFT turns the spectrum into audio, and all parts are trained together with adversarial training. Unlike VITS it has no normalizing flow and no noise, so the same text always sounds the same, and chunked output can be compared exactly with undivided output.
- The size is S from Phase 0, which had 2.2 million parameters. With the pitch predictor it has 2.4 million; the limit is 2.5 million.
- Pitch is predicted for each phone and trained against measured pitch, because deterministic models tend to sound flat.
- 24 kHz output, a clean 2:1 reduction from VoxCPM2's 48 kHz output.
- Poyraz and Esin are two speakers in one model, so file size and memory do not double. The pilot uses Poyraz only.
- The inverse FFT runs in the C++ core, not in the model, so the model exports cleanly to both runtimes.
- Speaking rate changes by scaling the model's predicted durations, not by stretching the waveform.

### 5.3 Runtime

The core reaches the runtime through a thin interface. Phase 0 writes two implementations and the loser is deleted.

- **Known crash:** SherpaTTS crashed on the T8 inside `libonnxruntime.so` with `SIGBUS (BUS_ADRALN)`. The same error is reported in [sherpa-onnx #3508](https://github.com/k2-fsa/sherpa-onnx/issues/3508) with ONNX Runtime 1.24.3, and in another project with 1.23.0. According to [SherpaTTS #148](https://github.com/woheller69/ttsEngine/issues/148) it is fixed from 1.25.0 onwards.
- **Rule:** ONNX Runtime versions older than 1.25.0 are not used.
- **Selection:** Each candidate must complete 500 load-and-synthesize cycles on the T8 without crashing. If both pass, ncnn is chosen as long as it is at most 20% slower. If only one passes, that one is chosen.
- **Phase 0 result:** ONNX Runtime 1.28.2. Both candidates completed the 500 cycles, but with one thread ncnn takes 2.43 times as long for size M (real-time factor 1.3527 against 0.5558). All numbers are in [t8.md](../../measurements/t8.md).
- **Model size:** S, chosen by the project owner. No size meets all four targets of section 1 on the T8 with one thread, but S misses only first audio:

  | ONNX Runtime, one thread | Target | S | M | L |
  |---|---|---|---|---|
  | Real-time factor | ≤ 0.30 | 0.2018 | **0.5558** | **0.9361** |
  | First audio, 7.4 s of speech in one piece | ≤ 200 ms | **329.8 ms** | **835.4 ms** | **1421.6 ms** |
  | Peak memory | ≤ 100 MB | 36.9 MB | 49.7 MB | 65.0 MB |
  | Cancel p95 | ≤ 30 ms | 16.3 ms | **37.3 ms** | **58.1 ms** |

  Bold values miss the target. The targets stay as they are. The owner expects S to stay under 200 ms for a sentence of navigation length, which is much shorter than the measured text. Phase 3a measured it with the untrained voice: three of five sentences miss the target, with up to 422.1 ms, mostly because the T8 begins a request with a low clock. The owner therefore chose two threads for the acoustic part and a shorter first clause (Task 4b of the Phase 3a plan).

### 5.4 Android service

- `minSdk 24` (Android 7.0), because the prebuilt ONNX Runtime 1.28.2 needs it. ABIs: `armeabi-v7a`, `arm64-v8a`, `x86`, `x86_64`. One APK per ABI.
- 64-bit libraries are aligned to 16 KB pages (Google Play requirement).
- No internet permission; the model ships inside the APK.
- The system TTS interface is the only connection to other apps.
- **Prosona does not benefit automatically:** it runs its own engines (Supertonic 3 and Piper) inside the app, does not use the system voice and ships only as `arm64-v8a`. Connecting it is separate work on the Prosona side and is outside this design.

## 6. Streaming and cancellation contract (mandatory from Phase 2)

Android itself cuts the playing audio when `stop` arrives. The engine's job is to return from `onSynthesizeText` quickly, because the next text waits for the same thread. The metric is therefore the time from entering `onStop` to `onSynthesizeText` returning.

1. `onStop` can arrive on different threads. It only sets an atomic cancel flag and takes no locks.
2. The flag is checked before and after every audio chunk.
3. The acoustic model can also be cancelled while it runs:
   - ONNX Runtime: `RunOptionsSetTerminate`
   - ncnn: the network runs step by step, pausing at intermediate layers, and the flag is checked at each step
4. If `audioAvailable` returns an error, synthesis ends immediately.
5. Each write is at most `getMaxBufferSize()` bytes (8192 on current Android). A 24-frame Piper chunk is 12,288 bytes, so it is written in pieces.
6. The first chunk is small; later chunks grow.
7. A new request after a cancellation carries no audio from the old request.

The temporary Piper voice is heavy, so the Phase 2 target is 100 ms. The 30 ms target applies in Phase 3 with our own model.

## 7. Synthetic data pipeline

VoxCPM2 can give different results for the same description on every run, so each voice is chosen once and locked.

1. **Voice selection:** Generate 20-30 candidates per voice; the owner picks one. Reject any candidate that resembles a well-known person. Recordings, voice descriptions or names of the real people mentioned in the first draft are never used as input at any stage, and candidates that resemble them are rejected too.
2. **Locking:** Store the chosen 10-20 second clip, its exact transcript, its description, the model version and the SHA-256 value in `training/voices/<voice>/voice.yaml`.
3. **Texts:** Sentences with clear usage rights plus templates we write ourselves. Navigation, numbers and dates, short UI words, single letters and questions are covered explicitly.
4. **Generation:** Text goes through the text frontend first. It is then spoken in cloning mode with the locked clip and its transcript supplied together.
5. **Automatic filtering:** Compare text against speech recognition, check voice similarity to the locked clip, and look for duration outliers, clipping and silence.
6. **Pronunciation check:** Normalization fixes numbers but does not guarantee pronunciation. If the source model reads `kâr` as "kar", our model learns that mistake. A list of about 200 difficult words is checked by ear; wrong ones are regenerated with a different spelling or removed.
7. **Listening check:** 100 random clips per voice are listened to.

Amount: 1 hour for the pilot (Poyraz), then 10 hours per voice to start full training. The app and the model card state that the voices are AI-generated.

## 8. Training pipeline

Kaggle is the main environment (about 30 GPU hours per week, at most 12 hours per session). Colab is the backup.

- **Resume:** At least every 30 minutes, the model, optimizer, step, random state and config hash are written to persistent storage. On start, the script finds the last valid checkpoint by itself.
- **Time awareness:** The script saves a checkpoint and exits cleanly before the session ends.
- **Interruptible generation:** Each clip's ID is a hash of its text, voice and settings. An existing clip is never regenerated.
- **Interruption test:** With a small config, the process is killed in the middle of training. An automated test verifies that the resumed run continues from the same step as an uninterrupted one.
- **Pilot gate:** Full data is not generated until the data → training → export → T8 chain has been completed with 1 hour of data.

## 9. Phases

| Phase | Work | Acceptance criteria |
|---|---|---|
| **0. T8 benchmark** | Record `abilist`. Try the current sherpa-onnx APK. Benchmark split Piper and an **untrained** Wrenvox model in three sizes with ncnn and ONNX Runtime | Runtime and model size chosen, results in `docs/measurements/t8.md` |
| **1. Text frontend** | Rules, lexicon, Python bindings, 500-example test set | 100% on navigation examples, at least 98% overall |
| **2. Core and service** | Split Piper, streaming, cancellation, system TTS registration, builds for four ABIs | Organic Maps speaks correctly on the T8; no crash or leftover audio in 200 rapid cancellations; p95 below 100 ms. **Met on 29 December 2026** on a simulated route, results in `docs/measurements/t8.md` |
| **3a. Pilot** | Poyraz, 1 hour of data, end-to-end chain | The speed, memory and cancellation targets in section 1 are met on the T8 |
| **3b. Full training** | Both voices, full data | Higher average score than Piper in a blind listening test with at least 15 people |
| **4. Accessibility** | Fast/Clear profile, word highlighting, speech on the lock screen after a reboot | At least 3 real TalkBack users have tried it, no blocking issue remains |
| **5. Release** | GitHub, F-Droid, Google Play | Published. A separate design for the English module follows |

Phases 0 and 1 do not wait for each other. Phase 3a waits for Phase 1. Speed and memory need no training, so the model size is settled in Phase 0 without spending GPU hours.

## 10. Testing approach

- **Text frontend:** A table of inputs and expected outputs. The owner approves the expected readings. Every bug found is added to the table first.
- **Core:** Chunked and unchunked output must match; cancellation at random moments; memory leaks.
- **32-bit:** Every release candidate is tried by hand on the T8. An emulator may not catch alignment faults like the one above.
- **Audio:** A fixed set of 50 sentences is generated and archived for every model version.

## 11. Risks

| Risk | Mitigation |
|---|---|
| ONNX Runtime still crashes on 32-bit | ncnn is the second candidate behind the same interface |
| Model conversion to ncnn gets stuck | iSTFT is outside the graph and the layers are standard convolutions |
| The synthetic voice sounds flat | Judge by ear in the pilot. If needed, fine-tune with 30-60 minutes of real, consented recordings |
| Free GPU time is not enough | Resume support and a small model. The work is spread over more weeks, with Colab as the backup |
| The data source of the temporary Piper voice is unclear | Development builds only, never shipped in a release |

## 12. Name, identity and repo

- **Name:** Wrenvox. A *wren* is a tiny bird that sings very loudly for its size; *vox* is Latin for "voice". The name is not tied to one language, so it stays valid when the English module arrives.
- **Repo:** `wrenvox`. On 26 December 2026 GitHub's public search showed no repo, user or topic with this name, and it was free on PyPI and npm. No trademark search was done.
- **Application ID:** `app.wrenvox`, following Prosona's `app.prosona` pattern. **It cannot be changed after release.**
- **Voices:** Poyraz (male) and Esin (female). Both are Turkish names for winds.
- **License:** Apache-2.0 for code and model, CC0 for the lexicon.

```text
wrenvox/
├── frontend/    text frontend (C++), rules and lexicon (TSV), Python bindings
├── core/        synthesis, streaming, cancellation, runtime interface
├── android/     TextToSpeechService and settings screen
├── training/    data generation, filtering, training, export
├── bench/       T8 benchmark tool
└── docs/        design, measurements
```

## 13. Left to the implementer

Layer counts and widths (within the Phase 0 budget), FFT library, speech recognition model, filtering thresholds, look of the settings screen, CI details.

## 14. Sources

- [VoxCPM2 model card](https://huggingface.co/openbmb/VoxCPM2): license, Turkish support, voice design and cloning modes
- Android source: [TextToSpeechService](https://github.com/aosp-mirror/platform_frameworks_base/blob/main/core/java/android/speech/tts/TextToSpeechService.java), [PlaybackSynthesisCallback](https://github.com/aosp-mirror/platform_frameworks_base/blob/main/core/java/android/speech/tts/PlaybackSynthesisCallback.java)
- [sherpa-onnx 2.0.4 `armeabi-v7a` build script](https://github.com/k2-fsa/sherpa-onnx/blob/v2.0.4/build-android-armv7-eabi.sh): ONNX Runtime 1.28.2
- [16 KB page sizes](https://developer.android.com/guide/practices/page-sizes)
