// Reading the tables of a voice folder.
#pragma once

#include <cmath>
#include <functional>
#include <sstream>
#include <string>
#include <string_view>
#include <vector>

namespace wrenvox {

std::string Quoted(std::string_view text);
std::vector<std::string> Split(const std::string& text, char separator);

// Calls `add_row` with the columns of each row. It returns what is wrong with the row, or an empty text. Empty lines
// and lines that start with "# " are skipped. On failure returns false, and *error names the file and the line.
bool ReadRows(const std::string& path, const std::function<std::string(const std::vector<std::string>& row)>& add_row,
              std::string* error);

// Returns false if something other than one finite number of at least `min` is in the text.
template <typename Number>
bool Parse(const std::string& text, Number min, Number* out) {
  std::istringstream in(text);
  return in >> *out && in.eof() && *out >= min && std::isfinite(double(*out));
}

}  // namespace wrenvox
