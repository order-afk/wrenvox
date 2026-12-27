#include "normalizer.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <fstream>
#include <initializer_list>
#include <iterator>
#include <string_view>
#include <utility>

#include "numbers.h"
#include "text.h"

namespace wrenvox {
namespace {

std::vector<std::string> Split(std::string_view text, char separator) {
  std::vector<std::string> parts;
  for (size_t end; (end = text.find(separator)) != std::string_view::npos; text.remove_prefix(end + 1)) {
    parts.emplace_back(text.substr(0, end));
  }
  parts.emplace_back(text);
  return parts;
}

std::u32string ToChars(std::string_view utf8) {
  std::u32string out;
  for (const Char& c : Decode(utf8)) out += c.cp;
  return out;
}

// --- Data files ---

struct TableRow {
  int line;
  std::vector<std::string> columns;
};

// One TSV file. Empty lines and lines that start with # are skipped. After an error, the file has no rows.
class Table {
 public:
  Table(const std::string& dir, const char* name, size_t columns, std::string* error)
      : path_(dir + "/" + name), error_(error) {
    std::ifstream file(path_, std::ios::binary);
    if (!file) {
      Fail(0, "cannot read the file");
      return;
    }
    int number = 0;
    for (std::string line; std::getline(file, line);) {
      ++number;
      if (!line.empty() && line.back() == '\r') line.pop_back();
      if (line.empty() || line[0] == '#') continue;
      std::vector<std::string> parts = Split(line, '\t');
      if (parts.size() != columns) {
        Fail(number, "expected " + std::to_string(columns) + " columns");
        return;
      }
      if (std::any_of(parts.begin(), parts.end(), [](const std::string& part) { return part.empty(); })) {
        Fail(number, "empty column");
        return;
      }
      rows_.push_back({number, std::move(parts)});
    }
    if (rows_.empty()) Fail(0, "no rows");
  }

  // Line 0 stands for the whole file. Always returns false.
  bool Fail(int line, const std::string& message) {
    *error_ = path_ + (line > 0 ? ":" + std::to_string(line) : "") + ": " + message;
    rows_.clear();
    return false;
  }

  bool ok() const { return !rows_.empty(); }
  const std::vector<TableRow>& rows() const { return rows_; }

 private:
  std::string path_;
  std::string* error_;
  std::vector<TableRow> rows_;
};

bool LoadUnits(const std::string& dir, Data* data, std::string* error) {
  Table units(dir, "units.tsv", 3, error);
  if (!units.ok()) return false;
  for (const auto& [line, columns] : units.rows()) {
    const std::string &symbol = columns[0], &front_suffix = columns[2];
    if (front_suffix != "y" && front_suffix != "n") return units.Fail(line, "front_suffix must be y or n");
    if (!data->units.insert({symbol, {columns[1], front_suffix == "y", ""}}).second) {
      return units.Fail(line, symbol + " is listed twice");
    }
  }
  Table subunits(dir, "subunits.tsv", 2, error);
  if (!subunits.ok()) return false;
  for (const auto& [line, columns] : subunits.rows()) {
    const auto unit = data->units.find(columns[0]);
    if (unit == data->units.end()) return subunits.Fail(line, columns[0] + " is not in units.tsv");
    unit->second.subunit = columns[1];
  }
  return true;
}

bool LoadWords(const std::string& dir, const char* name, std::set<std::string>* words, std::string* error) {
  const Table table(dir, name, 1, error);
  for (const TableRow& row : table.rows()) words->insert(LowerTr(row.columns[0]));
  return table.ok();
}

bool LoadMonths(const std::string& dir, std::vector<std::string>* months, std::string* error) {
  Table table(dir, "months.tsv", 1, error);
  if (!table.ok()) return false;
  if (table.rows().size() != 12) return table.Fail(0, "expected 12 rows");
  for (const TableRow& row : table.rows()) months->push_back(row.columns[0]);
  return true;
}

bool LoadSuffixes(const std::string& dir, std::vector<std::u32string>* suffixes, std::string* error) {
  const Table table(dir, "suffixes.tsv", 1, error);
  for (const TableRow& row : table.rows()) suffixes->push_back(ToChars(row.columns[0]));
  return table.ok();
}

// --- Suffixes ---

// `pattern` is a letter of suffixes.tsv.
bool MatchesLetter(char32_t pattern, char32_t letter) {
  switch (pattern) {
    case U'A': return letter == U'a' || letter == U'e';
    case U'I': return letter == U'ı' || letter == U'i' || letter == U'u' || letter == U'ü';
    case U'C': return letter == U'c' || letter == U'ç';
    case U'D': return letter == U'd' || letter == U't';
    default: return letter == pattern;
  }
}

// True if the lowercase letters are one or more suffixes in a row. This does not check that they fit each other.
bool IsSuffix(std::u32string_view letters, const std::vector<std::u32string>& suffixes) {
  constexpr size_t kMaxLength = 32;  // longer than any real one; it bounds the search in a long word
  if (letters.empty() || letters.size() > kMaxLength) return false;
  std::array<bool, kMaxLength + 1> reached{true};
  for (size_t i = 0; i < letters.size(); ++i) {
    if (!reached[i]) continue;
    const std::u32string_view rest = letters.substr(i);
    for (const std::u32string& suffix : suffixes) {
      if (suffix.size() <= rest.size() && std::equal(suffix.begin(), suffix.end(), rest.begin(), MatchesLetter)) {
        reached[i + suffix.size()] = true;
      }
    }
  }
  return reached[letters.size()];
}

// --- The text of a number token ---

// True for an empty text.
bool AllDigits(std::string_view text) {
  return std::all_of(text.begin(), text.end(), [](char c) { return c >= '0' && c <= '9'; });
}

// For at most 18 digits.
uint64_t ToInt(std::string_view digits) {
  uint64_t n = 0;
  for (char c : digits) n = n * 10 + uint64_t(c - '0');
  return n;
}

// Reads digits of any length. Leading zeros are spoken, as in the phone number 0532. That is what Fraction does too.
std::string ReadDigits(std::string_view digits) { return Fraction(digits); }

std::string ReadOrdinal(std::string_view digits) {
  if (digits.size() <= 18) return Ordinal(ToInt(digits));
  // Too long for an integer. Like Ordinal above 10^12: the last digit carries the suffix.
  return SpellDigits(digits.substr(0, digits.size() - 1)) + " " + Ordinal(ToInt(digits.substr(digits.size() - 1)));
}

struct Decimal {
  std::string whole;     // without the periods between the thousands
  std::string fraction;  // empty if there is no comma
};

// Accepts 1250 | 1.250 | 1250,75 | 1.250,75.
std::optional<Decimal> ParseDecimal(std::string_view text) {
  const size_t comma = text.find(',');
  Decimal number;
  if (comma != std::string_view::npos) number.fraction = text.substr(comma + 1);
  const std::vector<std::string> groups = Split(text.substr(0, comma), '.');
  // 0.500 has a decimal point, not a thousands separator.
  if (groups.size() > 1 && (groups[0].size() > 3 || groups[0][0] == '0')) return std::nullopt;
  for (size_t i = 0; i < groups.size(); ++i) {
    if (i > 0 && groups[i].size() != 3) return std::nullopt;
    number.whole += groups[i];
  }
  if (!AllDigits(number.whole) || !AllDigits(number.fraction)) return std::nullopt;
  return number;
}

bool IsZero(std::string_view digits) { return digits.find_first_not_of('0') == std::string_view::npos; }

// Every reader below returns an empty text if the token does not have its form.

// 12.05.2026
std::string ReadDate(std::string_view text, const std::vector<std::string>& months) {
  const std::vector<std::string> parts = Split(text, '.');
  if (parts.size() != 3 || parts[0].size() > 2 || parts[1].size() > 2 || parts[2].size() != 4) return "";
  if (!AllDigits(parts[0]) || !AllDigits(parts[1]) || !AllDigits(parts[2])) return "";
  const uint64_t day = ToInt(parts[0]), month = ToInt(parts[1]);
  if (day < 1 || day > 31 || month < 1 || month > months.size()) return "";
  return Cardinal(day) + " " + months[month - 1] + " " + ReadDigits(parts[2]);
}

// 15:30, or 15.30 with a period as the separator. Full hours have no minutes: 14:00 is "on dört".
std::string ReadClock(std::string_view text, char separator) {
  const std::vector<std::string> parts = Split(text, separator);
  if (parts.size() != 2 || parts[0].size() > 2 || parts[1].size() != 2) return "";
  if (!AllDigits(parts[0]) || !AllDigits(parts[1])) return "";
  const uint64_t hour = ToInt(parts[0]);
  if (hour > 24 || ToInt(parts[1]) > 59) return "";
  return Cardinal(hour) + (IsZero(parts[1]) ? "" : " " + ReadDigits(parts[1]));
}

// Any other mix of digits and separators, such as 3.5 and 1.2.3. A colon is silent.
std::string ReadParts(std::string_view text) {
  std::string out;
  while (!text.empty()) {
    const size_t end = std::min(text.find_first_of(".,:"), text.size());
    if (!out.empty()) out += ' ';
    out += ReadDigits(text.substr(0, end));
    if (end == text.size()) break;
    if (text[end] == '.') out += " nokta";
    if (text[end] == ',') out += " virgül";
    text.remove_prefix(end + 1);
  }
  return out;
}

// `clock` allows a time with a period.
std::string ReadNumberText(std::string_view text, bool clock, const Data& data) {
  if (std::string date = ReadDate(text, data.months); !date.empty()) return date;
  if (std::string time = ReadClock(text, ':'); !time.empty()) return time;
  if (clock) {
    if (std::string time = ReadClock(text, '.'); !time.empty()) return time;
  }
  if (const std::optional<Decimal> number = ParseDecimal(text)) {
    return ReadDigits(number->whole) + (number->fraction.empty() ? "" : " virgül " + ReadDigits(number->fraction));
  }
  return ReadParts(text);
}

// 3,5 -> "üç buçuk", 0,5 -> "yarım".
std::string ReadHalf(std::string_view text) {
  const std::optional<Decimal> number = ParseDecimal(text);
  if (!number || number->fraction != "5") return "";
  return IsZero(number->whole) ? "yarım" : ReadDigits(number->whole) + " buçuk";
}

// --- Tokens ---

bool IsDash(const Token& token) {
  for (const char* dash : {"-", "\u2010", "\u2011", "\u2012", "\u2013", "\u2212"}) {
    if (token.text == dash) return true;
  }
  return false;
}

Boundary BoundaryOf(const std::string& punct) {
  if (punct == "?") return Boundary::Question;
  if (punct == "!") return Boundary::Exclamation;
  if (punct == "." || punct == "…") return Boundary::Period;
  if (punct == "," || punct == ";" || punct == ":") return Boundary::Comma;
  return Boundary::None;
}

// Of several marks in a row, the one that says most about the intonation counts: "mi?!" is a question.
int Strength(Boundary boundary) {
  switch (boundary) {
    case Boundary::None: return 0;
    case Boundary::Comma: return 1;
    case Boundary::Period: return 2;
    case Boundary::Exclamation: return 3;
    case Boundary::Question: return 4;
  }
  return 0;
}

// True if the symbol means the unit even without a number: "5 milyon TL", "kg başına". A single letter (m, L) and a
// symbol with a vowel (sa) can be something else.
bool StandsAlone(const std::string& symbol) {
  const std::vector<Char> chars = Decode(symbol);
  for (const Char& c : chars) {
    if (std::u32string_view(U"aeıioöuüâîû").find(LowerTr(c.cp)) != std::u32string_view::npos) return false;
  }
  return chars.size() > 1 || (!chars.empty() && LowerTr(chars[0].cp) == UpperTr(chars[0].cp));
}

class Normalizer {
 public:
  Normalizer(const std::vector<Token>& tokens, const Data& data) : tokens_(tokens), data_(data) {}

  std::vector<Spoken> Run() {
    while (pos_ < tokens_.size()) {
      const Token& token = tokens_[pos_];
      if (token.kind == Kind::Number) {
        ReadNumber(nullptr);
      } else if (token.kind == Kind::Punct) {
        ReadPunct();
      } else if (!ReadSign() && !ReadNumara() && !ReadLoneUnit()) {
        PassThrough();
      }
    }
    return std::move(out_);
  }

 private:
  // What the last token was. A dash behind it can mean "to".
  enum class After { Other, Number, Unit };

  struct UnitMatch {
    const Unit* unit;
    std::string symbol, suffix;
    int begin, end;
    size_t tokens;
  };

  struct ScaleMatch {
    std::string word, suffix;
  };

  bool Is(size_t i, std::string_view text) const { return i < tokens_.size() && tokens_[i].text == text; }
  bool IsNumber(size_t i) const { return i < tokens_.size() && tokens_[i].kind == Kind::Number; }

  // A symbol can be two tokens: ° and C.
  std::optional<UnitMatch> FindUnit(size_t i) const {
    if (i >= tokens_.size()) return std::nullopt;
    const Token& first = tokens_[i];
    if (i + 1 < tokens_.size() && first.suffix.empty() && !tokens_[i + 1].space_before) {
      const Token& second = tokens_[i + 1];
      const auto found = data_.units.find(first.text + second.text);
      if (found != data_.units.end()) {
        return UnitMatch{&found->second, found->first, second.suffix, first.begin, second.end, 2};
      }
    }
    const auto found = data_.units.find(first.text);
    if (found == data_.units.end()) return std::nullopt;
    return UnitMatch{&found->second, found->first, first.suffix, first.begin, first.end, 1};
  }

  // "milyon", also with a suffix: the tokenizer turns "milyon'a" into "milyona". The suffix has to fit the word, because
  // "bine" is "bin" with a suffix but "bina" is another word.
  std::optional<ScaleMatch> FindScale(size_t i) const {
    if (i >= tokens_.size() || tokens_[i].kind != Kind::Word) return std::nullopt;
    const std::string text = LowerTr(tokens_[i].text + tokens_[i].suffix);
    for (const std::string& word : data_.scale_words) {
      if (text.compare(0, word.size(), word) != 0) continue;
      const std::string suffix = text.substr(word.size());
      if (suffix.empty() ||
          (IsSuffix(ToChars(suffix), data_.suffixes) && AttachHarmonized(word, suffix, false) == text)) {
        return ScaleMatch{word, suffix};
      }
    }
    return std::nullopt;
  }

  bool IsPercent(size_t i) const {
    if (!Is(i, "%") || !IsNumber(i + 1)) return false;
    // In "20% 5" the sign belongs to the number before it.
    return !tokens_[i + 1].space_before || tokens_[i].space_before || i == 0;
  }

  // ₺150
  bool IsCurrencyPrefix(size_t i) const {
    return IsNumber(i + 1) && !tokens_[i + 1].space_before && tokens_[i].kind == Kind::Symbol &&
           tokens_[i].suffix.empty() && data_.units.count(tokens_[i].text) > 0;
  }

  bool StartsAmount(size_t i) const { return IsNumber(i) || IsPercent(i) || IsCurrencyPrefix(i); }

  void Emit(std::string_view words, int begin, int end) {
    for (std::string& word : Split(words, ' ')) {
      if (!word.empty()) out_.push_back({std::move(word), begin, end, Boundary::None});
    }
  }

  void EmitUnit(const std::string& spoken, bool front, const std::string& suffix, int begin, int end) {
    Emit(AttachHarmonized(spoken, suffix, front), begin, end);
  }

  // Marks where an amount begins, unless a sign or the first part of a range already did.
  void StartAmount() {
    if (!in_amount_) amount_start_ = out_.size();
  }

  // Ends the handling of a token that is not part of an amount.
  void Leave() {
    ++pos_;
    after_ = After::Other;
    in_amount_ = false;
  }

  // A dash, % or currency sign that belongs to the number behind it.
  bool ReadSign() {
    const Token& token = tokens_[pos_];
    if (IsCurrencyPrefix(pos_)) {
      ++pos_;
      ReadNumber(&token);
      return true;
    }
    if (IsPercent(pos_)) {
      StartAmount();
      Emit("yüzde", token.begin, token.end);
    } else if (IsDash(token) && StartsAmount(pos_ + 1)) {
      const bool space_behind = tokens_[pos_ + 1].space_before;
      if (after_ != After::Other && token.space_before == space_behind) {
        // A range: the dash is silent. A unit ends the amount, so "10 km-20 km/sa" has two of them.
        ++pos_;
        in_amount_ = after_ == After::Number;
        return true;
      }
      const bool detached = pos_ == 0 || token.space_before || tokens_[pos_ - 1].kind == Kind::Punct;
      if (space_behind || !detached) return false;
      StartAmount();
      Emit("eksi", token.begin, token.end);
    } else {
      return false;
    }
    ++pos_;
    in_amount_ = true;
    clock_ = false;
    last_word_.clear();
    return true;
  }

  // Reads the number at pos_ and the unit behind it. `currency` is the sign in front of it or null.
  void ReadNumber(const Token* currency) {
    const Token& number = tokens_[pos_++];
    const std::string last_word = std::exchange(last_word_, "");
    clock_ = last_word.rfind("saat", 0) == 0 || (in_amount_ && clock_);
    StartAmount();
    in_amount_ = false;
    after_ = After::Number;

    if (currency) {
      const Unit& unit = data_.units.at(currency->text);
      const UnitMatch match{&unit, currency->text, number.suffix, currency->begin, currency->end, 0};
      if (number.suffix.empty() && FindScale(pos_)) {
        ReadScaledAmount(number, match);
      } else {
        ReadQuantity(number, match);
      }
      return;
    }
    if (number.suffix.empty()) {
      const std::optional<UnitMatch> unit = FindUnit(pos_);
      // In "15 ₺50" the sign belongs to the number behind it.
      if (unit && !(IsCurrencyPrefix(pos_) && tokens_[pos_].space_before)) {
        ReadQuantity(number, *unit);
        return;
      }
      if (AllDigits(number.text) && Is(pos_, ".") && !tokens_[pos_].space_before && GoesOn(pos_ + 1) &&
          data_.not_ordinal_after.count(last_word) == 0) {
        Emit(ReadOrdinal(number.text), number.begin, tokens_[pos_].end);
        ++pos_;
        return;
      }
      if (pos_ < tokens_.size() && tokens_[pos_].suffix.empty() &&
          data_.half_before.count(LowerTr(tokens_[pos_].text)) > 0) {
        if (const std::string half = ReadHalf(number.text); !half.empty()) {
          Emit(half, number.begin, number.end);
          return;
        }
      }
    }
    Emit(AttachSuffix(ReadNumberText(number.text, clock_, data_), number.suffix), number.begin, number.end);
    if (number.suffix.empty() && Is(pos_, "/") && IsNumber(pos_ + 1)) {
      Emit("bölü", tokens_[pos_].begin, tokens_[pos_].end);
      ++pos_;
      in_amount_ = true;
    }
  }

  // "₺5 milyon 300 bin": the currency comes after the last scale word and takes its suffix. pos_ is at the first one.
  void ReadScaledAmount(const Token& number, const UnitMatch& currency) {
    const Token* count = &number;
    std::string suffix;
    for (std::optional<ScaleMatch> scale = FindScale(pos_); scale; scale = FindScale(pos_)) {
      const std::string half = data_.half_before.count(scale->word) > 0 ? ReadHalf(count->text) : "";
      Emit(half.empty() ? ReadNumberText(count->text, false, data_) : half, count->begin, count->end);
      Emit(scale->word, tokens_[pos_].begin, tokens_[pos_].end);
      ++pos_;
      suffix = scale->suffix;
      if (!suffix.empty() || !IsNumber(pos_) || !tokens_[pos_].suffix.empty() || !FindScale(pos_ + 1)) break;
      count = &tokens_[pos_++];
    }
    after_ = After::Unit;
    ReadPer(&suffix);
    EmitUnit(currency.unit->spoken, currency.unit->front_suffix, suffix, currency.begin, currency.end);
  }

  // "100 km/sa": what is behind the slash is spoken before the amount, and its suffix moves to the end.
  void ReadPer(std::string* suffix) {
    if (!suffix->empty() || !Is(pos_, "/")) return;
    const std::optional<UnitMatch> per = FindUnit(pos_ + 1);
    if (!per) return;
    std::vector<Spoken> amount(std::make_move_iterator(out_.begin() + std::ptrdiff_t(amount_start_)),
                               std::make_move_iterator(out_.end()));
    out_.resize(amount_start_);
    EmitUnit(per->unit->spoken, per->unit->front_suffix, "de", per->begin, per->end);
    std::move(amount.begin(), amount.end(), std::back_inserter(out_));
    *suffix = per->suffix;
    pos_ += 1 + per->tokens;
  }

  // Reads a number with its unit. pos_ is behind the number.
  void ReadQuantity(const Token& number, const UnitMatch& match) {
    pos_ += match.tokens;
    after_ = After::Unit;
    const Unit& unit = *match.unit;
    std::string suffix = match.suffix;

    ReadPer(&suffix);
    const std::optional<Decimal> decimal = ParseDecimal(number.text);
    if (!unit.subunit.empty() && decimal && decimal->fraction.size() == 2) {
      const bool has_subunits = !IsZero(decimal->fraction);
      if (!has_subunits || !IsZero(decimal->whole)) {
        Emit(ReadDigits(decimal->whole), number.begin, number.end);
        EmitUnit(unit.spoken, unit.front_suffix, has_subunits ? "" : suffix, match.begin, match.end);
      }
      if (has_subunits) {
        Emit(Cardinal(ToInt(decimal->fraction)), number.begin, number.end);
        EmitUnit(unit.subunit, false, suffix, match.begin, match.end);
      }
      return;
    }
    const std::string half = ReadHalf(number.text);
    Emit(half.empty() ? ReadNumberText(number.text, false, data_) : half, number.begin, number.end);
    EmitUnit(unit.spoken, unit.front_suffix, suffix, match.begin, match.end);
  }

  // True if the token shows that a period in front of it does not end the sentence.
  bool GoesOn(size_t i) const {
    if (i >= tokens_.size()) return false;
    const Token& token = tokens_[i];
    return token.kind == Kind::Word || token.kind == Kind::Number || token.text == "," ||
           (IsDash(token) && !token.space_before);
  }

  // "No: 12", "No.5" and "no 5". Every other abbreviation belongs into a table.
  bool ReadNumara() {
    const Token& token = tokens_[pos_];
    if (token.kind != Kind::Word || !token.suffix.empty() || LowerTr(token.text) != "no") return false;
    const size_t next = pos_ + (Is(pos_ + 1, ":") || Is(pos_ + 1, ".") ? 2 : 1);
    if (!IsNumber(next)) return false;
    Emit("numara", token.begin, token.end);
    Leave();
    pos_ = next;
    last_word_ = "numara";
    return true;
  }

  // A unit without a number in front of it.
  bool ReadLoneUnit() {
    const std::optional<UnitMatch> match = FindUnit(pos_);
    if (!match || (match->suffix.empty() && !StandsAlone(match->symbol))) return false;
    EmitUnit(match->unit->spoken, match->unit->front_suffix, match->suffix, match->begin, match->end);
    Leave();
    pos_ += match->tokens - 1;
    last_word_.clear();
    return true;
  }

  void PassThrough() {
    const Token& token = tokens_[pos_];
    std::string text = token.text + token.suffix;
    // Joining can form a unit: T'L. It is read now, because it would be read the next time.
    if (!token.suffix.empty() && StandsAlone(text)) {
      if (const auto found = data_.units.find(text); found != data_.units.end()) text = found->second.spoken;
    }
    last_word_ = token.kind == Kind::Word ? LowerTr(text) : "";
    Emit(text, token.begin, token.end);
    Leave();
  }

  void ReadPunct() {
    const std::string& text = tokens_[pos_].text;
    const Boundary boundary = BoundaryOf(text);
    if (!out_.empty() && Strength(boundary) > Strength(out_.back().after)) out_.back().after = boundary;
    if (text != ":") last_word_.clear();  // "Sayfa: 5." is the same as "Sayfa 5."
    Leave();
  }

  const std::vector<Token>& tokens_;
  const Data& data_;
  size_t pos_ = 0;
  std::vector<Spoken> out_;
  std::string last_word_;    // lowercase; empty if something else than a colon came after it
  After after_ = After::Other;
  bool in_amount_ = false;   // the next number continues the amount that starts at amount_start_
  size_t amount_start_ = 0;  // index in out_
  bool clock_ = false;       // the last number came after "saat", so 15.30 is a time
};

}  // namespace

std::optional<Data> LoadData(const std::string& dir, std::string* error) {
  Data data;
  if (!LoadUnits(dir, &data, error) || !LoadWords(dir, "not_ordinal_after.tsv", &data.not_ordinal_after, error) ||
      !LoadWords(dir, "half_before.tsv", &data.half_before, error) || !LoadMonths(dir, &data.months, error) ||
      !LoadWords(dir, "scale_words.tsv", &data.scale_words, error) ||
      !LoadSuffixes(dir, &data.suffixes, error)) {
    return std::nullopt;
  }
  return data;
}

std::vector<Spoken> NormalizeTokens(const std::vector<Token>& tokens, const Data& data) {
  return Normalizer(tokens, data).Run();
}

std::string Join(const std::vector<Spoken>& words) {
  std::string out;
  for (const Spoken& word : words) {
    if (!out.empty()) out += ' ';
    out += word.text;
    switch (word.after) {
      case Boundary::None: break;
      case Boundary::Comma: out += ','; break;
      case Boundary::Period: out += '.'; break;
      case Boundary::Question: out += '?'; break;
      case Boundary::Exclamation: out += '!'; break;
    }
  }
  return out;
}

}  // namespace wrenvox
