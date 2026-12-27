// Finds the stressed vowel of a word.
#pragma once

#include <string_view>
#include <vector>

#include "normalizer.h"
#include "wrenvox/frontend.h"

namespace wrenvox {

// Marks one vowel of `phones`, which are the phones that ToPhones returns for `lower_word`. The first rule that applies
// decides:
//   1. lexicon.tsv, if the row of the word has a ˈ. The stress stays on the stem in front of suffixes.
//   2. place_names.tsv: "ankaradan" is stressed like "ankara". The rest has to be a suffix: "konyak" is not "konya".
//   3. stress_suffixes.tsv: the leftmost suffix that is listed there. Most of them stress the vowel before them.
//      "gelmiyordu" has two, -mIyor and -yor.
//   4. The last vowel.
// Afterwards exactly one vowel is stressed, whatever the word and the phones are. Without a vowel, nothing is.
void AssignStress(std::string_view lower_word, std::vector<Phone>* phones, const Data& data);

}  // namespace wrenvox
