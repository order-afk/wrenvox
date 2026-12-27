#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include "doctest.h"

#include <chrono>
#include <fstream>
#include <iterator>
#include <map>
#include <optional>
#include <random>
#include <string>
#include <string_view>
#include <vector>

#include "g2p.h"
#include "normalizer_testing.h"

using namespace wrenvox;

namespace {

// The inventory that the project owner approved. The value is true for a vowel.
const std::map<std::string, bool> kInventory = {
    {"a", true},  {"e", true},   {"ɯ", true},   {"i", true},       {"o", true},       {"ø", true},  {"u", true},
    {"y", true},  {"b", false},  {"dʒ", false}, {"tʃ", false},     {"d", false},      {"f", false}, {"\u0261", false},
    {"ɟ", false}, {"h", false},  {"ʒ", false},  {"k", false},      {"c", false},      {"ɫ", false}, {"l", false},
    {"m", false}, {"n", false},  {"p", false},  {"ɾ", false},      {"s", false},      {"ʃ", false}, {"t", false},
    {"v", false}, {"j", false},  {"z", false},
};

std::string Ipa(const std::vector<Phone>& phones) {
  std::string out;
  for (const Phone& phone : phones) out += phone.symbol + (phone.is_long ? "ː" : "");
  return out;
}

std::string Say(std::string_view word) { return Ipa(ToPhones(word, TestData())); }

// Each phone by itself, with its flags: `d a:VL`.
std::string Flags(std::string_view word) {
  std::string out;
  for (const Phone& phone : ToPhones(word, TestData())) {
    if (!out.empty()) out += ' ';
    out += phone.symbol;
    if (phone.vowel || phone.is_long || phone.stressed) out += ':';
    if (phone.vowel) out += 'V';
    if (phone.is_long) out += 'L';
    if (phone.stressed) out += 'S';
  }
  return out;
}

template <size_t N>
void CheckWords(const Row (&rows)[N]) {
  for (const Row& row : rows) {
    CAPTURE(row.input);
    CHECK(Say(row.input) == row.expected);
  }
}

// Every phone is in the inventory, only vowels are long and nothing is stressed yet.
bool IsValid(const std::vector<Phone>& phones) {
  for (const Phone& phone : phones) {
    const auto found = kInventory.find(phone.symbol);
    if (found == kInventory.end() || found->second != phone.vowel) return false;
    if ((phone.is_long && !phone.vowel) || phone.stressed) return false;
  }
  return true;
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
      {"kar", "kaɾ"},
      {"kâr", "caːɾ"},
      {"kitap", "citap"},
      {"ekmek", "ecmec"},
      {"gel", "ɟel"},
      {"kol", "koɫ"},
      {"yıl", "jɯɫ"},
      {"dağ", "daː"},
      {"saat", "saat"},
      {"dağı", "daɯ"},
      {"yağmur", "jaːmuɾ"},
      {"değil", "dejil"},
      {"eğlence", "ejlendʒe"},
      {"öğretmen", "øːɾetmen"},
      {"soğuk", "souk"},
      {"ağaç", "aatʃ"},
      {"kalp", "kalp"},
      {"rol", "ɾol"},
      {"hayal", "hajaːl"},
  });
}

TEST_CASE("the inventory file has the approved phones") {
  std::ifstream file(std::string(DATA_DIR) + "/phone_inventory.tsv");
  std::map<std::string, bool> inventory;
  for (std::string line; std::getline(file, line);) {
    if (line.empty() || line[0] == '#') continue;
    const std::string symbol = line.substr(0, line.find('\t'));
    CAPTURE(symbol);
    CHECK(inventory.insert({symbol, line.find("\tvowel\t") != std::string::npos}).second);
  }
  CHECK(inventory == kInventory);
}

TEST_CASE("every letter has its phone") {
  CheckWords({
      {"a", "a"},  {"b", "b"}, {"c", "dʒ"}, {"ç", "tʃ"}, {"d", "d"},      {"e", "e"}, {"f", "f"}, {"g", "\u0261"},
      {"ğ", ""},   {"h", "h"}, {"ı", "ɯ"},  {"i", "i"},  {"j", "ʒ"},      {"k", "k"}, {"l", "ɫ"}, {"m", "m"},
      {"n", "n"},  {"o", "o"}, {"ö", "ø"},  {"p", "p"},  {"r", "ɾ"},      {"s", "s"}, {"ş", "ʃ"}, {"t", "t"},
      {"u", "u"},  {"ü", "y"}, {"v", "v"},  {"y", "j"},  {"z", "z"},      {"â", "a"}, {"î", "i"}, {"û", "u"},
  });
}

TEST_CASE("k, g and l follow the vowel of their syllable") {
  CheckWords({
      {"okul", "okuɫ"},
      {"gül", "ɟyl"},
      {"göl", "ɟøl"},
      {"kapı", "kapɯ"},
      {"gün", "ɟyn"},
      {"kır", "kɯɾ"},
      {"gaz", "\u0261az"},
      {"küçük", "cytʃyc"},
      {"dakika", "dacika"},
      {"ilkokul", "ilkokuɫ"},
      {"bilgi", "bilɟi"},
      {"olgun", "oɫ\u0261un"},
  });
}

TEST_CASE("of several consonants only the last one belongs to the vowel behind them") {
  CheckWords({
      {"türkçe", "tyɾctʃe"},
      {"elektrik", "electɾic"},
      {"bisiklet", "bisiclet"},
      {"program", "pɾo\u0261ɾam"},
      {"renk", "ɾenc"},
      {"halk", "haɫk"},
      // At the start of a word there is no vowel in front of them.
      {"kral", "kɾaɫ"},
      {"klima", "clima"},
      {"grip", "ɟɾip"},
      {"kln", "kɫn"},
  });
}

TEST_CASE("k, g and l are palatal in front of â and û") {
  CheckWords({
      {"kâ", "ca"},
      {"gâ", "ɟa"},
      {"lâ", "la"},
      {"kû", "cu"},
      {"gû", "ɟu"},
      {"lû", "lu"},
      {"hikâye", "hicaje"},
      {"dükkân", "dyccan"},
      {"mahkûm", "mahcum"},
      {"kâğıt", "caɯt"},
      {"lâkin", "lacin"},
      {"millî", "milli"},
  });
}

TEST_CASE("ğ is j between e or i and a front vowel") {
  CheckWords({
      {"diğer", "dijeɾ"},
      {"eğer", "ejeɾ"},
      {"beğen", "bejen"},
      {"iyiliği", "ijiliji"},
      {"eğü", "ejy"},
  });
}

TEST_CASE("ğ is j behind e if no vowel follows") {
  CheckWords({
      {"eğ", "ej"},
      {"değnek", "dejnec"},
      {"eğri", "ejɾi"},
  });
}

TEST_CASE("ğ is silent between any other two vowels") {
  CheckWords({
      {"doğa", "doa"},
      {"sığınak", "sɯɯnak"},
      {"öğe", "øe"},
      {"düğün", "dyyn"},
      {"eğa", "ea"},
      {"iğa", "ia"},
      {"iğı", "iɯ"},
      {"ağe", "ae"},
  });
}

TEST_CASE("ğ lengthens any other vowel if no vowel follows") {
  CheckWords({
      {"iğne", "iːne"},
      {"oğlum", "oːɫum"},
      {"sığ", "sɯː"},
      {"çiğ", "tʃiː"},
      {"tuğla", "tuːɫa"},
      {"düğme", "dyːme"},
      {"öğle", "øːle"},
  });
}

TEST_CASE("ğ without a vowel in front of it is silent") {
  CheckWords({
      {"ğa", "a"},
      {"arğa", "aɾa"},
      {"ağğa", "aːa"},
      {"eğğe", "eje"},
      {"ğğğ", ""},
  });
}

TEST_CASE("q, w and x are read as k, v and ks") {
  CheckWords({
      {"q", "k"},
      {"w", "v"},
      {"x", "ks"},
      {"qatar", "kataɾ"},
      {"iq", "ic"},
      {"web", "veb"},
      // The k of x ends the syllable in front of it.
      {"max", "maks"},
      {"taxi", "taksi"},
      {"exit", "ecsit"},
      {"extra", "ecstɾa"},
      {"xenon", "csenon"},
  });
}

TEST_CASE("the flags of the phones") {
  CHECK(Flags("dağ") == "d a:VL");
  CHECK(Flags("ağaç") == "a:V a:V tʃ");
  CHECK(Flags("öğretmen") == "ø:VL ɾ e:V t m e:V n");
  CHECK(Flags("cığ") == "dʒ ɯ:VL");
  CHECK(Flags("taxi") == "t a:V k s i:V");
  CHECK(Flags("qwü") == "c v y:V");
  CHECK(Flags("hayal") == "h a:V j a:VL l");
  CHECK(Flags("hayali") == "h a:V j a:VL l i:V");
}

TEST_CASE("a stem of the lexicon keeps its phones in front of suffixes") {
  CheckWords({
      {"kalpten", "kalpten"},
      {"kalpler", "kalpleɾ"},
      {"kalplerimizdeki", "kalpleɾimizdeci"},
      {"rolü", "ɾoly"},
      {"rolden", "ɾolden"},
      {"rolmüş", "ɾolmyʃ"},
      {"hayaller", "hajaːlleɾ"},
      {"hayalin", "hajaːlin"},
  });
}

TEST_CASE("the l of kilo and of the units that begin with it is palatal") {
  CheckWords({
      {"kilo", "cilo"},
      {"kiloda", "ciloda"},
      {"kiloluk", "ciloɫuk"},
      {"kilogram", "cilo\u0261ɾam"},
      {"kilograma", "cilo\u0261ɾama"},
      {"kilometre", "cilometɾe"},
      {"kilometreye", "cilometɾeje"},
      {"kilometrelik", "cilometɾelic"},
      {"kilometrekare", "cilometɾekaɾe"},
      {"kilometrekarede", "cilometɾekaɾede"},
      {"kilovat", "cilovat"},
      {"kilovatlık", "cilovatɫɯk"},
  });
  CHECK(Say(Read("5 km'ye").back().text) == "cilometɾeje");
}

TEST_CASE("loanwords with a palatal l or a long vowel") {
  CheckWords({
      {"kontrolü", "kontɾoly"},
      {"terminalden", "teɾminalden"},
      {"planı", "planɯ"},
      {"klasik", "klasic"},
      {"lale", "laːle"},
      {"hâlde", "haːlde"},
      {"tarihi", "taːɾihi"},
      {"işaretli", "iʃaːɾetli"},
      {"milattan", "miːlattan"},
      {"mesafeyi", "mesaːfeji"},
      {"resmî", "ɾesmiː"},
      // The dark l stays in these.
      {"futbol", "futboɫ"},
      {"blok", "bɫok"},
      {"dolar", "doɫaɾ"},
      {"planör", "pɫanøɾ"},
  });
}

TEST_CASE("the two consonants of a pair in a loanword are the same") {
  CheckWords({
      {"dikkat", "dikkat"},
      {"dikkatli", "dikkatli"},
      {"mahalle", "mahalle"},
      {"mahallesi", "mahallesi"},
  });
}

TEST_CASE("a stem whose last letter changes keeps its phones") {
  CheckWords({
      {"kalbi", "kalbi"},
      {"kalbimiz", "kalbimiz"},
      {"klasiği", "klasiji"},
      {"uçağa", "utʃaa"},
      {"uçağı", "utʃaɯ"},
      {"kalbur", "kaɫbuɾ"},
  });
}

TEST_CASE("another word that begins like a stem follows the rules") {
  CheckWords({
      {"roland", "ɾoɫand"},
      {"rolando", "ɾoɫando"},
      {"kalpak", "kaɫpak"},
      {"hayalet", "hajalet"},
      {"parol", "paɾoɫ"},
      {"kal", "kaɫ"},
  });
}

TEST_CASE("what can follow a stem comes from suffixes.tsv") {
  const DataCopy copy;
  copy.Write("suffixes.tsv", "and\n");
  const Data data = LoadCopy(copy);
  CHECK(Ipa(ToPhones("roland", data)) == "ɾoland");
  CHECK(Ipa(ToPhones("rolda", data)) == "ɾoɫda");
}

TEST_CASE("the lexicon is searched for the spoken form") {
  const DataCopy copy;
  copy.Write("lexicon.tsv",
             "Google\tgugıl\tstem\t\u0261uː\u0261ɯl\n"
             "lale\tlale\texact\tlaːle\n"
             "al\tal\tstem\tal\n"
             "ala\tala\tstem\taːla\n");
  const Data data = LoadCopy(copy);
  CHECK(Ipa(ToPhones("gugılda", data)) == "\u0261uː\u0261ɯlda");
  CHECK(Ipa(ToPhones("google", data)) == "\u0261oo\u0261le");
  CHECK(Ipa(ToPhones("lale", data)) == "laːle");
  CHECK(Ipa(ToPhones("laleler", data)) == "ɫaleleɾ");
  // The longest stem wins, but only if a suffix follows it.
  CHECK(Ipa(ToPhones("aladan", data)) == "aːladan");
  CHECK(Ipa(ToPhones("alacak", data)) == "aɫadʒak");
  CHECK(Ipa(ToPhones("alın", data)) == "alɯn");
}

TEST_CASE("a word that sounds different from the ordinary word with the same spelling") {
  const DataCopy copy;
  copy.Write("lexicon.tsv",
             "çekin\tçekin\texact\ttʃecin\n"
             "check-in\tçekin\tstem\ttʃeːcin\n"
             "Wi-Fi\tvayfay\tstem\tvaːjfaj\n"
             "WiFi\tvayfay\tstem\tvajfaːj\n");
  const Data data = LoadCopy(copy);
  const auto say = [&data](std::string_view text) {
    std::string out;
    for (const Spoken& word : NormalizeTokens(Tokenize(text), data)) {
      out += word.text + " " + Ipa(ToPhones(word.sounds_like.empty() ? word.text : word.sounds_like, data)) + " ";
    }
    return out;
  };
  CHECK(say("çekin") == "çekin tʃecin ");
  CHECK(say("check-in") == "çekin tʃeːcin ");
  CHECK(say("Check-in'de") == "çekinde tʃeːcinde ");
  // The row above gave the spoken word its phones. This one keeps them for itself.
  CHECK(say("Wi-Fi vayfay WiFi'yi") == "vayfay vaːjfaj vayfay vaːjfaj vayfayı vajfaːjɯ ");
}

TEST_CASE("the phones of the lexicon can have spaces between them") {
  const DataCopy copy;
  copy.Write("lexicon.tsv", "aça\taça\texact\ta t ʃ aː\nece\tece\texact\tetʃe\n");
  const Data data = LoadCopy(copy);
  const std::vector<Phone> apart = ToPhones("aça", data);
  REQUIRE(apart.size() == 4);
  CHECK(apart[1].symbol == "t");
  CHECK(apart[2].symbol == "ʃ");
  CHECK(apart[3].is_long);
  const std::vector<Phone> joined = ToPhones("ece", data);
  REQUIRE(joined.size() == 3);
  CHECK(joined[1].symbol == "tʃ");
}

TEST_CASE("a lexicon row that only gives phones does not change the normalizer") {
  // Read as an entry of the normalizer, "rolü" would become "rolu".
  for (std::string text : {"Rolü hayali Kalpler", "Kalpten rolden hayalin", "rol kalp hayal"}) {
    CHECK(Normalize(text) == text);
  }
  CHECK(Normalize("HAYALİ KALP") == "hayali kalp");
}

TEST_CASE("capitals, combining marks and characters without a phone") {
  CheckWords({
      {"KALPTEN", "kalpten"},
      {"IĞDIR", "ɯːdɯɾ"},
      {"dag\u0306", "daː"},
      {"ka\u0302r", "caːɾ"},
      {"İstanbul'a", "istanbuɫa"},
      {"k-â", "ca"},
      {"", ""},
      {" ", ""},
      {"12", ""},
      {"👍", ""},
      {"\xFF\xC5", ""},
      {"da\xFFğ", "daː"},
  });
  CHECK(Say(std::string_view("a\0b", 3)) == "ab");
}

TEST_CASE("without data nothing crashes") {
  CHECK(ToPhones("kâğıt", Data()).empty());
  CHECK(ToPhones("", Data()).empty());
}

TEST_CASE("a letter that the inventory does not have is skipped") {
  const DataCopy copy;
  copy.Write("phone_inventory.tsv", "e\tvowel\te\nl\tpalatal\tl\nn\tconsonant\tn\n");
  copy.Write("foreign_letters.tsv", "x\tn\n");
  copy.Write("lexicon.tsv", "com\tkom\texact\t\n");
  CHECK(Ipa(ToPhones("eğlen", LoadCopy(copy))) == "een");
}

TEST_CASE("every word that the tables say has valid phones") {
  const Data& data = TestData();
  std::string words;
  for (const auto& [written, lexeme] : data.lexicon) words += lexeme.spoken + " ";
  for (const auto& [written, abbreviation] : data.abbreviations) words += abbreviation.spoken + " ";
  for (const auto& [symbol, unit] : data.units) words += unit.spoken + " ";
  for (const auto& [letter, name] : data.letter_names) words += name + " ";
  for (const std::string& month : data.months) words += month + " ";
  const std::vector<Spoken> spoken = Read(words);
  REQUIRE(spoken.size() > 100);
  for (const Spoken& word : spoken) {
    CAPTURE(word.text);
    const std::vector<Phone> phones = ToPhones(word.text, data);
    CHECK(!phones.empty());
    CHECK(IsValid(phones));
  }
}

TEST_CASE("random input does not crash and has only phones of the inventory") {
  const char* pieces[] = {"a", "e", "ı", "i", "o", "ö", "u", "ü", "â", "î", "û", "k", "g", "l", "ğ", "ğ", "ğ", "q",
                          "w", "x", "ç", "ş", "j", "r", "K", "Ğ", "İ", "I", "é", "ß", "'", "-", "5", " ", "👍",
                          "\u0306", "\u0302", "\u00AD", "kalp", "rol", "hayal", "ler", "den", "ü"};
  std::mt19937 random(1);
  for (int round = 0; round < 40000; ++round) {
    std::string word;
    for (int i = 0; i < 8; ++i) {
      const uint32_t pick = random() % (std::size(pieces) + 4);
      word += pick < std::size(pieces) ? std::string(pieces[pick]) : std::string(1, char(random() & 0xFF));
    }
    CAPTURE(word);
    REQUIRE(IsValid(ToPhones(word, TestData())));
  }
}

TEST_CASE("a long word takes linear time") {
  for (std::string unit : {"a", "k", "ğ", "ağ", "eğ", "x", "kâ", "kalp", "hayal", "rolden", "ler", "-", "\xFF"}) {
    CAPTURE(unit);
    std::string word = "rol";
    while (word.size() < 200000) word += unit;
    const auto start = std::chrono::steady_clock::now();
    ToPhones(word, TestData());
    CHECK(std::chrono::steady_clock::now() - start < std::chrono::seconds(2));
  }
}

TEST_CASE("a missing data file is reported by name") {
  for (const char* name : {"phone_inventory.tsv", "foreign_letters.tsv"}) {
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
      {"phone_inventory.tsv", "a\tvowel\n", ":1: expected 3 columns"},
      {"phone_inventory.tsv", "a\tx\ta\n", ":1: type must be vowel, consonant or palatal"},
      {"phone_inventory.tsv", "a\tvowel\ta\na\tvowel\tâ\n", ":2: a is listed twice"},
      {"phone_inventory.tsv", "a\tvowel\ta\ne\tvowel\tea\n", ":2: a letter of e has another phone"},
      {"foreign_letters.tsv", "x\n", ":1: expected 2 columns"},
      {"foreign_letters.tsv", "xx\tks\n", ":1: xx is not one letter"},
      {"foreign_letters.tsv", "x\tks\nX\tz\n", ":2: X is listed twice"},
      {"foreign_letters.tsv", "x\tkq\n", ":1: kq has a letter without a phone"},
      {"lexicon.tsv", "rol\trol\tstem\tɾo1\n", ":1: ɾo1 has a phone that is not in phone_inventory.tsv"},
      // An ASCII g instead of U+0261.
      {"lexicon.tsv", "gol\tgol\tstem\tgol\n", ":1: gol has a phone that is not in phone_inventory.tsv"},
      {"lexicon.tsv", "rol\trol\tstem\tɾolː\n", ":1: ɾolː has a ː that is not behind a vowel"},
      {"lexicon.tsv", "rol\trol\tstem\tɾoːːl\n", ":1: ɾoːːl has a ː that is not behind a vowel"},
      {"lexicon.tsv", "rol\trol\tstem\tːɾol\n", ":1: ːɾol has a ː that is not behind a vowel"},
      {"lexicon.tsv", "rol\trol\tstem\t \n", ":1: phones has only spaces"},
      {"lexicon.tsv", "e-posta\te posta\tstem\teposta\n", ":1: phones are for one word, not for e posta"},
      {"lexicon.tsv", "rol\trol\tstem\tɾol\nrol\trol\tstem\tɾol\n", ":2: rol has phones already"},
  };
  for (const auto& row : rows) {
    CAPTURE(row.content);
    const DataCopy copy;
    copy.Write(row.name, row.content);
    CHECK(copy.Error() == copy.dir() + "/" + row.name + row.error);
  }
}
