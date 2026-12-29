#pragma once

#include <complex>
#include <vector>

#include "frames.h"

namespace wrenvox {

// Streaming inverse short-time Fourier transform with a periodic Hann window. Every frame adds exactly `hop` samples:
// half of the window's overhang is cut off at the start and at the end of the signal.
class Istft {
 public:
  Istft(int n_fft, int hop);

  // spec: the real parts of n_fft / 2 + 1 bins, then the imaginary ones. Appends the samples that no later frame
  // changes to *pcm.
  void Push(const Frames& spec, std::vector<float>* pcm);
  // Appends the rest. After that the object is ready for a new signal.
  void Flush(std::vector<float>* pcm);

 private:
  void Emit(int count, std::vector<float>* pcm);
  void Reset();

  const int n_fft_;
  const int hop_;
  std::vector<float> window_;
  std::vector<float> frame_;
  std::vector<std::complex<float>> bins_;
  // The next n_fft samples: the sum of the windowed frames, and of the squared windows to divide it by.
  std::vector<float> sum_;
  std::vector<float> weight_;
  int skip_ = 0;  // samples to drop before the signal starts
  bool empty_ = true;
};

}  // namespace wrenvox
