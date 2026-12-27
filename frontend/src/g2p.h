// Turns the spelling of a word into phones.
#pragma once

#include <string_view>
#include <vector>

#include "normalizer.h"
#include "wrenvox/frontend.h"

namespace wrenvox {

// The phones of one word as NormalizeTokens returns it, but in lowercase. No phone is stressed yet.
//   - lexicon.tsv comes first. A stem matches only if suffixes follow it: "kalpten" but not "roland".
//   - k, g and l are palatal in the syllable of a front vowel, and in front of â and û.
//   - ğ between two vowels is j if the first one is e or i and the second one a front vowel, and silent otherwise. If no
//     vowel follows, it is j behind e and makes any other vowel long.
//   - Characters without a phone are skipped.
std::vector<Phone> ToPhones(std::string_view lower_word, const Data& data);

}  // namespace wrenvox
