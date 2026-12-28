// The tests run the real voice. Install onnx (version: bench/models/requirements.txt) and write the voice first, without
// noise, so that every run gives the same audio:
//   python tools/prepare_piper_voice.py --out bench/out/voice-no-noise --no-noise
#include "piper_voice.h"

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
#include <map>
#include <memory>
#include <stdexcept>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

#include "snr.h"  // from bench/tests
#include "wrenvox/frontend.h"

namespace fs = std::filesystem;
using namespace wrenvox;

namespace {

using Clock = std::chrono::steady_clock;
using Ms = std::chrono::duration<double, std::milli>;

const std::string kVoiceDir = PIPER_VOICE;

std::unique_ptr<Voice> Loaded(const std::string& dir = kVoiceDir) {
  std::string error;
  std::unique_ptr<Voice> voice = LoadPiperVoice(dir, 1, &error);
  INFO(error, " (run python tools/prepare_piper_voice.py --out bench/out/voice-no-noise --no-noise first)");
  REQUIRE(voice);
  CHECK(error.empty());
  return voice;
}

// The text has to be a single clause.
Clause ClauseOf(const Voice& voice, std::string_view text) {
  static const std::unique_ptr<Frontend> frontend = Frontend::Load(DATA_DIR, nullptr);
  REQUIRE(frontend);
  const std::vector<Clause> clauses = voice.Prepare(frontend->Process(text));
  REQUIRE(clauses.size() == 1);
  return clauses[0];
}

constexpr char kTurnRight[] = "İki yüz metre sonra sağa dönün.";

Frames Acoustic(Voice& voice, float rate) {
  Frames out;
  REQUIRE(voice.RunAcoustic(ClauseOf(voice, kTurnRight), rate, &out));
  return out;
}

// A CHECK of the vectors themselves would print every sample.
bool Same(const std::vector<float>& a, const std::vector<float>& b) { return a == b; }
bool Same(const Frames& a, const Frames& b) {
  return a.channels == b.channels && a.count == b.count && Same(a.data, b.data);
}

// A copy of the voice with other values in voice.tsv and without the file `missing`.
struct VoiceFolder {
  explicit VoiceFolder(const std::map<std::string, std::string>& values, const std::string& missing = "") {
    std::string name = (fs::temp_directory_path() / "piper_voice.XXXXXX").string();
    if (!mkdtemp(name.data())) throw std::runtime_error("cannot create " + name);
    path = name;
    for (const char* file : {"acoustic.onnx", "decoder.onnx", "piper_map.tsv"}) {
      if (file != missing) fs::create_symlink(fs::absolute(kVoiceDir) / file, fs::path(path) / file);
    }
    if (missing == "voice.tsv") return;
    std::ifstream in(kVoiceDir + "/voice.tsv", std::ios::binary);
    std::ofstream out(path + "/voice.tsv", std::ios::binary);
    for (std::string line; std::getline(in, line);) {
      const auto value = values.find(line.substr(0, line.find('\t')));
      out << (value == values.end() ? line : value->first + "\t" + value->second) << "\n";
    }
  }
  ~VoiceFolder() { fs::remove_all(path); }
  VoiceFolder(const VoiceFolder&) = delete;
  VoiceFolder& operator=(const VoiceFolder&) = delete;

  std::string path;
};

// One of the two steps of the voice on a fixed input of about 690 frames, the size that Phase 0 measured. *out is what
// the voice must leave alone if the run is cancelled.
struct Step {
  std::string name;
  std::function<bool(std::vector<float>* out)> run;
};

std::vector<Step> Steps(Voice& voice) {
  std::string text;
  for (int i = 0; i < 7; ++i) text += "iki yüz metre sonra ";  // 112 phones
  const Clause clause = ClauseOf(voice, text);
  const auto acoustic = [&voice, clause](std::vector<float>* out) {
    Frames frames{1, int(out->size()), *out};
    const Frames before = frames;
    const bool completed = voice.RunAcoustic(clause, 0.73f, &frames);
    if (!completed) CHECK(Same(frames, before));
    *out = frames.data;
    return completed;
  };

  Frames latents{192, 690, std::vector<float>(192 * 690)};
  for (size_t i = 0; i < latents.data.size(); ++i) latents.data[i] = float(std::sin(double(i * i % 1009)));
  const auto decoder = [&voice, latents](std::vector<float>* out) {
    return voice.RunDecoder(latents, 0, latents.count, out);
  };
  return {{"acoustic", acoustic}, {"decoder", decoder}};
}

const std::vector<float> kUntouched{3, 4};

double MsOf(const std::function<void()>& work) {
  const auto start = Clock::now();
  work();
  return Ms(Clock::now() - start).count();
}

}  // namespace

TEST_CASE("the voice says what the engine needs to know") {
  const auto voice = Loaded();
  CHECK(voice->sample_rate() == 22050);
  CHECK(voice->chunks() == std::vector<int>{48, 48, 64});
  CHECK(ClauseOf(*voice, kTurnRight).ids.size() == 71);
}

TEST_CASE("the voice computes with as many threads as it is told to") {
  const auto count = [] {
    return std::distance(fs::directory_iterator("/proc/self/task"), fs::directory_iterator());
  };
  const auto before = count();
  std::string error;
  const auto one = LoadPiperVoice(kVoiceDir, 1, &error);
  CHECK(count() == before);  // only the one that calls it
  const auto four = LoadPiperVoice(kVoiceDir, 4, &error);
  CHECK(count() == before + 2 * 3);  // three more for each of the two models
}

TEST_CASE("decoding in the chunks of the voice leaves no seam") {
  const auto voice = Loaded();
  const Frames latents = Acoustic(*voice, 1);
  const std::vector<int>& chunks = voice->chunks();
  REQUIRE(latents.channels == 192);
  REQUIRE(latents.count > chunks[0] + chunks[1]);  // so there are at least three

  std::vector<float> whole, chunked;
  REQUIRE(voice->RunDecoder(latents, 0, latents.count, &whole));
  CHECK(whole.size() == size_t(latents.count) * 256);
  size_t i = 0;
  for (int begin = 0, end; begin < latents.count; begin = end) {
    end = std::min(begin + chunks[std::min(i++, chunks.size() - 1)], latents.count);
    std::vector<float> part;
    REQUIRE(voice->RunDecoder(latents, begin, end, &part));
    REQUIRE(part.size() == size_t(end - begin) * 256);
    chunked.insert(chunked.end(), part.begin(), part.end());
  }
  REQUIRE(chunked.size() == whole.size());
  CHECK(Snr(chunked.data(), whole.data(), whole.size()) > 100);
}

TEST_CASE("a higher rate gives fewer frames") {
  const auto voice = Loaded();
  std::vector<int> counts;
  for (const float rate : {2.0f, 1.0f, 0.5f}) {
    CAPTURE(rate);
    const Frames latents = Acoustic(*voice, rate);
    counts.push_back(latents.count);
    std::vector<float> pcm;
    REQUIRE(voice->RunDecoder(latents, 0, latents.count, &pcm));
    REQUIRE(!pcm.empty());
    CHECK(std::all_of(pcm.begin(), pcm.end(), [](float sample) { return std::isfinite(sample); }));
  }
  CHECK(counts[0] < counts[1]);
  CHECK(counts[1] < counts[2]);
}

TEST_CASE("the length and the noise of the voice come from voice.tsv") {
  const Frames plain = Acoustic(*Loaded(), 1);
  REQUIRE(Same(Acoustic(*Loaded(), 1), plain));  // or the voice has noise, and nothing below means anything

  // The rate divides the length of the voice.
  CHECK(Same(Acoustic(*Loaded(VoiceFolder({{"length_scale", "2"}}).path), 2), plain));

  // noise_scale changes the sound but not the durations, noise_w changes the durations.
  const auto sound = Loaded(VoiceFolder({{"noise_scale", "0.667"}}).path);
  const auto durations = Loaded(VoiceFolder({{"noise_w", "0.8"}}).path);
  bool other_length = false;
  for (int i = 0; i < 5; ++i) {
    const Frames noisy = Acoustic(*sound, 1);
    CHECK(noisy.count == plain.count);
    CHECK_FALSE(Same(noisy, plain));
    other_length = other_length || Acoustic(*durations, 1).count != plain.count;
  }
  CHECK(other_length);
}

TEST_CASE("Cancel during a run stops it, and after ResetCancel the result is bit-identical") {
  const auto voice = Loaded();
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
  const auto voice = Loaded();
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
  const auto voice = Loaded();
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
  for (const std::string file : {"acoustic.onnx", "decoder.onnx", "piper_map.tsv", "voice.tsv"}) {
    CAPTURE(file);
    const VoiceFolder folder({}, file);
    std::string error;
    CHECK(LoadPiperVoice(folder.path, 1, &error) == nullptr);
    CAPTURE(error);
    CHECK(error.find(folder.path + "/" + file) != std::string::npos);
  }
}
