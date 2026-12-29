"""Run with: pytest training/tests/test_texts.py -v

Install the tools first: pip install ./frontend/python -e ./training
"""
import re
import shutil
from collections import Counter
from pathlib import Path

import pytest
from wrenvox_frontend import normalize, process, to_ipa

from wrenvox_train import texts
from wrenvox_train.symbols import SYMBOLS, clauses

GOLDEN = Path(__file__).resolve().parents[2] / "frontend/tests/golden"

# The frontend writes these four only for words that nobody says, such as "öğ".
NEVER_SPOKEN = {"eː", "ˈeː", "ˈøː", "ˈyː"}


@pytest.fixture(scope="module")
def training():
    return texts.build()


@pytest.fixture(scope="module")
def evaluation():
    return texts.read("evaluation")


@pytest.fixture
def folder(tmp_path):
    """A copy of the lists that a test can spoil."""
    return Path(shutil.copytree(texts.FOLDER, tmp_path / "texts"))


def add(folder, source, *lines):
    with open(folder / f"{source}.tsv", "a", encoding="utf-8") as file:
        file.writelines(f"{line}\n" for line in lines)


def key(text):
    """The spoken words without marks and case, so that only another wording is another text."""
    return re.sub(r"[,.?!]", "", normalize(text)).replace("I", "ı").replace("İ", "i").lower()


# --- The lists ---


def test_there_are_about_1100_texts_and_1_3_hours(training):
    assert 1050 <= len(training) <= 1150
    assert 1.25 <= sum(map(texts.seconds, training)) / 3600 <= 1.35


def test_each_text_speaks_for_1_to_12_seconds(training, evaluation):
    assert [t.written for t in training + evaluation if not 1 <= texts.seconds(t) <= 12] == []


@pytest.mark.parametrize("sources, share", [
    (["navigation"], 0.30),
    (["numbers"], 0.20),
    (["interface", "letters"], 0.10),
    (["questions"], 0.10),
    (["general", "difficult"], 0.30),
])
def test_the_shares_by_length(training, sources, share):
    part = sum(texts.seconds(t) for t in training if t.source in sources)
    assert part / sum(map(texts.seconds, training)) == pytest.approx(share, abs=0.015)


def test_every_symbol_is_spoken_often_enough(training):
    counts = Counter(SYMBOLS[i] for t in training for clause in t.ids for i in clause)
    rare = {s: counts[s] for s in SYMBOLS[8:] if counts[s] < 20}
    assert set(rare) <= NEVER_SPOKEN, rare


def test_every_mark_is_spoken_often_enough(training):
    # Counted in the text: "clauses" adds commas of its own where it cuts.
    counts = Counter(c for t in training for c in t.spoken)
    assert {mark: counts[mark] for mark in ",.?!" if counts[mark] < 50} == {}


def test_every_letter_is_read_by_its_name(training):
    spoken = [word for t in training if t.source == "letters" for word in key(t.written).split()]
    names = "a be ce çe de e fe ge he ı i je ke le me ne o ö pe re se şe te u ü ve ye ze kü iks yumuşak çift".split()
    assert [name for name in names if spoken.count(name) < 3] == []


def test_numbers_are_spoken_as_words(training):
    assert [t.written for t in training if re.search(r"\d", t.spoken)] == []
    assert sum(bool(re.search(r"\d", t.written)) for t in training if t.source == "numbers") > 100
    assert any("200" in t.written and "iki yüz" in t.spoken for t in training)


def test_no_text_is_there_twice(training, evaluation):
    counts = Counter(key(t.written) for t in training + evaluation)
    assert [k for k, count in counts.items() if count > 1] == []
    assert len({t.id for t in training + evaluation}) == len(training + evaluation)


def test_the_evaluation_has_50_sentences_with_20_of_navigation(evaluation):
    assert len(evaluation) == 50
    rows = (texts.FOLDER / "evaluation.tsv").read_text(encoding="utf-8").splitlines()
    assert sum(row.startswith("navigation\t") for row in rows) == 20


def test_no_sentence_of_the_golden_set_is_in_a_training_list(training):
    # The 20 sentences that the project owner approved by ear came from the golden set. Nothing says which ones, so all
    # of its sentences stay out. Single words may be trained.
    golden = {key(line.split("\t")[0]) for path in GOLDEN.glob("*.tsv")
              for line in path.read_text(encoding="utf-8").splitlines() if line and not line.startswith("# ")}
    assert len(golden) > 600
    assert [t.written for t in training if " " in key(t.written) and key(t.written) in golden] == []


# --- The difficult words ---


def test_there_are_about_200_difficult_words():
    words = [row.word for row in texts.difficult()]
    assert 190 <= len(words) <= 210
    assert len(set(words)) == len(words)
    assert {"kâr", "hâlâ", "lağım", "Beyoğlu"} <= set(words)


def test_each_difficult_word_is_in_its_sentence():
    for row in texts.difficult():
        assert row.word in [word.text for word in process(row.written)], row


def test_the_readings_differ_from_the_frontend_only_in_the_length_of_a_vowel():
    for row in texts.difficult():
        assert row.reading.replace("ː", "") == to_ipa(row.word).replace("ː", ""), row


# --- build ---


def test_a_text_has_what_the_later_steps_need(training):
    for t in training:
        assert t.spoken == normalize(t.written)
        assert t.ids == clauses(process(t.written))
        assert t.id.startswith(f"{t.source}-")


def test_the_id_stays_when_another_row_goes(folder, training):
    path = folder / "general.tsv"
    lines = path.read_text(encoding="utf-8").splitlines(keepends=True)
    first = next(i for i, line in enumerate(lines) if line.strip() and not line.startswith("#"))
    path.write_text("".join(lines[:first] + lines[first + 1:]), encoding="utf-8")
    before, after = [t.id for t in training], [t.id for t in texts.build(folder)]
    assert len(after) == len(before) - 1
    assert set(after) < set(before)


def test_the_length_fits_the_sentences_that_the_plan_estimates():
    for written, seconds in [
        ("Sağa dönün.", 0.8),
        ("Yedi yüz metre sonra Sağa keskin dönün.", 2.0),
        ("250 metre sonra kavşağa girin.", 2.1),
        ("800 m sonra 3. çıkıştan çıkın,", 2.6),
        ("Üç yüz metre sonra 1453. Sokak yönünde Sağa dönün", 3.5),
    ]:
        assert texts.seconds(texts.Text.of("navigation", written)) == pytest.approx(seconds, abs=0.25), written


def test_a_row_with_the_wrong_number_of_columns_is_named(folder):
    add(folder, "general", "Bir\tiki")
    with pytest.raises(ValueError, match=r"general\.tsv:\d+"):
        texts.build(folder)


# --- --check ---


def test_the_lists_pass_the_check(capsys):
    assert texts.main(["--check"]) == 0
    assert "navigation" in capsys.readouterr().out


@pytest.mark.parametrize("source, line, problem", [
    ("general", "Yok.", "speaks for"),
    ("general", "Elli metre sonra Sağa dönün.", "golden set"),
    ("difficult", "kâr\tkˈaɾ\tBu yıl kâr ettiler, sevindiler.", "reading"),
    ("difficult", "kâr\tcˈaːɾ\tBugün hava çok güzel oldu.", "not in its sentence"),
])
def test_the_check_names_a_bad_text(folder, capsys, source, line, problem):
    add(folder, source, line)
    assert texts.main(["--check", "--folder", str(folder)]) == 1
    err = capsys.readouterr().err
    assert problem in err
    assert line.split("\t")[-1] in err


def test_the_check_finds_a_sentence_of_the_evaluation(folder, capsys, evaluation):
    add(folder, "general", evaluation[0].written.replace(".", "!"))
    assert texts.main(["--check", "--folder", str(folder)]) == 1
    assert "twice" in capsys.readouterr().err


def test_the_check_finds_a_missing_part(folder, capsys):
    (folder / "questions.tsv").write_text("", encoding="utf-8")
    assert texts.main(["--check", "--folder", str(folder)]) == 1
    err = capsys.readouterr().err
    assert "questions" in err and "?" in err
