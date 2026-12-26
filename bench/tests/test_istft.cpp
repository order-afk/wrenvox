#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include "doctest.h"

#include <cmath>
#include <vector>

#include "istft.h"
#include "snr.h"

namespace {

constexpr int kFft = 1024;
constexpr int kHop = 256;
constexpr int kBins = kFft / 2 + 1;
constexpr double kPi = 3.14159265358979323846;

float Sine(int sample) { return float(0.5 * std::sin(2 * kPi * 440 * sample / 24000)); }

// The forward transform, written out as its definition so that it shares no code with the inverse. Frame t is
// centered on the middle of output samples t * hop to (t + 1) * hop.
Frames SineSpectrum(int count) {
  std::vector<double> cosine(kFft), sine(kFft), window(kFft);
  for (int i = 0; i < kFft; ++i) {
    cosine[i] = std::cos(2 * kPi * i / kFft);
    sine[i] = std::sin(2 * kPi * i / kFft);
    window[i] = 0.5 - 0.5 * cosine[i];
  }
  Frames spec{2 * kBins, count, std::vector<float>(size_t(2 * kBins) * count)};
  for (int t = 0; t < count; ++t) {
    for (int k = 0; k < kBins; ++k) {
      double re = 0, im = 0;
      for (int i = 0; i < kFft; ++i) {
        const double x = window[i] * Sine(t * kHop - (kFft - kHop) / 2 + i);
        re += x * cosine[k * i % kFft];
        im -= x * sine[k * i % kFft];
      }
      spec.data[size_t(k) * count + t] = float(re);
      spec.data[size_t(kBins + k) * count + t] = float(im);
    }
  }
  return spec;
}

Frames Part(const Frames& all, int begin, int end) {
  Frames part{all.channels, end - begin, {}};
  for (int c = 0; c < all.channels; ++c) {
    const auto row = all.data.begin() + size_t(c) * all.count;
    part.data.insert(part.data.end(), row + begin, row + end);
  }
  return part;
}

}  // namespace

TEST_CASE("the forward transform of a 440 Hz sine is inverted") {
  const int count = 60;
  Istft istft(kFft, kHop);
  std::vector<float> pcm;
  istft.Push(SineSpectrum(count), &pcm);
  istft.Flush(&pcm);

  REQUIRE(pcm.size() == size_t(count * kHop));
  std::vector<float> want(pcm.size());
  for (size_t i = 0; i < want.size(); ++i) want[i] = Sine(int(i));
  CHECK(Snr(pcm.data() + kFft, want.data() + kFft, pcm.size() - 2 * kFft) > 60);
}

TEST_CASE("frames pushed at once and in chunks of 24 give bit-identical output") {
  const Frames spec = SineSpectrum(100);
  std::vector<float> whole, chunked;
  Istft a(kFft, kHop), b(kFft, kHop);
  a.Push(spec, &whole);
  a.Flush(&whole);
  for (int begin = 0; begin < spec.count; begin += 24) {
    b.Push(Part(spec, begin, std::min(begin + 24, spec.count)), &chunked);
  }
  b.Flush(&chunked);
  REQUIRE(whole.size() == size_t(spec.count * kHop));
  CHECK(chunked == whole);
}

TEST_CASE("audio comes out while frames go in") {
  const Frames spec = SineSpectrum(24);
  Istft istft(kFft, kHop);
  std::vector<float> pcm;
  istft.Push(spec, &pcm);
  // Only the samples that the next frame still changes are held back.
  CHECK(pcm.size() == size_t(24 * kHop - (kFft - kHop) / 2));
}

TEST_CASE("after Flush the next signal starts from nothing") {
  const Frames spec = SineSpectrum(8);
  Istft istft(kFft, kHop);
  std::vector<float> first, second;
  istft.Push(spec, &first);
  istft.Flush(&first);
  istft.Push(spec, &second);
  istft.Flush(&second);
  REQUIRE(first.size() == size_t(8 * kHop));
  CHECK(second == first);
}

TEST_CASE("a signal shorter than the window") {
  Istft istft(kFft, kHop);
  std::vector<float> pcm;
  istft.Flush(&pcm);
  CHECK(pcm.empty());
  istft.Push(SineSpectrum(1), &pcm);
  istft.Flush(&pcm);
  REQUIRE(pcm.size() == size_t(kHop));
  for (int i = 0; i < kHop; ++i) CHECK(pcm[i] == doctest::Approx(Sine(i)).epsilon(0.001));
}
