#include "numbers.h"

#include "text.h"

namespace wrenvox {
namespace {

constexpr uint64_t kMaxSpelled = 1000000000000;

constexpr const char* kOnes[] = {"sıfır", "bir", "iki", "üç", "dört", "beş", "altı", "yedi", "sekiz", "dokuz"};
constexpr const char* kTens[] = {"", "on", "yirmi", "otuz", "kırk", "elli", "altmış", "yetmiş", "seksen", "doksan"};

struct Scale {
  uint64_t value;
  const char* name;
};

constexpr Scale kScales[] = {
    {1000000000000, "trilyon"}, {1000000000, "milyar"}, {1000000, "milyon"}, {1000, "bin"}};

void AppendWord(std::string_view word, std::string* out) {
  if (!out->empty()) *out += ' ';
  *out += word;
}

// Appends nothing for 0.
void AppendBelow1000(uint64_t n, std::string* out) {
  const uint64_t hundreds = n / 100, tens = n / 10 % 10, ones = n % 10;
  if (hundreds > 1) AppendWord(kOnes[hundreds], out);
  if (hundreds > 0) AppendWord("yüz", out);
  if (tens > 0) AppendWord(kTens[tens], out);
  if (ones > 0) AppendWord(kOnes[ones], out);
}

bool IsDigit(char c) { return c >= '0' && c <= '9'; }

bool Contains(std::u32string_view set, char32_t cp) { return set.find(cp) != std::u32string_view::npos; }

constexpr std::u32string_view kVowels = U"aeıioöuüâîû";

bool IsVowel(char32_t cp) { return Contains(kVowels, cp); }
bool IsFront(char32_t vowel) { return Contains(U"eiöüî", vowel); }
bool IsRounded(char32_t vowel) { return Contains(U"oöuüû", vowel); }
bool IsVoiceless(char32_t cp) { return Contains(U"fstkçşhpqx", cp); }
bool IsLetter(char32_t cp) { return (cp >= U'a' && cp <= U'z') || Contains(U"çğıöşüâîû", cp); }
bool IsConsonant(char32_t cp) { return IsLetter(cp) && !IsVowel(cp); }

std::u32string LowerChars(std::string_view utf8) {
  std::u32string out;
  for (const Char& c : Decode(utf8)) out += LowerTr(c.cp);
  return out;
}

// The consonant of a d/t or c/ç pair that fits behind `last`. Every other character stays as it is.
char32_t Assimilate(char32_t last, char32_t cp) {
  const bool voiceless = IsVoiceless(last);
  if (cp == U'd' || cp == U't') return voiceless ? U't' : U'd';
  if (cp == U'c' || cp == U'ç') return voiceless ? U'ç' : U'c';
  return cp;
}

bool IsNarrowVowel(char32_t cp) { return Contains(U"ıiuü", cp); }

// True for the possessive -sI and what can follow it: -sInA, -sIndA, -sIylA, -sIdIr. False for -sIz (without) and for
// -sIn and -sInIz (you are), which keep their s after a consonant.
bool IsPossessive(std::u32string_view suffix) {
  if (suffix.size() < 2 || suffix[0] != U's' || !IsNarrowVowel(suffix[1])) return false;
  const std::u32string_view rest = suffix.substr(2);
  if (rest.empty() || rest[0] == U'y' || rest[0] == U'd') return true;
  return rest[0] == U'n' && rest.size() > 1 && (IsVowel(rest[1]) || Contains(U"dc", rest[1])) &&
         !(rest.size() > 2 && rest[2] == U'z');
}

// Drops the buffer letter that the word does not need, or adds the one that is missing.
void FixBuffer(char32_t last, std::u32string* suffix) {
  const std::u32string_view s = *suffix;
  if (IsConsonant(last)) {
    const bool drop = s.size() > 1 && ((s[0] == U'y' && IsLetter(s[1])) || (s[0] == U'n' && IsVowel(s[1])));
    if (drop || IsPossessive(s)) suffix->erase(0, 1);
  } else if (IsVowel(last) && IsVowel(s[0])) {
    if (s.size() == 1) {
      suffix->insert(0, 1, U'y');
    } else if (IsNarrowVowel(s[0]) && s[1] == U'n' && (s.size() == 2 || s[2] == U'k')) {  // -In, -Inki
      suffix->insert(0, 1, U'n');
    }
  }
}

// Returns the suffix in the form that fits the word. The rules are described at AttachHarmonized.
std::string Harmonize(std::string_view word, std::string_view suffix, bool force_front) {
  const std::u32string stem = LowerChars(word);
  std::u32string out = LowerChars(suffix);
  if (out.empty()) return "";

  if (!stem.empty()) {
    const char32_t last = stem.back();
    FixBuffer(last, &out);
    if (IsLetter(last)) out[0] = Assimilate(last, out[0]);
  }

  // The vowel that the next one follows. Without one, the suffix keeps the vowel it was written with.
  const size_t last_vowel = stem.find_last_of(kVowels);
  bool has_vowel = last_vowel != std::u32string::npos;
  bool front = has_vowel && (force_front || IsFront(stem[last_vowel]));
  bool rounded = has_vowel && IsRounded(stem[last_vowel]);
  for (size_t i = 0; i < out.size(); ++i) {
    char32_t& cp = out[i];
    if (!IsVowel(cp)) continue;
    const bool invariant = i > 0 && out[i - 1] == U'k';  // -ki, -ken
    if (has_vowel && !invariant) {
      if (cp == U'a' || cp == U'e') {
        cp = front ? U'e' : U'a';
      } else if (IsNarrowVowel(cp)) {
        cp = front ? (rounded ? U'ü' : U'i') : (rounded ? U'u' : U'ı');
      }
    }
    has_vowel = true;
    front = IsFront(cp);
    rounded = IsRounded(cp);
  }
  return Encode(out.data(), out.size());
}

}  // namespace

std::string Cardinal(uint64_t n) {
  if (n > kMaxSpelled) return SpellDigits(std::to_string(n));
  if (n == 0) return kOnes[0];
  std::string out;
  for (const Scale& scale : kScales) {
    const uint64_t count = n / scale.value;
    if (count == 0) continue;
    // "bin", never "bir bin"; but "bir milyon".
    if (count > 1 || scale.value != 1000) AppendBelow1000(count, &out);
    AppendWord(scale.name, &out);
    n %= scale.value;
  }
  AppendBelow1000(n, &out);
  return out;
}

std::string Ordinal(uint64_t n) {
  const std::string words = Cardinal(n);
  const bool ends_in_vowel = IsVowel(LowerChars(words).back());
  return AttachSuffix(words, Harmonize(words, ends_in_vowel ? "nci" : "inci", false));
}

std::string SpellDigits(std::string_view digits) {
  std::string out;
  for (char c : digits) {
    if (IsDigit(c)) AppendWord(kOnes[c - '0'], &out);
  }
  return out;
}

std::string Fraction(std::string_view digits) {
  std::string out;
  uint64_t rest = 0;
  for (char c : digits) {
    if (!IsDigit(c)) continue;
    if (rest == 0 && c == '0') {
      AppendWord(kOnes[0], &out);
      continue;
    }
    rest = rest * 10 + uint64_t(c - '0');
    // Leave before the value can overflow. The leading zeros are digits too, so the whole text is spelled.
    if (rest > kMaxSpelled) return SpellDigits(digits);
  }
  if (rest > 0) AppendWord(Cardinal(rest), &out);
  return out;
}

std::string AttachSuffix(std::string_view words, std::string_view suffix) {
  constexpr std::string_view kFour = "dört";
  std::string out(words);
  std::u32string lower = LowerChars(suffix);
  if (lower.empty()) return out;
  const bool ends_in_four = words.size() >= kFour.size() && words.substr(words.size() - kFour.size()) == kFour;
  if (ends_in_four && IsVowel(lower[0])) out.back() = 'd';
  const std::u32string stem = LowerChars(words);
  if (!stem.empty() && IsVoiceless(stem.back())) lower[0] = Assimilate(stem.back(), lower[0]);
  return out + Encode(lower.data(), lower.size());
}

std::string AttachHarmonized(std::string_view word, std::string_view suffix, bool force_front) {
  return std::string(word) + Harmonize(word, suffix, force_front);
}

}  // namespace wrenvox
