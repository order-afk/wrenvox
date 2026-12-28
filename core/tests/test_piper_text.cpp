// The tests write a voice folder of their own, so they need neither the voice nor Python.
// tools/test_piper_parity.py does the same with the real voice.
#include "piper_text.h"

#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include "doctest.h"

#include <stdlib.h>

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <memory>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

#include "wrenvox/frontend.h"

namespace fs = std::filesystem;
using namespace wrenvox;

namespace {

// As tools/prepare_piper_voice.py writes it, but only with the symbols that the adapter uses.
const std::string kVoice =
    "sample_rate\t22050\nhop\t256\noverlap\t12\nchunks\t48 48 64\nnoise_scale\t0.667\nlength_scale\t1\nnoise_w\t0.8\n"
    "id\t_\t0\nid\t^\t1\nid\t$\t2\nid\t \t3\nid\t!\t4\nid\t,\t8\nid\t.\t10\nid\t?\t13\nid\ta\t14\nid\tb\t15\nid\td\t17\n"
    "id\te\t18\nid\tf\t19\nid\th\t20\nid\ti\t21\nid\tj\t22\nid\tk\t23\nid\tl\t24\nid\tm\t25\nid\tn\t26\nid\to\t27\n"
    "id\tp\t28\nid\tr\t30\nid\ts\t31\nid\tt\t32\nid\tu\t33\nid\tv\t34\nid\ty\t37\nid\tz\t38\nid\tæ\t39\nid\tø\t42\n"
    "id\tœ\t45\nid\tɔ\t54\nid\tɛ\t61\nid\tɟ\t64\nid\tɡ\t66\nid\tɪ\t74\nid\tɫ\t75\nid\tɯ\t79\nid\tɾ\t92\nid\tʃ\t96\n"
    "id\tʊ\t100\nid\tʒ\t108\nid\tˈ\t120\nid\tː\t122\n";

std::string ReadFile(const std::string& path) {
  std::ifstream file(path, std::ios::binary);
  if (!file) throw std::runtime_error("cannot read " + path);
  return {std::istreambuf_iterator<char>(file), {}};
}

const std::string kMap = ReadFile(PIPER_MAP);

// The lines that are neither empty nor a comment.
std::vector<std::string> Rows(const std::string& table) {
  std::vector<std::string> rows;
  std::istringstream lines(table);
  for (std::string line; std::getline(lines, line);) {
    if (!line.empty() && line.rfind("# ", 0) != 0) rows.push_back(line);
  }
  return rows;
}

std::string Replaced(std::string text, const std::string& from, const std::string& to) {
  const size_t at = text.find("\n" + from + "\n");  // whole lines only
  if (text.rfind(from + "\n", 0) == 0) return text.replace(0, from.size(), to);
  if (at == std::string::npos) throw std::runtime_error("no line " + from);
  return text.replace(at + 1, from.size(), to);
}

struct VoiceFolder {
  VoiceFolder(const std::string& voice, const std::string& map) {
    std::string name = (fs::temp_directory_path() / "piper_text.XXXXXX").string();
    if (!mkdtemp(name.data())) throw std::runtime_error("cannot create " + name);
    path = name;
    std::ofstream(path + "/voice.tsv", std::ios::binary) << voice;
    std::ofstream(path + "/piper_map.tsv", std::ios::binary) << map;
  }
  ~VoiceFolder() { fs::remove_all(path); }
  VoiceFolder(const VoiceFolder&) = delete;
  VoiceFolder& operator=(const VoiceFolder&) = delete;

  std::string path;
};

// Why these tables cannot be loaded, without the path of the folder.
std::string Problem(const std::string& voice, const std::string& map) {
  const VoiceFolder folder(voice, map);
  std::string error;
  if (PiperTables::Load(folder.path, &error)) return "";
  if (error.rfind(folder.path + "/", 0) != 0) return "no path: " + error;
  return error.substr(folder.path.size() + 1);
}

std::vector<Clause> Clauses(std::string_view text) {
  static const std::unique_ptr<Frontend> frontend = Frontend::Load(DATA_DIR, nullptr);
  static const PiperTables tables = [] {
    const VoiceFolder folder(kVoice, kMap);
    std::string error;
    std::optional<PiperTables> loaded = PiperTables::Load(folder.path, &error);
    if (!loaded) throw std::runtime_error(error);
    return *loaded;
  }();
  REQUIRE(frontend);
  return PiperClauses(frontend->Process(text), tables);
}

std::string Repeated(const std::string& text, int count) {
  std::string out;
  for (int i = 0; i < count; ++i) out += text;
  return out;
}

using Ids = std::vector<int64_t>;

// "kar kar ... kar" as one clause that ends with the id `mark`.
Ids Kar(int count, int64_t mark) {
  Ids ids{1, 0};
  for (int i = 0; i < count; ++i) {
    if (i > 0) ids.insert(ids.end(), {3, 0});
    ids.insert(ids.end(), {23, 0, 120, 0, 14, 0, 30, 0});
  }
  ids.insert(ids.end(), {mark, 0, 2});
  return ids;
}

constexpr int64_t kComma = 8, kPeriod = 10;

}  // namespace

TEST_CASE("a word becomes the ids of the voice") {
  const std::vector<Clause> clauses = Clauses("kâr");
  REQUIRE(clauses.size() == 1);
  // ^ _ k _ j _ ˈ _ a _ ː _ r _ . _ $
  CHECK(clauses[0].ids == Ids{1, 0, 23, 0, 22, 0, 120, 0, 14, 0, 122, 0, 30, 0, 10, 0, 2});
}

TEST_CASE("a clause ends behind each mark, and the mark decides the pause") {
  const std::vector<Clause> clauses = Clauses("Geldin mi? Evet, geldim.");
  REQUIRE(clauses.size() == 3);
  CHECK(clauses[0].pause_ms == 200);
  CHECK(clauses[1].pause_ms == 100);
  CHECK(clauses[2].pause_ms == 200);
  CHECK(clauses[1].ids == Ids{1, 0, 120, 0, 18, 0, 34, 0, 61, 0, 32, 0, 8, 0, 2});
}

TEST_CASE("without a word there is no clause") {
  CHECK(Clauses("").empty());
  CHECK(Clauses("👍").empty());
}

TEST_CASE("a long clause is cut between two words") {
  // 120 phones still fit.
  std::vector<Clause> clauses = Clauses(Repeated("kar ", 40));
  REQUIRE(clauses.size() == 1);
  CHECK(clauses[0].ids == Kar(40, kPeriod));

  clauses = Clauses(Repeated("kar ", 300));
  REQUIRE(clauses.size() == 8);
  for (int i = 0; i < 7; ++i) {
    CAPTURE(i);
    CHECK(clauses[i].ids == Kar(40, kComma));
    CHECK(clauses[i].pause_ms == 0);
  }
  CHECK(clauses[7].ids == Kar(20, kPeriod));
  CHECK(clauses[7].pause_ms == 200);
}

TEST_CASE("the count starts again behind a mark") {
  const std::vector<Clause> clauses = Clauses(Repeated("kar ", 30) + "kar, " + Repeated("kar ", 31));
  REQUIRE(clauses.size() == 2);
  CHECK(clauses[0].ids == Kar(31, kComma));
  CHECK(clauses[0].pause_ms == 100);
  CHECK(clauses[1].ids == Kar(31, kPeriod));
}

TEST_CASE("a cut does not change how the next word is spoken") {
  // 200 is one word with six phones, and only three more fit.
  std::vector<Clause> clauses = Clauses(Repeated("kar ", 39) + "200");
  REQUIRE(clauses.size() == 2);
  CHECK(clauses[0].ids == Kar(39, kComma));
  // i k ˈ i j ø z .
  CHECK(clauses[1].ids == Ids{1, 0, 21, 0, 23, 0, 120, 0, 21, 0, 22, 0, 42, 0, 38, 0, 10, 0, 2});
  // At the beginning of a clause, the question particle needs its stress.
  clauses = Clauses(Repeated("kar ", 40) + "mı?");
  REQUIRE(clauses.size() == 2);
  CHECK(clauses[0].ids == Kar(40, kComma));
  // m ˈ ɯ ?
  CHECK(clauses[1].ids == Ids{1, 0, 25, 0, 120, 0, 79, 0, 13, 0, 2});
}

TEST_CASE("an endless word is cut too and loses no phone") {
  const std::vector<Clause> clauses = Clauses("kar " + Repeated("a", 4000) + " kar");
  REQUIRE(clauses.size() > 2);
  std::vector<int64_t> phones;
  for (size_t i = 0; i < clauses.size(); ++i) {
    CAPTURE(i);
    const Ids& ids = clauses[i].ids;
    const bool last = i + 1 == clauses.size();
    REQUIRE(ids.size() > 5);
    CHECK(Ids(ids.end() - 3, ids.end()) == Ids{last ? kPeriod : kComma, 0, 2});
    CHECK(clauses[i].pause_ms == (last ? 200 : 0));
    const size_t before = phones.size();
    std::copy_if(ids.begin() + 2, ids.end() - 3, std::back_inserter(phones),
                 [](int64_t id) { return id != 0 && id != 3 && id != 120; });  // pad, space and stress
    CHECK(phones.size() - before <= 120);
  }
  Ids expected(4006, 14);
  for (const size_t kar : {size_t(0), size_t(4003)}) {
    expected[kar] = 23;
    expected[kar + 2] = 30;
  }
  CHECK(phones == expected);
}

TEST_CASE("the tables have every value of the folder") {
  const VoiceFolder folder(kVoice, kMap);
  std::string error = "before";
  const std::optional<PiperTables> tables = PiperTables::Load(folder.path, &error);
  REQUIRE(tables);
  CHECK(error == "before");
  CHECK(tables->sample_rate == 22050);
  CHECK(tables->hop == 256);
  CHECK(tables->overlap == 12);
  CHECK(tables->chunks == std::vector<int>{48, 48, 64});
  CHECK(tables->noise_scale == 0.667f);
  CHECK(tables->length_scale == 1.0f);
  CHECK(tables->noise_w == 0.8f);
}

TEST_CASE("a table can have Windows line ends, and a symbol can map to nothing") {
  std::string map;
  for (const std::string& row : Rows(kMap)) map += (row == "ː\tː" ? "ː\t" : row) + "\r\n";
  CHECK(Problem(kVoice, map) == "");
}

TEST_CASE("Load names the file and what is missing in it") {
  for (const char* key : {"sample_rate", "hop", "overlap", "chunks", "noise_scale", "length_scale", "noise_w"}) {
    std::string voice;
    for (const std::string& row : Rows(kVoice)) {
      if (row.rfind(std::string(key) + "\t", 0) != 0) voice += row + "\n";
    }
    CHECK(Problem(voice, kMap) == "voice.tsv: " + std::string(key) + " is missing");
  }
  // tools/test_piper_map.py makes sure that these are all symbols of the frontend.
  const std::vector<std::string> rows = Rows(kMap);
  REQUIRE(rows.size() == 37);
  for (const std::string& row : rows) {
    CHECK(Problem(kVoice, Replaced(kMap, row, "")) ==
          "piper_map.tsv: " + row.substr(0, row.find('\t')) + " is missing");
  }
  for (const std::string& row : Rows(kVoice)) {
    if (row.rfind("id\t", 0) != 0) continue;
    const std::string symbol = row.substr(3, row.rfind('\t') - 3), problem = Problem(Replaced(kVoice, row, ""), kMap);
    CAPTURE(symbol);
    CAPTURE(problem);
    CHECK(problem.find("voice.tsv") != std::string::npos);
    CHECK(problem.find("\"" + symbol + "\"") != std::string::npos);
  }
}

TEST_CASE("Load names the file that it cannot read") {
  std::string error;
  CHECK_FALSE(PiperTables::Load("/no/such/folder", &error));
  CHECK(error == "/no/such/folder/voice.tsv: cannot read the file");

  const VoiceFolder folder(kVoice, kMap);
  fs::remove(folder.path + "/piper_map.tsv");
  CHECK_FALSE(PiperTables::Load(folder.path, &error));
  CHECK(error == folder.path + "/piper_map.tsv: cannot read the file");
}

TEST_CASE("Load names a bad line") {
  const struct {
    const char* from;
    const char* to;
    const char* problem;
  } voices[] = {
      {"hop\t256", "hop", "voice.tsv:2: "},
      {"hop\t256", "hop\t", "voice.tsv:2: "},
      {"hop\t256", "hop\t0", "voice.tsv:2: "},
      {"hop\t256", "hop\t256x", "voice.tsv:2: "},
      {"hop\t256", "hop\t99999999999", "voice.tsv:2: "},
      {"hop\t256", "hop\t256\t1", "voice.tsv:2: "},
      {"hop\t256", "hops\t256", "voice.tsv:2: "},
      {"hop\t256", "sample_rate\t22050", "voice.tsv:2: "},
      {"overlap\t12", "overlap\t-1", "voice.tsv:3: "},
      {"chunks\t48 48 64", "chunks\t", "voice.tsv:4: "},
      {"chunks\t48 48 64", "chunks\t48 0", "voice.tsv:4: "},
      {"chunks\t48 48 64", "chunks\t48 x", "voice.tsv:4: "},
      {"noise_scale\t0.667", "noise_scale\t-1", "voice.tsv:5: "},
      {"noise_scale\t0.667", "noise_scale\tnan", "voice.tsv:5: "},
      {"length_scale\t1", "length_scale\t0", "voice.tsv:6: "},
      {"id\t_\t0", "id\t_", "voice.tsv:8: "},
      {"id\t_\t0", "id\t_\t-1", "voice.tsv:8: "},
      {"id\t^\t1", "id\t_\t1", "voice.tsv:9: "},
  };
  for (const auto& row : voices) {
    CAPTURE(std::string(row.to));
    CHECK(Problem(Replaced(kVoice, row.from, row.to), kMap).rfind(row.problem, 0) == 0);
  }
  // The same cases as in tools/test_piper_map.py
  for (const std::string line : {"a", "a\ta\t", "\ta", "e\te", "a\ta  b", "a\t a", "a\ta "}) {
    CAPTURE(line);
    CHECK(Problem(kVoice, "# Comment\ne\te\n" + line + "\n").rfind("piper_map.tsv:3: ", 0) == 0);
  }
}
