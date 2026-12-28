// From words to the ids of the temporary Piper voice, tr_TR-fahrettin-medium. The reference is tools/piper_listen.py,
// with which the project owner approved the voice by ear; tools/test_piper_parity.py compares the two.
// This file and piper_text.cpp are deleted together with the voice.
#pragma once

#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <vector>

#include "voice.h"
#include "wrenvox/frontend.h"

namespace wrenvox {

// voice.tsv and piper_map.tsv of the folder that tools/prepare_piper_voice.py writes.
struct PiperTables {
  int sample_rate = 0;
  int hop = 0;      // audio samples per frame
  int overlap = 0;  // frames that the decoder needs on each side of the ones it is asked for
  std::vector<int> chunks;
  float noise_scale = 0, length_scale = 0, noise_w = 0;
  std::map<std::string, int64_t> ids;                       // symbols of the voice
  std::map<std::string, std::vector<std::string>> symbols;  // for each of our symbols, those of the voice

  // Every symbol that PiperClauses needs is there afterwards. If a file is missing or has a bad line, or something is
  // missing in it, returns nullopt, and *error names the file and the line, key or symbol.
  static std::optional<PiperTables> Load(const std::string& voice_dir, std::string* error);
};

// The words as clauses that the voice speaks one by one. A clause ends behind each mark, or before it gets more than
// 120 phones: memory grows with its length, and the voice was measured with 110.
std::vector<Clause> PiperClauses(const std::vector<Word>& words, const PiperTables& tables);

}  // namespace wrenvox
