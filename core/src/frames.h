// What goes from the acoustic part of a voice to its decoder.
#pragma once

#include <algorithm>
#include <cstddef>
#include <vector>

namespace wrenvox {

struct Frames {
  int channels = 0;
  int count = 0;
  std::vector<float> data;  // channel-major: all frames of channel 0, then all of channel 1, ...
};

inline Frames Slice(const Frames& all, int begin, int end) {
  Frames part{all.channels, end - begin, {}};
  part.data.reserve(size_t(part.channels) * part.count);
  for (int c = 0; c < all.channels; ++c) {
    const float* row = all.data.data() + size_t(c) * all.count;
    part.data.insert(part.data.end(), row + begin, row + end);
  }
  return part;
}

// Runs `decode` on frames begin to end of `in` plus the overlap, and cuts the overlap off again. `decode` takes the
// input Frames and a pointer to the output. If it returns false, so does this function, and *out does not change.
template <typename Decode>
bool DecodeWithOverlap(const Frames& in, int begin, int end, int overlap, Decode decode, Frames* out) {
  const int left = std::max(begin - overlap, 0);
  const int right = std::min(end + overlap, in.count);
  Frames wide;
  if (!decode(Slice(in, left, right), &wide)) return false;
  const int per_frame = wide.count / (right - left);  // 1 for a spectrum, the hop size for audio
  *out = Slice(wide, (begin - left) * per_frame, (end - left) * per_frame);
  return true;
}

}  // namespace wrenvox
