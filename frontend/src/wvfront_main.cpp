// Prints how each line of the standard input is spoken, or its phones with --ipa. One line in, one line out.
#include <iostream>
#include <memory>
#include <string>
#include <string_view>

#include "wrenvox/frontend.h"

int main(int argc, char** argv) {
  std::string data_dir;
  bool ipa = false, valid = true;
  for (int i = 1; i < argc; ++i) {
    const std::string_view argument = argv[i];
    if (argument == "--data" && i + 1 < argc) {
      data_dir = argv[++i];
    } else if (argument == "--ipa") {
      ipa = true;
    } else {
      valid = false;
    }
  }
  if (!valid || data_dir.empty()) {
    std::cerr << "usage: wvfront --data DIR [--ipa]\n";
    return 2;
  }

  std::string error;
  const std::unique_ptr<wrenvox::Frontend> frontend = wrenvox::Frontend::Load(data_dir, &error);
  if (!frontend) {
    std::cerr << "wvfront: " << error << "\n";
    return 1;
  }
  for (std::string line; std::getline(std::cin, line);) {
    if (!line.empty() && line.back() == '\r') line.pop_back();
    std::cout << (ipa ? wrenvox::ToIpa(frontend->Process(line)) : frontend->Normalize(line)) << '\n';
  }
  if (!std::cout.flush()) {
    std::cerr << "wvfront: cannot write the output\n";
    return 1;
  }
  return 0;
}
