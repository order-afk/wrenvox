#include "wrenvox/frontend.h"

#include <optional>
#include <utility>

#include "g2p.h"
#include "normalizer.h"
#include "stress.h"
#include "text.h"
#include "tokenizer.h"

namespace wrenvox {

namespace {

// Moves the stress to the first vowel.
void StressFirst(std::vector<Phone>* phones) {
  bool found = false;
  for (Phone& phone : *phones) {
    phone.stressed = phone.vowel && !found;
    found = found || phone.vowel;
  }
}

}  // namespace

struct Frontend::Impl {
  Data data;

  // `source` is what LoadData reads from: a directory or a reader.
  template <typename Source>
  static std::unique_ptr<Frontend> Load(const Source& source, std::string* error) {
    std::string problem;
    std::optional<Data> data = LoadData(source, &problem);
    if (!data) {
      if (error) *error = problem;
      return nullptr;
    }
    return std::unique_ptr<Frontend>(new Frontend(std::unique_ptr<const Impl>(new Impl{std::move(*data)})));
  }
};

Frontend::Frontend(std::unique_ptr<const Impl> impl) : impl_(std::move(impl)) {}

Frontend::~Frontend() = default;

std::unique_ptr<Frontend> Frontend::Load(const std::string& data_dir, std::string* error) {
  return Impl::Load(data_dir, error);
}

std::unique_ptr<Frontend> Frontend::Load(const TableReader& read, std::string* error) {
  return Impl::Load(read, error);
}

std::string Frontend::Normalize(std::string_view utf8) const {
  return Join(NormalizeTokens(Tokenize(utf8), impl_->data));
}

std::vector<Word> Frontend::Process(std::string_view utf8) const {
  std::vector<Word> words;
  for (Spoken& spoken : NormalizeTokens(Tokenize(utf8), impl_->data)) {
    const std::string lower = LowerTr(spoken.sounds_like.empty() ? spoken.text : spoken.sounds_like);
    std::vector<Phone> phones = ToPhones(lower, impl_->data);
    AssignStress(lower, &phones, impl_->data);
    if (spoken.stress_first) StressFirst(&phones);
    words.push_back({std::move(spoken.text), std::move(phones), spoken.begin, spoken.end, spoken.after});
  }
  return words;
}

std::string ToIpa(const std::vector<Word>& words) {
  std::string out;
  bool can_mark = false;  // the last word in `out` has no mark yet
  for (const Word& word : words) {
    if (!word.phones.empty()) {
      if (!out.empty()) out += ' ';
      for (const Phone& phone : word.phones) {
        if (phone.stressed) out += "ˈ";
        out += phone.symbol;
        if (phone.is_long) out += "ː";
      }
      can_mark = true;
    }
    if (can_mark && word.after != Boundary::None) {
      out += Mark(word.after);
      can_mark = false;
    }
  }
  return out;
}

}  // namespace wrenvox
