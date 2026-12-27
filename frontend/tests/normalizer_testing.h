// What the normalizer tests share: reading with the real data files, the table of Task 4 and a data directory to break.
#pragma once

#include "doctest.h"

#include <cstddef>
#include <filesystem>
#include <fstream>
#include <optional>
#include <random>
#include <string>
#include <string_view>
#include <vector>

#include "normalizer.h"
#include "tokenizer.h"

namespace wrenvox {

inline const Data& TestData() {
  static const Data data = [] {
    std::string error;
    std::optional<Data> loaded = LoadData(DATA_DIR, &error);
    if (!loaded) FAIL(error);
    return *loaded;
  }();
  return data;
}

inline std::vector<Spoken> Read(std::string_view text) { return NormalizeTokens(Tokenize(text), TestData()); }

inline std::string Normalize(std::string_view text) { return Join(Read(text)); }

// The words with their ranges: `iki 0-3 | yüz 0-3`.
inline std::string Show(std::string_view text) {
  std::string out;
  for (const Spoken& word : Read(text)) {
    if (!out.empty()) out += " | ";
    out += word.text + " " + std::to_string(word.begin) + "-" + std::to_string(word.end);
  }
  return out;
}

struct Row {
  std::string input, expected;
};

// The table of Task 4 in the plan.
const Row kNumbersTable[] = {
    {"200 m sonra 2. çıkıştan çıkın.", "iki yüz metre sonra ikinci çıkıştan çıkın."},
    {"3,5 km devam edin.", "üç buçuk kilometre devam edin."},
    {"0,5 km", "yarım kilometre"},
    {"3,5 kilo", "üç virgül beş kilo"},
    {"2,05", "iki virgül sıfır beş"},
    {"1.500 TL'ye", "bin beş yüz liraya"},
    {"1.250,75 TL", "bin iki yüz elli lira yetmiş beş kuruş"},
    {"₺150", "yüz elli lira"},
    {"Saat 15:30'da", "Saat on beş otuzda"},
    {"Saat 15.30'da", "Saat on beş otuzda"},
    {"09:05", "dokuz sıfır beş"},
    {"14:00'te", "on dörtte"},
    {"12.05.2026", "on iki mayıs iki bin yirmi altı"},
    {"29 Ekim 1923'te", "yirmi dokuz Ekim bin dokuz yüz yirmi üçte"},
    {"%20'si", "yüzde yirmisi"},
    {"%3,5'i", "yüzde üç virgül beşi"},
    {"10-15 dakika", "on on beş dakika"},
    {"No: 12/3", "numara on iki bölü üç"},
    {"0532 123 45 67", "sıfır beş yüz otuz iki yüz yirmi üç kırk beş altmış yedi"},
    {"100 km/sa", "saatte yüz kilometre"},
    {"-5°C", "eksi beş derece"},
    {"24°C", "yirmi dört derece"},
    {"yıl 1990.", "yıl bin dokuz yüz doksan."},
    {"Sultan 2. Mehmet", "Sultan ikinci Mehmet"},
    {"Saat 5. Ahmet geldi.", "Saat beş. Ahmet geldi."},
    {"12345678901234", "bir iki üç dört beş altı yedi sekiz dokuz sıfır bir iki üç dört"},
};

// Checks the reading, and that reading the result again does not change it.
template <size_t N>
void CheckRows(const Row (&rows)[N]) {
  for (const Row& row : rows) {
    CAPTURE(row.input);
    CHECK(Normalize(row.input) == row.expected);
    CHECK(Normalize(row.expected) == row.expected);
  }
}

// A copy of the data directory in which one file can be replaced or removed.
class DataCopy {
 public:
  DataCopy() : dir_(std::filesystem::temp_directory_path() / ("wrenvox_data_" + std::to_string(std::random_device()()))) {
    std::filesystem::copy(DATA_DIR, dir_);
  }
  ~DataCopy() { std::filesystem::remove_all(dir_); }

  void Write(const char* name, std::string_view content) const {
    std::ofstream(dir_ / name, std::ios::binary) << content;
  }
  void Remove(const char* name) const { std::filesystem::remove(dir_ / name); }
  std::string dir() const { return dir_.string(); }

  // Empty if the data loads.
  std::string Error() const {
    std::string error;
    const bool loaded = LoadData(dir(), &error).has_value();
    CHECK(loaded == error.empty());
    return error;
  }

 private:
  std::filesystem::path dir_;
};

}  // namespace wrenvox
