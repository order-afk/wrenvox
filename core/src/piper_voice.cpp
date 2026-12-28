#include "piper_voice.h"

#include <array>
#include <atomic>
#include <exception>
#include <optional>
#include <utility>

#include "ort_session.h"
#include "piper_text.h"

namespace wrenvox {

namespace {

class PiperVoice : public Voice {
 public:
  // Throws a std::exception if a model cannot be loaded.
  PiperVoice(PiperTables tables, const std::string& voice_dir, int threads)
      : tables_(std::move(tables)),
        env_(ORT_LOGGING_LEVEL_ERROR, "wrenvox"),
        memory_(Ort::MemoryInfo::CreateCpu(OrtArenaAllocator, OrtMemTypeDefault)),
        acoustic_(env_, voice_dir + "/acoustic.onnx", Options(threads)),
        decoder_(env_, voice_dir + "/decoder.onnx", Options(threads)) {}

  int sample_rate() const override { return tables_.sample_rate; }
  const std::vector<int>& chunks() const override { return tables_.chunks; }
  std::vector<Clause> Prepare(const std::vector<Word>& words) const override { return PiperClauses(words, tables_); }

  bool RunAcoustic(const Clause& clause, float rate, Frames* out) override {
    std::vector<int64_t> ids = clause.ids;  // ONNX Runtime wants pointers that are not const
    int64_t length = int64_t(ids.size());
    std::array<float, 3> scales{tables_.noise_scale, tables_.length_scale / rate, tables_.noise_w};
    const std::array<int64_t, 2> shape{1, length};
    const int64_t one = 1, three = 3;
    std::vector<Ort::Value> values;
    values.push_back(Ort::Value::CreateTensor<int64_t>(memory_, ids.data(), ids.size(), shape.data(), shape.size()));
    values.push_back(Ort::Value::CreateTensor<int64_t>(memory_, &length, 1, &one, 1));
    values.push_back(Ort::Value::CreateTensor<float>(memory_, scales.data(), scales.size(), &three, 1));
    return Run(acoustic_, values, out);
  }

  bool RunDecoder(const Frames& in, int begin, int end, std::vector<float>* out) override {
    if (cancelled_) return false;  // before the input is copied
    const auto decode = [this](Frames part, Frames* wide) {
      const std::array<int64_t, 3> shape{1, part.channels, part.count};
      std::vector<Ort::Value> values;
      values.push_back(
          Ort::Value::CreateTensor<float>(memory_, part.data.data(), part.data.size(), shape.data(), shape.size()));
      return Run(decoder_, values, wide);
    };
    Frames audio;  // one channel
    if (!DecodeWithOverlap(in, begin, end, tables_.overlap, decode, &audio)) return false;
    *out = std::move(audio.data);
    return true;
  }

  void Cancel() override {
    cancelled_ = true;  // before Terminate: a run that is about to start sees either this or the terminate flag
    active_.Terminate();
  }
  void ResetCancel() override { cancelled_ = false; }

 private:
  static Ort::SessionOptions Options(int threads) {
    Ort::SessionOptions options;
    options.SetIntraOpNumThreads(threads);
    options.SetInterOpNumThreads(1);
    return options;
  }

  bool Run(Model& model, const std::vector<Ort::Value>& values, Frames* out) {
    Ort::RunOptions options;
    const ActiveRun::Scope scope(&active_, &options);
    if (cancelled_) return false;
    Frames result;
    try {
      result = ToFrames(model.Run(options, values)[0]);
    } catch (const Ort::Exception&) {
      if (!cancelled_) throw;  // otherwise it is the error that a terminated run gives
    }
    if (cancelled_) return false;
    *out = std::move(result);
    return true;
  }

  const PiperTables tables_;
  const Ort::Env env_;
  const Ort::MemoryInfo memory_;
  Model acoustic_, decoder_;
  std::atomic<bool> cancelled_{false};
  ActiveRun active_;
};

}  // namespace

std::unique_ptr<Voice> LoadPiperVoice(const std::string& voice_dir, int threads, std::string* error) {
  std::optional<PiperTables> tables = PiperTables::Load(voice_dir, error);
  if (!tables) return nullptr;
  try {
    OpenLibrary();
    return std::make_unique<PiperVoice>(std::move(*tables), voice_dir, threads);
  } catch (const std::exception& e) {
    *error = e.what();
    return nullptr;
  }
}

}  // namespace wrenvox
