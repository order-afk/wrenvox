#include "istft.h"

#include <algorithm>
#include <cmath>
#include <stdexcept>

// Without a cache, every call would compute the twiddle factors again.
#define POCKETFFT_CACHE_SIZE 4
#define POCKETFFT_NO_MULTITHREADING
#include "pocketfft_hdronly.h"

namespace wrenvox {

Istft::Istft(int n_fft, int hop)
    : n_fft_(n_fft), hop_(hop), window_(n_fft), frame_(n_fft), bins_(n_fft / 2 + 1), sum_(n_fft), weight_(n_fft) {
  const double step = 2 * 3.14159265358979323846 / n_fft;
  for (int i = 0; i < n_fft; ++i) window_[i] = float(0.5 - 0.5 * std::cos(step * i));
  Reset();
}

void Istft::Reset() {
  std::fill(sum_.begin(), sum_.end(), 0.0f);
  std::fill(weight_.begin(), weight_.end(), 0.0f);
  skip_ = (n_fft_ - hop_) / 2;
  empty_ = true;
}

void Istft::Push(const Frames& spec, std::vector<float>* pcm) {
  const int bins = int(bins_.size());
  if (spec.channels != 2 * bins) throw std::invalid_argument("the spectrum does not have n_fft + 2 channels");
  // One transform per frame: pocketfft would compute several at once with other instructions, and the rounding of a
  // frame would then depend on the chunk it is in.
  const pocketfft::shape_t shape{size_t(n_fft_)};
  const pocketfft::stride_t bin_stride{sizeof(std::complex<float>)}, sample_stride{sizeof(float)};
  for (int t = 0; t < spec.count; ++t) {
    const float* re = spec.data.data() + t;
    const float* im = re + size_t(bins) * spec.count;
    for (int k = 0; k < bins; ++k) bins_[k] = {re[size_t(k) * spec.count], im[size_t(k) * spec.count]};
    pocketfft::c2r(shape, bin_stride, sample_stride, 0, pocketfft::BACKWARD, bins_.data(), frame_.data(),
                   1.0f / float(n_fft_));
    for (int i = 0; i < n_fft_; ++i) {
      sum_[i] += frame_[i] * window_[i];
      weight_[i] += window_[i] * window_[i];
    }
    empty_ = false;
    Emit(hop_, pcm);
  }
}

void Istft::Flush(std::vector<float>* pcm) {
  if (!empty_) Emit((n_fft_ - hop_) / 2, pcm);
  Reset();
}

// Moves the first `count` samples out of the window.
void Istft::Emit(int count, std::vector<float>* pcm) {
  const int dropped = std::min(skip_, count);
  skip_ -= dropped;
  for (int i = dropped; i < count; ++i) pcm->push_back(sum_[i] / weight_[i]);
  for (std::vector<float>* buffer : {&sum_, &weight_}) {
    std::copy(buffer->begin() + count, buffer->end(), buffer->begin());
    std::fill(buffer->end() - count, buffer->end(), 0.0f);
  }
}

}  // namespace wrenvox
