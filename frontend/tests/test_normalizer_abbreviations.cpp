#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include "doctest.h"

#include <chrono>
#include <iterator>
#include <random>
#include <string>
#include <vector>

#include "normalizer_testing.h"
#include "numbers.h"
#include "text.h"

using namespace wrenvox;

namespace {

// The table of Task 5 in the plan.
const Row kWordsTable[] = {
    {"Doç. Dr. Ayşe", "Doçent Doktor Ayşe"},
    {"Atatürk Cad. üzerinden", "Atatürk Caddesi üzerinden"},
    {"Lale Sok.", "Lale Sokağı"},
    {"kalem vb.", "kalem ve benzeri."},
    {"M.Ö. 500 yılında", "milattan önce beş yüz yılında"},
    {"IV. Murat ve XIX. yüzyıl", "dördüncü Murat ve on dokuzuncu yüzyıl"},
    {"D-100", "de yüz"},
    {"E-5'ten", "e beşten"},
    {"TBMM'nin", "te be me menin"},
    {"ABD'ye", "a be deye"},
    {"THY", "te he ye"},
    {"NATO'ya", "natoya"},
    {"DİKKAT! YOL ÇALIŞMASI", "dikkat! yol çalışması"},
    {"U dönüşü yapın.", "u dönüşü yapın."},
    {"16GB", "on altı gigabayt"},
    {"A4", "a dört"},
    {"3D", "üç de"},
    {"WhatsApp'tan", "vatsaptan"},
    {"Wi-Fi", "vayfay"},
    {"Google'da", "gugılda"},
    {"https://www.trt.net.tr/haber", "te re te nokta net nokta te re"},
    {"ali.veli@ornek.com", "ali nokta veli et ornek nokta kom"},
    {"Tamam 👍", "Tamam"},
    {"Ali & Veli", "Ali ve Veli"},
};

Boundary LastBoundary(std::string_view text) {
  const std::vector<Spoken> words = Read(text);
  REQUIRE(!words.empty());
  return words.back().after;
}

}  // namespace

TEST_CASE("the table of the plan") { CheckRows(kWordsTable); }

TEST_CASE("reading the expected text of either table again changes nothing") {
  for (const Row& row : kNumbersTable) CHECK(Normalize(row.expected) == row.expected);
  for (const Row& row : kWordsTable) CHECK(Normalize(row.expected) == row.expected);
}

TEST_CASE("the words know their place in the original text") {
  const Row rows[] = {
      {"M.Ö. 500", "milattan 0-4 | önce 0-4 | beş 5-8 | yüz 5-8"},
      {"Doç. Dr. Ayşe", "Doçent 0-4 | Doktor 5-8 | Ayşe 9-13"},
      {"Cad.'nde", "Caddesinde 0-8"},
      {"5 km. sonra", "beş 0-1 | kilometre 2-4 | sonra 6-11"},
      {"IV. Murat", "dördüncü 0-3 | Murat 4-9"},
      {"Wi-Fi açık", "vayfay 0-5 | açık 6-10"},
      {"Wi-Fi'ye", "vayfaya 0-8"},
      {"D-100", "de 0-1 | yüz 2-5"},
      {"E-5'ten", "e 0-1 | beşten 2-7"},
      {"16GB", "on 0-2 | altı 0-2 | gigabayt 2-4"},
      {"A4", "a 0-1 | dört 1-2"},
      {"3D", "üç 0-1 | de 1-2"},
      {"TBMM'nin", "te 0-8 | be 0-8 | me 0-8 | menin 0-8"},
      {"T.C.'nin", "te 0-1 | cenin 2-8"},
      {"Tamam 👍", "Tamam 0-5"},
      {"👍👍 Ali 👍 Veli", "Ali 5-8 | Veli 12-16"},
      {"www.x.com'a", "iks 0-11 | nokta 0-11 | koma 0-11"},
      {"MÖ 500", "milattan 0-2 | önce 0-2 | beş 3-6 | yüz 3-6"},
      {"Tel: 5", "Telefon 0-4 | beş 5-6"},
      {"Louis XIV'ün", "on 6-12 | dördüncü 6-12 | luinin 0-5"},
  };
  for (const Row& row : rows) {
    CAPTURE(row.input);
    CHECK(Show(row.input) == row.expected);
  }
}

TEST_CASE("the period of an abbreviation is silent unless it ends the sentence") {
  CheckRows({
      {"kalem vb. aldı.", "kalem ve benzeri aldı."},
      {"kalem vb. Sonra gitti.", "kalem ve benzeri. Sonra gitti."},
      {"kalem vb. 5 parça", "kalem ve benzeri beş parça"},
      {"kalem vb., defter", "kalem ve benzeri, defter"},
      {"kalem vb.?", "kalem ve benzeri?"},
      {"(kalem vb.) aldı", "kalem ve benzeri aldı"},
      {"(kalem vb.)", "kalem ve benzeri."},
      {"19. yy. sonunda", "on dokuzuncu yüzyıl sonunda"},
      {"Lale Sok. Ankara", "Lale Sokağı Ankara"},
      {"Lale Sok.?", "Lale Sokağı?"},
      {"Dr.. Sonra", "Doktor. Sonra"},
  });
  CHECK(LastBoundary("kalem vb.") == Boundary::Period);
  CHECK(LastBoundary("Lale Sok.") == Boundary::None);
  for (const Spoken& word : Read("Atatürk Cad. üzerinden")) CHECK(word.after == Boundary::None);
}

TEST_CASE("the period of a unit is silent before a lowercase word") {
  CheckRows({
      {"5 km. sonra", "beş kilometre sonra"},
      {"5 km.sonra", "beş kilometre sonra"},
      {"100 km/sa. hızla", "saatte yüz kilometre hızla"},
      {"3,50 TL. ödedi", "üç lira elli kuruş ödedi"},
      {"kg. başına", "kilogram başına"},
      {"5 km. Sonra dönün.", "beş kilometre. Sonra dönün."},
      {"5 km.", "beş kilometre."},
      {"5 TL'ye. sonra", "beş liraya. sonra"},
      {"₺5. sonra", "beş lira. sonra"},
      {"₺5 milyon. sonra", "beş milyon lira. sonra"},
      {"Geldi. sonra gitti.", "Geldi. sonra gitti."},
  });
}

TEST_CASE("abbreviations in capitals, joined and with a suffix") {
  CheckRows({
      {"Bkz. Şekil 5", "Bakınız Şekil beş"},
      {"bkz. sayfa 5.", "bakınız sayfa beş."},
      {"DR. AYŞE", "Doktor ayşe"},
      {"ATATÜRK CAD. NO: 5", "atatürk Caddesi numara beş"},
      {"Prof.Dr.Ahmet", "Profesör Doktor Ahmet"},
      {"Yrd. Doç. Dr. Ali", "Yardımcı Doçent Doktor Ali"},
      {"Fatih Blv. No: 12/3", "Fatih Bulvarı numara on iki bölü üç"},
      {"Telefon No. yok", "Telefon numara yok"},
      {"Atatürk Cad.'nde", "Atatürk Caddesinde"},
      {"Atatürk Cad.’nde", "Atatürk Caddesinde"},
      {"X A.Ş. kuruldu", "iks anonim şirketi kuruldu"},
  });
}

TEST_CASE("a street with a number has no possessive") {
  CheckRows({
      {"1453. Sok.", "bin dört yüz elli üçüncü Sokak"},
      {"1453. Sk. No: 9", "bin dört yüz elli üçüncü Sokak numara dokuz"},
      {"3. Cad. No: 14", "üçüncü Cadde numara on dört"},
      {"7. CD.", "yedinci Cadde"},
      {"7. Blv.", "yedinci Bulvar"},
      {"XIV. Cad.", "on dördüncü Cadde"},
      {"3. Cad.'ye", "üçüncü Caddeye"},
      {"3. Sok.'ta", "üçüncü Sokakta"},
      {"3. Sok.'a", "üçüncü Sokağa"},
      {"3. Sok.'nda", "üçüncü Sokağında"},  // written for "Sokağı"
      {"5. Lale Sok.", "beşinci Lale Sokağı"},
      {"No: 5. Sok.", "numara beş. Sokağı"},
      {"5. Dr. Ali", "beşinci Doktor Ali"},
  });
}

TEST_CASE("an abbreviation can end with a colon") {
  CheckRows({
      {"Tel: 0216", "Telefon, sıfır iki yüz on altı"},
      {"TEL:5", "Telefon, beş"},
      {"Tel.: 5", "Telefon, beş"},
      {"Tel : 5", "Tel, beş"},
      {"tel: 5", "tel, beş"},
      {"Tel:", "Telefon,"},
  });
}

TEST_CASE("an era before a number needs no periods") {
  CheckRows({
      {"MÖ 500", "milattan önce beş yüz"},
      {"MÖ IV. yüzyıl", "milattan önce dördüncü yüzyıl"},
      {"MS 2. yüzyıl", "milattan sonra ikinci yüzyıl"},
      {"MÖ", "mö"},
      {"MÖ500", "mö beş yüz"},
      {"MS hastası", "me se hastası"},
      {"MS'li 5", "me seli beş"},
      {"Mö 500", "Mö beş yüz"},
      {"TC 5", "te ce beş"},
  });
}

TEST_CASE("a word that only looks like an abbreviation stays") {
  CheckRows({
      {"Onu içeri sok.", "Onu içeri sok."},
      {"Güzel bir av. Sonra", "Güzel bir av. Sonra"},
      {"Dr Ayşe", "Dr Ayşe"},
      {"Sok, sok!", "Sok, sok!"},
  });
}

TEST_CASE("an abbreviation is found although its period stands apart") {
  // The period ends up behind the word in the output, where it would be read the next time.
  CheckRows({
      {"(Dr). Ahmet", "Doktor Ahmet"},
      {"Dr . Ahmet", "Doktor Ahmet"},
      {"Dr… Ahmet", "Doktor Ahmet"},
      {"Dr👍. Ahmet", "Doktor Ahmet"},
      {"kalem (vb). Sonra", "kalem ve benzeri. Sonra"},
      {"b'kz.", "bakınız"},
      {"www.x.örn.", "iks nokta örneğin"},
  });
}

TEST_CASE("initials do not end the sentence") {
  CheckRows({
      {"M. Kemal", "me Kemal"},
      {"L. Frank Baum ve C. Dickens", "le Frank Baum ve ce Dickens"},
      {"A. I. teknolojisi", "a ı teknolojisi"},
      {"V. S. Naipaul okundu.", "ve se Naipaul okundu."},
      {"T.C. Kimlik", "te ce Kimlik"},
      {"T.C.'nin", "te cenin"},
      {"T.C.", "te ce."},
      {"K.K.T.C.", "ke ke te ce."},
  });
}

TEST_CASE("a letter behind words such as plan is no initial") {
  CheckRows({
      {"Plan B. Sonra", "Plan be. Sonra"},
      {"VİTAMİN C. Ayrıca", "vitamin ce. Ayrıca"},
      {"Plan B. sonra", "Plan be sonra"},
      {"Plan, B. Sonra", "Plan, be Sonra"},
      {"Kapı A.", "Kapı a."},
      {"Yazar B. Sonra", "Yazar be Sonra"},
  });
}

TEST_CASE("a Roman numeral behind the name of a ruler is spoken before it") {
  CheckRows({
      {"Louis XIV", "on dördüncü lui"},
      {"Kral LOUIS XIV.", "Kral on dördüncü lui."},
      {"Louis XIV'ün sarayı", "on dördüncü luinin sarayı"},
      {"Louis XIV. Sonra", "on dördüncü lui. Sonra"},
      {"Elizabeth II, kraliçe", "ikinci Elizabeth, kraliçe"},
      {"Elizabeth II'nin", "ikinci Elizabethin"},
      // The numeral belongs to the next word here.
      {"Louis XIV. yüzyılda", "lui on dördüncü yüzyılda"},
      {"Louis V", "lui ve"},
      {"Louis Iv", "lui Iv"},
      {"Louis-XIV", "lui - xıv"},
      {"Ali XIV", "Ali xıv"},
  });
}

TEST_CASE("a slash between two names is silent") {
  CheckRows({
      {"Kadıköy/İstanbul", "Kadıköy İstanbul"},
      {"Kadıköy/İstanbul/Türkiye", "Kadıköy İstanbul Türkiye"},
      {"Kadıköy / İstanbul", "Kadıköy / İstanbul"},
      {"ve/veya", "ve / veya"},
      {"TL/Gün", "lira / Gün"},
  });
}

TEST_CASE("a Roman numeral with a period before a word is an ordinal") {
  CheckRows({
      {"I. Dünya Savaşı", "birinci Dünya Savaşı"},
      {"M.Ö. IV. yüzyıl", "milattan önce dördüncü yüzyıl"},
      {"XV.-XVI. yüzyıl", "on beşinci on altıncı yüzyıl"},
      {"XV-XVI. yüzyıl", "on beş on altıncı yüzyıl"},
      {"I.–II.–III. kat", "birinci ikinci üçüncü kat"},
      {"C-IV. kat", "ce dördüncü kat"},
      {"Sonuç: IV.", "Sonuç, ıv."},
      {"iv. murat", "iv. murat"},
      {"C. Murat", "ce Murat"},
      {"IIII. Murat", "ıııı. Murat"},
      {"VX. kat", "ve iks. kat"},
      {"DC. kat", "de ce. kat"},
  });
}

TEST_CASE("a Roman numeral behind a heading word is a number") {
  CheckRows({
      {"Perde I, Sahne II", "Perde bir, Sahne iki"},
      {"BÖLÜM IV, KISIM III", "bölüm dört, kısım üç"},
      {"KİTAP II ve CİLT V", "kitap iki ve cilt beş"},
      {"fasıl X", "fasıl on"},
      {"Bölüm XIV: Son", "Bölüm on dört, Son"},
      {"Bölüm XLIX", "Bölüm kırk dokuz"},
      {"Bölüm XC", "Bölüm doksan"},
      {"Bölüm CCCXCIX", "Bölüm üç yüz doksan dokuz"},
      {"Bölüm C", "Bölüm yüz"},
      {"Kitap C", "Kitap ce"},
      {"Madde IV. Sonra", "Madde dört. Sonra"},
      {"Bölüm IV'te", "Bölüm dörtte"},
      {"Bölüm IIII", "Bölüm ıııı"},
      {"Bölüm Iv", "Bölüm Iv"},
  });
}

TEST_CASE("words in capitals are spelled only without a vowel or if the table says so") {
  CheckRows({
      {"PTT'den KDV'Sİ", "pe te teden ke de vesi"},
      {"İETT'ye", "i e te teye"},
      {"DSİ'nin", "de se inin"},
      {"ABD’YE", "a be deye"},
      {"İSTANBUL'A ISPARTA'DAN", "istanbula ıspartadan"},
      {"Abd CAFÉ", "Abd CAFÉ"},
      {"o geldi. O gitti.", "o geldi. o gitti."},
      {"O'nun", "onun"},
      {"A'dan Z'ye", "adan zeye"},
      {"B Blok", "be Blok"},
      {"Ğ Q W X'i", "yumuşak ge kü çift ve iksi"},
  });
}

TEST_CASE("the type of an acronym overrides the rule about vowels") {
  const DataCopy copy;
  copy.Write("acronyms.tsv", "NATO\tspell\nBRT\tword\n");
  std::string error;
  const std::optional<Data> data = LoadData(copy.dir(), &error);
  REQUIRE(data);
  CHECK(Join(NormalizeTokens(Tokenize("NATO'ya BRT'ye ABD"), *data)) == "ne a te oya brtye abd");
}

TEST_CASE("a dash between a word and a number is silent") {
  CheckRows({
      {"D–100 karayolu", "de yüz karayolu"},
      {"O-4'e", "o dörde"},
      {"F-16'lar", "fe on altılar"},
      {"Covid-19", "kovid on dokuz"},
      {"D-100 km", "de yüz kilometre"},
      {"D -100", "de eksi yüz"},
      {"D - 100", "de - yüz"},
  });
}

TEST_CASE("letters joined to a number are read separately") {
  CheckRows({
      {"A4'e", "a dörde"},
      {"3D'si", "üç desi"},
      {"4K", "dört ke"},
      {"7A", "yedi a"},
      {"16GB'lık", "on altı gigabaytlık"},
  });
}

TEST_CASE("foreign names in every spelling") {
  CheckRows({
      {"WHATSAPP'TAN", "vatsaptan"},
      {"whatsapp’a", "vatsapa"},
      {"Instagram'da", "instagramda"},
      {"instagram'da", "instagramda"},
      {"INSTAGRAM'DA", "instagramda"},
      {"İnstagram'ın", "instagramın"},
      {"Google'ın", "gugılın"},
      {"Googledaki", "gugıldaki"},
      {"Facebook'taki", "feysbuktaki"},
      {"Gmail'e", "cimeyle"},
      {"WI-FI", "vayfay"},
      {"Wi‑Fi", "vayfay"},
      {"WiFi'ye", "vayfaya"},
      {"Google & YouTube.", "gugıl ve yutup."},
  });
}

TEST_CASE("a stem matches only if Turkish suffixes follow, an exact entry only by itself") {
  CheckRows({
      {"Googlelamak", "Googlelamak"},
      {"Wi-Fix", "Wi - Fix"},
      {"Wi - Fi", "Wi - Fi"},
      {"Apples", "Apples"},
      {"comda", "comda"},
      {"Uzun " + std::string(300, 'a'), "Uzun " + std::string(300, 'a')},
      {"Google" + std::string(300, 'a'), "Google" + std::string(300, 'a')},
  });
}

TEST_CASE("web addresses") {
  CheckRows({
      {"www.google.com", "gugıl nokta kom"},
      {"http://ornek.com:8080/a?b=1#c", "ornek nokta kom"},
      {"https://ornek.com?a=b.c", "ornek nokta kom"},
      {"WWW.LINKEDIN.COM", "linkdin nokta kom"},
      {"https://BILGI.edu.tr", "bilgi nokta edu nokta te re"},
      {"Site: www.trt.net.tr'ye", "Site, te re te nokta net nokta te reye"},
      {"https://tbmm.gov.tr.", "te be me me nokta gov nokta te re."},
      {"www.abd.org", "a be de nokta org"},
      {"www.a1.com", "a bir nokta kom"},
      {"www.turk-telekom.com.tr", "turk tire telekom nokta kom nokta te re"},
      {"https://ali:gizli@ornek.com/x", "ornek nokta kom"},
      {"https://www.", "çift ve çift ve çift ve."},
      {"ornek.com adresine gidin.", "ornek nokta kom adresine gidin."},
      {"Ornek.com.tr'ye", "ornek nokta kom nokta te reye"},
      {"ornek.com/haber?a=1 adresi", "ornek nokta kom adresi"},
      {"Bitti.Net değil", "Bitti. Net değil"},
  });
}

TEST_CASE("email addresses") {
  CheckRows({
      {"a@b.co'm", "a et be nokta kom"},  // joining the suffix forms an entry of the lexicon
      {"googlea@b.org", "gugıla et be nokta org"},
      {"ayse_34@gmail.com'a", "ayse alt çizgi otuz dört et cimeyl nokta koma"},
      {"a-b+007@x.org, sonra", "a tire be artı sıfır sıfır yedi et iks nokta org, sonra"},
  });
}

TEST_CASE("emoji and decoration are dropped") {
  CheckRows({
      {"👍👍", ""},
      {"❤️ Merhaba 🇹🇷", "Merhaba"},
      {"👨‍👩‍👧 aile 👍🏽.", "aile."},
      {"5️⃣ kişi", "beş kişi"},
      {"• madde → sağa ★", "madde sağa"},
      {"Marka™ ©", "Marka"},
      {"5👍. kat", "beş. kat"},
  });
}

TEST_CASE("symbols that can mean something stay") {
  CheckRows({
      {"a + b = c", "a + b = c"},
      {"5 * 3", "beş * üç"},
      {"H&M", "he ve me"},
  });
}

TEST_CASE("every entry of the tables is read as it says, and the reading is stable") {
  const Data& data = TestData();
  REQUIRE(!data.abbreviations.empty());
  for (const auto& [written, abbreviation] : data.abbreviations) {
    CAPTURE(written);
    const std::string& spoken = abbreviation.spoken;
    const std::string mark = written.back() == ':' ? "," : "";
    CHECK(Normalize(written + " ev") == spoken + mark + " ev");
    CHECK(Normalize(written) == spoken + (abbreviation.ends_sentence ? "." : mark));
    CHECK(Normalize(spoken) == spoken);
    CHECK(Normalize(spoken + ".") == spoken + ".");
  }
  REQUIRE(!data.lexicon.empty());
  for (const auto& [written, lexeme] : data.lexicon) {
    CAPTURE(written);
    CHECK(Normalize(written) == lexeme.spoken);
    CHECK(Normalize(lexeme.spoken) == lexeme.spoken);
    if (!lexeme.stem) continue;
    for (std::string suffix : {"e", "i", "de", "den", "nin", "ye", "si", "ler", "lerinden", "deki", "ydi", "siz"}) {
      const std::string read = AttachHarmonized(lexeme.spoken, suffix, false);
      CHECK(Normalize(written + suffix) == read);
      CHECK(Normalize(read) == read);
    }
  }
  REQUIRE(!data.acronyms.empty());
  for (const auto& [key, acronym] : data.acronyms) {
    CAPTURE(key);
    const std::string read = Normalize(acronym.written);
    CHECK((read.find(' ') != std::string::npos) == acronym.spell);
    CHECK(Normalize(read) == read);
  }
}

TEST_CASE("every letter has a name") {
  const Data& data = TestData();
  CHECK(data.letter_names.size() == 32);  // 29 and q w x
  for (const auto& [letter, name] : data.letter_names) {
    CAPTURE(name);
    const char32_t upper = UpperTr(letter);
    CHECK(Normalize(Encode(&upper, 1)) == name);
    CHECK(Normalize(name) == name);
  }
  for (const auto& [symbol, name] : data.address_symbols) CHECK(Normalize(name) == name);
}

TEST_CASE("the phones of the lexicon are loaded for the next step") {
  const DataCopy copy;
  copy.Write("lexicon.tsv", "Rol\trol\tstem\tɾ o l\nWi-Fi\tvayfay\texact\t\n");
  std::string error;
  const std::optional<Data> data = LoadData(copy.dir(), &error);
  REQUIRE(data);
  REQUIRE(data->lexicon.size() == 2);
  CHECK(data->lexicon.at("rol").phones == "ɾ o l");
  CHECK(data->lexicon.at("rol").stem);
  CHECK(data->lexicon.at("wi-fi").phones == "");
  CHECK(!data->lexicon.at("wi-fi").stem);
}

TEST_CASE("a missing data file is reported by name") {
  for (const char* name : {"scale_words.tsv", "suffixes.tsv", "abbreviations.tsv", "acronyms.tsv", "letter_names.tsv",
                           "lexicon.tsv", "address_symbols.tsv", "roman_keywords.tsv", "numbered_streets.tsv",
                           "ruler_names.tsv", "letter_labels.tsv"}) {
    CAPTURE(name);
    const DataCopy copy;
    copy.Remove(name);
    CHECK(copy.Error() == copy.dir() + "/" + name + ": cannot read the file");
  }
}

TEST_CASE("a bad line is reported with its number") {
  const struct {
    const char *name, *content, *error;
  } rows[] = {
      {"abbreviations.tsv", "Dr.\tDoktor\n", ":1: expected 3 columns"},
      {"abbreviations.tsv", "Dr.\tDoktor\tx\n", ":1: ends_sentence must be y or n"},
      {"abbreviations.tsv", "Dr\tDoktor\tn\n", ":1: Dr has no period or colon at the end"},
      {"abbreviations.tsv", "vb.\tve benzeri\ty\nVb.\tve benzeri\ty\n", ":2: Vb. is listed twice"},
      {"numbered_streets.tsv", "Cad.\n", ":1: expected 2 columns"},
      {"numbered_streets.tsv", "Cadd.\tCadde\n", ":1: Cadd. is not in abbreviations.tsv"},
      {"numbered_streets.tsv", "Cad.\tCadde\nCad.\tCadde\n", ":2: Cad. is listed twice"},
      {"acronyms.tsv", "ABD\tx\n", ":1: type must be spell or word"},
      {"acronyms.tsv", "ABD\tspell\nabd\tword\n", ":2: abd is listed twice"},
      {"letter_names.tsv", "ab\tabe\n", ":1: ab is not one letter"},
      {"letter_names.tsv", "b\tbe\nB\tbe\n", ":2: B is listed twice"},
      {"lexicon.tsv", "Google\tgugıl\tstem\n", ":1: expected 4 columns"},
      {"lexicon.tsv", "Google\tgugıl\tx\t\n", ":1: match must be exact or stem"},
      {"lexicon.tsv", "Google\t\tstem\t\n", ":1: empty column"},
      {"lexicon.tsv", "INSTAGRAM\ta\texact\t\nİnstagram\ta\texact\t\n", ":2: İnstagram is listed twice"},
      {"address_symbols.tsv", "..\tnokta\n", ":1: .. is not one letter"},
      {"roman_keywords.tsv", "bölüm\tx\n", ":1: hundreds must be y or n"},
      {"roman_keywords.tsv", "bölüm\ty\nBölüm\ty\n", ":2: Bölüm is listed twice"},
  };
  for (const auto& row : rows) {
    CAPTURE(row.content);
    const DataCopy copy;
    copy.Write(row.name, row.content);
    CHECK(copy.Error() == copy.dir() + "/" + row.name + row.error);
  }
}

TEST_CASE("without data nothing crashes") {
  CHECK(Join(NormalizeTokens(Tokenize("Dr. TBMM'nin IV. D-5 www.trt.tr a@b.co Wi-Fi ₺5 milyon 👍"), Data())) ==
        "Dr. t b m min dördüncü d beş t r t t r a b co Wi - Fi ₺ beş milyon");
}

TEST_CASE("empty and broken input") {
  CheckRows({
      {"", ""},
      {" \t\n", ""},
      {"\xFF\xC5", ""},
      {"'", ""},
      {"&", "ve"},
      {"D\xFFr. Ali", "Doktor Ali"},
      {"D\u00ADr. Ali", "Doktor Ali"},
      {"Doc\u0327. Ali", "Doçent Ali"},
  });
}

TEST_CASE("random input does not crash and its reading is stable") {
  // Pieces that reach every rule, mixed with raw bytes and capitals.
  const char* pieces[] = {"Dr", "Dr.", "vb", "vb.", "VB.", "M.Ö.", "Ö", "No", "No.", "Sok", "SOK.", "örn", "yy.", "IV",
                          "IV.", "I.", "C.", "Bölüm", "Madde", "TBMM", "NATO", "ABD", "saat", "WhatsApp", "GOOGLE",
                          "Instagram", "Wi", "Fi", "com", "km", "KM", "m", "TL", "₺", "milyon", "bin", "5", "3,5", "12",
                          ".", ".", ",", "…", "?", "(", ")", "'", "’", "-", "–", "/", "&", "@", "%", "👍", "\uFE0F",
                          "•", "+", "MÖ", "MS", "Louis", "XIV", "Plan", "plan", "Tel", "Tel:", "D:", "K:", ".com",
                          "x.com", "Ankara", "5.", "Cad.", "m²", "=", "www.trt.net", "www.örn", "https://a", "a@b.com", "a@b.no", "a", "b", "e", "u",
                          "da", "nin", "ye", "si", "r", "z", " ", " ", " ", " ", " ", " ", " ", " "};
  std::mt19937 random(1);
  for (int round = 0; round < 40000; ++round) {
    std::string text;
    for (int i = 0; i < 10; ++i) {
      const uint32_t pick = random() % (std::size(pieces) + 6);
      if (pick < std::size(pieces)) {
        text += pieces[pick];
      } else if (pick < std::size(pieces) + 5) {
        text += char('A' + random() % 26);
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
  for (std::string unit : {"A", "B", "IV. ", "I.", "M.Ö.", "Dr.", "vb.(", "vb. ", "Wi-", "Wi-Fi", "google", "Google ",
                           "googlela", "TBMM'nin ", "D-5", "&", "👍", "www.a.", "www.b/", "a@b.co ", "₺5 bin ",
                           "₺5 bin 5 bin ", "'", "(", "A.'",
                           "Louis XIV ", "Plan B. ", "MÖ 5 ", "Tel:", "Ali/", "a.com ", "5. Sok.", "XIV "}) {
    CAPTURE(unit);
    std::string text;
    while (text.size() < 200000) text += unit;
    const auto start = std::chrono::steady_clock::now();
    Normalize(text);
    CHECK(std::chrono::steady_clock::now() - start < std::chrono::seconds(2));
  }
}

TEST_CASE("a currency sign in front is spoken after the scale word") {
  CheckRows({
      {"₺5 milyon", "beş milyon lira"},
      {"$1,5 milyar", "bir virgül beş milyar dolar"},
      {"$2,5 milyar", "iki virgül beş milyar dolar"},
      {"₺5 milyon'a", "beş milyon liraya"},
      {"₺5 milyon’a", "beş milyon liraya"},
      {"₺5 milyonluk ev", "beş milyon liralık ev"},
      {"₺5 MİLYON'DAN", "beş milyon liradan"},
      {"₺300 bin", "üç yüz bin lira"},
      {"₺300 bine", "üç yüz bin liraya"},
      {"₺2 trilyon.", "iki trilyon lira."},
      {"$5,25 milyar", "beş virgül yirmi beş milyar dolar"},
      {"₺1.500 milyon", "bin beş yüz milyon lira"},
      {"₺5milyon", "beş milyon lira"},
      {"-₺5 milyon", "eksi beş milyon lira"},
      {"₺50 bin/kg", "kilogramda elli bin lira"},
      {"₺5 milyon 300 bin'e", "beş milyon üç yüz bin liraya"},
      {"₺5 milyon 300 kişi", "beş milyon lira üç yüz kişi"},
  });
}

TEST_CASE("a word that only begins like a scale word is no scale word") {
  CheckRows({
      {"₺5 milyoner", "beş lira milyoner"},
      {"₺5 bina", "beş lira bina"},  // "bin" takes -e, not -a
      {"₺5 bingöl", "beş lira bingöl"},
      {"₺5'e milyon", "beş liraya milyon"},
      {"₺5, milyon", "beş lira, milyon"},
  });
}

TEST_CASE("the words of a scaled amount know their place") {
  CHECK(Show("₺5 milyon") == "beş 1-2 | milyon 3-9 | lira 0-1");
  CHECK(Show("₺5 milyon'a") == "beş 1-2 | milyon 3-11 | liraya 0-1");
}
