#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include "doctest.h"

#include <stdlib.h>
#include <sys/wait.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <limits>
#include <string>
#include <vector>

#include "backend.h"
#include "snr.h"

namespace fs = std::filesystem;

namespace {

const std::string kModelDir = WVBENCH_MODELS;  // written by bench/models/prepare.py

std::vector<int64_t> Ids(int count) {
  std::vector<int64_t> ids(count);
  for (int i = 0; i < count; ++i) ids[i] = (i * 37 + 5) % 96;
  return ids;
}

std::unique_ptr<Backend> Loaded(const std::string& name, const std::string& model) {
  auto backend = MakeBackend(name);
  REQUIRE(backend);
  std::string error;
  const bool ok = backend->Load(kModelDir, model, 1, &error);
  INFO(name, " ", model, ": ", error, " (run python bench/models/prepare.py first)");
  REQUIRE(ok);
  CHECK(error.empty());
  return backend;
}

double FramesSnr(const Frames& got, const Frames& want) {
  REQUIRE(got.channels == want.channels);
  REQUIRE(got.count == want.count);
  REQUIRE(got.data.size() == size_t(got.channels) * got.count);
  REQUIRE(want.data.size() == got.data.size());
  return Snr(got.data.data(), want.data.data(), got.data.size());
}

struct TempDir {
  fs::path path;
  TempDir() {
    std::string name = (fs::temp_directory_path() / "wvbench_XXXXXX").string();
    REQUIRE(mkdtemp(name.data()));
    path = name;
  }
  ~TempDir() { fs::remove_all(path); }
};

struct Result {
  int status = -1;
  std::string out;  // standard output only
};

Result Wvbench(const std::string& arguments) {
  Result result;
  FILE* pipe = popen((std::string("'") + WVBENCH + "' " + arguments + " 2>/dev/null").c_str(), "r");
  REQUIRE(pipe);
  char buffer[4096];
  for (size_t n; (n = fread(buffer, 1, sizeof buffer, pipe)) > 0;) result.out.append(buffer, n);
  const int status = pclose(pipe);
  REQUIRE(WIFEXITED(status));
  result.status = WEXITSTATUS(status);
  return result;
}

Result Wvbench(const std::string& backend, const std::string& model, const std::string& mode, int repeat,
               const std::string& dir = kModelDir) {
  return Wvbench("--backend " + backend + " --model " + model + " --threads 1 --mode " + mode + " --repeat " +
                 std::to_string(repeat) + " --dir '" + dir + "'");
}

// The raw JSON value of a field, such as 12.5, null or "text".
std::string Field(const std::string& json, const std::string& key) {
  const std::string mark = "\"" + key + "\":";
  const size_t begin = json.find(mark);
  if (begin == std::string::npos) return "missing";
  const size_t from = begin + mark.size();
  size_t end = from;
  if (json[from] == '"') {
    for (end = from + 1; json[end] != '"'; ++end) end += json[end] == '\\';
    ++end;
  } else {
    end = json.find_first_of(",}", from);
  }
  return json.substr(from, end - from);
}

double Number(const std::string& json, const std::string& key) {
  const std::string value = Field(json, key);
  INFO(key, " is ", value, " in ", json);
  char* end = nullptr;
  const double number = strtod(value.c_str(), &end);
  REQUIRE((end != value.c_str() && *end == '\0'));
  return number;
}

// A model directory whose decoder is one convolution with every weight set to `weight`.
void WriteModelWithDecoderWeight(const fs::path& dir, float weight) {
  for (const char* part : {"wv_s_enc", "wv_s_frame"}) {
    for (const char* suffix : {".ncnn.param", ".ncnn.bin"}) {
      fs::copy_file(fs::path(kModelDir) / (std::string(part) + suffix), dir / (std::string(part) + suffix));
    }
  }
  const int weights = 192 * 1026;
  std::ofstream(dir / "wv_s_dec.ncnn.param")
      << "7767517\n2 2\nInput in0 0 1 in0\nConvolution1D conv 1 1 in0 out0 0=1026 1=1 6=" << weights << "\n";
  std::ofstream bin(dir / "wv_s_dec.ncnn.bin", std::ios::binary);
  const uint32_t float32_tag = 0;
  bin.write(reinterpret_cast<const char*>(&float32_tag), sizeof float32_tag);
  const std::vector<float> data(weights, weight);
  bin.write(reinterpret_cast<const char*>(data.data()), std::streamsize(data.size() * sizeof(float)));
}

}  // namespace

TEST_CASE("an unknown backend name gives nullptr") {
  CHECK(MakeBackend("nope") == nullptr);
  CHECK(MakeBackend("") == nullptr);
}

TEST_CASE("Load reports what is wrong") {
  for (const std::string name : {"ort", "ncnn"}) {
    CAPTURE(name);
    auto backend = MakeBackend(name);
    REQUIRE(backend);
    std::string error;
    CHECK_FALSE(backend->Load("/no/such/dir", "wv_s", 1, &error));
    CHECK(error.find("/no/such/dir") != std::string::npos);

    error.clear();
    CHECK_FALSE(backend->Load(kModelDir, "nope", 1, &error));
    CHECK(error.find("nope") != std::string::npos);
  }
}

TEST_CASE("ncnn has no full Piper and says so") {
  auto backend = MakeBackend("ncnn");
  REQUIRE(backend);
  std::string error;
  CHECK_FALSE(backend->Load(kModelDir, "piper", 1, &error));
  CHECK(error.find("piper_b") != std::string::npos);
  CHECK(error.find("ort") != std::string::npos);
}

TEST_CASE("both implementations agree on wv_s") {
  auto ort = Loaded("ort", "wv_s");
  auto ncnn = Loaded("ncnn", "wv_s");
  Frames ort_latents, ncnn_latents;
  REQUIRE(ort->RunAcoustic(Ids(110), 690, &ort_latents));
  REQUIRE(ncnn->RunAcoustic(Ids(110), 690, &ncnn_latents));
  CHECK(ort_latents.channels == 192);
  CHECK(ort_latents.count == 690);
  CHECK(FramesSnr(ncnn_latents, ort_latents) > 50);

  Frames ort_spec, ncnn_spec;
  REQUIRE(ort->RunDecoder(ort_latents, 100, 124, &ort_spec));
  REQUIRE(ncnn->RunDecoder(ort_latents, 100, 124, &ncnn_spec));
  CHECK(ort_spec.channels == 1026);
  CHECK(ort_spec.count == 24);
  CHECK(FramesSnr(ncnn_spec, ort_spec) > 50);
}

TEST_CASE("both implementations agree on Piper's decoder") {
  auto piper = Loaded("ort", "piper");
  Frames latents;
  REQUIRE(piper->RunAcoustic({1, 0, 21, 0, 23, 0, 21, 0, 3, 0, 22, 0, 37, 0, 38, 0, 10, 0, 2}, 60, &latents));
  CHECK(latents.channels == 192);
  REQUIRE(latents.count > 24);

  Frames whole, ort_pcm, ncnn_pcm;
  REQUIRE(piper->RunDecoder(latents, 0, 24, &whole));
  REQUIRE(Loaded("ort", "piper_b")->RunDecoder(latents, 0, 24, &ort_pcm));
  REQUIRE(Loaded("ncnn", "piper_b")->RunDecoder(latents, 0, 24, &ncnn_pcm));
  CHECK(whole.channels == 1);
  CHECK(whole.count == 24 * 256);
  CHECK(FramesSnr(ort_pcm, whole) > 100);
  CHECK(FramesSnr(ncnn_pcm, whole) > 50);
}

TEST_CASE("decoding in chunks of 24 frames leaves no seam") {
  for (const std::string name : {"ort", "ncnn"}) {
    for (const std::string model : {"wv_s", "wv_m", "wv_l", "piper_b"}) {
      CAPTURE(name);
      CAPTURE(model);
      auto backend = Loaded(name, model);
      Frames latents{192, 100, std::vector<float>(192 * 100)};
      for (size_t i = 0; i < latents.data.size(); ++i) latents.data[i] = float(std::sin(double(i * i % 1009)));

      Frames whole;
      REQUIRE(backend->RunDecoder(latents, 0, latents.count, &whole));
      const int per_frame = whole.count / latents.count;
      std::vector<float> chunked(whole.data.size());
      for (int begin = 0; begin < latents.count; begin += 24) {
        const int end = std::min(begin + 24, latents.count);
        Frames part;
        REQUIRE(backend->RunDecoder(latents, begin, end, &part));
        REQUIRE(part.channels == whole.channels);
        REQUIRE(part.count == (end - begin) * per_frame);
        for (int c = 0; c < part.channels; ++c) {
          std::copy_n(part.data.begin() + ptrdiff_t(c) * part.count, part.count,
                      chunked.begin() + ptrdiff_t(c) * whole.count + begin * per_frame);
        }
      }
      CHECK(Snr(chunked.data(), whole.data.data(), whole.data.size()) > 100);
    }
  }
}

TEST_CASE("the overlap of the skeletons is exactly what their decoder sees") {
  for (const ModelInfo& model : kModels) {
    if (model.name.substr(0, 3) != "wv_") continue;
    CAPTURE(model.name);
    auto backend = Loaded("ncnn", std::string(model.name));
    // Decodes frame 50 with a loud frame at the given distance: it has to be loud, because the untrained weights at the
    // far end of every layer add up to very little. `alone` asks for frame 50 only.
    const auto decode = [&](int distance, bool alone) {
      Frames latents{192, 100, std::vector<float>(192 * 100)};
      for (int c = 0; c < 192; ++c) latents.data[c * 100 + 50 - distance] = float(1e9 * std::sin(c + 1.0));
      Frames out;
      REQUIRE(backend->RunDecoder(latents, alone ? 50 : 0, alone ? 51 : 100, &out));
      return alone ? out : Slice(out, 50, 51);
    };
    const Frames silence = decode(50, false);
    CHECK(FramesSnr(decode(model.overlap, false), silence) < 60);  // the last frame that has an effect
    CHECK(FramesSnr(decode(model.overlap, true), decode(model.overlap, false)) > 100);
    CHECK(FramesSnr(decode(model.overlap + 1, false), silence) > 100);
  }
}

TEST_CASE("wvbench prints one JSON line with every field") {
  for (const std::string backend : {"ort", "ncnn"}) {
    const Result result = Wvbench(backend, "wv_s", "speed", 3);
    const std::string& json = result.out;
    CAPTURE(json);
    REQUIRE(result.status == 0);
    CHECK(json.front() == '{');
    CHECK(json.find('\n') == json.size() - 1);

    size_t position = 0;
    for (const char* key : {"backend", "model", "threads", "abi", "mode", "ok", "error", "load_ms", "acoustic_ms",
                            "first_audio_ms", "total_ms", "audio_ms", "rtf", "rtf_first", "rtf_last", "peak_rss_mb",
                            "cancel_p50_ms", "cancel_p95_ms", "cancel_max_ms", "runs"}) {
      CAPTURE(key);
      const size_t found = json.find("\"" + std::string(key) + "\":");
      REQUIRE(found != std::string::npos);
      CHECK(found >= position);
      position = found;
    }
    CHECK(Field(json, "backend") == "\"" + backend + "\"");
    CHECK(Field(json, "model") == "\"wv_s\"");
    CHECK(Field(json, "mode") == "\"speed\"");
    CHECK(Field(json, "threads") == "1");
    CHECK(Field(json, "ok") == "true");
    CHECK(Field(json, "error") == "null");
    CHECK(Field(json, "runs") == "2");  // the first of the three is the warm-up
    CHECK(Number(json, "audio_ms") == doctest::Approx(690 * 256 / 24.0));
    CHECK(Number(json, "load_ms") > 0);
    CHECK(Number(json, "acoustic_ms") > 0);
    CHECK(Number(json, "first_audio_ms") > Number(json, "acoustic_ms"));
    CHECK(Number(json, "total_ms") > Number(json, "first_audio_ms"));
    CHECK(Number(json, "rtf") == doctest::Approx(Number(json, "total_ms") / Number(json, "audio_ms")).epsilon(0.01));
    CHECK(Number(json, "rtf_first") > 0);
    CHECK(Number(json, "rtf_last") > 0);
    CHECK(Number(json, "peak_rss_mb") > 1);
    CHECK(Field(json, "cancel_p95_ms") == "null");  // not measured in this mode
  }
}

TEST_CASE("wvbench runs Piper for about 690 frames") {
  const std::string whole = Wvbench("ort", "piper", "speed", 2).out;
  CAPTURE(whole);
  CHECK(Field(whole, "ok") == "true");
  CHECK(Number(whole, "audio_ms") == doctest::Approx(690 * 256 / 22.05).epsilon(0.03));
  CHECK(Number(whole, "acoustic_ms") > 0);

  const std::string decoder = Wvbench("ncnn", "piper_b", "speed", 2).out;
  CAPTURE(decoder);
  CHECK(Field(decoder, "ok") == "true");
  CHECK(Number(decoder, "audio_ms") == doctest::Approx(690 * 256 / 22.05));
  CHECK(Field(decoder, "acoustic_ms") == "null");  // piper_b is only a decoder
  CHECK(Field(decoder, "first_audio_ms") == "null");
}

TEST_CASE("stress mode counts every round") {
  for (const std::string backend : {"ort", "ncnn"}) {
    const std::string json = Wvbench(backend, "wv_s", "stress", 3).out;
    CAPTURE(json);
    CHECK(Field(json, "ok") == "true");
    CHECK(Field(json, "runs") == "3");
  }
}

TEST_CASE("NaN and silence are an invalid output, not a fast result") {
  for (const float weight : {std::numeric_limits<float>::quiet_NaN(), 0.0f}) {
    for (const std::string mode : {"speed", "stress", "cancel"}) {
      CAPTURE(weight);
      CAPTURE(mode);
      TempDir dir;
      WriteModelWithDecoderWeight(dir.path, weight);
      const Result result = Wvbench("ncnn", "wv_s", mode, 2, dir.path.string());
      CAPTURE(result.out);
      CHECK(result.status == 1);
      CHECK(Field(result.out, "ok") == "false");
      CHECK(Field(result.out, "error") == "\"invalid_output\"");
      CHECK(Field(result.out, "rtf") == "null");
      CHECK(Field(result.out, "cancel_p95_ms") == "null");
      CHECK(Field(result.out, "runs") == "0");
    }
  }

  // The same model with an ordinary weight is fine, so the two above fail for the right reason.
  TempDir dir;
  WriteModelWithDecoderWeight(dir.path, 0.01f);
  const Result control = Wvbench("ncnn", "wv_s", "speed", 2, dir.path.string());
  CAPTURE(control.out);
  CHECK(control.status == 0);
  CHECK(Field(control.out, "ok") == "true");
}

TEST_CASE("a model that cannot be loaded still gives a JSON line") {
  for (const auto& [backend, mode] : std::vector<std::pair<std::string, std::string>>{
           {"ort", "speed"}, {"ncnn", "speed"}, {"ort", "cancel"}, {"ncnn", "cancel"}}) {
    const Result result = Wvbench(backend, "wv_s", mode, 2, "/no/such \"dir\"");
    CAPTURE(result.out);
    CHECK(result.status == 1);
    CHECK(result.out.find('\n') == result.out.size() - 1);
    CHECK(Field(result.out, "ok") == "false");
    CHECK(Field(result.out, "error").find("/no/such \\\"dir\\\"") != std::string::npos);
    CHECK(Field(result.out, "load_ms") == "null");
  }
}

TEST_CASE("cancel mode measures how long a run needs to stop") {
  for (const auto& [backend, model] : std::vector<std::pair<std::string, std::string>>{
           {"ort", "wv_s"}, {"ncnn", "wv_s"}, {"ncnn", "piper_b"}}) {
    const Result result = Wvbench(backend, model, "cancel", 10);
    const std::string& json = result.out;
    CAPTURE(json);
    REQUIRE(result.status == 0);
    CHECK(json.find('\n') == json.size() - 1);
    CHECK(Field(json, "mode") == "\"cancel\"");
    CHECK(Field(json, "ok") == "true");
    CHECK(Field(json, "error") == "null");
    CHECK(Field(json, "runs") == "10");
    CHECK(Number(json, "cancel_p50_ms") > 0);
    CHECK(Number(json, "cancel_p95_ms") >= Number(json, "cancel_p50_ms"));
    CHECK(Number(json, "cancel_max_ms") >= Number(json, "cancel_p95_ms"));
    CHECK(Number(json, "peak_rss_mb") > 1);
    // Runs that are cut off say nothing about speed.
    for (const char* key : {"load_ms", "acoustic_ms", "first_audio_ms", "total_ms", "audio_ms", "rtf", "rtf_first",
                            "rtf_last"}) {
      CAPTURE(key);
      CHECK(Field(json, key) == "null");
    }
  }
}

TEST_CASE("cancel mode works with a single trial") {
  const std::string json = Wvbench("ncnn", "wv_s", "cancel", 1).out;
  CAPTURE(json);
  CHECK(Field(json, "ok") == "true");
  CHECK(Field(json, "runs") == "1");
  CHECK(Number(json, "cancel_p50_ms") == Number(json, "cancel_max_ms"));
  CHECK(Number(json, "cancel_p95_ms") == Number(json, "cancel_max_ms"));
}

TEST_CASE("wrong arguments give a usage error and no JSON") {
  const std::string dir = " --dir '" + kModelDir + "'";
  for (const std::string& arguments : std::vector<std::string>{
           "",
           "--backend nope --model wv_s --threads 1 --mode speed --repeat 2" + dir,
           "--backend ort --model nope --threads 1 --mode speed --repeat 2" + dir,
           "--backend ort --model wv_s --threads 0 --mode speed --repeat 2" + dir,
           "--backend ort --model wv_s --threads 1x --mode speed --repeat 2" + dir,
           "--backend ort --model wv_s --threads 1 --mode fast --repeat 2" + dir,
           "--backend ort --model wv_s --threads 1 --mode speed --repeat 1" + dir,  // nothing left after the warm-up
           "--backend ort --model wv_s --threads 1 --mode speed --repeat 2 --dir",
           "--backend ort --model wv_s --threads 1 --mode speed --repeat 2 --bogus 1" + dir,
       }) {
    CAPTURE(arguments);
    const Result result = Wvbench(arguments);
    CHECK(result.status == 2);
    CHECK(result.out.empty());
  }
}
