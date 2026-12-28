#include "ort_session.h"

#include <dlfcn.h>

#include <stdexcept>

namespace wrenvox {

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

Model::Model(const Ort::Env& env, const std::string& path, const Ort::SessionOptions& options)
    : session_(env, path.c_str(), options),
      inputs_(session_.GetInputNames()),
      outputs_(session_.GetOutputNames()) {}

std::vector<Ort::Value> Model::Run(const Ort::RunOptions& options, const std::vector<Ort::Value>& values) {
  std::vector<const char*> inputs, outputs;
  for (const std::string& name : inputs_) inputs.push_back(name.c_str());
  for (const std::string& name : outputs_) outputs.push_back(name.c_str());
  if (values.size() != inputs.size()) throw std::runtime_error("the model has an unexpected number of inputs");
  return session_.Run(options, inputs.data(), values.data(), values.size(), outputs.data(), outputs.size());
}

}  // namespace wrenvox
