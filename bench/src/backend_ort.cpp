#include <dlfcn.h>

#include <array>
#include <atomic>
#include <optional>
#include <stdexcept>
#include <thread>

#include "backend.h"
#define ORT_API_MANUAL_INIT
#include "onnxruntime_cxx_api.h"

namespace {

// The library is opened here and not linked, so that only this file depends on it and a library that cannot be loaded
// is an error that Load reports.
void OpenLibrary() {
  static const bool opened = [] {
    void* library = dlopen("libonnxruntime.so", RTLD_NOW);
    if (!library) throw std::runtime_error(dlerror());
    const auto get_base = reinterpret_cast<const OrtApiBase* (*)()>(dlsym(library, "OrtGetApiBase"));
    const OrtApi* api = get_base ? get_base()->GetApi(ORT_API_VERSION) : nullptr;
    if (!api) throw std::runtime_error("libonnxruntime.so is older than the headers it is used with");
    Ort::InitApi(api);
    return true;
  }();
  (void)opened;
}

Frames ToFrames(const Ort::Value& tensor) {
  const auto info = tensor.GetTensorTypeAndShapeInfo();
  const size_t size = info.GetElementCount();
  const int count = int(info.GetShape().back());
  const float* data = tensor.GetTensorData<float>();
  return {count > 0 ? int(size / count) : 0, count, std::vector<float>(data, data + size)};
}

class Model {
 public:
  Model(const Ort::Env& env, const std::string& path, const Ort::SessionOptions& options)
      : session_(env, path.c_str(), options),
        inputs_(session_.GetInputNames()),
        outputs_(session_.GetOutputNames()) {}

  // One tensor for every input of the model, in its order.
  std::vector<Ort::Value> Run(const Ort::RunOptions& options, const std::vector<Ort::Value>& values) {
    std::vector<const char*> inputs, outputs;
    for (const std::string& name : inputs_) inputs.push_back(name.c_str());
    for (const std::string& name : outputs_) outputs.push_back(name.c_str());
    if (values.size() != inputs.size()) throw std::runtime_error("the model has an unexpected number of inputs");
    return session_.Run(options, inputs.data(), values.data(), values.size(), outputs.data(), outputs.size());
  }

 private:
  Ort::Session session_;
  std::vector<std::string> inputs_, outputs_;
};

// Lets Cancel terminate the run in progress without a lock. Each run has its own options, and they must not be freed
// while another thread is still using them.
class ActiveRun {
 public:
  // Called by any thread. Does nothing if there is no run.
  void Terminate() {
    ++users_;
    if (Ort::RunOptions* options = options_) options->SetTerminate();
    --users_;
  }

  // Makes `options` visible to Terminate for as long as the object exists.
  class Scope {
   public:
    Scope(ActiveRun* run, Ort::RunOptions* options) : run_(run) { run_->options_ = options; }
    ~Scope() {
      run_->options_ = nullptr;
      while (run_->users_ != 0) std::this_thread::yield();
    }
    Scope(const Scope&) = delete;
    Scope& operator=(const Scope&) = delete;

   private:
    ActiveRun* const run_;
  };

 private:
  // Both rely on the sequentially consistent order: either Terminate sees that the options are gone, or the run sees
  // that they are in use.
  std::atomic<Ort::RunOptions*> options_{nullptr};
  std::atomic<int> users_{0};
};

class OrtBackend : public Backend {
 public:
  bool Load(const std::string& dir, const std::string& model, int threads, std::string* error) override {
    const ModelInfo* info = FindModel(model);
    if (!info) {
      *error = "unknown model: " + model;
      return false;
    }
    try {
      OpenLibrary();
      env_.emplace(ORT_LOGGING_LEVEL_ERROR, "wvbench");
      memory_.emplace(Ort::MemoryInfo::CreateCpu(OrtArenaAllocator, OrtMemTypeDefault));
      Ort::SessionOptions options;
      options.SetIntraOpNumThreads(threads);
      options.SetInterOpNumThreads(1);
      const auto open = [&](std::optional<Model>& part, const std::string& name) {
        part.emplace(*env_, dir + "/" + name + ".onnx", options);
      };
      if (model == "piper") {
        open(piper_, "piper_a");
        open(decoder_, "piper_b");
      } else if (model == "piper_b") {
        open(decoder_, "piper_b");
      } else {
        open(encoder_, model + "_enc");
        open(frame_, model + "_frame");
        open(decoder_, model + "_dec");
      }
    } catch (const std::exception& e) {
      *error = e.what();
      return false;
    }
    overlap_ = info->overlap;
    return true;
  }

  bool RunAcoustic(const std::vector<int64_t>& ids, int frames, Frames* out) override {
    std::vector<int64_t> input = ids;  // ONNX Runtime wants a pointer that is not const
    const std::array<int64_t, 2> shape{1, int64_t(input.size())};
    std::vector<Ort::Value> values;
    values.push_back(
        Ort::Value::CreateTensor<int64_t>(*memory_, input.data(), input.size(), shape.data(), shape.size()));
    if (encoder_) {
      Frames hidden;
      return Run(*encoder_, values, &hidden) && RunOnFrames(*frame_, Stretch(hidden, frames), out);
    }
    if (!piper_) throw std::runtime_error("this model has no acoustic part");

    // Without the scale, the voice speaks the 223 ids of the benchmark in 471 frames. With it, 690 frames wanted give
    // about 690: the measured rate already includes that every duration is rounded up.
    constexpr double kFramesPerId = 1.91;
    int64_t length = int64_t(input.size());
    std::array<float, 3> scales{0, float(frames / kFramesPerId / double(input.size())), 0};  // noise, length, noise
    const int64_t one = 1, three = 3;
    values.push_back(Ort::Value::CreateTensor<int64_t>(*memory_, &length, 1, &one, 1));
    values.push_back(Ort::Value::CreateTensor<float>(*memory_, scales.data(), scales.size(), &three, 1));
    return Run(*piper_, values, out);
  }

  bool RunDecoder(const Frames& in, int begin, int end, Frames* out) override {
    if (cancelled_) return false;  // before the input is copied
    return DecodeWithOverlap(
        in, begin, end, overlap_,
        [this](Frames part, Frames* wide) { return RunOnFrames(*decoder_, std::move(part), wide); }, out);
  }

  void Cancel() override {
    cancelled_ = true;  // before Terminate: a run that is about to start sees either this or the terminate flag
    active_.Terminate();
  }
  void ResetCancel() override { cancelled_ = false; }

 private:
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

  bool RunOnFrames(Model& model, Frames in, Frames* out) {
    const std::array<int64_t, 3> shape{1, in.channels, in.count};
    std::vector<Ort::Value> values;
    values.push_back(
        Ort::Value::CreateTensor<float>(*memory_, in.data.data(), in.data.size(), shape.data(), shape.size()));
    return Run(model, values, out);
  }

  std::optional<Ort::Env> env_;
  std::optional<Ort::MemoryInfo> memory_;
  std::optional<Model> encoder_, frame_, piper_, decoder_;
  int overlap_ = 0;
  std::atomic<bool> cancelled_{false};
  ActiveRun active_;
};

}  // namespace

std::unique_ptr<Backend> MakeOrtBackend() { return std::make_unique<OrtBackend>(); }
