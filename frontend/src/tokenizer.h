// Splits text into words, numbers, punctuation, symbols and addresses.
#pragma once

#include <string>
#include <string_view>
#include <vector>

namespace wrenvox {

enum class Kind {
  Word,    // letters: "TL", "çıkış"
  Number,  // digits, with . , : only between two digits: "1.250,75", "15:30", "12.05.2026"
  Punct,   // one punctuation mark
  Symbol,  // one character that is none of the others: - / % ₺ °, an emoji, a letter of another script
  Url,     // starts with http://, https:// or www., or has a well-known domain: "ornek.com"
  Email,
};

struct Token {
  Kind kind;
  std::string text;    // composed and cleaned like Decode, in the original case
  std::string suffix;  // the letters after an apostrophe, as written: "da" in "15:30'da"
  int begin;           // range in the original text in UTF-16 units; it covers the suffix too
  int end;
  bool space_before;
};

// The apostrophe between a word or number and its suffix is dropped:
//   - After a number, a unit or an all-caps abbreviation, the letters behind it become the suffix: "TBMM" + "nin".
//   - In every other word they stay part of the word: "İstanbul'a" is "İstanbula".
// Units are recognized by their form, not from units.tsv: see IsAbbreviation. If a word was split although it is not a
// unit, text + suffix is the whole word. After an address, the apostrophe and the letters are separate tokens.
std::vector<Token> Tokenize(std::string_view utf8);

}  // namespace wrenvox
