// The public header comes first, so that this file does not build if the header needs another one.
#include "wrenvox/frontend.h"

#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include "doctest.h"

#include <algorithm>
#include <chrono>
#include <fstream>
#include <iterator>
#include <memory>
#include <random>
#include <string>
#include <string_view>
#include <vector>

#include "normalizer_testing.h"

using namespace wrenvox;

namespace {

const Frontend& TestFrontend() {
  static const std::unique_ptr<Frontend> frontend = [] {
    std::string error;
    std::unique_ptr<Frontend> loaded = Frontend::Load(DATA_DIR, &error);
    if (!loaded) FAIL(error);
    return loaded;
  }();
  return *frontend;
}

std::string Ipa(std::string_view text) { return ToIpa(TestFrontend().Process(text)); }

// The words with their ranges: `iki 0-3 | yüz 0-3`.
std::string Places(std::string_view text) {
  std::string out;
  for (const Word& word : TestFrontend().Process(text)) {
    if (!out.empty()) out += " | ";
    out += word.text + " " + std::to_string(word.begin) + "-" + std::to_string(word.end);
  }
  return out;
}

// One vowel is stressed if the word has any, only vowels are stressed or long, and no symbol is empty.
bool HasValidPhones(const Word& word) {
  int vowels = 0, stressed = 0;
  for (const Phone& phone : word.phones) {
    if (phone.symbol.empty() || (!phone.vowel && (phone.stressed || phone.is_long))) return false;
    vowels += phone.vowel;
    stressed += phone.stressed;
  }
  return stressed == (vowels > 0 ? 1 : 0);
}

// Reads the files of DATA_DIR, as an app reads its assets.
bool ReadTable(const std::string& name, std::string* content) {
  std::ifstream file(DATA_DIR "/" + name, std::ios::binary);
  if (!file) return false;
  content->assign(std::istreambuf_iterator<char>(file), {});
  return true;
}

}  // namespace

TEST_CASE("the words know their place in the original text") {
  CHECK(Places("200 m sonra") == "iki 0-3 | yüz 0-3 | metre 4-5 | sonra 6-11");
  // An emoji has two UTF-16 units.
  CHECK(Places("👍 200 m") == "iki 3-6 | yüz 3-6 | metre 7-8");
  // The order is the spoken one.
  CHECK(Places("Pil %20'de") == "Pil 0-3 | yüzde 4-5 | yirmide 5-10");
  // The s and its cedilla are one letter but two units.
  CHECK(Places("s\u0327u an") == "şu 0-3 | an 4-6");
}

TEST_CASE("without anything to say there are no words") {
  for (const char* text : {"", " ", " \t\r\n\u00A0", "👍", "👍🏽 🇹🇷\u200D❤\uFE0F", "?!", "\xFF\xC5"}) {
    CAPTURE(text);
    CHECK(TestFrontend().Process(text).empty());
    CHECK(TestFrontend().Normalize(text) == "");
    CHECK(Ipa(text) == "");
  }
  // This view has no memory behind it.
  CHECK(TestFrontend().Process(std::string_view()).empty());
}

TEST_CASE("a word knows the mark behind it") {
  const struct {
    const char* text;
    Boundary last;
  } rows[] = {
      {"Geldin mi?", Boundary::Question}, {"Geldin mi", Boundary::None},   {"Geldin,", Boundary::Comma},
      {"Geldin.", Boundary::Period},      {"Geldin!", Boundary::Exclamation}, {"Geldin mi? 👍", Boundary::Question},
  };
  for (const auto& row : rows) {
    CAPTURE(row.text);
    const std::vector<Word> words = TestFrontend().Process(row.text);
    REQUIRE(!words.empty());
    CHECK(words.back().after == row.last);
    for (size_t i = 0; i + 1 < words.size(); ++i) CHECK(words[i].after == Boundary::None);
  }

  const std::vector<Word> words = TestFrontend().Process("Dur! Sağa dön, devam et.");
  REQUIRE(words.size() == 5);
  CHECK(words[0].after == Boundary::Exclamation);
  CHECK(words[1].after == Boundary::None);
  CHECK(words[2].after == Boundary::Comma);
  CHECK(words[3].after == Boundary::None);
  CHECK(words[4].after == Boundary::Period);
}

TEST_CASE("a word has its phones with their flags") {
  const std::vector<Word> words = TestFrontend().Process("Dağ");
  REQUIRE(words.size() == 1);
  CHECK(words[0].text == "Dağ");
  REQUIRE(words[0].phones.size() == 2);
  const Phone &d = words[0].phones[0], &a = words[0].phones[1];
  CHECK(d.symbol == "d");
  CHECK_FALSE((d.vowel || d.is_long || d.stressed));
  CHECK(a.symbol == "a");
  CHECK((a.vowel && a.is_long && a.stressed));
}

TEST_CASE("ToIpa writes the stress before the vowel, the length behind it and the marks of Normalize") {
  const Row rows[] = {
      {"dağ", "dˈaː"},
      {"öğretmen", "øːɾetmˈen"},
      {"bence", "bˈendʒe"},
      {"200 m sonra", "icˈi jˈyz mˈetɾe sˈonɾa"},
      {"200 m sonra sağa dönün.", "icˈi jˈyz mˈetɾe sˈonɾa saˈa dønˈyn."},
      {"Geldin mi?", "ɟeldˈin mˈi?"},
      {"Dur! Kâr mı, zarar mı…", "dˈuɾ! cˈaːɾ mˈɯ, zaɾˈaɾ mˈɯ."},
      // The Turkish lowercase of the capitals.
      {"BENCE IŞIK", "bˈendʒe ɯʃˈɯk"},
      {"İstanbul'a", "istˈanbuɫa"},
  };
  for (const Row& row : rows) {
    CAPTURE(row.input);
    CHECK(Ipa(row.input) == row.expected);
  }
  CHECK(ToIpa({}) == "");
}

TEST_CASE("check-in does not sound like the verb with the same spelling") {
  CHECK(TestFrontend().Normalize("Check-in'den sonra sağa çekin.") == "çekinden sonra sağa çekin.");
  CHECK(Ipa("Check-in'den sonra sağa çekin.") == "tʃˈecinden sˈonɾa saˈa tʃecˈin.");
}

TEST_CASE("a word that nobody can pronounce has no phones and leaves no gap in ToIpa") {
  CHECK(TestFrontend().Normalize("Ankara - İzmir") == "Ankara - İzmir");
  const std::vector<Word> words = TestFrontend().Process("Ankara - İzmir");
  REQUIRE(words.size() == 3);
  CHECK(words[1].text == "-");
  CHECK(words[1].phones.empty());
  CHECK(ToIpa(words) == "ˈankaɾa ˈizmiɾ");

  // Its mark moves to the word before it, unless there is none or it has a mark of its own.
  CHECK(Ipa("Dur Я. Dön") == "dˈuɾ. dˈøn");
  CHECK(Ipa("Dur, Я. Dön") == "dˈuɾ, dˈøn");
  CHECK(Ipa("Я. Dön") == "dˈøn");
  CHECK(Ipa("Я.") == "");
}

TEST_CASE("Normalize and Process read the same words, and reading them again changes nothing") {
  const Row rows[] = {
      {"200 m sonra 2. çıkıştan çıkın.", "iki yüz metre sonra ikinci çıkıştan çıkın."},
      {"Saat 15:30’da D-100'de ol!", "Saat on beş otuzda de yüzde ol!"},
      {"Doç. Dr. Ayşe, TBMM 16GB'ı", "Doçent Doktor Ayşe, te be me me on altı gigabaytı"},
      {"www.trt.net.tr?", "te re te nokta net nokta te re?"},
  };
  for (const Row& row : rows) {
    CAPTURE(row.input);
    CHECK(TestFrontend().Normalize(row.input) == row.expected);
    CHECK(TestFrontend().Normalize(row.expected) == row.expected);
    // The phones follow from the reading alone, unless a word such as "check-in" has phones of its own or a suffix is
    // behind a spelled acronym.
    CHECK(Ipa(row.input) == Ipa(row.expected));
    std::string words;
    for (const Word& word : TestFrontend().Process(row.input)) words += word.text + " ";
    std::string expected = row.expected + " ";
    expected.erase(std::remove_if(expected.begin(), expected.end(),
                                  [](char c) { return std::string_view(",.?!").find(c) != std::string_view::npos; }),
                   expected.end());
    CHECK(words == expected);
  }
}

TEST_CASE("a suffix behind a spelled acronym leaves the stress on the last letter") {
  struct Acronym {
    std::string input, reading, phones;
  };
  const Acronym acronyms[] = {
      {"ATM'den", "a te meden", "ˈa tˈe mˈeden"},
      {"ATM’den", "a te meden", "ˈa tˈe mˈeden"},
      {"TBMM'nin 16GB'ı", "te be me menin on altı gigabaytı", "tˈe bˈe mˈe mˈenin ˈon aɫtˈɯ ɟiɡabajtˈɯ"},
      {"T.C.'nin", "te cenin", "tˈe dʒˈenin"},
      {"ABD'liler", "a be deliler", "ˈa bˈe dˈelileɾ"},
      // The names of these two letters are iks and çift ve.
      {"TBX'e", "te be ikse", "tˈe bˈe ˈicse"},
      {"TBW'ye", "te be çift veye", "tˈe bˈe tʃˈift vˈeje"},
      // The word behind it follows the rules again, and so does an acronym that is read as a word.
      {"ATM'den para", "a te meden para", "ˈa tˈe mˈeden paɾˈa"},
      {"ODTÜ'de", "odtüde", "odtydˈe"},
      {"ATM", "a te me", "ˈa tˈe mˈe"},
      // Written as it is spoken, nothing shows that it is an acronym.
      {"a te meden", "a te meden", "ˈa tˈe medˈen"},
  };
  for (const Acronym& row : acronyms) {
    CAPTURE(row.input);
    CHECK(TestFrontend().Normalize(row.input) == row.reading);
    CHECK(TestFrontend().Normalize(row.reading) == row.reading);
    CHECK(Ipa(row.input) == row.phones);
    for (const Word& word : TestFrontend().Process(row.input)) CHECK(HasValidPhones(word));
  }
}

TEST_CASE("a suffix behind any spoken letter name leaves the stress on the letter") {
  struct Letters {
    std::string input, reading, phones;
  };
  const Letters rows[] = {
      // An entry of lexicon.tsv that names the letters.
      {"BMW'ye", "be me veye", "bˈe mˈe vˈeje"},
      {"bmw’den", "be me veden", "bˈe mˈe vˈeden"},
      {"BMW", "be me ve", "bˈe mˈe vˈe"},
      // The entry for WC has no suffixes, so these two are spelled by letter_names.tsv.
      {"VW'ye", "ve çift veye", "vˈe tʃˈift vˈeje"},
      {"WC'de", "çift ve cede", "tʃˈift vˈe dʒˈede"},
      // The last part of an address.
      {"trt.net.tr'den", "te re te nokta net nokta te reden", "tˈe ɾˈe tˈe noktˈa nˈet noktˈa tˈe ɾˈeden"},
      {"https://www.trt.net.tr/haber'den", "te re te nokta net nokta te reden",
       "tˈe ɾˈe tˈe noktˈa nˈet noktˈa tˈe ɾˈeden"},
      {"ali@ornek.com.tr'ye", "ali et ornek nokta kom nokta te reye",
       "alˈi ˈet oɾnˈec noktˈa kˈom noktˈa tˈe ɾˈeje"},
      {"www.ornek.fr'den", "ornek nokta fe reden", "oɾnˈec noktˈa fˈe ɾˈeden"},
      {"www.ornek.bmw'ye", "ornek nokta be me veye", "oɾnˈec noktˈa bˈe mˈe vˈeje"},
      // A single letter.
      {"A'dan Z'ye", "adan zeye", "ˈadan zˈeje"},
      {"A’dan", "adan", "ˈadan"},
      {"A.'dan", "adan", "ˈadan"},
      {"Plan A'daki", "Plan adaki", "plˈan ˈadaci"},
      {"B'ye", "beye", "bˈeje"},
      {"E'den", "eden", "ˈeden"},
      {"X'ten", "iksten", "ˈicsten"},
      {"O'dan", "odan", "ˈodan"},
  };
  for (const Letters& row : rows) {
    CAPTURE(row.input);
    CHECK(TestFrontend().Normalize(row.input) == row.reading);
    CHECK(TestFrontend().Normalize(row.reading) == row.reading);
    CHECK(Ipa(row.input) == row.phones);
    for (const Word& word : TestFrontend().Process(row.input)) CHECK(HasValidPhones(word));
  }
}

TEST_CASE("a suffix behind a word that is not spelled takes the stress") {
  const Row rows[] = {
      {"ornek.com'dan", "oɾnˈec noktˈa komdˈan"},
      {"ornek.net'ten", "oɾnˈec noktˈa nettˈen"},
      {"ornek.org'a", "oɾnˈec noktˈa oɾɡˈa"},
      {"trt.com'dan", "tˈe ɾˈe tˈe noktˈa komdˈan"},  // only the last part counts
      {"ODTÜ'de", "odtydˈe"},
      {"İTÜ'ye", "ityjˈe"},
      {"WhatsApp'tan", "vatsaptˈan"},
      {"evden", "evdˈen"},
      {"adan", "adˈan"},
      // The pronoun "o" with a respectful capital, not the letter.
      {"O'nun", "onˈun"},
      {"O'na", "onˈa"},
      {"O'ndan", "ondˈan"},
  };
  for (const Row& row : rows) {
    CAPTURE(row.input);
    CHECK(Ipa(row.input) == row.expected);
  }
}

TEST_CASE("a stray combining mark does not make the reading unstable") {
  // The mark does not fit the letter that was written, but it fits the one that is spoken: ü and U+0302 are no letter,
  // but harmony turns the ü into i.
  const Row rows[] = {
      {"1'bİ\u0302", "birbî"},
      {"V'ü\u0302k", "veîk"},
      {"V'ü\u0307k", "veik"},
      {"TL'ç\u0327e", "liraça"},
  };
  for (const Row& row : rows) {
    CAPTURE(row.input);
    CHECK(TestFrontend().Normalize(row.input) == row.expected);
    CHECK(TestFrontend().Normalize(row.expected) == row.expected);
  }
}

// AddressSanitizer makes the code several times slower. That run checks the memory and the normal one the time.
#ifdef __SANITIZE_ADDRESS__
constexpr std::chrono::milliseconds kTimeLimit(2000);
#else
constexpr std::chrono::milliseconds kTimeLimit(100);
#endif

TEST_CASE("5,000 characters without a space take less than 100 ms") {
  using Clock = std::chrono::steady_clock;
  for (const std::string unit : {"a", "ğ", "K", "7", "'", "a."}) {
    CAPTURE(unit);
    std::string text;
    for (int i = 0; i < 5000; ++i) text += unit;
    // The fastest of three runs, because a busy machine can stop one of them for that long.
    Clock::duration normalize = Clock::duration::max(), process = Clock::duration::max();
    for (int run = 0; run < 3; ++run) {
      const Clock::time_point start = Clock::now();
      TestFrontend().Normalize(text);
      const Clock::time_point middle = Clock::now();
      ToIpa(TestFrontend().Process(text));
      normalize = std::min(normalize, middle - start);
      process = std::min(process, Clock::now() - middle);
    }
    CHECK(normalize < kTimeLimit);
    CHECK(process < kTimeLimit);
  }

  const std::vector<Word> words = TestFrontend().Process(std::string(5000, 'a'));
  REQUIRE(words.size() == 1);
  CHECK(words[0].end == 5000);
  CHECK(words[0].phones.size() == 5000);
}

TEST_CASE("10,000 random bytes do not crash it") {
  std::mt19937 random(1);
  for (int round = 0; round < 20; ++round) {
    CAPTURE(round);
    std::string text;
    for (int i = 0; i < 10000; ++i) text += char(random() & 0xFF);

    std::string normalized;
    REQUIRE_NOTHROW(normalized = TestFrontend().Normalize(text));
    CHECK(TestFrontend().Normalize(normalized) == normalized);

    std::vector<Word> words;
    REQUIRE_NOTHROW(words = TestFrontend().Process(text));
    REQUIRE(!words.empty());
    CHECK(std::all_of(words.begin(), words.end(), HasValidPhones));
    // A character has at least as many bytes as UTF-16 units.
    CHECK(std::all_of(words.begin(), words.end(), [&text](const Word& word) {
      return !word.text.empty() && 0 <= word.begin && word.begin < word.end && size_t(word.end) <= text.size();
    }));

    std::string ipa;
    REQUIRE_NOTHROW(ipa = ToIpa(words));
    CHECK(ipa.find("  ") == std::string::npos);
  }
}

TEST_CASE("Load names the file that is missing or broken") {
  std::string error;
  CHECK(Frontend::Load("/no/such/directory", &error) == nullptr);
  CHECK(error == "/no/such/directory/units.tsv: cannot read the file");
  CHECK(Frontend::Load("/no/such/directory", nullptr) == nullptr);

  // One of the first and one of the last files.
  for (const char* name : {"units.tsv", "place_names.tsv"}) {
    CAPTURE(name);
    const DataCopy copy;
    CHECK(Frontend::Load(copy.dir(), nullptr) != nullptr);
    copy.Write(name, "broken\n");
    CHECK(Frontend::Load(copy.dir(), &error) == nullptr);
    CHECK(error.find(std::string(name) + ":1: expected") != std::string::npos);
    copy.Remove(name);
    CHECK(Frontend::Load(copy.dir(), &error) == nullptr);
    CHECK(error == copy.dir() + "/" + name + ": cannot read the file");
    CHECK(Frontend::Load(copy.dir(), nullptr) == nullptr);
  }
}

TEST_CASE("Load leaves the error alone if it succeeds") {
  std::string error = "before";
  CHECK(Frontend::Load(DATA_DIR, &error) != nullptr);
  CHECK(error == "before");
}

TEST_CASE("the tables can come from a reader instead of a directory") {
  std::string error = "before";
  const std::unique_ptr<Frontend> frontend = Frontend::Load(ReadTable, &error);
  REQUIRE(frontend);
  CHECK(error == "before");

  const char* text = "200 m sonra 2. çıkıştan çıkın.";
  const std::vector<Word> words = frontend->Process(text), expected = TestFrontend().Process(text);
  REQUIRE(words.size() == 7);
  REQUIRE(words.size() == expected.size());
  for (size_t i = 0; i < words.size(); ++i) {
    CAPTURE(i);
    CHECK(words[i].text == expected[i].text);
    CHECK(words[i].begin == expected[i].begin);
    CHECK(words[i].end == expected[i].end);
    CHECK(words[i].after == expected[i].after);
  }
  CHECK(ToIpa(words) == ToIpa(expected));
}

TEST_CASE("Load names the table that a reader does not have or that is broken") {
  std::string error;
  const TableReader without_units = [](const std::string& name, std::string* content) {
    return name != "units.tsv" && ReadTable(name, content);
  };
  CHECK(Frontend::Load(without_units, &error) == nullptr);
  CHECK(error == "units.tsv: cannot read the file");
  CHECK(Frontend::Load(without_units, nullptr) == nullptr);

  const TableReader broken_units = [](const std::string& name, std::string* content) {
    if (name != "units.tsv") return ReadTable(name, content);
    *content = "metre\n";
    return true;
  };
  CHECK(Frontend::Load(broken_units, &error) == nullptr);
  CHECK(error == "units.tsv:1: expected 3 columns");
}
