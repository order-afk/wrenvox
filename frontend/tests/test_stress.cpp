#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include "doctest.h"

#include <algorithm>
#include <chrono>
#include <fstream>
#include <iterator>
#include <optional>
#include <random>
#include <sstream>
#include <string>
#include <string_view>
#include <vector>

#include "g2p.h"
#include "normalizer_testing.h"
#include "stress.h"
#include "text.h"

using namespace wrenvox;

namespace {

// The stress mark goes right before the vowel, as in ToIpa.
std::string Ipa(const std::vector<Phone>& phones) {
  std::string out;
  for (const Phone& phone : phones) out += (phone.stressed ? "ˈ" : "") + phone.symbol + (phone.is_long ? "ː" : "");
  return out;
}

std::vector<Phone> Stressed(std::string_view word, const Data& data) {
  std::vector<Phone> phones = ToPhones(word, data);
  AssignStress(word, &phones, data);
  return phones;
}

std::string Say(std::string_view word, const Data& data = TestData()) { return Ipa(Stressed(word, data)); }

template <size_t N>
void CheckWords(const Row (&rows)[N]) {
  for (const Row& row : rows) {
    CAPTURE(row.input);
    CHECK(Say(row.input) == row.expected);
  }
}

// Exactly one vowel is stressed if there is a vowel, and no consonant ever is.
bool HasOneStress(const std::vector<Phone>& phones) {
  const auto count = [&phones](bool vowel, bool stressed) {
    return std::count_if(phones.begin(), phones.end(), [=](const Phone& phone) {
      return phone.vowel == vowel && phone.stressed == stressed;
    });
  };
  const bool has_vowel = count(true, true) + count(true, false) > 0;
  return count(false, true) == 0 && count(true, true) == (has_vowel ? 1 : 0);
}

Data LoadCopy(const DataCopy& copy) {
  std::string error;
  std::optional<Data> data = LoadData(copy.dir(), &error);
  REQUIRE_MESSAGE(data, error);
  return *data;
}

}  // namespace

TEST_CASE("the table of the plan") {
  CheckWords({
      {"kitap", "citˈap"},
      {"okulda", "okuɫdˈa"},
      {"elma", "elmˈa"},
      {"dondurma", "donduɾmˈa"},
      {"ankara", "ˈankaɾa"},
      {"istanbula", "istˈanbuɫa"},
      {"gelmedi", "ɟˈelmedi"},
      {"gelmiyor", "ɟˈelmijoɾ"},
      {"geliyor", "ɟelˈijoɾ"},
      {"arabayla", "aɾabˈajɫa"},
      {"yayla", "jajɫˈa"},
      {"çocukken", "tʃodʒˈukcen"},
      {"bence", "bˈendʒe"},
  });
}

TEST_CASE("a word with one vowel is stressed on it") {
  CheckWords({
      {"kar", "kˈaɾ"},
      {"kâr", "cˈaːɾ"},
      {"su", "sˈu"},
      {"o", "ˈo"},
      {"dağ", "dˈaː"},
      {"kalp", "kˈalp"},
      {"tren", "tɾˈen"},
      {"ken", "cˈen"},
      {"yor", "jˈoɾ"},
  });
}

TEST_CASE("the final syllable is the default") {
  CheckWords({
      {"araba", "aɾabˈa"},
      {"ağaç", "aˈatʃ"},
      {"dağı", "daˈɯ"},
      {"öğretmen", "øːɾetmˈen"},
      {"hayal", "hajˈaːl"},
      {"hayali", "hajaːlˈi"},
      {"kalpten", "kalptˈen"},
      {"yetmiş", "jetmˈiʃ"},
      {"kelime", "celimˈe"},
      {"yüzyıl", "jyzjˈɯɫ"},
      {"yüzyılda", "jyzjɯɫdˈa"},
  });
}

TEST_CASE("the negation stresses the syllable before -mA") {
  CheckWords({
      {"yapmadım", "jˈapmadɯm"},
      {"görmedik", "ɟˈøɾmedic"},
      {"bilmediğin", "bˈilmedijin"},
      {"olmadılar", "ˈoɫmadɯɫaɾ"},
      {"olmadıysa", "ˈoɫmadɯjsa"},
      {"gelemedi", "ɟelˈemedi"},
      {"görmüyorum", "ɟˈøɾmyjoɾum"},
      {"bilmiyor", "bˈilmijoɾ"},
      {"yemiyor", "jˈemijoɾ"},
      {"gelmeyecek", "ɟˈelmejedʒec"},
      {"gitmeyeceğim", "ɟˈitmejedʒejim"},
      {"olmayacaktır", "ˈoɫmajadʒaktɯɾ"},
      {"gelmemiş", "ɟˈelmemiʃ"},
      {"okumamış", "okˈumamɯʃ"},
      {"görülmemiştir", "ɟøɾˈylmemiʃtiɾ"},
      {"söylemedi", "søjlˈemedi"},
  });
}

TEST_CASE("-mAz keeps the final stress") {
  CheckWords({
      {"gelmez", "ɟelmˈez"},
      {"olmaz", "oɫmˈaz"},
      {"bilinmez", "bilinmˈez"},
  });
}

TEST_CASE("a word that only looks negated is not") {
  CheckWords({
      // -mA makes a noun here, and -DIr follows it.
      {"kelimedir", "celimedˈiɾ"},
      {"uygulamadır", "uj\u0261uɫamadˈɯɾ"},
      {"komedi", "komedˈi"},
      {"komediler", "komedilˈeɾ"},
      {"damadı", "damadˈɯ"},
      {"muhammedi", "muhammedˈi"},
      {"biyomedikal", "bijomedikˈaɫ"},
      {"mütemadiyen", "mytemadijˈen"},
      // There is no vowel in front of the suffix.
      {"medikal", "medikˈaɫ"},
      // The m belongs to the stem.
      {"emiyor", "emˈijoɾ"},
      {"umuyorum", "umˈujoɾum"},
      {"gömüyor", "ɟømˈyjoɾ"},
      {"yumuyor", "jumˈujoɾ"},
      {"emmiyor", "ˈemmijoɾ"},
  });
}

TEST_CASE("-(I)yor stresses its I") {
  CheckWords({
      {"gidiyor", "ɟidˈijoɾ"},
      {"diyor", "dˈijoɾ"},
      {"okuyorlar", "okˈujoɾɫaɾ"},
      {"çalışıyorsunuz", "tʃaɫɯʃˈɯjoɾsunuz"},
      {"ağrıyor", "aːɾˈɯjoɾ"},
      // These have no vowel in front of yor.
      {"yorum", "joɾˈum"},
      {"yorgun", "joɾ\u0261ˈun"},
      {"senyora", "senjoɾˈa"},
  });
}

TEST_CASE("-ylA behind a vowel stresses that vowel") {
  CheckWords({
      {"kapıyla", "kapˈɯjɫa"},
      {"anneyle", "annˈejle"},
      {"nedeniyle", "nedenˈijle"},
      {"öyle", "ˈøjle"},
      {"böyledir", "bˈøjlediɾ"},
      {"öyleyse", "ˈøjlejse"},
      {"arabaylaydı", "aɾabˈajɫajdɯ"},
      {"arabaylaymış", "aɾabˈajɫajmɯʃ"},
  });
}

TEST_CASE("a word that only ends like -ylA is not stressed before it") {
  CheckWords({
      {"tarla", "taɾɫˈa"},
      {"abla", "abɫˈa"},
      {"leyla", "lejɫˈa"},
      {"söyle", "søjlˈe"},
      {"söyledi", "søjledˈi"},
      {"yaylada", "jajɫadˈa"},
      {"ceylanı", "dʒejɫanˈɯ"},
      {"paylaş", "pajɫˈaʃ"},
      // The exception is the word, not everything behind it.
      {"yaylayla", "jajɫˈajɫa"},
  });
}

TEST_CASE("-lA behind a consonant stresses the syllable before it if lexicon.tsv has the word") {
  CheckWords({
      {"trenle", "tɾˈenle"},
      {"otobüsle", "otobˈysle"},
      {"uçakla", "utʃˈakɫa"},
      {"kontrolle", "kontɾˈolle"},
      {"dikkatle", "dikkˈatle"},
      // v1 does not know that these are nouns.
      {"okulla", "okuɫɫˈa"},
      // These are verbs, although the word before -lA is in the table.
      {"planla", "planɫˈa"},
      {"işaretle", "iʃaːɾetlˈe"},
      {"eşitle", "eʃitlˈe"},
      // Another suffix follows, so this is the verb too.
      {"planlar", "planɫˈaɾ"},
      {"planladı", "planɫadˈɯ"},
  });
}

TEST_CASE("-lArlA stresses the plural") {
  CheckWords({
      {"arabalarla", "aɾabaɫˈaɾɫa"},
      {"trenlerle", "tɾenlˈeɾle"},
      {"ilerle", "ileɾlˈe"},  // a verb
      {"parla", "paɾɫˈa"},
      {"terle", "teɾlˈe"},
  });
}

TEST_CASE("-DI, -mIş, -sA, -DIr and -CA behind a word of lexicon.tsv are never stressed") {
  CheckWords({
      {"güzeldi", "ɟyzˈeldi"},
      {"güzeldiniz", "ɟyzˈeldiniz"},
      {"güzeldiler", "ɟyzˈeldileɾ"},
      {"güzelmiş", "ɟyzˈelmiʃ"},
      {"güzelse", "ɟyzˈelse"},
      {"güzeldir", "ɟyzˈeldiɾ"},
      {"güzelce", "ɟyzˈeldʒe"},
      {"mümkünse", "mymcˈynse"},
      {"mümkündür", "mymcˈyndyɾ"},
      {"eşittir", "eʃˈittiɾ"},
      {"normaldi", "noɾmˈaldi"},
      // Verbs. Nothing tells them apart from the forms above but the word before the suffix.
      {"düzeldi", "dyzeldˈi"},
      {"geldi", "ɟeldˈi"},
      {"yaptır", "japtˈɯɾ"},
      // Other suffixes take the stress.
      {"güzeller", "ɟyzellˈeɾ"},
      {"güzelden", "ɟyzeldˈen"},
      {"trendi", "tɾendˈi"},  // "trend" and -I
      {"tarihçe", "taːɾihtʃˈe"},  // a noun
  });
}

TEST_CASE("the copula behind a vowel stresses that vowel") {
  CheckWords({
      {"hastaymış", "hastˈajmɯʃ"},
      {"hastaydı", "hastˈajdɯ"},
      {"hastaysa", "hastˈajsa"},
      {"kapalıysa", "kapaɫˈɯjsa"},
      {"iyiydi", "ijˈijdi"},
      {"evdeydiler", "evdˈejdileɾ"},
      {"kolaydı", "koɫˈajdɯ"},
      // Verbs whose stem ends in y. They have no vowel before the pattern.
      {"saymış", "sajmˈɯʃ"},
      {"giydi", "ɟijdˈi"},
      {"duysa", "dujsˈa"},
      {"kaydı", "kajdˈɯ"},
      // -sAl makes adjectives.
      {"deneysel", "denejsˈel"},
      {"yüzeyseldir", "jyzejseldˈiɾ"},
      {"günaydın", "ɟynajdˈɯn"},
      // -yDI has no t.
      {"gigabaytın", "ɟiɡabajtˈɯn"},
      {"baytı", "bajtˈɯ"},
  });
}

TEST_CASE("the endings for you, I am and we are never stressed") {
  CheckWords({
      {"varacaksınız", "vaɾadʒˈaksɯnɯz"},
      {"geleceksiniz", "ɟeledʒˈecsiniz"},
      {"öğretmensiniz", "øːɾetmˈensiniz"},
      {"gelirsiniz", "ɟelˈiɾsiniz"},
      {"gitmişsiniz", "ɟitmˈiʃsiniz"},
      {"gelmeyeceksiniz", "ɟˈelmejedʒecsiniz"},
      {"görüşürüz", "ɟøɾyʃˈyɾyz"},
      {"gideriz", "ɟidˈeɾiz"},
      {"iyiyim", "ijˈijim"},
      {"kapalıyım", "kapaɫˈɯjɯm"},
      {"iyiyiz", "ijˈijiz"},
      {"gelmeyiz", "ɟelmˈejiz"},
      {"gideceğiz", "ɟidedʒˈejiz"},
  });
}

TEST_CASE("a word that only ends like one of these endings is stressed on the last syllable") {
  CheckWords({
      // The s belongs to the noun, and -InIz means "your".
      {"dersiniz", "deɾsinˈiz"},
      {"adresiniz", "adɾesinˈiz"},
      {"şansınız", "ʃansɯnˈɯz"},
      {"lisansınız", "lisansɯnˈɯz"},
      {"faksınız", "faksɯnˈɯz"},
      {"köyüm", "cøjˈym"},
      {"giyim", "ɟijˈim"},
      {"uyum", "ujˈum"},
      {"olayım", "oɫajˈɯm"},
      {"kalsiyum", "kaɫsijˈum"},
      {"pürüz", "pyɾˈyz"},
      {"tebarüz", "tebaɾˈyz"},
      {"kerteriz", "ceɾteɾˈiz"},
      {"temayüz", "temajˈyz"},
      {"bahsiniz", "bahsinˈiz"},
      {"bursunuz", "buɾsunˈuz"},
      {"cinsiniz", "dʒinsinˈiz"},
      {"şahsınız", "ʃahsɯnˈɯz"},
      {"tersiniz", "teɾsinˈiz"},
      {"terssiniz", "tˈeɾssiniz"},  // "ters" and -sInIz
      {"hayız", "hajˈɯz"},
      {"deniz", "denˈiz"},
      {"yıldız", "jɯɫdˈɯz"},
      {"borsa", "boɾsˈa"},
      {"arsa", "aɾsˈa"},
  });
}

TEST_CASE("the condition behind -r stresses the syllable before it") {
  CheckWords({
      {"isterseniz", "istˈeɾseniz"},
      {"gelirse", "ɟelˈiɾse"},
      {"olursa", "oɫˈuɾsa"},
      {"hayırsever", "hajɯɾsevˈeɾ"},
      {"umursa", "umuɾsˈa"},
  });
}

TEST_CASE("the question particle is stressed on its first syllable") {
  CheckWords({
      {"misiniz", "mˈisiniz"},
      {"musunuz", "mˈusunuz"},
      {"mısın", "mˈɯsɯn"},
      {"müyüz", "mˈyjyz"},
      {"miyim", "mˈijim"},
      {"mıydı", "mˈɯjdɯ"},
      {"müymüş", "mˈyjmyʃ"},
      // Words that begin like it.
      {"misafir", "misafˈiɾ"},
      {"müdür", "mydˈyɾ"},
      {"mısır", "mɯsˈɯɾ"},
      // The same letters inside a word.
      {"gelmişsin", "ɟelmiʃsˈin"},
  });
}

TEST_CASE("-mAsIn stresses the syllable before it") {
  CheckWords({
      {"gelmesin", "ɟˈelmesin"},
      {"olmasınlar", "ˈoɫmasɯnɫaɾ"},
      // Behind other letters, -mA makes a noun.
      {"gelmesini", "ɟelmesinˈi"},
      {"gelmesinden", "ɟelmesindˈen"},
      // The s belongs to the noun.
      {"elmasın", "elmasˈɯn"},
      {"kümesin", "cymesˈin"},
      {"temasın", "temasˈɯn"},
  });
}

TEST_CASE("-mAdAn is a negation only in the verbs of lexicon.tsv") {
  CheckWords({
      {"gelmeden", "ɟˈelmeden"},
      {"varmadan", "vˈaɾmadan"},
      {"dönmeden", "dˈønmeden"},
      {"elmadan", "elmadˈan"},
      {"uygulamadan", "uj\u0261uɫamadˈan"},
  });
}

TEST_CASE("-ken stresses the syllable before it") {
  CheckWords({
      {"yokken", "jˈokcen"},
      {"değilken", "dejˈilcen"},
      {"gelirken", "ɟelˈiɾcen"},
      {"derken", "dˈeɾcen"},
      {"evdeyken", "evdˈejcen"},
      {"gidecekken", "ɟidedʒˈeccen"},
      {"gelmişken", "ɟelmˈiʃcen"},
      {"gelmezken", "ɟelmˈezcen"},
  });
}

TEST_CASE("a word that only ends like -ken is not stressed before it") {
  CheckWords({
      // Behind a vowel the suffix is -yken. This is -An behind a k.
      {"gereken", "ɟeɾecˈen"},
      {"çeken", "tʃecˈen"},
      {"döken", "døcˈen"},
      {"değişken", "dejiʃcˈen"},
      {"etken", "etcˈen"},
      {"yelken", "jelcˈen"},
      {"erken", "eɾcˈen"},
      {"manken", "mancˈen"},
      {"ülken", "ylcˈen"},
      // -ken has to be the end of the word.
      {"iskender", "iscendˈeɾ"},
  });
}

TEST_CASE("the leftmost of several suffixes wins") {
  CheckWords({
      {"gelmiyordu", "ɟˈelmijoɾdu"},
      {"gelmiyorken", "ɟˈelmijoɾcen"},
      {"geliyorken", "ɟelˈijoɾcen"},
      {"gelmemişken", "ɟˈelmemiʃcen"},
      {"arabaylayken", "aɾabˈajɫajcen"},
      {"bilmiyormuş", "bˈilmijoɾmuʃ"},
  });
}

TEST_CASE("a place name keeps its stress in front of suffixes") {
  CheckWords({
      {"ankaradan", "ˈankaɾadan"},
      {"ankaralı", "ˈankaɾaɫɯ"},
      {"ankaranın", "ˈankaɾanɯn"},
      {"izmirde", "ˈizmiɾde"},
      {"düzceye", "dˈyzdʒeje"},
      {"istanbul", "istˈanbuɫ"},
      {"istanbullular", "istˈanbuɫɫuɫaɾ"},
      {"istanbuldaki", "istˈanbuɫdaci"},
      {"antalyaya", "antˈaɫjaja"},
      {"adana", "adˈana"},
      {"konya", "kˈonja"},
      {"edirneden", "edˈiɾneden"},
      {"trabzonun", "tɾˈabzonun"},
      {"ığdır", "ˈɯːdɯɾ"},
      {"muğlada", "mˈuːɫada"},
      {"vanda", "vˈanda"},
      {"erzurum", "ˈeɾzuɾum"},
      {"diyarbakır", "dijˈaɾbakɯɾ"},
      {"eskişehirde", "escˈiʃehiɾde"},
      {"balıkesir", "baɫˈɯcesiɾ"},
      {"kocaeli", "kodʒˈaeli"},
      {"gaziantepten", "\u0261aziˈantepten"},
      {"türkiyenin", "tˈyɾcijenin"},
  });
  // The tokenizer drops the apostrophe, but the word is the same with it.
  CHECK(Say("İstanbul'a") == "istˈanbuɫa");
  CHECK(Say(Read("Ankara'dan").back().text) == "ˈankaɾadan");
}

TEST_CASE("the provinces whose stress the project owner decided") {
  CheckWords({
      {"ısparta", "ɯspˈaɾta"},
      {"zonguldak", "zon\u0261ˈuɫdak"},
      {"tunceli", "tˈundʒeli"},
      {"kırıkkale", "kɯɾˈɯkkale"},
      {"kırklareli", "kɯɾkɫˈaɾeli"},
      {"kahramanmaraş", "kahɾamˈanmaɾaʃ"},
      {"afyonkarahisar", "afjˈonkaɾahisaɾ"},
      {"afyonkarahisarda", "afjˈonkaɾahisaɾda"},
  });
}

TEST_CASE("another word that begins like a place name follows the other rules") {
  CheckWords({
      // The rest is not a suffix.
      {"konyak", "konjˈak"},
      {"vanilya", "vaniljˈa"},
      {"orduevi", "oɾduevˈi"},
      {"muşamba", "muʃambˈa"},
      {"ankaragücü", "ankaɾaɟydʒˈy"},
      // The rest could be one, but place_names.tsv says that these are other words.
      {"kilis", "cˈilis"},
      {"kiliste", "cˈiliste"},
      {"hatayı", "hatajˈɯ"},
      {"hatayla", "hatˈajɫa"},
      {"hatayda", "hˈatajda"},
      {"aydınlık", "ajdɯnɫˈɯk"},
      {"aydında", "ˈajdɯnda"},
      {"aydınlatan", "ajdɯnɫatˈan"},
      {"aydınlatır", "ajdɯnɫatˈɯɾ"},
      {"ağrısı", "aːɾɯsˈɯ"},
      {"ordular", "oɾduɫˈaɾ"},
  });
}

TEST_CASE("other places that are in the table") {
  CheckWords({
      {"atatürk", "atˈatyɾc"},
      {"kadıköyde", "kadˈɯcøjde"},
      {"karşıyakada", "kaɾʃˈɯjakada"},
      {"büyükdere", "byjˈycdeɾe"},
      {"karadeniz", "kaɾˈadeniz"},
      {"almanyada", "aɫmˈanjada"},
      {"amerikalı", "amˈeɾikaɫɯ"},
      {"londradan", "lˈondɾadan"},
      {"fatihten", "fˈaːtihten"},
      {"taksime", "tˈaksime"},
      {"konakta", "kˈonakta"},
      // Other words that begin like them.
      {"konaklama", "konakɫamˈa"},
      {"konaklar", "konakɫˈaɾ"},
      {"egemen", "eɟemˈen"},
      {"egemence", "eɟemendʒˈe"},
      {"fransız", "fɾansˈɯz"},
  });
}

TEST_CASE("all 81 provinces are in the table") {
  const char* provinces =
      "adana adıyaman afyonkarahisar ağrı aksaray amasya ankara antalya ardahan artvin aydın balıkesir bartın batman "
      "bayburt bilecik bingöl bitlis bolu burdur bursa çanakkale çankırı çorum denizli diyarbakır düzce edirne elazığ "
      "erzincan erzurum eskişehir gaziantep giresun gümüşhane hakkari hatay ığdır ısparta istanbul izmir kahramanmaraş "
      "karabük karaman kars kastamonu kayseri kırıkkale kırklareli kırşehir kilis kocaeli konya kütahya malatya manisa "
      "mardin mersin muğla muş nevşehir niğde ordu osmaniye rize sakarya samsun siirt sinop sivas şanlıurfa şırnak "
      "tekirdağ tokat trabzon tunceli uşak van yalova yozgat zonguldak";
  std::istringstream words(provinces);
  int count = 0;
  for (std::string word; words >> word; ++count) {
    CAPTURE(word);
    const std::vector<Phone> phones = Stressed(word, TestData());
    // No Turkish place name with several syllables is stressed on the last one.
    const auto last = std::find_if(phones.rbegin(), phones.rend(), [](const Phone& phone) { return phone.vowel; });
    const bool one_vowel = std::count_if(phones.begin(), phones.end(), [](const Phone& p) { return p.vowel; }) == 1;
    CHECK(HasOneStress(phones));
    CHECK(last->stressed == one_vowel);
  }
  CHECK(count == 81);
}

TEST_CASE("the lexicon can give the stress") {
  // The mark becomes a flag of the vowel behind it. ToPhones leaves the flag to AssignStress.
  const std::vector<Phone>& row = TestData().pronunciations.find(U"bence")->second.phones;
  REQUIRE(row.size() == 5);
  CHECK(row[1].symbol == "e");
  CHECK(Ipa(row) == "bˈendʒe");
  CHECK(Ipa(ToPhones("bence", TestData())) == "bendʒe");

  const DataCopy copy;
  copy.Write("lexicon.tsv",
             "taksi\ttaksi\tstem\ttˈaksi\n"
             "hâlâ\thâlâ\texact\thˈaːlaː\n"
             "ayol\tayol\texact\ta j ˈoɫ\n");
  const Data data = LoadCopy(copy);
  CHECK(Say("taksi", data) == "tˈaksi");
  // The stress stays on the stem.
  CHECK(Say("taksiden", data) == "tˈaksiden");
  CHECK(Say("taksiyle", data) == "tˈaksijle");
  CHECK(Say("taksim", data) == "tˈaksim");
  CHECK(Say("taksitle", data) == "taksitlˈe");
  CHECK(Say("hâlâ", data) == "hˈaːlaː");
  CHECK(Say("ayol", data) == "ajˈoɫ");
}

TEST_CASE("words that the lexicon stresses") {
  CheckWords({
      {"sence", "sˈendʒe"},
      {"bizce", "bˈizdʒe"},
      {"sizce", "sˈizdʒe"},
      {"sonra", "sˈonɾa"},
      {"şimdi", "ʃˈimdi"},
      {"nasıl", "nˈasɯɫ"},
      {"hangi", "hˈanɟi"},
      {"hangisi", "hˈanɟisi"},
      {"nerede", "nˈeɾede"},
      {"nereye", "nˈeɾeje"},
      {"nereden", "nˈeɾeden"},
      {"niçin", "nˈitʃin"},
      {"belki", "bˈelci"},
      {"ancak", "ˈandʒak"},
      {"yalnız", "jˈaɫnɯz"},
      {"henüz", "hˈenyz"},
      {"evet", "ˈevet"},
      {"hayır", "hˈajɯɾ"},
      {"lütfen", "lˈytfen"},
      // Not Kilis with an e.
      {"kilise", "cilˈise"},
      {"kiliseye", "cilˈiseje"},
      // These are other words.
      {"sonrası", "sonɾasˈɯ"},
      {"şimdilik", "ʃimdilˈic"},
  });
}

TEST_CASE("loanwords, adverbs and compounds that keep a stress of their own in front of suffixes") {
  CheckWords({
      {"numaralı", "numˈaɾaɫɯ"},
      {"liraya", "lˈiɾaja"},
      {"rotayı", "ɾˈotajɯ"},
      {"gişeler", "ɟˈiʃeleɾ"},
      {"iskelesi", "iscˈelesi"},
      {"postacı", "pˈostadʒɯ"},
      {"taksiden", "tˈaksiden"},
      {"bankada", "bˈankada"},
      {"merhabalar", "mˈeɾhabaɫaɾ"},
      {"ileride", "ilˈeɾide"},
      {"yukarıya", "jukˈaɾɯja"},
      {"aşağıdaki", "aʃˈaɯdaci"},
      {"bugünkü", "bˈuɟyncy"},
      {"karayolunda", "kaɾˈajoɫunda"},
      {"karayolları", "kaɾˈajoɫɫaɾɯ"},
      {"havalimanına", "havˈalimanɯna"},
      {"güneydoğuda", "ɟynˈejdouda"},
      {"pazartesiye", "pazˈaɾtesije"},
      {"kilometrekarede", "cilomˈetɾekaɾede"},
  });
}

TEST_CASE("a word that only begins like one of them is stressed on the last syllable") {
  CheckWords({
      {"iskeleti", "isceletˈi"},
      {"postane", "postanˈe"},
      {"postanede", "postanedˈe"},
      {"taksiti", "taksitˈi"},
      {"başkan", "baʃkˈan"},
      {"başkanı", "baʃkanˈɯ"},
      {"başkası", "baʃkasˈɯ"},
      {"içerik", "itʃeɾˈic"},
      {"kamerun", "kameɾˈun"},
      {"rotasyon", "ɾotasjˈon"},
      {"radyoloji", "ɾadjoɫoʒˈi"},
      {"aşağılama", "aʃaɯɫamˈa"},
      {"aşağılık", "aʃaɯɫˈɯk"},
  });
}

TEST_CASE("a word that ends in -yl in front of -e is not stressed like -ylA") {
  CheckWords({
      {"cimeyle", "dʒimejlˈe"},
      {"imeyle", "imejlˈe"},
      {"kokteyle", "koktejlˈe"},
  });
}

TEST_CASE("metre, litre and the units made of them are stressed on the syllable before the last one") {
  CheckWords({
      {"metre", "mˈetɾe"},
      {"kilometre", "cilomˈetɾe"},
      {"santimetre", "santimˈetɾe"},
      {"milimetre", "milimˈetɾe"},
      {"litre", "lˈitɾe"},
      {"mililitre", "mililˈitɾe"},
      // Suffixes do not move the stress.
      {"metreden", "mˈetɾeden"},
      {"kilometreye", "cilomˈetɾeje"},
      {"litrelik", "lˈitɾelic"},
  });
  CHECK(Say(Read("200 m").back().text) == "mˈetɾe");
  CHECK(Say(Read("5 km'ye").back().text) == "cilomˈetɾeje");
}

TEST_CASE("the lexicon comes before place names, those before suffixes, and the final syllable is last") {
  // -ken is a suffix with a stress of its own, but Ankara comes first.
  CHECK(Say("ankaradayken") == "ˈankaɾadajcen");
  CHECK(Say("ankaraylayken") == "ˈankaɾajɫajcen");

  const DataCopy copy;
  copy.Write("lexicon.tsv",
             "ankara\tankara\tstem\tankaɾˈa\n"
             "gelmedi\tgelmedi\texact\tɟelmˈedi\n"
             // Phones without a stress leave it to the other rules.
             "izmir\tizmir\tstem\tizmiɾ\n"
             "varken\tvarken\texact\tvaːɾcen\n"
             "masa\tmasa\tstem\tmaːsa\n");
  const Data data = LoadCopy(copy);
  CHECK(Say("ankara", data) == "ankaɾˈa");
  CHECK(Say("ankaradayken", data) == "ankaɾˈadajcen");
  CHECK(Say("gelmedi", data) == "ɟelmˈedi");
  CHECK(Say("izmirde", data) == "ˈizmiɾde");
  CHECK(Say("varken", data) == "vˈaːɾcen");
  CHECK(Say("masada", data) == "maːsadˈa");
}

TEST_CASE("phones of the lexicon can have more or fewer vowels than the spelling") {
  const DataCopy copy;
  copy.Write("lexicon.tsv",
             "tren\ttren\tstem\ttiɾen\n"
             "saat\tsaat\tstem\tsaːt\n"
             "ankara\tankara\tstem\tanɡɾ\n");
  const Data data = LoadCopy(copy);
  CHECK(Say("trenken", data) == "tiɾˈencen");
  CHECK(Say("saatken", data) == "sˈaːtcen");
  CHECK(Say("ankara", data) == "ˈan\u0261ɾ");
}

TEST_CASE("the suffixes, exceptions and places come from the tables") {
  const DataCopy copy;
  copy.Write("stress_suffixes.tsv", "CAsI\tany\tend\nlA\tconsonant\tany\ntarla\texception\t-\n");
  copy.Write("place_names.tsv", "Paris\t1\nViyana\t2\nParisli\t-\n");
  const Data data = LoadCopy(copy);
  CHECK(Say("bencesi", data) == "bˈendʒesi");
  CHECK(Say("bencesin", data) == "bendʒesˈin");
  CHECK(Say("trenle", data) == "tɾˈenle");
  CHECK(Say("tarla", data) == "taɾɫˈa");
  CHECK(Say("tarlalar", data) == "taɾɫaɫˈaɾ");
  CHECK(Say("gelmedi", data) == "ɟelmedˈi");
  CHECK(Say("ankara", data) == "ankaɾˈa");
  CHECK(Say("pariste", data) == "pˈaɾiste");
  CHECK(Say("viyanada", data) == "vijˈanada");
  CHECK(Say("parislide", data) == "paɾislidˈe");
  // A word with - is no place, whatever follows it.
  CHECK(Say("parisliler", data) == "paɾislilˈeɾ");
  CHECK(Say("parislimtrak", data) == "paɾislimtɾˈak");
}

TEST_CASE("the kinds of rows in stress_suffixes.tsv") {
  const DataCopy copy;
  copy.Write("stress_suffixes.tsv",
             "gIn\tstem\tend\n"
             "bˈAsA\tany\tany\n"
             "nˈIyA\tstart\tend\n"
             "rI\tany\tperson\n");
  copy.Write("lexicon.tsv", "tat\ttat\tstem\ttat\nkutu\tkutu\tstem\tkutu\nkap\tkap\texact\tkap\n");
  const Data data = LoadCopy(copy);
  // stem: right behind a word of the lexicon that ends in a consonant and can have suffixes.
  CHECK(Say("tatgın", data) == "tˈat\u0261ɯn");
  CHECK(Say("tatlagın", data) == "tatɫa\u0261ˈɯn");
  CHECK(Say("kutugın", data) == "kutu\u0261ˈɯn");
  CHECK(Say("kapgın", data) == "kap\u0261ˈɯn");
  CHECK(Say("yazgın", data) == "jaz\u0261ˈɯn");
  // ˈ in the letters: this vowel is stressed, but there still has to be one before the suffix.
  CHECK(Say("tabasalar", data) == "tabˈasaɫaɾ");
  CHECK(Say("basalar", data) == "basaɫˈaɾ");
  // start: the word begins with it.
  CHECK(Say("niye", data) == "nˈije");
  CHECK(Say("aniye", data) == "anijˈe");
  CHECK(Say("niyeler", data) == "nijelˈeɾ");
  // person: only the endings for a person can follow.
  for (const char* word : {"arı", "arım", "arın", "arık", "arınız", "arılar"}) {
    CAPTURE(word);
    CHECK(Say(word, data).rfind("ˈa", 0) == 0);
  }
  CHECK(Say("arılık", data) == "aɾɯɫˈɯk");
  CHECK(Say("arına", data) == "aɾɯnˈa");
}

TEST_CASE("the phones that the caller passes") {
  const auto flags = [](std::string_view word, std::vector<Phone> phones, const Data& data) {
    AssignStress(word, &phones, data);
    std::string out;
    for (const Phone& phone : phones) out += phone.stressed ? '1' : '0';
    return out;
  };
  const Phone a{"a", true}, stressed{"a", true, false, true}, t{"t"}, bad{"t", false, false, true};
  // Nothing to stress.
  CHECK(flags("ankara", {}, TestData()) == "");
  CHECK(flags("ankara", {t, t}, TestData()) == "00");
  CHECK(flags("", {t}, TestData()) == "0");
  // A stress that is there already does not count.
  CHECK(flags("tata", {t, stressed, t, a}, TestData()) == "0001");
  CHECK(flags("tata", {t, stressed, t, stressed}, TestData()) == "0001");
  CHECK(flags("tata", {bad, a, bad, a}, TestData()) == "0001");
  CHECK(flags("tt", {bad, t}, TestData()) == "00");
  // Phones that do not belong to the word.
  CHECK(flags("ankaradan", {a}, TestData()) == "1");
  CHECK(flags("gelmiyorlar", {a, a}, TestData()) == "10");
  CHECK(flags("kilise", {a}, TestData()) == "1");
  CHECK(flags("bence", {t, a, a, a}, TestData()) == "0100");
  CHECK(flags("", {a, a}, TestData()) == "01");
  CHECK(flags("su", {a, a, a}, TestData()) == "001");
  // No data.
  CHECK(flags("ankara", {a, t, a, t, a}, Data()) == "00001");
}

TEST_CASE("assigning the stress again does not change it") {
  for (const char* word : {"ankaradan", "gelmiyordu", "arabayla", "bence", "kitap", "su"}) {
    CAPTURE(word);
    std::vector<Phone> phones = Stressed(word, TestData());
    const std::string once = Ipa(phones);
    AssignStress(word, &phones, TestData());
    CHECK(Ipa(phones) == once);
  }
}

TEST_CASE("capitals, combining marks and characters without a phone") {
  CheckWords({
      {"ANKARA", "ˈankaɾa"},
      {"GELMİYOR", "ɟˈelmijoɾ"},
      {"du\u0308zceye", "dˈyzdʒeje"},
      {"arabay-la", "aɾabˈajɫa"},
      {"gel\xFFmedi", "ɟˈelmedi"},
      {"wattken", "vˈattcen"},
      {"", ""},
      {"12", ""},
      {"👍", ""},
      {"\xFF\xC5", ""},
      {"kln", "kɫn"},
  });
}

TEST_CASE("every word that the tables and the golden numbers say has one stress") {
  const Data& data = TestData();
  std::string words;
  for (const auto& [written, lexeme] : data.lexicon) words += lexeme.spoken + " ";
  for (const auto& [written, abbreviation] : data.abbreviations) words += abbreviation.spoken + " ";
  for (const auto& [symbol, unit] : data.units) words += unit.spoken + " ";
  for (const auto& [letter, name] : data.letter_names) words += name + " ";
  for (const std::string& month : data.months) words += month + " ";
  for (const Row& row : kNumbersTable) words += row.expected + " ";
  std::ifstream golden(std::string(GOLDEN_DIR) + "/turkish_numbers.txt");
  REQUIRE(golden);
  for (std::string line; std::getline(golden, line);) words += line + " ";
  const std::vector<Spoken> spoken = Read(words);
  REQUIRE(spoken.size() > 300);
  for (const Spoken& word : spoken) {
    CAPTURE(word.text);
    CHECK(HasOneStress(Stressed(word.text, data)));
  }
}

TEST_CASE("every place name and every stressed row of the lexicon has one stress in front of suffixes") {
  const Data& data = TestData();
  std::vector<std::string> stems;
  for (const auto& [name, vowel] : data.place_names) stems.push_back(Encode(name.data(), name.size()));
  for (const auto& [word, pronunciation] : data.pronunciations) stems.push_back(Encode(word.data(), word.size()));
  REQUIRE(stems.size() > 90);
  for (const std::string& stem : stems) {
    for (const char* suffix : {"", "da", "den", "lı", "ylaydı", "yken", "miyor", "medim"}) {
      CAPTURE(stem);
      CAPTURE(suffix);
      CHECK(HasOneStress(Stressed(stem + suffix, data)));
    }
  }
}

TEST_CASE("random input does not crash and has one stress") {
  const char* pieces[] = {"a",   "e",   "ı",    "i",   "o",    "u",   "ü",    "â",   "k",      "l",      "ğ",
                          "y",   "m",   "ma",   "di",  "miyor", "yor", "yla",  "yle", "ken",    "maya",   "cak",
                          "mış", "gel", "yayla", "em", "bence", "van", "ankara", "kilis", "hatay", "ler",  "den",
                          "da",  "x",   "q",    "İ",   "é",    "'",   "-",    "5",   "👍",     "\u0302", "kalp"};
  std::mt19937 random(1);
  for (int round = 0; round < 40000; ++round) {
    std::string word;
    for (int i = 0; i < 6; ++i) {
      const uint32_t pick = random() % (std::size(pieces) + 3);
      word += pick < std::size(pieces) ? std::string(pieces[pick]) : std::string(1, char(random() & 0xFF));
    }
    CAPTURE(word);
    REQUIRE(HasOneStress(Stressed(word, TestData())));
  }
}

TEST_CASE("a long word takes linear time") {
  for (std::string unit : {"a", "k", "m", "ma", "yor", "yla", "ken", "miyo", "ankara", "yayla", "da", "ğ", "\xFF"}) {
    CAPTURE(unit);
    std::string word = "ankara";
    while (word.size() < 200000) word += unit;
    std::vector<Phone> phones = ToPhones(word, TestData());
    const auto start = std::chrono::steady_clock::now();
    AssignStress(word, &phones, TestData());
    CHECK(std::chrono::steady_clock::now() - start < std::chrono::seconds(2));
    CHECK(HasOneStress(phones));
  }
}

TEST_CASE("a missing data file is reported by name") {
  for (const char* name : {"stress_suffixes.tsv", "place_names.tsv"}) {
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
      {"stress_suffixes.tsv", "ken\tany\n", ":1: expected 3 columns"},
      {"stress_suffixes.tsv", "ken\tx\tend\n", ":1: before must be any, vowel, consonant, stem, start or exception"},
      {"stress_suffixes.tsv", "ken\tany\t-\n", ":1: after must be any, end or person"},
      {"stress_suffixes.tsv", "yayla\texception\tend\n", ":1: after must be - for an exception"},
      {"stress_suffixes.tsv", "ken\tany\tend\nken\tvowel\tend\n", ":2: ken is listed twice"},
      {"stress_suffixes.tsv", "-ken\tany\tend\n", ":1: -ken has a character that is not a letter"},
      // Only A, I, C and D stand for other letters.
      {"stress_suffixes.tsv", "Ken\tany\tend\n", ":1: Ken has a character that is not a letter"},
      {"stress_suffixes.tsv", "kˈen\tany\tend\nken\tany\tend\n", ":2: ken is listed twice"},
      {"stress_suffixes.tsv", "ˈken\tany\tend\n", ":1: ˈken needs one ˈ in front of a vowel"},
      {"stress_suffixes.tsv", "kenˈ\tany\tend\n", ":1: kenˈ needs one ˈ in front of a vowel"},
      {"stress_suffixes.tsv", "kˈˈen\tany\tend\n", ":1: kˈˈen needs one ˈ in front of a vowel"},
      {"stress_suffixes.tsv", "misin\tstart\tend\n", ":1: misin needs one ˈ in front of a vowel"},
      {"stress_suffixes.tsv", "yˈayla\texception\t-\n", ":1: yˈayla has a character that is not a letter"},
      {"place_names.tsv", "Ankara\n", ":1: expected 2 columns"},
      {"place_names.tsv", "Ankara\t0\n", ":1: syllable must be - or a number from 1 to 3"},
      {"place_names.tsv", "Ankara\t4\n", ":1: syllable must be - or a number from 1 to 3"},
      {"place_names.tsv", "Ankara\t1x\n", ":1: syllable must be - or a number from 1 to 3"},
      {"place_names.tsv", "Van\t2\n", ":1: syllable must be - or 1"},
      {"place_names.tsv", "Ankara\t1\nANKARA\t2\n", ":2: ANKARA is listed twice"},
      {"place_names.tsv", "Yeni Mahalle\t2\n", ":1: Yeni Mahalle has a character that is not a letter"},
      {"place_names.tsv", "Krk\t1\n", ":1: Krk has no vowel"},
      {"lexicon.tsv", "bence\tbence\texact\tˈbendʒe\n", ":1: ˈbendʒe has a ˈ that is not in front of a vowel"},
      {"lexicon.tsv", "bence\tbence\texact\tbendʒeˈ\n", ":1: bendʒeˈ has a ˈ that is not in front of a vowel"},
      {"lexicon.tsv", "bence\tbence\texact\tbˈˈendʒe\n", ":1: bˈˈendʒe has a ˈ that is not in front of a vowel"},
      {"lexicon.tsv", "bence\tbence\texact\tbˈ endʒe\n", ":1: bˈ endʒe has a ˈ that is not in front of a vowel"},
      {"lexicon.tsv", "bence\tbence\texact\tbˈendʒˈe\n", ":1: bˈendʒˈe has more than one ˈ"},
      {"lexicon.tsv", "dağ\tdağ\texact\tdaˈː\n", ":1: daˈː has a ˈ that is not in front of a vowel"},
  };
  for (const auto& row : rows) {
    CAPTURE(row.content);
    const DataCopy copy;
    copy.Write(row.name, row.content);
    CHECK(copy.Error() == copy.dir() + "/" + row.name + row.error);
  }
}
