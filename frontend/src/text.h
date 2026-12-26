// Text basics: UTF-8 decoding with positions, composition and Turkish case conversion.
#pragma once

#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

namespace wrenvox {

// One character and its range in the original text, in UTF-16 units.
struct Char {
  char32_t cp;
  int begin;
  int end;
};

// Decodes and cleans UTF-8:
//   - A Turkish letter followed by its combining mark becomes one character that covers both.
//   - Soft hyphens, zero-width spaces and joiners, and byte order marks are dropped. They still count in the positions.
//   - Curly apostrophes become '.
//   - Bytes that are not valid UTF-8 are skipped. They have no UTF-16 form, so they do not count in the positions.
std::vector<Char> Decode(std::string_view utf8);

// Writes UTF-8. Surrogates and values above U+10FFFF are skipped.
std::string Encode(const char32_t* cps, size_t count);

// Case conversion for the Turkish alphabet, â î û and q w x. Every other character stays as it is.
char32_t LowerTr(char32_t cp);
char32_t UpperTr(char32_t cp);

// Lowercases the text and also cleans it like Decode.
std::string LowerTr(std::string_view utf8);

}  // namespace wrenvox
