"""The Python module reads every text exactly like wvfront, the command around the same C++ code.

Install the module, not as an editable install, and build wvfront first:
  pip install ./frontend/python
  cmake -S frontend -B build && cmake --build build
  pytest frontend/python/test_parity.py
WVFRONT names a wvfront that is somewhere else.
"""
import os
import random
import shutil
import subprocess
import sys
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

import pytest

import wrenvox_frontend
from wrenvox_frontend import Boundary, Frontend, normalize, process, to_ipa

REPO = Path(__file__).resolve().parents[2]
DATA = REPO / "frontend/data"
GOLDEN = REPO / "frontend/tests/golden"
WVFRONT = Path(os.environ.get("WVFRONT", REPO / "build/wvfront"))
PACKAGE = Path(wrenvox_frontend.__file__).parent

# One line each, because wvfront reads line by line.
MATRIX = [
    # Numbers
    "0", "7", "007", "42", "200 m sonra", "1.500", "1500,5", "3,05", "0.500", "3.5", "-5", "-0,5 km", "1.000.000",
    "1000000000000", "1.000.000.000.001", "12345678901234567890. kişi", "2. çıkış", "4. 5. ve 6. kat", "2.kat",
    "1.-5. sınıflar", "10-15'i", "5 -3", "%20", "Pil %20'de", "%3,5'i", "%10-%15", "% 20", "-%5", "3:2",
    "0212 555 12 34", "+90 532 123 45 67", "1'e", "6'ya", "100'ün",
    # Units
    "5 km", "5 km. sonra", "5 km.sonra", "2,5 km'ye", "90 km/sa", "80-100 km/sa hızla", "5 m/sn.", "24°C'de", "-5°C",
    "1,5 ay", "3,5 saat", "5 dk’da", "5 sa 30 dk", "10-15 m", "16GB", "16GB'ı", "5 km/x", "kg'si",
    # Currencies
    "1.250,75 TL", "1,75 TL'ye", "3,00 TL", "0,00 TL", "₺150", "₺1,75'e", "5 milyon TL", "5 milyon ₺", "$20", "20 $",
    "€9,99", "1.000.000 €", "£5", "TL'ye",
    # Dates and times
    "15:30", "15:30'da", "15:30’da", "15:30:45", "25:61", "Saat 15.30", "Saat 15.30-16.45 arası", "SAAT 14.00",
    "26.12.2026", "26/12/2026", "26 Aralık 2026", "26 Aralık 2026'da", "1923'te", "31.02.2026", "1990.",
    # Abbreviations
    "Dr. Ayşe", "Doç. Dr. Ayşe", "Yrd. Doç. Dr. Ali", "Atatürk Blv. No: 12/3", "Atatürk Cad.'nde", "1453. Sok.",
    "Onu içeri sok.", "kalem vb. aldı.", "kalem vb.?", "bkz. sayfa 5.", "M.Ö. 500", "19. yy. sonunda", "X A.Ş. kuruldu",
    # Acronyms, letters and Roman numerals
    "TBMM'nin", "TBMM'NİN", "ABD'ye", "ABD’ye", "NATO'ya", "İETT'nin", "PTT'den KDV'Sİ", "T.C.'nin", "K.K.T.C.", "D-100",
    "D-100'de", "E-5'ten", "A4", "3D", "Wi-Fi açık", "IV. Murat", "XV.-XVI. yüzyıl", "Bölüm XC", "C-IV. kat", "IIII. Murat",
    # A suffix behind a letter name, and behind words that are not spelled
    "BMW'ye", "VW'ye", "WC'de", "trt.net.tr'den", "ali@ornek.com.tr'ye", "A'dan Z'ye", "A.'dan", "B'ye", "X'ten",
    "ornek.com'dan", "ornek.net'ten", "ornek.org'a", "ODTÜ'de", "İTÜ'ye", "O'nun",
    # Addresses of the web
    "www.trt.net.tr", "https://www.trt.net.tr/haber", "www.trt.net.tr?", "ali.veli@ornek.com", "ornek.com/a?b=1&c=2",
    # Unicode: a mark of its own, i and a dot above, both apostrophes, invisible characters
    "s\u0327u an", "S\u0327IS\u0327LI\u0307", "dag\u0306da", "ka\u0302r", "i\u0307stanbul", "I\u0307stanbul",
    "1'bİ\u0302", "V'ü\u0302k", "İstanbul'a", "İstanbul’a", "İstanbul‘a", "ko\u00ADnu\u200Bş", "\uFEFFbir", "bir\u00A0iki",
    "ILIK ışık İĞNE iğne", "kâr kar", "Я", "日本 5", "bir\0iki",
    # Emoji
    "👍 200 m", "Tamam 👍", "👍👍 Ali 👍 Veli", "👍🏽 🇹🇷\u200D❤\uFE0F 5 km", "Dr👍. Ahmet", "Geldin mi? 👍",
    # Boundaries
    "Geldin mi?", "Dur! Sağa dön, devam et.", "Geldin mi...?", "Geldin mi?!", "a; b: c… d", "“ev” (a), 'b'.",
    "Ankara - İzmir", "Dur, Я. Dön", "Я.", ",", ".", "?!", "...", "-",
    # Phones and stress
    "dağ", "öğretmen", "kâğıt", "saat", "kitap", "Ankara", "İstanbul'a", "gelmedi", "gelmiyor", "geliyor", "arabayla", "yayla",
    "çocukken", "bence", "elma", "dondurma", "metre", "litre", "Afyonkarahisar", "Google'da", "WhatsApp'tan", "lexicon.tsv",
    # Nothing to say
    "", " ", " \t ", "\u00A0", "👍", "👍🏽 🇹🇷\u200D❤\uFE0F", "\u200B", "\r",
    # Long
    "a" * 5000, "7" * 5000, "a." * 5000,
]


def golden_inputs(path):
    """The first column. A .txt file has ` | ` between the columns and a .tsv file, from Task 10 on, a tab."""
    separator = {".txt": " | ", ".tsv": "\t"}[path.suffix]
    lines = path.read_text(encoding="utf-8").split("\n")
    # A comment has no columns, but the text of a row can start with #.
    return [line.split(separator)[0] for line in lines if separator in line and not line.startswith("# ")]


INPUTS = {path.name: golden_inputs(path) for path in sorted(GOLDEN.iterdir())} | {"matrix": MATRIX}

# What a str can hold but UTF-8 cannot.
LONE_SURROGATES = ["\ud800", "\udfff", "a\udfffb", "a\udc00b", "\udc4d\ud83d", "200\ud800 m", "s\ud800\u0327"]


def wvfront(texts, *options):
    """What wvfront prints for each text."""
    done = subprocess.run([WVFRONT, "--data", DATA, *options], input="".join(f"{text}\n" for text in texts).encode(),
                          stdout=subprocess.PIPE, check=True)
    lines = done.stdout.split(b"\n")
    assert len(lines) == len(texts) + 1 and lines.pop() == b""
    return lines


def run_python(code, cwd):
    """What `code` prints in a new Python that starts in `cwd`."""
    done = subprocess.run([sys.executable, "-X", "utf8", "-c", code], cwd=cwd, capture_output=True, encoding="utf-8")
    assert done.returncode == 0, done.stderr
    return done.stdout


def places(text):
    return [(word.text, word.begin, word.end) for word in process(text)]


def utf16(text, begin, end):
    """The part of the text that a range of UTF-16 units names."""
    return text.encode("utf-16-le", "surrogatepass")[2 * begin:2 * end].decode("utf-16-le", "surrogatepass")


@pytest.mark.parametrize("function, options", [(normalize, []), (to_ipa, ["--ipa"])], ids=["normalize", "to_ipa"])
@pytest.mark.parametrize("source", INPUTS)
def test_the_module_and_wvfront_say_the_same(source, function, options):
    texts = INPUTS[source]
    assert texts, "no inputs"
    spoken = [function(text).encode() for text in texts]
    different = [row for row in zip(texts, spoken, wvfront(texts, *options)) if row[1] != row[2]]
    assert different == []


def test_golden_inputs_of_both_formats(tmp_path):
    (tmp_path / "a.txt").write_text("# <number> | <cardinal> | <ordinal>\n0 | sıfır | sıfırıncı\n", encoding="utf-8")
    (tmp_path / "b.tsv").write_text(
        "# Columns: input, expected_text\n5 km\tbeş kilometre\tbˈeʃ\t?\n\n#5\tbeş\tbˈeʃ\t?\n", encoding="utf-8")
    assert golden_inputs(tmp_path / "a.txt") == ["0"]
    assert golden_inputs(tmp_path / "b.tsv") == ["5 km", "#5"]


def test_positions_are_utf16_units():
    assert places("200 m sonra") == [("iki", 0, 3), ("yüz", 0, 3), ("metre", 4, 5), ("sonra", 6, 11)]
    # The emoji is one character of a str but two UTF-16 units. As a str index, "200" is 2 to 5.
    assert places("👍 200 m") == [("iki", 3, 6), ("yüz", 3, 6), ("metre", 7, 8)]
    assert places("s\u0327u an") == [("şu", 0, 3), ("an", 4, 6)]


def test_boundaries():
    assert [boundary.name for boundary in Boundary] == ["NONE", "COMMA", "PERIOD", "QUESTION", "EXCLAMATION"]
    assert [word.after for word in process("Geldin mi?")] == [Boundary.NONE, Boundary.QUESTION]
    assert [word.after for word in process("Dur! Sağa dön, devam et.")] == [
        Boundary.EXCLAMATION, Boundary.NONE, Boundary.COMMA, Boundary.NONE, Boundary.PERIOD]


def test_phones():
    (word,) = process("Dağ")
    assert word.text == "Dağ"
    assert [(phone.symbol, phone.vowel, phone.is_long, phone.stressed) for phone in word.phones] == [
        ("d", False, False, False), ("a", True, True, True)]
    # A word that nobody can pronounce
    assert process("-")[0].phones == []


def test_words_and_phones_compare_by_value():
    first, second = process("Dur dur."), process("Dur dur.")
    assert first == second
    assert first[0] != first[1]
    assert first[0].phones == first[1].phones
    assert first[0].phones[0] != first[0].phones[1]
    assert first[0] != "Dur" and first[0].phones[0] != "d"


def test_repr():
    assert repr(process("Geldin mi?")) == (
        "[<Word 'Geldin' [ɟeldˈin] 0-6 Boundary.NONE>, <Word 'mi' [mˈi] 7-9 Boundary.QUESTION>]")
    assert repr(process("Dağ")[0].phones) == "[<Phone 'd'>, <Phone 'a' vowel long stressed>]"


def test_the_phones_outlive_their_word():
    phones = process("Dağ")[0].phones
    process("Ankara")
    assert [phone.symbol for phone in phones] == ["d", "a"]


@pytest.mark.parametrize("text", LONE_SURROGATES, ids=ascii)
def test_a_lone_surrogate_is_skipped_but_counted(text):
    without = "".join(c for c in text if not "\ud800" <= c <= "\udfff")
    assert normalize(text) == normalize(without)
    assert to_ipa(text) == to_ipa(without)


def test_positions_around_lone_surrogates():
    assert places("a\udc00b") == [("ab", 0, 3)]
    text = "\ud800 200\udfff m, 👍 sonra\udc00"
    assert [(word.text, utf16(text, word.begin, word.end)) for word in process(text)] == [
        ("iki", "200"), ("yüz", "200"), ("metre", "m"), ("sonra", "sonra")]


def test_two_surrogates_that_belong_together_are_one_character():
    # A str can hold them apart, although it is the same text in UTF-16.
    assert places("\ud83d\udc4d 200 m") == places("👍 200 m")
    assert normalize("bir\ud83d\udc4diki") == normalize("bir👍iki") == "bir iki"
    # The first half is a lone one here.
    assert places("\ud83d\ud83d\udc4d 200") == [("iki", 4, 7), ("yüz", 4, 7)]


def test_reading_the_result_again_changes_nothing():
    texts = [*sum(INPUTS.values(), []), *LONE_SURROGATES]
    once = [normalize(text) for text in texts]
    assert [normalize(text) for text in once] == once


def test_5000_letters_without_a_space():
    (word,) = process("a" * 5000)
    assert (word.begin, word.end, len(word.phones)) == (0, 5000, 5000)


def test_random_characters_never_raise():
    rng = random.Random(1)
    # Half of the characters have a meaning for the rules, and the others are anything that a str can hold.
    known = "aeıiuüIİşğk0123456789.,:;/'’-%₺$@?! \t\n\u0327\u0302\u0307\ud83d\udc4d"
    for _ in range(300):
        text = "".join(rng.choice(known) if rng.random() < 0.5 else chr(rng.randrange(0x110000)) for _ in range(100))
        normalized = normalize(text)
        assert normalize(normalized) == normalized
        length = len(text.encode("utf-16-le", "surrogatepass")) // 2
        assert all(0 <= word.begin < word.end <= length for word in process(text))
        assert "  " not in to_ipa(text)


@pytest.mark.parametrize("function", [normalize, to_ipa, process])
@pytest.mark.parametrize("value", [None, 5, b"bir"])
def test_only_a_str_is_a_text(function, value):
    with pytest.raises(TypeError):
        function(value)


def test_the_package_has_the_tables_of_the_repo():
    def tables(directory):
        return {path.name: path.read_bytes() for path in directory.glob("*.tsv")}

    assert tables(DATA)
    assert tables(PACKAGE / "data") == tables(DATA), "install the package again"


def test_it_works_from_any_directory(tmp_path):
    code = "from wrenvox_frontend import *; print(normalize('5 m'), to_ipa('5 m'), len(process('5 m')), sep='|')"
    assert run_python(code, cwd=tmp_path) == "beş metre|bˈeʃ mˈetɾe|2\n"


def test_the_tables_come_from_the_package_itself(tmp_path):
    # Python looks for modules in the folder where it starts, so it finds this copy first.
    shutil.copytree(PACKAGE, tmp_path / "wrenvox_frontend")
    units = tmp_path / "wrenvox_frontend/data/units.tsv"
    units.write_text(units.read_text(encoding="utf-8").replace("\tmetre\t", "\tarşın\t"), encoding="utf-8")
    code = "import wrenvox_frontend as w; print(w.normalize('200 m'))"
    assert run_python(code, cwd=tmp_path) == "iki yüz arşın\n"


def test_the_first_call_can_come_from_several_threads(tmp_path):
    code = """
from concurrent.futures import ThreadPoolExecutor
from threading import Barrier
import wrenvox_frontend as w
barrier = Barrier(8)
def read(_):
    barrier.wait()
    return w.normalize("200 m")
with ThreadPoolExecutor(8) as pool:
    print(set(pool.map(read, range(8))))
"""
    assert run_python(code, cwd=tmp_path) == "{'iki yüz metre'}\n"


def test_threads_read_the_same():
    texts = MATRIX * 4
    with ThreadPoolExecutor(8) as pool:
        assert list(pool.map(process, texts)) == [process(text) for text in texts]


@pytest.mark.parametrize("data_dir", [DATA, str(DATA)], ids=["Path", "str"])
def test_a_frontend_with_other_tables(data_dir):
    frontend = Frontend(data_dir)
    assert frontend.normalize("👍 200 m") == normalize("👍 200 m")
    assert frontend.to_ipa("👍 200 m") == to_ipa("👍 200 m")
    assert frontend.process("👍 200 m") == process("👍 200 m")
    assert frontend.normalize("a\udc00b") == "ab"


def test_a_frontend_without_its_tables_names_the_file(tmp_path):
    with pytest.raises(ValueError, match="units.tsv: cannot read the file"):
        Frontend(tmp_path)
