// The public interface of the text frontend: Turkish text in, words with their phones out.
#pragma once

#include <functional>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace wrenvox {

// The pause or intonation after a word.
enum class Boundary { None, Comma, Period, Question, Exclamation };

// One sound. `symbol` is one of frontend/data/phone_inventory.tsv.
struct Phone {
  std::string symbol;
  bool vowel = false;
  bool is_long = false;  // only a vowel can be long; its symbol does not contain the ː
  bool stressed = false;
};

// One spoken word.
struct Word {
  std::string text;           // as in Normalize: "iki"
  std::vector<Phone> phones;  // exactly one vowel is stressed if there is one; empty for a symbol such as a lone "-"
  int begin = 0, end = 0;     // range in the original text in UTF-16 units; the words of a number share theirs
  Boundary after = Boundary::None;
};

// Puts all of a table into `content`, as it is in frontend/data. `name` is the name of the file, such as "units.tsv".
// Returns false if there is no such table.
using TableReader = std::function<bool(const std::string& name, std::string* content)>;

// Every text is accepted. It should be UTF-8, but bytes that are not are skipped. All functions can be called from
// several threads at the same time.
class Frontend {
 public:
  // Reads the tables of frontend/data. If one is missing or has a bad line, returns null, and `error` names the file.
  // `error` can be null, and it does not change if everything is right.
  static std::unique_ptr<Frontend> Load(const std::string& data_dir, std::string* error);
  // The same without files, for example from the assets of an app. `read` is not used after the call.
  static std::unique_ptr<Frontend> Load(const TableReader& read, std::string* error);
  ~Frontend();

  // The text as it is spoken, with one space between the words and only the marks , . ? !
  // Normalizing the result again changes nothing.
  std::string Normalize(std::string_view utf8) const;

  // The words of Normalize in the same order, with their phones. The order is the spoken one: in "%20", "yüzde" comes
  // first.
  std::vector<Word> Process(std::string_view utf8) const;

 private:
  struct Impl;
  explicit Frontend(std::unique_ptr<const Impl> impl);

  std::unique_ptr<const Impl> impl_;
};

// The phones as text: "ɟeldˈin mˈi?" for "Geldin mi?"
//   - ˈ stands right before the stressed vowel and ː right behind a long one.
//   - There is one space between two words and none inside a word.
//   - The boundaries are the marks that Normalize writes: , . ? !
//   - A word without phones is left out. Its mark moves to the word before it if that one has none.
std::string ToIpa(const std::vector<Word>& words);

}  // namespace wrenvox
