// Turns tokens into the words that are spoken.
#pragma once

#include <map>
#include <optional>
#include <set>
#include <string>
#include <vector>

#include "tokenizer.h"
#include "wrenvox/frontend.h"

namespace wrenvox {

struct Unit {
  std::string spoken;
  bool front_suffix = false;  // passed to AttachHarmonized
  std::string subunit;        // "kuruş" for TL, empty for most units
};

// The tables of frontend/data. The comments at the top of each file explain it.
struct Data {
  std::map<std::string, Unit> units;  // by symbol
  std::set<std::string> not_ordinal_after;
  std::set<std::string> half_before;
  std::vector<std::string> months;
  std::set<std::string> scale_words;
  std::vector<std::u32string> suffixes;
};

// Reads the tables from `dir`. If a file is missing or has a bad line, returns nothing and `error` names the file.
std::optional<Data> LoadData(const std::string& dir, std::string* error);

// One spoken word.
struct Spoken {
  std::string text;
  int begin;  // range in the original text, in UTF-16 units, of the token that the word comes from
  int end;
  Boundary after;
};

// Reads numbers, dates, times, percentages, amounts and units. Everything else passes through:
//   - Words stay as they are, addresses too. A suffix that the tokenizer split off is joined again.
//   - Symbols that no rule reads stay as words of their own, so nothing is lost silently.
//   - Punctuation becomes the boundary of the word before it. Quotes and brackets are dropped.
// The words are in spoken order, which is not always the order of the text: "%20" is "yüzde yirmi".
std::vector<Spoken> NormalizeTokens(const std::vector<Token>& tokens, const Data& data);

// The words with one space between them and , . ? ! at the boundaries. Normalizing the result changes nothing.
std::string Join(const std::vector<Spoken>& words);

}  // namespace wrenvox
