// Turns tokens into the words that are spoken.
#pragma once

#include <cstddef>
#include <functional>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <vector>

#include "tokenizer.h"
#include "wrenvox/frontend.h"

namespace wrenvox {

struct Unit {
  std::string spoken;
  bool front_suffix = false;  // passed to AttachHarmonized
  std::string subunit;        // "kuruş" for TL, empty for most units
};

struct Abbreviation {
  std::string spoken;
  bool ends_sentence = false;  // its period can also be the end of the sentence: "vb." but not "Dr."
  std::string behind_ordinal;  // "Cadde" for Cad., empty for most abbreviations
};

struct Acronym {
  std::string written;
  bool spell = false;  // letter by letter, or as a word
};

struct Lexeme {
  std::string spoken;
  bool stem = false;       // suffixes can follow
  std::string phones;      // empty if the phones follow from the spelling
  std::string sounds_like;  // for Spoken
  bool spelled = false;    // spoken names the letters: "be me ve" for BMW
};

// The phones column of lexicon.tsv.
struct Pronunciation {
  std::vector<Phone> phones;
  bool stem = false;  // suffixes can follow
};

// A suffix that stresses the vowel before it, or one of its own.
struct StressSuffix {
  // What has to be in front of it: a letter of some kind, exactly a word of lexicon.tsv that ends in a consonant and can
  // have suffixes, or nothing.
  enum class Before { Any, Vowel, Consonant, Stem, Start };
  // What can follow it: anything, nothing, or nothing but an ending for a person, such as the -m of "güzeldim".
  enum class Behind { Any, End, Person };

  std::u32string letters;  // a pattern for BeginsWith
  Before before = Before::Any;
  Behind behind = Behind::Any;
  std::optional<size_t> stressed;  // the index in letters of the stressed vowel if it is not the one before the suffix
};

// The tables of frontend/data. The comments at the top of each file explain it.
struct Data {
  std::map<std::string, Unit> units;                // by symbol
  std::map<std::string, std::string> unit_symbols;  // by LookupKey
  std::set<std::string> not_ordinal_after;
  std::set<std::string> half_before;
  std::vector<std::string> months;
  std::set<std::string> scale_words;
  std::vector<std::u32string> suffixes;
  std::map<std::string, Abbreviation> abbreviations;  // by written form with its mark, in every case it can have
  std::map<std::string, Acronym> acronyms;            // by LookupKey
  std::map<std::string, Lexeme, std::less<>> lexicon;  // by LookupKey; less<> finds a part of a text without a copy
  std::map<char32_t, std::string> letter_names;       // by lowercase letter
  std::map<char32_t, std::string> address_symbols;
  std::map<std::string, bool> roman_keywords;  // lowercase; true if a single C or L behind it is a number too
  std::set<std::string> ruler_names;           // lowercase
  std::set<std::string> letter_labels;         // lowercase

  // For ToPhones.
  std::map<std::string, bool> phone_inventory;                          // by symbol; true for a vowel
  std::map<char32_t, Phone> letter_phones;                              // by lowercase letter, without ğ
  std::map<char32_t, Phone> palatal_phones;                             // the same for k, g and l
  std::map<char32_t, std::u32string> foreign_letters;                   // by lowercase letter
  std::map<std::u32string, Pronunciation, std::less<>> pronunciations;  // by spoken word or sounds_like, in lowercase

  // For AssignStress.
  std::vector<StressSuffix> stress_suffixes;
  std::vector<std::u32string> stress_exceptions;  // word beginnings in which the letters of a suffix are none
  // By name in lowercase: the number of its stressed vowel from 0, or nothing for the beginning of ordinary words that
  // look like a place name with a suffix.
  std::map<std::u32string, std::optional<size_t>, std::less<>> place_names;

  // The longest keys, which bound the search.
  size_t abbreviation_tokens = 0;
  size_t lexicon_tokens = 0;
  size_t lexicon_bytes = 0;
  size_t pronunciation_letters = 0;
  size_t place_name_letters = 0;
};

// The form in which acronyms and foreign names are looked up: lowercase, and ı is i. Without that, LowerTr would keep
// "Instagram", "instagram" and "İnstagram" apart.
std::string LookupKey(std::string_view utf8);

// True if the lowercase letters begin with the pattern. In a pattern, a capital A, I, C or D stands for the letters
// that change with the word, as suffixes.tsv explains.
bool BeginsWith(std::u32string_view letters, std::u32string_view pattern);

// True if the lowercase letters are one or more suffixes in a row. This does not check that they fit each other.
bool IsSuffix(std::u32string_view letters, const std::vector<std::u32string>& suffixes);

// Reads the tables with `read`. If one is missing or has a bad line, returns nothing and `error` starts with its name.
std::optional<Data> LoadData(const TableReader& read, std::string* error);

// The same for the files in `dir`. `error` starts with the full path of the file.
std::optional<Data> LoadData(const std::string& dir, std::string* error);

// One spoken word.
struct Spoken {
  std::string text;
  int begin;  // range in the original text, in UTF-16 units, of the tokens that the word comes from
  int end;
  Boundary after;
  std::string sounds_like;  // the word that gives the phones if text does not: "check-in" for "çekin"
  bool stress_first = false;  // the first vowel is stressed, whatever the rules say: a letter name with a suffix, as
                              // "meden" of "ATM'den"
};

// Reads numbers, dates, times, percentages, amounts, units, abbreviations, foreign names and addresses:
//   - A word in capitals is spelled if it has no vowel or if acronyms.tsv says so. Otherwise it becomes lowercase.
//   - A slash between two names is silent: "Kadıköy/İstanbul".
//   - Every other word stays as it is. A suffix that the tokenizer split off is joined again.
//   - Emoji and decoration are dropped. Any other symbol that no rule reads stays as a word of its own, so nothing is
//     lost silently.
//   - Punctuation becomes the boundary of the word before it. Quotes and brackets are dropped.
// The words are in spoken order, which is not always the order of the text: "%20" is "yüzde yirmi".
std::vector<Spoken> NormalizeTokens(const std::vector<Token>& tokens, const Data& data);

// The mark that stands for the boundary: one of , . ? ! or nothing.
std::string_view Mark(Boundary boundary);

// The words with one space between them and their marks behind them. Normalizing the result changes nothing.
std::string Join(const std::vector<Spoken>& words);

}  // namespace wrenvox
