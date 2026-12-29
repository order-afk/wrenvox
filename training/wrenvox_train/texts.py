"""The texts that the voice is trained with.

Usage:
  python -m wrenvox_train.texts --check                (counts the lists and names what is wrong with them)
  python -m wrenvox_train.texts --check --folder DIR   (the same for the lists of another folder)

The lists are in training/texts, one text on each line. Empty lines and lines that start with "# " are skipped.
difficult.tsv also has the word that the sentence is there for and the reading that is right, and evaluation.tsv has the
category of the sentence. The voice is not trained with evaluation.tsv.

The exit code is 0 if everything is right, 1 if something is wrong and 2 for a wrong option.
"""
import argparse
import hashlib
import sys
from collections import Counter
from pathlib import Path
from typing import NamedTuple

from wrenvox_frontend import normalize, process, to_ipa

from .symbols import MARKS, SYMBOLS, clauses

REPO = Path(__file__).resolve().parents[2]
FOLDER = REPO / "training/texts"
GOLDEN = REPO / "frontend/tests/golden"

# The part of the time that each category should have, and its lists.
SHARES = {
    "navigation": (0.30, ["navigation"]),
    "numbers, dates and times": (0.20, ["numbers"]),
    "interface and letters": (0.10, ["interface", "letters"]),
    "questions and exclamations": (0.10, ["questions"]),
    "general": (0.30, ["general", "difficult"]),
}
SOURCES = [source for _, sources in SHARES.values() for source in sources]
SHARE_TOLERANCE = 0.015
HOURS = (1.25, 1.35)  # so that one hour is left after rejections
SECONDS = (1, 12)  # of each text

MIN_SYMBOL, MIN_MARK = 20, 50
# The frontend writes these four only for words that nobody says, such as "öğ".
NEVER_SPOKEN = {"eː", "ˈeː", "ˈøː", "ˈyː"}


class Text(NamedTuple):
    id: str  # from the text itself, so that it stays when another row is removed
    source: str  # the name of the list
    written: str
    spoken: str  # what normalize returns. The model that generates the clips reads this
    ids: list[list[int]]  # what our own model gets

    @classmethod
    def of(cls, source: str, written: str) -> "Text":
        digest = hashlib.sha256(written.encode()).hexdigest()[:10]
        return cls(f"{source}-{digest}", source, written, normalize(written), clauses(process(written)))


class Difficult(NamedTuple):
    word: str  # as it is spoken: "vayfay" for "Wi-Fi"
    reading: str  # the right one, as to_ipa writes it
    written: str


def _rows(source: str, folder: Path, columns: int) -> list[list[str]]:
    path = folder / f"{source}.tsv"
    rows = []
    for number, line in enumerate(path.read_text(encoding="utf-8").splitlines(), start=1):
        if not line or line.startswith("# "):
            continue
        row = line.split("\t")
        if len(row) != columns or not all(row):
            raise ValueError(f"{path}:{number}: expected {columns} columns: {line}")
        rows.append(row)
    return rows


def read(source: str, folder: Path = FOLDER) -> list[Text]:
    """The texts of one list. "evaluation" is one too."""
    columns = {"difficult": 3, "evaluation": 2}.get(source, 1)
    return [Text.of(source, row[-1]) for row in _rows(source, folder, columns)]


def difficult(folder: Path = FOLDER) -> list[Difficult]:
    return [Difficult(*row) for row in _rows("difficult", folder, 3)]


def build(folder: Path = FOLDER) -> list[Text]:
    """All texts that the voice is trained with."""
    return [text for source in SOURCES for text in read(source, folder)]


def seconds(text: Text) -> float:
    """The estimated length at the pace of the temporary voice.

    The two numbers fit the five sentences of the table "First audio, estimated" in the Phase 3a plan. A symbol takes
    47.5 ms and a clause 200 ms more. The clauses are those of the text and not those of ids, which can be cut.
    """
    words = [word for word in process(text.written) if word.phones]
    if not words:
        return 0.0
    marks = sum(word.after in MARKS for word in words) + (words[-1].after not in MARKS)
    symbols = sum(len(word.phones) for word in words) + len(words) - marks + 3 * marks  # ^ , $ of each clause
    return 0.0475 * symbols + 0.2 * marks


def _key(written: str) -> str:
    """The spoken words without marks and case, so that only another wording is another text."""
    spoken = "".join(c for c in normalize(written) if c not in MARKS.values())
    return spoken.replace("I", "ı").replace("İ", "i").lower()


def _golden_sentences() -> set[str]:
    # The 20 sentences that the project owner approved by ear came from the golden set. Nothing says which ones, so all
    # of its sentences stay out. Its single words may be trained.
    keys = {_key(line.split("\t")[0]) for path in GOLDEN.glob("*.tsv")
            for line in path.read_text(encoding="utf-8").splitlines() if line and not line.startswith("# ")}
    return {key for key in keys if " " in key}


def check(folder: Path = FOLDER) -> list[str]:
    """What is wrong with the lists, one line for each problem."""
    training, evaluation = build(folder), read("evaluation", folder)
    problems = []

    low, high = SECONDS
    for text in training + evaluation:
        if not low <= seconds(text) <= high:
            problems.append(f"{text.source}: speaks for {seconds(text):.1f} s: {text.written}")

    golden, seen = _golden_sentences(), set()
    for text in evaluation + training:
        key = _key(text.written)
        if key in seen:
            problems.append(f"{text.source}: is there twice, or in evaluation.tsv too: {text.written}")
        seen.add(key)
        if text.source != "evaluation" and key in golden:
            problems.append(f"{text.source}: is a sentence of the golden set: {text.written}")

    for row in difficult(folder):
        if row.word not in [word.text for word in process(row.written)]:
            problems.append(f"difficult: {row.word} is not in its sentence: {row.written}")
        if row.reading.replace("ː", "") != to_ipa(row.word).replace("ː", ""):
            problems.append(f"difficult: the reading {row.reading} is not {to_ipa(row.word)}: {row.written}")

    total = sum(map(seconds, training))
    if not HOURS[0] <= total / 3600 <= HOURS[1]:
        problems.append(f"all lists: {total / 3600:.2f} hours instead of {HOURS[0]} to {HOURS[1]}")
    for name, (share, sources) in SHARES.items():
        part = sum(seconds(text) for text in training if text.source in sources) / max(total, 1)
        if abs(part - share) > SHARE_TOLERANCE:
            problems.append(f"{name}: {part:.1%} of the time instead of {share:.0%}")

    symbols = Counter(SYMBOLS[i] for text in training for clause in text.ids for i in clause)
    for symbol in SYMBOLS[8:]:
        if symbols[symbol] < MIN_SYMBOL and symbol not in NEVER_SPOKEN:
            problems.append(f"all lists: {symbol} occurs {symbols[symbol]} times instead of {MIN_SYMBOL}")
    # Counted in the text: clauses adds commas of its own where it cuts.
    marks = Counter(c for text in training for c in text.spoken)
    for mark in MARKS.values():
        if marks[mark] < MIN_MARK:
            problems.append(f"all lists: {mark} occurs {marks[mark]} times instead of {MIN_MARK}")
    return problems


def _report(folder: Path) -> None:
    training = build(folder)
    total = sum(map(seconds, training))
    for source in SOURCES:
        lengths = [seconds(text) for text in training if text.source == source]
        print(f"{source:<12}{len(lengths):>6} texts{sum(lengths) / 60:>7.1f} min{sum(lengths) / max(total, 1):>7.1%}")
    print(f"{'all':<12}{len(training):>6} texts{total / 60:>7.1f} min")
    longer = [row for row in difficult(folder) if row.reading != to_ipa(row.word)]
    print(f"\n{len(longer)} difficult words have a long vowel that the frontend reads as a short one:")
    for row in longer:
        print(f"  {row.word}: {row.reading}, not {to_ipa(row.word)}")


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--check", action="store_true", required=True, help="check the lists")
    parser.add_argument("--folder", type=Path, default=FOLDER, metavar="DIR", help="the lists, training/texts if left out")
    options = parser.parse_args(argv)
    try:
        _report(options.folder)
        problems = check(options.folder)
    except (OSError, ValueError) as error:
        problems = [str(error)]
    for problem in problems:
        print(problem, file=sys.stderr)
    return 1 if problems else 0


if __name__ == "__main__":
    sys.exit(main())
