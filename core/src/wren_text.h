// From words to the ids of our own voice. The reference is training/wrenvox_train/symbols.py, which prepares the
// training data; training/tests/test_core_parity.py compares the two.
#pragma once

#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <vector>

#include "voice.h"
#include "wrenvox/frontend.h"

namespace wrenvox {

// voice.tsv of the folder that wrenvox_train.export writes.
struct WrenTables {
  int sample_rate = 0;
  int hop = 0;      // audio samples per frame
  int n_fft = 0;    // samples in the window of a frame
  int overlap = 0;  // frames that the decoder needs on each side of the ones it is asked for
  std::vector<int> chunks;
  std::map<std::string, int64_t> ids;  // exactly the symbols that the frontend and WrenClauses can give

  // If the file is missing or has a bad line, or something is missing in it, returns nullopt, and *error names the file
  // and the line, key or symbol. A voice with other symbols than this code would speak nonsense, so it does not load.
  static std::optional<WrenTables> Load(const std::string& voice_dir, std::string* error);
};

// The words as clauses that the voice speaks one by one. A clause ends behind each mark, or before it gets more than
// 120 phones, because memory grows with its length. The first clause ends before it gets more than 31, so that the
// first audio comes soon; only a single word can be longer.
std::vector<Clause> WrenClauses(const std::vector<Word>& words, const WrenTables& tables);

}  // namespace wrenvox
