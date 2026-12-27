# Phase 1: Turkish Text Frontend Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Path in repo:** `docs/superpowers/plans/2026-12-26-phase1-text-frontend.md`

**Goal:** A C++ library that turns any Turkish text into correctly read words and stressed phones, and behaves identically on the device and in training.

**Architecture:** Text is decoded, tokenized, normalized into words, converted to phones and stressed, in that order. Linguistic knowledge lives in TSV files, not in code. The Python bindings use the same C++ code.

**Tech Stack:** C++17, CMake, doctest, pybind11, pytest.

**Spec:** `docs/superpowers/specs/2026-12-26-wrenvox-design.md`

**Prerequisite:** Task 1 of the Phase 0 plan (repo skeleton). The rest of Phase 0 is not required.

## Global Constraints

- Input is UTF-8. Positions are counted in **UTF-16 units** of the original text, because Android's word highlighting expects that.
- `std::tolower`, `std::locale` and `setlocale` are not used. Turkish case conversion comes only from our own table.
- No GPL dependency, no eSpeak. The only files ported from Prosona are `TurkishNumbers.kt`, `RomanNumerals.kt`, `Abbreviations.kt` (Turkish part) and `golden/turkish_numbers.txt`.
- No input may cause a crash or an exception.
- Normalization is stable: `Normalize(Normalize(x)) == Normalize(x)`.
- Numbers above 10¹² are read digit by digit.
- Only the project owner sets the `approved` column in `golden/` files to `y`. The agent writes `?` for new rows.
- Docs, code, comments and commit messages are in English. The Turkish strings in the tables below are language data: copy them exactly, never translate them. Talk to the project owner in Turkish.

## Review Focus

1. Curly apostrophe (`15:30’da`): read the same as the straight one (Task 3).
2. Decomposed Unicode (`s` + cedilla, found in some PDF and macOS text): treated the same as `ş` (Task 1).
3. Broken UTF-8: no crash, the bad byte is skipped (Task 1).
4. Joined forms (`16GB`, `A4`, `3D`): number and letters are read separately (Task 5).
5. A 5,000-character text without spaces: memory and time do not blow up (Task 8).

## File structure

| Path | Responsibility |
|---|---|
| `frontend/include/wrenvox/frontend.h` | The only public header |
| `frontend/src/text.{h,cpp}` | UTF-8 decoding, composition, Turkish case conversion |
| `frontend/src/numbers.{h,cpp}` | Spelling out numbers, attaching suffixes |
| `frontend/src/tokenizer.{h,cpp}` | Tokens and positions |
| `frontend/src/normalizer.{h,cpp}` | Number, date, abbreviation and unit rules |
| `frontend/src/g2p.{h,cpp}` | Spelling to phones |
| `frontend/src/stress.{h,cpp}` | Stress |
| `frontend/data/*.tsv` | Abbreviations, units, acronyms, lexicon, stress suffixes, place names |
| `frontend/python/` | Python bindings |
| `frontend/tests/golden/*.tsv` | Approved expected results |
| `tools/golden_report.py`, `tools/piper_listen.py` | Reporting and listening |

Public interface (`frontend.h`):

```cpp
namespace wrenvox {
enum class Boundary { None, Comma, Period, Question, Exclamation };
struct Phone { std::string symbol; bool vowel = false; bool is_long = false; bool stressed = false; };
struct Word {
  std::string text;            // the word as spoken: "iki"
  std::vector<Phone> phones;
  int begin = 0, end = 0;      // UTF-16 range in the original text
  Boundary after = Boundary::None;
};
class Frontend {
 public:
  static std::unique_ptr<Frontend> Load(const std::string& data_dir, std::string* error);
  std::string Normalize(std::string_view utf8) const;
  std::vector<Word> Process(std::string_view utf8) const;
};
std::string ToIpa(const std::vector<Word>& words);  // stress mark ˈ goes right before the vowel
}
```

---

### Task 1: Text basics

**Files:** Create `frontend/CMakeLists.txt`, `frontend/src/text.{h,cpp}`; Test `frontend/tests/test_text.cpp`

**Interfaces:**
- Produces: `struct Char { char32_t cp; int begin; int end; };`, `std::vector<Char> Decode(std::string_view)`, `std::string Encode(const char32_t*, size_t)`, `char32_t LowerTr(char32_t)`, `char32_t UpperTr(char32_t)`, `std::string LowerTr(std::string_view)`

- [x] **Step 1: Write the tests**

| Input | Expected |
|---|---|
| `LowerTr("IŞIK İĞNE")` | `ışık iğne` |
| `UpperTr(U'i')`, `UpperTr(U'ı')` | `İ`, `I` |
| `s`+U+0327, `g`+U+0306, `I`+U+0307 | single characters `ş`, `ğ`, `İ`; the range covers two units |
| `👍a` | `begin=2, end=3` for `a` |
| `"a\xFF" "b"` | `a`, `b`; the bad byte is skipped |
| U+00AD, U+200B-U+200D, U+FEFF | dropped |
| `’` `‘` `ʼ` | `'` |

- [x] **Step 2:** `cmake -S frontend -B build && cmake --build build && ctest --test-dir build`. Expected: build error.
- [x] **Step 3:** Implement. Composition covers only `ç ş ğ ö ü İ â î û` and their uppercase forms, with a small table. Do not add ICU.
- [x] **Step 4:** Tests PASS. **Step 5:** `git commit -m "add text basics: UTF-8, composition, Turkish letters"`

### Task 2: Numbers and suffixes

**Files:** Create `frontend/src/numbers.{h,cpp}`, `frontend/tests/golden/turkish_numbers.txt` (from Prosona); Test `frontend/tests/test_numbers.cpp`

**Interfaces:**
- Consumes: `LowerTr`
- Produces:
  - `std::string Cardinal(uint64_t)`, `std::string Ordinal(uint64_t)`, `std::string SpellDigits(std::string_view)`, `std::string Fraction(std::string_view digits)`
  - `std::string AttachSuffix(std::string_view words, std::string_view suffix)`: attaches the written suffix to the spoken number
  - `std::string AttachHarmonized(std::string_view word, std::string_view suffix, bool force_front)`: adapts the suffix to the expanded word

- [x] **Step 1: Write the tests.** All rows of `turkish_numbers.txt`, plus:

| Call | Expected |
|---|---|
| `Cardinal(1000)`, `Cardinal(1001)`, `Cardinal(1000000)` | `bin`, `bin bir`, `bir milyon` |
| `Fraction("05")`, `Fraction("14")` | `sıfır beş`, `on dört` |
| `AttachSuffix("dört", "e")` | `dörde` |
| `AttachSuffix("yirmi dört", "ü")` | `yirmi dördü` |
| `AttachSuffix("dört", "üncü")` | `dördüncü` |
| `AttachSuffix("dört", "te")` | `dörtte` |
| `AttachSuffix("kırk", "a")` | `kırka` |
| `AttachHarmonized("lira", "ye", false)` | `liraya` |
| `AttachHarmonized("lira", "nin", false)` | `liranın` |
| `AttachHarmonized("kilogram", "ye", false)` | `kilograma` |
| `AttachHarmonized("metre", "de", false)` | `metrede` |
| `AttachHarmonized("saat", "te", true)` | `saatte` |

Prosona's version produces "dörte" for `4'e`. The `t→d` softening is fixed here.

- [x] **Step 2:** See the tests fail. **Step 3:** Implement. `AttachHarmonized`: `a/e` follows two-way harmony and `ı/i/u/ü` four-way harmony, based on the last vowel. A suffix-initial `d/t` agrees with the word's last sound. If the word ends in a consonant and the suffix is `y` + vowel, the `y` is dropped. `force_front` selects front vowels ("saatte").
- [x] **Step 4:** Tests PASS. **Step 5:** `git commit -m "add numbers and suffix attachment"`

### Task 3: Tokenizer

**Files:** Create `frontend/src/tokenizer.{h,cpp}`; Test `frontend/tests/test_tokenizer.cpp`

**Interfaces:**
- Consumes: `Decode`
- Produces: `enum class Kind { Word, Number, Punct, Symbol, Url, Email };`, `struct Token { Kind kind; std::string text; std::string suffix; int begin; int end; bool space_before; };`, `std::vector<Token> Tokenize(std::string_view)`

`suffix` holds the letters after an apostrophe. It is split off only when the left side of the apostrophe is a digit, a unit or an all-caps abbreviation. In names such as `İstanbul'a`, the apostrophe is dropped and the word stays in one piece.

- [x] **Step 1: Write the tests**

| Input | Expected tokens |
|---|---|
| `15:30'da` and `15:30’da` | the same: Number `15:30`, suffix `da` |
| `İstanbul'a` | Word `İstanbula`, range 0-10 |
| `TBMM'nin` | Word `TBMM`, suffix `nin` |
| `16GB` | Number `16`, Word `GB` |
| `D-100` | Word `D`, Symbol `-`, Number `100`, no spaces |
| `1.250,75 TL` | Number `1.250,75`, Word `TL` |
| `yıl 1990.` | Number `1990`, Punct `.` |
| `https://www.trt.net.tr/haber` | Url |
| `ali.veli@ornek.com` | Email |

- [x] **Step 2-4:** See it fail, implement, see PASS. **Step 5:** `git commit -m "add tokenizer"`

### Task 4: Numeric expressions

**Files:** Create `frontend/src/normalizer.{h,cpp}`, `frontend/data/{units,not_ordinal_after}.tsv`; Test `frontend/tests/test_normalizer_numbers.cpp`

**Interfaces:**
- Consumes: everything produced by Tasks 2 and 3
- Produces: `struct Spoken { std::string text; int begin; int end; Boundary after; };`, `std::vector<Spoken> NormalizeTokens(const std::vector<Token>&, const Data&)`, `std::string Join(const std::vector<Spoken>&)`

- [x] **Step 1: Write the table test**

| Input | Expected |
|---|---|
| `200 m sonra 2. çıkıştan çıkın.` | `iki yüz metre sonra ikinci çıkıştan çıkın.` |
| `3,5 km devam edin.` | `üç buçuk kilometre devam edin.` |
| `0,5 km` | `yarım kilometre` |
| `3,5 kilo` | `üç virgül beş kilo` |
| `2,05` | `iki virgül sıfır beş` |
| `1.500 TL'ye` | `bin beş yüz liraya` |
| `1.250,75 TL` | `bin iki yüz elli lira yetmiş beş kuruş` |
| `₺150` | `yüz elli lira` |
| `Saat 15:30'da` and `Saat 15.30'da` | `Saat on beş otuzda` |
| `09:05` | `dokuz sıfır beş` |
| `14:00'te` | `on dörtte` |
| `12.05.2026` | `on iki mayıs iki bin yirmi altı` |
| `29 Ekim 1923'te` | `yirmi dokuz Ekim bin dokuz yüz yirmi üçte` |
| `%20'si` | `yüzde yirmisi` |
| `%3,5'i` | `yüzde üç virgül beşi` |
| `10-15 dakika` | `on on beş dakika` |
| `No: 12/3` | `numara on iki bölü üç` |
| `0532 123 45 67` | `sıfır beş yüz otuz iki yüz yirmi üç kırk beş altmış yedi` |
| `100 km/sa` | `saatte yüz kilometre` |
| `-5°C` and `24°C` | `eksi beş derece`, `yirmi dört derece` |
| `yıl 1990.` | `yıl bin dokuz yüz doksan.` |
| `Sultan 2. Mehmet` | `Sultan ikinci Mehmet` |
| `Saat 5. Ahmet geldi.` | `Saat beş. Ahmet geldi.` |
| `12345678901234` | `bir iki üç dört beş altı yedi sekiz dokuz sıfır bir iki üç dört` |

- [x] **Step 2:** See the tests fail.
- [x] **Step 3:** Implement. Rule decisions:
  - "buçuk" and "yarım" are used only before the symbols in `units.tsv` and the words `saat, gün, hafta, ay, yıl`.
  - `digits.` followed by more text is an ordinal. If the previous word is in `not_ordinal_after.tsv` (saat, yıl, sayfa, madde, oda, kanal, numara), it is the end of a sentence.
  - Columns of `units.tsv`: `symbol, spoken, front_suffix (y/n)`. Initial set: m, km, cm, mm, kg, g, L, ml, sa, dk, sn, TL, ₺, $, €, GB, MB, kW, °C.
- [x] **Step 4:** Tests PASS. **Step 5:** `git commit -m "add numeric expression readings"`

### Task 5: Abbreviations, acronyms, foreign names and symbols

**Files:** Modify `frontend/src/normalizer.cpp`; Create `frontend/data/{abbreviations,acronyms,letter_names,lexicon}.tsv`; Test `frontend/tests/test_normalizer_abbreviations.cpp`

**Interfaces:** Same functions as Task 4. Columns of `lexicon.tsv`: `written, spoken, match (exact/stem), phones` (if `phones` is filled in, Task 6 uses it).

- [x] **Step 1: Write the table test**

| Input | Expected |
|---|---|
| `Doç. Dr. Ayşe` | `Doçent Doktor Ayşe` |
| `Atatürk Cad. üzerinden` | `Atatürk Caddesi üzerinden` |
| `Lale Sok.` | `Lale Sokağı` |
| `kalem vb.` | `kalem ve benzeri.` |
| `M.Ö. 500 yılında` | `milattan önce beş yüz yılında` |
| `IV. Murat ve XIX. yüzyıl` | `dördüncü Murat ve on dokuzuncu yüzyıl` |
| `D-100` and `E-5'ten` | `de yüz`, `e beşten` |
| `TBMM'nin` | `te be me menin` |
| `ABD'ye` | `a be deye` |
| `THY` | `te he ye` |
| `NATO'ya` | `natoya` |
| `DİKKAT! YOL ÇALIŞMASI` | `dikkat! yol çalışması` |
| `U dönüşü yapın.` | `u dönüşü yapın.` |
| `16GB`, `A4`, `3D` | `on altı gigabayt`, `a dört`, `üç de` |
| `WhatsApp'tan`, `Wi-Fi`, `Google'da` | `vatsaptan`, `vayfay`, `gugılda` |
| `https://www.trt.net.tr/haber` | `te re te nokta net nokta te re` |
| `ali.veli@ornek.com` | `ali nokta veli et ornek nokta kom` |
| `Tamam 👍` | `Tamam` |
| `Ali & Veli` | `Ali ve Veli` |

- [x] **Step 2:** See the tests fail.
- [x] **Step 3:** Implement. An all-caps word is spelled letter by letter only if it has type "spell" in `acronyms.tsv` or contains no vowel. Otherwise it is lowercased and read as a word. The abbreviation table starts from Prosona's.
- [x] **Step 4:** Tests PASS. Add a test that `Normalize(expected) == expected` for every row in the Task 4 and Task 5 tables, and make it pass.
- [x] **Step 5:** `git commit -m "add abbreviations, acronyms, foreign names and symbols"`

### Task 6: Spelling to phones

**Files:** Create `frontend/src/g2p.{h,cpp}`, `frontend/data/phone_inventory.tsv`; Test `frontend/tests/test_g2p.cpp`

**Interfaces:** Produces `std::vector<Phone> ToPhones(std::string_view lower_word, const Data&)`

Phone inventory: vowels `a e ɯ i o ø u y` (length `ː`); consonants `b dʒ tʃ d f ɡ ɟ h ʒ k c ɫ l m n p ɾ s ʃ t v j z`.

- [x] **Step 1:** Show the table below and the rule decisions to the project owner and collect corrections. Then write the test.

| Word | Phones | Word | Phones |
|---|---|---|---|
| kar | `kaɾ` | dağı | `daɯ` |
| kâr | `caːɾ` | yağmur | `jaːmuɾ` |
| kitap | `citap` | değil | `dejil` |
| ekmek | `ecmec` | eğlence | `ejlendʒe` |
| gel | `ɟel` | öğretmen | `øːɾetmen` |
| kol | `koɫ` | soğuk | `souk` |
| yıl | `jɯɫ` | ağaç | `aatʃ` |
| dağ | `daː` | kalp, rol (lexicon) | `kalp`, `ɾol` |
| saat | `saat` | hayal (lexicon) | `hajaːl` |

- [x] **Step 2:** See the tests fail.
- [x] **Step 3:** Implement. Rule decisions:
  - `k, g, l` become `c, ɟ, l` when the vowel of their syllable is front, and `k, ɡ, ɫ` when it is back. `kâ, gâ, lâ` and `kû, gû, lû` are always palatal.
  - `ğ`: `j` after `e` or `i` when a front vowel follows; `j` for `e` + `ğ` before a consonant or at the end of a word; dropped between any other two vowels; for any other vowel + `ğ` before a consonant or at the end of a word, the preceding vowel is lengthened.
  - `lexicon.tsv` has priority. A `stem` entry matches only if the remainder can be explained by Turkish suffixes ("kalpten" matches, "roland" does not).
  - Letters that do not exist in Turkish: `q→k, w→v, x→ks`.
- [x] **Step 4:** Tests PASS. **Step 5:** `git commit -m "add spelling-to-phone conversion"`

### Task 7: Stress

**Files:** Create `frontend/src/stress.{h,cpp}`, `frontend/data/{stress_suffixes,place_names}.tsv`; Test `frontend/tests/test_stress.cpp`

**Interfaces:** Produces `void AssignStress(std::string_view lower_word, std::vector<Phone>* phones, const Data&)`. In every word, monosyllabic or not, exactly one vowel is stressed.

- [x] **Step 1:** Get the table approved by the project owner, then write the test.

| Word | Phones | Rule |
|---|---|---|
| kitap | `citˈap` | default: final syllable |
| okulda | `okuɫdˈa` | default |
| elma, dondurma | `elmˈa`, `donduɾmˈa` | `-ma` does not count as negation |
| Ankara | `ˈankaɾa` | place name |
| İstanbula | `istˈanbuɫa` | place name; the suffix does not move the stress |
| gelmedi | `ɟˈelmedi` | syllable before `-mA` + tense suffix |
| gelmiyor | `ɟˈelmijoɾ` | same |
| geliyor | `ɟelˈijoɾ` | `-(I)yor` |
| arabayla | `aɾabˈajɫa` | vowel + `-yla` |
| yayla | `jajɫˈa` | exception list |
| çocukken | `tʃodʒˈukcen` | `-ken` |
| bence | `bˈendʒe` | lexicon |

- [x] **Step 2:** See the tests fail.
- [x] **Step 3:** Implement. Priority: lexicon, place name, stress suffix, final syllable. Negation is recognized only in unambiguous forms: `-mAdI…, -mIyor…, -mAyAcAk…, -mAmIş…`. `-mAz` keeps final stress. Consonant + `-la/-le` ("trenle") is not solved in v1 and is documented in `docs/known-limitations.md`.
- [x] **Step 4:** Tests PASS. **Step 5:** `git commit -m "add stress rules"`

### Task 8: Assembly and robustness

**Files:** Create `frontend/include/wrenvox/frontend.h`, `frontend/src/frontend.cpp`, `frontend/src/wvfront_main.cpp`; Test `frontend/tests/test_frontend.cpp`

**Interfaces:** Produces the public interface above and the command `wvfront --data DIR [--ipa]` (reads stdin line by line and prints the result for each line)

- [x] **Step 1: Write the tests**
  - Positions for `200 m sonra`: `iki` and `yüz` 0-3, `metre` 4-5, `sonra` 6-11.
  - Positions for `👍 200 m`: `iki` 3-6.
  - Empty text, only spaces and only emoji: empty list.
  - `Geldin mi?` has `Boundary::Question` on its last word.
  - A run of 5,000 `a` characters without spaces returns within 100 ms.
  - 10,000 random bytes (fixed seed) do not crash it. This test also runs under AddressSanitizer.
  - With a missing data directory, `Load` returns `nullptr` and `error` contains the file name.
- [x] **Step 2-4:** See it fail, implement, see PASS. **Step 5:** `git commit -m "add unified text frontend interface"`

### Task 9: Python bindings

**Files:** Create `frontend/python/{bindings.cpp,pyproject.toml}`; Test `frontend/python/test_parity.py`

**Interfaces:** Produces the module `wrenvox_frontend`: `normalize(text: str) -> str`, `to_ipa(text: str) -> str`, `process(text: str) -> list[Word]`. Data files are included in the package.

- [x] **Step 1: Write the test:** for every input in `golden/`, `normalize` and `to_ipa` match the `wvfront` output exactly. `process` positions are defined in UTF-16 units, not Python `str` indices; the `👍 200 m` example tests this.
- [x] **Step 2-4:** See it fail, implement, see PASS. **Step 5:** `git commit -m "add Python bindings"`

### Task 10: Golden set and language approval

**Files:** Create `frontend/tests/golden/{navigation,numbers,date_time,abbreviations,addresses,ui,foreign,stress}.tsv`, `tools/golden_report.py`; Test `tools/test_golden_report.py`

**Interfaces:** Row: `input ⇥ expected_text ⇥ expected_phones ⇥ approved` (`y`, `n`, `?`). Command: `python tools/golden_report.py --min-nav 100 --min-all 98`

- [x] **Step 1: Write the report test:** only `y` rows count towards the score. If any `?` row exists, the exit code is 2 and the number of pending rows is printed. Below a threshold the exit code is 1. If everything passes it is 0.
- [x] **Step 2:** Write `golden_report.py` and make the tests pass.
- [x] **Step 3:** Create at least 500 rows, at least 120 of them navigation. Sources: the tables in Tasks 4-7, Organic Maps' Turkish instruction file (Apache-2.0, `data/sound-strings/tr.json/localize.json`), and directions we write ourselves with digits and abbreviations (`D-100`, `1453. Sok.`, `Atatürk Blv. No: 12/3`). Fill in the expected columns and set `approved` to `?`.
- [x] **Step 4 (project owner):** Get the rows approved category by category. For every corrected row, the test fails first, then the rule or lexicon is fixed.
- [x] **Step 5:** The report must exit with 0. `git commit -m "add approved golden set"`

### Task 11: Listening through Piper

To check the text frontend by ear and to prepare the temporary voice for Phase 2.

**Files:** Create `tools/piper_map.tsv`, `tools/piper_listen.py`; Test `tools/test_piper_map.py`

**Interfaces:** Produces `piper_map.tsv` (`our_symbol ⇥ piper_symbols`, also read by C++ in Phase 2) and `python tools/piper_listen.py "text" --out output.wav`

- [x] **Step 1: Write the test:** every symbol in the phone inventory has a mapping, and its target exists among the keys of the model's `phoneme_id_map`.
- [x] **Step 2:** See it fail, then write the mapping and the tool. The model is `fahrettin-medium`; a script downloads it and it never enters the repo. The outputs are for development only.
- [x] **Step 3:** Generate 20 sentences from the golden set, let the project owner listen, and handle objections as in Task 10, step 4.
- [x] **Step 4:** `git commit -m "add Piper listening tool"`

## Definition of done

`golden_report.py --min-nav 100 --min-all 98` exits with 0, all tests pass on x86 and in the `armeabi-v7a` build, and the 20-sentence listening check is approved.
