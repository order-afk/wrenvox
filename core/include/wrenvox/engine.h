// The public interface of the core: Turkish text in, audio out, piece by piece, and it can be stopped at any time.
#pragma once

#include <atomic>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <string_view>
#include <vector>

#include "wrenvox/frontend.h"

namespace wrenvox {

struct Clause;
class Voice;

// Receives 16-bit mono audio on the thread that called Speak.
class AudioSink {
 public:
  virtual ~AudioSink() = default;
  virtual bool Write(const int16_t* samples, int count) = 0;  // false: this request is over
};

struct SpeakOptions {
  float rate = 1;        // 2 is twice as fast; limited to 0.25 to 4
  int max_write = 4096;  // samples in one Write; at least 1
};

enum class SpeakResult { kDone, kStopped, kFailed };

class Engine {
 public:
  // Loads the tables and the models of the voice, which takes seconds on a tablet. A run uses at most `threads`
  // threads. If something is missing, returns nullptr, and *error says what.
  static std::unique_ptr<Engine> Load(const std::string& voice_dir, std::unique_ptr<Frontend> frontend, int threads,
                                      std::string* error);
  Engine(std::unique_ptr<Frontend> frontend, std::unique_ptr<Voice> voice);  // the tests pass a fake voice
  ~Engine();

  int sample_rate() const;

  // One call at a time; a second one waits. *error is set only for kFailed.
  //
  // After a Cancel, the sink is asked with a Write of one sample whether this request is still wanted, because the
  // Cancel can belong to another one. If it returns true, nothing is lost: the audio only has that sample twice.
  SpeakResult Speak(std::string_view utf8, const SpeakOptions& options, AudioSink* sink, std::string* error);

  void Cancel();       // any thread, no locks
  void ResetCancel();  // before the sink is asked whether the request is still wanted

 private:
  // These return false if the request is over.
  bool SpeakClause(const Clause& clause, float rate, int max_write, AudioSink* sink);
  bool Complete(const std::function<bool()>& step, AudioSink* sink);
  bool Write(const std::vector<int16_t>& audio, int max_write, AudioSink* sink);
  bool StillWanted(AudioSink* sink);

  const std::unique_ptr<Frontend> frontend_;
  const std::unique_ptr<Voice> voice_;
  std::mutex speaking_;  // held by Speak. It also guards last_sample_.
  int16_t last_sample_ = 0;
  std::atomic<bool> cancelled_{false};
  std::atomic<int> cancelling_{0};  // threads that are in Cancel
};

}  // namespace wrenvox
