#include "tokenizer.h"

#include <algorithm>
#include <cstddef>
#include <utility>

#include "text.h"

namespace wrenvox {
namespace {

bool Contains(std::u32string_view set, char32_t cp) { return set.find(cp) != std::u32string_view::npos; }

bool InRange(char32_t cp, char32_t first, char32_t last) { return cp >= first && cp <= last; }

// Control characters count as spaces.
bool IsSpace(char32_t cp) {
  return cp <= 0x20 || InRange(cp, 0x7F, 0xA0) || InRange(cp, 0x2000, 0x200A) ||
         Contains(U"\u1680\u2028\u2029\u202F\u205F\u3000", cp);
}

bool IsDigit(char32_t cp) { return InRange(cp, U'0', U'9'); }

// Latin letters, also the ones that Turkish does not have.
bool IsLetter(char32_t cp) {
  return InRange(cp, U'a', U'z') || InRange(cp, U'A', U'Z') ||
         (InRange(cp, 0xC0, 0x24F) && cp != U'×' && cp != U'÷') || InRange(cp, 0x1E00, 0x1EFF);
}

bool IsCombiningMark(char32_t cp) { return InRange(cp, 0x300, 0x36F); }

bool IsPunct(char32_t cp) { return Contains(U".,;:!?…'\"()[]{}“”„‟«»‹›", cp); }

bool IsUpper(char32_t cp) { return LowerTr(cp) != cp; }

bool IsVowel(char32_t cp) { return Contains(U"aeıioöuüâîû", LowerTr(cp)); }

bool IsConsonant(char32_t cp) {
  const char32_t lower = LowerTr(cp);
  return (InRange(lower, U'a', U'z') || Contains(U"çğş", lower)) && !IsVowel(lower);
}

// True for the words whose suffix is split off: all-caps abbreviations and units. Nobody can read a short word without
// a vowel as a word, so km, dk, kW and Km are units whether or not a table knows them. The limit of three letters keeps
// names such as Lynch whole. A unit that has a vowel and is not all-caps must be listed here.
bool IsAbbreviation(std::u32string_view word) {
  return word == U"sa" || std::all_of(word.begin(), word.end(), IsUpper) ||
         (word.size() <= 3 && std::all_of(word.begin(), word.end(), IsConsonant));
}

bool IsCurrency(char32_t cp) { return Contains(U"₺$€", cp); }

// True for "N'aber" and "O'Neill": one letter, and what follows is not a suffix.
bool IsContraction(std::u32string_view left, std::u32string_view right) {
  if (left.size() != 1) return false;
  const bool capitalized = right.size() > 1 && IsUpper(right[0]) && !IsUpper(right[1]);
  return capitalized || (LowerTr(left[0]) == U'n' && IsVowel(right[0]));
}

// True for the domains that a web address without "www." can end in. In a text such as "Bitti.Net" the capital shows
// that a space is missing.
bool IsTopLevelDomain(std::u32string_view label) {
  const auto is_capital = [](char32_t cp) { return InRange(cp, U'A', U'Z'); };
  const auto capitals = size_t(std::count_if(label.begin(), label.end(), is_capital));
  if (capitals > 0 && capitals < label.size()) return false;
  std::u32string lower(label);
  if (capitals > 0) {
    for (char32_t& cp : lower) cp += U'a' - U'A';
  }
  for (const std::u32string_view domain : {U"com", U"net", U"org", U"edu", U"gov", U"info", U"tr"}) {
    if (lower == domain) return true;
  }
  return false;
}

class Tokenizer {
 public:
  explicit Tokenizer(std::string_view utf8) : chars_(Decode(utf8)) {
    text_.reserve(chars_.size());
    for (const Char& c : chars_) text_ += c.cp;
  }

  std::vector<Token> Run() {
    while (pos_ < text_.size()) {
      const char32_t cp = text_[pos_];
      if (IsSpace(cp)) {
        ++pos_;
        space_before_ = true;
      } else if (const size_t url_end = FindUrlEnd()) {
        Add(Kind::Url, url_end);
      } else if (const size_t email_end = FindEmailEnd()) {
        Add(Kind::Email, email_end);
      } else if (const size_t domain_end = FindDomainEnd()) {
        Add(Kind::Url, domain_end);
      } else if (IsLetter(cp)) {
        AddWord();
      } else if (IsDigit(cp)) {
        Add(Kind::Number, FindNumberEnd());
        TakeSuffix();
      } else {
        Add(IsPunct(cp) ? Kind::Punct : Kind::Symbol, pos_ + 1);
        if (IsCurrency(cp)) TakeSuffix();
      }
    }
    return std::move(tokens_);
  }

 private:
  // 0 is no character of the text that matters here: it counts as a space.
  char32_t At(size_t i) const { return i < text_.size() ? text_[i] : 0; }

  std::string EncodeRange(size_t begin, size_t end) const { return Encode(text_.data() + begin, end - begin); }

  // Adds the characters from pos_ to `end` as one token and moves behind them.
  void Add(Kind kind, size_t end) {
    tokens_.push_back({kind, EncodeRange(pos_, end), "", chars_[pos_].begin, chars_[end - 1].end, space_before_});
    space_before_ = false;
    pos_ = end;
  }

  bool AtJoiningApostrophe() const { return At(pos_) == U'\'' && IsLetter(At(pos_ + 1)); }

  // Moves an apostrophe and the letters behind it into the last token.
  void TakeSuffix() {
    if (!AtJoiningApostrophe()) return;
    const size_t end = FindWordEnd(pos_ + 1);
    tokens_.back().suffix = EncodeRange(pos_ + 1, end);
    tokens_.back().end = chars_[end - 1].end;
    pos_ = end;
  }

  void AddWord() {
    const size_t begin = pos_;
    Add(Kind::Word, FindWordEnd(pos_));
    if (!AtJoiningApostrophe()) return;
    const std::u32string_view text = text_;
    const std::u32string_view word = text.substr(begin, pos_ - begin);
    const std::u32string_view rest = text.substr(pos_ + 1, FindWordEnd(pos_ + 1) - pos_ - 1);
    if (IsAbbreviation(word) && !IsContraction(word, rest)) {
      TakeSuffix();
      return;
    }
    while (AtJoiningApostrophe()) {
      const size_t end = FindWordEnd(pos_ + 1);
      tokens_.back().text += EncodeRange(pos_ + 1, end);
      tokens_.back().end = chars_[end - 1].end;
      pos_ = end;
    }
  }

  size_t FindWordEnd(size_t i) const {
    while (IsLetter(At(i)) || IsCombiningMark(At(i))) ++i;
    return i;
  }

  size_t FindNumberEnd() const {
    size_t i = pos_;
    while (IsDigit(At(i)) || (Contains(U".,:", At(i)) && IsDigit(At(i + 1)))) ++i;
    return i;
  }

  // The end of an address whose first part, which ends with a letter or digit, goes up to `end`. The punctuation behind
  // the address belongs to the sentence.
  size_t FindPathEnd(size_t end) const {
    while (!IsSpace(At(end)) && !Contains(U"'\"<>“”«»", At(end))) ++end;
    while (IsPunct(text_[end - 1])) --end;
    return end;
  }

  // These return 0 if there is no address at pos_.

  size_t FindUrlEnd() const {
    for (const std::u32string_view prefix : {U"http://", U"https://", U"www."}) {
      size_t i = 0;
      while (i < prefix.size() && LowerTr(At(pos_ + i)) == prefix[i]) ++i;
      if (i < prefix.size()) continue;
      const size_t host = pos_ + i;
      return IsLetter(At(host)) || IsDigit(At(host)) ? FindPathEnd(host + 1) : 0;
    }
    return 0;
  }

  // "ornek.com.tr/haber". The first label has a letter, so "5.com" is none.
  size_t FindDomainEnd() const {
    constexpr size_t kMaxHost = 100;  // bounds the search in a long text without spaces
    const auto is_label_char = [](char32_t cp) { return IsLetter(cp) || IsDigit(cp) || cp == U'-'; };
    if (At(pos_) == U'-') return 0;
    size_t i = pos_, end = 0;
    for (bool has_letter = false;; ++i) {
      const size_t label = i;
      for (; i - pos_ < kMaxHost && is_label_char(At(i)); ++i) has_letter = has_letter || IsLetter(At(i));
      if (i == label || !has_letter) break;
      const bool complete = !is_label_char(At(i)) && !IsCombiningMark(At(i));
      if (label > pos_ && complete && IsTopLevelDomain(std::u32string_view(text_).substr(label, i - label))) end = i;
      if (At(i) != U'.') break;
    }
    if (end == 0 || At(end) == U'@') return 0;
    return At(end) == U'/' || (At(end) == U':' && IsDigit(At(end + 1))) ? FindPathEnd(end) : end;
  }

  size_t FindEmailEnd() const {
    constexpr size_t kMaxLocalPart = 64;  // RFC 5321. It also bounds the search in a long text without spaces.
    const auto is_name_char = [](char32_t cp) { return IsLetter(cp) || IsDigit(cp) || cp == U'-' || cp == U'_'; };
    if (!is_name_char(At(pos_)) || At(pos_) == U'-') return 0;
    size_t i = pos_;
    while (i - pos_ < kMaxLocalPart && (is_name_char(At(i)) || Contains(U".+%", At(i)))) ++i;
    if (At(i) != U'@') return 0;

    // The address ends after the last label that can be a top-level domain: at least two letters behind a dot.
    size_t end = 0;
    for (bool first = true;; first = false) {
      const size_t label = ++i;
      bool only_letters = true;
      for (; is_name_char(At(i)); ++i) only_letters = only_letters && IsLetter(At(i));
      if (i == label) break;
      if (!first && only_letters && i - label >= 2) end = i;
      if (At(i) != U'.') break;
    }
    return end;
  }

  std::vector<Char> chars_;
  std::u32string text_;  // the characters of chars_
  size_t pos_ = 0;
  bool space_before_ = false;
  std::vector<Token> tokens_;
};

}  // namespace

std::vector<Token> Tokenize(std::string_view utf8) { return Tokenizer(utf8).Run(); }

}  // namespace wrenvox
