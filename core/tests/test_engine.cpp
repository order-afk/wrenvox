// What the engine does with the clauses and chunks of a voice, and with a stop at every moment. The voice is a fake one:
// see fake_voice.h. The real one speaks in tools/test_piper_parity.py.
#include "wrenvox/engine.h"

#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include "doctest.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <functional>
#include <future>
#include <limits>
#include <memory>
#include <mutex>
#include <random>
#include <stdexcept>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

#include "fake_voice.h"
#include "wrenvox/frontend.h"

using namespace wrenvox;

namespace {

using Audio = std::vector<int16_t>;
using Steps = std::vector<std::string>;

constexpr char kTurnRight[] = "Sağa dönün.";
constexpr char kTwoClauses[] = "O, ev.";  // 1 and 2 phones, so 10 and 20 frames
const Steps kStepsOfTwoClauses{"acoustic", "decoder 0-2", "decoder 2-6", "decoder 6-10",
                               "acoustic", "decoder 0-2", "decoder 2-6", "decoder 6-10",
                               "decoder 10-14", "decoder 14-18", "decoder 18-20"};

std::unique_ptr<Frontend> LoadedFrontend() {
  std::string error;
  std::unique_ptr<Frontend> frontend = Frontend::Load(DATA_DIR, &error);
  INFO(error);
  REQUIRE(frontend);
  return frontend;
}

// An engine and the fake voice in it.
struct Fixture {
  explicit Fixture(std::unique_ptr<FakeVoice> fake = std::make_unique<FakeVoice>(std::vector<int>{2, 4}))
      : voice(*fake), engine(LoadedFrontend(), std::move(fake)) {}

  FakeVoice& voice;
  Engine engine;
};

// What a request receives. `stopped` is how Android marks a request that is over, always before it calls Cancel.
struct Recorder : AudioSink {
  bool Write(const int16_t* samples, int count) override {
    sizes.push_back(count);
    if (stopped) return false;
    audio.insert(audio.end(), samples, samples + count);
    if (after_write) after_write();
    return true;
  }

  Audio audio;             // what was accepted
  std::vector<int> sizes;  // of all calls, also of a refused one
  std::atomic<bool> stopped{false};
  std::function<void()> after_write;
};

// All that a text has to sound like.
Audio Expected(std::string_view text) {
  static const std::unique_ptr<Frontend> frontend = LoadedFrontend();
  const std::vector<Clause> clauses = FakeVoice({1}).Prepare(frontend->Process(text));
  Audio audio;
  int pause_ms = 0;
  for (const Clause& clause : clauses) {
    audio.insert(audio.end(), size_t(pause_ms) * 22050 / 1000, 0);
    const int count = int(clause.ids.size()) * FakeVoice::kFramesPerId * FakeVoice::kHop;
    for (int i = 0; i < count; ++i) audio.push_back(FakeVoice::Sample(clause, i));
    pause_ms = clause.pause_ms;
  }
  return audio;
}

// `audio` with the sample before `position` once more. In front of the first one there is silence.
Audio WithRepeated(Audio audio, size_t position) {
  const int16_t last = position == 0 ? int16_t(0) : audio.at(position - 1);
  audio.insert(audio.begin() + std::ptrdiff_t(position), last);
  return audio;
}

// A CHECK of the vectors themselves would print every sample.
bool Same(const Audio& a, const Audio& b) { return a == b; }

SpeakResult Speak(Engine& engine, std::string_view text, AudioSink* sink, const SpeakOptions& options = {}) {
  std::string error;
  const SpeakResult result = engine.Speak(text, options, sink, &error);
  INFO(error);
  CHECK(error.empty());
  return result;
}

// A place in kTwoClauses at which something happens once.
struct Moment {
  std::string name;
  std::string step;  // when this step has begun for the `nth` time, or
  int nth = 1;
  int write = 0;     // right after this Write, if it is not 0
  size_t written;    // the samples before it
  size_t steps;      // the steps that have begun before it, with the one in progress
  int max_write = 4096;
};

const std::vector<Moment> kMoments{
    {"in the first acoustic step", "acoustic", 1, 0, 0, 1},
    {"in the acoustic step of the second clause", "acoustic", 2, 0, 2560 + 2205, 5},
    {"in the first decoder step", "decoder 0-2", 1, 0, 0, 2},
    {"in a later decoder step", "decoder 2-6", 1, 0, 512, 3},
    {"between two chunks", "", 0, 2, 512 + 1024, 3},
    {"between a clause and its pause", "", 0, 3, 2560, 4},
    {"between two pieces of a chunk", "", 0, 7, 512 + 100, 3, 100},
};

// Calls `action` at the moment, on the thread that speaks.
void At(const Moment& moment, FakeVoice& voice, Recorder& sink, std::function<void()> action) {
  if (moment.write != 0) {
    sink.after_write = [&sink, action, write = size_t(moment.write)] {
      if (sink.sizes.size() == write) action();
    };
  } else {
    voice.before_step = [action, step = moment.step, left = moment.nth](const std::string& name) mutable {
      if (name == step && --left == 0) action();
    };
  }
}

}  // namespace

TEST_CASE("each chunk is written as soon as it is decoded, and the pause is only between the clauses") {
  Fixture f;
  Recorder sink;
  std::vector<size_t> steps_at_write;
  sink.after_write = [&] { steps_at_write.push_back(f.voice.steps.size()); };
  CHECK(f.engine.sample_rate() == 22050);
  CHECK(Speak(f.engine, kTwoClauses, &sink) == SpeakResult::kDone);
  CHECK(Same(sink.audio, Expected(kTwoClauses)));
  CHECK(sink.audio.size() == 10 * 256 + 2205 + 20 * 256);
  // The chunks of the second clause are small at first too: its acoustic step has used up some of what is playing.
  CHECK(f.voice.steps == kStepsOfTwoClauses);
  // The first Write comes after 2 frames, and the pause does not wait for the second clause.
  CHECK(steps_at_write == std::vector<size_t>{2, 3, 4, 4, 6, 7, 8, 9, 10, 11});
  CHECK(sink.sizes == std::vector<int>{512, 1024, 1024, 2205, 512, 1024, 1024, 1024, 1024, 512});
}

TEST_CASE("no Write has more samples than max_write, and nothing is lost") {
  Fixture f;
  for (const auto& [max_write, largest] : {std::pair{100, 100}, {1, 1}, {0, 1}, {-5, 1}, {1000000, 2205}}) {
    SpeakOptions options;
    options.max_write = max_write;
    CAPTURE(options.max_write);
    Recorder sink;
    CHECK(Speak(f.engine, kTwoClauses, &sink, options) == SpeakResult::kDone);
    CHECK(Same(sink.audio, Expected(kTwoClauses)));
    REQUIRE(!sink.sizes.empty());
    CHECK(*std::max_element(sink.sizes.begin(), sink.sizes.end()) == largest);
    CHECK(*std::min_element(sink.sizes.begin(), sink.sizes.end()) > 0);
  }
}

TEST_CASE("a sample that is too loud does not wrap around") {
  struct LoudVoice : FakeVoice {
    using FakeVoice::FakeVoice;
    bool RunDecoder(const Frames&, int, int, std::vector<float>* out) override {
      *out = {1.5f, -1.5f, 1, -1, 1000, -1000, 0.25f, -0.25f, 0};
      return true;
    }
  };
  Fixture f(std::make_unique<LoudVoice>(std::vector<int>{1000}));
  Recorder sink;
  CHECK(Speak(f.engine, "o", &sink) == SpeakResult::kDone);
  CHECK(sink.audio == Audio{32767, -32767, 32767, -32767, 32767, -32767, 8192, -8192, 0});
}

TEST_CASE("when the sink refuses, nothing more is computed or written") {
  for (const int max_write : {4096, 100}) {
    CAPTURE(max_write);
    Fixture f;
    Recorder sink;
    sink.after_write = [&] {
      if (sink.sizes.size() == 2) sink.stopped = true;  // so the third call returns false
    };
    SpeakOptions options;
    options.max_write = max_write;
    CHECK(Speak(f.engine, kTwoClauses, &sink, options) == SpeakResult::kStopped);
    CHECK(sink.sizes.size() == 3);
    CHECK(f.voice.steps.size() == (max_write == 100 ? 2 : 4));

    Recorder next;  // it needs no ResetCancel: nothing was cancelled
    CHECK(Speak(f.engine, kTurnRight, &next) == SpeakResult::kDone);
    CHECK(Same(next.audio, Expected(kTurnRight)));
  }
}

TEST_CASE("Cancel ends a request that the sink no longer wants") {
  for (const Moment& moment : kMoments) {
    CAPTURE(moment.name);
    Fixture f;
    Recorder sink;
    size_t writes = 0;
    bool reached = false;
    At(moment, f.voice, sink, [&] {
      reached = true;
      writes = sink.sizes.size();
      sink.stopped = true;
      f.engine.Cancel();
    });
    SpeakOptions options;
    options.max_write = moment.max_write;
    CHECK(Speak(f.engine, kTwoClauses, &sink, options) == SpeakResult::kStopped);
    REQUIRE(reached);
    // Only the question whether it is still wanted, which is one sample long
    REQUIRE(sink.sizes.size() == writes + 1);
    CHECK(sink.sizes.back() == 1);
    CHECK(f.voice.steps.size() == moment.steps);

    const Audio all = Expected(kTwoClauses);
    CHECK(Same(sink.audio, Audio(all.begin(), all.begin() + std::ptrdiff_t(moment.written))));
  }
}

TEST_CASE("Cancel for another request interrupts a step but loses nothing") {
  for (const Moment& moment : kMoments) {
    CAPTURE(moment.name);
    Fixture f;
    Recorder sink;
    bool reached = false;
    At(moment, f.voice, sink, [&] {
      reached = true;
      f.engine.Cancel();
    });
    SpeakOptions options;
    options.max_write = moment.max_write;
    CHECK(Speak(f.engine, kTwoClauses, &sink, options) == SpeakResult::kDone);
    REQUIRE(reached);
    CHECK(Same(sink.audio, WithRepeated(Expected(kTwoClauses), moment.written)));
  }
}

TEST_CASE("each of several Cancels for other requests costs one repeated sample") {
  Fixture f;
  Recorder sink;
  int steps = 0;
  f.voice.before_step = [&](const std::string&) {
    if (++steps <= 5) f.engine.Cancel();  // the first step is interrupted five times
  };
  CHECK(Speak(f.engine, kTurnRight, &sink) == SpeakResult::kDone);
  Audio want = Expected(kTurnRight);
  want.insert(want.begin(), 5, 0);
  CHECK(Same(sink.audio, want));
}

TEST_CASE("after ResetCancel, an earlier Cancel has no effect") {
  Fixture f;
  f.engine.Cancel();
  f.engine.ResetCancel();
  Recorder sink;
  CHECK(Speak(f.engine, kTurnRight, &sink) == SpeakResult::kDone);
  CHECK(Same(sink.audio, Expected(kTurnRight)));
}

TEST_CASE("the question of a request has no audio of the request before it") {
  Fixture f;
  Recorder first;
  first.after_write = [&] { first.stopped = true; };
  CHECK(Speak(f.engine, kTurnRight, &first) == SpeakResult::kStopped);
  REQUIRE(!first.audio.empty());
  REQUIRE(first.audio.back() != 0);

  f.engine.Cancel();  // it belongs to the first one and arrives late
  Recorder second;
  CHECK(Speak(f.engine, kTwoClauses, &second) == SpeakResult::kDone);
  CHECK(Same(second.audio, WithRepeated(Expected(kTwoClauses), 0)));
}

// The real voice takes a run that is terminated while its flag is not set for a failure. That happens if the flag is
// reset between the two halves of a Cancel.
TEST_CASE("a Cancel that takes long does not make the voice fail") {
  for (const bool begins_in_reset : {false, true}) {
    CAPTURE(begins_in_reset);
    Fixture f;
    std::promise<void> half, restarted;
    std::future<void> restarted_future = restarted.get_future();
    std::future<void> canceller;
    const auto begin_long_cancel = [&] {
      if (canceller.valid()) return;  // only once
      f.voice.inside_cancel = [&] {
        half.set_value();
        // For as long as the engine waits for this Cancel, no step begins.
        restarted_future.wait_for(std::chrono::milliseconds(50));
      };
      canceller = std::async(std::launch::async, [&] { f.engine.Cancel(); });
      half.get_future().wait();
    };
    int runs = 0;
    f.voice.before_step = [&](const std::string& name) {
      if (name != "decoder 2-6") return;
      ++runs;
      if (runs == 2) {
        restarted.set_value();
        canceller.wait();  // the second half arrives during this step
      } else if (begins_in_reset) {
        f.engine.Cancel();  // the reason for the reset
        f.voice.inside_reset = begin_long_cancel;
      } else {
        begin_long_cancel();
      }
    };
    Recorder sink;
    CHECK(Speak(f.engine, "o", &sink) == SpeakResult::kDone);
    CHECK(runs == 2);
    CHECK(Same(sink.audio, WithRepeated(Expected("o"), 512)));
  }
}

// A Cancel and a ResetCancel at the same time can leave only the flag of the voice set.
TEST_CASE("the sink is asked after every step that was cancelled, whatever the flag of the engine says") {
  for (const bool wanted : {true, false}) {
    CAPTURE(wanted);
    Fixture f;
    Recorder sink;
    At(kMoments[3], f.voice, sink, [&] {
      sink.stopped = !wanted;
      f.voice.Cancel();
    });
    CHECK(Speak(f.engine, kTwoClauses, &sink) == (wanted ? SpeakResult::kDone : SpeakResult::kStopped));
    if (wanted) CHECK(Same(sink.audio, WithRepeated(Expected(kTwoClauses), kMoments[3].written)));
  }
}

TEST_CASE("after 200 requests that were cancelled at random moments, the next one is always the same") {
  constexpr char kLong[] = "Geldin mi? Evet, geldim. İki yüz metre sonra sağa dönün.";
  Fixture f;
  std::atomic<int> begun{0};  // steps
  f.voice.before_step = [&](const std::string&) {
    ++begun;
    std::this_thread::sleep_for(std::chrono::microseconds(20));  // long enough to be hit
  };
  const Audio want = Expected(kTurnRight);

  Recorder undisturbed;
  REQUIRE(Speak(f.engine, kLong, &undisturbed) == SpeakResult::kDone);
  REQUIRE(Same(undisturbed.audio, Expected(kLong)));
  const int steps = begun;

  std::mt19937 random(20261228);
  int stopped = 0, different = 0;
  for (int i = 0; i < 200; ++i) {
    Recorder sink, next;
    // A step and a time after its beginning, so that a slow computer changes nothing
    const int step = 1 + int(random() % unsigned(steps));
    const std::chrono::microseconds later(random() % 100);
    begun = 0;
    auto canceller = std::async(std::launch::async, [&] {
      while (begun < step) std::this_thread::yield();
      std::this_thread::sleep_for(later);
      sink.stopped = true;
      f.engine.Cancel();
    });
    f.engine.ResetCancel();
    const SpeakResult result = Speak(f.engine, kLong, &sink);
    canceller.wait();
    stopped += result == SpeakResult::kStopped;

    f.engine.ResetCancel();
    CHECK(Speak(f.engine, kTurnRight, &next) == SpeakResult::kDone);
    different += !Same(next.audio, want);
  }
  CHECK(different == 0);
  CHECK(stopped >= 100);  // or it did not test what it should
}

TEST_CASE("a text without a word is done without a Write") {
  Fixture f;
  for (const char* text : {"", " ", "👍"}) {
    CAPTURE(text);
    Recorder sink;
    CHECK(Speak(f.engine, text, &sink) == SpeakResult::kDone);
    CHECK(sink.sizes.empty());
  }
  CHECK(f.voice.steps.empty());
}

TEST_CASE("an error of the voice ends only this request") {
  Fixture f;
  for (const std::string step : {"acoustic", "decoder 2-6"}) {
    CAPTURE(step);
    f.voice.before_step = [&](const std::string& name) {
      if (name == step) throw std::runtime_error("no memory for " + name);
    };
    Recorder sink, next;
    std::string error;
    CHECK(f.engine.Speak(kTurnRight, {}, &sink, &error) == SpeakResult::kFailed);
    CHECK(error == "no memory for " + step);

    f.voice.before_step = nullptr;
    CHECK(Speak(f.engine, kTurnRight, &next) == SpeakResult::kDone);
    CHECK(Same(next.audio, Expected(kTurnRight)));
  }
}

TEST_CASE("a second Speak waits for the first one") {
  constexpr char kOther[] = "Geldin mi? Evet.";
  Fixture f;
  std::mutex mutex;
  std::string order;  // whose Write it was
  Recorder first, second;
  first.after_write = [&] {
    const std::lock_guard lock(mutex);
    order += '1';
  };
  second.after_write = [&] {
    const std::lock_guard lock(mutex);
    order += '2';
  };
  // The second one begins during the first step of the first one, which then has 20 more steps to go.
  std::future<SpeakResult> other;
  bool begun = false;
  f.voice.before_step = [&](const std::string&) {
    if (!begun) {
      begun = true;
      other = std::async(std::launch::async, [&] { return Speak(f.engine, kOther, &second); });
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(1));
  };
  CHECK(Speak(f.engine, kTurnRight, &first) == SpeakResult::kDone);
  REQUIRE(other.valid());
  CHECK(other.get() == SpeakResult::kDone);
  CHECK(Same(first.audio, Expected(kTurnRight)));
  CHECK(Same(second.audio, Expected(kOther)));
  CHECK(std::is_sorted(order.begin(), order.end()));
}

TEST_CASE("the rate is limited to 0.25 to 4") {
  constexpr float kNan = std::numeric_limits<float>::quiet_NaN(), kInfinity = std::numeric_limits<float>::infinity();
  Fixture f;
  for (const auto& [rate, want] : std::vector<std::pair<float, float>>{
           {0, 0.25f}, {-1, 0.25f}, {kNan, 1}, {100, 4}, {-kInfinity, 0.25f}, {kInfinity, 4}, {1, 1}, {2.5f, 2.5f}}) {
    SpeakOptions options;
    options.rate = rate;
    CAPTURE(options.rate);
    f.voice.rates.clear();
    Recorder sink;
    CHECK(Speak(f.engine, kTwoClauses, &sink, options) == SpeakResult::kDone);
    CHECK(f.voice.rates == std::vector<float>{want, want});
  }
}

TEST_CASE("without a voice folder there is no engine") {
  std::string error;
  CHECK(Engine::Load("/no/such/folder", LoadedFrontend(), 1, &error) == nullptr);
  CHECK(error.find("/no/such/folder/voice.tsv") != std::string::npos);
}
