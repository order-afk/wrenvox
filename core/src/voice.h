// What the engine needs from a voice. Only the implementation knows the runtime and the symbols of the voice.
#pragma once

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "frames.h"
#include "wrenvox/frontend.h"

namespace wrenvox {

// What the voice speaks in one go.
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
  // Decodes frames begin to end of `in`, reading the overlap around them from `in` as well.
  virtual bool RunDecoder(const Frames& in, int begin, int end, std::vector<float>* out) = 0;
  // Stops the current run and all later ones until ResetCancel.
  virtual void Cancel() = 0;  // any thread, no locks
  virtual void ResetCancel() = 0;
};

// Loads any voice folder: the key "type" in its voice.tsv says which class can speak it. A run uses at most
// `threads` threads. If something is missing, returns nullptr, and *error says what.
std::unique_ptr<Voice> LoadVoice(const std::string& voice_dir, int threads, std::string* error);

}  // namespace wrenvox
