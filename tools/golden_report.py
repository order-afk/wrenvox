"""Compares the text frontend with the golden set, the readings that the project owner approves.

Usage: python tools/golden_report.py --min-nav 100 --min-all 98

Install the module first: pip install ./frontend/python. The tables come from frontend/data and not from the package, so
a changed table counts at once. Only a change of the C++ code needs a new install.

The golden set is every .tsv file in frontend/tests/golden, one file for each category. A line that starts with "# " is a
comment. A row is: input, expected_text, expected_phones, approved, with a tab between them. approved is
  y  The owner approved the expected reading. Only these rows count towards a score, and a row is right if both the text
     and the phones are.
  n  The owner rejected the expected reading. The row says nothing about the frontend, so it counts in no score, neither
     as right nor as wrong. It is only counted in the table, until it gets a corrected reading and a y.
  ?  The owner has not decided yet. While there is one, the scores are not final.

Exit code:
  0  No row is pending and both scores reach their threshold: --min-nav for navigation.tsv, --min-all for all files. A
     score without a y row does not reach any.
  1  No row is pending, but a score is below its threshold.
  2  At least one row is pending, whatever the scores are.
  3  There is no report: a bad line, no rows, tables that do not load, or a wrong option.
"""
import argparse
import sys
from collections import Counter
from dataclasses import dataclass
from fractions import Fraction
from pathlib import Path

from wrenvox_frontend import Frontend

REPO = Path(__file__).resolve().parents[1]
COLUMNS = 4


@dataclass
class Row:
    place: str  # navigation.tsv:12
    text: str
    expected: tuple[str, str]  # the text and the phones
    approved: str
    read: tuple[str, str] = ("", "")

    @property
    def right(self) -> bool:
        return self.read == self.expected


def read_golden(directory: Path) -> tuple[dict[str, list[Row]], list[str]]:
    """The rows of each category, and what is wrong with the files."""
    categories, problems, places = {}, [], {}
    for path in sorted(directory.glob("*.tsv")):
        rows = categories[path.stem] = []
        try:
            lines = path.read_text(encoding="utf-8").split("\n")
        except UnicodeDecodeError:
            problems.append(f"{path.name}: not UTF-8")
            continue
        for number, line in enumerate(lines, start=1):
            if not line or line.startswith("# "):
                continue
            place = f"{path.name}:{number}"
            columns = line.split("\t")
            if len(columns) != COLUMNS:
                problems.append(f"{place}: expected {COLUMNS} columns, not {len(columns)}")
                continue
            text, expected_text, expected_phones, approved = columns
            if not text:
                problems.append(f"{place}: the input is empty")
            elif approved not in ("y", "n", "?"):
                problems.append(f"{place}: approved must be y, n or ?, not {approved!r}")
            elif text in places:
                problems.append(f"{place}: the input {text!r} is in {places[text]} already")
            else:
                places[text] = place
                rows.append(Row(place, text, (expected_text, expected_phones), approved))
    if not problems and not any(categories.values()):
        problems.append(f"{directory}: no rows in any .tsv file")
    return categories, problems


def score(rows: list[Row]) -> Fraction | None:
    """The percentage of the approved rows that are right, or None if no row is approved."""
    approved = [row for row in rows if row.approved == "y"]
    return Fraction(100 * sum(row.right for row in approved), len(approved)) if approved else None


def show_score(value: Fraction | None) -> str:
    # Rounded down, so that 99.97% never looks like 100%.
    return "-" if value is None else f"{value * 10 // 1 / 10:.1f}%"


def differences(rows: list[Row]) -> list[Row]:
    return [row for row in rows if not row.right and row.approved != "n"]


def print_differences(rows: list[Row]) -> None:
    for row in differences(rows):
        print(f"{row.place} [{row.approved}] {row.text}")
        for expected, read in zip(row.expected, row.read):
            if expected != read:
                print(f"    expected  {expected}\n    read      {read}")


def print_table(categories: dict[str, list[Row]]) -> None:
    print(f"{'category':<14}{'rows':>6}{'y':>6}{'n':>6}{'?':>6}{'differ':>8}{'score':>8}")
    for name, rows in [*categories.items(), ("all", sum(categories.values(), []))]:
        count = Counter(row.approved for row in rows)
        print(f"{name:<14}{len(rows):>6}{count['y']:>6}{count['n']:>6}{count['?']:>6}{len(differences(rows)):>8}"
              f"{show_score(score(rows)):>8}")


class Parser(argparse.ArgumentParser):
    def error(self, message):
        # The code of argparse is 2, which means pending rows here.
        self.print_usage(sys.stderr)
        self.exit(3, f"{self.prog}: {message}\n")


def main(argv: list[str] | None = None) -> int:
    parser = Parser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--min-nav", type=float, default=100, help="lowest score of navigation.tsv in percent")
    parser.add_argument("--min-all", type=float, default=98, help="lowest score of all files in percent")
    parser.add_argument("--golden-dir", type=Path, default=REPO / "frontend/tests/golden")
    parser.add_argument("--data-dir", type=Path, default=REPO / "frontend/data")
    options = parser.parse_args(argv)

    categories, problems = read_golden(options.golden_dir)
    if not problems:
        try:
            frontend = Frontend(options.data_dir)
        except ValueError as error:
            problems.append(str(error))
    if problems:
        print("\n".join(problems), file=sys.stderr)
        return 3

    everything = sum(categories.values(), [])
    for row in everything:
        row.read = (frontend.normalize(row.text), frontend.to_ipa(row.text))
    for rows in categories.values():
        print_differences(rows)
    print()
    print_table(categories)
    print()

    if pending := sum(row.approved == "?" for row in everything):
        print(f"{pending} rows are pending" if pending > 1 else "1 row is pending")
        return 2
    code = 0
    for name, rows, minimum in [("navigation", categories.get("navigation", []), options.min_nav),
                                ("all", everything, options.min_all)]:
        value = score(rows)
        if value is None:
            print(f"{name}: no row is approved")
            code = 1
        elif not value >= minimum:
            print(f"{name}: {show_score(value)} is below {minimum:g}%")
            code = 1
    return code


if __name__ == "__main__":
    sys.exit(main())
