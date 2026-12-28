// Speaks a text with the temporary Piper voice into a WAV file:
//   wvsay --data DIR --voice DIR --out FILE.wav [--rate R] [--threads N] "text"
// With --ids instead of --out, it prints what the voice gets for each line of the standard input. One line in, one line
// out: the ids with a space between them, and " | " between two clauses.
//   wvsay --data DIR --voice DIR --ids
#include <cstdint>
#include <fstream>
#include <iostream>
#include <memory>
#include <optional>
#include <sstream>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "piper_text.h"
#include "wrenvox/engine.h"
#include "wrenvox/frontend.h"

namespace {

struct Arguments {
  std::string data_dir, voice_dir, out;
  bool ids = false;
  std::optional<float> rate;
  std::optional<int> threads;
  std::optional<std::string> text;
};

template <typename Number>
bool Parse(const std::string& text, std::optional<Number>* out) {
  std::istringstream in(text);
  return in >> out->emplace() && in.eof();
}

// Returns false if the arguments are wrong.
bool Read(const std::vector<std::string>& given, Arguments* arguments) {
  for (size_t i = 0; i < given.size(); ++i) {
    const std::string& name = given[i];
    const bool has_value = i + 1 < given.size();
    if (name == "--ids") {
      arguments->ids = true;
    } else if (name == "--data" && has_value) {
      arguments->data_dir = given[++i];
    } else if (name == "--voice" && has_value) {
      arguments->voice_dir = given[++i];
    } else if (name == "--out" && has_value) {
      arguments->out = given[++i];
    } else if (name == "--rate" && has_value) {
      if (!Parse(given[++i], &arguments->rate)) return false;
    } else if (name == "--threads" && has_value) {
      if (!Parse(given[++i], &arguments->threads) || *arguments->threads < 1) return false;
    } else if (name.rfind("--", 0) != 0 && !arguments->text) {
      arguments->text = name;  // it can start with a minus: "-5°C"
    } else {
      return false;
    }
  }
  if (arguments->data_dir.empty() || arguments->voice_dir.empty()) return false;
  if (arguments->ids) return arguments->out.empty() && !arguments->rate && !arguments->threads && !arguments->text;
  return !arguments->out.empty() && arguments->text;
}

// The functions below return what went wrong, or an empty text.

std::string PrintIds(const wrenvox::Frontend& frontend, const std::string& voice_dir) {
  std::string error;
  const std::optional<wrenvox::PiperTables> tables = wrenvox::PiperTables::Load(voice_dir, &error);
  if (!tables) return error;
  for (std::string line; std::getline(std::cin, line);) {
    if (!line.empty() && line.back() == '\r') line.pop_back();
    const char* before_clause = "";
    for (const wrenvox::Clause& clause : wrenvox::PiperClauses(frontend.Process(line), *tables)) {
      const char* before_id = before_clause;
      for (const int64_t id : clause.ids) {
        std::cout << before_id << id;
        before_id = " ";
      }
      before_clause = " | ";
    }
    std::cout << '\n';
  }
  return std::cout.flush() ? "" : "cannot write the output";
}

// 16-bit mono PCM.
std::string WriteWav(const std::string& path, const std::vector<int16_t>& audio, int sample_rate) {
  std::string bytes;
  const auto add = [&bytes](uint32_t value, int size) {  // the lowest byte first
    for (int i = 0; i < size; ++i) bytes += char(value >> (8 * i) & 0xff);
  };
  const uint32_t data_size = uint32_t(audio.size() * 2);
  bytes += "RIFF";
  add(36 + data_size, 4);
  bytes += "WAVEfmt ";
  add(16, 4);                         // size of this part
  add(1, 2);                          // PCM
  add(1, 2);                          // channels
  add(uint32_t(sample_rate), 4);
  add(uint32_t(sample_rate) * 2, 4);  // bytes per second
  add(2, 2);                          // bytes per sample
  add(16, 2);                         // bits per sample
  bytes += "data";
  add(data_size, 4);
  for (const int16_t sample : audio) add(uint16_t(sample), 2);

  std::ofstream file(path, std::ios::binary);
  file.write(bytes.data(), std::streamsize(bytes.size()));
  return file.flush() ? "" : "cannot write " + path;
}

std::string Say(std::unique_ptr<wrenvox::Frontend> frontend, const Arguments& arguments) {
  struct Recorder : wrenvox::AudioSink {
    bool Write(const int16_t* samples, int count) override {
      audio.insert(audio.end(), samples, samples + count);
      return true;
    }
    std::vector<int16_t> audio;
  };

  std::string error;
  const std::unique_ptr<wrenvox::Engine> engine =
      wrenvox::Engine::Load(arguments.voice_dir, std::move(frontend), arguments.threads.value_or(1), &error);
  if (!engine) return error;
  wrenvox::SpeakOptions options;
  options.rate = arguments.rate.value_or(1);
  Recorder sink;
  if (engine->Speak(*arguments.text, options, &sink, &error) != wrenvox::SpeakResult::kDone) return error;
  if (sink.audio.empty()) return "no word to speak in \"" + *arguments.text + "\"";
  return WriteWav(arguments.out, sink.audio, engine->sample_rate());
}

}  // namespace

int main(int argc, char** argv) {
  Arguments arguments;
  if (!Read({argv + 1, argv + argc}, &arguments)) {
    std::cerr << "usage: wvsay --data DIR --voice DIR --out FILE.wav [--rate R] [--threads N] \"text\"\n"
                 "       wvsay --data DIR --voice DIR --ids\n";
    return 2;
  }
  std::string error;
  std::unique_ptr<wrenvox::Frontend> frontend = wrenvox::Frontend::Load(arguments.data_dir, &error);
  if (frontend) {
    error = arguments.ids ? PrintIds(*frontend, arguments.voice_dir) : Say(std::move(frontend), arguments);
  }
  if (!error.empty()) {
    std::cerr << "wvsay: " << error << "\n";
    return 1;
  }
  return 0;
}
