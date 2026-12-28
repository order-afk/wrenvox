// A voice without a model, for the tests of the engine. Every test knows what it has to speak.
#pragma once

#include <atomic>
#include <cstdint>
#include <functional>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#include "voice.h"

namespace wrenvox {

class FakeVoice : public Voice {
 public:
  static constexpr int kFramesPerId = 10;
  static constexpr int kHop = 256;  // samples per frame

  explicit FakeVoice(std::vector<int> chunks) : chunks_(std::move(chunks)) {}

  // The 16-bit sample at `position` of a clause. Nothing else has an influence on it, so audio that is in the wrong
  // place or comes from another text is noticed.
  static int16_t Sample(const Clause& clause, int position) { return Sample(Key(clause), position); }

  int sample_rate() const override { return 22050; }
  const std::vector<int>& chunks() const override { return chunks_; }

  // One id for each phone. A clause ends behind each mark.
  std::vector<Clause> Prepare(const std::vector<Word>& words) const override {
    std::vector<Clause> clauses;
    bool open = false;  // the last clause is not finished yet
    for (const Word& word : words) {
      if (word.phones.empty()) continue;
      if (!open) clauses.push_back({{}, 200});
      for (const Phone& phone : word.phones) {
        int64_t id = 0;
        for (const char byte : phone.symbol) id = id * 256 + uint8_t(byte);
        clauses.back().ids.push_back(id);
      }
      open = word.after == Boundary::None;
      if (word.after == Boundary::Comma) clauses.back().pause_ms = 100;
    }
    return clauses;
  }

  bool RunAcoustic(const Clause& clause, float rate, Frames* out) override {
    return Step("acoustic", [&] {
      rates.push_back(rate);
      // Channel 0 has the clause and channel 1 the position.
      Frames frames{2, int(clause.ids.size()) * kFramesPerId, {}};
      frames.data.assign(size_t(frames.count), float(Key(clause)));
      for (int i = 0; i < frames.count; ++i) frames.data.push_back(float(i));
      *out = std::move(frames);
    });
  }

  bool RunDecoder(const Frames& in, int begin, int end, std::vector<float>* out) override {
    return Step("decoder " + std::to_string(begin) + "-" + std::to_string(end), [&] {
      out->clear();
      for (int i = begin; i < end; ++i) {
        const uint32_t key = uint32_t(in.data.at(size_t(i)));
        const int position = int(in.data.at(size_t(in.count + i))) * kHop;
        for (int k = 0; k < kHop; ++k) out->push_back(float(Sample(key, position + k)) / 32767);
      }
    });
  }

  // In two halves, like the real voice: the flag, then the end of the current run.
  void Cancel() override {
    cancelled_ = true;
    if (inside_cancel) inside_cancel();
    terminated_ = true;
  }
  void ResetCancel() override {
    if (inside_reset) inside_reset();
    cancelled_ = false;
  }

  // Called at the beginning of each step. A Cancel in it interrupts this step.
  std::function<void(const std::string& step)> before_step;
  // Called between the two halves of Cancel.
  std::function<void()> inside_cancel;
  // Called at the beginning of ResetCancel.
  std::function<void()> inside_reset;
  std::vector<std::string> steps;  // all that began: "acoustic", "decoder 0-2", ...
  std::vector<float> rates;        // of the acoustic steps that were completed

 private:
  static uint32_t Key(const Clause& clause) {
    uint32_t key = 2166136261;
    for (const int64_t id : clause.ids) key = (key ^ uint32_t(id)) * 16777619;
    return key >> 8;  // a float can hold 24 bits
  }

  static int16_t Sample(uint32_t key, int position) {
    uint32_t value = (key ^ uint32_t(position) * 2654435761u) * 2246822519u;
    value ^= value >> 15;
    return int16_t(int(value % 65535) - 32767);
  }

  template <typename Work>
  bool Step(const std::string& name, Work work) {
    if (cancelled_) return false;
    terminated_ = false;
    steps.push_back(name);
    if (before_step) before_step(name);
    if (cancelled_) return false;
    // The runtime reports a run that was terminated as an error. The real voice knows by the flag that it is none.
    if (terminated_) throw std::runtime_error("the run was terminated");
    work();
    return true;
  }

  const std::vector<int> chunks_;
  std::atomic<bool> cancelled_{false}, terminated_{false};
};

}  // namespace wrenvox
