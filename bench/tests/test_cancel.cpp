#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include "doctest.h"

#include <stdlib.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <functional>
#include <future>
#include <string>
#include <thread>
#include <vector>

#include "backend.h"

namespace fs = std::filesystem;

namespace {

using Clock = std::chrono::steady_clock;
using Ms = std::chrono::duration<double, std::milli>;

const std::string kModelDir = WVBENCH_MODELS;  // written by bench/models/prepare.py
constexpr int kFrames = 690;                   // as in wvbench

// One kind of run. Both implementations have to be able to stop every one that they support.
struct Case {
  std::string backend, model;
  bool acoustic;
};

const std::vector<Case> kCases = {
    {"ort", "wv_s", true},    {"ncnn", "wv_s", true},     {"ort", "wv_s", false},     {"ncnn", "wv_s", false},
    {"ort", "piper", true},   {"ort", "piper_b", false},  {"ncnn", "piper_b", false},
};

std::unique_ptr<Backend> Loaded(const std::string& name, const std::string& model, const std::string& dir = kModelDir) {
  auto backend = MakeBackend(name);
  REQUIRE(backend);
  std::string error;
  const bool ok = backend->Load(dir, model, 1, &error);
  INFO(name, " ", model, ": ", error, " (run python bench/models/prepare.py first)");
  REQUIRE(ok);
  return backend;
}

// Runs the acoustic part or the decoder on a fixed input of about `frames` frames.
std::function<bool(Frames*)> Runner(Backend& backend, const Case& test, int frames) {
  if (test.acoustic) {
    std::vector<int64_t> ids(std::max(frames / 6, 1));
    for (size_t i = 0; i < ids.size(); ++i) ids[i] = int64_t(i * 37 + 5) % 96;
    return [&backend, ids, frames](Frames* out) { return backend.RunAcoustic(ids, frames, out); };
  }
  Frames latents{192, frames, std::vector<float>(size_t(192) * frames)};
  for (size_t i = 0; i < latents.data.size(); ++i) latents.data[i] = float(std::sin(double(i * i % 1009)));
  return [&backend, latents](Frames* out) { return backend.RunDecoder(latents, 0, latents.count, out); };
}

// What a run must leave alone if it is cancelled: half a result must not look like one.
const Frames kUntouched{1, 2, {3, 4}};

bool Same(const Frames& a, const Frames& b) {
  return a.channels == b.channels && a.count == b.count && a.data == b.data;
}

double MsOf(const std::function<void()>& work) {
  const auto start = Clock::now();
  work();
  return Ms(Clock::now() - start).count();
}

struct TempDir {
  fs::path path;
  TempDir() {
    std::string name = (fs::temp_directory_path() / "wvbench_XXXXXX").string();
    REQUIRE(mkdtemp(name.data()));
    path = name;
  }
  ~TempDir() { fs::remove_all(path); }
};

// A wv_s whose decoder is a plain chain of `layers` equal convolutions, for ncnn.
void WriteModelWithChainDecoder(const fs::path& dir, int layers) {
  for (const char* part : {"wv_s_enc", "wv_s_frame"}) {
    for (const char* suffix : {".ncnn.param", ".ncnn.bin"}) {
      fs::copy_file(fs::path(kModelDir) / (std::string(part) + suffix), dir / (std::string(part) + suffix));
    }
  }
  const int weights = 192 * 192 * 7;
  std::ofstream param(dir / "wv_s_dec.ncnn.param");
  param << "7767517\n" << layers + 1 << " " << layers + 1 << "\nInput in0 0 1 in0\n";
  std::ofstream bin(dir / "wv_s_dec.ncnn.bin", std::ios::binary);
  for (int i = 0; i < layers; ++i) {
    const std::string from = i == 0 ? "in0" : std::to_string(i), to = i + 1 == layers ? "out0" : std::to_string(i + 1);
    param << "Convolution1D conv" << i << " 1 1 " << from << " " << to << " 0=192 1=7 4=3 6=" << weights << "\n";
    const uint32_t float32_tag = 0;
    bin.write(reinterpret_cast<const char*>(&float32_tag), sizeof float32_tag);
    const std::vector<float> data(weights, 1.0f / (192 * 7));
    bin.write(reinterpret_cast<const char*>(data.data()), std::streamsize(data.size() * sizeof(float)));
  }
}

}  // namespace

TEST_CASE("Cancel during a run stops it, and after ResetCancel the result is bit-identical") {
  for (const Case& test : kCases) {
    CAPTURE(test.backend);
    CAPTURE(test.model);
    CAPTURE(test.acoustic);
    auto backend = Loaded(test.backend, test.model);
    const auto run = Runner(*backend, test, kFrames);
    Frames want;
    REQUIRE(run(&want));
    Frames again;
    double full_ms = 0;
    full_ms = MsOf([&] { REQUIRE(run(&again)); });
    REQUIRE(Same(again, want));

    std::vector<double> latency_ms;
    for (const double moment : {0.1, 0.2, 0.3}) {
      CAPTURE(moment);
      const auto start = Clock::now();
      auto canceller = std::async(std::launch::async, [&] {
        std::this_thread::sleep_until(start + Ms(moment * full_ms));
        const auto now = Clock::now();
        backend->Cancel();
        return now;
      });
      Frames out = kUntouched;
      const bool completed = run(&out);
      const auto end = Clock::now();
      latency_ms.push_back(Ms(end - canceller.get()).count());
      CHECK_FALSE(completed);
      CHECK(Same(out, kUntouched));

      backend->ResetCancel();
      Frames after;
      REQUIRE(run(&after));
      CHECK(Same(after, want));
    }
    // It has to stop in the middle. Noticing the flag only at the end would take 70% of the run or more.
    std::sort(latency_ms.begin(), latency_ms.end());
    CHECK(latency_ms[1] < 0.4 * full_ms);
  }
}

// There is no block here, only layers. A runtime that stops at the end of a block has to compute all that is left,
// about 80% of the run.
TEST_CASE("ncnn stops at the end of a layer, not of a block") {
  TempDir dir;
  WriteModelWithChainDecoder(dir.path, 12);
  auto backend = Loaded("ncnn", "wv_s", dir.path.string());
  const auto run = Runner(*backend, {"ncnn", "wv_s", false}, kFrames);
  Frames want;
  REQUIRE(run(&want));
  const double full_ms = MsOf([&] { REQUIRE(run(&want)); });

  std::vector<double> latency_ms;
  for (int i = 0; i < 5; ++i) {
    const auto start = Clock::now();
    auto canceller = std::async(std::launch::async, [&] {
      std::this_thread::sleep_until(start + Ms(0.2 * full_ms));
      const auto now = Clock::now();
      backend->Cancel();
      return now;
    });
    Frames out = kUntouched;
    CHECK_FALSE(run(&out));
    const auto end = Clock::now();
    latency_ms.push_back(Ms(end - canceller.get()).count());
    backend->ResetCancel();
  }
  std::sort(latency_ms.begin(), latency_ms.end());
  CHECK(latency_ms[2] < 0.3 * full_ms);  // one layer is 8%

  Frames after;
  REQUIRE(run(&after));
  CHECK(Same(after, want));
}

TEST_CASE("Cancel before a run starts: it returns false and computes nothing") {
  for (const Case& test : kCases) {
    CAPTURE(test.backend);
    CAPTURE(test.model);
    CAPTURE(test.acoustic);
    auto backend = Loaded(test.backend, test.model);
    const auto run = Runner(*backend, test, kFrames);
    Frames want;
    REQUIRE(run(&want));
    const double full_ms = MsOf([&] { REQUIRE(run(&want)); });

    backend->Cancel();
    backend->Cancel();  // a second onStop changes nothing
    double cancelled_ms = full_ms;
    for (int i = 0; i < 3; ++i) {  // it stays cancelled until ResetCancel
      Frames out = kUntouched;
      cancelled_ms = std::min(cancelled_ms, MsOf([&] { CHECK_FALSE(run(&out)); }));
      CHECK(Same(out, kUntouched));
    }
    CHECK(cancelled_ms < full_ms / 50);  // the first layer of the wv_s decoder alone is about 1/5

    backend->ResetCancel();
    Frames after;
    REQUIRE(run(&after));
    CHECK(Same(after, want));
  }
}

TEST_CASE("a cancelled acoustic part also stops the decoder that follows") {
  for (const std::string name : {"ort", "ncnn"}) {
    CAPTURE(name);
    auto backend = Loaded(name, "wv_s");
    Frames latents, out = kUntouched;
    REQUIRE(Runner(*backend, {name, "wv_s", true}, 48)(&latents));
    backend->Cancel();
    CHECK_FALSE(backend->RunDecoder(latents, 0, 24, &out));
    CHECK(Same(out, kUntouched));
    backend->ResetCancel();
    CHECK(backend->RunDecoder(latents, 0, 24, &out));
  }
}

TEST_CASE("Cancel is harmless before Load and between runs") {
  for (const std::string name : {"ort", "ncnn"}) {
    CAPTURE(name);
    auto backend = MakeBackend(name);
    REQUIRE(backend);
    backend->Cancel();
    std::string error;
    REQUIRE(backend->Load(kModelDir, "wv_s", 1, &error));
    const auto run = Runner(*backend, {name, "wv_s", true}, 12);
    Frames out;
    CHECK_FALSE(run(&out));  // the request was cancelled while the model was loading
    backend->ResetCancel();
    CHECK(run(&out));
    backend->Cancel();
    backend->ResetCancel();
    CHECK(run(&out));
  }
}

TEST_CASE("an error of the runtime is not taken for a cancellation") {
  for (const std::string name : {"ort", "ncnn"}) {
    CAPTURE(name);
    auto backend = Loaded(name, "piper_b");
    Frames out;
    CHECK_THROWS_AS(backend->RunAcoustic({1, 2, 3}, 12, &out), std::exception);  // piper_b is only a decoder
  }
  // ONNX Runtime refuses an id that the embedding does not have.
  auto backend = Loaded("ort", "wv_s");
  Frames out;
  CHECK_THROWS_AS(backend->RunAcoustic({1000}, 12, &out), std::exception);
  CHECK(backend->RunAcoustic({1}, 12, &out));
}

// Short runs start and end while two threads call Cancel without a pause. A run that frees what Cancel is still using
// crashes here sooner or later.
TEST_CASE("Cancel from several threads while runs start and end") {
  for (const std::string name : {"ort", "ncnn"}) {
    CAPTURE(name);
    auto backend = Loaded(name, "wv_s");
    const auto run = Runner(*backend, {name, "wv_s", true}, 6);
    Frames want;
    REQUIRE(run(&want));

    std::atomic<bool> stop{false};
    std::vector<std::future<void>> cancellers;
    for (int i = 0; i < 2; ++i) {
      cancellers.push_back(std::async(std::launch::async, [&] {
        while (!stop) backend->Cancel();
      }));
    }
    int wrong = 0;
    for (int i = 0; i < 2000; ++i) {
      backend->ResetCancel();
      Frames out;
      if (run(&out) && !Same(out, want)) ++wrong;
    }
    stop = true;
    for (auto& canceller : cancellers) canceller.get();
    CHECK(wrong == 0);

    backend->ResetCancel();
    Frames out;
    REQUIRE(run(&out));
    CHECK(Same(out, want));
  }
}
