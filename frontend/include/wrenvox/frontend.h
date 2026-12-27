// The public interface of the text frontend.
#pragma once

#include <string>

namespace wrenvox {

// One sound. `symbol` is one of frontend/data/phone_inventory.tsv.
struct Phone {
  std::string symbol;
  bool vowel = false;
  bool is_long = false;  // only a vowel can be long; its symbol does not contain the ː
  bool stressed = false;
};

// The pause or intonation after a word.
enum class Boundary { None, Comma, Period, Question, Exclamation };

}  // namespace wrenvox
