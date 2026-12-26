#include <cstring>
#include <stdexcept>

#include "backend.h"
#include "net.h"

namespace {

Frames ToFrames(const ncnn::Mat& mat) {
  const ncnn::Mat flat = mat.reshape(mat.w * mat.h * mat.c);  // removes the padding between channels
  const float* data = flat;
  return {mat.h * mat.c, mat.w, std::vector<float>(data, data + flat.w)};
}

ncnn::Mat ToMat(const Frames& frames) {
  ncnn::Mat mat(frames.count, frames.channels);
  std::memcpy(mat.data, frames.data.data(), frames.data.size() * sizeof(float));
  return mat;
}

// pnnx names the inputs and outputs in0, out0, out1, ...
std::vector<Frames> Run(const ncnn::Net& net, const ncnn::Mat& in) {
  ncnn::Extractor extractor = net.create_extractor();
  if (extractor.input("in0", in) != 0) throw std::runtime_error("ncnn did not accept the input");
  std::vector<Frames> outputs;
  for (size_t i = 0; i < net.output_indexes().size(); ++i) {
    ncnn::Mat out;
    if (extractor.extract(("out" + std::to_string(i)).c_str(), out) != 0 || out.empty()) {
      throw std::runtime_error("ncnn could not compute the output");
    }
    outputs.push_back(ToFrames(out));
  }
  return outputs;
}

class NcnnBackend : public Backend {
 public:
  bool Load(const std::string& dir, const std::string& model, int threads, std::string* error) override {
    const ModelInfo* info = FindModel(model);
    if (!info) {
      *error = "unknown model: " + model;
      return false;
    }
    if (model == "piper") {
      *error = "ncnn has only the decoder of Piper: use the model \"piper_b\", or the backend \"ort\" for \"piper\"";
      return false;
    }
    has_acoustic_ = model != "piper_b";
    overlap_ = info->overlap;
    const auto open = [&](ncnn::Net& net, const std::string& name) {
      net.clear();
      net.opt.num_threads = threads;
      const std::string path = dir + "/" + name + ".ncnn";
      if (net.load_param((path + ".param").c_str()) == 0 && net.load_model((path + ".bin").c_str()) == 0) return true;
      *error = "ncnn cannot load " + path + ".param and .bin";
      return false;
    };
    if (!has_acoustic_) return open(decoder_, model);
    return open(encoder_, model + "_enc") && open(frame_, model + "_frame") && open(decoder_, model + "_dec");
  }

  bool RunAcoustic(const std::vector<int64_t>& ids, int frames, Frames* out) override {
    if (!has_acoustic_) throw std::runtime_error("this model has no acoustic part");
    ncnn::Mat input(int(ids.size()));
    int* data = input;  // the Embed layer of ncnn reads 32-bit ids
    for (size_t i = 0; i < ids.size(); ++i) data[i] = int(ids[i]);
    const Frames hidden = Run(encoder_, input)[0];
    *out = Run(frame_, ToMat(Stretch(hidden, frames)))[0];
    return true;
  }

  bool RunDecoder(const Frames& in, int begin, int end, Frames* out) override {
    *out = DecodeWithOverlap(in, begin, end, overlap_,
                             [this](const Frames& part) { return Run(decoder_, ToMat(part))[0]; });
    return true;
  }

  // Cancellation is Task 5 of the Phase 0 plan. Until then a run always completes.
  void Cancel() override {}
  void ResetCancel() override {}

 private:
  ncnn::Net encoder_, frame_, decoder_;
  bool has_acoustic_ = false;
  int overlap_ = 0;
};

}  // namespace

std::unique_ptr<Backend> MakeNcnnBackend() { return std::make_unique<NcnnBackend>(); }
