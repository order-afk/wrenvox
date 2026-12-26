# Phase 0: T8 Benchmark Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Path in repo:** `docs/superpowers/plans/2026-12-26-phase0-t8-benchmark.md`

**Goal:** Choose the runtime (ncnn or ONNX Runtime) and the model size (S, M or L) by measuring on the Huawei MatePad T8.

**Architecture:** No app is written. A command-line tool named `wvbench`, built with the NDK, is copied to the tablet with `adb`, runs there and prints each measurement as one JSON line. The decision is made by `decide.py`, which has its own tests, not by a person.

**Tech Stack:** C++17, CMake, Android NDK, ONNX Runtime 1.28.2, ncnn 20261020, Python 3.11+ (onnx, onnxruntime, torch CPU, pnnx 20261020, pytest), doctest, pocketfft (header-only).

**Spec:** `docs/superpowers/specs/2026-12-26-wrenvox-design.md`

## Global Constraints

- Android API 24. ABIs: `armeabi-v7a` and `arm64-v8a`.
- ONNX Runtime must not be older than 1.25.0. Pinned version 1.28.2, from the `csukuangfj/onnxruntime-libs` releases.
- No model or prebuilt library enters the repo. Scripts download them, verify SHA-256, and they are listed in `.gitignore`.
- The Piper `fahrettin` voice is for measurement only and goes into no package.
- Code license is Apache-2.0. No GPL dependency is added.
- Targets (T8, one thread): real-time factor ≤ 0.30, first audio ≤ 200 ms, peak memory ≤ 100 MB, cancel p95 ≤ 30 ms.
- `docs/measurements/` contains only numbers that came from the device. A field that was not measured stays "not measured".
- Docs, code, comments and commit messages are in English. Talk to the project owner in Turkish.

## Review Focus

1. The USB connection drops during a run: a rerun keeps the finished rows and completes the rest (Task 6).
2. The process dies with `SIGBUS`: the row is not lost; `ok:false` and `signal:7` are written (Task 6).
3. The tablet heats up and slows down: a difference of more than 15% between the first and last repeat is flagged (Task 7).
4. The model produces NaN or silence: the result is invalid even if it looks fast (Task 4).
5. The tablet turns out to be 64-bit after all: both ABIs are measured (Task 6).

## File structure

| Path | Responsibility |
|---|---|
| `scripts/t8_device.sh` | Records and checks device information |
| `bench/models/skeleton.py` | Untrained S, M and L skeletons |
| `bench/models/prepare.py` | Splits Piper, produces the ONNX and ncnn files |
| `bench/src/backend.h` | Shared interface |
| `bench/src/backend_ort.cpp`, `backend_ncnn.cpp` | The two implementations |
| `bench/src/istft.{h,cpp}` | Inverse FFT and overlap-add, later moved into `core/` |
| `bench/src/main.cpp` | The `wvbench` command |
| `bench/scripts/*.sh` | Download, build, run on the T8 |
| `bench/decide.py` | Decision rule |
| `docs/measurements/t8.md` | Results and decision |

---

### Task 1: Repo skeleton and device identity

**Files:**
- Create: `.gitignore`, `CLAUDE.md`, `scripts/t8_device.sh`
- Modify: `README.md` (currently only a title). `LICENSE` (Apache-2.0) already exists, leave it unchanged
- Create: `docs/measurements/t8-device.txt` (written by the script)

**Interfaces:**
- Produces: `docs/measurements/t8-device.txt`, one `key=value` per line. Keys: `abilist`, `abilist64`, `sdk`, `model`, `memtotal_kb`, `big_cores` (comma-separated CPU numbers)

- [x] **Step 1:** Create the repo files and extend `README.md` with a short description, the project status and links to the spec and plans. `CLAUDE.md` contains the spec and plan paths, the Global Constraints above and the rule "one session, one task". `.gitignore`: `bench/out/`, `bench/third_party/runtimes/`, `*.onnx`, `*.bin`, `*.param`.
- [x] **Step 2:** Write `scripts/t8_device.sh`. Without arguments it collects the information through `adb`. With `--check FILE` it verifies that all six keys are filled in (`abilist64` may be empty). Big cores are the CPUs with the highest value in `/sys/devices/system/cpu/cpu*/cpufreq/cpuinfo_max_freq`.
- [x] **Step 3:** Run `--check` on a file with a missing key. Expected: exit code 1 and the name of the missing key.
- [x] **Step 4 (needs the tablet):** Ask the project owner to connect the T8 with USB debugging enabled, run the script and verify with `--check`. Expected: exit code 0.
- [x] **Step 5:** `git commit -m "add repo skeleton and T8 device record"`

### Task 2: Try the prebuilt sherpa-onnx APK (needs the tablet)

The SherpaTTS crash belonged to ONNX Runtime 1.24.3. This task shows whether 1.28.2 works on the T8 without writing any code.

**Files:**
- Create: `docs/measurements/t8.md`

- [x] **Step 1:** Ask the project owner to download `sherpa-onnx-2.0.4-armeabi-v7a-tur-tts-engine-vits-piper-tr_TR-fahrettin-medium.apk` from `https://k2-fsa.github.io/sherpa/onnx/tts/apk-engine.html`. If the page has moved to a newer version, use that one and record the version.
- [x] **Step 2:** Run `adb logcat -c`, `adb install -r <apk>`, open the app, let it speak one sentence, then run `adb logcat -d | grep -E "Fatal signal|SIGBUS|libonnxruntime"`.
- [x] **Step 3:** In `t8.md`, under the heading "Prebuilt APK", record the version, the result (worked or crashed) and any crash lines.
- [x] **Step 4:** `git commit -m "record prebuilt sherpa-onnx APK result"`

A crash does not stop the plan. Task 6 tests the same library outside the app.

### Task 3: Benchmark models

**Files:**
- Create: `bench/models/skeleton.py`, `bench/models/prepare.py`
- Test: `bench/models/test_models.py`

**Interfaces:**
- Produces:
  - `build_skeleton(size: str, out_dir: Path) -> int` (total parameter count). Files: `wv_{s|m|l}_enc.onnx`, `_frame.onnx`, `_dec.onnx`
  - `split_piper(src: Path, out_dir: Path) -> SplitInfo`, `SplitInfo(cut: str, channels: int, hop: int)`. Files: `piper_a.onnx`, `piper_b.onnx`
  - `to_ncnn(onnx_path: Path, shape_a: str, shape_b: str) -> Path`

Skeleton definition (untrained weights, fixed seed 0):

| Part | S | M | L |
|---|---|---|---|
| Width `D` | 128 | 192 | 256 |
| `enc`: embedding (96 symbols) + 6 blocks + duration head (1 block + 1×1 convolution) | ✓ | ✓ | ✓ |
| `frame`: 6 blocks + 1×1 convolution to 192 channels | ✓ | ✓ | ✓ |
| `dec`: kernel-7 input convolution (192→D) + blocks + 1×1 convolution to 1026 channels | 6 blocks | 8 blocks | 8 blocks |

Block: kernel-7 depthwise convolution → 1×1 (D→3D) → ReLU → 1×1 (3D→D) → residual add. The `dec` output is the real and imaginary parts of 513 frequency bins. `n_fft=1024`, `hop=256`.

- [x] **Step 1: Write the tests**

```python
def test_parameter_counts(tmp_path):
    n = {s: build_skeleton(s, tmp_path) / 1e6 for s in "sml"}
    assert n["s"] == pytest.approx(2.2, abs=0.2)
    assert n["m"] == pytest.approx(5.2, abs=0.2)
    assert n["l"] == pytest.approx(9.0, abs=0.3)

def test_split_piper_matches_whole(piper, tmp_path):
    info = split_piper(piper, tmp_path)
    assert (info.channels, info.hop) == (192, 256)
    assert snr(run_split(tmp_path), run_whole(piper)) > 100   # scales = [0, 1, 0]

def test_12_frame_overlap_leaves_no_seam(piper, tmp_path):
    split_piper(piper, tmp_path)
    assert snr(run_chunked(tmp_path, chunk=24, overlap=12), run_split(tmp_path)) > 100

def test_ncnn_gives_the_same_result(piper, tmp_path):
    for name in ("piper_b", "wv_m_enc", "wv_m_frame", "wv_m_dec"):
        assert snr(run_ncnn(tmp_path, name), run_ort(tmp_path, name)) > 50
```

- [x] **Step 2:** Run `pytest bench/models -v`. Expected: FAIL, module missing.
- [x] **Step 3:** Write `skeleton.py` and `prepare.py`. Do not hard-code the cut point by name: it is the only input that enters the `/dec/` nodes from outside and is neither a weight nor a constant. Raise an error if there is more than one. Convert to ncnn with variable length using `pnnx model.onnx inputshape=… inputshape2=…`.
- [x] **Step 4:** Run the tests. Expected: PASS.
- [x] **Step 5:** `git commit -m "add benchmark models: Piper split and skeletons"`

`piper_a` is not converted to ncnn. If ONNX Runtime is not chosen, the temporary voice for Phase 2 is handled separately (Task 7).

### Task 4: Shared interface, two runtimes and iSTFT

**Files:**
- Create: `bench/CMakeLists.txt`, `bench/src/backend.h`, `backend_ort.cpp`, `backend_ncnn.cpp`, `istft.h`, `istft.cpp`, `main.cpp`, `bench/scripts/fetch_runtimes.sh`
- Test: `bench/tests/test_istft.cpp`, `bench/tests/test_backend.cpp`

**Interfaces:**
- Produces:

```cpp
struct Frames { int channels = 0; int count = 0; std::vector<float> data; };  // channel-major

class Backend {
 public:
  virtual ~Backend() = default;
  virtual bool Load(const std::string& dir, const std::string& model, int threads, std::string* error) = 0;
  // false: cancelled
  virtual bool RunAcoustic(const std::vector<int64_t>& ids, int frames, Frames* out) = 0;
  virtual bool RunDecoder(const Frames& in, int begin, int end, Frames* out) = 0;
  virtual void Cancel() = 0;      // callable from any thread
  virtual void ResetCancel() = 0;
};
std::unique_ptr<Backend> MakeBackend(std::string_view name);  // "ort" | "ncnn", otherwise nullptr

class Istft { public: Istft(int n_fft, int hop); void Push(const Frames& spec, std::vector<float>* pcm); void Flush(std::vector<float>* pcm); };
```

- `wvbench --backend ort|ncnn --model wv_s|wv_m|wv_l|piper|piper_b --threads N --mode speed|stress|cancel --repeat N --dir PATH`
- Each run prints a single JSON line: `backend, model, threads, abi, mode, ok, error, load_ms, acoustic_ms, first_audio_ms, total_ms, audio_ms, rtf, rtf_first, rtf_last, peak_rss_mb, cancel_p50_ms, cancel_p95_ms, cancel_max_ms, runs`

- [x] **Step 1: Write the tests**
  - `istft`: the forward transform of a 440 Hz sine is inverted; SNR > 60 dB away from the edges.
  - `istft`: the same frames pushed at once and in chunks of 24 give bit-identical output.
  - `backend`: both implementations agree above 50 dB for `wv_s` on the same input.
  - `MakeBackend("nope") == nullptr`; `Load` with a missing directory returns `false` and fills `error`.
  - For a model that produces NaN, or output with RMS below 1e-6, `wvbench` prints `ok:false`, `error:"invalid_output"`.
- [x] **Step 2:** `cmake -S bench -B bench/out/host && cmake --build bench/out/host && ctest --test-dir bench/out/host`. Expected: build error.
- [x] **Step 3:** Implement. Constants: 110 phones, 690 frames (about 8 seconds), chunks of 24 frames, overlap 12 for `piper` and half of the `dec` receptive field for the skeletons (S 21, M and L 27 frames). `first_audio_ms` is the acoustic part plus the first chunk. Peak memory is `VmHWM` from `/proc/self/status`. In `speed` mode the first repeat is a warm-up and is not counted.
- [x] **Step 4:** Run the tests. Expected: PASS.
- [x] **Step 5:** `git commit -m "add wvbench: shared interface, ORT, ncnn and iSTFT"`

### Task 5: Cancellation measurement

**Files:**
- Modify: `bench/src/backend_ort.cpp`, `backend_ncnn.cpp`, `main.cpp`
- Test: `bench/tests/test_cancel.cpp`

**Interfaces:**
- Consumes: `Backend::Cancel`, `ResetCancel`, `RunAcoustic`, `RunDecoder`
- Produces: the `cancel_*` fields in the `--mode cancel` output

- [x] **Step 1: Write the tests** (for both implementations)
  - Calling `Cancel()` during a run makes `RunAcoustic` return `false`.
  - After `ResetCancel()`, the same input gives the full result, bit-identical to the earlier run.
  - If `Cancel()` is called before a run starts, the run returns `false` without computing anything.
- [x] **Step 2:** See the tests fail.
- [x] **Step 3:** Implement.
  - ONNX Runtime: every run gets its own `OrtRunOptions`; `Cancel()` calls `RunOptionsSetTerminate`.
  - ncnn: the network runs step by step, pausing at intermediate layers (spec section 6): the outputs of all layers are `extract`ed one by one, in the order in which ncnn computes them, and the atomic flag is checked at each step. The intermediate layers are read from the `.param` file when the model loads. Pausing must not make `speed` mode slower or raise the peak memory.
  - `cancel` mode: 50 trials, with cancel moments evenly spaced between 5% and 90% of the full duration. The time runs from the `Cancel()` call until the run returns.
- [x] **Step 4:** Tests must PASS.
- [x] **Step 5:** `git commit -m "add mid-run cancellation and its measurement"`

### Task 6: Run on the T8

**Files:**
- Create: `bench/scripts/build_android.sh`, `bench/scripts/run_t8.sh`
- Test: `bench/tests/test_run_t8.sh`
- Create: `docs/measurements/t8-raw.jsonl` (written by the script)

**Interfaces:**
- Consumes: `wvbench` JSON lines, `docs/measurements/t8-device.txt`
- Produces: `t8-raw.jsonl`. If the process dies from a signal, the row is: `{"backend":…,"model":…,"threads":…,"abi":…,"mode":…,"ok":false,"signal":7}`

Measurement matrix (for every supported ABI in abilist):

| Mode | Runtime | Model | Threads | Repeats |
|---|---|---|---|---|
| speed | ort, ncnn | `wv_s`, `wv_m`, `wv_l`, `piper_b` | 1 and 4 | 10 |
| speed | ort | `piper` | 1 and 4 | 5 |
| cancel | ort, ncnn | `wv_s`, `wv_m`, `wv_l` | 1 | 50 |
| stress | ort, ncnn | `wv_m` | 1 | 500 (load and synthesize every round) |

- [x] **Step 1: Write the tests with a fake `adb`**
  - For a fake `wvbench` that kills itself with `SIGBUS`, a `signal:7` row is written and the next measurement runs.
  - The connection drops at the fifth measurement. After a rerun, the first four rows are not repeated and the total row count matches the matrix.
  - If `abilist` also contains `arm64-v8a`, the row count doubles.
- [x] **Step 2:** See the tests fail, then write the scripts. Files are copied to `/data/local/tmp/wvbench/`. Single-thread measurements are pinned to one big core with `taskset`. Wait 10 seconds between measurements.
- [x] **Step 3:** Run `bench/scripts/build_android.sh armeabi-v7a`. Expected: `file` reports `ELF 32-bit LSB … ARM`.
- [x] **Step 4 (needs the tablet):** Run `bench/scripts/run_t8.sh` with the tablet charging and its screen off.
- [x] **Step 5:** `git commit -m "add raw T8 measurements"`

### Task 7: Decision

**Files:**
- Create: `bench/decide.py`
- Test: `bench/test_decide.py`
- Modify: `docs/measurements/t8.md`, spec sections 2 and 5.3

**Interfaces:**
- Produces: `decide(rows: list[dict]) -> Decision`, `Decision(backend: str | None, size: str | None, reasons: list[str], warnings: list[str])`

Rule:
1. A runtime is eliminated unless its `stress` measurement is `ok:true, runs:500`.
2. If both remain and ncnn's single-thread real-time factor for `wv_m` is at most 1.20 times that of ONNX Runtime, choose ncnn; otherwise choose ONNX Runtime.
3. Size: the largest size that meets all four targets on the chosen runtime.
4. If no size does, return `size=None` and leave the decision to the project owner.

- [x] **Step 1: Write the tests**

```python
def test_crashing_runtime_is_eliminated():       # ort signal:7 → backend == "ncnn"
def test_ncnn_wins_when_speeds_are_close():      # 0.12 vs 0.10 → "ncnn"
def test_ort_wins_when_ncnn_is_clearly_slower(): # 0.20 vs 0.10 → "ort"
def test_largest_size_that_meets_targets():      # l uses 130 MB, m fits → "m"
def test_owner_decides_when_nothing_fits():      # size is None, reasons not empty
def test_thermal_warning():                      # rtf_last / rtf_first > 1.15 → warnings not empty
def test_both_crash():                           # backend is None
```

- [x] **Step 2:** See the tests fail, write `decide.py`, get the tests to PASS.
- [x] **Step 3:** Put the output of `python bench/decide.py docs/measurements/t8-raw.jsonl` into `t8.md` together with the table. Update the runtime and model size rows in the spec with the result.
- [x] **Step 4:** If ncnn was chosen, add a Phase 2 note to `t8.md`: for the acoustic part of the temporary Piper voice, try the `nihui/ncnn-android-piper` conversion first; if that fails, only the development build uses ONNX Runtime. (Not needed: ONNX Runtime was chosen.)
- [x] **Step 5:** `git commit -m "record Phase 0 decision"` and show the result to the project owner. Phase 2 does not start without their approval.
