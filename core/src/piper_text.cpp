#include "piper_text.h"

#include <algorithm>
#include <cmath>
#include <fstream>
#include <iterator>
#include <set>
#include <sstream>
#include <string_view>
#include <utility>

#include "normalizer.h"
#include "text.h"

namespace wrenvox {

namespace {

constexpr size_t kMaxPhones = 120;  // in one clause

constexpr std::string_view kKeys[] = {"sample_rate", "hop",          "overlap", "chunks",
                                      "noise_scale", "length_scale", "noise_w"};

// What piper_map.tsv has to map: the phones of the frontend, stress, length and the marks.
constexpr std::string_view kOurSymbols[] = {
    "a", "e", "ɯ", "i", "o", "ø", "u", "y", "b", "dʒ", "tʃ", "d", "f", "ɡ", "ɟ", "h", "ʒ", "k", "c",
    "ɫ", "l", "m", "n", "p", "ɾ", "s", "ʃ", "t", "v",  "j",  "z", "ˈ", "ː", ",", ".", "?", "!"};

// What PiperPhone and PiperIds write without the map.
constexpr std::string_view kVoiceSymbols[] = {"^", "_", "$", " ", "j", "r", "æ", "ɪ", "ø", "ɛ", "ɔ", "ʊ"};

// What the voice has for a short vowel that is the last one of its word or stands before two consonants.
constexpr std::pair<std::string_view, std::string_view> kLax[] = {
    {"i", "ɪ"}, {"y", "ø"}, {"e", "ɛ"}, {"o", "ɔ"}, {"u", "ʊ"}};

// In front of yüz; 100 is only yüz.
constexpr std::string_view kDigits[] = {"iki", "üç", "dört", "beş", "altı", "yedi", "sekiz", "dokuz"};
constexpr std::string_view kQuestionParticles[] = {"mı", "mi", "mu", "mü"};

template <size_t size>
bool Contains(const std::string_view (&list)[size], std::string_view text) {
  return std::find(std::begin(list), std::end(list), text) != std::end(list);
}

// --- The tables ---

std::string Quoted(std::string_view text) { return "\"" + std::string(text) + "\""; }

std::vector<std::string> Split(const std::string& text, char separator) {
  std::vector<std::string> parts;
  size_t begin = 0;
  for (size_t end; (end = text.find(separator, begin)) != std::string::npos; begin = end + 1) {
    parts.push_back(text.substr(begin, end - begin));
  }
  parts.push_back(text.substr(begin));
  return parts;
}

// Calls `add_row` with the columns of each row. It returns what is wrong with the row, or an empty text. Empty lines
// and lines that start with "# " are skipped.
template <typename AddRow>
bool ReadRows(const std::string& path, AddRow add_row, std::string* error) {
  std::ifstream file(path, std::ios::binary);
  if (!file) {
    *error = path + ": cannot read the file";
    return false;
  }
  int number = 0;
  for (std::string line; std::getline(file, line);) {
    ++number;
    if (!line.empty() && line.back() == '\r') line.pop_back();
    if (line.empty() || line.rfind("# ", 0) == 0) continue;
    const std::string problem = add_row(Split(line, '\t'));
    if (!problem.empty()) {
      *error = path + ":" + std::to_string(number) + ": " + problem;
      return false;
    }
  }
  return true;
}

// Returns false if something other than one finite number of at least `min` is in the text.
template <typename Number>
bool Parse(const std::string& text, Number min, Number* out) {
  std::istringstream in(text);
  return in >> *out && in.eof() && *out >= min && std::isfinite(double(*out));
}

// Returns false for a bad value.
bool SetValue(const std::string& key, const std::string& value, PiperTables* tables) {
  if (key == "sample_rate") return Parse(value, 1, &tables->sample_rate);
  if (key == "hop") return Parse(value, 1, &tables->hop);
  if (key == "overlap") return Parse(value, 0, &tables->overlap);
  if (key == "noise_scale") return Parse(value, 0.0f, &tables->noise_scale);
  if (key == "length_scale") return Parse(value, 0.0f, &tables->length_scale) && tables->length_scale > 0;
  if (key == "noise_w") return Parse(value, 0.0f, &tables->noise_w);
  for (const std::string& part : Split(value, ' ')) {  // chunks
    if (!Parse(part, 1, &tables->chunks.emplace_back())) return false;
  }
  return true;
}

bool LoadVoice(const std::string& path, PiperTables* tables, std::string* error) {
  std::set<std::string> seen;
  const auto add_row = [&](const std::vector<std::string>& row) -> std::string {
    if (row[0] == "id") {
      int64_t id = 0;
      if (row.size() != 3 || !Parse(row[2], int64_t(0), &id)) return "expected id, a symbol and its number";
      return tables->ids.emplace(row[1], id).second ? "" : Quoted(row[1]) + " is listed twice";
    }
    if (!Contains(kKeys, row[0])) return "unknown key " + Quoted(row[0]);
    if (row.size() != 2 || !SetValue(row[0], row[1], tables)) return "bad value of " + row[0];
    return seen.insert(row[0]).second ? "" : row[0] + " is listed twice";
  };
  if (!ReadRows(path, add_row, error)) return false;
  for (const std::string_view key : kKeys) {
    if (seen.count(std::string(key)) == 0) {
      *error = path + ": " + std::string(key) + " is missing";
      return false;
    }
  }
  for (const std::string_view symbol : kVoiceSymbols) {
    if (tables->ids.count(std::string(symbol)) == 0) {
      *error = path + ": the symbol " + Quoted(symbol) + " is missing";
      return false;
    }
  }
  return true;
}

// The comments in the file explain its format.
bool LoadMap(const std::string& path, PiperTables* tables, std::string* error) {
  const auto add_row = [&](const std::vector<std::string>& row) -> std::string {
    if (row.size() != 2) return "expected 2 columns, not " + std::to_string(row.size());
    if (row[0].empty()) return "the first column is empty";
    std::vector<std::string> targets;
    if (!row[1].empty()) targets = Split(row[1], ' ');
    for (const std::string& target : targets) {
      if (target.empty()) return "there must be one space between two symbols and none around them";
      if (tables->ids.count(target) == 0) return Quoted(target) + " is not a symbol of voice.tsv";
    }
    return tables->symbols.emplace(row[0], std::move(targets)).second ? "" : row[0] + " is listed twice";
  };
  if (!ReadRows(path, add_row, error)) return false;
  for (const std::string_view symbol : kOurSymbols) {
    if (tables->symbols.count(std::string(symbol)) == 0) {
      *error = path + ": " + std::string(symbol) + " is missing";
      return false;
    }
  }
  return true;
}

// --- From words to the ids of the voice ---

struct PiperWord {
  std::string text;  // in lowercase
  std::vector<Phone> phones;
  Boundary after;
};

using Symbols = std::vector<std::string>;

void RemoveStress(std::vector<Phone>* phones) {
  for (Phone& phone : *phones) phone.stressed = false;
}

// The voice needs some things in another way than our frontend, which keeps its own reading:
//   - "iki yüz" is one word with one stress, and so are the other hundreds.
//   - A word of one vowel has no stress, or it gets too long: the a of "ATM".
//   - A text without a mark at its end gets a period, or its last sound is cut off: "yüzyıl"
// PiperClauses does the rest.
std::vector<PiperWord> PiperWords(const std::vector<Word>& words) {
  std::vector<PiperWord> spoken;
  for (const Word& word : words) {
    PiperWord* before = spoken.empty() || spoken.back().after != Boundary::None ? nullptr : &spoken.back();
    if (word.phones.empty()) {
      // As in ToIpa: it is left out. Its mark moves to the word before it if that one has none.
      if (before) before->after = word.after;
      continue;
    }
    PiperWord next{LowerTr(word.text), word.phones, word.after};
    if (next.phones.size() == 1) RemoveStress(&next.phones);
    if (before && next.text == "yüz" && Contains(kDigits, before->text)) {
      RemoveStress(&next.phones);
      before->text += " yüz";
      before->phones.insert(before->phones.end(), next.phones.begin(), next.phones.end());
      before->after = next.after;
    } else {
      spoken.push_back(std::move(next));
    }
  }
  if (!spoken.empty() && spoken.back().after == Boundary::None) spoken.back().after = Boundary::Period;
  return spoken;
}

// The symbols for phones[i] of a word, without its stress.
//
// Our phones are those of careful Turkish. The voice was trained with the finer symbols of another text frontend, and
// it distorts a sound that it never heard between such neighbors. This changes only what the voice gets, not how the
// frontend reads. It goes away together with the voice.
Symbols PiperPhone(const std::vector<Phone>& phones, size_t i, const PiperTables& tables) {
  const Phone& phone = phones[i];
  const Phone* next = i + 1 < phones.size() ? &phones[i + 1] : nullptr;
  const Phone* after_next = i + 2 < phones.size() ? &phones[i + 2] : nullptr;
  const bool before_vowel = next && next->vowel;
  Symbols symbols = tables.symbols.at(phone.symbol);

  if (!phone.vowel) {
    // kâr, sükûnet: a k with a j behind it
    if (phone.symbol == "c" && before_vowel && (next->symbol == "a" || next->symbol == "u")) {
      symbols.push_back("j");
      return symbols;
    }
    // köprü, kâr: a tap only between two vowels
    if (phone.symbol == "ɾ" && !(before_vowel && i > 0 && phones[i - 1].vowel)) return {"r"};
    return symbols;
  }

  // A long vowel, or sokağı: the first of two different vowels
  if (phone.is_long || (before_vowel && next->symbol != phone.symbol)) {
    const Symbols& length = tables.symbols.at("ː");
    symbols.insert(symbols.end(), length.begin(), length.end());
    return symbols;
  }
  // seksen, gel: an r, l, m or n that does not begin the next syllable
  constexpr std::string_view kOpening[] = {"ɾ", "n", "l", "ɫ", "m"};
  if (phone.symbol == "e" && next && Contains(kOpening, next->symbol) && !(after_next && after_next->vowel)) {
    return {"æ"};
  }
  // yüzyıl, eksi
  const bool last =
      std::none_of(phones.begin() + std::ptrdiff_t(i) + 1, phones.end(), [](const Phone& other) { return other.vowel; });
  const bool before_two_consonants = after_next && !next->vowel && !after_next->vowel;
  if (last || before_two_consonants) {
    for (const auto& [ours, lax] : kLax) {
      if (phone.symbol == ours) return {std::string(lax)};
    }
  }
  return symbols;
}

// A clause as symbols of the voice. Spaces, stress and marks stand in the same places as in ToIpa.
Symbols PiperSymbols(const std::vector<PiperWord>& clause, const PiperTables& tables) {
  Symbols out;
  const auto add = [&out](const Symbols& symbols) { out.insert(out.end(), symbols.begin(), symbols.end()); };
  for (const PiperWord& word : clause) {
    if (!out.empty()) out.push_back(" ");
    for (size_t i = 0; i < word.phones.size(); ++i) {
      if (word.phones[i].stressed) add(tables.symbols.at("ˈ"));
      add(PiperPhone(word.phones, i, tables));
    }
    if (word.after != Boundary::None) add(tables.symbols.at(std::string(Mark(word.after))));
  }
  return out;
}

// The input of the voice for a clause: ^, then each symbol, then $. There is a pad (_) after each one but $.
std::vector<int64_t> PiperIds(const std::vector<PiperWord>& clause, const PiperTables& tables) {
  const int64_t pad = tables.ids.at("_");
  std::vector<int64_t> out{tables.ids.at("^"), pad};
  for (const std::string& symbol : PiperSymbols(clause, tables)) {
    out.push_back(tables.ids.at(symbol));
    out.push_back(pad);
  }
  out.push_back(tables.ids.at("$"));
  return out;
}

}  // namespace

std::optional<PiperTables> PiperTables::Load(const std::string& voice_dir, std::string* error) {
  PiperTables tables;
  if (!LoadVoice(voice_dir + "/voice.tsv", &tables, error)) return std::nullopt;
  if (!LoadMap(voice_dir + "/piper_map.tsv", &tables, error)) return std::nullopt;
  return tables;
}

std::vector<Clause> PiperClauses(const std::vector<Word>& words, const PiperTables& tables) {
  std::vector<Clause> clauses;
  std::vector<PiperWord> clause;  // the one that is not finished yet
  size_t count = 0;               // its phones
  const auto finish = [&](int pause_ms) {
    clauses.push_back({PiperIds(clause, tables), pause_ms});
    clause.clear();
    count = 0;
  };
  // Without a mark, the voice cuts off the last sound. The comma is only for the voice, so there is no pause.
  const auto cut = [&] {
    clause.back().after = Boundary::Comma;
    finish(0);
  };

  for (PiperWord& word : PiperWords(words)) {
    if (!clause.empty() && count + word.phones.size() > kMaxPhones) cut();
    // A word that is too long for any clause is cut into several.
    auto rest = word.phones.begin();
    for (; word.phones.end() - rest > std::ptrdiff_t(kMaxPhones); rest += kMaxPhones) {
      clause.push_back({"", {rest, rest + kMaxPhones}, Boundary::None});
      cut();
    }
    word.phones.erase(word.phones.begin(), rest);

    // The question particle has no stress behind another word: "Geldin mi?"
    if (!clause.empty() && Contains(kQuestionParticles, word.text)) RemoveStress(&word.phones);
    count += word.phones.size();
    clause.push_back(std::move(word));
    const Boundary after = clause.back().after;
    if (after != Boundary::None) finish(after == Boundary::Comma ? 100 : 200);
  }
  return clauses;
}

}  // namespace wrenvox
