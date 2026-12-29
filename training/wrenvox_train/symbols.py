"""Words of the text frontend as the symbol ids of our own voice.

The core has the same code in C++ (core/src/wren_text.cpp). Both must give the same ids, or the voice speaks nonsense.
"""
from pathlib import Path

import wrenvox_frontend
from wrenvox_frontend import Boundary, Phone, Word

MAX_PHONES = 120  # in one clause: memory grows with its length
MAX_FIRST_PHONES = 31  # in the first clause of a text, so that the first audio comes soon

MARKS = {Boundary.COMMA: ",", Boundary.PERIOD: ".", Boundary.QUESTION: "?", Boundary.EXCLAMATION: "!"}


def _read_symbols() -> list[str]:
    # The table of the installed module, so that the symbols always fit the phones that it gives.
    table = Path(wrenvox_frontend.__file__).with_name("data") / "phone_inventory.tsv"
    symbols = ["_", "^", "$", " ", *MARKS.values()]  # _ is the pad
    for line in table.read_text(encoding="utf-8").splitlines():
        if not line or line.startswith("# "):
            continue
        symbol, kind, _ = line.split("\t")
        symbols += [symbol, f"ˈ{symbol}", f"{symbol}ː", f"ˈ{symbol}ː"] if kind == "vowel" else [symbol]
    return symbols


SYMBOLS: list[str] = _read_symbols()  # the position is the id
_IDS = {symbol: i for i, symbol in enumerate(SYMBOLS)}


def _phone_id(phone: Phone) -> int:
    return _IDS["ˈ" * phone.stressed + phone.symbol + "ː" * phone.is_long]


def clauses(words: list[Word]) -> list[list[int]]:
    """The ids of each clause: ^, the phones with one space between two words, a mark and $.

    A clause ends behind each mark, or before it gets more than 120 phones. The first clause ends before it gets more
    than 31; only a single word can be longer. A clause that is cut ends with a comma, and a text without a mark at its
    end with a period.
    """
    out: list[list[int]] = []
    clause: list[list[int]] = []  # the phones of each word of the clause that is not finished yet

    def finish(mark: str) -> None:
        ids = [_IDS["^"]]
        for i, phones in enumerate(clause):
            ids += [_IDS[" "]] * (i > 0) + phones
        out.append([*ids, _IDS[mark], _IDS["$"]])
        clause.clear()

    for word in words:
        phones = [_phone_id(phone) for phone in word.phones]
        if clause and sum(map(len, clause)) + len(phones) > (MAX_PHONES if out else MAX_FIRST_PHONES):
            finish(",")
        while len(phones) > MAX_PHONES:  # a word that is too long for any clause
            clause.append(phones[:MAX_PHONES])
            finish(",")
            phones = phones[MAX_PHONES:]
        # A word without phones is left out. Its mark moves to the word before it if that one has none.
        if phones:
            clause.append(phones)
        if clause and word.after in MARKS:
            finish(MARKS[word.after])
    if clause:
        finish(".")
    return out
