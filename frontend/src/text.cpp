#include "text.h"

#include <cstdint>

namespace wrenvox {
namespace {

struct CasePair {
  char32_t lower, upper;
};

// The letters that are not a plain ASCII pair. i and I are here because they do not belong together in Turkish.
constexpr CasePair kCasePairs[] = {
    {U'ı', U'I'}, {U'i', U'İ'}, {U'ç', U'Ç'}, {U'ğ', U'Ğ'}, {U'ö', U'Ö'},
    {U'ş', U'Ş'}, {U'ü', U'Ü'}, {U'â', U'Â'}, {U'î', U'Î'}, {U'û', U'Û'},
};

struct Composition {
  char32_t base, mark, composed;
};

constexpr char32_t kCircumflex = 0x302, kBreve = 0x306, kDotAbove = 0x307, kDiaeresis = 0x308, kCedilla = 0x327;

constexpr Composition kCompositions[] = {
    {U'c', kCedilla, U'ç'},    {U'C', kCedilla, U'Ç'},    {U's', kCedilla, U'ş'},    {U'S', kCedilla, U'Ş'},
    {U'g', kBreve, U'ğ'},      {U'G', kBreve, U'Ğ'},      {U'I', kDotAbove, U'İ'},   {U'o', kDiaeresis, U'ö'},
    {U'O', kDiaeresis, U'Ö'},  {U'u', kDiaeresis, U'ü'},  {U'U', kDiaeresis, U'Ü'},  {U'a', kCircumflex, U'â'},
    {U'A', kCircumflex, U'Â'}, {U'i', kCircumflex, U'î'}, {U'I', kCircumflex, U'Î'}, {U'u', kCircumflex, U'û'},
    {U'U', kCircumflex, U'Û'},
    // Unicode lowercasing turns İ into i and a dot above. The i already has its dot.
    {U'i', kDotAbove, U'i'},
};

// Returns 0 if the two do not form a letter of the table.
char32_t Compose(char32_t base, char32_t mark) {
  for (const Composition& c : kCompositions) {
    if (c.base == base && c.mark == mark) return c.composed;
  }
  return 0;
}

bool IsInvisible(char32_t cp) { return cp == 0xAD || (cp >= 0x200B && cp <= 0x200D) || cp == 0xFEFF; }

bool IsCurlyApostrophe(char32_t cp) { return cp == 0x2018 || cp == 0x2019 || cp == 0x2BC; }

bool IsCharacter(char32_t cp) { return cp <= 0x10FFFF && !(cp >= 0xD800 && cp <= 0xDFFF); }

// Reads the character at the start of `bytes`. Returns its length in bytes, or 0 if it is not valid UTF-8.
size_t ReadUtf8(std::string_view bytes, char32_t* cp) {
  const uint8_t first = uint8_t(bytes[0]);
  if (first < 0x80) {
    *cp = first;
    return 1;
  }
  size_t length;
  char32_t smallest;  // anything below it is an overlong form
  if ((first & 0xE0) == 0xC0) {
    length = 2, smallest = 0x80, *cp = first & 0x1F;
  } else if ((first & 0xF0) == 0xE0) {
    length = 3, smallest = 0x800, *cp = first & 0x0F;
  } else if ((first & 0xF8) == 0xF0) {
    length = 4, smallest = 0x10000, *cp = first & 0x07;
  } else {
    return 0;
  }
  if (bytes.size() < length) return 0;
  for (size_t i = 1; i < length; ++i) {
    const uint8_t next = uint8_t(bytes[i]);
    if ((next & 0xC0) != 0x80) return 0;
    *cp = *cp << 6 | (next & 0x3F);
  }
  return *cp >= smallest && IsCharacter(*cp) ? length : 0;
}

void AppendUtf8(char32_t cp, std::string* out) {
  if (!IsCharacter(cp)) return;
  if (cp < 0x80) {
    *out += char(cp);
    return;
  }
  if (cp < 0x800) {
    *out += char(0xC0 | cp >> 6);
  } else {
    if (cp < 0x10000) {
      *out += char(0xE0 | cp >> 12);
    } else {
      *out += char(0xF0 | cp >> 18);
      *out += char(0x80 | (cp >> 12 & 0x3F));
    }
    *out += char(0x80 | (cp >> 6 & 0x3F));
  }
  *out += char(0x80 | (cp & 0x3F));
}

}  // namespace

std::vector<Char> Decode(std::string_view utf8) {
  std::vector<Char> chars;
  chars.reserve(utf8.size());
  int position = 0;
  while (!utf8.empty()) {
    char32_t cp;
    const size_t length = ReadUtf8(utf8, &cp);
    if (length == 0) {
      // Skip one byte only: the next one may start a valid character.
      utf8.remove_prefix(1);
      continue;
    }
    utf8.remove_prefix(length);
    const int begin = position;
    position += cp < 0x10000 ? 1 : 2;
    if (IsInvisible(cp)) continue;
    if (!chars.empty()) {
      if (const char32_t composed = Compose(chars.back().cp, cp)) {
        chars.back().cp = composed;
        chars.back().end = position;
        continue;
      }
    }
    chars.push_back({IsCurlyApostrophe(cp) ? U'\'' : cp, begin, position});
  }
  return chars;
}

std::string Encode(const char32_t* cps, size_t count) {
  std::string out;
  out.reserve(count);
  for (size_t i = 0; i < count; ++i) AppendUtf8(cps[i], &out);
  return out;
}

char32_t LowerTr(char32_t cp) {
  for (const CasePair& pair : kCasePairs) {
    if (pair.upper == cp) return pair.lower;
  }
  return cp >= U'A' && cp <= U'Z' ? cp + (U'a' - U'A') : cp;
}

char32_t UpperTr(char32_t cp) {
  for (const CasePair& pair : kCasePairs) {
    if (pair.lower == cp) return pair.upper;
  }
  return cp >= U'a' && cp <= U'z' ? cp - (U'a' - U'A') : cp;
}

std::string LowerTr(std::string_view utf8) {
  std::string out;
  out.reserve(utf8.size());
  for (const Char& c : Decode(utf8)) AppendUtf8(LowerTr(c.cp), &out);
  return out;
}

}  // namespace wrenvox
