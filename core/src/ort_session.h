// Opening ONNX Runtime, and running and terminating a model with it.
#pragma once

#include <atomic>
#include <string>
#include <thread>
#include <vector>

#include "frames.h"
#define ORT_API_MANUAL_INIT
#include "onnxruntime_cxx_api.h"

namespace wrenvox {

// Call this before anything else of ONNX Runtime. Throws a std::exception if the library cannot be loaded. It is opened
// here and not linked, so that this is an error that the caller can report.
void OpenLibrary();

Frames ToFrames(const Ort::Value& tensor);

class Model {
 public:
  Model(const Ort::Env& env, const std::string& path, const Ort::SessionOptions& options);

  // One tensor for every input of the model, in its order.
  std::vector<Ort::Value> Run(const Ort::RunOptions& options, const std::vector<Ort::Value>& values);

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

}  // namespace wrenvox
