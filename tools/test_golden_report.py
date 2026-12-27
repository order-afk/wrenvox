import re
import shutil
import subprocess
import sys
from pathlib import Path

import pytest

from golden_report import main, read_golden

SCRIPT = Path(__file__).with_name("golden_report.py")
REPO = Path(__file__).resolve().parents[1]
DATA = REPO / "frontend/data"

# Readings that the project owner approved with the tables of Tasks 4 to 7 in the plan.
METRE = "200 m\tiki yüz metre\ticˈi jˈyz mˈetɾe"
QUESTION = "Geldin mi?\tGeldin mi?\tɟeldˈin mˈi?"
SAUSAGE = "elma\telma\telmˈa"
CITY = "Ankara\tAnkara\tˈankaɾa"
WRONG_TEXT = "3 km\tdört kilometre\tˈytʃ cilomˈetɾe"
WRONG_PHONES = "kitap\tkitap\tcˈitap"


def right(count):
    """That many approved rows, each with another number of spaces in front, because an input can only be there once."""
    return [" " * n + METRE + "\ty" for n in range(count)]


@pytest.fixture
def report(tmp_path, capsys):
    """Writes the files and runs the report on them. Returns the exit code and everything that it printed."""
    def run(files, *options):
        golden = tmp_path / "golden"
        shutil.rmtree(golden, ignore_errors=True)
        golden.mkdir()
        for name, rows in files.items():
            content = rows if isinstance(rows, bytes) else "".join(f"{row}\n" for row in rows).encode()
            (golden / name).write_bytes(content)
        code = main(["--golden-dir", str(golden), *(options or ("--min-nav", "100", "--min-all", "98"))])
        printed = capsys.readouterr()
        return code, printed.out + printed.err
    return run


def test_everything_approved_and_right(report):
    code, output = report({"navigation.tsv": [METRE + "\ty"], "stress.tsv": [SAUSAGE + "\ty", QUESTION + "\ty"]})
    assert code == 0
    assert "pending" not in output


@pytest.mark.parametrize("wrong", [WRONG_TEXT, WRONG_PHONES], ids=["text", "phones"])
def test_a_row_is_right_only_if_the_text_and_the_phones_are(report, wrong):
    assert report({"navigation.tsv": [METRE + "\ty", wrong + "\ty"]})[0] == 1


def test_each_threshold_has_its_own_rows(report):
    # Navigation 1 of 1, everything 1 of 2
    files = {"navigation.tsv": [METRE + "\ty"], "numbers.tsv": [WRONG_TEXT + "\ty"]}
    assert report(files, "--min-nav", "100", "--min-all", "50")[0] == 0
    assert report(files, "--min-nav", "100", "--min-all", "50.1")[0] == 1
    # Navigation 1 of 2, everything 3 of 4
    files = {"navigation.tsv": [METRE + "\ty", WRONG_TEXT + "\ty"], "stress.tsv": [SAUSAGE + "\ty", CITY + "\ty"]}
    assert report(files, "--min-nav", "50", "--min-all", "75")[0] == 0
    assert report(files, "--min-nav", "50.1", "--min-all", "75")[0] == 1


def test_without_options_the_thresholds_are_those_of_the_spec(report, tmp_path):
    def code(files):
        report(files)
        return main(["--golden-dir", str(tmp_path / "golden")])

    wrong = WRONG_TEXT + "\ty"
    assert code({"navigation.tsv": right(49), "stress.tsv": [wrong]}) == 0  # 98% of everything
    assert code({"navigation.tsv": right(48), "stress.tsv": [wrong]}) == 1
    assert code({"navigation.tsv": right(999) + [wrong]}) == 1


def test_rejected_rows_count_nowhere(report):
    # As y rows, the first would lower the score and the second would raise it.
    assert report({"navigation.tsv": [METRE + "\ty", WRONG_TEXT + "\tn"]})[0] == 0
    files = {"navigation.tsv": [METRE + "\ty", WRONG_TEXT + "\ty", CITY + "\tn", SAUSAGE + "\tn"]}
    assert report(files, "--min-nav", "50", "--min-all", "50")[0] == 0
    assert report(files, "--min-nav", "51", "--min-all", "50")[0] == 1


@pytest.mark.parametrize("files", [
    {"navigation.tsv": [METRE + "\tn"], "stress.tsv": [CITY + "\ty"]},
    {"stress.tsv": [CITY + "\ty"]},
], ids=["all rejected", "no file"])
def test_a_score_needs_an_approved_row(report, files):
    assert report(files)[0] == 1


def test_pending_rows_are_counted_whatever_the_score_is(report):
    files = {"navigation.tsv": [METRE + "\ty", CITY + "\t?"], "stress.tsv": [SAUSAGE + "\t?", QUESTION + "\t?"]}
    code, output = report(files)
    assert code == 2
    assert re.search(r"\b3 rows are pending\b", output)

    code, output = report({"navigation.tsv": [WRONG_TEXT + "\ty", CITY + "\t?"]})
    assert code == 2
    assert re.search(r"\b1 row is pending\b", output)


def test_the_breakdown_counts_each_category(report):
    _, output = report({
        "navigation.tsv": [METRE + "\ty", WRONG_TEXT + "\ty", CITY + "\tn", SAUSAGE + "\t?"],
        "stress.tsv": [QUESTION + "\t?", WRONG_PHONES + "\t?"],
    })
    lines = {line.split()[0]: line.split()[1:] for line in output.splitlines() if line.strip()}
    assert lines["category"] == ["rows", "y", "n", "?", "differ", "score"]
    assert lines["navigation"] == ["4", "2", "1", "1", "1", "50.0%"]
    assert lines["stress"] == ["2", "0", "0", "2", "1", "-"]
    assert lines["all"] == ["6", "2", "1", "3", "2", "50.0%"]


def test_a_difference_shows_its_place_and_both_readings(report):
    _, output = report({"numbers.tsv": ["# A comment", "", METRE + "\t?", WRONG_TEXT + "\t?", WRONG_PHONES + "\t?"]})
    assert "numbers.tsv:4 [?] 3 km\n" in output
    assert "dört kilometre" in output and "üç kilometre" in output
    assert "numbers.tsv:5 [?] kitap\n" in output
    assert "cˈitap" in output and "citˈap" in output
    assert "200 m" not in output


@pytest.mark.parametrize("approved, listed", [("y", True), ("?", True), ("n", False)])
def test_a_rejected_row_is_no_difference(report, approved, listed):
    code, output = report({"navigation.tsv": [METRE + "\ty", f"{WRONG_TEXT}\t{approved}"]})
    assert code == {"y": 1, "?": 2, "n": 0}[approved]
    assert ("3 km" in output) == listed


def test_a_score_is_never_rounded_up(report):
    # 99.97%
    files = {"navigation.tsv": right(2999) + [WRONG_TEXT + "\ty"]}
    code, output = report(files, "--min-nav", "100", "--min-all", "0")
    assert code == 1
    assert "99.9%" in output and "100.0%" not in output


def test_the_same_lines_are_rows_as_in_the_parity_test(report):
    # frontend/python/test_parity.py: a comment starts with "# ", and the text of a row can start with #.
    code, output = report({
        "navigation.tsv": ["# 5 km\tbeş kilometre\tbˈeʃ\t?", "", METRE + "\ty", "#5\t# beş\tbˈeʃ\ty"],
        "turkish_numbers.txt": ["0 | sıfır | sıfırıncı"],
    })
    assert code == 0, output


def test_every_bad_line_is_named(report):
    code, output = report({
        "navigation.tsv": [METRE + "\ty", "5 km\tbeş kilometre\t?", "no tab", CITY + "\t?\t"],
        "stress.tsv": [SAUSAGE + "\tY", QUESTION + "\t", "\tboş\tbˈoʃ\t?", "# comment", METRE + "\t?"],
    })
    assert code == 3
    assert [line for line in output.splitlines() if ".tsv:" in line] == [
        "navigation.tsv:2: expected 4 columns, not 3",
        "navigation.tsv:3: expected 4 columns, not 1",
        "navigation.tsv:4: expected 4 columns, not 5",
        "stress.tsv:1: approved must be y, n or ?, not 'Y'",
        "stress.tsv:2: approved must be y, n or ?, not ''",
        "stress.tsv:3: the input is empty",
        "stress.tsv:5: the input '200 m' is in navigation.tsv:1 already",
    ]


def test_a_file_that_is_not_utf8_is_named(report):
    code, output = report({"navigation.tsv": "yağmur\tyağmur\t-\t?\n".encode("cp1254"), "stress.tsv": [CITY + "\ty"]})
    assert code == 3
    assert "navigation.tsv: not UTF-8" in output


@pytest.mark.parametrize("files", [{}, {"navigation.tsv": ["# Only a comment"]}], ids=["no files", "no rows"])
def test_without_rows_there_is_nothing_to_report(report, files):
    code, output = report(files)
    assert code == 3
    assert "no rows" in output


def test_windows_line_ends_are_accepted(report):
    assert report({"navigation.tsv": f"# Comment\r\n\r\n{METRE}\ty\r\n".encode()})[0] == 0


def test_a_wrong_option_is_not_mistaken_for_pending_rows(capsys):
    with pytest.raises(SystemExit) as stopped:
        main(["--min-nav", "all"])
    assert stopped.value.code == 3
    assert "--min-nav" in capsys.readouterr().err


def test_the_tables_are_read_from_the_folder_and_not_from_the_package(report, tmp_path):
    data = shutil.copytree(DATA, tmp_path / "data")
    units = data / "units.tsv"
    units.write_text(units.read_text(encoding="utf-8").replace("\tmetre\t", "\tarşın\t"), encoding="utf-8")
    files = {"navigation.tsv": ["200 m\tiki yüz arşın\ticˈi jˈyz aɾʃˈɯn\ty"]}
    assert report(files, "--data-dir", str(data))[0] == 0
    assert report(files, "--data-dir", str(DATA))[0] == 1


def test_tables_that_do_not_load_are_named(report, tmp_path):
    code, output = report({"navigation.tsv": [METRE + "\ty"]}, "--data-dir", str(tmp_path))
    assert code == 3
    assert "units.tsv: cannot read the file" in output


def test_it_finds_the_tables_of_the_repo_from_anywhere(tmp_path):
    (tmp_path / "navigation.tsv").write_text(METRE + "\t?\n", encoding="utf-8")
    done = subprocess.run([sys.executable, SCRIPT, "--golden-dir", "."], cwd=tmp_path, capture_output=True,
                          encoding="utf-8")
    assert done.returncode == 2, done.stderr
    assert "1 row is pending" in done.stdout


def test_the_golden_set_of_the_repo_has_no_mistakes_in_its_form():
    categories, problems = read_golden(REPO / "frontend/tests/golden")
    assert problems == []
    assert set(categories) == {
        "navigation", "numbers", "date_time", "abbreviations", "addresses", "ui", "foreign", "stress"}
    # What the plan asks for
    assert len(categories["navigation"]) >= 120
    assert sum(map(len, categories.values())) >= 500

    lines = (DATA / "phone_inventory.tsv").read_text(encoding="utf-8").splitlines()
    inventory = [line.split("\t") for line in lines if line and line[0] != "#"]
    vowels = "|".join(symbol for symbol, kind, _ in inventory if kind == "vowel")
    consonants = "|".join(symbol for symbol, kind, _ in inventory if kind != "vowel")
    # Exactly one stressed vowel, and a mark of ToIpa at the end
    word = re.compile(f"(?:{consonants}|(?:{vowels})ː?)*ˈ(?:{vowels})ː?(?:{consonants}|(?:{vowels})ː?)*[,.?!]?")
    bad = [(row.place, spoken) for rows in categories.values() for row in rows
           for spoken in row.expected[1].split(" ") if row.expected[1] and not word.fullmatch(spoken)]
    assert bad == []
