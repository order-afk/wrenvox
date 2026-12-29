# Phase 3a: Pilot Voice Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Path in repo:** `docs/superpowers/plans/2026-12-29-phase3a-pilot.md`

**Goal:** Our own model of size S speaks on the MatePad T8 and meets the speed, memory and cancellation targets, trained with one hour of the voice Poyraz.

**Architecture:** Two tracks that meet at the end. The device track puts an **untrained** model of the final shape into the app and measures it first, because speed, memory and cancellation do not depend on training. The data track chooses the voice, generates and filters one hour of speech and trains the same model on Kaggle. The last task replaces the weights and measures again.

**Tech Stack:** C++17, ONNX Runtime 1.28.2, pocketfft, Kotlin (as in Phase 2); Python 3.12, PyTorch 2.16.0, `voxcpm` 2.0.3, faster-whisper with Whisper large-v3, SpeechBrain ECAPA-TDNN, pyworld, Kaggle CLI.

**Spec:** `docs/superpowers/specs/2026-12-26-wrenvox-design.md`, sections 1, 5.2, 7, 8, 9 and 10

**Prerequisite:** Phase 2 is on `main` (#29).

## Global Constraints

- **Targets on the T8, one thread:** first audio of a navigation sentence ≤ 200 ms, real-time factor ≤ 0.30, stop p95 ≤ 30 ms, peak memory of the engine process ≤ 100 MB. No task changes a target. Since Task 4 the acoustic part may use two threads (project owner, 29 December 2026).
- Size S: at most 2.5 million parameters in the exported model. 24 kHz, hop 256, `n_fft` 1024.
- The text frontend that prepares the training data is the one that runs on the device: the installed `wrenvox_frontend` module.
- No model, clip, checkpoint or voice folder enters the repo. Text lists, code, `voice.yaml` and measurements do.
- **No real person:** no recording, name or description of a real person is used at any stage. A candidate that resembles somebody known, or one of the two people of the first draft, is rejected.
- Training texts are written for this project. Sentences of others come in Phase 3b, and only with a clear license.
- Code is Apache-2.0. No GPL dependency. Training tools that are GPL are not used either.
- **Only free services** (project owner, 29 December 2026). Kaggle is the environment and Colab the backup. If the free hours are not enough, the work takes more weeks.
- Tokens stay on the owner's computer or in Kaggle's Secrets. Never in the repo, a log, a kernel or the chat.
- `docs/measurements/` contains only numbers that came from the device.
- The temporary Piper voice and its tests stay until Phase 3b replaces it. CI job names do not change; new tests get a step in `qa-gate`.
- Docs, code, comments and commit messages are in English. Talk to the project owner in Turkish.

## Review Focus

1. The Kaggle session is killed in the middle of training: the next one continues from the last checkpoint, at the same step and with the same result (Tasks 6 and 9).
2. VoxCPM2 says a word wrongly and speech recognition writes it correctly, for example `kâr` as "kar": the clip must not get into the data (Task 8).
3. A clip has a missing or repeated word, a long silence, or begins with a rest of the reference clip (Task 8).
4. The app and the training disagree about the number of a symbol: the voice would speak nonsense without an error. It must refuse to load (Tasks 1 and 2).
5. The model predicts 0, a huge number or NaN for a duration: the text is still spoken and memory stays bounded (Task 2).

## What the plan rests on

**The T8 in Phase 0** ([t8-raw.jsonl](../../measurements/t8-raw.jsonl)), untrained S, one thread, 110 phones and 7.4 seconds of audio: acoustic part 300 ms, first audio 330 ms, real-time factor 0.2018, stop p95 16.3 ms, peak memory 36.9 MB.

**First audio, estimated** from the ratio on a PC (x86-64, random weights) and those T8 numbers, for the five sentences of `T8Test` at the pace of the temporary voice. These are not device numbers, and they leave out Android and the text frontend:

| First clause | Audio | First audio on the T8, estimated |
|---|---|---|
| `Sağa dönün.` | 0.8 s | 78 ms |
| `Yedi yüz metre sonra Sağa keskin dönün.` | 2.0 s | 137 ms |
| `250 metre sonra kavşağa girin.` | 2.1 s | 143 ms |
| `800 m sonra 3. çıkıştan çıkın,` | 2.6 s | 155 ms |
| `Üç yüz metre sonra 1453. Sokak yönünde Sağa dönün` | 3.5 s | 198 ms |

So the target is within reach, but the longest sentence has no room left for Android. That is why the device is measured before any GPU hour is spent (Task 4). The pitch predictor is included; it costs 3 to 8% of the acoustic part.

**Kaggle and VoxCPM2**, checked on 29 December 2026:

| Fact | Consequence |
|---|---|
| Kaggle gives two T4 cards with 16 GB each, about 30 hours a week and at most 12 hours per session. The P100 was retired in September 2026 | Generation runs one process per card. Training uses one card |
| A T4 has no real `bfloat16`, the default of VoxCPM2. Others report that it is emulated and several times slower, and that PyTorch still says it is supported | `"dtype": "float16"` is written into the model's `config.json`. Task 6 measures speed and listens |
| `generate` of `voxcpm` 2.0.3 has no `seed`, although the current documentation shows one | `torch.manual_seed` before every clip; the version is pinned |
| It takes a reference clip and a prompt clip with transcript together | This is the cloning mode of spec section 7, step 4 |
| Its speed on a T4 is not known. The model card gives a real-time factor of about 0.30 on an RTX 4090 | Task 6 measures it. Task 8 starts only if one hour of accepted clips needs at most 10 GPU hours |
| The web session that wrote this plan could not reach Kaggle or Hugging Face | Tasks 6 to 8 and 10 run in Claude Code on the owner's computer |

## Decisions this plan makes

| Decision | Reason |
|---|---|
| The model is deterministic: phones → durations and pitch → frames → spectrum. No normalizing flow, no noise | It is the shape that Phase 0 measured. The same text always sounds the same, and chunked output can be compared exactly. This refines "VITS-style" in section 5.2 of the spec, which Task 1 updates |
| Pitch is predicted per phone and trained against measured pitch | Deterministic models tend to sound flat, and the owner wants more emphasis than the temporary voice has |
| Durations come from an aligner that is trained along with the model | No external aligner with its own phone set and license |
| Adversarial training of the whole chain, not a separate vocoder | One export, no mismatch between two models |
| The voice format is the folder of Phase 2 with a new `type` | The app, `adb push` and the T8 scripts keep working |
| "Peak memory of the engine process" is the highest PSS of the app | RSS also counts the pages that every Android app shares, so an app without any voice already has a high one. RSS and the PSS before the voice is loaded are recorded beside it |

## File structure

| Path | Responsibility |
|---|---|
| `training/wrenvox_train/symbols.py` | Words of the frontend → symbol ids |
| `training/wrenvox_train/model.py` | The model. Replaces `bench/models/skeleton.py` as the reference for size S |
| `training/wrenvox_train/export.py` | Weights → voice folder |
| `training/wrenvox_train/{data,losses,train}.py` | Training |
| `training/wrenvox_train/{texts,generate,filter,evaluate}.py` | Texts, clips, filtering, evaluation |
| `training/kaggle/` | Kernel folder and `kaggle_run.sh`, which starts a run and fetches its output |
| `training/texts/*.tsv`, `training/voices/poyraz/voice.yaml` | Text lists; the locked voice |
| `core/src/wren_text.{h,cpp}`, `wren_voice.{h,cpp}` | Our voice in the core |
| `core/src/istft.{h,cpp}` | Moved from `bench/src/` |
| `scripts/t8_voice.sh` | Measures a voice folder on the T8 |

**Voice folder of our model:** `encoder.onnx`, `frames.onnx`, `decoder.onnx`, `voice.tsv`. `voice.tsv` has the lines of Phase 2 (`sample_rate`, `hop`, `overlap`, `chunks`, `id ⇥ symbol ⇥ number`) and:

| Key | Value |
|---|---|
| `type` | `wren1`. A folder without this key is a Piper voice |
| `n_fft` | 1024 |
| `chunks` | `24 48` to begin with. Task 4 checks them |
| `trained_steps` | 0 for an untrained voice |

---

## Device track

### Task 1: Model and voice folder

**Files:**
- Create: `training/pyproject.toml`, `training/wrenvox_train/{__init__,symbols,model,export}.py`
- Modify: `.github/workflows/ci.yml`, `.gitignore` and `scripts/check_repo_policy.sh` with its test (no `flac`, `wav`, `mp3` or `ogg` in the repo), section 5.2 of the spec
- Test: `training/tests/{test_symbols,test_model,test_export}.py`

**Interfaces:**
- Consumes: `wrenvox_frontend.process`, `frontend/data/phone_inventory.tsv`, the layers of `bench/models/skeleton.py`
- Produces:

```python
SYMBOLS: list[str]                      # position = id; pad, ^, $, space, the marks , . ? ! and the phones
def clauses(words: list[Word]) -> list[list[int]]       # ids per clause: ^ ... mark $
class Wren(nn.Module):                  # width 128: 6 encoder, 6 frame and 6 decoder blocks
    def encode(self, ids) -> tuple[Tensor, Tensor]      # (1, T) -> hidden (1, 128, T), durations (1, 1, T) in frames
    def frames(self, stretched) -> Tensor               # (1, 128, F) -> (1, 192, F)
    def decode(self, frames) -> Tensor                  # (1, 192, F) -> (1, 1026, F): real, then imaginary parts
def export(model: Wren, out_dir: Path, trained_steps: int) -> None
```

  - `python -m wrenvox_train.export --untrained --out DIR`. Every phone then lasts 6 frames, because random durations would say nothing about the speed; the temporary voice has 5 to 7

- [x] **Step 1: Write the tests**
  - `SYMBOLS` has 63 entries and no duplicates: 8 special ones, 23 consonants and each of the 8 vowels plain, stressed (`ˈa`), long (`aː`) and both (`ˈaː`). It is built from `phone_inventory.tsv`.
  - `Geldin mi? Evet, geldim.` gives three clauses that end with `?`, `,` and `.`; `👍` and empty text give none; two words have one space between them; a clause has at most 120 phones and is cut like in `piper_text.cpp`.
  - The exported parts have at most 2.5 million parameters together.
  - Exported and PyTorch output agree within 1e-4 for 1, 37 and 120 phones.
  - The spectrum of chunks with the overlap of `voice.tsv` matches the undivided one with an SNR over 60 dB. The decoder sees 21 frames to each side, so 21 is always enough. The test finds the smallest overlap that is, and `voice.tsv` must have it. With weights that are not trained this shows only that the code is right; Task 10 repeats it.
- [x] **Step 2:** `pytest training/tests -v`. Expected: import errors. **Step 3:** Implement. Pitch: two blocks and a 1×1 convolution predict it from the encoder output, a convolution of width 3 adds it to the hidden states. Durations leave the model as frames, after `exp`.
- [x] **Step 4:** Tests PASS. Add them to `qa-gate`, after the Python module of the frontend.
- [x] **Step 5:** `git commit -m "add the Wrenvox model and its voice folder"`

### Task 2: Our voice in the core

**Files:**
- Create: `core/src/wren_text.{h,cpp}`, `core/src/wren_voice.{h,cpp}`, `core/src/voice_table.{h,cpp}` (reading `voice.tsv`, moved out of `piper_text.cpp`), `core/tests/write_duration_voice.py` (the hand-made models)
- Move: `bench/src/istft.{h,cpp}` → `core/src/`, `bench/tests/test_istft.cpp` → `core/tests/`
- Modify: `core/src/engine.cpp` (chooses the voice by `type`), `core/CMakeLists.txt`, `bench/CMakeLists.txt`, `.github/workflows/ci.yml`
- Test: `core/tests/{test_wren_text,test_wren_voice}.cpp`, `training/tests/test_core_parity.py`

**Interfaces:**
- Consumes: `Voice`, `Clause`, `Frames`, `DecodeWithOverlap`, `Model`, `Istft`, the voice folder of Task 1
- Produces: `std::unique_ptr<Voice> LoadWrenVoice(const std::string& voice_dir, int threads, std::string* error)`. `Engine::Load` and the app do not change

- [x] **Step 1: Write the tests**

| Situation | Expected |
|---|---|
| All 653 golden inputs | `wvsay --ids` equals `clauses` of `symbols.py` |
| `chunks()` against one decoder run over all frames | SNR over 60 dB, same length |
| Audio of the core against PyTorch with `torch.istft` | SNR over 60 dB |
| `voice.tsv` lacks a symbol, has an unknown one, or two with the same number | Does not load; the error names the symbol |
| Durations of 0, −1, NaN, infinity and 10,000 (small hand-made models) | Every phone gets 1 to 200 frames; the text is spoken |
| Rate 0.25, 1 and 4 | Durations divided by the rate; every phone keeps at least one frame |
| `Cancel` in the encoder, the frame part and the decoder | As in `test_piper_voice.cpp`: returns false, `*out` unchanged, bit-identical after `ResetCancel` |
| A Piper folder | Loads as before; all tests of Phase 2 pass unchanged |

- [x] **Step 2:** See them fail. **Step 3:** Implement. Each `RunDecoder` call computes the spectrum of its frames plus two on each side, runs a new `Istft` over it and cuts out its own samples, so the voice keeps no state between chunks.
- [x] **Step 4:** Tests PASS, also with `-fsanitize=address,undefined`. Add them to `qa-gate`.
- [x] **Step 5:** `git commit -m "add our own voice to the core"`

### Task 3: Measuring a voice on the T8

**Files:**
- Create: `scripts/t8_voice.sh`, `scripts/t8_common.sh` (what both scripts source), `docs/measurements/t8-phase3a.jsonl` (in Task 4)
- Modify: `android/app/src/main/java/app/wrenvox/WrenvoxApp.kt`, `android/app/src/androidTest/java/app/wrenvox/T8Test.kt`, `scripts/t8_phase2.sh`
- Test: `scripts/test_t8_voice.sh`, `android/app/src/test/java/app/wrenvox/VoiceThreadsTest.kt`

**Interfaces:**
- Consumes: `T8Test`, the parts of `t8_phase2.sh` (moved into a file that both scripts source)
- Produces: `scripts/t8_voice.sh VOICE_FOLDER`. The rows are those of Phase 2 plus `trained_steps`, `rtf` and, in the last row, `mode: "memory"` with `peak_mb`

- [x] **Step 1: Write the tests** with the fake `adb`: exit code 1 if `first_audio_ms` > 200 for one of the five sentences, `rtf` > 0.30, `stop_p95_ms` > 30, `peak_mb` > 100, `leftover` > 0 or `ok` is false; the voice that was on the tablet is there again afterwards; `test_t8_phase2.sh` passes; only its setup also copies the shared file.
- [x] **Step 2:** See them fail. **Step 3:** Implement.
  - Our voice uses **one** thread, the Piper voice up to four.
  - `rtf`: the time until the last `onAudioAvailable` divided by the length of the audio, for a text of about 7 seconds. Android blocks the engine once 500 ms are waiting, so the test uses `synthesizeToFile`: its callback writes to a file and does not wait.
  - `peak_mb`: the highest `Debug.getPss()`, sampled every 200 ms during the 200 cancellations. The row also has `base_mb`, the PSS before the voice is loaded, and `peak_rss_mb`, `VmHWM` of `/proc/self/status`. The test itself runs in the app's process and is counted.
- [x] **Step 4:** PASS, and one short run on an emulator with the untrained voice. **Step 5:** `git commit -m "measure our own voice on the T8"`

### Task 4: Gate: the untrained voice on the T8 (needs the tablet)

- [x] **Step 1:** `python -m wrenvox_train.export --untrained --out bench/out/voice-untrained`, then `scripts/t8_voice.sh bench/out/voice-untrained`. It sounds like noise: turn the tablet's volume down first.
- [x] **Step 2:** Compare with the targets.
- [x] **Step 3:** If a target is missed, stop and show the owner the numbers with these options. Task 8 does not start before this is decided.

| Missed | Options, cheapest first |
|---|---|
| First audio | Shorter first clause: cut long clauses at a word, so that the first part has about 30 phones; two threads for the acoustic part; four instead of six frame blocks |
| Stop p95 | Smaller chunks at the end of the schedule |
| Peak memory | Settings of ONNX Runtime's memory arena; shorter clauses |

- [x] **Step 4:** Record the rows in `docs/measurements/t8-phase3a.jsonl` and `t8.md`. `git commit -m "record the untrained voice on the T8"`

**Result:** first audio missed its target, and the run measured too few stops. The numbers, the reason and the owner's decision are in [t8.md](../../measurements/t8.md#phase-3a-the-untrained-voice). The gate stays closed until Task 4b has passed.

### Task 4b: First audio under 200 ms (added after Task 4; needs the tablet)

The owner chose two options of the table together: two threads for the acoustic part and a shorter first clause. Estimated from Task 4, neither is enough alone: about 270 ms for the longest sentence with two threads, about 250 ms with a first clause of 30 phones, about 160 ms with both.

**Files:**
- Modify: `core/src/wren_text.cpp`, `training/wrenvox_train/symbols.py` (the shorter first clause, the same in both), `core/src/wren_voice.cpp` (threads), `android/app/src/androidTest/java/app/wrenvox/T8Test.kt` (the stops)
- Test: `core/tests/{test_wren_text,test_wren_voice}.cpp`, `training/tests/`, `scripts/test_t8_voice.sh` if the rows change

**Interfaces:** `WrenClauses`, `clauses` and `LoadWrenVoice` keep their signatures. The Piper voice does not change.

- [x] **Step 1: Write the tests**

| Situation | Expected |
|---|---|
| The first clause of a text has more than about 30 phones | It is cut between two words, ends with a comma and has no pause behind it |
| It is shorter, or a later clause is long | As before: a later clause has up to 120 phones |
| All 653 golden inputs | `wvsay --ids` still equals `clauses` of `symbols.py` |
| The sound of the voice with one and with two threads | SNR over 60 dB, same length |

- [x] **Step 2:** See them fail. **Step 3:** Implement. `encoder.onnx` and `frames.onnx` get two threads, `decoder.onnx` keeps one.
  - The limit is 31 phones and not 30: two of the five sentences of `T8Test` have 31, and would lose only their last word.
  - The app chooses the number of threads, so `voiceThreads` in `WrenvoxApp.kt` and `VoiceThreadsTest.kt` changed too. The tests that need one long clause (`test_export.py`, `test_core_parity.py`) were adapted.
- [x] **Step 4:** Find out why only 127 of 200 stops were measured, and correct the test without a lower minimum. To check first: our voice is so fast that it mostly waits for Android in `audioAvailable`. A stop that comes then is seen in the callback before `onStop`, and `Synthesizer.onStopped` leaves it out.
- [ ] **Step 5:** Tests PASS. The owner runs `scripts/t8_voice.sh bench/out/voice-untrained`. Expected: exit code 0. If a target is missed, stop and show the owner the numbers.
- [ ] **Step 6:** Record the rows as in Task 4. Whether the cut can be heard is judged with the trained voice in Task 11.

## Data track

### Task 5: Texts

**Files:**
- Create: `training/texts/{navigation,numbers,interface,letters,questions,general,difficult,evaluation}.tsv`, `training/wrenvox_train/texts.py`
- Test: `training/tests/test_texts.py`

**Interfaces:**
- Produces: `python -m wrenvox_train.texts --check` and `build() -> list[Text]` with `Text(id: str, source: str, written: str, spoken: str, ids: list[list[int]])`. `spoken` is the output of `normalize`; this is what VoxCPM2 reads

- [x] **Step 1: Write the tests**
  - About 1,100 texts, the difficult words included: 1.3 hours, so that one hour is left after rejections; each speaks for an estimated 1 to 12 seconds.
  - Shares by estimated length: navigation 30%, numbers, dates and times 20%, interface words and single letters 10%, questions and exclamations 10%, general sentences 30%.
  - Every phone, stressed and unstressed vowel occurs at least 20 times, every mark at least 50 times.
  - `difficult.tsv` has about 200 words such as `kâr`, `hâlâ`, `lağım`, `Beyoğlu`, each within a short sentence, with the reading that is right.
  - `evaluation.tsv` has 50 sentences, 20 of them navigation. None of them, and none of the 20 sentences that the owner approved by ear in Phase 1, is in a training list.
  - Numbers such as 200 stay "iki yüz" in `spoken`.
- [x] **Step 2:** See them fail. **Step 3:** Write the lists and `texts.py`. General sentences are written for this project: everyday, neutral, no real persons, no quotations.
- [x] **Step 4:** PASS, with a step in `qa-gate`. Show the owner 30 random texts and all of `difficult.tsv`; the owner corrects what sounds unnatural.
  - The owner approved the texts and the readings of `difficult.tsv` on 2026-12-29, without corrections.
- [x] **Step 5:** `git commit -m "add the texts of the pilot"`

### Task 6: Kaggle probe (owner's computer)

**Files:**
- Create: `training/kaggle/{kernel-metadata.json,run.py}`, `training/kaggle_run.sh`, `docs/training.md`
- Test: `scripts/test_kaggle_run.sh` (with a fake `kaggle`)

**Interfaces:**
- Produces: `training/kaggle_run.sh STEP [--accelerator none|t4] [--max-hours H]` starts a private kernel that clones the public repo at the current commit and runs STEP, waits, and fetches the output into `training/out/STEP/`. It refuses a commit that is not on GitHub

- [ ] **Step 1 (owner):** A Kaggle account with a verified phone number. The owner creates the API token and puts it where the Kaggle CLI looks for it. Nobody pastes it anywhere.
- [ ] **Step 2:** Test and write the script: a private kernel always; a running kernel is not started twice; `error` and `cancelled` give exit code 1.
- [ ] **Step 3: How runs end** (no GPU): three small kernels write a file and then finish, raise an exception and run into `--timeout`. Write into `docs/training.md` in which cases the file can still be fetched, and whether a kernel can read the output of its own previous version.
- [ ] **Step 4: Decide the storage** by that result. If the output of a killed run is kept, checkpoints stay in `/kaggle/working`. If not, a checkpoint goes to a private Kaggle dataset every 30 minutes, with a token from Kaggle's Secrets; check that the secret survives a push.
- [ ] **Step 5: VoxCPM2 on a T4:** 20 texts of Task 5 with a designed voice, in `float16` and in `bfloat16`. Record the real-time factor, the memory, and whether the audio of `float16` is clean. The owner listens to five pairs.
- [ ] **Step 6:** Compute the GPU hours for Task 8 with 30% rejected clips. Over 10 hours: stop and show the owner the options: fewer diffusion steps, or the same work spread over more weeks of the free quota.
- [ ] **Step 7:** `git commit -m "add the Kaggle runs"`

### Task 7: Choosing Poyraz (owner's computer and ears)

**Files:**
- Create: `training/voices/poyraz/{descriptions.tsv,voice.yaml}`, `training/wrenvox_train/voices.py`
- Test: `training/tests/test_voices.py`

- [ ] **Step 1:** Write six descriptions of a calm, clear, adult male Turkish voice that differ in pitch, pace and warmth. No names, no "like …". The owner's wish from Phase 2: slower and with more emphasis than the temporary voice.
- [ ] **Step 2:** Generate 24 candidates, four per description, each with the same three sentences: navigation, general, question. Remove those that recognition does not understand.
- [ ] **Step 3:** Build one local HTML page with players in random order and no descriptions. The owner picks a voice, and a second one as a reserve. **The owner confirms that neither resembles a person they know or somebody well known.**
- [ ] **Step 4:** Check that cloning keeps the voice: ten texts with the chosen clip as reference and prompt. Speaker similarity to the clip and between the ten is recorded; the owner listens.
- [ ] **Step 5:** Write `voice.yaml`: transcript, description, seed, `voxcpm` version, revision of the weights, SHA-256 of the clip, similarity numbers, date of the owner's choice. The test checks the fields. The clip itself stays outside the repo, in a private Kaggle dataset and on the owner's computer.
- [ ] **Step 6:** `git commit -m "lock the voice Poyraz"`

### Task 8: One hour of clean clips (owner's computer)

**Files:**
- Create: `training/wrenvox_train/{generate,filter}.py`
- Test: `training/tests/{test_generate,test_filter}.py`

**Interfaces:**
- Consumes: `build()`, `voice.yaml`, `kaggle_run.sh`
- Produces: a private Kaggle dataset with `clips/ID.flac` (24 kHz, mono) and `manifest.tsv` (`id`, `spoken`, `seconds`, `cer`, `similarity`, `status`)

- [ ] **Step 1: Write the tests** with a fake generator and a fake recognizer
  - The ID is a hash of text, voice, settings and seed. A second run generates nothing; a run that was killed leaves no half-written clip.
  - A clip is rejected for: character error rate over 5% against `spoken`. Recognition writes "200", so its text goes through `normalize` first; marks and case are ignored; a missing or repeated word; similarity below the limit; more than 0.3 seconds of silence at an end or 0.8 seconds inside; clipping; a speaking rate more than 2.5 deviations from the mean of its category.
  - A rejected text is tried again with a new seed, at most three times.
- [ ] **Step 2:** See them fail. **Step 3:** Implement. 48 kHz is reduced to 24 kHz with a proper low-pass filter; silence at the ends is cut to 50 ms.
- [ ] **Step 4:** Generate on both cards. Set the similarity limit from Task 7: the lowest value among its ten clips.
- [ ] **Step 5: Difficult words (owner):** a page with all 200 clips and the reading that is right. The owner marks the wrong ones. They are generated again with a different spelling, or removed, together with every training text that has the word.
- [ ] **Step 6: Random check (owner):** 100 random accepted clips. More than three bad ones: tighten the filter and repeat this step.
- [ ] **Step 7:** Record counts, hours, rejection reasons and GPU hours in `docs/training.md`. `git commit -m "generate the data of the pilot"`

### Task 9: Training that survives an interruption

**Files:**
- Create: `training/wrenvox_train/{data,losses,train}.py`, `training/configs/{pilot,tiny}.yaml`
- Test: `training/tests/{test_data,test_losses,test_train}.py`

**Interfaces:**
- Consumes: `Wren`, `manifest.tsv`, the storage of Task 6
- Produces: `python -m wrenvox_train.train --config FILE --data DIR --store DIR --max-hours H`

- [ ] **Step 1: Write the tests**
  - **Interruption:** with `tiny.yaml` on the CPU, the process is killed with `SIGKILL` at a random step. The resumed run ends with weights that are bit-identical to those of an undisturbed run.
  - A half-written or damaged newest checkpoint is skipped, and the one before is used.
  - A different config, symbol table or manifest than in the checkpoint is an error, not a silent new start.
  - `--max-hours` ends the run with a checkpoint and exit code 0.
  - The aligner gives every phone at least one frame, and the durations add up to the clip.
  - Training on four clips for 200 steps lowers the spectrum loss by half.
- [ ] **Step 2:** See them fail. **Step 3:** Implement. A checkpoint has the model, discriminators, optimizers, step, random states, position in the data and the hashes of config, symbols and manifest; it is written to a temporary name, then renamed. The last three are kept.

| Loss | Weight |
|---|---|
| Log-mel spectrum, 100 bands, L1 | 45 |
| Adversarial (least squares), discriminators over periods 2, 3, 5, 7, 11 and over spectra of three sizes | 1 |
| Feature matching | 2 |
| Duration and pitch, in the log domain, L2 | 1 each |
| Aligner: forward sum, and from step 5,000 the difference to the hard path | 2 each |

  Random windows of 64 frames are decoded. Pitch is measured with pyworld and averaged per phone; phones without voice get no pitch loss. Mixed precision is `float16` with a gradient scaler.

- [ ] **Step 4:** PASS, with a step in `qa-gate` that takes less than three minutes. **Step 5:** `git commit -m "add training that can be interrupted"`

### Task 10: Training the pilot (owner's computer)

**Files:**
- Create: `training/wrenvox_train/evaluate.py`
- Modify: `docs/training.md`
- Test: `training/tests/test_evaluate.py`

- [ ] **Step 1:** 1,000 steps on Kaggle. Record steps per second and memory, kill the run once on purpose and resume it.
- [ ] **Step 2:** Train up to 100,000 steps or 20 GPU hours, whichever is first. Every 10,000 steps the 50 sentences of `evaluation.tsv` are spoken and archived with the step in the name.
- [ ] **Step 3:** `evaluate.py`: character error rate of Whisper on the 50 sentences for the pilot, the source clips of the same texts and the temporary Piper voice; the spread of the pitch of pilot and source, because a flat voice shows there first.
- [ ] **Step 4:** Export the best step. Repeat the chunk test of Task 1 with the trained weights and set `overlap` to the smallest value over 60 dB.
- [ ] **Step 5:** Record everything in `docs/training.md`. `git commit -m "train the pilot voice"`

### Task 11: Acceptance on the T8 (needs the tablet)

- [ ] **Step 1:** `scripts/t8_voice.sh` with the trained voice. Expected: exit code 0. If a target is missed, use the table of Task 4.
- [ ] **Step 2:** The owner listens on the tablet: the example of Android's settings and ten evaluation sentences, first Piper, then the pilot, without being told which is which.
- [ ] **Step 3: Questions for the owner,** with the numbers of Task 10 beside them:
  - Is every sentence understandable?
  - Does the source voice itself sound flat or robotic? If so, one hour or ten make no difference, and Task 7 is repeated before Phase 3b.
  - Does the pilot sound worse than its source? That is expected after one hour and is what Phase 3b improves.
- [ ] **Step 4:** Record the results in `docs/measurements/t8-phase3a.jsonl`, `t8.md` and the spec's row of Phase 3a. Write down what Phase 3b needs: hours of data, GPU hours, weeks. `git commit -m "record the pilot voice on the T8"`

## Order

Tasks 1 to 4b depend on each other. Task 5 needs Task 1, Task 6 needs Task 5, and then 7, 8. Task 9 needs Task 1 and can be done at any time after it. Task 8 waits for the gate in Task 4, which opens when Task 4b has passed. Task 10 needs 8 and 9. **One session, one task.**

## Not in this phase

- Esin, ten hours per voice, the listening test with 15 people, deleting the Piper voice: Phase 3b.
- The voice inside the APK and speech before the first unlock: Phase 3b, once there is a voice worth shipping.
- Speech at high rates for TalkBack users, word highlighting: Phase 4. The durations that word highlighting needs exist from Task 2 on.
- Good sound. The pilot proves the chain; one hour of data is not expected to be enough.

## Definition of done

The trained pilot meets all four targets on the T8 in `t8-phase3a.jsonl`; an interrupted training run continues bit-identically in CI; the chain from texts to the voice on the tablet can be repeated with the commands in `docs/training.md`; the owner has decided whether Poyraz goes into Phase 3b.
