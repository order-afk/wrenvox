#include <dlfcn.h>

#include <array>
#include <optional>
#include <stdexcept>

#include "backend.h"
#define ORT_API_MANUAL_INIT
#include "onnxruntime_cxx_api.h"

namespace {

// The library is opened here and not linked, so that a run with ncnn neither pays for its memory nor dies with it if
// it crashes while loading.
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
  std::vector<Ort::Value> Run(const std::vector<Ort::Value>& values) {
    std::vector<const char*> inputs, outputs;
    for (const std::string& name : inputs_) inputs.push_back(name.c_str());
    for (const std::string& name : outputs_) outputs.push_back(name.c_str());
    if (values.size() != inputs.size()) throw std::runtime_error("the model has an unexpected number of inputs");
    return session_.Run(Ort::RunOptions{nullptr}, inputs.data(), values.data(), values.size(), outputs.data(),
                        outputs.size());
  }

 private:
  Ort::Session session_;
  std::vector<std::string> inputs_, outputs_;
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
      const Frames hidden = ToFrames(encoder_->Run(values)[0]);
      *out = RunOnFrames(*frame_, Stretch(hidden, frames));
      return true;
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
    *out = ToFrames(piper_->Run(values)[0]);
    return true;
  }

  bool RunDecoder(const Frames& in, int begin, int end, Frames* out) override {
    *out = DecodeWithOverlap(in, begin, end, overlap_,
                             [this](Frames part) { return RunOnFrames(*decoder_, std::move(part)); });
    return true;
  }

  // Cancellation is Task 5 of the Phase 0 plan. Until then a run always completes.
  void Cancel() override {}
  void ResetCancel() override {}

 private:
  Frames RunOnFrames(Model& model, Frames in) {
    const std::array<int64_t, 3> shape{1, in.channels, in.count};
    std::vector<Ort::Value> values;
    values.push_back(
        Ort::Value::CreateTensor<float>(*memory_, in.data.data(), in.data.size(), shape.data(), shape.size()));
    return ToFrames(model.Run(values)[0]);
  }

  std::optional<Ort::Env> env_;
  std::optional<Ort::MemoryInfo> memory_;
  std::optional<Model> encoder_, frame_, piper_, decoder_;
  int overlap_ = 0;
};

}  // namespace

std::unique_ptr<Backend> MakeOrtBackend() { return std::make_unique<OrtBackend>(); }
