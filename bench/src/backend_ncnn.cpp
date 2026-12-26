#include <atomic>
#include <cstring>
#include <functional>
#include <stdexcept>

#include "backend.h"
#include "layer.h"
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

struct Part {
  ncnn::Net net;
  std::vector<int> steps;  // one blob of every layer
  // Used in place of the pool that ncnn has for its blobs. ncnn copies every blob that it hands out from its own pool,
  // which would cost time and memory at each step.
  ncnn::PoolAllocator pool;

  Part() { pool.set_size_compare_ratio(0.0f); }  // as ncnn sets its own
};

// ncnn cannot be interrupted, but it computes only what is needed for the blob that it is asked for. A run therefore
// asks for the layers one by one. This lists them in the order in which ncnn gets to them on its own: from the outputs
// back to the input, one branch after the other. Any other order, such as that of the .param file, can keep more blobs
// in memory at once.
std::vector<int> Steps(const ncnn::Net& net) {
  std::vector<int> blobs;
  std::vector<bool> visited(net.layers().size());
  const std::function<void(int)> visit = [&](int blob) {
    const int producer = net.blobs()[blob].producer;
    if (visited[producer]) return;
    visited[producer] = true;
    for (const int bottom : net.layers()[producer]->bottoms) visit(bottom);
    blobs.push_back(blob);
  };
  for (const int output : net.output_indexes()) visit(output);
  return blobs;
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
    const auto open = [&](Part& part, const std::string& name) {
      ncnn::Net& net = part.net;
      net.clear();
      net.opt.num_threads = threads;
      const std::string path = dir + "/" + name + ".ncnn";
      if (net.load_param((path + ".param").c_str()) == 0 && net.load_model((path + ".bin").c_str()) == 0) {
        part.steps = Steps(net);
        return true;
      }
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
    Frames hidden;
    return Run(encoder_, input, &hidden) && Run(frame_, ToMat(Stretch(hidden, frames)), out);
  }

  bool RunDecoder(const Frames& in, int begin, int end, Frames* out) override {
    if (cancelled_) return false;  // before the input is copied
    return DecodeWithOverlap(
        in, begin, end, overlap_,
        [this](const Frames& part, Frames* wide) { return Run(decoder_, ToMat(part), wide); }, out);
  }

  void Cancel() override { cancelled_ = true; }
  void ResetCancel() override { cancelled_ = false; }

 private:
  // Computes every output of the part, as ONNX Runtime does, and gives the first one.
  bool Run(Part& part, const ncnn::Mat& in, Frames* out) {
    if (cancelled_) return false;
    ncnn::Extractor extractor = part.net.create_extractor();
    extractor.set_blob_allocator(&part.pool);
    if (extractor.input("in0", in) != 0) throw std::runtime_error("ncnn did not accept the input");
    for (const int blob : part.steps) {
      ncnn::Mat unused;
      constexpr int kAsStored = 1;  // skips the conversion to a plain layout
      if (extractor.extract(blob, unused, kAsStored) != 0) throw std::runtime_error("ncnn could not compute a layer");
      if (cancelled_) return false;
    }
    Frames first;
    for (size_t i = 0; i < part.net.output_indexes().size(); ++i) {
      ncnn::Mat output;
      // pnnx names the inputs and outputs in0, out0, out1, ...
      if (extractor.extract(("out" + std::to_string(i)).c_str(), output) != 0 || output.empty()) {
        throw std::runtime_error("ncnn could not compute the output");
      }
      if (cancelled_) return false;
      if (i == 0) first = ToFrames(output);
    }
    *out = std::move(first);
    return true;
  }

  Part encoder_, frame_, decoder_;
  bool has_acoustic_ = false;
  int overlap_ = 0;
  std::atomic<bool> cancelled_{false};
};

}  // namespace

std::unique_ptr<Backend> MakeNcnnBackend() { return std::make_unique<NcnnBackend>(); }
