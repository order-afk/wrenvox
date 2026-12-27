#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include "doctest.h"

#include <chrono>
#include <iterator>
#include <random>
#include <string>
#include <string_view>
#include <vector>

#include "normalizer_testing.h"
#include "numbers.h"

using namespace wrenvox;

TEST_CASE("the table of the plan") { CheckRows(kNumbersTable); }

TEST_CASE("the words know their place in the original text") {
  const Row rows[] = {
      {"200 m sonra", "iki 0-3 | yüz 0-3 | metre 4-5 | sonra 6-11"},
      {"👍 200 m", "iki 3-6 | yüz 3-6 | metre 7-8"},
      {"2. çıkış", "ikinci 0-2 | çıkış 3-8"},
      {"1.500 TL'ye", "bin 0-5 | beş 0-5 | yüz 0-5 | liraya 6-11"},
      {"5,75 TL", "beş 0-4 | lira 5-7 | yetmiş 0-4 | beş 0-4 | kuruş 5-7"},
      {"₺150", "yüz 1-4 | elli 1-4 | lira 0-1"},
      {"%20'si", "yüzde 0-1 | yirmisi 1-6"},
      {"100 km/sa", "saatte 7-9 | yüz 0-3 | kilometre 4-6"},
      {"-5°C", "eksi 0-1 | beş 1-2 | derece 2-4"},
      {"20%'si", "yüzde 2-3 | yirmisi 0-6"},
      {"120 m²'lik", "yüz 0-3 | yirmi 0-3 | metrekarelik 4-10"},
      {"300 bin km/sn", "saniyede 11-13 | üç 0-3 | yüz 0-3 | bin 4-7 | kilometre 8-10"},
      {"₺10-20 bin", "on 1-3 | yirmi 4-6 | bin 7-10 | lira 0-1"},
      {"1/5/2026", "bir 0-8 | mayıs 0-8 | iki 0-8 | bin 0-8 | yirmi 0-8 | altı 0-8"},
      {"5+3", "beş 0-1 | artı 1-2 | üç 2-3"},
      {"No: 12/3", "numara 0-2 | on 4-6 | iki 4-6 | bölü 6-7 | üç 7-8"},
      {"TBMM'nin", "te 0-8 | be 0-8 | me 0-8 | menin 0-8"},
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
    const std::string read = word == "YIL" ? "yıl" : word;
    CHECK(Normalize(word + " 5. Sonra") == read + " beş. Sonra");
    CHECK(Normalize(word + ": 5. Sonra") == read + ", beş. Sonra");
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
    CAPTURE(symbol);
    if (Tokenize(symbol).size() == 1) {  // not °C and m²
      const std::vector<Token> tokens = Tokenize("5 " + symbol + "'de");
      REQUIRE(tokens.size() == 2);
      CHECK(tokens[1].text == symbol);
      CHECK(tokens[1].suffix == "de");
    }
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
      {"sa m g L", "sa m g le"},
      {"5 M", "beş me"},
      {"T'L", "lira"},
  });
}

TEST_CASE("square metres") {
  CheckRows({
      {"120 m²", "yüz yirmi metrekare"},
      {"120 m²'lik ev", "yüz yirmi metrekarelik ev"},
      {"120 m²'lik. sonra", "yüz yirmi metrekarelik. sonra"},
      {"2,5 km².", "iki buçuk kilometrekare."},
      {"m² fiyatı", "metrekare fiyatı"},
      {"50 TL/m²", "metrekarede elli lira"},
      {"x²'a", "x ² a"},
  });
}

TEST_CASE("behind a number a unit is found in any case") {
  CheckRows({
      {"5 KM", "beş kilometre"},
      {"5 KM'ye", "beş kilometreye"},
      {"5 Km sonra", "beş kilometre sonra"},
      {"50 tl", "elli lira"},
      {"16 gb", "on altı gigabayt"},
      {"100 KM/SA", "saatte yüz kilometre"},
      {"110 KM/H", "saatte yüz on kilometre"},
      {"110 km/h'lik", "saatte yüz on kilometrelik"},
      {"2,5 h", "iki buçuk saat"},
      // Otherwise the letters count, and a single one always does.
      {"KM taşı", "ke me taşı"},
      {"5 H", "beş he"},
      {"5 G", "beş ge"},
      {"h harfi", "h harfi"},
  });
}

TEST_CASE("a unit can stand behind a scale word") {
  CheckRows({
      {"300 bin km/sn", "saniyede üç yüz bin kilometre"},
      {"5 bin m", "beş bin metre"},
      {"5 bin m'lik", "beş bin metrelik"},
      {"5 bin KM", "beş bin kilometre"},
      {"1,5 milyon km", "bir virgül beş milyon kilometre"},
      {"5 milyon 300 bin TL'ye", "beş milyon üç yüz bin liraya"},
      {"5-10 bin km/sa", "saatte beş on bin kilometre"},
      {"-5 bin m", "eksi beş bin metre"},
      {"5 bin km. sonra", "beş bin kilometre sonra"},
      {"5 bin km. Sonra", "beş bin kilometre. Sonra"},
      {"5 bin kişi", "beş bin kişi"},
      {"5 bine km", "beş bine kilometre"},
      {"5 bin ₺50", "beş bin elli lira"},
      {"5 milyon 300 kg", "beş milyon üç yüz kilogram"},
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
      // The words can have suffixes.
      {"3,5 saatte", "üç buçuk saatte"},
      {"3,5 SAATLİK", "üç buçuk saatlik"},
      {"0,5 saat'te", "yarım saatte"},
      {"1,5 yılda", "bir buçuk yılda"},
      {"2,5 günlük", "iki buçuk günlük"},
      {"2,5 haftadır", "iki buçuk haftadır"},
      {"2,5 günde", "iki buçuk günde"},
      {"2,5 gündoğumu", "iki virgül beş gündoğumu"},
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
      {"₺10-20", "on yirmi lira"},
      {"₺10 – 20'ye", "on yirmi liraya"},
      {"₺10-20-30 olur", "on yirmi otuz lira olur"},
      {"₺10-20 milyon", "on yirmi milyon lira"},
      {"₺10-15,50", "on on beş lira elli kuruş"},
      {"₺10-20 kg", "on lira yirmi kilogram"},
      {"₺10 -20", "on lira eksi yirmi"},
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
      {"SAAT 14.00", "saat on dört"},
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
      {"26/12/2026", "yirmi altı aralık iki bin yirmi altı"},
      {"1/5/2026'da", "bir mayıs iki bin yirmi altıda"},
      {"32/12/2026", "otuz iki bölü on iki bölü iki bin yirmi altı"},
      {"26 / 12 / 2026", "yirmi altı bölü on iki bölü iki bin yirmi altı"},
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

TEST_CASE("phone numbers and postal codes without spaces") {
  CheckRows({
      {"05321234567", "sıfır beş yüz otuz iki yüz yirmi üç kırk beş altmış yedi"},
      {"02120050607'yi", "sıfır iki yüz on iki sıfır sıfır beş sıfır altı sıfır yediyi"},
      {"06420", "sıfır altı dört yüz yirmi"},
      {"01100 Seyhan", "sıfır bir yüz Seyhan"},
      {"06000", "sıfır altı sıfır sıfır sıfır"},
      {"34710", "otuz dört bin yedi yüz on"},
      {"0500", "sıfır beş yüz"},
      {"05321", "sıfır beş üç yüz yirmi bir"},
  });
}

TEST_CASE("percentages") {
  CheckRows({
      {"20%", "yüzde yirmi"},
      {"15% indirim", "yüzde on beş indirim"},
      {"20 %", "yüzde yirmi"},
      {"3,5%'i", "yüzde üç virgül beşi"},
      {"20%'si.", "yüzde yirmisi."},
      {"10-20% arası", "yüzde on yirmi arası"},
      {"10%-20%", "yüzde on yüzde yirmi"},
      {"%10-20%", "yüzde on yirmi"},
      {"-5%", "eksi yüzde beş"},
      {"20% 5", "yüzde yirmi beş"},
      {"%20 %30", "yüzde yirmi yüzde otuz"},
      {"5 km %", "beş kilometre %"},
      {"% 20", "yüzde yirmi"},
      {"%0,5", "yüzde sıfır virgül beş"},
      {"%100.", "yüzde yüz."},
      {"% a", "% a"},
  });
}

TEST_CASE("plus and equals between numbers") {
  CheckRows({
      {"+90", "artı doksan"},
      {"+90 532 123 45 67", "artı doksan beş yüz otuz iki yüz yirmi üç kırk beş altmış yedi"},
      {"(+5°C)", "artı beş derece"},
      {"+%5", "artı yüzde beş"},
      {"+5 km/sa", "saatte artı beş kilometre"},
      {"1+1 daire", "bir artı bir daire"},
      {"5 + 3 = 8", "beş artı üç eşittir sekiz"},
      {"5+3=8", "beş artı üç eşittir sekiz"},
      {"5 km + 3 km = 8 km", "beş kilometre artı üç kilometre eşittir sekiz kilometre"},
      {"5 km/sa + 3 km/sa", "saatte beş kilometre artı saatte üç kilometre"},
      {"5 = %5", "beş eşittir yüzde beş"},
      // The amount behind them can have a sign.
      {"-5 + 3 = -2", "eksi beş artı üç eşittir eksi iki"},
      {"5 + -3 = 2", "beş artı eksi üç eşittir iki"},
      {"5+-3=+2", "beş artı eksi üç eşittir artı iki"},
      {"5 + −3°C", "beş artı eksi üç derece"},
      {"5 km/sa + -3 km/sa", "saatte beş kilometre artı saatte eksi üç kilometre"},
      {"5 = -%5", "beş eşittir eksi yüzde beş"},
      {"5 = -x", "beş = - x"},
      {"5 + - 3", "beş + - üç"},
      {"C++5", "ce + + beş"},
      {"a + 5", "a + beş"},
      {"a+5", "a + beş"},
      {"x = 5", "x = beş"},
      {"5 + x", "beş + x"},
      {"18+", "on sekiz +"},
      {"5, + 3", "beş, + üç"},
  });
}

TEST_CASE("house numbers") {
  CheckRows({
      {"No: 12/A", "numara on iki bölü a"},
      {"7/B'de", "yedi bölü bede"},
      {"No: 7/B. Kat 2", "numara yedi bölü be. Kat iki"},
      {"12 / A", "on iki / a"},
      {"12/a", "on iki / a"},
      {"12/AB", "on iki / a be"},
      {"5 km/A", "beş kilometre / a"},
      {"No:5", "numara beş"},
      {"no 5", "numara beş"},
      {"NO.5", "numara beş"},
      {"No: 12", "numara on iki"},
      {"No: A", "No, a"},
      {"no", "no"},
  });
}

TEST_CASE("the letters for the floor and the door are read next to another part of the address") {
  CheckRows({
      {"No: 5 D: 3", "numara beş daire üç"},
      {"K: 2 D: 5", "kat iki daire beş"},
      {"No:12/3 K:2 D:5", "numara on iki bölü üç kat iki daire beş"},
      {"No: 12/A, D: 3'te", "numara on iki bölü a, daire üçte"},
      {"No.5 D:3", "numara beş daire üç"},
      {"Kat 2 D: 5", "Kat iki daire beş"},
      {"Daire: 5 K: 2", "Daire, beş kat iki"},
      {"No: 5 D: 3. Kapı", "numara beş daire üç. Kapı"},
      {"D: 3", "de, üç"},
      {"K: 2", "ke, iki"},
      {"K: 2 E: 5", "ke, iki e, beş"},
      {"Saat 5 D: 3", "Saat beş de, üç"},
      {"No: 5 D 3", "numara beş de üç"},
      {"No: 5 d: 3", "numara beş d, üç"},
  });
}

TEST_CASE("what no rule reads passes through") {
  CheckRows({
      {"3'de", "üçte"},
      {"Ali + Veli = 2.", "Ali + Veli = iki."},
      {"я", "я"},
  });
}

TEST_CASE("the data files load") {
  const Data& data = TestData();
  CHECK(data.units.size() == 22);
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
                          "\u0327", "s", "\xFF", "\xF0\x9F",
                          "+", "=", "²", "h", "KM", "bin", "12/05/2026", "05321234567", "06420", "K:", "D:", "A",
                          "saatte"};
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
  for (std::string unit : {"a", "5", "5.", "5-", "5/", "5 km/sa-", "5-5 km/sa ", "-", "%", "₺5", "5. ", "1,", ".", "No:5 ",
                           "₺5-5-", "5 bin ", "5 bin 5 bin", "5%", "5+", "5=", "1/1/2026/", "K:5 ", "m²'de", "5/A"}) {
    CAPTURE(unit);
    std::string text;
    while (text.size() < 200000) text += unit;
    const auto start = std::chrono::steady_clock::now();
    Normalize(text);
    CHECK(std::chrono::steady_clock::now() - start < std::chrono::seconds(2));
  }
}
