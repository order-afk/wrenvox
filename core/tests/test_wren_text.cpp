// The tests write a voice.tsv of their own, so they need neither the voice nor Python.
// training/tests/test_core_parity.py compares the ids with those of the training.
#include "wren_text.h"

#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include "doctest.h"

#include <stdlib.h>

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <map>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

#include "wrenvox/frontend.h"

namespace fs = std::filesystem;
using namespace wrenvox;

namespace {

const std::string kValues =
    "type\twren1\nsample_rate\t24000\nhop\t256\nn_fft\t1024\noverlap\t8\nchunks\t24 48\ntrained_steps\t0\n";

const std::vector<std::string> kSymbols = [] {
  std::vector<std::string> symbols{"_", "^", "$", " ", ",", ".", "?", "!"};
  for (const std::string vowel : {"a", "e", "ɯ", "i", "o", "ø", "u", "y"}) {
    symbols.insert(symbols.end(), {vowel, "ˈ" + vowel, vowel + "ː", "ˈ" + vowel + "ː"});
  }
  symbols.insert(symbols.end(), {"b", "dʒ", "tʃ", "d", "f", "ɡ", "ɟ", "h", "ʒ", "k", "c", "ɫ",
                                 "l", "m",  "n",  "p", "ɾ", "s", "ʃ", "t", "v", "j", "z"});
  return symbols;
}();

std::string Line(const std::string& symbol, int number) {
  return "id\t" + symbol + "\t" + std::to_string(number) + "\n";
}

// As wrenvox_train.export writes it: the position of a symbol is its number.
const std::string kVoice = [] {
  std::string voice = kValues;
  for (size_t i = 0; i < kSymbols.size(); ++i) voice += Line(kSymbols[i], int(i));
  return voice;
}();

std::string Replaced(std::string text, const std::string& from, const std::string& to) {
  const size_t at = ("\n" + text).find("\n" + from);  // from the beginning of a line
  if (at == std::string::npos) throw std::runtime_error("no line " + from);
  return text.replace(at, from.size(), to);
}

struct VoiceFolder {
  explicit VoiceFolder(const std::string& voice) {
    std::string name = (fs::temp_directory_path() / "wren_text.XXXXXX").string();
    if (!mkdtemp(name.data())) throw std::runtime_error("cannot create " + name);
    path = name;
    std::ofstream(path + "/voice.tsv", std::ios::binary) << voice;
  }
  ~VoiceFolder() { fs::remove_all(path); }
  VoiceFolder(const VoiceFolder&) = delete;
  VoiceFolder& operator=(const VoiceFolder&) = delete;

  std::string path;
};

// Why this table cannot be loaded, without the path of the folder.
std::string Problem(const std::string& voice) {
  const VoiceFolder folder(voice);
  std::string error;
  if (WrenTables::Load(folder.path, &error)) return "";
  if (error.rfind(folder.path + "/", 0) != 0) return "no path: " + error;
  return error.substr(folder.path.size() + 1);
}

WrenTables Loaded(const std::string& voice) {
  const VoiceFolder folder(voice);
  std::string error;
  std::optional<WrenTables> tables = WrenTables::Load(folder.path, &error);
  if (!tables) throw std::runtime_error(error);
  return *tables;
}

std::vector<Word> Words(std::string_view text) {
  static const std::unique_ptr<Frontend> frontend = Frontend::Load(DATA_DIR, nullptr);
  REQUIRE(frontend);
  return frontend->Process(text);
}

std::vector<Clause> Clauses(std::string_view text) {
  static const WrenTables tables = Loaded(kVoice);
  return WrenClauses(Words(text), tables);
}

// The clauses as symbols, joined.
std::vector<std::string> Spoken(std::string_view text) {
  std::vector<std::string> spoken;
  for (const Clause& clause : Clauses(text)) {
    std::string& symbols = spoken.emplace_back();
    for (const int64_t id : clause.ids) symbols += kSymbols.at(size_t(id));
  }
  return spoken;
}

std::vector<int> Pauses(std::string_view text) {
  std::vector<int> pauses;
  for (const Clause& clause : Clauses(text)) pauses.push_back(clause.pause_ms);
  return pauses;
}

std::string Repeated(const std::string& text, int count) {
  std::string out;
  for (int i = 0; i < count; ++i) out += text;
  return out;
}

// "kar kar ... kar" as one clause with the mark at its end.
std::string Kar(int count, const std::string& mark) {
  return "^kˈaɾ" + Repeated(" kˈaɾ", count - 1) + mark + "$";
}

using Strings = std::vector<std::string>;
using Ints = std::vector<int>;

}  // namespace

TEST_CASE("a clause ends behind each mark, and the mark decides the pause") {
  CHECK(Spoken("Geldin mi? Evet, geldim.") == Strings{"^ɟeldˈin mˈi?$", "^ˈevet,$", "^ɟeldˈim.$"});
  CHECK(Pauses("Geldin mi? Evet, geldim.") == Ints{200, 100, 200});
}

TEST_CASE("without a word there is no clause") {
  for (const std::string text : {"", "👍", " ", "-"}) {
    CAPTURE(text);
    CHECK(Clauses(text).empty());
  }
}

TEST_CASE("stress and length belong to the vowel") {
  const std::vector<Clause> clauses = Clauses("kâr");
  REQUIRE(clauses.size() == 1);
  Strings symbols;
  for (const int64_t id : clauses[0].ids) symbols.push_back(kSymbols.at(size_t(id)));
  CHECK(symbols == Strings{"^", "c", "ˈaː", "ɾ", ".", "$"});
}

TEST_CASE("a word without phones is left out, and its mark moves to the word before") {
  CHECK(Spoken("iki  -  üç") == Strings{"^icˈi ˈytʃ.$"});
  CHECK(Spoken("üç - , iki") == Strings{"^ˈytʃ,$", "^icˈi.$"});
}

TEST_CASE("the readings of the frontend are kept") {
  // The changes of piper_text.cpp are for the Piper voice only: there, "iki yüz" is one word with one stress.
  CHECK(Spoken("200") == Strings{"^icˈi jˈyz.$"});
}

TEST_CASE("a long first clause is cut between two words, without a pause") {
  const std::string ten = Repeated("kar ", 10);
  CHECK(Spoken(ten) == Strings{Kar(10, ".")});
  CHECK(Clauses(ten + "o").size() == 1);  // 31 phones still fit
  CHECK(Clauses(ten + "ve").size() == 2);
  CHECK(Spoken(ten + "kar") == Strings{Kar(10, ","), Kar(1, ".")});
  CHECK(Pauses(ten + "kar") == Ints{0, 200});
}

TEST_CASE("a first word that is too long for the first clause stays whole") {
  const std::vector<Clause> clauses = Clauses(Repeated("a", 50) + " kar");
  REQUIRE(clauses.size() == 2);
  CHECK(clauses[0].ids.size() == 50 + 3);  // ^ , $
}

TEST_CASE("a later clause is cut only when it is much longer") {
  CHECK(Spoken("kar, " + Repeated("kar ", 40)) == Strings{Kar(1, ","), Kar(40, ".")});  // 120 phones still fit
  const std::string longer = "kar, " + Repeated("kar ", 90);
  CHECK(Spoken(longer) == Strings{Kar(1, ","), Kar(40, ","), Kar(40, ","), Kar(10, ".")});
  CHECK(Pauses(longer) == Ints{100, 0, 0, 200});
  // What is left of the first clause is a later one.
  CHECK(Spoken(Repeated("kar ", 60)) == Strings{Kar(10, ","), Kar(40, ","), Kar(10, ".")});
}

TEST_CASE("the count starts again behind a mark") {
  CHECK(Spoken("kar, " + Repeated("kar ", 30) + "kar, " + Repeated("kar ", 31)) ==
        Strings{Kar(1, ","), Kar(31, ","), Kar(31, ".")});
}

TEST_CASE("an endless word is cut too and loses no phone") {
  std::string phones;
  Ints counts;
  for (const Clause& clause : Clauses("kar " + Repeated("a", 400) + " kar")) {
    int count = 0;
    for (const int64_t id : clause.ids) {
      if (id < 8) continue;  // a mark, a space, ^ or $
      ++count;
      phones += kSymbols.at(size_t(id));
    }
    counts.push_back(count);
  }
  CHECK(counts == Ints{3, 120, 120, 120, 43});
  phones.erase(std::remove_if(phones.begin(), phones.end(), [](char c) { return uint8_t(c) >= 0x80; }), phones.end());
  CHECK(phones == "ka" + Repeated("a", 400) + "ka");  // the ɾ is not ASCII, and neither is the stress
}

TEST_CASE("the ids are the numbers of the folder and not the positions") {
  const int count = int(kSymbols.size());
  std::string voice = kValues;
  for (int i = 0; i < count; ++i) voice += Line(kSymbols[size_t(i)], count - 1 - i);
  std::vector<int64_t> want = Clauses("kâr")[0].ids;
  for (int64_t& id : want) id = count - 1 - id;
  CHECK(WrenClauses(Words("kâr"), Loaded(voice))[0].ids == want);
}

TEST_CASE("the tables have every value of the folder") {
  const WrenTables tables = Loaded(kVoice);
  CHECK(tables.sample_rate == 24000);
  CHECK(tables.hop == 256);
  CHECK(tables.n_fft == 1024);
  CHECK(tables.overlap == 8);
  CHECK(tables.chunks == Ints{24, 48});
  CHECK(tables.ids.size() == 63);
}

TEST_CASE("Load names the symbol that is missing, unknown or has the number of another one") {
  CHECK(Problem(kVoice) == "");
  for (size_t i = 0; i < kSymbols.size(); ++i) {
    const std::string& symbol = kSymbols[i];
    CAPTURE(symbol);
    CHECK(Problem(Replaced(kVoice, Line(symbol, int(i)), "")) ==
          "voice.tsv: the symbol \"" + symbol + "\" is missing");
  }
  CHECK(Problem(kVoice + Line("œ", 63)) == "voice.tsv:71: unknown symbol \"œ\"");
  CHECK(Problem(Replaced(kVoice, Line("b", 40), Line("b", 41))) ==
        "voice.tsv:49: \"dʒ\" has the same number as \"b\"");
  CHECK(Problem(kVoice + Line("b", 40)) == "voice.tsv:71: \"b\" is listed twice");
  // The model has no such number, and would fail only when it speaks.
  CHECK(Problem(Replaced(kVoice, Line("z", 62), Line("z", 63))) ==
        "voice.tsv:70: the number of \"z\" is not from 0 to 62");
}

TEST_CASE("Load names the key that is missing") {
  for (const std::string key : {"type", "sample_rate", "hop", "n_fft", "overlap", "chunks", "trained_steps"}) {
    std::string voice = kVoice;
    const size_t begin = ("\n" + voice).find("\n" + key + "\t");
    voice.erase(begin, voice.find('\n', begin) + 1 - begin);
    CHECK(Problem(voice) == "voice.tsv: " + key + " is missing");
  }
}

TEST_CASE("Load names a bad line") {
  const struct {
    const char* from;
    const char* to;
    const char* problem;
  } rows[] = {
      {"type\twren1", "type\twren2", "voice.tsv:1: "},
      {"hop\t256", "hop", "voice.tsv:3: "},
      {"hop\t256", "hop\t0", "voice.tsv:3: "},
      {"hop\t256", "hop\t256x", "voice.tsv:3: "},
      {"hop\t256", "hop\t256\t1", "voice.tsv:3: "},
      {"hop\t256", "hops\t256", "voice.tsv:3: "},
      {"hop\t256", "sample_rate\t24000", "voice.tsv:3: "},
      {"overlap\t8", "overlap\t-1", "voice.tsv:5: "},
      {"chunks\t24 48", "chunks\t", "voice.tsv:6: "},
      {"chunks\t24 48", "chunks\t24 0", "voice.tsv:6: "},
      {"trained_steps\t0", "trained_steps\t-1", "voice.tsv:7: "},
      {"id\t_\t0", "id\t_", "voice.tsv:8: "},
      {"id\t_\t0", "id\t_\t-1", "voice.tsv:8: "},
  };
  for (const auto& row : rows) {
    CAPTURE(std::string(row.to));
    CHECK(Problem(Replaced(kVoice, row.from, row.to)).rfind(row.problem, 0) == 0);
  }
}

TEST_CASE("Load refuses a window that does not fit the hop") {
  // With such sizes, the inverse transform would divide by zero or lose samples.
  for (const std::string n_fft : {"255", "256", "1000", "1025"}) {
    CAPTURE(n_fft);
    CHECK(Problem(Replaced(kVoice, "n_fft\t1024", "n_fft\t" + n_fft)) ==
          "voice.tsv: n_fft is not an even multiple of hop");
  }
  CHECK(Problem(Replaced(kVoice, "n_fft\t1024", "n_fft\t512")) == "");
}

TEST_CASE("a table can have Windows line ends") {
  std::string voice;
  for (const char c : kVoice) voice += c == '\n' ? "\r\n" : std::string(1, c);
  CHECK(Problem(voice) == "");
}

TEST_CASE("Load names the file that it cannot read") {
  std::string error;
  CHECK_FALSE(WrenTables::Load("/no/such/folder", &error));
  CHECK(error == "/no/such/folder/voice.tsv: cannot read the file");
}
