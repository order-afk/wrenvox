#include "normalizer.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <fstream>
#include <initializer_list>
#include <iterator>
#include <sstream>
#include <string_view>
#include <utility>

#include "numbers.h"
#include "text.h"

namespace wrenvox {
namespace {

std::vector<std::string> Split(std::string_view text, char separator) {
  std::vector<std::string> parts;
  for (size_t end; (end = text.find(separator)) != std::string_view::npos; text.remove_prefix(end + 1)) {
    parts.emplace_back(text.substr(0, end));
  }
  parts.emplace_back(text);
  return parts;
}

std::u32string ToChars(std::string_view utf8) {
  std::u32string out;
  for (const Char& c : Decode(utf8)) out += c.cp;
  return out;
}

std::string ToUtf8(std::u32string_view chars) { return Encode(chars.data(), chars.size()); }

bool IsVowel(char32_t cp) { return std::u32string_view(U"aeıioöuüâîû").find(LowerTr(cp)) != std::u32string_view::npos; }

bool HasVowel(std::string_view text) {
  const std::u32string chars = ToChars(text);
  return std::any_of(chars.begin(), chars.end(), IsVowel);
}

// Only the letters of LowerTr have a case.
bool IsUpper(char32_t cp) { return LowerTr(cp) != cp; }

bool StartsUpper(std::string_view text) {
  const std::u32string chars = ToChars(text);
  return !chars.empty() && IsUpper(chars[0]);
}

bool IsAllUpper(std::string_view text) {
  const std::u32string chars = ToChars(text);
  return !chars.empty() && std::all_of(chars.begin(), chars.end(), IsUpper);
}

bool IsDigit(char32_t cp) { return cp >= U'0' && cp <= U'9'; }

// True for an empty text.
bool AllDigits(std::string_view text) {
  return std::all_of(text.begin(), text.end(), [](char c) { return c >= '0' && c <= '9'; });
}

// The letters that the tokenizer puts into words.
bool IsLetter(char32_t cp) {
  return (cp >= U'a' && cp <= U'z') || (cp >= U'A' && cp <= U'Z') ||
         (cp >= 0xC0 && cp <= 0x24F && cp != U'×' && cp != U'÷') || (cp >= 0x1E00 && cp <= 0x1EFF);
}

// Emoji, arrows, bullets, stars and other marks that nobody reads aloud.
bool IsDecoration(char32_t cp) {
  constexpr struct {
    char32_t first, last;
  } kRanges[] = {
      {0xA9, 0xA9},     {0xAE, 0xAE},     {0xB7, 0xB7},     {0x2022, 0x2023},   {0x2043, 0x2043},
      {0x20E3, 0x20E3}, {0x2122, 0x2122}, {0x2190, 0x21FF}, {0x2300, 0x23FF},   {0x2500, 0x27BF},
      {0x2900, 0x297F}, {0x2B00, 0x2BFF}, {0xFE00, 0xFE0F}, {0x1F000, 0x1FAFF}, {0xE0000, 0xE01EF},
  };
  return std::any_of(std::begin(kRanges), std::end(kRanges),
                     [cp](const auto& range) { return cp >= range.first && cp <= range.last; });
}

// --- Data files ---

struct TableRow {
  int line;
  std::vector<std::string> columns;
};

// One TSV file. Empty lines and lines that start with # are skipped. After an error, the file has no rows.
class Table {
 public:
  // Only the last `optional` columns can be empty.
  Table(const TableReader& read, const char* name, size_t columns, std::string* error, size_t optional = 0)
      : name_(name), error_(error) {
    std::string content;
    if (!read(name_, &content)) {
      Fail(0, "cannot read the file");
      return;
    }
    std::istringstream lines(content);
    int number = 0;
    for (std::string line; std::getline(lines, line);) {
      ++number;
      if (!line.empty() && line.back() == '\r') line.pop_back();
      if (line.empty() || line[0] == '#') continue;
      std::vector<std::string> parts = Split(line, '\t');
      if (parts.size() != columns) {
        Fail(number, "expected " + std::to_string(columns) + " columns");
        return;
      }
      if (std::any_of(parts.begin(), parts.end() - std::ptrdiff_t(optional),
                      [](const std::string& part) { return part.empty(); })) {
        Fail(number, "empty column");
        return;
      }
      rows_.push_back({number, std::move(parts)});
    }
    if (rows_.empty()) Fail(0, "no rows");
  }

  // Line 0 stands for the whole file. Always returns false.
  bool Fail(int line, const std::string& message) {
    *error_ = name_ + (line > 0 ? ":" + std::to_string(line) : "") + ": " + message;
    rows_.clear();
    return false;
  }

  bool FailTwice(const TableRow& row) { return Fail(row.line, row.columns[0] + " is listed twice"); }

  // Reads a column that has one of two values.
  bool Choose(const TableRow& row, size_t column, const std::string& name, const std::string& yes,
              const std::string& no, bool* out) {
    *out = row.columns[column] == yes;
    return *out || row.columns[column] == no || Fail(row.line, name + " must be " + yes + " or " + no);
  }

  bool ok() const { return !rows_.empty(); }
  const std::vector<TableRow>& rows() const { return rows_; }

 private:
  std::string name_;
  std::string* error_;
  std::vector<TableRow> rows_;
};

bool LoadUnits(const TableReader& read, Data* data, std::string* error) {
  Table units(read, "units.tsv", 3, error);
  if (!units.ok()) return false;
  for (const TableRow& row : units.rows()) {
    Unit unit{row.columns[1], false, ""};
    if (!units.Choose(row, 2, "front_suffix", "y", "n", &unit.front_suffix)) return false;
    if (!data->units.insert({row.columns[0], unit}).second) return units.FailTwice(row);
    data->unit_symbols.insert({LookupKey(row.columns[0]), row.columns[0]});
  }
  Table subunits(read, "subunits.tsv", 2, error);
  if (!subunits.ok()) return false;
  for (const auto& [line, columns] : subunits.rows()) {
    const auto unit = data->units.find(columns[0]);
    if (unit == data->units.end()) return subunits.Fail(line, columns[0] + " is not in units.tsv");
    unit->second.subunit = columns[1];
  }
  return true;
}

bool LoadWords(const TableReader& read, const char* name, std::set<std::string>* words, std::string* error) {
  const Table table(read, name, 1, error);
  for (const TableRow& row : table.rows()) words->insert(LowerTr(row.columns[0]));
  return table.ok();
}

bool LoadMonths(const TableReader& read, std::vector<std::string>* months, std::string* error) {
  Table table(read, "months.tsv", 1, error);
  if (!table.ok()) return false;
  if (table.rows().size() != 12) return table.Fail(0, "expected 12 rows");
  for (const TableRow& row : table.rows()) months->push_back(row.columns[0]);
  return true;
}

bool LoadSuffixes(const TableReader& read, std::vector<std::u32string>* suffixes, std::string* error) {
  const Table table(read, "suffixes.tsv", 1, error);
  for (const TableRow& row : table.rows()) suffixes->push_back(ToChars(row.columns[0]));
  return table.ok();
}

std::string AllUpper(std::string_view text) {
  std::u32string chars = ToChars(text);
  for (char32_t& cp : chars) cp = UpperTr(cp);
  return ToUtf8(chars);
}

std::string FirstUpper(std::string_view text) {
  std::u32string chars = ToChars(text);
  if (!chars.empty()) chars[0] = UpperTr(chars[0]);
  return ToUtf8(chars);
}

bool LoadAbbreviations(const TableReader& read, Data* data, std::string* error) {
  Table table(read, "abbreviations.tsv", 3, error);
  for (const TableRow& row : table.rows()) {
    const std::string &written = row.columns[0], &spoken = row.columns[1];
    Abbreviation entry{spoken, false, ""};
    if (!table.Choose(row, 2, "ends_sentence", "y", "n", &entry.ends_sentence)) return false;
    if (written.back() != '.' && written.back() != ':') {
      return table.Fail(row.line, written + " has no period or colon at the end");
    }
    if (!data->abbreviations.insert({written, entry}).second) return table.FailTwice(row);
    // Bkz. and BKZ. These do nothing for a form that is there already: M.Ö. is its own form in capitals.
    if (!StartsUpper(written)) {
      data->abbreviations.insert({FirstUpper(written), {FirstUpper(spoken), entry.ends_sentence, ""}});
    }
    data->abbreviations.insert({AllUpper(written), entry});
    data->abbreviation_tokens = std::max(data->abbreviation_tokens, Tokenize(written).size());
  }
  return table.ok();
}

bool LoadNumberedStreets(const TableReader& read, Data* data, std::string* error) {
  Table table(read, "numbered_streets.tsv", 2, error);
  for (const TableRow& row : table.rows()) {
    const std::string &written = row.columns[0], &spoken = row.columns[1];
    const auto found = data->abbreviations.find(written);
    if (found == data->abbreviations.end()) return table.Fail(row.line, written + " is not in abbreviations.tsv");
    if (!found->second.behind_ordinal.empty()) return table.FailTwice(row);
    found->second.behind_ordinal = spoken;
    data->abbreviations.at(AllUpper(written)).behind_ordinal = spoken;
  }
  return table.ok();
}

bool LoadAcronyms(const TableReader& read, Data* data, std::string* error) {
  Table table(read, "acronyms.tsv", 2, error);
  for (const TableRow& row : table.rows()) {
    Acronym acronym{row.columns[0], false};
    if (!table.Choose(row, 1, "type", "spell", "word", &acronym.spell)) return false;
    if (!data->acronyms.insert({LookupKey(row.columns[0]), acronym}).second) return table.FailTwice(row);
  }
  return table.ok();
}

bool LoadPhoneInventory(const TableReader& read, Data* data, std::string* error) {
  Table table(read, "phone_inventory.tsv", 3, error);
  for (const TableRow& row : table.rows()) {
    const std::string &symbol = row.columns[0], &type = row.columns[1];
    const bool vowel = type == "vowel", palatal = type == "palatal";
    if (!vowel && !palatal && type != "consonant") {
      return table.Fail(row.line, "type must be vowel, consonant or palatal");
    }
    if (!data->phone_inventory.insert({symbol, vowel}).second) return table.FailTwice(row);
    for (char32_t letter : ToChars(row.columns[2])) {
      if (!(palatal ? data->palatal_phones : data->letter_phones).insert({letter, {symbol, vowel}}).second) {
        return table.Fail(row.line, "a letter of " + symbol + " has another phone");
      }
    }
  }
  return table.ok();
}

bool LoadForeignLetters(const TableReader& read, Data* data, std::string* error) {
  Table table(read, "foreign_letters.tsv", 2, error);
  for (const TableRow& row : table.rows()) {
    const std::u32string letter = ToChars(row.columns[0]), turkish = ToChars(row.columns[1]);
    if (letter.size() != 1) return table.Fail(row.line, row.columns[0] + " is not one letter");
    if (!std::all_of(turkish.begin(), turkish.end(), [data](char32_t cp) { return data->letter_phones.count(cp); })) {
      return table.Fail(row.line, row.columns[1] + " has a letter without a phone");
    }
    if (!data->foreign_letters.insert({LowerTr(letter[0]), turkish}).second) return table.FailTwice(row);
  }
  return table.ok();
}

// Reads the phones column of lexicon.tsv, such as "hajaːl". Of two symbols that fit, the longer one counts: "tʃ" is one
// phone, "t ʃ" is two. A ˈ stresses the vowel right behind it. Returns what is wrong with the text, or nothing.
std::string ReadPhones(std::string_view text, const std::map<std::string, bool>& inventory,
                       std::vector<Phone>* phones) {
  constexpr std::string_view kLong = "ː", kStress = "ˈ";
  const std::string whole(text);
  bool has_stress = false;
  for (bool can_be_long = false; !text.empty();) {
    if (text.substr(0, kLong.size()) == kLong) {
      if (!can_be_long) return whole + " has a ː that is not behind a vowel";
      phones->back().is_long = true;
      can_be_long = false;
      text.remove_prefix(kLong.size());
      continue;
    }
    if (text[0] == ' ') {
      can_be_long = false;
      text.remove_prefix(1);
      continue;
    }
    const bool stressed = text.substr(0, kStress.size()) == kStress;
    if (stressed) text.remove_prefix(kStress.size());
    Phone longest;
    for (const auto& [symbol, vowel] : inventory) {
      if (symbol.size() > longest.symbol.size() && text.substr(0, symbol.size()) == symbol) longest = {symbol, vowel};
    }
    if (stressed) {
      if (!longest.vowel) return whole + " has a ˈ that is not in front of a vowel";
      if (has_stress) return whole + " has more than one ˈ";
      has_stress = longest.stressed = true;
    }
    if (longest.symbol.empty()) return whole + " has a phone that is not in phone_inventory.tsv";
    phones->push_back(longest);
    can_be_long = longest.vowel;
    text.remove_prefix(longest.symbol.size());
  }
  return phones->empty() ? "phones has only spaces" : "";
}

// True if `spoken` has one word for every letter of `written`, and it is the name of the letter or the end of the name:
// the W of BMW is only "ve".
bool NamesLetters(std::string_view written, std::string_view spoken, const std::map<char32_t, std::string>& names) {
  const std::u32string letters = ToChars(LowerTr(written));
  const std::vector<std::string> words = Split(spoken, ' ');
  return std::equal(letters.begin(), letters.end(), words.begin(), words.end(), [&](char32_t cp, const auto& word) {
    const auto name = names.find(cp);
    return name != names.end() && Split(name->second, ' ').back() == word;
  });
}

// Needs the names of the letters.
bool LoadLexicon(const TableReader& read, Data* data, std::string* error) {
  Table table(read, "lexicon.tsv", 4, error, 1);
  for (const TableRow& row : table.rows()) {
    const std::string &written = row.columns[0], &spoken = row.columns[1], &phones = row.columns[3];
    bool exact;
    std::string sounds_like;
    if (!table.Choose(row, 2, "match", "exact", "stem", &exact)) return false;
    if (!phones.empty()) {
      if (spoken.find(' ') != std::string::npos) {
        return table.Fail(row.line, "phones are for one word, not for " + spoken);
      }
      Pronunciation pronunciation{{}, !exact};
      const std::string problem = ReadPhones(phones, data->phone_inventory, &pronunciation.phones);
      if (!problem.empty()) return table.Fail(row.line, problem);
      std::u32string letters = ToChars(LowerTr(spoken));
      if (data->pronunciations.count(letters) > 0) {
        if (written == spoken) return table.Fail(row.line, spoken + " has phones already");
        sounds_like = LowerTr(written);
        letters = ToChars(sounds_like);
      }
      data->pronunciations.insert({letters, std::move(pronunciation)});
      data->pronunciation_letters = std::max(data->pronunciation_letters, letters.size());
      // The row has nothing for the normalizer, which would only harmonize the suffix: "rolü" has to stay "rolü".
      if (written == spoken) continue;
    }
    const std::string key = LookupKey(written);
    const bool spelled = NamesLetters(written, spoken, data->letter_names);
    if (!data->lexicon.insert({key, {spoken, !exact, phones, sounds_like, spelled}}).second) {
      return table.FailTwice(row);
    }
    data->lexicon_tokens = std::max(data->lexicon_tokens, Tokenize(row.columns[0]).size());
    data->lexicon_bytes = std::max(data->lexicon_bytes, key.size());
  }
  return table.ok();
}

// Checks a pattern for BeginsWith. Its letters are the ones that can be in a word, so a typo such as "-ken" is found.
bool IsPattern(std::u32string_view pattern) {
  return std::all_of(pattern.begin(), pattern.end(), [](char32_t cp) {
    return (IsLetter(cp) && !IsUpper(cp)) || std::u32string_view(U"AICD").find(cp) != std::u32string_view::npos;
  });
}

bool IsPatternVowel(char32_t cp) { return cp == U'A' || cp == U'I' || (IsVowel(cp) && !IsUpper(cp)); }

bool LoadStressSuffixes(const TableReader& read, Data* data, std::string* error) {
  using Before = StressSuffix::Before;
  using Behind = StressSuffix::Behind;
  const std::map<std::string, Before> kinds = {{"any", Before::Any},
                                               {"vowel", Before::Vowel},
                                               {"consonant", Before::Consonant},
                                               {"stem", Before::Stem},
                                               {"start", Before::Start}};
  const std::map<std::string, Behind> endings = {
      {"any", Behind::Any}, {"end", Behind::End}, {"person", Behind::Person}};
  Table table(read, "stress_suffixes.tsv", 3, error);
  std::set<std::u32string> seen;
  for (const TableRow& row : table.rows()) {
    const std::string &written = row.columns[0], &before = row.columns[1];
    std::u32string letters = ToChars(written);
    std::optional<size_t> stressed;
    if (before != "exception") {
      if (const size_t mark = letters.find(U'ˈ'); mark != std::u32string::npos) {
        letters.erase(mark, 1);
        stressed = mark;
      }
    }
    // A second mark is still there, and so is one of an exception.
    const bool marked_vowel = stressed && *stressed < letters.size() && IsPatternVowel(letters[*stressed]);
    if ((stressed && !(marked_vowel && letters.find(U'ˈ') == std::u32string::npos)) || (before == "start" && !stressed)) {
      return table.Fail(row.line, written + " needs one ˈ in front of a vowel");
    }
    if (!IsPattern(letters)) return table.Fail(row.line, written + " has a character that is not a letter");
    if (!seen.insert(letters).second) return table.Fail(row.line, ToUtf8(letters) + " is listed twice");
    if (before == "exception") {
      if (row.columns[2] != "-") return table.Fail(row.line, "after must be - for an exception");
      data->stress_exceptions.push_back(letters);
      continue;
    }
    const auto kind = kinds.find(before);
    if (kind == kinds.end()) {
      return table.Fail(row.line, "before must be any, vowel, consonant, stem, start or exception");
    }
    const auto ending = endings.find(row.columns[2]);
    if (ending == endings.end()) return table.Fail(row.line, "after must be any, end or person");
    data->stress_suffixes.push_back({letters, kind->second, ending->second, stressed});
  }
  return table.ok();
}

bool LoadPlaceNames(const TableReader& read, Data* data, std::string* error) {
  Table table(read, "place_names.tsv", 2, error);
  for (const TableRow& row : table.rows()) {
    const std::string &name = row.columns[0], &syllable = row.columns[1];
    const std::u32string letters = ToChars(LowerTr(name));
    if (!std::all_of(letters.begin(), letters.end(), IsLetter)) {
      return table.Fail(row.line, name + " has a character that is not a letter");
    }
    // Every syllable has one vowel.
    const auto syllables = size_t(std::count_if(letters.begin(), letters.end(), IsVowel));
    if (syllables == 0) return table.Fail(row.line, name + " has no vowel");
    std::optional<size_t> stressed;
    if (syllable != "-") {
      const size_t number = AllDigits(syllable) && syllable.size() == 1 ? size_t(syllable[0] - '0') : 0;
      if (number < 1 || number > syllables) {
        const std::string last = std::to_string(syllables);
        return table.Fail(row.line, "syllable must be - or " + (syllables > 1 ? "a number from 1 to " + last : last));
      }
      stressed = number - 1;
    }
    if (!data->place_names.insert({letters, stressed}).second) return table.FailTwice(row);
    data->place_name_letters = std::max(data->place_name_letters, letters.size());
  }
  return table.ok();
}

// A table of single letters or symbols and how they are read.
bool LoadNames(const TableReader& read, const char* name, std::map<char32_t, std::string>* names, std::string* error) {
  Table table(read, name, 2, error);
  for (const TableRow& row : table.rows()) {
    const std::u32string chars = ToChars(row.columns[0]);
    if (chars.size() != 1) return table.Fail(row.line, row.columns[0] + " is not one letter");
    if (!names->insert({LowerTr(chars[0]), row.columns[1]}).second) return table.FailTwice(row);
  }
  return table.ok();
}

bool LoadRomanKeywords(const TableReader& read, std::map<std::string, bool>* keywords, std::string* error) {
  Table table(read, "roman_keywords.tsv", 2, error);
  for (const TableRow& row : table.rows()) {
    bool hundreds;
    if (!table.Choose(row, 1, "hundreds", "y", "n", &hundreds)) return false;
    if (!keywords->insert({LowerTr(row.columns[0]), hundreds}).second) return table.FailTwice(row);
  }
  return table.ok();
}

// --- Suffixes ---

// `pattern` is a letter of a pattern for BeginsWith.
bool MatchesLetter(char32_t pattern, char32_t letter) {
  switch (pattern) {
    case U'A': return letter == U'a' || letter == U'e';
    case U'I': return letter == U'ı' || letter == U'i' || letter == U'u' || letter == U'ü';
    case U'C': return letter == U'c' || letter == U'ç';
    case U'D': return letter == U'd' || letter == U't';
    default: return letter == pattern;
  }
}

// --- The text of a number token ---

// For at most 18 digits.
uint64_t ToInt(std::string_view digits) {
  uint64_t n = 0;
  for (char c : digits) n = n * 10 + uint64_t(c - '0');
  return n;
}

// Reads digits of any length. Leading zeros are spoken, as in the phone number 0532. That is what Fraction does too.
std::string ReadDigits(std::string_view digits) { return Fraction(digits); }

std::string ReadOrdinal(std::string_view digits) {
  if (digits.size() <= 18) return Ordinal(ToInt(digits));
  // Too long for an integer. Like Ordinal above 10^12: the last digit carries the suffix.
  return SpellDigits(digits.substr(0, digits.size() - 1)) + " " + Ordinal(ToInt(digits.substr(digits.size() - 1)));
}

struct Decimal {
  std::string whole;     // without the periods between the thousands
  std::string fraction;  // empty if there is no comma
};

// Accepts 1250 | 1.250 | 1250,75 | 1.250,75.
std::optional<Decimal> ParseDecimal(std::string_view text) {
  const size_t comma = text.find(',');
  Decimal number;
  if (comma != std::string_view::npos) number.fraction = text.substr(comma + 1);
  const std::vector<std::string> groups = Split(text.substr(0, comma), '.');
  // 0.500 has a decimal point, not a thousands separator.
  if (groups.size() > 1 && (groups[0].size() > 3 || groups[0][0] == '0')) return std::nullopt;
  for (size_t i = 0; i < groups.size(); ++i) {
    if (i > 0 && groups[i].size() != 3) return std::nullopt;
    number.whole += groups[i];
  }
  if (!AllDigits(number.whole) || !AllDigits(number.fraction)) return std::nullopt;
  return number;
}

bool IsZero(std::string_view digits) { return digits.find_first_not_of('0') == std::string_view::npos; }

// Every reader below returns an empty text if the token does not have its form.

// 12.05.2026
std::string ReadDate(std::string_view text, const std::vector<std::string>& months) {
  const std::vector<std::string> parts = Split(text, '.');
  if (parts.size() != 3 || parts[0].size() > 2 || parts[1].size() > 2 || parts[2].size() != 4) return "";
  if (!AllDigits(parts[0]) || !AllDigits(parts[1]) || !AllDigits(parts[2])) return "";
  const uint64_t day = ToInt(parts[0]), month = ToInt(parts[1]);
  if (day < 1 || day > 31 || month < 1 || month > months.size()) return "";
  return Cardinal(day) + " " + months[month - 1] + " " + ReadDigits(parts[2]);
}

// 15:30, or 15.30 with a period as the separator. Full hours have no minutes: 14:00 is "on dört".
std::string ReadClock(std::string_view text, char separator) {
  const std::vector<std::string> parts = Split(text, separator);
  if (parts.size() != 2 || parts[0].size() > 2 || parts[1].size() != 2) return "";
  if (!AllDigits(parts[0]) || !AllDigits(parts[1])) return "";
  const uint64_t hour = ToInt(parts[0]);
  if (hour > 24 || ToInt(parts[1]) > 59) return "";
  return Cardinal(hour) + (IsZero(parts[1]) ? "" : " " + ReadDigits(parts[1]));
}

// Numbers that are read in groups although there is no space between them: the phone number 05321234567 and the postal
// code 06420.
std::string ReadCode(std::string_view text) {
  if (text[0] != '0' || !AllDigits(text) || (text.size() != 11 && text.size() != 5)) return "";
  std::string out;
  for (size_t begin = 0; begin < text.size();) {
    const size_t rest = text.size() - begin;
    const size_t size = rest == 11 ? 4 : rest == 7 || rest == 3 ? 3 : 2;
    if (!out.empty()) out += ' ';
    out += ReadDigits(text.substr(begin, size));
    begin += size;
  }
  return out;
}

// Any other mix of digits and separators, such as 3.5 and 1.2.3. A colon is silent.
std::string ReadParts(std::string_view text) {
  std::string out;
  while (!text.empty()) {
    const size_t end = std::min(text.find_first_of(".,:"), text.size());
    if (!out.empty()) out += ' ';
    out += ReadDigits(text.substr(0, end));
    if (end == text.size()) break;
    if (text[end] == '.') out += " nokta";
    if (text[end] == ',') out += " virgül";
    text.remove_prefix(end + 1);
  }
  return out;
}

// `clock` allows a time with a period.
std::string ReadNumberText(std::string_view text, bool clock, const Data& data) {
  if (std::string date = ReadDate(text, data.months); !date.empty()) return date;
  if (std::string time = ReadClock(text, ':'); !time.empty()) return time;
  if (clock) {
    if (std::string time = ReadClock(text, '.'); !time.empty()) return time;
  }
  if (std::string code = ReadCode(text); !code.empty()) return code;
  if (const std::optional<Decimal> number = ParseDecimal(text)) {
    return ReadDigits(number->whole) + (number->fraction.empty() ? "" : " virgül " + ReadDigits(number->fraction));
  }
  return ReadParts(text);
}

// 3,5 -> "üç buçuk", 0,5 -> "yarım".
std::string ReadHalf(std::string_view text) {
  const std::optional<Decimal> number = ParseDecimal(text);
  if (!number || number->fraction != "5") return "";
  return IsZero(number->whole) ? "yarım" : ReadDigits(number->whole) + " buçuk";
}

// --- Tokens ---

bool IsDash(const Token& token) {
  for (const char* dash : {"-", "\u2010", "\u2011", "\u2012", "\u2013", "\u2212"}) {
    if (token.text == dash) return true;
  }
  return false;
}

// True if the token is `text` and nothing stands between it and the token before it.
bool IsJoined(const std::vector<Token>& tokens, size_t i, std::string_view text) {
  return i < tokens.size() && tokens[i].text == text && !tokens[i].space_before;
}

bool IsWord(const std::vector<Token>& tokens, size_t i) { return i < tokens.size() && tokens[i].kind == Kind::Word; }

bool IsSingleLetter(const Token& token) {
  return token.kind == Kind::Word && token.suffix.empty() && ToChars(token.text).size() == 1;
}

// --- Roman numerals. Based on Prosona's RomanNumerals. ---

// The value of a strictly formed numeral in capitals from 1 to 399, or 0: there is no IIII, VX, IC, D or M.
uint64_t RomanValue(std::string_view text) {
  constexpr struct {
    std::string_view digits;
    uint64_t value;
  } kDigits[] = {{"C", 100}, {"XC", 90}, {"L", 50}, {"XL", 40}, {"X", 10}, {"IX", 9}, {"V", 5}, {"IV", 4}, {"I", 1}};
  constexpr size_t kLongest = 12;  // CCCLXXXVIII has 11
  if (text.size() > kLongest) return 0;
  uint64_t value = 0;
  for (std::string_view rest = text; !rest.empty();) {
    const auto digit = std::find_if(std::begin(kDigits), std::end(kDigits), [rest](const auto& d) {
      return rest.substr(0, d.digits.size()) == d.digits;
    });
    if (digit == std::end(kDigits)) return 0;
    value += digit->value;
    rest.remove_prefix(digit->digits.size());
  }
  // A strict numeral is the one that the value is written with.
  std::string strict;
  uint64_t left = value;
  for (const auto& digit : kDigits) {
    for (; left >= digit.value; left -= digit.value) strict += digit.digits;
  }
  return value < 400 && strict == text ? value : 0;
}

// "A. I. teknolojisi": the numeral at i stands behind a single letter with a period. In "M.Ö. IV." it does not.
bool FollowsInitial(const std::vector<Token>& tokens, size_t i) {
  if (i < 2 || !IsJoined(tokens, i - 1, ".") || !IsSingleLetter(tokens[i - 2])) return false;
  return i == 2 || tokens[i - 2].space_before || !(IsWord(tokens, i - 3) || tokens[i - 3].text == ".");
}

// "V. S. Naipaul": a single letter with a period begins at i.
bool IsInitial(const std::vector<Token>& tokens, size_t i) {
  return i < tokens.size() && IsSingleLetter(tokens[i]) && IsJoined(tokens, i + 1, ".") &&
         !(IsWord(tokens, i + 2) && !tokens[i + 2].space_before);
}

// "Bölüm IV", "Perde I, Sahne II"
bool IsRomanCardinal(const std::vector<Token>& tokens, size_t i, const Data& data) {
  if (i == 0 || !tokens[i].space_before || !IsWord(tokens, i - 1)) return false;
  const auto keyword = data.roman_keywords.find(LowerTr(tokens[i - 1].text));
  if (keyword == data.roman_keywords.end()) return false;
  if ((tokens[i].text == "C" || tokens[i].text == "L") && !keyword->second) return false;
  if (i + 1 == tokens.size() || tokens[i + 1].space_before) return true;
  return tokens[i + 1].kind == Kind::Punct || IsDash(tokens[i + 1]);
}

// "IV. Murat", and also "XV" in "XV.-XVI. yüzyıl": `next` is the index of the closest ordinal behind i, or the number
// of tokens. A single C or L with a period is an initial far more often than an ordinal: "L. Frank Baum".
bool IsRomanOrdinal(const std::vector<Token>& tokens, size_t i, size_t next) {
  if (!tokens[i].suffix.empty() || tokens[i].text == "C" || tokens[i].text == "L") return false;
  const size_t dash = i + (IsJoined(tokens, i + 1, ".") ? 2 : 1);
  if (dash + 1 == next && next < tokens.size() && IsDash(tokens[dash]) && !tokens[dash].space_before &&
      !tokens[next].space_before) {
    return true;
  }
  if (!IsJoined(tokens, i + 1, ".") || !IsWord(tokens, i + 2) || !tokens[i + 2].space_before) return false;
  if (i > 0 && !tokens[i].space_before) {
    const Token& previous = tokens[i - 1];
    if (previous.kind == Kind::Word || previous.kind == Kind::Number || previous.text == ".") return false;
  }
  return !FollowsInitial(tokens, i) && !IsInitial(tokens, i + 2);
}

// If the last tokens are 26/12/2026, makes one token of them: 26.12.2026.
void JoinDate(std::vector<Token>* tokens, const Data& data) {
  constexpr size_t kParts = 5;
  if (tokens->size() < kParts) return;
  const size_t first = tokens->size() - kParts;
  Token &day = (*tokens)[first], &month = (*tokens)[first + 2], &year = (*tokens)[first + 4];
  if (day.kind != Kind::Number || month.kind != Kind::Number || year.kind != Kind::Number || !day.suffix.empty() ||
      !month.suffix.empty() || month.space_before || year.space_before || !IsJoined(*tokens, first + 1, "/") ||
      !IsJoined(*tokens, first + 3, "/")) {
    return;
  }
  const std::string date = day.text + "." + month.text + "." + year.text;
  if (ReadDate(date, data.months).empty()) return;
  day.text = date;
  day.suffix = year.suffix;
  day.end = year.end;
  tokens->resize(first + 1);
}

// "Louis XIV" becomes "14. Louis". A suffix moves to the name: "Louis XIV'ün".
std::vector<Token> MoveRulerNumerals(const std::vector<Token>& tokens, const Data& data) {
  std::vector<Token> out;
  out.reserve(tokens.size());
  for (size_t i = 0; i < tokens.size(); ++i) {
    const Token& numeral = tokens[i];
    const uint64_t value = numeral.kind == Kind::Word && numeral.text.size() > 1 ? RomanValue(numeral.text) : 0;
    const bool is_numeral =
        value > 0 && i > 0 && numeral.space_before && tokens[i - 1].kind == Kind::Word &&
        tokens[i - 1].suffix.empty() && data.ruler_names.count(LookupKey(tokens[i - 1].text)) > 0 &&
        (i + 1 == tokens.size() || tokens[i + 1].space_before || tokens[i + 1].kind == Kind::Punct);
    // In "Louis XIV. yüzyılda" the numeral belongs to the next word.
    const bool is_ordinal = IsJoined(tokens, i + 1, ".") && IsWord(tokens, i + 2) && !StartsUpper(tokens[i + 2].text);
    if (!is_numeral || is_ordinal) {
      out.push_back(numeral);
      continue;
    }
    Token name = std::move(out.back());
    out.pop_back();
    out.push_back({Kind::Number, std::to_string(value), "", numeral.begin, numeral.end, name.space_before});
    out.push_back({Kind::Punct, ".", "", numeral.begin, numeral.end, false});
    name.suffix = AttachHarmonized(name.text, numeral.suffix, false).substr(name.text.size());
    name.space_before = true;
    out.push_back(std::move(name));
  }
  return out;
}

// Drops the decoration and writes Roman numerals as digits and dates with periods, so that no other rule has to know
// about them.
std::vector<Token> Prepare(const std::vector<Token>& tokens, const Data& data) {
  std::vector<Token> out;
  out.reserve(tokens.size());
  bool dropped = false;
  for (const Token& token : tokens) {
    if (token.kind == Kind::Symbol) {
      const std::u32string chars = ToChars(token.text);
      if (std::all_of(chars.begin(), chars.end(), IsDecoration)) {
        dropped = true;
        continue;
      }
    }
    out.push_back(token);
    if (dropped) out.back().space_before = true;
    dropped = false;
    JoinDate(&out, data);
  }
  out = MoveRulerNumerals(out, data);
  const auto convert = [&out](size_t i, const auto& is_numeral) {
    const uint64_t value = out[i].kind == Kind::Word ? RomanValue(out[i].text) : 0;
    if (value == 0 || !is_numeral()) return false;
    out[i].kind = Kind::Number;
    out[i].text = std::to_string(value);
    return true;
  };
  for (size_t i = 0; i < out.size(); ++i) convert(i, [&] { return IsRomanCardinal(out, i, data); });
  // Backwards, because the last ordinal of a range decides about the ones before it.
  for (size_t i = out.size(), next = out.size(); i-- > 0;) {
    if (convert(i, [&] { return IsRomanOrdinal(out, i, next); })) next = i;
  }
  return out;
}

Boundary BoundaryOf(const std::string& punct) {
  if (punct == "?") return Boundary::Question;
  if (punct == "!") return Boundary::Exclamation;
  if (punct == "." || punct == "…") return Boundary::Period;
  if (punct == "," || punct == ";" || punct == ":") return Boundary::Comma;
  return Boundary::None;
}

// Of several marks in a row, the one that says most about the intonation counts: "mi?!" is a question.
int Strength(Boundary boundary) {
  switch (boundary) {
    case Boundary::None: return 0;
    case Boundary::Comma: return 1;
    case Boundary::Period: return 2;
    case Boundary::Exclamation: return 3;
    case Boundary::Question: return 4;
  }
  return 0;
}

// True if the symbol means the unit even without a number: "5 milyon TL", "kg başına". A single letter (m, L) and a
// symbol with a vowel (sa) can be something else.
bool StandsAlone(const std::string& symbol) {
  const std::u32string chars = ToChars(symbol);
  if (std::any_of(chars.begin(), chars.end(), IsVowel)) return false;
  return chars.size() > 1 || (!chars.empty() && LowerTr(chars[0]) == UpperTr(chars[0]));
}

class Normalizer {
 public:
  Normalizer(const std::vector<Token>& tokens, const Data& data) : tokens_(Prepare(tokens, data)), data_(data) {}

  std::vector<Spoken> Run() {
    while (pos_ < tokens_.size()) {
      const Token& token = tokens_[pos_];
      if (token.kind == Kind::Number) {
        ReadNumber(nullptr);
      } else if (token.kind == Kind::Punct) {
        ReadPunct();
      } else if (token.kind == Kind::Url || token.kind == Kind::Email) {
        ReadAddress();
      } else if (!ReadSign() && !ReadSlash() && !ReadNumara() && !ReadAddressLetter() && !ReadAbbreviation() &&
                 !ReadLexeme() && !ReadLoneUnit()) {
        ReadWord();
      }
    }
    ReadLateMatches();
    return std::move(out_);
  }

 private:
  // What the last token was. A dash behind it can mean "to".
  enum class After { Other, Number, Unit };

  struct UnitMatch {
    const Unit* unit;
    std::string symbol, suffix;
    int begin, end;
    size_t tokens;
  };

  // Where a unit is looked for. Behind a number, "KM" and "tl" are units too, but "M" is not. Behind a slash, "H" is one.
  enum class UnitPlace { Lone, Number, Slash };

  struct WordMatch {
    std::string word, suffix;
  };

  struct LexemeMatch {
    const Lexeme* lexeme;
    std::string suffix;
  };

  bool Is(size_t i, std::string_view text) const { return i < tokens_.size() && tokens_[i].text == text; }
  bool IsNumber(size_t i) const { return i < tokens_.size() && tokens_[i].kind == Kind::Number; }

  // A symbol can be two tokens: ° and C.
  std::optional<UnitMatch> FindUnit(size_t i, UnitPlace place) const {
    if (i >= tokens_.size()) return std::nullopt;
    const auto find = [&](const std::string& symbol) {
      const auto found = data_.units.find(symbol);
      if (found != data_.units.end() || place == UnitPlace::Lone) return found;
      if (place == UnitPlace::Number && ToChars(symbol).size() < 2) return found;
      const auto written = data_.unit_symbols.find(LookupKey(symbol));
      return written == data_.unit_symbols.end() ? found : data_.units.find(written->second);
    };
    const Token& first = tokens_[i];
    if (i + 1 < tokens_.size() && first.suffix.empty() && !tokens_[i + 1].space_before) {
      const Token& second = tokens_[i + 1];
      if (const auto found = find(first.text + second.text); found != data_.units.end()) {
        if (const Token* suffix = FindDetachedSuffix(i + 2)) {  // "m²'lik"
          return UnitMatch{&found->second, found->first, suffix->text, first.begin, suffix->end, 4};
        }
        return UnitMatch{&found->second, found->first, second.suffix, first.begin, second.end, 2};
      }
    }
    const auto found = find(first.text);
    if (found == data_.units.end()) return std::nullopt;
    return UnitMatch{&found->second, found->first, first.suffix, first.begin, first.end, 1};
  }

  // The unit that belongs to the number or scale word in front of i. In "15 ₺50" the sign belongs to the number behind
  // it.
  std::optional<UnitMatch> FindUnitOfNumber(size_t i) const {
    if (i < tokens_.size() && IsCurrencyPrefix(i) && tokens_[i].space_before) return std::nullopt;
    return FindUnit(i, UnitPlace::Number);
  }

  // The word that the token at i is, also with a suffix: the tokenizer turns "milyon'a" into "milyona". The suffix has
  // to fit the word: "bine" is "bin" with a suffix, but "bina" is another word. "saat" takes front vowels.
  std::optional<WordMatch> FindWord(size_t i, const std::set<std::string>& words) const {
    if (i >= tokens_.size() || tokens_[i].kind != Kind::Word) return std::nullopt;
    const std::string text = LowerTr(tokens_[i].text + tokens_[i].suffix);
    for (const std::string& word : words) {
      if (text.compare(0, word.size(), word) != 0) continue;
      const std::string suffix = text.substr(word.size());
      if (suffix.empty() ||
          (IsSuffix(ToChars(suffix), data_.suffixes) &&
           (AttachHarmonized(word, suffix, false) == text || AttachHarmonized(word, suffix, true) == text))) {
        return WordMatch{word, suffix};
      }
    }
    return std::nullopt;
  }

  // "milyon"
  std::optional<WordMatch> FindScale(size_t i) const { return FindWord(i, data_.scale_words); }

  // True if scale words and then a unit are at pos_: "300 bin km". An amount has every scale word at most once, which
  // also bounds the search.
  bool AtScaledUnit() const {
    size_t i = pos_;
    for (size_t n = 0; n < data_.scale_words.size(); ++n, ++i) {
      const std::optional<WordMatch> scale = FindScale(i++);
      if (!scale || !scale->suffix.empty()) return false;
      if (!IsNumber(i) || !tokens_[i].suffix.empty() || !FindScale(i + 1)) return FindUnitOfNumber(i).has_value();
    }
    return false;
  }

  // The longest entry of the lexicon that the text begins with, if the rest of the text can be a suffix.
  std::optional<LexemeMatch> FindLexeme(std::string_view text) const {
    const std::string key = LookupKey(text);
    for (size_t size = std::min(key.size(), data_.lexicon_bytes); size > 0; --size) {
      const std::string_view begin = std::string_view(key).substr(0, size);
      const auto found = data_.lexicon.find(begin);
      if (found == data_.lexicon.end()) continue;
      if (size == key.size()) return LexemeMatch{&found->second, ""};
      if (!found->second.stem) continue;
      // The key has as many letters as the text, but it has lost the ı of the suffix.
      const std::u32string suffix = ToChars(LowerTr(text)).substr(ToChars(begin).size());
      if (IsSuffix(suffix, data_.suffixes)) return LexemeMatch{&found->second, ToUtf8(suffix)};
    }
    return std::nullopt;
  }

  // The tokenizer leaves the suffix behind a period or an address alone: "Cad.'nde", "www.trt.net.tr'ye". Returns the
  // token with its letters if the apostrophe is at i, or null.
  const Token* FindDetachedSuffix(size_t i) const {
    if (!IsJoined(tokens_, i, "'") || !IsWord(tokens_, i + 1) || tokens_[i + 1].space_before) return nullptr;
    const Token& suffix = tokens_[i + 1];
    return suffix.suffix.empty() && IsSuffix(ToChars(LowerTr(suffix.text)), data_.suffixes) ? &suffix : nullptr;
  }

  bool IsPercent(size_t i) const {
    if (!Is(i, "%") || !IsNumber(i + 1)) return false;
    // In "20% 5" the sign belongs to the number before it.
    return !tokens_[i + 1].space_before || tokens_[i].space_before || i == 0;
  }

  // ₺150
  bool IsCurrencyPrefix(size_t i) const {
    return IsNumber(i + 1) && !tokens_[i + 1].space_before && tokens_[i].kind == Kind::Symbol &&
           tokens_[i].suffix.empty() && data_.units.count(tokens_[i].text) > 0;
  }

  bool StartsAmount(size_t i) const { return IsNumber(i) || IsPercent(i) || IsCurrencyPrefix(i); }

  // True if a sign touches what is behind it but nothing in front of it: "-5" and "(+5". In "5+-3" the plus does not
  // count, because it is read as a word.
  bool IsPrefix(size_t i) const {
    return !tokens_[i + 1].space_before && (i == 0 || i == operator_end_ || tokens_[i].space_before ||
                                            tokens_[i - 1].kind == Kind::Punct);
  }

  // True for an amount, also with a sign: "-5".
  bool StartsSignedAmount(size_t i) const {
    if (StartsAmount(i)) return true;
    return i + 1 < tokens_.size() && (IsDash(tokens_[i]) || Is(i, "+")) && StartsAmount(i + 1) &&
           !tokens_[i + 1].space_before;
  }

  void Emit(std::string_view words, int begin, int end) {
    for (const std::string& word : Split(words, ' ')) {
      if (word.empty()) continue;
      // Composed again, because a letter that got another case or vowel can fit the combining mark behind it. If that
      // happened only the next time, the result would not be stable.
      out_.push_back({ToUtf8(ToChars(word)), begin, end, Boundary::None, ""});
    }
  }

  // For a word that ends with the name of a letter: the suffix does not take the stress from it. The last spoken word
  // has only one vowel in front of the suffix, so the stressed one is the first.
  void StressLetter(std::string_view suffix) {
    if (!suffix.empty() && !out_.empty()) out_.back().stress_first = true;
  }

  void EmitUnit(const std::string& spoken, bool front, const std::string& suffix, int begin, int end) {
    Emit(AttachHarmonized(spoken, suffix, front), begin, end);
  }

  // Marks where an amount begins, unless a sign or the first part of a range already did.
  void StartAmount() {
    if (!in_amount_) amount_start_ = out_.size();
  }

  // Ends the handling of tokens that are not part of an amount.
  void Leave(size_t tokens = 1) {
    pos_ += tokens;
    after_ = After::Other;
    in_amount_ = false;
  }

  // A sign that belongs to the number behind it, the dash of "D-100", or + and = between two amounts.
  bool ReadSign() {
    const Token& token = tokens_[pos_];
    if (IsCurrencyPrefix(pos_)) {
      ++pos_;
      ReadNumber(&token);
      return true;
    }
    if (IsPercent(pos_)) {
      StartAmount();
      Emit("yüzde", token.begin, token.end);
    } else if (IsDash(token) && StartsAmount(pos_ + 1)) {
      const bool space_behind = tokens_[pos_ + 1].space_before;
      if (after_ != After::Other && token.space_before == space_behind) {
        // A range: the dash is silent. A unit ends the amount, so "10 km-20 km/sa" has two of them.
        ++pos_;
        in_amount_ = after_ == After::Number;
        return true;
      }
      if (pos_ > 0 && IsWord(tokens_, pos_ - 1) && !token.space_before && !space_behind && IsNumber(pos_ + 1)) {
        ++pos_;
        return true;
      }
      if (!IsPrefix(pos_)) return false;
      StartAmount();
      Emit("eksi", token.begin, token.end);
    } else if ((token.text == "+" || token.text == "=") && after_ != After::Other &&
               StartsSignedAmount(pos_ + 1)) {
      Emit(token.text == "+" ? "artı" : "eşittir", token.begin, token.end);
      Leave();
      operator_end_ = pos_;
      return true;
    } else if (token.text == "+" && StartsAmount(pos_ + 1) && IsPrefix(pos_)) {
      StartAmount();
      Emit("artı", token.begin, token.end);
    } else {
      return false;
    }
    ++pos_;
    in_amount_ = true;
    clock_ = false;
    last_word_.clear();
    return true;
  }

  // "Kadıköy/İstanbul"
  bool ReadSlash() {
    const auto is_name = [this](size_t i) {
      return IsWord(tokens_, i) && StartsUpper(tokens_[i].text) && !FindUnit(i, UnitPlace::Lone);
    };
    if (pos_ == 0 || !IsJoined(tokens_, pos_, "/") || !is_name(pos_ - 1) || !is_name(pos_ + 1) ||
        tokens_[pos_ + 1].space_before) {
      return false;
    }
    Leave();
    last_word_.clear();
    return true;
  }

  // Reads the number at pos_ and the unit behind it. `currency` is the sign in front of it or null.
  void ReadNumber(const Token* currency) {
    const std::string last_word = std::exchange(last_word_, "");
    clock_ = last_word.rfind("saat", 0) == 0 || (in_amount_ && clock_);
    StartAmount();
    in_amount_ = false;
    after_ = After::Number;
    if (currency) {
      ReadNumberWithCurrency(*currency);
      return;
    }

    const Token& number = tokens_[pos_++];
    if (number.suffix.empty()) {
      if (ReadPercentBehind(number)) return;
      if (const std::optional<UnitMatch> unit = FindUnitOfNumber(pos_)) {
        ReadQuantity(number, *unit);
        SkipUnitPeriod();
        return;
      }
      if (AtScaledUnit()) {
        ReadScaledAmount(number, nullptr);
        SkipUnitPeriod();
        return;
      }
      if (AllDigits(number.text) && Is(pos_, ".") && !tokens_[pos_].space_before && GoesOn(pos_ + 1) &&
          data_.not_ordinal_after.count(last_word) == 0) {
        Emit(ReadOrdinal(number.text), number.begin, tokens_[pos_].end);
        ordinal_end_ = ++pos_;
        return;
      }
      if (FindWord(pos_, data_.half_before)) {
        if (const std::string half = ReadHalf(number.text); !half.empty()) {
          Emit(half, number.begin, number.end);
          return;
        }
      }
    }
    Emit(AttachSuffix(ReadNumberText(number.text, clock_, data_), number.suffix), number.begin, number.end);
    if (number.suffix.empty() && Is(pos_, "/") && (IsNumber(pos_ + 1) || IsHouseLetter(pos_ + 1))) {
      Emit("bölü", tokens_[pos_].begin, tokens_[pos_].end);
      ++pos_;
      in_amount_ = IsNumber(pos_);
    }
  }

  // "₺150", "₺10-20 milyon": the currency comes after the last number.
  void ReadNumberWithCurrency(const Token& currency) {
    const Token* number = &tokens_[pos_++];
    while (GoesOnToRange(*number)) {
      Emit(ReadNumberText(number->text, false, data_), number->begin, number->end);
      number = &tokens_[pos_ + 1];
      pos_ += 2;
    }
    const Unit& unit = data_.units.at(currency.text);
    const UnitMatch match{&unit, currency.text, number->suffix, currency.begin, currency.end, 0};
    if (number->suffix.empty() && FindScale(pos_)) {
      ReadScaledAmount(*number, &match);
    } else {
      ReadQuantity(*number, match);
    }
  }

  // True if a dash and another number with the same currency are at pos_. "₺1,50-2" is two amounts, because the first
  // one needs its own words: "bir lira elli kuruş".
  bool GoesOnToRange(const Token& number) const {
    if (!number.suffix.empty() || pos_ + 1 >= tokens_.size() || !IsDash(tokens_[pos_]) || !IsNumber(pos_ + 1)) {
      return false;
    }
    const std::optional<Decimal> decimal = ParseDecimal(number.text);
    return decimal && decimal->fraction.empty() && tokens_[pos_].space_before == tokens_[pos_ + 1].space_before &&
           !FindUnitOfNumber(pos_ + 2);
  }

  // The A of "No: 12/A" at i, behind a slash.
  bool IsHouseLetter(size_t i) const {
    return i >= 2 && IsJoined(tokens_, i - 1, "/") && IsNumber(i - 2) && IsWord(tokens_, i) &&
           !tokens_[i].space_before && ToChars(tokens_[i].text).size() == 1 && StartsUpper(tokens_[i].text);
  }

  // "20%": the sign is spoken before the amount. In "%10-20%" it is there already.
  bool ReadPercentBehind(const Token& number) {
    if (!Is(pos_, "%") || IsPercent(pos_)) return false;
    size_t start = amount_start_;
    if (start < out_.size() && (out_[start].text == "eksi" || out_[start].text == "artı")) ++start;
    if (start == out_.size() || out_[start].text != "yüzde") {
      Emit("yüzde", tokens_[pos_].begin, tokens_[pos_].end);
      std::rotate(out_.begin() + std::ptrdiff_t(start), out_.end() - 1, out_.end());
    }
    const Token* suffix = FindDetachedSuffix(pos_ + 1);
    Emit(AttachSuffix(ReadNumberText(number.text, false, data_), suffix ? suffix->text : ""), number.begin,
         (suffix ? *suffix : number).end);
    pos_ += suffix ? 3 : 1;
    after_ = After::Unit;
    return true;
  }

  // "₺5 milyon 300 bin", "300 bin km": the unit comes after the last scale word. pos_ is at the first one. `currency` is
  // the sign in front of the number, which takes the suffix of the scale word, or null if the unit is behind it.
  void ReadScaledAmount(const Token& number, const UnitMatch* currency) {
    const Token* count = &number;
    std::string suffix;
    for (std::optional<WordMatch> scale = FindScale(pos_); scale; scale = FindScale(pos_)) {
      const std::string half = data_.half_before.count(scale->word) > 0 ? ReadHalf(count->text) : "";
      Emit(half.empty() ? ReadNumberText(count->text, false, data_) : half, count->begin, count->end);
      Emit(scale->word, tokens_[pos_].begin, tokens_[pos_].end);
      ++pos_;
      suffix = scale->suffix;
      if (!suffix.empty() || !IsNumber(pos_) || !tokens_[pos_].suffix.empty() || !FindScale(pos_ + 1)) break;
      count = &tokens_[pos_++];
    }
    std::optional<UnitMatch> behind;
    if (!currency) {
      behind = FindUnitOfNumber(pos_);
      if (!behind) return;
      pos_ += behind->tokens;
      suffix = behind->suffix;
    }
    const UnitMatch& unit = currency ? *currency : *behind;
    after_ = After::Unit;
    ReadPer(&suffix);
    EmitUnit(unit.unit->spoken, unit.unit->front_suffix, suffix, unit.begin, unit.end);
  }

  // "100 km/sa": what is behind the slash is spoken before the amount, and its suffix moves to the end.
  void ReadPer(std::string* suffix) {
    if (!suffix->empty() || !Is(pos_, "/")) return;
    const std::optional<UnitMatch> per = FindUnit(pos_ + 1, UnitPlace::Slash);
    if (!per) return;
    std::vector<Spoken> amount(std::make_move_iterator(out_.begin() + std::ptrdiff_t(amount_start_)),
                               std::make_move_iterator(out_.end()));
    out_.resize(amount_start_);
    EmitUnit(per->unit->spoken, per->unit->front_suffix, "de", per->begin, per->end);
    std::move(amount.begin(), amount.end(), std::back_inserter(out_));
    *suffix = per->suffix;
    pos_ += 1 + per->tokens;
  }

  // Reads a number with its unit. pos_ is behind the number.
  void ReadQuantity(const Token& number, const UnitMatch& match) {
    pos_ += match.tokens;
    after_ = After::Unit;
    const Unit& unit = *match.unit;
    std::string suffix = match.suffix;

    ReadPer(&suffix);
    const std::optional<Decimal> decimal = ParseDecimal(number.text);
    if (!unit.subunit.empty() && decimal && decimal->fraction.size() == 2) {
      const bool has_subunits = !IsZero(decimal->fraction);
      if (!has_subunits || !IsZero(decimal->whole)) {
        Emit(ReadDigits(decimal->whole), number.begin, number.end);
        EmitUnit(unit.spoken, unit.front_suffix, has_subunits ? "" : suffix, match.begin, match.end);
      }
      if (has_subunits) {
        Emit(Cardinal(ToInt(decimal->fraction)), number.begin, number.end);
        EmitUnit(unit.subunit, false, suffix, match.begin, match.end);
      }
      return;
    }
    const std::string half = ReadHalf(number.text);
    Emit(half.empty() ? ReadNumberText(number.text, false, data_) : half, number.begin, number.end);
    EmitUnit(unit.spoken, unit.front_suffix, suffix, match.begin, match.end);
  }

  // True if the token shows that a period in front of it does not end the sentence.
  bool GoesOn(size_t i) const {
    if (i >= tokens_.size()) return false;
    const Token& token = tokens_[i];
    return token.kind == Kind::Word || token.kind == Kind::Number || token.text == "," ||
           (IsDash(token) && !token.space_before);
  }

  // "5 km. sonra": the period belongs to the unit in front of pos_ if the sentence goes on with a lowercase word.
  void SkipUnitPeriod() {
    const Token& unit = tokens_[pos_ - 1];
    if (unit.kind != Kind::Word || !unit.suffix.empty() || !IsJoined(tokens_, pos_, ".")) return;
    if (pos_ > 1 && Is(pos_ - 2, "'")) return;  // the suffix of "m²'lik"
    if (IsWord(tokens_, pos_ + 1) && !StartsUpper(tokens_[pos_ + 1].text)) ++pos_;
  }

  // "No: 12", "No.5" and "no 5". Every other abbreviation is in abbreviations.tsv.
  bool ReadNumara() {
    const Token& token = tokens_[pos_];
    if (token.kind != Kind::Word || !token.suffix.empty() || LowerTr(token.text) != "no") return false;
    const size_t next = pos_ + (Is(pos_ + 1, ":") || Is(pos_ + 1, ".") ? 2 : 1);
    if (!IsNumber(next)) return false;
    Emit("numara", token.begin, token.end);
    Leave();
    pos_ = next;
    last_word_ = "numara";
    return true;
  }

  // "D: 5": the word for the letter if there is a number behind it, or an empty text.
  std::string_view AddressLetter(size_t i) const {
    if (!IsJoined(tokens_, i + 1, ":") || !IsNumber(i + 2) || !tokens_[i].suffix.empty()) return "";
    return Is(i, "K") ? "kat" : Is(i, "D") ? "daire" : "";
  }

  // True if a number in front of i has a word or letter of an address: "No: 12/3", "Kat 2".
  bool FollowsAddressPart(size_t i) const {
    if (i > 0 && Is(i - 1, ",")) --i;
    if (i > 2 && Is(i - 2, "/")) i -= 2;  // the 3 of "12/3"
    if (i < 2 || !IsNumber(i - 1)) return false;
    i -= i > 2 && (Is(i - 2, ":") || Is(i - 2, ".")) ? 3 : 2;
    for (const char* part : {"no", "kat", "daire", "k", "d"}) {
      if (LowerTr(tokens_[i].text) == part) return true;
    }
    return false;
  }

  // "No: 5 D: 3", "K: 2 D: 5": the letters for the floor and the door. They can be anything else too, so they need
  // another part of an address next to them.
  bool ReadAddressLetter() {
    const std::string_view spoken = AddressLetter(pos_);
    if (spoken.empty()) return false;
    const size_t next = pos_ + (Is(pos_ + 3, ",") ? 4 : 3);
    if (!FollowsAddressPart(pos_) && AddressLetter(next).empty()) return false;
    Emit(spoken, tokens_[pos_].begin, tokens_[pos_].end);
    Leave(2);
    last_word_ = "numara";  // the period in "D: 3." is the same as in "No: 3."
    return true;
  }

  // A unit without a number in front of it.
  bool ReadLoneUnit() {
    const std::optional<UnitMatch> match = FindUnit(pos_, UnitPlace::Lone);
    if (!match || (match->suffix.empty() && !StandsAlone(match->symbol))) return false;
    EmitUnit(match->unit->spoken, match->unit->front_suffix, match->suffix, match->begin, match->end);
    Leave(match->tokens);
    SkipUnitPeriod();
    last_word_.clear();
    return true;
  }

  // "MÖ 500": the abbreviation with a period behind every letter.
  const Abbreviation* FindWithoutPeriods() const {
    const Token& token = tokens_[pos_];
    if (!token.suffix.empty() || !IsAllUpper(token.text) || !IsNumber(pos_ + 1) || !tokens_[pos_ + 1].space_before) {
      return nullptr;
    }
    std::string written;
    for (const char32_t cp : ToChars(token.text)) written += Encode(&cp, 1) + ".";
    const auto found = data_.abbreviations.find(written);
    return found == data_.abbreviations.end() ? nullptr : &found->second;
  }

  // Joins the suffix to the abbreviation. Behind an ordinal, "Sok." is "Sokak": "1453. Sok.'ta". A suffix with n, as in
  // "Sok.'nda", was written for the possessive "Sokağı".
  static std::string AttachToAbbreviation(const Abbreviation& abbreviation, const std::string& suffix, bool numbered) {
    const char32_t first = suffix.empty() ? 0 : LowerTr(ToChars(suffix)[0]);
    std::string spoken = abbreviation.behind_ordinal;
    if (!numbered || spoken.empty() || first == U'n') return AttachHarmonized(abbreviation.spoken, suffix, false);
    if (IsVowel(first) && spoken.back() == 'k') spoken.replace(spoken.size() - 1, 1, "ğ");
    return AttachHarmonized(spoken, suffix, false);
  }

  // "Doç.", "M.Ö.", "Cad.'nde". Of several written forms, the longest one counts.
  bool ReadAbbreviation() {
    const Abbreviation* abbreviation = FindWithoutPeriods();
    size_t count = 1;
    std::string written;
    for (size_t n = 1; n <= data_.abbreviation_tokens && pos_ + n <= tokens_.size(); ++n) {
      const Token& token = tokens_[pos_ + n - 1];
      if (!token.suffix.empty() || (n > 1 && token.space_before)) break;
      written += token.text;
      const auto found = data_.abbreviations.find(written);
      if (found == data_.abbreviations.end()) continue;
      abbreviation = &found->second;
      count = n;
    }
    if (!abbreviation) return false;
    const int begin = tokens_[pos_].begin;
    const bool numbered = pos_ == ordinal_end_;
    const bool has_colon = Is(pos_ + count - 1, ":");
    const Token* suffix = FindDetachedSuffix(pos_ + count);
    Leave(count + (suffix ? 2 : 0));
    Emit(AttachToAbbreviation(*abbreviation, suffix ? suffix->text : "", numbered), begin, tokens_[pos_ - 1].end);
    if (has_colon) out_.back().after = Boundary::Comma;
    if (abbreviation->ends_sentence && !suffix && EndsSentence(pos_)) out_.back().after = Boundary::Period;
    last_word_ = LowerTr(out_.back().text);
    return true;
  }

  // For the token behind the period of "vb." Quotes and brackets are silent, so they do not count.
  bool EndsSentence(size_t i) const {
    while (i < tokens_.size() && tokens_[i].kind == Kind::Punct && BoundaryOf(tokens_[i].text) == Boundary::None) ++i;
    return i == tokens_.size() || (tokens_[i].kind == Kind::Word && StartsUpper(tokens_[i].text));
  }

  // "WhatsApp'tan", "Wi-Fi'ye", "&". An entry can be several tokens if there is no space between them.
  bool ReadLexeme() {
    std::optional<LexemeMatch> longest;
    size_t count = 0;
    std::string text;
    for (size_t n = 1; n <= data_.lexicon_tokens && pos_ + n <= tokens_.size(); ++n) {
      const Token& token = tokens_[pos_ + n - 1];
      if (n > 1 && (token.space_before || token.kind == Kind::Punct)) break;
      text += IsDash(token) ? "-" : token.text;
      text += token.suffix;
      if (std::optional<LexemeMatch> match = FindLexeme(text)) {
        longest = std::move(match);
        count = n;
      }
      if (!token.suffix.empty()) break;
    }
    if (!longest) return false;
    const auto& [spoken, stem, phones, sounds_like, spelled] = *longest->lexeme;
    const std::string read = AttachHarmonized(spoken, longest->suffix, false);
    Emit(read, tokens_[pos_].begin, tokens_[pos_ + count - 1].end);
    if (!sounds_like.empty()) out_.back().sounds_like = sounds_like + read.substr(spoken.size());
    if (spelled) StressLetter(longest->suffix);
    Leave(count);
    last_word_.clear();
    return true;
  }

  // "te he ye". A letter without a name stays as it is.
  std::string Spell(std::string_view text) const {
    std::string out;
    for (const char32_t cp : ToChars(LowerTr(text))) {
      const auto name = data_.letter_names.find(cp);
      if (!out.empty()) out += ' ';
      out += name != data_.letter_names.end() ? name->second : Encode(&cp, 1);
    }
    return out;
  }

  // The names of the letters if the word or acronym has to be spelled, or an empty text if it is read as a word.
  std::string SpellAcronym(std::string_view text) const {
    const auto acronym = data_.acronyms.find(LookupKey(text));
    if (acronym != data_.acronyms.end()) return acronym->second.spell ? Spell(acronym->second.written) : "";
    return HasVowel(text) ? "" : Spell(text);
  }

  struct Label {
    std::string spoken;
    bool spelled = false;  // spoken names the letters
  };

  // A part of an address between two symbols. Addresses have no ı, so the I of "BILGI.EDU.TR" is an i.
  Label ReadLabel(std::string_view label) const {
    const std::string key = LookupKey(label);
    if (const auto found = data_.lexicon.find(key); found != data_.lexicon.end()) {
      return {found->second.spoken, found->second.spelled};
    }
    const std::string spelled = SpellAcronym(label);
    if (spelled.empty()) return {key, ToChars(key).size() == 1};  // the name of a vowel is the vowel
    return {spelled, true};
  }

  // The scheme, the user name, "www.", the port and the path are silent.
  static std::string_view HostOf(std::string_view url) {
    const size_t scheme = url.find("://");
    if (scheme != std::string_view::npos && scheme < url.find('.')) url.remove_prefix(scheme + 3);
    url = url.substr(0, url.find_first_of("/?#"));
    const size_t user_end = url.rfind('@');
    if (user_end != std::string_view::npos && user_end + 1 < url.size()) url.remove_prefix(user_end + 1);
    if (const size_t port = url.find(':'); port != std::string_view::npos && port > 0) url = url.substr(0, port);
    if (url.size() > 4 && LookupKey(url.substr(0, 4)) == "www.") url.remove_prefix(4);
    return url;
  }

  // "https://www.trt.net.tr/haber" is "te re te nokta net nokta te re".
  void ReadAddress() {
    const Token& token = tokens_[pos_];
    const std::u32string address = ToChars(token.kind == Kind::Url ? HostOf(token.text) : token.text);
    std::string spoken;
    bool spelled = false;  // the last part names the letters: "tr" but not "com"
    for (size_t begin = 0, end; begin < address.size(); begin = end) {
      end = begin + 1;
      Label part;
      if (IsDigit(address[begin]) || IsLetter(address[begin])) {
        const auto same_kind = IsDigit(address[begin]) ? IsDigit : IsLetter;
        while (end < address.size() && same_kind(address[end])) ++end;
        const std::string text = Encode(&address[begin], end - begin);
        part = same_kind == IsDigit ? Label{ReadDigits(text)} : ReadLabel(text);
      } else if (const auto name = data_.address_symbols.find(address[begin]); name != data_.address_symbols.end()) {
        part.spoken = name->second;
      }
      if (part.spoken.empty()) continue;
      if (!spoken.empty()) spoken += ' ';
      spoken += part.spoken;
      spelled = part.spelled;
    }
    const Token* suffix = FindDetachedSuffix(pos_ + 1);
    Emit(AttachHarmonized(spoken, suffix ? suffix->text : "", false), token.begin, (suffix ? *suffix : token).end);
    if (suffix && spelled) StressLetter(suffix->text);
    Leave(suffix ? 3 : 1);
    last_word_.clear();
  }

  // True for "A'dan": the name of a vowel is the vowel, so SpellAcronym does not spell it. "O'nun" is the pronoun with a
  // respectful capital. Only its suffixes begin with n, except for the genitive of the letter, which nobody can tell
  // apart from it.
  bool IsVowelWithSuffix(std::string_view text, std::string_view suffix) const {
    const std::u32string letter = ToChars(text), letters = ToChars(LowerTr(suffix));
    return letter.size() == 1 && IsVowel(letter[0]) && IsSuffix(letters, data_.suffixes) &&
           !(LowerTr(letter[0]) == U'o' && letters[0] == U'n');
  }

  // True if the letter at pos_ is no initial, so that the period behind it can end the sentence: "Plan B. Sonra".
  bool IsLabel() const { return data_.letter_labels.count(last_word_) > 0 || IsHouseLetter(pos_); }

  // A word in capitals. The period behind a single letter is silent if a word follows: "M. Kemal", "T.C.'nin".
  void ReadCapitals() {
    const Token& token = tokens_[pos_];
    std::string suffix = token.suffix;
    int end = token.end;
    size_t count = 1;
    if (IsSingleLetter(token) && IsJoined(tokens_, pos_ + 1, ".")) {
      if (const Token* detached = FindDetachedSuffix(pos_ + 2)) {
        suffix = detached->text;
        end = detached->end;
        count = 4;
      } else if (IsWord(tokens_, pos_ + 2) && !(IsLabel() && EndsSentence(pos_ + 2))) {
        count = 2;
      }
    }
    const std::string spelled = SpellAcronym(token.text);
    const std::string text =
        spelled.empty() ? LowerTr(token.text + suffix) : AttachHarmonized(spelled, suffix, false);
    Emit(text, token.begin, end);
    if (!spelled.empty() || IsVowelWithSuffix(token.text, suffix)) StressLetter(suffix);
    last_word_ = text;
    Leave(count);
  }

  // A word or symbol that no other rule reads.
  void ReadWord() {
    const Token& token = tokens_[pos_];
    std::string text = token.text + token.suffix;
    // Joining can form a unit: T'L. It is read now, because it would be read the next time.
    const auto unit = data_.units.find(text);
    if (!token.suffix.empty() && StandsAlone(text) && unit != data_.units.end()) {
      text = unit->second.spoken;
    } else if (token.kind == Kind::Word && IsAllUpper(token.text)) {
      ReadCapitals();
      return;
    }
    last_word_ = token.kind == Kind::Word ? LowerTr(text) : "";
    Emit(text, token.begin, token.end);
    Leave();
  }

  // Finds the abbreviations and lexicon entries that only the output has, because they would be read the next time:
  //   - "(Dr). Ahmet": the period did not touch the abbreviation, but in the output it does.
  //   - "a@b.co'm": the suffix makes "com" of the last part.
  void ReadLateMatches() {
    std::vector<Spoken> words = std::move(out_);
    out_.clear();
    out_.reserve(words.size());
    for (size_t i = 0; i < words.size(); ++i) {
      Spoken& word = words[i];
      if (word.after == Boundary::Period) {
        const auto abbreviation = data_.abbreviations.find(word.text + ".");
        if (abbreviation != data_.abbreviations.end()) {
          Emit(abbreviation->second.spoken, word.begin, word.end);
          if (abbreviation->second.ends_sentence && (i + 1 == words.size() || StartsUpper(words[i + 1].text))) {
            out_.back().after = Boundary::Period;
          }
          continue;
        }
      }
      if (const std::optional<LexemeMatch> match = FindLexeme(word.text)) {
        Emit(AttachHarmonized(match->lexeme->spoken, match->suffix, false), word.begin, word.end);
        out_.back().after = word.after;
      } else {
        out_.push_back(std::move(word));
      }
    }
  }

  void ReadPunct() {
    const std::string& text = tokens_[pos_].text;
    const Boundary boundary = BoundaryOf(text);
    if (!out_.empty() && Strength(boundary) > Strength(out_.back().after)) out_.back().after = boundary;
    if (text != ":") last_word_.clear();  // "Sayfa: 5." is the same as "Sayfa 5."
    Leave();
  }

  const std::vector<Token> tokens_;
  const Data& data_;
  size_t pos_ = 0;
  std::vector<Spoken> out_;
  std::string last_word_;    // lowercase; empty if something else than a colon came after it
  After after_ = After::Other;
  bool in_amount_ = false;   // the next number continues the amount that starts at amount_start_
  size_t amount_start_ = 0;  // index in out_
  size_t ordinal_end_ = std::string::npos;   // where the last ordinal ended
  size_t operator_end_ = std::string::npos;  // where the last + or = between two amounts ended
  bool clock_ = false;       // the last number came after "saat", so 15.30 is a time
};

}  // namespace

std::string LookupKey(std::string_view utf8) {
  std::u32string key;
  for (const Char& c : Decode(utf8)) key += LowerTr(c.cp) == U'ı' ? U'i' : LowerTr(c.cp);
  return Encode(key.data(), key.size());
}

bool BeginsWith(std::u32string_view letters, std::u32string_view pattern) {
  return pattern.size() <= letters.size() && std::equal(pattern.begin(), pattern.end(), letters.begin(), MatchesLetter);
}

bool IsSuffix(std::u32string_view letters, const std::vector<std::u32string>& suffixes) {
  constexpr size_t kMaxLength = 32;  // longer than any real one; it bounds the search in a long word
  if (letters.empty() || letters.size() > kMaxLength) return false;
  std::array<bool, kMaxLength + 1> reached{true};
  for (size_t i = 0; i < letters.size(); ++i) {
    if (!reached[i]) continue;
    const std::u32string_view rest = letters.substr(i);
    for (const std::u32string& suffix : suffixes) {
      if (BeginsWith(rest, suffix)) reached[i + suffix.size()] = true;
    }
  }
  return reached[letters.size()];
}

std::optional<Data> LoadData(const TableReader& read, std::string* error) {
  Data data;
  if (!LoadUnits(read, &data, error) || !LoadWords(read, "not_ordinal_after.tsv", &data.not_ordinal_after, error) ||
      !LoadWords(read, "half_before.tsv", &data.half_before, error) || !LoadMonths(read, &data.months, error) ||
      !LoadWords(read, "scale_words.tsv", &data.scale_words, error) || !LoadSuffixes(read, &data.suffixes, error) ||
      !LoadAbbreviations(read, &data, error) || !LoadNumberedStreets(read, &data, error) ||
      !LoadAcronyms(read, &data, error) ||
      !LoadNames(read, "letter_names.tsv", &data.letter_names, error) || !LoadPhoneInventory(read, &data, error) ||
      !LoadForeignLetters(read, &data, error) || !LoadLexicon(read, &data, error) ||
      !LoadStressSuffixes(read, &data, error) || !LoadPlaceNames(read, &data, error) ||
      !LoadNames(read, "address_symbols.tsv", &data.address_symbols, error) ||
      !LoadRomanKeywords(read, &data.roman_keywords, error) ||
      !LoadWords(read, "ruler_names.tsv", &data.ruler_names, error) ||
      !LoadWords(read, "letter_labels.tsv", &data.letter_labels, error)) {
    return std::nullopt;
  }
  return data;
}

std::optional<Data> LoadData(const std::string& dir, std::string* error) {
  const TableReader read = [&dir](const std::string& name, std::string* content) {
    std::ifstream file(dir + "/" + name, std::ios::binary);
    if (!file) return false;
    std::ostringstream all;
    all << file.rdbuf();
    *content = all.str();
    return true;
  };
  std::optional<Data> data = LoadData(read, error);
  if (!data) *error = dir + "/" + *error;  // every error starts with the name of its table
  return data;
}

std::vector<Spoken> NormalizeTokens(const std::vector<Token>& tokens, const Data& data) {
  return Normalizer(tokens, data).Run();
}

std::string_view Mark(Boundary boundary) {
  switch (boundary) {
    case Boundary::None: return "";
    case Boundary::Comma: return ",";
    case Boundary::Period: return ".";
    case Boundary::Question: return "?";
    case Boundary::Exclamation: return "!";
  }
  return "";
}

std::string Join(const std::vector<Spoken>& words) {
  std::string out;
  for (const Spoken& word : words) {
    if (!out.empty()) out += ' ';
    out += word.text;
    out += Mark(word.after);
  }
  return out;
}

}  // namespace wrenvox
