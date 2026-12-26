#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include "doctest.h"

#include <cstdint>
#include <fstream>
#include <limits>
#include <random>
#include <string>
#include <string_view>
#include <vector>

#include "numbers.h"
#include "text.h"

using namespace wrenvox;

namespace {

constexpr uint64_t kTrillion = 1000000000000;

struct Row {
  uint64_t number;
  std::string cardinal, ordinal;
};

// Lines of the form "<number> | <cardinal> | <ordinal>". Lines that start with # are comments.
std::vector<Row> ReadGolden() {
  std::ifstream file(GOLDEN_DIR "/turkish_numbers.txt");
  std::vector<Row> rows;
  const std::string separator = " | ";
  for (std::string line; std::getline(file, line);) {
    if (line.empty() || line[0] == '#') continue;
    const size_t first = line.find(separator), second = line.rfind(separator);
    REQUIRE(first != std::string::npos);
    REQUIRE(second > first);
    const size_t cardinal = first + separator.size();
    rows.push_back({std::stoull(line.substr(0, first)), line.substr(cardinal, second - cardinal),
                    line.substr(second + separator.size())});
  }
  return rows;
}

}  // namespace

TEST_CASE("every golden row matches") {
  const std::vector<Row> rows = ReadGolden();
  CHECK(rows.size() == 23);
  for (const Row& row : rows) {
    CAPTURE(row.number);
    CHECK(Cardinal(row.number) == row.cardinal);
    CHECK(Ordinal(row.number) == row.ordinal);
  }
}

TEST_CASE("one is silent before bin only") {
  CHECK(Cardinal(1000) == "bin");
  CHECK(Cardinal(1001) == "bin bir");
  CHECK(Cardinal(1000000) == "bir milyon");
  CHECK(Cardinal(1001000) == "bir milyon bin");
  CHECK(Cardinal(21000) == "yirmi bir bin");
  CHECK(Cardinal(101000) == "yüz bir bin");
}

TEST_CASE("a cardinal uses every digit, ten and scale") {
  CHECK(Cardinal(0) == "sıfır");
  CHECK(Cardinal(57) == "elli yedi");
  CHECK(Cardinal(38) == "otuz sekiz");
  CHECK(Cardinal(79) == "yetmiş dokuz");
  CHECK(Cardinal(85) == "seksen beş");
  CHECK(Cardinal(999999999999) ==
        "dokuz yüz doksan dokuz milyar dokuz yüz doksan dokuz milyon "
        "dokuz yüz doksan dokuz bin dokuz yüz doksan dokuz");
}

TEST_CASE("numbers above a trillion are read digit by digit") {
  CHECK(Cardinal(kTrillion) == "bir trilyon");
  CHECK(Cardinal(kTrillion + 1) == "bir sıfır sıfır sıfır sıfır sıfır sıfır sıfır sıfır sıfır sıfır sıfır bir");
  CHECK(Cardinal(12345678901234) == "bir iki üç dört beş altı yedi sekiz dokuz sıfır bir iki üç dört");
  CHECK(Ordinal(12345678901234) == "bir iki üç dört beş altı yedi sekiz dokuz sıfır bir iki üç dördüncü");
  CHECK(Cardinal(std::numeric_limits<uint64_t>::max()) == SpellDigits("18446744073709551615"));
}

TEST_CASE("ordinals follow vowel harmony, drop the vowel after a vowel and soften dört") {
  CHECK(Ordinal(2) == "ikinci");
  CHECK(Ordinal(4) == "dördüncü");
  CHECK(Ordinal(5) == "beşinci");
  CHECK(Ordinal(6) == "altıncı");
  CHECK(Ordinal(7) == "yedinci");
  CHECK(Ordinal(8) == "sekizinci");
  CHECK(Ordinal(20) == "yirminci");
  CHECK(Ordinal(24) == "yirmi dördüncü");
  CHECK(Ordinal(30) == "otuzuncu");
  CHECK(Ordinal(50) == "ellinci");
  CHECK(Ordinal(70) == "yetmişinci");
  CHECK(Ordinal(80) == "sekseninci");
  CHECK(Ordinal(90) == "doksanıncı");
  CHECK(Ordinal(1000) == "bininci");
}

TEST_CASE("digits are spelled one by one") {
  CHECK(SpellDigits("0123456789") == "sıfır bir iki üç dört beş altı yedi sekiz dokuz");
  CHECK(SpellDigits("007") == "sıfır sıfır yedi");
  CHECK(SpellDigits("") == "");
  CHECK(SpellDigits("-1a2 ş\xFF") == "bir iki");
  CHECK(SpellDigits("ş") == "");
}

TEST_CASE("a fraction speaks its leading zeros and reads the rest as one number") {
  CHECK(Fraction("05") == "sıfır beş");
  CHECK(Fraction("14") == "on dört");
  CHECK(Fraction("5") == "beş");
  CHECK(Fraction("50") == "elli");
  CHECK(Fraction("0") == "sıfır");
  CHECK(Fraction("00") == "sıfır sıfır");
  CHECK(Fraction("0014") == "sıfır sıfır on dört");
  CHECK(Fraction("") == "");
  CHECK(Fraction("x0y5") == "sıfır beş");
}

TEST_CASE("a long fraction is read digit by digit") {
  CHECK(Fraction("1000000000000") == "bir trilyon");
  CHECK(Fraction("01000000000001") == SpellDigits("01000000000001"));
  // One more than uint64_t can hold: must not wrap around to 0.
  CHECK(Fraction("18446744073709551616") == SpellDigits("18446744073709551616"));
  CHECK(Fraction(std::string(5000, '9')) == SpellDigits(std::string(5000, '9')));
}

TEST_CASE("dört softens before a vowel") {
  CHECK(AttachSuffix("dört", "e") == "dörde");
  CHECK(AttachSuffix("yirmi dört", "ü") == "yirmi dördü");
  CHECK(AttachSuffix("dört", "üncü") == "dördüncü");
  CHECK(AttachSuffix("dört", "er") == "dörder");
}

TEST_CASE("nothing else softens") {
  CHECK(AttachSuffix("dört", "te") == "dörtte");
  CHECK(AttachSuffix("dört", "") == "dört");
  CHECK(AttachSuffix("dört yüz", "e") == "dört yüze");
  CHECK(AttachSuffix("kırk", "a") == "kırka");
  CHECK(AttachSuffix("üç", "e") == "üçe");
  CHECK(AttachSuffix("altmış", "a") == "altmışa");
}

TEST_CASE("a suffix is attached as it was written") {
  CHECK(AttachSuffix("yirmi", "si") == "yirmisi");
  CHECK(AttachSuffix("yirmi üç", "te") == "yirmi üçte");
  CHECK(AttachSuffix("altı", "da") == "altıda");
  CHECK(AttachSuffix("bir", "de") == "birde");
  CHECK(AttachSuffix("yüz", "ce") == "yüzce");
}

TEST_CASE("d and c at the start of a suffix become t and ç after a voiceless consonant") {
  CHECK(AttachSuffix("üç", "de") == "üçte");
  CHECK(AttachSuffix("yirmi beş", "den") == "yirmi beşten");
  CHECK(AttachSuffix("dört", "de") == "dörtte");
  CHECK(AttachSuffix("kırk", "DA") == "kırkta");
  CHECK(AttachSuffix("altmış", "ca") == "altmışça");
  CHECK(AttachSuffix("üç", "lerde") == "üçlerde");  // only at the start
}

TEST_CASE("a suffix is lowercased and cleaned") {
  CHECK(AttachSuffix("dört", "Ü") == "dördü");
  CHECK(AttachSuffix("yirmi", "Sİ") == "yirmisi");
  CHECK(AttachSuffix("altmış", "I") == "altmışı");
  CHECK(AttachSuffix("dört", "u\u0308") == "dördü");
  CHECK(AttachSuffix("dört", "\u200Be") == "dörde");
  CHECK(AttachHarmonized("lira", "NİN", false) == "liranın");
}

TEST_CASE("a/e takes the frontness of the last vowel") {
  CHECK(AttachHarmonized("lira", "ye", false) == "liraya");
  CHECK(AttachHarmonized("metre", "de", false) == "metrede");
  CHECK(AttachHarmonized("metre", "da", false) == "metrede");
  CHECK(AttachHarmonized("kilo", "de", false) == "kiloda");
  CHECK(AttachHarmonized("ölçü", "da", false) == "ölçüde");
}

TEST_CASE("ı/i/u/ü also takes the rounding of the last vowel") {
  CHECK(AttachHarmonized("lira", "nin", false) == "liranın");
  CHECK(AttachHarmonized("kapı", "nin", false) == "kapının");
  CHECK(AttachHarmonized("metre", "nın", false) == "metrenin");
  CHECK(AttachHarmonized("taksi", "nın", false) == "taksinin");
  CHECK(AttachHarmonized("kilo", "nin", false) == "kilonun");
  CHECK(AttachHarmonized("kutu", "nin", false) == "kutunun");
  CHECK(AttachHarmonized("banliyö", "nin", false) == "banliyönün");
  CHECK(AttachHarmonized("ölçü", "nin", false) == "ölçünün");
  CHECK(AttachHarmonized("mekân", "i", false) == "mekânı");
  CHECK(AttachHarmonized("millî", "yı", false) == "millîyi");
  CHECK(AttachHarmonized("sükûn", "i", false) == "sükûnu");
}

TEST_CASE("every vowel of a suffix follows the one before it") {
  CHECK(AttachHarmonized("kilo", "lerin", false) == "kiloların");
  CHECK(AttachHarmonized("lira", "sinde", false) == "lirasında");
  CHECK(AttachHarmonized("metre", "sından", false) == "metresinden");
}

TEST_CASE("-ki and -ken never change") {
  CHECK(AttachHarmonized("lira", "deki", false) == "liradaki");
  CHECK(AttachHarmonized("lira", "dekiler", false) == "liradakiler");
  CHECK(AttachHarmonized("kilo", "yken", false) == "kiloyken");
}

TEST_CASE("d and t agree with the last sound of the word") {
  CHECK(AttachHarmonized("saat", "de", true) == "saatte");
  CHECK(AttachHarmonized("dolar", "ten", false) == "dolardan");
  CHECK(AttachHarmonized("metre", "te", false) == "metrede");
  for (const char* last : {"f", "s", "t", "k", "ç", "ş", "h", "p"}) {
    CAPTURE(last);
    CHECK(AttachHarmonized(std::string("e") + last, "de", false) == std::string("e") + last + "te");
  }
  for (const char* last : {"b", "c", "d", "g", "ğ", "j", "l", "m", "n", "r", "v", "y", "z"}) {
    CAPTURE(last);
    CHECK(AttachHarmonized(std::string("e") + last, "te", false) == std::string("e") + last + "de");
  }
  CHECK(AttachHarmonized("lira", "lıktan", false) == "liralıktan");  // only at the start of the suffix
}

TEST_CASE("c and ç agree with the last sound of the word") {
  CHECK(AttachHarmonized("saat", "ce", true) == "saatçe");
  CHECK(AttachHarmonized("saat", "ci", true) == "saatçi");
  CHECK(AttachHarmonized("kilovat", "ca", false) == "kilovatça");
  CHECK(AttachHarmonized("kilogram", "çe", false) == "kilogramca");
  CHECK(AttachHarmonized("lira", "ça", false) == "liraca");
}

TEST_CASE("the s of the possessive is dropped after a consonant") {
  CHECK(AttachHarmonized("kilogram", "si", false) == "kilogramı");
  CHECK(AttachHarmonized("kilogram", "sine", false) == "kilogramına");
  CHECK(AttachHarmonized("kilogram", "sini", false) == "kilogramını");
  CHECK(AttachHarmonized("kilogram", "sinde", false) == "kilogramında");
  CHECK(AttachHarmonized("kilogram", "sinden", false) == "kilogramından");
  CHECK(AttachHarmonized("kilogram", "sinin", false) == "kilogramının");
  CHECK(AttachHarmonized("kilogram", "siyle", false) == "kilogramıyla");
  CHECK(AttachHarmonized("kilogram", "sidir", false) == "kilogramıdır");
  CHECK(AttachHarmonized("saat", "si", true) == "saati");
  CHECK(AttachHarmonized("saat", "sinde", true) == "saatinde");
  CHECK(AttachHarmonized("dolar", "sı", false) == "doları");
  CHECK(AttachHarmonized("alkol", "sü", true) == "alkolü");
  CHECK(AttachHarmonized("lira", "si", false) == "lirası");
}

TEST_CASE("other suffixes keep their s after a consonant") {
  CHECK(AttachHarmonized("kilogram", "siz", false) == "kilogramsız");
  CHECK(AttachHarmonized("saat", "sız", true) == "saatsiz");
  CHECK(AttachHarmonized("kuruş", "suz", false) == "kuruşsuz");
  CHECK(AttachHarmonized("gün", "süz", false) == "günsüz");
  CHECK(AttachHarmonized("kilogram", "sizlik", false) == "kilogramsızlık");
  CHECK(AttachHarmonized("kilogram", "sin", false) == "kilogramsın");
  CHECK(AttachHarmonized("kilogram", "siniz", false) == "kilogramsınız");
  CHECK(AttachHarmonized("kilogram", "sa", false) == "kilogramsa");
}

TEST_CASE("y is dropped between two consonants") {
  CHECK(AttachHarmonized("kilogram", "yla", false) == "kilogramla");
  CHECK(AttachHarmonized("kilogram", "yle", false) == "kilogramla");
  CHECK(AttachHarmonized("saat", "yla", true) == "saatle");
  CHECK(AttachHarmonized("saat", "ydi", true) == "saatti");
  CHECK(AttachHarmonized("metre", "yla", false) == "metreyle");
}

TEST_CASE("y or n joins a word that ends in a vowel to a suffix that is a vowel or -In") {
  CHECK(AttachHarmonized("lira", "i", false) == "lirayı");
  CHECK(AttachHarmonized("metre", "e", false) == "metreye");
  CHECK(AttachHarmonized("kilo", "a", false) == "kiloya");
  CHECK(AttachHarmonized("ölçü", "ı", false) == "ölçüyü");
  CHECK(AttachHarmonized("metre", "in", false) == "metrenin");
  CHECK(AttachHarmonized("lira", "in", false) == "liranın");
  CHECK(AttachHarmonized("kilo", "un", false) == "kilonun");
  CHECK(AttachHarmonized("lira", "inki", false) == "liranınki");
  CHECK(AttachHarmonized("kilogram", "in", false) == "kilogramın");
}

TEST_CASE("y and n are dropped between a consonant and a vowel") {
  CHECK(AttachHarmonized("kilogram", "ye", false) == "kilograma");
  CHECK(AttachHarmonized("kilogram", "yi", false) == "kilogramı");
  CHECK(AttachHarmonized("kilogram", "nin", false) == "kilogramın");
  CHECK(AttachHarmonized("dolar", "nin", false) == "doların");
  CHECK(AttachHarmonized("kilogram", "de", false) == "kilogramda");
  CHECK(AttachHarmonized("lira", "yla", false) == "lirayla");
}

TEST_CASE("force_front selects the front vowels") {
  CHECK(AttachHarmonized("saat", "te", true) == "saatte");
  CHECK(AttachHarmonized("saat", "ta", true) == "saatte");
  CHECK(AttachHarmonized("saat", "lerin", true) == "saatlerin");
  CHECK(AttachHarmonized("saat", "ı", true) == "saati");
  CHECK(AttachHarmonized("alkol", "u", true) == "alkolü");
  CHECK(AttachHarmonized("saat", "te", false) == "saatta");
}

TEST_CASE("the word itself stays as it is") {
  CHECK(AttachHarmonized("Lira", "ye", false) == "Liraya");
  CHECK(AttachHarmonized("LİRA", "ye", false) == "LİRAya");
  CHECK(AttachHarmonized("yüz kilogram", "ye", false) == "yüz kilograma");
}

TEST_CASE("empty and malformed input does not crash") {
  CHECK(AttachSuffix("", "") == "");
  CHECK(AttachSuffix("", "e") == "e");
  CHECK(AttachSuffix("dört", "\xFF") == "dört");
  CHECK(AttachHarmonized("", "", false) == "");
  CHECK(AttachHarmonized("lira", "", false) == "lira");
  CHECK(AttachHarmonized("lira", "\xC5", false) == "lira");
  CHECK(AttachHarmonized("", "ye", false) == "ye");
  CHECK(AttachHarmonized("\xFF", "de", true) == "\xFF" "de");
  // Without a vowel or a letter to agree with, the suffix stays as written.
  CHECK(AttachHarmonized("km", "de", false) == "kmde");
  CHECK(AttachHarmonized("5", "ten", false) == "5ten");
  CHECK(AttachHarmonized("lira", "y", false) == "liray");
}

TEST_CASE("random bytes do not crash") {
  std::mt19937 random(1);
  for (int i = 0; i < 2000; ++i) {
    std::string word(random() % 12, '\0'), suffix(random() % 12, '\0');
    for (char& byte : word) byte = char(random() & 0xFF);
    for (char& byte : suffix) byte = char(random() & 0xFF);
    CHECK(AttachSuffix(word, suffix).compare(0, word.size(), word) == 0);
    CHECK(AttachHarmonized(word, suffix, i % 2 == 0).compare(0, word.size(), word) == 0);
    SpellDigits(word);
    Fraction(word);
  }
}
