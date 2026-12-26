#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include "doctest.h"

#include <chrono>
#include <filesystem>
#include <fstream>
#include <random>
#include <string>
#include <string_view>
#include <vector>

#include "normalizer.h"
#include "numbers.h"
#include "tokenizer.h"

using namespace wrenvox;

namespace {

const Data& TestData() {
  static const Data data = [] {
    std::string error;
    std::optional<Data> loaded = LoadData(DATA_DIR, &error);
    if (!loaded) FAIL(error);
    return *loaded;
  }();
  return data;
}

std::vector<Spoken> Read(std::string_view text) { return NormalizeTokens(Tokenize(text), TestData()); }

std::string Normalize(std::string_view text) { return Join(Read(text)); }

// The words with their ranges: `iki 0-3 | yüz 0-3`.
std::string Show(std::string_view text) {
  std::string out;
  for (const Spoken& word : Read(text)) {
    if (!out.empty()) out += " | ";
    out += word.text + " " + std::to_string(word.begin) + "-" + std::to_string(word.end);
  }
  return out;
}

struct Row {
  std::string input, expected;
};

const Row kPlanTable[] = {
    {"200 m sonra 2. çıkıştan çıkın.", "iki yüz metre sonra ikinci çıkıştan çıkın."},
    {"3,5 km devam edin.", "üç buçuk kilometre devam edin."},
    {"0,5 km", "yarım kilometre"},
    {"3,5 kilo", "üç virgül beş kilo"},
    {"2,05", "iki virgül sıfır beş"},
    {"1.500 TL'ye", "bin beş yüz liraya"},
    {"1.250,75 TL", "bin iki yüz elli lira yetmiş beş kuruş"},
    {"₺150", "yüz elli lira"},
    {"Saat 15:30'da", "Saat on beş otuzda"},
    {"Saat 15.30'da", "Saat on beş otuzda"},
    {"09:05", "dokuz sıfır beş"},
    {"14:00'te", "on dörtte"},
    {"12.05.2026", "on iki mayıs iki bin yirmi altı"},
    {"29 Ekim 1923'te", "yirmi dokuz Ekim bin dokuz yüz yirmi üçte"},
    {"%20'si", "yüzde yirmisi"},
    {"%3,5'i", "yüzde üç virgül beşi"},
    {"10-15 dakika", "on on beş dakika"},
    {"No: 12/3", "numara on iki bölü üç"},
    {"0532 123 45 67", "sıfır beş yüz otuz iki yüz yirmi üç kırk beş altmış yedi"},
    {"100 km/sa", "saatte yüz kilometre"},
    {"-5°C", "eksi beş derece"},
    {"24°C", "yirmi dört derece"},
    {"yıl 1990.", "yıl bin dokuz yüz doksan."},
    {"Sultan 2. Mehmet", "Sultan ikinci Mehmet"},
    {"Saat 5. Ahmet geldi.", "Saat beş. Ahmet geldi."},
    {"12345678901234", "bir iki üç dört beş altı yedi sekiz dokuz sıfır bir iki üç dört"},
};

// Checks the reading, and that reading the result again does not change it.
template <size_t N>
void CheckRows(const Row (&rows)[N]) {
  for (const Row& row : rows) {
    CAPTURE(row.input);
    CHECK(Normalize(row.input) == row.expected);
    CHECK(Normalize(row.expected) == row.expected);
  }
}

// A copy of the data directory in which one file can be replaced or removed.
class DataCopy {
 public:
  DataCopy() : dir_(std::filesystem::temp_directory_path() / ("wrenvox_data_" + std::to_string(std::random_device()()))) {
    std::filesystem::copy(DATA_DIR, dir_);
  }
  ~DataCopy() { std::filesystem::remove_all(dir_); }

  void Write(const char* name, std::string_view content) const {
    std::ofstream(dir_ / name, std::ios::binary) << content;
  }
  void Remove(const char* name) const { std::filesystem::remove(dir_ / name); }
  std::string dir() const { return dir_.string(); }

  // Empty if the data loads.
  std::string Error() const {
    std::string error;
    const bool loaded = LoadData(dir(), &error).has_value();
    CHECK(loaded == error.empty());
    return error;
  }

 private:
  std::filesystem::path dir_;
};

}  // namespace

TEST_CASE("the table of the plan") { CheckRows(kPlanTable); }

TEST_CASE("the words know their place in the original text") {
  const Row rows[] = {
      {"200 m sonra", "iki 0-3 | yüz 0-3 | metre 4-5 | sonra 6-11"},
      {"👍 200 m", "👍 0-2 | iki 3-6 | yüz 3-6 | metre 7-8"},
      {"2. çıkış", "ikinci 0-2 | çıkış 3-8"},
      {"1.500 TL'ye", "bin 0-5 | beş 0-5 | yüz 0-5 | liraya 6-11"},
      {"5,75 TL", "beş 0-4 | lira 5-7 | yetmiş 0-4 | beş 0-4 | kuruş 5-7"},
      {"₺150", "yüz 1-4 | elli 1-4 | lira 0-1"},
      {"%20'si", "yüzde 0-1 | yirmisi 1-6"},
      {"100 km/sa", "saatte 7-9 | yüz 0-3 | kilometre 4-6"},
      {"-5°C", "eksi 0-1 | beş 1-2 | derece 2-4"},
      {"No: 12/3", "numara 0-2 | on 4-6 | iki 4-6 | bölü 6-7 | üç 7-8"},
      {"TBMM'nin", "TBMMnin 0-8"},
  };
  for (const Row& row : rows) {
    CAPTURE(row.input);
    CHECK(Show(row.input) == row.expected);
  }
}

TEST_CASE("punctuation becomes the boundary of the word before it") {
  const auto last = [](std::string_view text) {
    const std::vector<Spoken> words = Read(text);
    REQUIRE(!words.empty());
    return words.back().after;
  };
  CHECK(last("200 m") == Boundary::None);
  CHECK(last("200 m,") == Boundary::Comma);
  CHECK(last("200 m.") == Boundary::Period);
  CHECK(last("Geldin mi?") == Boundary::Question);
  CHECK(last("Dur!") == Boundary::Exclamation);
  CHECK(last("yıl 1990.") == Boundary::Period);

  const std::vector<Spoken> words = Read("Saat 5. Ahmet geldi.");
  REQUIRE(words.size() == 4);
  CHECK(words[0].after == Boundary::None);
  CHECK(words[1].after == Boundary::Period);
  CHECK(words[2].after == Boundary::None);
  CHECK(words[3].after == Boundary::Period);
  // The period of an ordinal is no boundary.
  for (const Spoken& word : Read("Sultan 2. Mehmet")) CHECK(word.after == Boundary::None);
}

TEST_CASE("other punctuation") {
  CheckRows({
      {"Durakta 5, 6 kişi", "Durakta beş, altı kişi"},
      {"a; b: c… d", "a, b, c. d"},
      {"Geldin mi?!", "Geldin mi?"},
      {"Geldin mi...?", "Geldin mi?"},
      {"“ev” (a), 'b'.", "ev a, b."},
      {"...ev", "ev"},
      {".", ""},
      {"", ""},
  });
}

TEST_CASE("a number and a period are an ordinal only if the sentence goes on") {
  CheckRows({
      {"2.", "iki."},
      {"Bölüm 5...", "Bölüm beş."},
      {"(bölüm 5.)", "bölüm beş."},
      {"2.kat", "ikinci kat"},
      {"1., 2. ve 3. kat", "birinci, ikinci ve üçüncü kat"},
      {"1.-5. sınıflar", "birinci beşinci sınıflar"},
      {"4. 5. ve 6. kat", "dördüncü beşinci ve altıncı kat"},
      {"5'te. Sonra", "beşte. Sonra"},
      {"15:30. Sonra", "on beş otuz. Sonra"},
      {"12345678901234567890. kişi", "bir iki üç dört beş altı yedi sekiz dokuz sıfır "
                                     "bir iki üç dört beş altı yedi sekiz dokuz sıfırıncı kişi"},
  });
}

TEST_CASE("after some words the period ends the sentence") {
  for (std::string word : {"saat", "yıl", "sayfa", "madde", "oda", "kanal", "numara", "Sayfa", "YIL"}) {
    CAPTURE(word);
    CHECK(Normalize(word + " 5. Sonra") == word + " beş. Sonra");
    CHECK(Normalize(word + ": 5. Sonra") == word + ", beş. Sonra");
  }
  CheckRows({
      {"No: 5. Kat 2", "numara beş. Kat iki"},
      {"Saat ve 5. kat", "Saat ve beşinci kat"},
  });
}

TEST_CASE("every kind of dash is read like the hyphen") {
  for (std::string dash : {"-", "–", "−", "‑"}) {
    CAPTURE(dash);
    CHECK(Normalize("10" + dash + "15 dakika") == "on on beş dakika");
    CHECK(Normalize("10 " + dash + " 15 dakika") == "on on beş dakika");
    CHECK(Normalize(dash + "5°C") == "eksi beş derece");
    CHECK(Normalize("hava " + dash + "5°C") == "hava eksi beş derece");
  }
}

TEST_CASE("a dash is a range, a minus or a symbol") {
  CheckRows({
      {"(-5)", "eksi beş"},
      {"-0,5 km", "eksi yarım kilometre"},
      {"-%5", "eksi yüzde beş"},
      {"-5 -3", "eksi beş eksi üç"},
      {"%10-%15", "yüzde on yüzde on beş"},
      {"₺10-₺20", "on lira yirmi lira"},
      {"10 km-20 km", "on kilometre yirmi kilometre"},
      {"10-15'i", "on on beşi"},
      {"0532-123-45-67", "sıfır beş yüz otuz iki yüz yirmi üç kırk beş altmış yedi"},
      {"Ankara - İzmir", "Ankara - İzmir"},
  });
}

TEST_CASE("every unit gives its suffix away and the suffix fits the spoken word") {
  for (const auto& [symbol, unit] : TestData().units) {
    if (symbol == "°C") continue;  // two tokens
    CAPTURE(symbol);
    const std::vector<Token> tokens = Tokenize("5 " + symbol + "'de");
    REQUIRE(tokens.size() == 2);
    CHECK(tokens[1].text == symbol);
    CHECK(tokens[1].suffix == "de");
    CHECK(Normalize("5 " + symbol + "'de") == "beş " + AttachHarmonized(unit.spoken, "de", unit.front_suffix));
  }
  CheckRows({
      {"5 kg'si", "beş kilogramı"},
      {"kg'si", "kilogramı"},
      {"5 kg'yla", "beş kilogramla"},
      {"m'de", "metrede"},
      {"5 m'e", "beş metreye"},
      {"TL'i", "lirayı"},
      {"TL'in", "liranın"},
      {"5 sa'te", "beş saatte"},
      {"5 sa'da", "beş saatte"},
      {"5 dk’da", "beş dakikada"},
      {"24°C'de", "yirmi dört derecede"},
      {"₺5'e", "beş liraya"},
      {"5 ₺'ye", "beş liraya"},
      {"₺1,75'e", "bir lira yetmiş beş kuruşa"},
      {"1,75 TL'ye", "bir lira yetmiş beş kuruşa"},
  });
}

TEST_CASE("a unit without a number is read only if it cannot be a word or a letter") {
  CheckRows({
      {"5 milyon TL", "beş milyon lira"},
      {"kg başına", "kilogram başına"},
      {"5 milyon ₺", "beş milyon lira"},
      {"10-15 m", "on on beş metre"},
      {"16GB", "on altı gigabayt"},
      {"5 sa 30 dk", "beş saat otuz dakika"},
      {"sa m g L", "sa m g L"},
      {"5 M", "beş M"},
      {"T'L", "lira"},
  });
}

TEST_CASE("half is used only before a unit and some words") {
  CheckRows({
      {"3,5 saat", "üç buçuk saat"},
      {"0,5 gün", "yarım gün"},
      {"2,5 Hafta", "iki buçuk Hafta"},
      {"1,5 ay", "bir buçuk ay"},
      {"4,5 yıl", "dört buçuk yıl"},
      {"3,5 TL", "üç buçuk lira"},
      {"₺0,5", "yarım lira"},
      {"3,5", "üç virgül beş"},
      {"0,5 kilo", "sıfır virgül beş kilo"},
      {"3,50 km", "üç virgül elli kilometre"},
      {"3,25 km", "üç virgül yirmi beş kilometre"},
      {"4,5 yıldız", "dört virgül beş yıldız"},
  });
}

TEST_CASE("amounts of money") {
  CheckRows({
      {"3,05 TL", "üç lira beş kuruş"},
      {"3,00 TL", "üç lira"},
      {"0,75 TL", "yetmiş beş kuruş"},
      {"0,00 TL", "sıfır lira"},
      {"3,125 TL", "üç virgül yüz yirmi beş lira"},
      {"$5,20", "beş dolar yirmi sent"},
      {"1.000.000 €", "bir milyon avro"},
      {"iPad 15 ₺50", "iPad on beş elli lira"},
      {"₺50/kg", "kilogramda elli lira"},
  });
}

TEST_CASE("a unit behind a slash comes first") {
  CheckRows({
      {"80-100 km/sa hızla", "saatte seksen yüz kilometre hızla"},
      {"-5 m/sn.", "saniyede eksi beş metre."},
      {"100 km/sa'te", "saatte yüz kilometrede"},
      {"Hız 90 km/sa", "Hız saatte doksan kilometre"},
      {"km/sa", "kilometre / sa"},
      {"5 km/x", "beş kilometre / x"},
  });
}

TEST_CASE("times") {
  CheckRows({
      {"00:30", "sıfır otuz"},
      {"9:05'te", "dokuz sıfır beşte"},
      {"23:59", "yirmi üç elli dokuz"},
      {"15:30:45", "on beş otuz kırk beş"},
      {"3:2", "üç iki"},
      {"25:61", "yirmi beş altmış bir"},
      {"saati 15.30", "saati on beş otuz"},
      {"Saat: 09.05", "Saat, dokuz sıfır beş"},
      {"Saat 15.30-16.45 arası", "Saat on beş otuz on altı kırk beş arası"},
      {"SAAT 14.00", "SAAT on dört"},
      {"Saat 25.30", "Saat yirmi beş nokta otuz"},
      {"15.30", "on beş nokta otuz"},
  });
}

TEST_CASE("dates") {
  CheckRows({
      {"01.01.2000'de", "bir ocak iki binde"},
      {"1.12.1999", "bir aralık bin dokuz yüz doksan dokuz"},
      {"12.05.2026.", "on iki mayıs iki bin yirmi altı."},
      {"32.05.2026", "otuz iki nokta sıfır beş nokta iki bin yirmi altı"},
      {"12.13.2026", "on iki nokta on üç nokta iki bin yirmi altı"},
      {"00.05.2026", "sıfır sıfır nokta sıfır beş nokta iki bin yirmi altı"},
  });
}

TEST_CASE("separators") {
  CheckRows({
      {"1.500", "bin beş yüz"},
      {"1.234.567,89", "bir milyon iki yüz otuz dört bin beş yüz altmış yedi virgül seksen dokuz"},
      {"1500,5", "bin beş yüz virgül beş"},
      {"3.5", "üç nokta beş"},
      {"0.500", "sıfır nokta beş yüz"},
      {"1.2.3", "bir nokta iki nokta üç"},
      {"1,2,3", "bir virgül iki virgül üç"},
      {"1.000.000.000.001", "bir sıfır sıfır sıfır sıfır sıfır sıfır sıfır sıfır sıfır sıfır sıfır bir"},
      {"007", "sıfır sıfır yedi"},
      {"0", "sıfır"},
  });
}

TEST_CASE("percentages") {
  CheckRows({
      {"% 20", "yüzde yirmi"},
      {"%0,5", "yüzde sıfır virgül beş"},
      {"%100.", "yüzde yüz."},
      {"% a", "% a"},
  });
}

TEST_CASE("house numbers") {
  CheckRows({
      {"No:5", "numara beş"},
      {"no 5", "numara beş"},
      {"NO.5", "numara beş"},
      {"No: 12", "numara on iki"},
      {"No: A", "No, A"},
      {"no", "no"},
  });
}

TEST_CASE("what no rule reads passes through") {
  CheckRows({
      {"TBMM'nin", "TBMMnin"},
      {"3'de", "üçte"},
      {"Ali & Veli 👍.", "Ali & Veli 👍."},
      {"https://www.trt.net.tr/haber, ali.veli@ornek.com.", "https://www.trt.net.tr/haber, ali.veli@ornek.com."},
  });
}

TEST_CASE("the data files load") {
  const Data& data = TestData();
  CHECK(data.units.size() == 19);
  CHECK(data.units.at("kg").spoken == "kilogram");
  CHECK(!data.units.at("kg").front_suffix);
  CHECK(data.units.at("sa").front_suffix);
  CHECK(data.units.at("TL").subunit == "kuruş");
  CHECK(data.not_ordinal_after ==
        std::set<std::string>{"saat", "yıl", "sayfa", "madde", "oda", "kanal", "numara"});
  CHECK(data.half_before == std::set<std::string>{"saat", "gün", "hafta", "ay", "yıl"});
  CHECK(data.months.size() == 12);
}

TEST_CASE("a missing data file is reported by name") {
  for (const char* name : {"units.tsv", "subunits.tsv", "not_ordinal_after.tsv", "half_before.tsv", "months.tsv"}) {
    CAPTURE(name);
    const DataCopy copy;
    CHECK(copy.Error() == "");
    copy.Remove(name);
    CHECK(copy.Error() == copy.dir() + "/" + name + ": cannot read the file");
  }
  std::string error;
  CHECK(!LoadData("/nonexistent", &error));
  CHECK(error == "/nonexistent/units.tsv: cannot read the file");
}

TEST_CASE("a bad line is reported with its number") {
  const DataCopy copy;
  const auto units_error = [&](std::string_view content) {
    copy.Write("units.tsv", content);
    return copy.Error();
  };
  const std::string file = copy.dir() + "/units.tsv";
  CHECK(units_error("# comment\n\nm\tmetre\n") == file + ":3: expected 3 columns");
  CHECK(units_error("m\tmetre\tn\tx\n") == file + ":1: expected 3 columns");
  CHECK(units_error("m\t\tn\n") == file + ":1: empty column");
  CHECK(units_error("m\tmetre\tyes\n") == file + ":1: front_suffix must be y or n");
  CHECK(units_error("m\tmetre\tn\nm\tmil\tn\n") == file + ":2: m is listed twice");
  CHECK(units_error("# comment\n") == file + ": no rows");
  CHECK(units_error("m\tmetre\tn\n") == copy.dir() + "/subunits.tsv:3: TL is not in units.tsv");
}

TEST_CASE("a wrong number of months is an error") {
  const DataCopy copy;
  copy.Write("months.tsv", "ocak\n");
  CHECK(copy.Error() == copy.dir() + "/months.tsv: expected 12 rows");
}

TEST_CASE("Windows line ends are accepted") {
  const DataCopy copy;
  copy.Write("half_before.tsv", "# comment\r\n\r\nsaat\r\n");
  std::string error;
  const std::optional<Data> data = LoadData(copy.dir(), &error);
  REQUIRE(data);
  CHECK(data->half_before == std::set<std::string>{"saat"});
}

TEST_CASE("without data nothing crashes") {
  CHECK(Join(NormalizeTokens(Tokenize("Saat 5. 12.05.2026 5 km/sa ₺5 No: 3"), Data())) ==
        "Saat beşinci on iki nokta sıfır beş nokta iki bin yirmi altı beş km / sa ₺ beş numara üç");
}

TEST_CASE("random input does not crash and its reading is stable") {
  // Pieces that reach every rule, mixed with raw bytes.
  const char* pieces[] = {"5", "0", "12", "2026", "3,5", ",75", "15:30", "15.30", "12.05.2026", "1.500", "m", "km",
                          "sa", "TL", "T", "L", "₺", "$", "°", "C", "%", "-", "–", "/", ".", ",", ":", "?", "!", "'",
                          "'de", "'e", "No", "Saat", "saat", "yıl", " ", " ", " ", " ", "www.", "a@b.co", "👍",
                          "\u0327", "s", "\xFF", "\xF0\x9F"};
  std::mt19937 random(1);
  for (int round = 0; round < 20000; ++round) {
    std::string text;
    for (int i = 0; i < 12; ++i) {
      const uint32_t pick = random() % (std::size(pieces) + 3);
      if (pick < std::size(pieces)) {
        text += pieces[pick];
      } else {
        text += char(random() & 0xFF);
      }
    }
    const std::vector<Token> tokens = Tokenize(text);
    const std::vector<Spoken> words = NormalizeTokens(tokens, TestData());
    bool valid = true;
    for (const Spoken& word : words) {
      valid = valid && !word.text.empty() && word.text.find(' ') == std::string::npos;
      valid = valid && word.begin >= tokens.front().begin && word.begin < word.end && word.end <= tokens.back().end;
    }
    const std::string once = Join(words);
    CAPTURE(text);
    REQUIRE(valid);
    REQUIRE(Normalize(once) == once);
  }
}

TEST_CASE("long input takes linear time") {
  for (std::string unit : {"a", "5", "5.", "5-", "5/", "5 km/sa-", "5-5 km/sa ", "-", "%", "₺5", "5. ", "1,", ".", "No:5 "}) {
    CAPTURE(unit);
    std::string text;
    while (text.size() < 200000) text += unit;
    const auto start = std::chrono::steady_clock::now();
    Normalize(text);
    CHECK(std::chrono::steady_clock::now() - start < std::chrono::seconds(2));
  }
}
