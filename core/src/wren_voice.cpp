#include "wren_voice.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <exception>
#include <optional>
#include <stdexcept>
#include <utility>

#include "istft.h"
#include "ort_session.h"
#include "wren_text.h"

namespace wrenvox {

namespace {

constexpr float kMaxFrames = 200;  // of one phone, about 2 seconds
constexpr int kIstftFrames = 8;    // between two looks at the flag of Cancel

// The frames of a phone. The model can predict anything, also a number that is none, but no phone may get lost or fill
// the memory.
int FrameCount(float predicted, float rate) {
  const float frames = predicted / rate;
  if (!(frames > 1)) return 1;  // also for NaN
  return int(std::lround(std::min(frames, kMaxFrames)));
}

// Repeats the hidden state of each phone for all of its frames.
Frames Stretch(const Frames& hidden, const std::vector<int>& counts) {
  Frames out{hidden.channels, 0, {}};
  for (const int count : counts) out.count += count;
  out.data.reserve(size_t(out.channels) * out.count);
  for (int c = 0; c < hidden.channels; ++c) {
    const float* row = hidden.data.data() + size_t(c) * hidden.count;
    for (size_t i = 0; i < counts.size(); ++i) out.data.insert(out.data.end(), size_t(counts[i]), row[i]);
  }
  return out;
}

class WrenVoice : public Voice {
 public:
  // Throws a std::exception if a model cannot be loaded. The decoder has one thread: most of the wait for the
  // first audio is the acoustic part.
  WrenVoice(WrenTables tables, const std::string& voice_dir, int threads)
      : tables_(std::move(tables)),
        env_(ORT_LOGGING_LEVEL_ERROR, "wrenvox"),
        memory_(Ort::MemoryInfo::CreateCpu(OrtArenaAllocator, OrtMemTypeDefault)),
        encoder_(env_, voice_dir + "/encoder.onnx", Options(threads)),
        frames_(env_, voice_dir + "/frames.onnx", Options(threads)),
        decoder_(env_, voice_dir + "/decoder.onnx", Options(1)) {}

  int sample_rate() const override { return tables_.sample_rate; }
  const std::vector<int>& chunks() const override { return tables_.chunks; }
  std::vector<Clause> Prepare(const std::vector<Word>& words) const override { return WrenClauses(words, tables_); }

  bool RunAcoustic(const Clause& clause, float rate, Frames* out) override {
    std::vector<int64_t> ids = clause.ids;  // ONNX Runtime wants pointers that are not const
    const std::array<int64_t, 2> shape{1, int64_t(ids.size())};
    std::vector<Ort::Value> values;
    values.push_back(Ort::Value::CreateTensor<int64_t>(memory_, ids.data(), ids.size(), shape.data(), shape.size()));
    std::vector<Frames> encoded;
    if (!Run(encoder_, values, &encoded)) return false;
    if (encoded.size() != 2 || encoded[0].count != int(ids.size()) || encoded[1].data.size() != ids.size()) {
      throw std::runtime_error("encoder.onnx does not give a hidden state and a duration for each symbol");
    }

    std::vector<int> counts;
    for (const float predicted : encoded[1].data) counts.push_back(FrameCount(predicted, rate));
    return RunOnFrames(frames_, Stretch(encoded[0], counts), out);
  }

  // The audio of a frame overlaps with that of its neighbors, so the spectrum of those is computed too. Every call uses
  // an Istft of its own: the voice keeps nothing between two chunks, and one can be repeated after a Cancel.
  bool RunDecoder(const Frames& in, int begin, int end, std::vector<float>* out) override {
    if (cancelled_) return false;  // before the input is copied
    const int neighbors = (tables_.n_fft / tables_.hop) / 2;  // on each side; 2 of them for 1024 and 256
    const int left = std::max(begin - neighbors, 0);
    const int right = std::min(end + neighbors, in.count);
    const auto decode = [this](Frames part, Frames* wide) { return RunOnFrames(decoder_, std::move(part), wide); };
    Frames spectrum;
    if (!DecodeWithOverlap(in, left, right, tables_.overlap, decode, &spectrum)) return false;

    Istft istft(tables_.n_fft, tables_.hop);
    std::vector<float> audio;
    for (int t = 0; t < spectrum.count; t += kIstftFrames) {
      istft.Push(Slice(spectrum, t, std::min(t + kIstftFrames, spectrum.count)), &audio);
      if (cancelled_) return false;
    }
    istft.Flush(&audio);
    const auto sample = [&](int frame) { return audio.begin() + std::ptrdiff_t(frame - left) * tables_.hop; };
    out->assign(sample(begin), sample(end));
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

  // *out gets all outputs of the model.
  bool Run(Model& model, const std::vector<Ort::Value>& values, std::vector<Frames>* out) {
    Ort::RunOptions options;
    const ActiveRun::Scope scope(&active_, &options);
    if (cancelled_) return false;
    std::vector<Frames> result;
    try {
      for (const Ort::Value& tensor : model.Run(options, values)) result.push_back(ToFrames(tensor));
    } catch (const Ort::Exception&) {
      if (!cancelled_) throw;  // otherwise it is the error that a terminated run gives
    }
    if (cancelled_) return false;
    *out = std::move(result);
    return true;
  }

  bool RunOnFrames(Model& model, Frames in, Frames* out) {
    const std::array<int64_t, 3> shape{1, in.channels, in.count};
    std::vector<Ort::Value> values;
    values.push_back(
        Ort::Value::CreateTensor<float>(memory_, in.data.data(), in.data.size(), shape.data(), shape.size()));
    std::vector<Frames> result;
    if (!Run(model, values, &result)) return false;
    if (result.at(0).count != in.count) throw std::runtime_error("a model does not keep the number of frames");
    *out = std::move(result[0]);
    return true;
  }

  const WrenTables tables_;
  const Ort::Env env_;
  const Ort::MemoryInfo memory_;
  Model encoder_, frames_, decoder_;
  std::atomic<bool> cancelled_{false};
  ActiveRun active_;
};

}  // namespace

std::unique_ptr<Voice> LoadWrenVoice(const std::string& voice_dir, int threads, std::string* error) {
  std::optional<WrenTables> tables = WrenTables::Load(voice_dir, error);
  if (!tables) return nullptr;
  try {
    OpenLibrary();
    return std::make_unique<WrenVoice>(std::move(*tables), voice_dir, threads);
  } catch (const std::exception& e) {
    *error = e.what();
    return nullptr;
  }
}

}  // namespace wrenvox
