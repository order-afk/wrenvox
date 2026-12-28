// Prints what the temporary Piper voice gets for each line of the standard input. One line in, one line out: the ids
// with a space between them, and " | " between two clauses.
#include <iostream>
#include <memory>
#include <optional>
#include <string>
#include <string_view>

#include "piper_text.h"
#include "wrenvox/frontend.h"

int main(int argc, char** argv) {
  std::string data_dir, voice_dir;
  bool ids = false, valid = true;
  for (int i = 1; i < argc; ++i) {
    const std::string_view argument = argv[i];
    if (argument == "--data" && i + 1 < argc) {
      data_dir = argv[++i];
    } else if (argument == "--voice" && i + 1 < argc) {
      voice_dir = argv[++i];
    } else if (argument == "--ids") {
      ids = true;
    } else {
      valid = false;
    }
  }
  if (!valid || !ids || data_dir.empty() || voice_dir.empty()) {
    std::cerr << "usage: wvsay --data DIR --voice DIR --ids\n";
    return 2;
  }

  std::string error;
  const std::unique_ptr<wrenvox::Frontend> frontend = wrenvox::Frontend::Load(data_dir, &error);
  const std::optional<wrenvox::PiperTables> tables =
      frontend ? wrenvox::PiperTables::Load(voice_dir, &error) : std::nullopt;
  if (!tables) {
    std::cerr << "wvsay: " << error << "\n";
    return 1;
  }
  for (std::string line; std::getline(std::cin, line);) {
    if (!line.empty() && line.back() == '\r') line.pop_back();
    const char* before_clause = "";
    for (const wrenvox::Clause& clause : wrenvox::PiperClauses(frontend->Process(line), *tables)) {
      const char* before_id = before_clause;
      for (const int64_t id : clause.ids) {
        std::cout << before_id << id;
        before_id = " ";
      }
      before_clause = " | ";
    }
    std::cout << '\n';
  }
  if (!std::cout.flush()) {
    std::cerr << "wvsay: cannot write the output\n";
    return 1;
  }
  return 0;
}
