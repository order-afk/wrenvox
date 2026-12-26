#pragma once

#include <cmath>
#include <cstddef>
#include <limits>

// Signal-to-noise ratio in dB. Not a number if either signal has one.
inline double Snr(const float* got, const float* want, size_t size) {
  double signal = 0, noise = 0;
  for (size_t i = 0; i < size; ++i) {
    const double difference = double(got[i]) - want[i];
    signal += double(want[i]) * want[i];
    noise += difference * difference;
  }
  if (noise == 0 && signal > 0) return std::numeric_limits<double>::infinity();
  return 10 * std::log10(signal / noise);
}
