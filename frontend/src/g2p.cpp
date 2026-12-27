#include "g2p.h"

#include <algorithm>
#include <cstddef>
#include <map>
#include <string>

#include "text.h"

namespace wrenvox {
namespace {

bool Contains(std::u32string_view letters, char32_t cp) { return letters.find(cp) != std::u32string_view::npos; }

bool IsFront(char32_t letter) { return Contains(U"eiöüî", letter); }

// Appends the phones of a word, or of the suffixes behind a stem, by the rules.
void Spell(std::u32string_view word, const Data& data, std::vector<Phone>* phones) {
  const std::u32string letters = SpokenLetters(word, data);
  const auto is_vowel = [&data](char32_t cp) { return IsVowel(cp, data); };
  const auto push = [&](const std::map<char32_t, Phone>& table, char32_t letter) {
    const auto found = table.find(letter);
    if (found != table.end()) phones->push_back(found->second);
    return found != table.end();
  };
  // The vowel of the syllable that a consonant closes. Consonants at the start of a word belong to the first vowel.
  const auto first = std::find_if(letters.begin(), letters.end(), is_vowel);
  char32_t vowel = first == letters.end() ? 0 : *first;
  for (size_t i = 0; i < letters.size(); ++i) {
    const char32_t letter = letters[i];
    const char32_t next = i + 1 < letters.size() ? letters[i + 1] : 0;
    if (letter == U'ğ') {
      const char32_t before = i > 0 ? letters[i - 1] : 0;
      if (is_vowel(next)) {
        if (Contains(U"eiî", before) && IsFront(next)) push(data.letter_phones, U'y');
      } else if (before == U'e') {
        push(data.letter_phones, U'y');
      } else if (is_vowel(before)) {
        phones->back().is_long = true;
      }
      continue;
    }
    if (is_vowel(letter)) vowel = letter;
    // A consonant directly in front of a vowel opens its syllable, and â and û make it palatal too.
    const bool palatal = is_vowel(next) ? IsFront(next) || Contains(U"âû", next) : IsFront(vowel);
    if (!palatal || !push(data.palatal_phones, letter)) push(data.letter_phones, letter);
  }
}

}  // namespace

std::u32string LowerLetters(std::string_view word) {
  std::u32string out;
  for (const Char& c : Decode(word)) out += LowerTr(c.cp);
  return out;
}

std::u32string SpokenLetters(std::u32string_view letters, const Data& data) {
  std::u32string out;
  for (char32_t cp : letters) {
    const auto foreign = data.foreign_letters.find(cp);
    if (foreign != data.foreign_letters.end()) {
      out += foreign->second;
    } else if (cp == U'ğ' || data.letter_phones.count(cp) > 0) {
      out += cp;
    }
  }
  return out;
}

bool IsVowel(char32_t letter, const Data& data) {
  const auto found = data.letter_phones.find(letter);
  return found != data.letter_phones.end() && found->second.vowel;
}

const Pronunciation* FindPronunciation(std::u32string_view letters, const Data& data, size_t* size) {
  for (*size = std::min(letters.size(), data.pronunciation_letters); *size > 0; --*size) {
    const auto found = data.pronunciations.find(letters.substr(0, *size));
    if (found == data.pronunciations.end()) continue;
    const std::u32string_view rest = letters.substr(*size);
    if (rest.empty() || (found->second.stem && IsSuffix(rest, data.suffixes))) return &found->second;
  }
  return nullptr;
}

std::vector<Phone> ToPhones(std::string_view lower_word, const Data& data) {
  const std::u32string word = LowerLetters(lower_word);
  std::vector<Phone> phones;
  size_t size = 0;
  if (const Pronunciation* row = FindPronunciation(word, data, &size)) {
    phones = row->phones;
    for (Phone& phone : phones) phone.stressed = false;
  }
  Spell(std::u32string_view(word).substr(size), data, &phones);
  return phones;
}

}  // namespace wrenvox
