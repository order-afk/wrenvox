// wvbench: measures one model and prints the result as one JSON line.
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <future>
#include <limits>
#include <optional>
#include <random>
#include <stdexcept>
#include <thread>

#include "backend.h"
#include "istft.h"  // from core/src

using wrenvox::Istft;

namespace {

constexpr char kUsage[] =
    "usage: wvbench --backend ort --model wv_s|wv_m|wv_l|piper|piper_b --threads N\n"
    "               --mode speed|stress|cancel --repeat N --dir PATH\n"
    "  speed   loads once and synthesizes N times. The first time is a warm-up and is not counted.\n"
    "  stress  loads and synthesizes N times.\n"
    "  cancel  loads once and cancels N syntheses, at moments spread evenly over 5% to 90% of a full one. Prints how\n"
    "          long it took from each cancellation until the synthesis had ended.\n"
    "Exit code: 0 for ok:true, 1 for ok:false, 2 for wrong arguments.\n";

constexpr int kPhones = 110;
constexpr int kFrames = 690;  // 7.4 seconds at 24000 Hz, 8.0 at 22050 Hz
constexpr int kChunk = 24;
constexpr int kFft = 1024;
constexpr int kHop = 256;
constexpr double kSilence = 1e-6;  // RMS

constexpr double kNotMeasured = std::numeric_limits<double>::quiet_NaN();

#if defined(__aarch64__)
constexpr char kAbi[] = "arm64-v8a";
#elif defined(__arm__)
constexpr char kAbi[] = "armeabi-v7a";
#elif defined(__x86_64__)
constexpr char kAbi[] = "x86_64";
#else
constexpr char kAbi[] = "x86";
#endif

struct Arguments {
  std::string backend, model, mode, dir;
  int threads = 0, repeat = 0;
};

struct Run {
  double load_ms, acoustic_ms, first_audio_ms, total_ms, audio_ms;
  double Rtf() const { return total_ms / audio_ms; }
};

struct Results {
  std::vector<Run> runs;
  std::vector<double> cancel_ms;
};

bool ParseCount(const std::string& text, int* out) {
  char* end = nullptr;
  const long value = std::strtol(text.c_str(), &end, 10);
  if (text.empty() || *end != '\0' || value < 1 || value > 1000000) return false;
  *out = int(value);
  return true;
}

bool Parse(int argc, char** argv, Arguments* out) {
  for (int i = 1; i < argc; i += 2) {
    if (i + 1 == argc) return false;
    const std::string key = argv[i], value = argv[i + 1];
    if (key == "--backend") out->backend = value;
    else if (key == "--model") out->model = value;
    else if (key == "--mode") out->mode = value;
    else if (key == "--dir") out->dir = value;
    else if (key == "--threads") { if (!ParseCount(value, &out->threads)) return false; }
    else if (key == "--repeat") { if (!ParseCount(value, &out->repeat)) return false; }
    else return false;
  }
  if (!MakeBackend(out->backend) || !FindModel(out->model) || out->dir.empty() || out->threads < 1) return false;
  if (out->mode == "speed") return out->repeat >= 2;  // one is the warm-up
  return (out->mode == "stress" || out->mode == "cancel") && out->repeat >= 1;
}

// "iki yüz metre sonra." again and again, in Piper's phone ids. The skeletons know 96 symbols and take them as well.
std::vector<int64_t> PhoneIds(bool piper) {
  constexpr int kSentence[] = {21, 23, 21, 3, 22, 37, 38, 3, 25, 18, 32, 92, 18, 3, 31, 27, 26, 92, 14, 10};
  std::vector<int64_t> ids;
  if (piper) ids = {1, 0};  // start, padding
  for (int i = 0; i < kPhones; ++i) {
    ids.push_back(kSentence[i % std::size(kSentence)]);
    if (piper) ids.push_back(0);  // Piper has padding after every phone
  }
  if (piper) ids.push_back(2);  // end
  return ids;
}

// Input for piper_b, which has no acoustic part to make it.
Frames Noise() {
  std::mt19937 random(0);
  std::normal_distribution<float> normal;
  Frames noise{192, kFrames, std::vector<float>(192 * kFrames)};
  for (float& value : noise.data) value = normal(random);
  return noise;
}

using Clock = std::chrono::steady_clock;
using Ms = std::chrono::duration<double, std::milli>;

double MsSince(Clock::time_point start) { return Ms(Clock::now() - start).count(); }

std::unique_ptr<Backend> Load(const Arguments& arguments, double* load_ms) {
  auto backend = MakeBackend(arguments.backend);
  std::string error;
  const auto start = Clock::now();
  if (!backend->Load(arguments.dir, arguments.model, arguments.threads, &error)) throw std::runtime_error(error);
  *load_ms = MsSince(start);
  return backend;
}

bool IsValid(const std::vector<float>& pcm) {
  double energy = 0;
  for (const float sample : pcm) energy += double(sample) * sample;
  // The comparison is also false for NaN, and one bad sample is enough to make the sum NaN or infinite.
  return std::isfinite(energy) && !pcm.empty() && std::sqrt(energy / double(pcm.size())) >= kSilence;
}

// Nothing if it was cancelled.
std::optional<Run> Synthesize(Backend& backend, const std::string& model, double load_ms) {
  const bool decoder_only = model == "piper_b";
  const std::vector<int64_t> ids = PhoneIds(model == "piper");
  Frames latents;
  if (decoder_only) latents = Noise();
  Run run{load_ms, kNotMeasured, kNotMeasured, 0, 0};
  std::vector<float> pcm;

  const auto start = Clock::now();
  if (!decoder_only) {
    if (!backend.RunAcoustic(ids, kFrames, &latents)) return std::nullopt;
    run.acoustic_ms = MsSince(start);
  }
  Istft istft(kFft, kHop);
  bool spectrum = false;
  for (int begin = 0; begin < latents.count; begin += kChunk) {
    Frames chunk;
    if (!backend.RunDecoder(latents, begin, std::min(begin + kChunk, latents.count), &chunk)) return std::nullopt;
    spectrum = chunk.channels > 1;
    if (spectrum) {
      istft.Push(chunk, &pcm);
    } else {
      pcm.insert(pcm.end(), chunk.data.begin(), chunk.data.end());
    }
    if (begin == 0 && !decoder_only) run.first_audio_ms = MsSince(start);
  }
  if (spectrum) istft.Flush(&pcm);
  run.total_ms = MsSince(start);

  if (!IsValid(pcm)) throw std::runtime_error("invalid_output");
  run.audio_ms = 1000.0 * double(pcm.size()) / FindModel(model)->sample_rate;
  return run;
}

// Both Measure functions fill *results as they go, so that the number of completed rounds is known after an error.
void MeasureCancel(const Arguments& arguments, Results* results) {
  constexpr double kFirst = 0.05, kLast = 0.90;  // of the full duration
  double load_ms = 0;
  const auto backend = Load(arguments, &load_ms);
  Synthesize(*backend, arguments.model, load_ms);  // warm-up
  double full_ms = Synthesize(*backend, arguments.model, load_ms)->total_ms;

  int too_late = 0;
  for (int i = 0; i < arguments.repeat;) {
    const double moment = kFirst + (kLast - kFirst) * i / std::max(arguments.repeat - 1, 1);
    const auto start = Clock::now();
    // If Synthesize throws, the destructor of the future waits for the thread.
    auto canceller = std::async(std::launch::async, [&backend, at = start + Ms(moment * full_ms)] {
      std::this_thread::sleep_until(at);
      const auto now = Clock::now();
      backend->Cancel();
      return now;
    });
    const std::optional<Run> completed = Synthesize(*backend, arguments.model, load_ms);
    const auto end = Clock::now();
    const auto cancelled_at = canceller.get();
    backend->ResetCancel();
    if (!completed) {
      results->cancel_ms.push_back(Ms(end - cancelled_at).count());
      ++i;
      continue;
    }
    // It ended before the cancellation, so it is no measurement. It shows that a full run is shorter than assumed.
    if (++too_late > arguments.repeat) throw std::runtime_error("the runs end before they are cancelled");
    full_ms = std::min(full_ms, completed->total_ms);
  }
}

void Measure(const Arguments& arguments, Results* results) {
  double load_ms = 0;
  std::unique_ptr<Backend> backend;
  for (int i = 0; i < arguments.repeat; ++i) {
    if (!backend || arguments.mode == "stress") {
      backend.reset();  // first, so that two models are never in memory at once
      backend = Load(arguments, &load_ms);
    }
    const Run run = Synthesize(*backend, arguments.model, load_ms).value();
    if (arguments.mode == "stress" || i > 0) results->runs.push_back(run);
  }
}

double Median(std::vector<double> values) {
  std::sort(values.begin(), values.end());
  return (values[(values.size() - 1) / 2] + values[values.size() / 2]) / 2;
}

template <typename Value>
double Median(const std::vector<Run>& runs, Value value) {
  std::vector<double> values;
  for (const Run& run : runs) values.push_back(value(run));
  return Median(std::move(values));
}

// The smallest value that at least 95% of the values do not exceed.
double Percentile95(std::vector<double> values) {
  std::sort(values.begin(), values.end());
  return values[(values.size() * 95 + 99) / 100 - 1];
}

double PeakRssMb() {
  std::ifstream status("/proc/self/status");
  for (std::string line; std::getline(status, line);) {
    if (line.rfind("VmHWM:", 0) == 0) return std::strtod(line.c_str() + 6, nullptr) / 1024;
  }
  return kNotMeasured;
}

std::string Quoted(const std::string& text) {
  std::string out = "\"";
  for (const char c : text) {
    if (c == '"' || c == '\\') out += '\\';
    out += static_cast<unsigned char>(c) < 0x20 ? ' ' : c;
  }
  return out + "\"";
}

std::string Number(double value) {
  if (!std::isfinite(value)) return "null";
  char text[32];
  std::snprintf(text, sizeof text, "%.4f", value);
  return text;
}

void Print(const Arguments& arguments, const std::string& error, const Results& results) {
  const std::vector<Run>& runs = results.runs;
  const std::vector<double>& cancel_ms = results.cancel_ms;
  // After an error there are no numbers, so that nobody takes a broken run for a fast one.
  const bool ok = error.empty();
  const bool speed = ok && !runs.empty(), cancel = ok && !cancel_ms.empty();
  const auto median = [&](double Run::*field) {
    return Number(speed ? Median(runs, [&](const Run& run) { return run.*field; }) : kNotMeasured);
  };
  std::string json = "{\"backend\":" + Quoted(arguments.backend);
  const auto add = [&](const char* key, const std::string& value) { json += ",\"" + std::string(key) + "\":" + value; };
  add("model", Quoted(arguments.model));
  add("threads", std::to_string(arguments.threads));
  add("abi", Quoted(kAbi));
  add("mode", Quoted(arguments.mode));
  add("ok", ok ? "true" : "false");
  add("error", ok ? "null" : Quoted(error));
  add("load_ms", median(&Run::load_ms));
  add("acoustic_ms", median(&Run::acoustic_ms));
  add("first_audio_ms", median(&Run::first_audio_ms));
  add("total_ms", median(&Run::total_ms));
  add("audio_ms", median(&Run::audio_ms));
  add("rtf", Number(speed ? Median(runs, [](const Run& run) { return run.Rtf(); }) : kNotMeasured));
  add("rtf_first", Number(speed ? runs.front().Rtf() : kNotMeasured));
  add("rtf_last", Number(speed ? runs.back().Rtf() : kNotMeasured));
  add("peak_rss_mb", Number(ok ? PeakRssMb() : kNotMeasured));
  add("cancel_p50_ms", Number(cancel ? Median(cancel_ms) : kNotMeasured));
  add("cancel_p95_ms", Number(cancel ? Percentile95(cancel_ms) : kNotMeasured));
  add("cancel_max_ms", Number(cancel ? *std::max_element(cancel_ms.begin(), cancel_ms.end()) : kNotMeasured));
  add("runs", std::to_string(runs.size() + cancel_ms.size()));  // a mode fills only one of them
  std::printf("%s}\n", json.c_str());
}

}  // namespace

int main(int argc, char** argv) {
  Arguments arguments;
  if (!Parse(argc, argv, &arguments)) {
    std::fputs(kUsage, stderr);
    return 2;
  }
  Results results;
  std::string error;
  try {
    arguments.mode == "cancel" ? MeasureCancel(arguments, &results) : Measure(arguments, &results);
  } catch (const std::exception& e) {
    error = *e.what() ? e.what() : "unknown error";
  }
  Print(arguments, error, results);
  return error.empty() ? 0 : 1;
}
