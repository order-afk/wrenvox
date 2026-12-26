// Spells out Turkish numbers and attaches suffixes to them and to expanded abbreviations.
// Based on Prosona's TurkishNumbers. Words are lowercase and separated by one space.
#pragma once

#include <cstdint>
#include <string>
#include <string_view>

namespace wrenvox {

// 1923 -> "bin dokuz yüz yirmi üç". Numbers above 10^12 are read digit by digit.
std::string Cardinal(uint64_t n);

// 4 -> "dördüncü". Above 10^12, the last digit carries the suffix.
std::string Ordinal(uint64_t n);

// Reads every digit by itself: "05" -> "sıfır beş". Everything except 0-9 is skipped.
std::string SpellDigits(std::string_view digits);

// The digits after a decimal comma: each leading zero is spoken, the rest is one cardinal. "05" -> "sıfır beş",
// "14" -> "on dört". Everything except 0-9 is skipped.
std::string Fraction(std::string_view digits);

// Attaches the suffix as it was written, in lowercase. Only "dört" changes: its t becomes d before a vowel.
std::string AttachSuffix(std::string_view words, std::string_view suffix);

// Attaches a suffix that was written for an abbreviation to the word it stands for: "TL'ye" -> "liraya".
//   - a/e, and ı/i/u/ü, follow the vowel before them. -ki and -ken never change.
//   - A d or t at the start of the suffix agrees with the last sound of the word.
//   - A y or n in front of a vowel is dropped after a consonant.
// `force_front` is for words such as "saat" that take front vowels although their last vowel is a back one.
std::string AttachHarmonized(std::string_view word, std::string_view suffix, bool force_front);

}  // namespace wrenvox
