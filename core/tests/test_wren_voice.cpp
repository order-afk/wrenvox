// The tests run two voices of the format of our own model. Install the training tools (training/pyproject.toml) and
// write them first:
//   python -m wrenvox_train.export --untrained --out bench/out/wren-untrained
//   python core/tests/write_duration_voice.py --out bench/out/wren-durations
// The test of Engine::Load also needs the Piper voice: see test_piper_voice.cpp.
#include "wren_voice.h"

#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include "doctest.h"

#include <stdlib.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <functional>
#include <future>
#include <iterator>
#include <limits>
#include <memory>
#include <stdexcept>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

#include "snr.h"  // from bench/tests
#include "wrenvox/engine.h"
#include "wrenvox/frontend.h"

namespace fs = std::filesystem;
using namespace wrenvox;

namespace {

using Clock = std::chrono::steady_clock;
using Ms = std::chrono::duration<double, std::milli>;

// The real shape with random weights. Every phone lasts 6 frames.
const std::string kUntrained = WREN_UNTRAINED;
// The duration of a phone is kDurations[id % 8], and every frame of it holds id + 1: see write_duration_voice.py.
const std::string kDurationVoice = WREN_DURATIONS;
constexpr float kInfinity = std::numeric_limits<float>::infinity();
constexpr float kNaN = std::numeric_limits<float>::quiet_NaN();
constexpr float kDurations[] = {0, -1, kNaN, kInfinity, 10000, 8, 2, 100};

constexpr char kTurnRight[] = "İki yüz metre sonra sağa dönün.";

std::unique_ptr<Voice> Loaded(const std::string& dir, int threads = 1) {
  std::string error;
  std::unique_ptr<Voice> voice = LoadWrenVoice(dir, threads, &error);
  INFO(error, " (write the voices first: see the top of this file)");
  REQUIRE(voice);
  CHECK(error.empty());
  return voice;
}

std::unique_ptr<Frontend> LoadedFrontend() {
  std::unique_ptr<Frontend> frontend = Frontend::Load(DATA_DIR, nullptr);
  REQUIRE(frontend);
  return frontend;
}

// The text has to be a single clause.
Clause ClauseOf(const Voice& voice, std::string_view text) {
  const std::vector<Clause> clauses = voice.Prepare(LoadedFrontend()->Process(text));
  REQUIRE(clauses.size() == 1);
  return clauses[0];
}

// A clause of any length. The voice does not care whether it means something.
Clause ClauseOfSize(int count) {
  Clause clause;
  for (int i = 0; i < count; ++i) clause.ids.push_back(i * 7 % 63);
  return clause;
}

Frames Acoustic(Voice& voice, const Clause& clause, float rate) {
  Frames out;
  REQUIRE(voice.RunAcoustic(clause, rate, &out));
  return out;
}

// A CHECK of the vectors themselves would print every sample.
bool Same(const std::vector<float>& a, const std::vector<float>& b) { return a == b; }
bool Same(const Frames& a, const Frames& b) {
  return a.channels == b.channels && a.count == b.count && Same(a.data, b.data);
}

// The files of a voice without `missing`, and with another first line in voice.tsv if `type` is given.
struct VoiceFolder {
  explicit VoiceFolder(const std::string& missing, const std::string& type = "") {
    std::string name = (fs::temp_directory_path() / "wren_voice.XXXXXX").string();
    if (!mkdtemp(name.data())) throw std::runtime_error("cannot create " + name);
    path = name;
    for (const char* file : {"encoder.onnx", "frames.onnx", "decoder.onnx"}) {
      if (file != missing) fs::create_symlink(fs::absolute(kDurationVoice) / file, fs::path(path) / file);
    }
    if (missing == "voice.tsv") return;
    std::ifstream in(kDurationVoice + "/voice.tsv", std::ios::binary);
    std::ofstream out(path + "/voice.tsv", std::ios::binary);
    std::string line;
    std::getline(in, line);
    out << (type.empty() ? line : "type\t" + type) << "\n" << in.rdbuf();
  }
  ~VoiceFolder() { fs::remove_all(path); }
  VoiceFolder(const VoiceFolder&) = delete;
  VoiceFolder& operator=(const VoiceFolder&) = delete;

  std::string path;
};

struct Recorder : AudioSink {
  bool Write(const int16_t* samples, int count) override {
    audio.insert(audio.end(), samples, samples + count);
    return true;
  }
  std::vector<int16_t> audio;
};

// One of the steps of the voice on a fixed input. *out is what the voice must leave alone if the run is cancelled.
struct Step {
  std::string name;
  std::function<bool(std::vector<float>* out)> run;
};

std::vector<Step> Steps(Voice& voice) {
  const auto acoustic = [&voice](const Clause& clause, float rate) {
    return [&voice, clause, rate](std::vector<float>* out) {
      Frames frames{1, int(out->size()), *out};
      const Frames before = frames;
      const bool completed = voice.RunAcoustic(clause, rate, &frames);
      if (!completed) CHECK(Same(frames, before));
      *out = frames.data;
      return completed;
    };
  };
  Frames latents{192, 690, std::vector<float>(192 * 690)};
  for (size_t i = 0; i < latents.data.size(); ++i) latents.data[i] = float(std::sin(double(i * i % 1009)));
  const auto decoder = [&voice, latents](std::vector<float>* out) {
    return voice.RunDecoder(latents, 0, latents.count, out);
  };
  // The encoder has more to compute than the frame part if every phone gets a single frame, and next to nothing if each
  // one gets 60. The cancellations come in the first third of a step, so they meet the part in the name.
  return {{"encoder", acoustic(ClauseOfSize(4000), 100)},
          {"frame part", acoustic(ClauseOfSize(60), 0.1f)},
          {"decoder", decoder}};
}

const std::vector<float> kUntouched{3, 4};

double MsOf(const std::function<void()>& work) {
  const auto start = Clock::now();
  work();
  return Ms(Clock::now() - start).count();
}

}  // namespace

TEST_CASE("the voice says what the engine needs to know") {
  const auto voice = Loaded(kUntrained);
  CHECK(voice->sample_rate() == 24000);
  CHECK(voice->chunks() == std::vector<int>{24, 48});
  CHECK(ClauseOf(*voice, "kâr").ids.size() == 6);
}

TEST_CASE("only the acoustic part computes with more than one thread") {
  const auto count = [] {
    return std::distance(fs::directory_iterator("/proc/self/task"), fs::directory_iterator());
  };
  const auto before = count();
  std::string error;
  const auto one = LoadWrenVoice(kUntrained, 1, &error);
  CHECK(count() == before);  // only the one that calls it
  const auto two = LoadWrenVoice(kUntrained, 2, &error);
  CHECK(count() == before + 2);  // one more for the encoder and one for the frame part
}

TEST_CASE("the voice sounds the same with one and with two threads") {
  const auto audio = [](int threads) {
    const auto voice = Loaded(kUntrained, threads);
    const Frames frames = Acoustic(*voice, ClauseOf(*voice, kTurnRight), 1);
    std::vector<float> out;
    REQUIRE(voice->RunDecoder(frames, 0, frames.count, &out));
    return out;
  };
  const std::vector<float> one = audio(1), two = audio(2);
  REQUIRE(two.size() == one.size());
  CHECK(Snr(two.data(), one.data(), one.size()) > 60);
}

TEST_CASE("decoding in the chunks of the voice leaves no seam") {
  const auto voice = Loaded(kUntrained);
  const Clause clause = ClauseOf(*voice, kTurnRight);
  const Frames frames = Acoustic(*voice, clause, 1);
  const std::vector<int>& chunks = voice->chunks();
  REQUIRE(frames.channels == 192);
  REQUIRE(frames.count == int(clause.ids.size()) * 6);
  REQUIRE(frames.count > chunks[0] + chunks[1]);  // so there are at least three

  std::vector<float> whole, chunked;
  REQUIRE(voice->RunDecoder(frames, 0, frames.count, &whole));
  CHECK(whole.size() == size_t(frames.count) * 256);
  size_t i = 0;
  for (int begin = 0, end; begin < frames.count; begin = end) {
    end = std::min(begin + chunks[std::min(i++, chunks.size() - 1)], frames.count);
    std::vector<float> part;
    REQUIRE(voice->RunDecoder(frames, begin, end, &part));
    REQUIRE(part.size() == size_t(end - begin) * 256);
    chunked.insert(chunked.end(), part.begin(), part.end());
  }
  REQUIRE(chunked.size() == whole.size());
  CHECK(Snr(chunked.data(), whole.data(), whole.size()) > 60);
}

TEST_CASE("a chunk does not depend on the one before it") {
  const auto voice = Loaded(kUntrained);
  const Frames frames = Acoustic(*voice, ClauseOf(*voice, kTurnRight), 1);
  std::vector<float> first, other, again;
  REQUIRE(voice->RunDecoder(frames, 24, 72, &first));
  REQUIRE(voice->RunDecoder(frames, 0, 24, &other));
  REQUIRE(voice->RunDecoder(frames, 24, 72, &again));
  CHECK(Same(again, first));
}

TEST_CASE("every phone gets 1 to 200 frames, whatever the model predicts") {
  const auto voice = Loaded(kDurationVoice);
  const Clause clause = ClauseOfSize(63);
  const struct {
    float rate;
    int frames[8];
  } rows[] = {
      // Predicted: 0, -1, NaN, infinity, 10000, 8, 2 and 100
      {1, {1, 1, 1, 200, 200, 8, 2, 100}},
      {0.25f, {1, 1, 1, 200, 200, 32, 8, 200}},
      {4, {1, 1, 1, 200, 200, 2, 1, 25}},
  };
  for (const auto& row : rows) {
    CAPTURE(row.rate);
    std::vector<float> want;
    for (const int64_t id : clause.ids) want.insert(want.end(), size_t(row.frames[id % 8]), float(id + 1));
    const Frames got = Acoustic(*voice, clause, row.rate);
    CHECK(got.channels == 1);
    CHECK(got.count == int(want.size()));
    CHECK(Same(got.data, want));
  }
}

TEST_CASE("a text with impossible durations is spoken") {
  std::string error;
  const auto engine = Engine::Load(kDurationVoice, LoadedFrontend(), 1, &error);
  REQUIRE_MESSAGE(engine, error);
  const std::string text = "İki yüz metre sonra sağa dönün!";
  const Clause clause = ClauseOf(*Loaded(kDurationVoice), text);
  size_t frames = 0;
  std::vector<bool> met(8);
  for (const int64_t id : clause.ids) {
    const float duration = kDurations[id % 8];
    frames += duration >= 1 ? size_t(std::min(duration, 200.0f)) : 1;
    met[size_t(id % 8)] = true;
  }
  REQUIRE(std::count(met.begin(), met.end(), true) == 8);  // the text has every duration
  Recorder sink;
  CHECK(engine->Speak(text, {}, &sink, &error) == SpeakResult::kDone);
  CHECK(sink.audio.size() == frames * 256);
  CHECK(std::any_of(sink.audio.begin(), sink.audio.end(), [](int16_t sample) { return sample != 0; }));
}

TEST_CASE("Cancel during a run stops it, and after ResetCancel the result is bit-identical") {
  const auto voice = Loaded(kUntrained);
  for (const Step& step : Steps(*voice)) {
    CAPTURE(step.name);
    std::vector<float> want, again;
    REQUIRE(step.run(&want));
    const double full_ms = MsOf([&] { REQUIRE(step.run(&again)); });
    REQUIRE(Same(again, want));

    std::vector<double> delay_ms;
    for (const double moment : {0.1, 0.2, 0.3}) {
      CAPTURE(moment);
      const auto start = Clock::now();
      auto canceller = std::async(std::launch::async, [&] {
        std::this_thread::sleep_until(start + Ms(moment * full_ms));
        const auto now = Clock::now();
        voice->Cancel();
        return now;
      });
      std::vector<float> out = kUntouched;
      const bool completed = step.run(&out);
      const auto end = Clock::now();
      delay_ms.push_back(Ms(end - canceller.get()).count());
      CHECK_FALSE(completed);
      CHECK(Same(out, kUntouched));

      voice->ResetCancel();
      std::vector<float> after;
      REQUIRE(step.run(&after));
      CHECK(Same(after, want));
    }
    // It has to stop in the middle. Noticing the flag only at the end would take 70% of the run or more.
    std::sort(delay_ms.begin(), delay_ms.end());
    CHECK(delay_ms[1] < 0.4 * full_ms);
  }
}

TEST_CASE("Cancel before a run: it returns false and computes nothing") {
  const auto voice = Loaded(kUntrained);
  for (const Step& step : Steps(*voice)) {
    CAPTURE(step.name);
    std::vector<float> want;
    REQUIRE(step.run(&want));
    const double full_ms = MsOf([&] { REQUIRE(step.run(&want)); });

    voice->Cancel();
    double cancelled_ms = full_ms;
    for (int i = 0; i < 3; ++i) {  // it stays cancelled until ResetCancel
      std::vector<float> out = kUntouched;
      cancelled_ms = std::min(cancelled_ms, MsOf([&] { CHECK_FALSE(step.run(&out)); }));
      CHECK(Same(out, kUntouched));
    }
    CHECK(cancelled_ms < full_ms / 50);

    voice->ResetCancel();
    std::vector<float> after;
    REQUIRE(step.run(&after));
    CHECK(Same(after, want));
  }
}

TEST_CASE("an error of the runtime is not taken for a cancellation") {
  const auto voice = Loaded(kUntrained);
  Clause clause = ClauseOf(*voice, kTurnRight);
  const int64_t id = clause.ids[2];
  clause.ids[2] = 100000;  // the voice has no such symbol
  Frames out;
  CHECK_THROWS_AS(voice->RunAcoustic(clause, 1, &out), std::exception);
  CHECK(out.data.empty());
  clause.ids[2] = id;
  CHECK(voice->RunAcoustic(clause, 1, &out));
}

TEST_CASE("a voice folder that lacks a file cannot be loaded") {
  for (const std::string file : {"encoder.onnx", "frames.onnx", "decoder.onnx", "voice.tsv"}) {
    CAPTURE(file);
    const VoiceFolder folder(file);
    std::string error;
    CHECK(LoadWrenVoice(folder.path, 1, &error) == nullptr);
    CAPTURE(error);
    CHECK(error.find(folder.path + "/" + file) != std::string::npos);
  }
}

TEST_CASE("the engine chooses the voice by the type of the folder") {
  const auto sample_rate = [](const std::string& dir) {
    std::string error;
    const auto engine = Engine::Load(dir, LoadedFrontend(), 1, &error);
    REQUIRE_MESSAGE(engine, error);
    return engine->sample_rate();
  };
  CHECK(sample_rate(kUntrained) == 24000);
  CHECK(sample_rate(PIPER_VOICE) == 22050);  // it has no type

  // A newer voice must not be taken for a Piper voice.
  const VoiceFolder folder("", "wren2");
  std::string error;
  CHECK(Engine::Load(folder.path, LoadedFrontend(), 1, &error) == nullptr);
  CHECK(error == folder.path + "/voice.tsv: unknown type \"wren2\"");
}
