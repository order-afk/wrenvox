// Turns the spelling of a word into phones.
#pragma once

#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

#include "normalizer.h"
#include "wrenvox/frontend.h"

namespace wrenvox {

// The letters of a word in lowercase, cleaned like Decode.
std::u32string LowerLetters(std::string_view word);

// Those of the lowercase letters that are spoken or change how others are spoken. q, w and x become Turkish letters.
std::u32string SpokenLetters(std::u32string_view letters, const Data& data);

// True for a letter that is read as a vowel.
bool IsVowel(char32_t letter, const Data& data);

// The longest row with phones in lexicon.tsv that the lowercase letters begin with, if nothing or a suffix follows it.
// Null if there is none. `size` is set to the number of letters that the row covers.
const Pronunciation* FindPronunciation(std::u32string_view letters, const Data& data, size_t* size);

// The phones of one word as NormalizeTokens returns it, but in lowercase. No phone is stressed yet, not even if
// lexicon.tsv has a stress: that is left to AssignStress.
//   - lexicon.tsv comes first. A stem matches only if suffixes follow it: "kalpten" but not "roland".
//   - k, g and l are palatal in the syllable of a front vowel, and in front of â and û.
//   - ğ between two vowels is j if the first one is e or i and the second one a front vowel, and silent otherwise. If no
//     vowel follows, it is j behind e and makes any other vowel long.
//   - Characters without a phone are skipped.
std::vector<Phone> ToPhones(std::string_view lower_word, const Data& data);

}  // namespace wrenvox
