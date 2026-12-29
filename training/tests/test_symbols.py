"""Run with: pytest training/tests -v

Install the tools first: pip install ./frontend/python -e ./training
"""
from pathlib import Path

import pytest
from wrenvox_frontend import process

from wrenvox_train.symbols import SYMBOLS, clauses

INVENTORY = Path(__file__).resolve().parents[2] / "frontend/data/phone_inventory.tsv"
SPECIAL = ["_", "^", "$", " ", ",", ".", "?", "!"]


def spoken(text):
    """The clauses of a text as symbols, joined."""
    return ["".join(SYMBOLS[i] for i in clause) for clause in clauses(process(text))]


def phone_count(clause):
    return sum(SYMBOLS[i] not in SPECIAL for i in clause)


def test_the_symbols_are_those_of_the_inventory():
    rows = [line.split("\t") for line in INVENTORY.read_text(encoding="utf-8").splitlines() if line[:2] != "# "]
    vowels = [symbol for symbol, kind, _ in rows if kind == "vowel"]
    consonants = [symbol for symbol, kind, _ in rows if kind != "vowel"]
    assert (len(vowels), len(consonants)) == (8, 23)
    assert len(SYMBOLS) == len(set(SYMBOLS)) == 63
    assert SYMBOLS[:8] == SPECIAL
    forms = [form for v in vowels for form in (v, f"ˈ{v}", f"{v}ː", f"ˈ{v}ː")]
    assert sorted(SYMBOLS[8:]) == sorted(forms + consonants)


def test_a_clause_ends_behind_each_mark():
    assert spoken("Geldin mi? Evet, geldim.") == ["^ɟeldˈin mˈi?$", "^ˈevet,$", "^ɟeldˈim.$"]


@pytest.mark.parametrize("text", ["", "👍", " ", "-"])
def test_without_a_word_there_is_no_clause(text):
    assert spoken(text) == []


def test_stress_and_length_belong_to_the_vowel():
    clause, = clauses(process("kâr"))
    assert [SYMBOLS[i] for i in clause] == ["^", "c", "ˈaː", "ɾ", ".", "$"]


def test_there_is_one_space_between_two_words():
    # The "-" is a word without phones.
    assert spoken("iki  -  üç") == ["^icˈi ˈytʃ.$"]


def test_the_mark_of_a_word_without_phones_moves_to_the_word_before():
    assert spoken("üç - , iki") == ["^ˈytʃ,$", "^icˈi.$"]


def test_the_readings_of_the_frontend_are_kept():
    # The changes of piper_text.cpp are for the Piper voice only: there, "iki yüz" is one word with one stress.
    assert spoken("200") == ["^icˈi jˈyz.$"]


def kar(count, mark):
    """"kar kar ... kar" as one clause with the mark at its end."""
    return "^" + " ".join(["kˈaɾ"] * count) + mark + "$"


def test_a_long_first_clause_is_cut_between_two_words():
    assert spoken("kar " * 10) == [kar(10, ".")]
    assert [phone_count(c) for c in clauses(process("kar " * 10 + "o"))] == [31]  # still fits
    assert [phone_count(c) for c in clauses(process("kar " * 10 + "ve"))] == [30, 2]
    assert spoken("kar " * 11) == [kar(10, ","), kar(1, ".")]


def test_a_first_word_that_is_too_long_for_the_first_clause_stays_whole():
    assert [phone_count(c) for c in clauses(process("a" * 50 + " kar"))] == [50, 3]


def test_a_later_clause_is_cut_only_when_it_is_much_longer():
    assert spoken("kar, " + "kar " * 40) == [kar(1, ","), kar(40, ".")]  # 120 phones still fit
    assert spoken("kar, " + "kar " * 90) == [kar(1, ","), kar(40, ","), kar(40, ","), kar(10, ".")]
    # What is left of the first clause is a later one.
    assert spoken("kar " * 60) == [kar(10, ","), kar(40, ","), kar(10, ".")]


def test_the_count_starts_again_behind_a_mark():
    assert [phone_count(c) for c in clauses(process("kar, " + "kar " * 30 + "kar, " + "kar " * 31))] == [3, 93, 93]


def test_an_endless_word_is_cut_too_and_loses_no_phone():
    words = process("kar " + "a" * 400 + " kar")
    cut = clauses(words)
    assert [phone_count(c) for c in cut] == [3, 120, 120, 120, 43]
    assert [SYMBOLS[c[-2]] for c in cut] == [",", ",", ",", ",", "."]
    phones = [i for c in cut for i in c if SYMBOLS[i] not in SPECIAL]
    assert phones == [i for word in words for c in clauses([word]) for i in c if SYMBOLS[i] not in SPECIAL]
    assert len(phones) == 406
