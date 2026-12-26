#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include "doctest.h"

#include <random>
#include <string>
#include <string_view>
#include <vector>

#include "text.h"

using namespace wrenvox;

namespace {

std::string Encode(const std::vector<Char>& chars) {
  std::u32string cps;
  for (const Char& c : chars) cps += c.cp;
  return wrenvox::Encode(cps.data(), cps.size());
}

std::string Encode(std::u32string_view cps) { return wrenvox::Encode(cps.data(), cps.size()); }

void CheckChar(const Char& c, char32_t cp, int begin, int end) {
  CHECK(uint32_t(c.cp) == uint32_t(cp));
  CHECK(c.begin == begin);
  CHECK(c.end == end);
}

struct Composition {
  char32_t base, mark, composed;
};

constexpr Composition kCompositions[] = {
    {U'c', 0x327, U'ç'}, {U'C', 0x327, U'Ç'}, {U's', 0x327, U'ş'}, {U'S', 0x327, U'Ş'}, {U'g', 0x306, U'ğ'},
    {U'G', 0x306, U'Ğ'}, {U'o', 0x308, U'ö'}, {U'O', 0x308, U'Ö'}, {U'u', 0x308, U'ü'}, {U'U', 0x308, U'Ü'},
    {U'I', 0x307, U'İ'}, {U'a', 0x302, U'â'}, {U'A', 0x302, U'Â'}, {U'i', 0x302, U'î'}, {U'I', 0x302, U'Î'},
    {U'u', 0x302, U'û'}, {U'U', 0x302, U'Û'}, {U'i', 0x307, U'i'},
};

}  // namespace

TEST_CASE("case conversion covers every Turkish letter in both directions") {
  const std::u32string lower = U"abcçdefgğhıijklmnoöprsştuüvyzâîûqwx";
  const std::u32string upper = U"ABCÇDEFGĞHIİJKLMNOÖPRSŞTUÜVYZÂÎÛQWX";
  REQUIRE(lower.size() == upper.size());
  for (size_t i = 0; i < lower.size(); ++i) {
    CAPTURE(i);
    CHECK(uint32_t(LowerTr(upper[i])) == uint32_t(lower[i]));
    CHECK(uint32_t(UpperTr(lower[i])) == uint32_t(upper[i]));
    CHECK(uint32_t(LowerTr(lower[i])) == uint32_t(lower[i]));
    CHECK(uint32_t(UpperTr(upper[i])) == uint32_t(upper[i]));
  }
}

TEST_CASE("case conversion leaves everything else alone") {
  // The ASCII neighbors of the letters, a Latin letter outside our table, an emoji and the largest value.
  for (char32_t cp : {U'0', U'@', U'[', U'`', U'{', U'\'', U'é', U'É', U'👍', char32_t(0xFFFFFFFF)}) {
    CAPTURE(uint32_t(cp));
    CHECK(uint32_t(LowerTr(cp)) == uint32_t(cp));
    CHECK(uint32_t(UpperTr(cp)) == uint32_t(cp));
  }
}

TEST_CASE("a string is lowercased with the Turkish rules") {
  CHECK(LowerTr("IŞIK İĞNE") == "ışık iğne");
  CHECK(LowerTr("ÇŞĞÖÜÂÎÛ 16GB 👍") == "çşğöüâîû 16gb 👍");
  CHECK(LowerTr("") == "");
}

TEST_CASE("lowercasing a string also cleans it like Decode") {
  CHECK(LowerTr("I\u0307S\u0327") == "iş");
  CHECK(LowerTr("i\u0307stanbul") == "istanbul");  // what Unicode lowercasing makes of İstanbul
  CHECK(LowerTr("TBMM’NİN") == "tbmm'nin");
  CHECK(LowerTr("KA\u00ADLEM") == "kalem");
  CHECK(LowerTr("A\xFF" "B") == "ab");
}

TEST_CASE("a letter and its combining mark become one character that covers both units") {
  for (const Composition& c : kCompositions) {
    CAPTURE(uint32_t(c.composed));
    const std::vector<Char> chars = Decode(Encode(std::u32string{U'x', c.base, c.mark, U'y'}));
    REQUIRE(chars.size() == 3);
    CheckChar(chars[0], U'x', 0, 1);
    CheckChar(chars[1], c.composed, 1, 3);
    CheckChar(chars[2], U'y', 3, 4);
  }
}

TEST_CASE("a precomposed letter covers one unit") {
  const std::vector<Char> chars = Decode("şİ");
  REQUIRE(chars.size() == 2);
  CheckChar(chars[0], U'ş', 0, 1);
  CheckChar(chars[1], U'İ', 1, 2);
}

TEST_CASE("a combining mark outside the table stays a separate character") {
  CHECK(Encode(Decode("e\u0301")) == "e\u0301");  // a pair that Turkish does not have
  CHECK(Encode(Decode("\u0327s")) == "\u0327s");  // nothing before the mark
  CHECK(Encode(Decode("s\u0327\u0327")) == "ş\u0327");
}

TEST_CASE("positions are UTF-16 units of the original text") {
  const std::vector<Char> chars = Decode("👍a");
  REQUIRE(chars.size() == 2);
  CheckChar(chars[0], U'👍', 0, 2);
  CheckChar(chars[1], U'a', 2, 3);

  // The last character of one unit and the first of two.
  const std::vector<Char> edge = Decode("\uFFFF\U00010000a");
  REQUIRE(edge.size() == 3);
  CheckChar(edge[0], 0xFFFF, 0, 1);
  CheckChar(edge[1], 0x10000, 1, 3);
  CheckChar(edge[2], U'a', 3, 4);
}

TEST_CASE("invisible characters are dropped but still count in the positions") {
  for (const char* invisible : {"\u00AD", "\u200B", "\u200C", "\u200D", "\uFEFF"}) {
    CAPTURE(invisible);
    const std::vector<Char> chars = Decode(std::string(invisible) + "a" + invisible + invisible + "b" + invisible);
    REQUIRE(chars.size() == 2);
    CheckChar(chars[0], U'a', 1, 2);
    CheckChar(chars[1], U'b', 4, 5);
  }
}

TEST_CASE("the neighbors of the invisible characters are kept") {
  for (const char* text : {"\u00AC", "\u00AE", "\u200A", "\u200E", "\uFEFE"}) CHECK(Encode(Decode(text)) == text);
}

TEST_CASE("an invisible character does not prevent composition") {
  const std::vector<Char> chars = Decode("s\u200B\u0327a");
  REQUIRE(chars.size() == 2);
  CheckChar(chars[0], U'ş', 0, 3);
  CheckChar(chars[1], U'a', 3, 4);
}

TEST_CASE("broken UTF-8 is skipped and takes no position") {
  const std::string_view broken[] = {
      "\xFF",              // never valid
      "\x80",              // continuation byte without a start
      "\xC5",              // truncated: two, three and four bytes
      "\xE2\x82",
      "\xF0\x9F\x91",
      "\xC0\xAF",          // overlong: two, three and four bytes
      "\xC1\xBF",
      "\xE0\x9F\xBF",
      "\xF0\x8F\xBF\xBF",
      "\xED\xA0\x80",      // the first and the last surrogate
      "\xED\xBF\xBF",
      "\xF4\x90\x80\x80",  // above U+10FFFF
      "\xF8\x88\x80\x80\x80",
  };
  for (std::string_view bad : broken) {
    CAPTURE(bad.size());
    CAPTURE(int(uint8_t(bad[0])));
    const std::vector<Char> chars = Decode("a" + std::string(bad) + "b" + std::string(bad));
    REQUIRE(chars.size() == 2);
    CheckChar(chars[0], U'a', 0, 1);
    CheckChar(chars[1], U'b', 1, 2);
    CHECK(Decode(bad).empty());
  }
}

TEST_CASE("a character right after a truncated one is not lost") {
  const std::vector<Char> chars = Decode("\xF0\x9F\x91ş");
  REQUIRE(chars.size() == 1);
  CheckChar(chars[0], U'ş', 0, 1);
}

TEST_CASE("the first and last character of every UTF-8 length survive") {
  for (char32_t cp : {0x0, 0x7F, 0x80, 0x7FF, 0x800, 0xD7FF, 0xE000, 0xFFFF, 0x10000, 0x10FFFF}) {
    CAPTURE(uint32_t(cp));
    const std::vector<Char> chars = Decode(wrenvox::Encode(&cp, 1));
    REQUIRE(chars.size() == 1);
    CheckChar(chars[0], cp, 0, cp < 0x10000 ? 1 : 2);
  }
}

TEST_CASE("curly apostrophes become straight ones") {
  for (const char* text : {"a’b", "a‘b", "aʼb", "a'b"}) {
    CAPTURE(text);
    const std::vector<Char> chars = Decode(text);
    REQUIRE(chars.size() == 3);
    CheckChar(chars[1], U'\'', 1, 2);
    CheckChar(chars[2], U'b', 2, 3);
  }
}

TEST_CASE("Encode writes UTF-8 and is the inverse of Decode") {
  CHECK(Encode(U"aş€👍") == "a\xC5\x9F\xE2\x82\xAC\xF0\x9F\x91\x8D");
  for (const char* text : {"", "abc 123", "ığüşöç İĞÜŞÖÇ âîû", "₺150 €", "👍 200 m"}) {
    CHECK(Encode(Decode(text)) == text);
  }
  CHECK(wrenvox::Encode(nullptr, 0) == "");
}

TEST_CASE("Encode skips values that are not characters") {
  CHECK(Encode(std::u32string{U'a', 0xD800, 0xDFFF, 0x110000, 0xFFFFFFFF, U'b'}) == "ab");
}

TEST_CASE("random bytes do not crash and give ordered positions") {
  std::mt19937 random(1);
  std::string bytes(10000, '\0');
  for (char& byte : bytes) byte = char(random() & 0xFF);
  int previous_end = 0;
  bool ordered = true;
  const std::vector<Char> chars = Decode(bytes);
  for (const Char& c : chars) {
    ordered = ordered && c.begin >= previous_end && c.end > c.begin;
    previous_end = c.end;
  }
  CHECK(ordered);
  CHECK(!chars.empty());
  CHECK(Encode(Decode(Encode(chars))) == Encode(chars));
}
