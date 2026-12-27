"""The Turkish text frontend of Wrenvox: text in, spoken words with their phones out.

    >>> normalize("200 m sonra")
    'iki yüz metre sonra'
    >>> to_ipa("Geldin mi?")
    'ɟeldˈin mˈi?'
    >>> process("👍 200 m")[0]
    <Word 'iki' [icˈi] 3-6 Boundary.NONE>

This is the C++ code that runs on the device, with the tables of frontend/data in the package.

Word.begin and Word.end count UTF-16 units of the text, as Android does, and not characters of the str: the emoji above
is one character but two units.

Every str is accepted. A lone surrogate such as "\\ud800" is not a character: it is skipped but counts as one unit. Two
that belong together are read as the character that they form.
"""
from functools import cache
from pathlib import Path

from . import _native
from ._native import Boundary, Frontend, Phone, Word

__all__ = ["Boundary", "Frontend", "Phone", "Word", "normalize", "process", "to_ipa"]


@cache
def _packaged() -> Frontend:
    # Threads that come first at the same time may each load the tables. That is harmless: they never change.
    return Frontend(Path(_native.__file__).with_name("data"))


def normalize(text: str) -> str:
    """The text as it is spoken, with one space between the words and only the marks , . ? !"""
    return _packaged().normalize(text)


def to_ipa(text: str) -> str:
    """The phones of the text, with ˈ before the stressed vowel, ː behind a long one and the marks of normalize."""
    return _packaged().to_ipa(text)


def process(text: str) -> list[Word]:
    """The words of normalize in the same order, with their phones and their place in the text."""
    return _packaged().process(text)
