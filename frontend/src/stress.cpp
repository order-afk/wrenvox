#include "stress.h"

#include <algorithm>
#include <cstddef>
#include <optional>
#include <string>

#include "g2p.h"

namespace wrenvox {
namespace {

// The number of the vowel, from 0, that the row of lexicon.tsv for the word stresses.
std::optional<size_t> StressOfLexicon(std::u32string_view word, const Data& data) {
  size_t size = 0;
  const Pronunciation* row = FindPronunciation(word, data, &size);
  if (row == nullptr) return std::nullopt;
  size_t vowels = 0;
  for (const Phone& phone : row->phones) {
    if (phone.stressed) return vowels;
    vowels += phone.vowel ? 1 : 0;
  }
  return std::nullopt;
}

// The next two functions return the index of the stressed letter, or nothing if their rule does not apply.

// The longest place name that the word begins with, if the rest of the word can be a suffix.
std::optional<size_t> StressOfPlaceName(std::u32string_view letters, const Data& data) {
  for (size_t size = std::min(letters.size(), data.place_name_letters); size > 0; --size) {
    const auto found = data.place_names.find(letters.substr(0, size));
    if (found == data.place_names.end()) continue;
    if (!found->second) return std::nullopt;  // the beginning of an ordinary word, such as "hatayı"
    if (size < letters.size() && !IsSuffix(letters.substr(size), data.suffixes)) continue;
    size_t vowel = *found->second;
    for (size_t i = 0; i < size; ++i) {
      if (IsVowel(letters[i], data) && vowel-- == 0) return i;
    }
    return std::nullopt;
  }
  return std::nullopt;
}

// The last vowel before the leftmost suffix of stress_suffixes.tsv.
std::optional<size_t> StressOfSuffix(std::u32string_view letters, const Data& data) {
  size_t start = 0;  // no suffix begins inside an exception
  for (const std::u32string& exception : data.stress_exceptions) {
    if (BeginsWith(letters, exception)) start = std::max(start, exception.size());
  }
  std::optional<size_t> vowel;
  for (size_t i = 0; i < letters.size(); ++i) {
    if (vowel && i >= start) {
      const auto before = *vowel == i - 1 ? StressSuffix::Before::Vowel : StressSuffix::Before::Consonant;
      const std::u32string_view rest = letters.substr(i);
      for (const StressSuffix& suffix : data.stress_suffixes) {
        if (suffix.before != StressSuffix::Before::Any && suffix.before != before) continue;
        if (suffix.at_end && suffix.letters.size() != rest.size()) continue;
        if (BeginsWith(rest, suffix.letters)) return vowel;
      }
    }
    if (IsVowel(letters[i], data)) vowel = i;
  }
  return std::nullopt;
}

}  // namespace

void AssignStress(std::string_view lower_word, std::vector<Phone>* phones, const Data& data) {
  std::vector<Phone*> vowels;
  for (Phone& phone : *phones) {
    phone.stressed = false;
    if (phone.vowel) vowels.push_back(&phone);
  }
  if (vowels.empty()) return;

  const std::u32string word = LowerLetters(lower_word);
  if (const std::optional<size_t> vowel = StressOfLexicon(word, data)) {
    vowels[std::min(*vowel, vowels.size() - 1)]->stressed = true;
    return;
  }
  const std::u32string letters = SpokenLetters(word, data);
  std::optional<size_t> stressed = StressOfPlaceName(letters, data);
  if (!stressed) stressed = StressOfSuffix(letters, data);
  // Counted from the end, because the phones of a stem in lexicon.tsv can have another number of vowels than its
  // spelling, but suffixes cannot.
  size_t behind = 0;
  if (stressed) {
    behind = size_t(std::count_if(letters.begin() + std::ptrdiff_t(*stressed) + 1, letters.end(),
                                  [&data](char32_t cp) { return IsVowel(cp, data); }));
  }
  vowels[vowels.size() - 1 - std::min(behind, vowels.size() - 1)]->stressed = true;
}

}  // namespace wrenvox
