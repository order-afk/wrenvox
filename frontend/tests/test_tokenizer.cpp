#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include "doctest.h"

#include <chrono>
#include <random>
#include <string>
#include <string_view>
#include <vector>

#include "tokenizer.h"

using namespace wrenvox;

namespace {

const char* Name(Kind kind) {
  switch (kind) {
    case Kind::Word: return "Word";
    case Kind::Number: return "Number";
    case Kind::Punct: return "Punct";
    case Kind::Symbol: return "Symbol";
    case Kind::Url: return "Url";
    case Kind::Email: return "Email";
  }
  return "?";
}

// One line for all tokens: `Number[15:30]+da 0-8`. A leading _ means space_before.
std::string Show(std::string_view text) {
  std::string out;
  for (const Token& t : Tokenize(text)) {
    if (!out.empty()) out += " | ";
    if (t.space_before) out += "_";
    out += std::string(Name(t.kind)) + "[" + t.text + "]";
    if (!t.suffix.empty()) out += "+" + t.suffix;
    out += " " + std::to_string(t.begin) + "-" + std::to_string(t.end);
  }
  return out;
}

struct Row {
  const char* input;
  const char* tokens;
};

template <size_t N>
void CheckRows(const Row (&rows)[N]) {
  for (const Row& row : rows) {
    CAPTURE(row.input);
    CHECK(Show(row.input) == row.tokens);
  }
}

}  // namespace

TEST_CASE("the table of the plan") {
  CheckRows({
      {"15:30'da", "Number[15:30]+da 0-8"},
      {"15:30’da", "Number[15:30]+da 0-8"},
      {"İstanbul'a", "Word[İstanbula] 0-10"},
      {"TBMM'nin", "Word[TBMM]+nin 0-8"},
      {"16GB", "Number[16] 0-2 | Word[GB] 2-4"},
      {"D-100", "Word[D] 0-1 | Symbol[-] 1-2 | Number[100] 2-5"},
      {"1.250,75 TL", "Number[1.250,75] 0-8 | _Word[TL] 9-11"},
      {"yıl 1990.", "Word[yıl] 0-3 | _Number[1990] 4-8 | Punct[.] 8-9"},
      {"https://www.trt.net.tr/haber", "Url[https://www.trt.net.tr/haber] 0-28"},
      {"ali.veli@ornek.com", "Email[ali.veli@ornek.com] 0-18"},
  });
}

TEST_CASE("the suffix is split off after a digit, a unit and an all-caps abbreviation") {
  CheckRows({
      {"15.30'da", "Number[15.30]+da 0-8"},
      {"1923'te", "Number[1923]+te 0-7"},
      {"%3,5'i", "Symbol[%] 0-1 | Number[3,5]+i 1-6"},
      {"E-5'ten", "Word[E] 0-1 | Symbol[-] 1-2 | Number[5]+ten 2-7"},
      {"1.500 TL'ye", "Number[1.500] 0-5 | _Word[TL]+ye 6-11"},
      {"ABD’ye", "Word[ABD]+ye 0-6"},
      {"TBMM'NİN", "Word[TBMM]+NİN 0-8"},
      {"İETT'nin", "Word[İETT]+nin 0-8"},
      {"NATO'ya", "Word[NATO]+ya 0-7"},
      {"A'dan Z'ye", "Word[A]+dan 0-5 | _Word[Z]+ye 6-10"},
      {"24°C'de", "Number[24] 0-2 | Symbol[°] 2-3 | Word[C]+de 3-7"},
      {"16GB'lık", "Number[16] 0-2 | Word[GB]+lık 2-8"},
      {"150 ₺'ye", "Number[150] 0-3 | _Symbol[₺]+ye 4-8"},
      {"5$'a", "Number[5] 0-1 | Symbol[$]+a 1-4"},
      {"5€'ya", "Number[5] 0-1 | Symbol[€]+ya 1-5"},
  });
}

TEST_CASE("every unit of the plan gives its suffix away") {
  // The initial set of units.tsv in Task 4. °C is two tokens and is tested above.
  for (std::string unit : {"m", "km", "cm", "mm", "kg", "g", "L", "ml", "sa", "dk", "sn", "TL", "GB", "MB", "kW"}) {
    CAPTURE(unit);
    const std::vector<Token> tokens = Tokenize("5 " + unit + "'de");
    REQUIRE(tokens.size() == 2);
    CHECK(tokens[1].kind == Kind::Word);
    CHECK(tokens[1].text == unit);
    CHECK(tokens[1].suffix == "de");
  }
}

TEST_CASE("short symbols without a vowel count as units, however they are written") {
  CheckRows({
      {"10 Km'lik", "Number[10] 0-2 | _Word[Km]+lik 3-9"},
      {"5 kWh'lik", "Number[5] 0-1 | _Word[kWh]+lik 2-9"},
  });
}

TEST_CASE("names keep their suffix and lose the apostrophe") {
  CheckRows({
      {"WhatsApp'tan", "Word[WhatsApptan] 0-12"},
      {"Google'da", "Word[Googleda] 0-9"},
      {"iPhone’u", "Word[iPhoneu] 0-8"},
      {"Kur'an'ı", "Word[Kuranı] 0-8"},
      {"Sa'dan", "Word[Sadan] 0-6"},
      {"Lynch'in", "Word[Lynchin] 0-8"},
      {"Wi-Fi'ye", "Word[Wi] 0-2 | Symbol[-] 2-3 | Word[Fiye] 3-8"},
  });
}

TEST_CASE("an apostrophe inside a contraction or a foreign name does not start a suffix") {
  CheckRows({
      {"N'aber", "Word[Naber] 0-6"},
      {"n'oldu", "Word[noldu] 0-6"},
      {"O'Neill'e", "Word[ONeille] 0-9"},
      {"O'nun", "Word[O]+nun 0-5"},
  });
}

TEST_CASE("an apostrophe that does not join two letters is punctuation") {
  CheckRows({
      {"'ev'", "Punct['] 0-1 | Word[ev] 1-3 | Punct['] 3-4"},
      {"‘TBMM’ de", "Punct['] 0-1 | Word[TBMM] 1-5 | Punct['] 5-6 | _Word[de] 7-9"},
      {"5' 3", "Number[5] 0-1 | Punct['] 1-2 | _Number[3] 3-4"},
      {"5'3", "Number[5] 0-1 | Punct['] 1-2 | Number[3] 2-3"},
      {"TL''ye", "Word[TL] 0-2 | Punct['] 2-3 | Punct['] 3-4 | Word[ye] 4-6"},
      {"TL'ye'de", "Word[TL]+ye 0-5 | Punct['] 5-6 | Word[de] 6-8"},
      {"'", "Punct['] 0-1"},
  });
}

TEST_CASE("letters and digits are separate tokens") {
  CheckRows({
      {"A4", "Word[A] 0-1 | Number[4] 1-2"},
      {"3D", "Number[3] 0-1 | Word[D] 1-2"},
      {"A4'e", "Word[A] 0-1 | Number[4]+e 1-4"},
      {"3'e5", "Number[3]+e 0-3 | Number[5] 3-4"},
  });
}

TEST_CASE("a separator belongs to a number only between two digits") {
  CheckRows({
      {"12.05.2026", "Number[12.05.2026] 0-10"},
      {"2. çıkış", "Number[2] 0-1 | Punct[.] 1-2 | _Word[çıkış] 3-8"},
      {"3,5 km", "Number[3,5] 0-3 | _Word[km] 4-6"},
      {"5, 6", "Number[5] 0-1 | Punct[,] 1-2 | _Number[6] 3-4"},
      {".5", "Punct[.] 0-1 | Number[5] 1-2"},
      {"1..2", "Number[1] 0-1 | Punct[.] 1-2 | Punct[.] 2-3 | Number[2] 3-4"},
      {"14:00:", "Number[14:00] 0-5 | Punct[:] 5-6"},
      {"10-15 dakika", "Number[10] 0-2 | Symbol[-] 2-3 | Number[15] 3-5 | _Word[dakika] 6-12"},
      {"0532 123", "Number[0532] 0-4 | _Number[123] 5-8"},
  });
}

TEST_CASE("units, symbols and abbreviations") {
  CheckRows({
      {"200 m", "Number[200] 0-3 | _Word[m] 4-5"},
      {"100 km/sa", "Number[100] 0-3 | _Word[km] 4-6 | Symbol[/] 6-7 | Word[sa] 7-9"},
      {"-5°C", "Symbol[-] 0-1 | Number[5] 1-2 | Symbol[°] 2-3 | Word[C] 3-4"},
      {"%20'si", "Symbol[%] 0-1 | Number[20]+si 1-6"},
      {"₺150", "Symbol[₺] 0-1 | Number[150] 1-4"},
      {"No: 12/3", "Word[No] 0-2 | Punct[:] 2-3 | _Number[12] 4-6 | Symbol[/] 6-7 | Number[3] 7-8"},
      {"Doç. Dr.", "Word[Doç] 0-3 | Punct[.] 3-4 | _Word[Dr] 5-7 | Punct[.] 7-8"},
      {"M.Ö.", "Word[M] 0-1 | Punct[.] 1-2 | Word[Ö] 2-3 | Punct[.] 3-4"},
      {"Ali & Veli", "Word[Ali] 0-3 | _Symbol[&] 4-5 | _Word[Veli] 6-10"},
  });
}

TEST_CASE("punctuation is one token per character") {
  CheckRows({
      {"Geldin mi?!", "Word[Geldin] 0-6 | _Word[mi] 7-9 | Punct[?] 9-10 | Punct[!] 10-11"},
      {"“ev” (a); b…", "Punct[“] 0-1 | Word[ev] 1-3 | Punct[”] 3-4 | _Punct[(] 5-6 | Word[a] 6-7 | Punct[)] 7-8 | "
                       "Punct[;] 8-9 | _Word[b] 10-11 | Punct[…] 11-12"},
  });
}

TEST_CASE("web addresses end before the punctuation of the sentence") {
  CheckRows({
      {"https://example.com.", "Url[https://example.com] 0-19 | Punct[.] 19-20"},
      {"(www.trt.net.tr)", "Punct[(] 0-1 | Url[www.trt.net.tr] 1-15 | Punct[)] 15-16"},
      {"HTTP://Ornek.com/a?b=1, x", "Url[HTTP://Ornek.com/a?b=1] 0-22 | Punct[,] 22-23 | _Word[x] 24-25"},
      {"www.trt.net.tr'ye", "Url[www.trt.net.tr] 0-14 | Punct['] 14-15 | Word[ye] 15-17"},
      {"www.", "Word[www] 0-3 | Punct[.] 3-4"},
      {"https://", "Word[https] 0-5 | Punct[:] 5-6 | Symbol[/] 6-7 | Symbol[/] 7-8"},
  });
}

TEST_CASE("a web address without a prefix ends in a domain that is well known") {
  CheckRows({
      {"ornek.com", "Url[ornek.com] 0-9"},
      {"ORNEK.COM'a", "Url[ORNEK.COM] 0-9 | Punct['] 9-10 | Word[a] 10-11"},
      {"BILGI.INFO", "Url[BILGI.INFO] 0-10"},
      {"(a1-b.com.tr).", "Punct[(] 0-1 | Url[a1-b.com.tr] 1-12 | Punct[)] 12-13 | Punct[.] 13-14"},
      {"3dornek.net", "Url[3dornek.net] 0-11"},
      {"ornek.com/a?b=1, x", "Url[ornek.com/a?b=1] 0-15 | Punct[,] 15-16 | _Word[x] 17-18"},
      {"ornek.com:8080/a", "Url[ornek.com:8080/a] 0-16"},
      {"ornek.com: x", "Url[ornek.com] 0-9 | Punct[:] 9-10 | _Word[x] 11-12"},
      {"ornek.com.Sonra", "Url[ornek.com] 0-9 | Punct[.] 9-10 | Word[Sonra] 10-15"},
      // A space is missing here. A domain is never written like this.
      {"Bitti.Net", "Word[Bitti] 0-5 | Punct[.] 5-6 | Word[Net] 6-9"},
      {"ornek.comda", "Word[ornek] 0-5 | Punct[.] 5-6 | Word[comda] 6-11"},
      {"ornek.xyz", "Word[ornek] 0-5 | Punct[.] 5-6 | Word[xyz] 6-9"},
      {"5.com", "Number[5] 0-1 | Punct[.] 1-2 | Word[com] 2-5"},
      {".com", "Punct[.] 0-1 | Word[com] 1-4"},
      {"ornek..com", "Word[ornek] 0-5 | Punct[.] 5-6 | Punct[.] 6-7 | Word[com] 7-10"},
      {"a.com@", "Word[a] 0-1 | Punct[.] 1-2 | Word[com] 2-5 | Symbol[@] 5-6"},
  });
}

TEST_CASE("email addresses") {
  CheckRows({
      {"ali@ornek.com.", "Email[ali@ornek.com] 0-13 | Punct[.] 13-14"},
      {"<a_b-1@x-y.com.tr>", "Symbol[<] 0-1 | Email[a_b-1@x-y.com.tr] 1-17 | Symbol[>] 17-18"},
      {"_ali@ornek.com", "Email[_ali@ornek.com] 0-14"},
      {"5ali@ornek.com'a", "Email[5ali@ornek.com] 0-14 | Punct['] 14-15 | Word[a] 15-16"},
      {"@ali", "Symbol[@] 0-1 | Word[ali] 1-4"},
      {"ali@ornek", "Word[ali] 0-3 | Symbol[@] 3-4 | Word[ornek] 4-9"},
      {"3@2.5", "Number[3] 0-1 | Symbol[@] 1-2 | Number[2.5] 2-5"},
  });
}

TEST_CASE("positions are UTF-16 units of the original text") {
  CheckRows({
      {"👍 200 m", "Symbol[👍] 0-2 | _Number[200] 3-6 | _Word[m] 7-8"},
      {"s\u0327eker i\u0307yi", "Word[şeker] 0-6 | _Word[iyi] 7-11"},
      {"I\u0307stanbul'a", "Word[İstanbula] 0-11"},
      {"ka\u00ADlem 1\u200B5", "Word[kalem] 0-6 | _Number[15] 7-10"},
  });
}

TEST_CASE("foreign letters belong to the word, other scripts are symbols") {
  CheckRows({
      {"café e\u0301", "Word[café] 0-4 | _Word[e\u0301] 5-7"},
      {"3×4", "Number[3] 0-1 | Symbol[×] 1-2 | Number[4] 2-3"},
      {"я", "Symbol[я] 0-1"},
      {"\u0301", "Symbol[\u0301] 0-1"},
  });
}

TEST_CASE("texts without words") {
  CheckRows({
      {"", ""},
      {" \t\r\n\u00A0\u2003\u202F\u3000", ""},
      {"👍👍", "Symbol[👍] 0-2 | Symbol[👍] 2-4"},
      {"\xFF\xC5", ""},
  });
}

TEST_CASE("every kind of space separates and sets space_before") {
  for (const char* space : {" ", "\t", "\n", "\r\n", "\u00A0", "\u2009", "\u2028", "\u202F", "\u3000"}) {
    CAPTURE(space);
    const std::vector<Token> tokens = Tokenize(std::string(space) + "5" + space + "m");
    REQUIRE(tokens.size() == 2);
    CHECK(tokens[0].space_before);
    CHECK(tokens[1].space_before);
  }
}

TEST_CASE("broken UTF-8 is skipped") {
  CheckRows({
      {"a\xFF" "b 1\xC5" "2", "Word[ab] 0-2 | _Number[12] 3-5"},
      {"TBMM\xE2\x80'nin", "Word[TBMM]+nin 0-8"},
  });
}

TEST_CASE("random input does not crash and gives ordered tokens") {
  // Pieces that reach every branch, mixed with raw bytes.
  const char* pieces[] = {"a", "N", "TL", "sa", "5", "'", "’", ".", ",", ":", "-", "@", "/", " ", "www.", "https://",
                          "ş", "\u0327", "₺", "👍", "\u200B", "_", "com", ".com", "\xFF", "\xF0\x9F"};
  std::mt19937 random(1);
  bool valid = true;
  for (int round = 0; round < 2000; ++round) {
    std::string text;
    for (int i = 0; i < 30; ++i) {
      const uint32_t pick = random() % 30;
      if (pick < std::size(pieces)) {
        text += pieces[pick];
      } else {
        text += char(random() & 0xFF);
      }
    }
    int previous_end = 0;
    for (const Token& t : Tokenize(text)) {
      valid = valid && t.begin >= previous_end && t.end > t.begin && !t.text.empty();
      // The gap between two tokens is the space.
      valid = valid && (t.space_before ? t.begin > previous_end || previous_end == 0 : true);
      previous_end = t.end;
    }
  }
  CHECK(valid);
  CHECK(Tokenize("a").size() == 1);
}

TEST_CASE("long input without spaces takes linear time") {
  // Each unit restarts the search for an email address or a web address, which must not scan the whole rest again.
  for (std::string unit : {"a", "5", "a.", "a@", "a@b.", "a'", "www.", "https://", "1.", "👍", "'", "a@b.5",
                           "a.com.", "a.com,", "a.com/'", "a-", "com.@"}) {
    CAPTURE(unit);
    std::string text;
    while (text.size() < 200000) text += unit;
    const auto start = std::chrono::steady_clock::now();
    CHECK(!Tokenize(text).empty());
    CHECK(std::chrono::steady_clock::now() - start < std::chrono::seconds(2));
  }
}
