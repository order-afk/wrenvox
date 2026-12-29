#include "wren_text.h"

#include <algorithm>
#include <iterator>
#include <set>
#include <string_view>
#include <utility>

#include "normalizer.h"
#include "voice_table.h"

namespace wrenvox {

namespace {

constexpr size_t kMaxPhones = 120;  // in one clause
// In the first clause of a text, because nothing is heard before all of it went through the acoustic part. Not 30: two
// of the sentences of T8Test have 31, and would lose only their last word.
constexpr size_t kMaxFirstPhones = 31;

constexpr std::string_view kKeys[] = {"type", "sample_rate", "hop", "n_fft", "overlap", "chunks", "trained_steps"};

// The symbols of symbols.py. A vowel has four of them: plain, stressed, long and both.
constexpr std::string_view kSpecial[] = {"_", "^", "$", " ", ",", ".", "?", "!"};  // _ is the pad
constexpr std::string_view kVowels[] = {"a", "e", "ɯ", "i", "o", "ø", "u", "y"};
constexpr std::string_view kConsonants[] = {"b", "dʒ", "tʃ", "d", "f", "ɡ", "ɟ", "h", "ʒ", "k", "c", "ɫ",
                                            "l", "m",  "n",  "p", "ɾ", "s", "ʃ", "t", "v", "j", "z"};

std::string PhoneSymbol(std::string_view symbol, bool stressed, bool is_long) {
  return (stressed ? "ˈ" : "") + std::string(symbol) + (is_long ? "ː" : "");
}

const std::set<std::string>& Symbols() {
  static const std::set<std::string> symbols = [] {
    std::set<std::string> all(std::begin(kSpecial), std::end(kSpecial));
    all.insert(std::begin(kConsonants), std::end(kConsonants));
    for (const std::string_view vowel : kVowels) {
      for (const bool stressed : {false, true}) {
        for (const bool is_long : {false, true}) all.insert(PhoneSymbol(vowel, stressed, is_long));
      }
    }
    return all;
  }();
  return symbols;
}

// Returns false for a bad value.
bool SetValue(const std::string& key, const std::string& value, WrenTables* tables) {
  int trained_steps = 0;  // only for the measurements
  if (key == "type") return value == "wren1";
  if (key == "sample_rate") return Parse(value, 1, &tables->sample_rate);
  if (key == "hop") return Parse(value, 1, &tables->hop);
  if (key == "n_fft") return Parse(value, 1, &tables->n_fft);
  if (key == "overlap") return Parse(value, 0, &tables->overlap);
  if (key == "trained_steps") return Parse(value, 0, &trained_steps);
  for (const std::string& part : Split(value, ' ')) {  // chunks
    if (!Parse(part, 1, &tables->chunks.emplace_back())) return false;
  }
  return true;
}

// Returns what is wrong with the row, or an empty text.
std::string AddSymbol(const std::vector<std::string>& row, WrenTables* tables) {
  int64_t id = 0;
  if (row.size() != 3 || !Parse(row[2], int64_t(0), &id)) return "expected id, a symbol and its number";
  const std::string& symbol = row[1];
  if (Symbols().count(symbol) == 0) return "unknown symbol " + Quoted(symbol);
  // The model has one number for each symbol, and others would be an error only when it speaks.
  const size_t last = Symbols().size() - 1;
  if (size_t(id) > last) return "the number of " + Quoted(symbol) + " is not from 0 to " + std::to_string(last);
  if (tables->ids.count(symbol) != 0) return Quoted(symbol) + " is listed twice";
  for (const auto& [other, number] : tables->ids) {
    if (number == id) return Quoted(symbol) + " has the same number as " + Quoted(other);
  }
  tables->ids.emplace(symbol, id);
  return "";
}

}  // namespace

std::optional<WrenTables> WrenTables::Load(const std::string& voice_dir, std::string* error) {
  const std::string path = voice_dir + "/voice.tsv";
  WrenTables tables;
  std::set<std::string> seen;
  const auto add_row = [&](const std::vector<std::string>& row) -> std::string {
    if (row[0] == "id") return AddSymbol(row, &tables);
    if (std::find(std::begin(kKeys), std::end(kKeys), row[0]) == std::end(kKeys)) {
      return "unknown key " + Quoted(row[0]);
    }
    if (!seen.insert(row[0]).second) return row[0] + " is listed twice";
    return row.size() == 2 && SetValue(row[0], row[1], &tables) ? "" : "bad value of " + row[0];
  };
  if (!ReadRows(path, add_row, error)) return std::nullopt;
  for (const std::string_view key : kKeys) {
    if (seen.count(std::string(key)) == 0) {
      *error = path + ": " + std::string(key) + " is missing";
      return std::nullopt;
    }
  }
  for (const std::string& symbol : Symbols()) {
    if (tables.ids.count(symbol) == 0) {
      *error = path + ": the symbol " + Quoted(symbol) + " is missing";
      return std::nullopt;
    }
  }
  // Otherwise Istft would divide by zero, or its frames would not add up to the signal.
  if (tables.n_fft % (2 * int64_t(tables.hop)) != 0) {
    *error = path + ": n_fft is not an even multiple of hop";
    return std::nullopt;
  }
  return tables;
}

std::vector<Clause> WrenClauses(const std::vector<Word>& words, const WrenTables& tables) {
  std::vector<Clause> clauses;
  std::vector<int64_t> clause;  // the one that is not finished yet: its phones and the spaces between its words
  size_t count = 0;             // its phones
  const auto finish = [&](std::string_view mark, int pause_ms) {
    clause.insert(clause.begin(), tables.ids.at("^"));
    clause.push_back(tables.ids.at(std::string(mark)));
    clause.push_back(tables.ids.at("$"));
    clauses.push_back({std::move(clause), pause_ms});
    clause.clear();
    count = 0;
  };
  const auto cut = [&] { finish(",", 0); };  // the comma is only for the voice, so there is no pause

  for (const Word& word : words) {
    std::vector<int64_t> phones;
    for (const Phone& phone : word.phones) {
      phones.push_back(tables.ids.at(PhoneSymbol(phone.symbol, phone.stressed, phone.is_long)));
    }
    if (count > 0 && count + phones.size() > (clauses.empty() ? kMaxFirstPhones : kMaxPhones)) cut();
    // A word that is too long for any clause is cut into several.
    auto rest = phones.begin();
    for (; phones.end() - rest > std::ptrdiff_t(kMaxPhones); rest += kMaxPhones) {
      clause.assign(rest, rest + kMaxPhones);
      cut();
    }
    // A word without phones is left out. Its mark moves to the word before it if that one has none.
    if (rest != phones.end()) {
      if (count > 0) clause.push_back(tables.ids.at(" "));
      clause.insert(clause.end(), rest, phones.end());
      count += size_t(phones.end() - rest);
    }
    if (count > 0 && word.after != Boundary::None) finish(Mark(word.after), word.after == Boundary::Comma ? 100 : 200);
  }
  if (count > 0) finish(".", 200);
  return clauses;
}

}  // namespace wrenvox
