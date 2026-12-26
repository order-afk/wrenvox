// The interface that both runtimes implement. Phase 0 measures them and the loser is deleted.
#pragma once

#include <algorithm>
#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

struct Frames {
  int channels = 0;
  int count = 0;
  std::vector<float> data;  // channel-major: all frames of channel 0, then all of channel 1, ...
};

struct ModelInfo {
  std::string_view name;
  int overlap;  // frames that the decoder needs on each side of the ones it is asked for
  int sample_rate;
};

// "piper_b" is only the decoder of "piper".
inline constexpr ModelInfo kModels[] = {
    {"wv_s", 21, 24000}, {"wv_m", 27, 24000}, {"wv_l", 27, 24000}, {"piper", 12, 22050}, {"piper_b", 12, 22050},
};

inline const ModelInfo* FindModel(std::string_view name) {
  for (const ModelInfo& model : kModels) {
    if (model.name == name) return &model;
  }
  return nullptr;
}

class Backend {
 public:
  virtual ~Backend() = default;

  // Loads the files that bench/models/prepare.py wrote to dir. On failure returns false and fills *error.
  virtual bool Load(const std::string& dir, const std::string& model, int threads, std::string* error) = 0;

  // Both return false and leave *out alone if they were cancelled, and throw a std::exception if the runtime fails.
  //
  // Phone ids to 192-channel frames. The skeletons give exactly `frames` frames. Piper decides its own length, which
  // is only close to `frames`.
  virtual bool RunAcoustic(const std::vector<int64_t>& ids, int frames, Frames* out) = 0;
  // Decodes frames begin to end of `in`, reading the overlap around them from `in` as well. The skeletons give one
  // spectrum per frame (513 real parts, then 513 imaginary ones), Piper gives one channel of audio.
  virtual bool RunDecoder(const Frames& in, int begin, int end, Frames* out) = 0;

  // Stops the current run and all later ones until ResetCancel. Callable from any thread at any time while the object
  // exists, and takes no locks.
  virtual void Cancel() = 0;
  // Only between runs.
  virtual void ResetCancel() = 0;
};

std::unique_ptr<Backend> MakeOrtBackend();
std::unique_ptr<Backend> MakeNcnnBackend();

inline std::unique_ptr<Backend> MakeBackend(std::string_view name) {
  if (name == "ort") return MakeOrtBackend();
  if (name == "ncnn") return MakeNcnnBackend();
  return nullptr;
}

inline Frames Slice(const Frames& all, int begin, int end) {
  Frames part{all.channels, end - begin, {}};
  part.data.reserve(size_t(part.channels) * part.count);
  for (int c = 0; c < all.channels; ++c) {
    const float* row = all.data.data() + size_t(c) * all.count;
    part.data.insert(part.data.end(), row + begin, row + end);
  }
  return part;
}

// Repeats the hidden states of the phones evenly until there are `count` frames. The skeletons are untrained, so their
// predicted durations mean nothing.
inline Frames Stretch(const Frames& hidden, int count) {
  Frames out{hidden.channels, count, {}};
  out.data.reserve(size_t(out.channels) * count);
  for (int c = 0; c < hidden.channels; ++c) {
    const float* row = hidden.data.data() + size_t(c) * hidden.count;
    for (int t = 0; t < count; ++t) out.data.push_back(row[int64_t(t) * hidden.count / count]);
  }
  return out;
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
