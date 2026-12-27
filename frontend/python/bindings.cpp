// The text frontend as the Python module _native. src/wrenvox_frontend/__init__.py is the interface for users.
#include <pybind11/native_enum.h>
#include <pybind11/pybind11.h>
#include <pybind11/stl.h>
#include <pybind11/stl/filesystem.h>

#include <algorithm>
#include <filesystem>
#include <memory>
#include <string>
#include <vector>

#include "text.h"
#include "wrenvox/frontend.h"

namespace py = pybind11;
using namespace wrenvox;

namespace {

bool IsHighSurrogate(char32_t cp) { return cp >= 0xD800 && cp <= 0xDBFF; }
bool IsLowSurrogate(char32_t cp) { return cp >= 0xDC00 && cp <= 0xDFFF; }

// The text as UTF-8, for which pybind11 would raise an error if the text has surrogates. Two that belong together
// become their character, as in UTF-16. A lone one becomes a zero-width space: the frontend drops that character, but
// it counts as one UTF-16 unit, so the words behind it keep their positions.
std::string Utf8(const py::str& text) {
  const Py_ssize_t length = PyUnicode_GET_LENGTH(text.ptr());
  std::u32string cps;
  cps.reserve(size_t(length));
  for (Py_ssize_t i = 0; i < length; ++i) {
    char32_t cp = PyUnicode_READ_CHAR(text.ptr(), i);
    if (IsHighSurrogate(cp) || IsLowSurrogate(cp)) {
      const char32_t next = i + 1 < length ? PyUnicode_READ_CHAR(text.ptr(), i + 1) : 0;
      if (IsHighSurrogate(cp) && IsLowSurrogate(next)) {
        cp = 0x10000 + ((cp - 0xD800) << 10) + (next - 0xDC00);
        ++i;
      } else {
        cp = 0x200B;
      }
    }
    cps += cp;
  }
  return Encode(cps.data(), cps.size());
}

std::unique_ptr<Frontend> LoadFrontend(const std::filesystem::path& data_dir) {
  std::string error;
  std::unique_ptr<Frontend> frontend = Frontend::Load(data_dir.string(), &error);
  if (!frontend) throw py::value_error(error);
  return frontend;
}

// The functions of Frontend release the lock of Python, so that several threads can read texts at the same time.

std::string Normalize(const Frontend& frontend, const py::str& text) {
  const std::string utf8 = Utf8(text);
  py::gil_scoped_release release;
  return frontend.Normalize(utf8);
}

std::vector<Word> Process(const Frontend& frontend, const py::str& text) {
  const std::string utf8 = Utf8(text);
  py::gil_scoped_release release;
  return frontend.Process(utf8);
}

std::string TextToIpa(const Frontend& frontend, const py::str& text) { return ToIpa(Process(frontend, text)); }

bool Equal(const Phone& a, const Phone& b) {
  return a.symbol == b.symbol && a.vowel == b.vowel && a.is_long == b.is_long && a.stressed == b.stressed;
}

bool Equal(const Word& a, const Word& b) {
  return a.text == b.text && a.begin == b.begin && a.end == b.end && a.after == b.after &&
         std::equal(a.phones.begin(), a.phones.end(), b.phones.begin(), b.phones.end(),
                    [](const Phone& p, const Phone& q) { return Equal(p, q); });
}

// <Phone 'a' vowel long stressed>
std::string Show(const Phone& phone) {
  return "<Phone '" + phone.symbol + "'" + (phone.vowel ? " vowel" : "") + (phone.is_long ? " long" : "") +
         (phone.stressed ? " stressed" : "") + ">";
}

// <Word 'mi' [mˈi] 7-9 Boundary.QUESTION>
py::str Show(const Word& word) {
  Word unmarked = word;
  unmarked.after = Boundary::None;
  return py::str("<Word {!r} [{}] {}-{} {}>").format(word.text, ToIpa({unmarked}), word.begin, word.end, word.after);
}

}  // namespace

PYBIND11_MODULE(_native, m) {
  // None is a keyword of Python, so the names are in capitals, as the names of constants are.
  py::native_enum<Boundary>(m, "Boundary", "enum.Enum", "The pause or intonation after a word.")
      .value("NONE", Boundary::None)
      .value("COMMA", Boundary::Comma)
      .value("PERIOD", Boundary::Period)
      .value("QUESTION", Boundary::Question)
      .value("EXCLAMATION", Boundary::Exclamation)
      .finalize();

  py::class_<Phone>(m, "Phone", "One sound.")
      .def_readonly("symbol", &Phone::symbol, "One of the symbols in phone_inventory.tsv.")
      .def_readonly("vowel", &Phone::vowel)
      .def_readonly("is_long", &Phone::is_long, "Only a vowel can be long. Its symbol does not contain the ː.")
      .def_readonly("stressed", &Phone::stressed)
      .def("__eq__", [](const Phone& a, const Phone& b) { return Equal(a, b); }, py::is_operator())
      .def("__repr__", [](const Phone& phone) { return Show(phone); });

  py::class_<Word>(m, "Word", "One spoken word.")
      .def_readonly("text", &Word::text, "The word as in normalize.")
      .def_readonly("phones", &Word::phones, "A new list each time. It is empty for a symbol such as a lone \"-\".")
      .def_readonly("begin", &Word::begin, "Where it begins in the original text, in UTF-16 units.")
      .def_readonly("end", &Word::end, "Where it ends in the original text, in UTF-16 units.")
      .def_readonly("after", &Word::after, "The Boundary after the word.")
      .def("__eq__", [](const Word& a, const Word& b) { return Equal(a, b); }, py::is_operator())
      .def("__repr__", [](const Word& word) { return Show(word); });

  py::class_<Frontend>(m, "Frontend", "The functions of this module with the tables of another folder.")
      .def(py::init(&LoadFrontend), py::arg("data_dir"),
           "Reads the tables. Raises a ValueError that names the file if one is missing or has a bad line.")
      .def("normalize", &Normalize, py::arg("text"))
      .def("to_ipa", &TextToIpa, py::arg("text"))
      .def("process", &Process, py::arg("text"));
}
