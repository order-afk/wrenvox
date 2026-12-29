#include "wrenvox/engine.h"

#include <algorithm>
#include <cmath>
#include <exception>
#include <thread>
#include <utility>

#include "piper_voice.h"
#include "voice.h"
#include "voice_table.h"
#include "wren_voice.h"

namespace wrenvox {

namespace {

float LimitedRate(float rate) { return std::isnan(rate) ? 1 : std::clamp(rate, 0.25f, 4.0f); }

std::vector<int16_t> ToPcm(const std::vector<float>& audio) {
  std::vector<int16_t> pcm;
  pcm.reserve(audio.size());
  for (const float sample : audio) pcm.push_back(int16_t(std::lrint(std::clamp(sample, -1.0f, 1.0f) * 32767)));
  return pcm;
}

}  // namespace

std::unique_ptr<Voice> LoadVoice(const std::string& voice_dir, int threads, std::string* error) {
  const std::string path = voice_dir + "/voice.tsv";
  std::string type;
  const auto find_type = [&type](const std::vector<std::string>& row) -> std::string {
    if (row[0] == "type") type = row.size() > 1 ? row[1] : "";
    return "";
  };
  if (!ReadRows(path, find_type, error)) return nullptr;
  if (type == "wren1") return LoadWrenVoice(voice_dir, threads, error);
  if (type.empty()) return LoadPiperVoice(voice_dir, threads, error);  // it has no such key
  *error = path + ": unknown type " + Quoted(type);
  return nullptr;
}

std::unique_ptr<Engine> Engine::Load(const std::string& voice_dir, std::unique_ptr<Frontend> frontend, int threads,
                                     std::string* error) {
  std::unique_ptr<Voice> voice = LoadVoice(voice_dir, threads, error);
  if (!voice) return nullptr;
  return std::make_unique<Engine>(std::move(frontend), std::move(voice));
}

Engine::Engine(std::unique_ptr<Frontend> frontend, std::unique_ptr<Voice> voice)
    : frontend_(std::move(frontend)), voice_(std::move(voice)) {}

Engine::~Engine() = default;

int Engine::sample_rate() const { return voice_->sample_rate(); }

SpeakResult Engine::Speak(std::string_view utf8, const SpeakOptions& options, AudioSink* sink, std::string* error) {
  const std::lock_guard lock(speaking_);
  last_sample_ = 0;  // nothing of the request before this one
  const float rate = LimitedRate(options.rate);
  const int max_write = std::max(options.max_write, 1);
  try {
    int pause_ms = 0;  // between the clause before and this one
    for (const Clause& clause : voice_->Prepare(frontend_->Process(utf8))) {
      const std::vector<int16_t> pause(size_t(int64_t(pause_ms) * sample_rate() / 1000));
      if (!Write(pause, max_write, sink) || !SpeakClause(clause, rate, max_write, sink)) return SpeakResult::kStopped;
      pause_ms = clause.pause_ms;
    }
  } catch (const std::exception& e) {
    *error = e.what();
    return SpeakResult::kFailed;
  }
  return SpeakResult::kDone;
}

void Engine::Cancel() {
  ++cancelling_;
  cancelled_ = true;
  voice_->Cancel();
  --cancelling_;
}

// Never between the parts of a Cancel: its rest would end the next step of the voice, which would take that for an error
// because its flag is not set. A Cancel takes microseconds, so the wait is short, and it is never the Cancel that waits.
// The first wait is there so that one Cancel costs one question and not two.
void Engine::ResetCancel() {
  do {
    while (cancelling_ != 0) std::this_thread::yield();
    cancelled_ = false;
    voice_->ResetCancel();
  } while (cancelling_ != 0);
}

bool Engine::SpeakClause(const Clause& clause, float rate, int max_write, AudioSink* sink) {
  Frames frames;
  if (!Complete([&] { return voice_->RunAcoustic(clause, rate, &frames); }, sink)) return false;
  // Every clause begins with the small chunks. What is still playing runs out while its acoustic step is computed.
  const std::vector<int>& chunks = voice_->chunks();
  size_t chunk = 0;
  for (int begin = 0, end; begin < frames.count; begin = end) {
    end = std::min(begin + chunks[chunk], frames.count);
    chunk = std::min(chunk + 1, chunks.size() - 1);
    std::vector<float> audio;
    if (!Complete([&] { return voice_->RunDecoder(frames, begin, end, &audio); }, sink)) return false;
    if (!Write(ToPcm(audio), max_write, sink)) return false;
  }
  return true;
}

// Runs a step of the voice, and once more if it was cancelled but the request is still wanted. The voice checks before
// and after the step whether it is cancelled.
bool Engine::Complete(const std::function<bool()>& step, AudioSink* sink) {
  while (!step()) {
    if (!StillWanted(sink)) return false;
  }
  return true;
}

bool Engine::Write(const std::vector<int16_t>& audio, int max_write, AudioSink* sink) {
  for (size_t begin = 0; begin < audio.size();) {
    if (cancelled_ && !StillWanted(sink)) return false;
    const int count = int(std::min(audio.size() - begin, size_t(max_write)));
    if (!sink->Write(audio.data() + begin, count)) return false;
    begin += size_t(count);
    last_sample_ = audio[begin - 1];
  }
  return true;
}

// A stop can belong to a request that was over before this one began. The sink knows: Android marks a request as
// stopped before it calls onStop. The reset comes first, so a stop that arrives after the question is not lost.
bool Engine::StillWanted(AudioSink* sink) {
  ResetCancel();
  return sink->Write(&last_sample_, 1);  // repeating the last sample cannot be heard
}

}  // namespace wrenvox
