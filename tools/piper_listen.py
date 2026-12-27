"""Speaks the reading of the text frontend with a Piper voice, to check it by ear.

Usage:
  python tools/piper_listen.py "text" --out output.wav
  python tools/piper_listen.py --out output.wav -- "-5°C"      (a text that starts with a minus)
  python tools/piper_listen.py --batch LIST_FILE --out-dir OUT_DIR

Install first: pip install ./frontend/python onnxruntime numpy. The tables come from frontend/data and not from the
package, so a changed table counts at once. Only a change of the C++ code needs a new install.

LIST_FILE has one text on each line. Empty lines and lines that start with "# " are skipped. OUT_DIR gets 01.wav,
02.wav and so on, and index.tsv, which says what each file is.

The voice is tr_TR-fahrettin-medium. The first run downloads it (67 MB) into bench/out/models. It and everything that it
speaks are for development only: neither goes into the repo or into a package. Piper's own text frontend is not used.
The phones go through tools/piper_map.tsv straight to the ids of the voice. It speaks each clause by itself, with
silence between two of them.

The exit code is 0 if everything was written, 1 if something was wrong and 2 for a wrong option.
"""
import argparse
import hashlib
import json
import math
import shutil
import sys
import tarfile
import tempfile
import urllib.request
import wave
from pathlib import Path
from typing import NamedTuple

from wrenvox_frontend import Boundary, Frontend

REPO = Path(__file__).resolve().parents[1]

# The same voice as in bench/models/prepare.py, which cannot be imported here: it needs onnx and torch.
PIPER_URL = (
    "https://github.com/k2-fsa/sherpa-onnx/releases/download/tts-models/"
    "vits-piper-tr_TR-fahrettin-medium.tar.bz2"
)
PIPER_SHA256 = "2ee3c18b5dc0a5faf913f995b027163befa6e7a6ad2f5c6b8a2e99fe1aad8b6d"
PIPER_MODEL = "vits-piper-tr_TR-fahrettin-medium/tr_TR-fahrettin-medium.onnx"
PIPER_CONFIG = "vits-piper-tr_TR-fahrettin-medium/tr_TR-fahrettin-medium.onnx.json"

# What the voice has for a short vowel that is the last one of its word or stands before two consonants.
LAX = {"i": "ɪ", "y": "ø", "e": "ɛ", "o": "ɔ", "u": "ʊ"}

DIGITS = {"iki", "üç", "dört", "beş", "altı", "yedi", "sekiz", "dokuz"}  # in front of yüz; 100 is only yüz
QUESTION_PARTICLES = {"mı", "mi", "mu", "mü"}

MARKS = {Boundary.COMMA: ",", Boundary.PERIOD: ".", Boundary.QUESTION: "?", Boundary.EXCLAMATION: "!"}


# --- From words to the ids of the voice. The C++ code of Phase 2 does the same. ---


def read_map(path: Path) -> dict[str, list[str]]:
    """The Piper symbols for each of our symbols. The comments in piper_map.tsv explain the format."""
    piper_map = {}
    for number, line in enumerate(path.read_text(encoding="utf-8").split("\n"), start=1):
        if not line or line.startswith("# "):
            continue
        columns = line.split("\t")
        problem = None
        if len(columns) != 2:
            problem = f"expected 2 columns, not {len(columns)}"
        elif not columns[0]:
            problem = "the first column is empty"
        elif columns[0] in piper_map:
            problem = f"{columns[0]} is listed twice"
        elif columns[1] and "" in columns[1].split(" "):
            problem = "there must be one space between two symbols and none around them"
        if problem:
            raise ValueError(f"{path}:{number}: {problem}")
        piper_map[columns[0]] = columns[1].split(" ") if columns[1] else []
    return piper_map


class PiperPhone(NamedTuple):
    """A Phone of the frontend that can lose its stress."""
    symbol: str
    vowel: bool
    is_long: bool
    stressed: bool


class PiperWord(NamedTuple):
    text: str  # in lowercase
    phones: list[PiperPhone]
    after: Boundary


def lower_tr(text: str) -> str:
    return text.replace("I", "ı").replace("İ", "i").lower()


def without_stress(phones: list[PiperPhone]) -> list[PiperPhone]:
    return [phone._replace(stressed=False) for phone in phones]


def piper_clauses(words) -> list[list[PiperWord]]:
    """The words that the voice speaks in one go. A clause ends behind each mark, so its last word has one and no other.

    The voice needs some things in another way than our frontend, which keeps its own reading:
      - "iki yüz" is one word with one stress, and so are the other hundreds.
      - The question particle has no stress behind another word: "Geldin mi?"
      - A word of one vowel has no stress, or it gets too long: the a of "ATM".
      - A text without a mark at its end gets a period, or its last sound is cut off: "yüzyıl"
    """
    # As in ToIpa: a word without phones is left out. Its mark moves to the word before it if that one has none.
    spoken = []
    for word in words:
        if word.phones:
            phones = [PiperPhone(phone.symbol, phone.vowel, phone.is_long, phone.stressed) for phone in word.phones]
            if len(phones) == 1 and phones[0].vowel:
                phones = without_stress(phones)
            spoken.append(PiperWord(lower_tr(word.text), phones, word.after))
        elif spoken and spoken[-1].after == Boundary.NONE:
            spoken[-1] = spoken[-1]._replace(after=word.after)
    if spoken and spoken[-1].after == Boundary.NONE:
        spoken[-1] = spoken[-1]._replace(after=Boundary.PERIOD)

    clauses = []
    for word in spoken:
        if not clauses or clauses[-1][-1].after != Boundary.NONE:
            clauses.append([word])
            continue
        clause, before = clauses[-1], clauses[-1][-1]
        if word.text == "yüz" and before.text in DIGITS:
            clause[-1] = PiperWord(f"{before.text} yüz", before.phones + without_stress(word.phones), word.after)
        elif word.text in QUESTION_PARTICLES:
            clause.append(word._replace(phones=without_stress(word.phones)))
        else:
            clause.append(word)
    return clauses


def mapped(symbol: str, piper_map: dict[str, list[str]]) -> list[str]:
    if symbol not in piper_map:
        raise ValueError(f"{symbol!r} is not in the map")
    return piper_map[symbol]


def piper_phone(phones, i: int, piper_map: dict[str, list[str]]) -> list[str]:
    """The symbols for phones[i] of a word, without its stress.

    Our phones are those of careful Turkish. The voice was trained with the finer symbols of another text frontend, and
    it distorts a sound that it never heard between such neighbors. This changes only what the voice gets, not how the
    frontend reads. It goes away together with the voice.
    """
    phone, rest = phones[i], phones[i + 1:]
    symbols = mapped(phone.symbol, piper_map)
    before_vowel = bool(rest) and rest[0].vowel

    if not phone.vowel:
        # kâr, sükûnet: a k with a j behind it
        if phone.symbol == "c" and before_vowel and rest[0].symbol in ("a", "u"):
            return [*symbols, "j"]
        # köprü, kâr: a tap only between two vowels
        if phone.symbol == "ɾ" and not (before_vowel and i > 0 and phones[i - 1].vowel):
            return ["r"]
        return symbols

    # A long vowel, or sokağı: the first of two different vowels
    if phone.is_long or (before_vowel and rest[0].symbol != phone.symbol):
        return [*symbols, *mapped("ː", piper_map)]
    # seksen, gel: an r, l, m or n that does not begin the next syllable
    if phone.symbol == "e" and rest and rest[0].symbol in ("ɾ", "n", "l", "ɫ", "m"):
        if len(rest) == 1 or not rest[1].vowel:
            return ["æ"]
    # yüzyıl, eksi
    last = not any(other.vowel for other in rest)
    before_two_consonants = len(rest) > 1 and not rest[0].vowel and not rest[1].vowel
    if phone.symbol in LAX and (last or before_two_consonants):
        return [LAX[phone.symbol]]
    return symbols


def piper_symbols(clause: list[PiperWord], piper_map: dict[str, list[str]]) -> list[str]:
    """A clause as symbols of the voice. Spaces, stress and marks stand in the same places as in ToIpa."""
    out = []
    for word in clause:
        if out:
            out.append(" ")
        for i, phone in enumerate(word.phones):
            if phone.stressed:
                out += mapped("ˈ", piper_map)
            out += piper_phone(word.phones, i, piper_map)
        if word.after != Boundary.NONE:
            out += mapped(MARKS[word.after], piper_map)
    return out


def piper_ids(clause: list[PiperWord], piper_map: dict[str, list[str]], id_map: dict[str, list[int]]) -> list[int]:
    """The input of the voice for a clause: ^, then each symbol, then $. There is a pad (_) after each one but $."""
    def ids(symbol):
        if symbol not in id_map:
            raise ValueError(f"{symbol!r} is not a symbol of the voice")
        return id_map[symbol]

    (begin, *_), (pad, *_), (end, *_) = ids("^"), ids("_"), ids("$")
    out = [begin, pad]
    for symbol in piper_symbols(clause, piper_map):
        for symbol_id in ids(symbol):
            out += [symbol_id, pad]
    return [*out, end]


# --- The voice ---


def fetch_piper(model_dir: Path) -> tuple[Path, Path]:
    """The model and its config. If one is missing, downloads the archive, verifies it and extracts both."""
    members = {PIPER_MODEL: model_dir / "piper.onnx", PIPER_CONFIG: model_dir / "piper.onnx.json"}
    if not all(path.exists() for path in members.values()):
        print(f"Downloading the Piper voice into {model_dir}", file=sys.stderr)
        model_dir.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(dir=model_dir) as tmp:
            archive = Path(tmp, "archive")
            with urllib.request.urlopen(PIPER_URL) as src, archive.open("wb") as out:
                shutil.copyfileobj(src, out)
            with archive.open("rb") as f:
                actual = hashlib.file_digest(f, "sha256").hexdigest()
            if actual != PIPER_SHA256:
                raise ValueError(f"SHA-256 of {PIPER_URL} is {actual}, expected {PIPER_SHA256}")
            with tarfile.open(archive, "r:bz2") as tar:
                for member, path in members.items():
                    with Path(tmp, path.name).open("wb") as out:
                        shutil.copyfileobj(tar.extractfile(member), out)
            for path in members.values():
                Path(tmp, path.name).replace(path)  # only a verified, complete file gets the final name
    return members[PIPER_MODEL], members[PIPER_CONFIG]


def load_voice(model: Path, scales: list[float]):
    """A function that turns ids into audio from -1 to 1. scales is noise_scale, length_scale, noise_w."""
    import numpy as np
    import onnxruntime

    options = onnxruntime.SessionOptions()
    options.log_severity_level = 3  # errors only: the model has weights that it does not use
    session = onnxruntime.InferenceSession(model, options, providers=["CPUExecutionProvider"])

    def speak(ids: list[int]):
        audio, = session.run(None, {
            "input": np.array([ids], np.int64),
            "input_lengths": np.array([len(ids)], np.int64),
            "scales": np.array(scales, np.float32),
        })
        return audio.ravel()

    return speak


def join_audio(parts: list, pauses: list[float], sample_rate: int):
    """The parts one after another. pauses has the seconds of silence behind each part. The last one is left out."""
    import numpy as np

    out = []
    for audio, pause in zip(parts, pauses):
        out += [audio, np.zeros(round(pause * sample_rate), np.float32)]
    return np.concatenate(out[:-1])


def write_wav(path: Path, audio, sample_rate: int) -> None:
    """Writes 16-bit mono PCM."""
    import numpy as np

    if not np.isfinite(audio).all():
        raise ValueError(f"{path}: the audio has values that are not finite")
    pcm = np.round(np.clip(audio, -1, 1) * 32767).astype("<i2")
    path.parent.mkdir(parents=True, exist_ok=True)
    with wave.open(str(path), "wb") as wav:
        wav.setnchannels(1)
        wav.setsampwidth(2)
        wav.setframerate(sample_rate)
        wav.writeframes(pcm.tobytes())


# --- The command ---


def read_list(path: Path) -> list[tuple[str, str]]:
    """The place and the text of each sentence in LIST_FILE."""
    lines = enumerate(path.read_text(encoding="utf-8").split("\n"), start=1)
    texts = [(f"{path}:{number}: ", line) for number, line in lines if line.strip() and not line.startswith("# ")]
    if not texts:
        raise ValueError(f"{path}: no sentences")
    return texts


def run(options: argparse.Namespace) -> None:
    texts = read_list(options.batch) if options.batch else [("", options.text)]
    frontend = Frontend(options.data_dir)
    sentences = [piper_clauses(frontend.process(text)) for _, text in texts]
    for (place, text), clauses in zip(texts, sentences):
        if not clauses:
            raise ValueError(f"{place}no word to speak in {text!r}")
    piper_map = read_map(options.map)

    model, config_path = fetch_piper(options.model_dir)
    config = json.loads(config_path.read_text(encoding="utf-8"))
    sample_rate = config["audio"]["sample_rate"]
    # All of them before the first file, so that a gap in the map leaves no half of a list.
    all_ids = [[piper_ids(clause, piper_map, config["phoneme_id_map"]) for clause in clauses] for clauses in sentences]
    scales = [config["inference"][name] if getattr(options, name) is None else getattr(options, name)
              for name in ("noise_scale", "length_scale", "noise_w")]

    if options.batch:
        width = max(2, len(str(len(texts))))
        paths = [options.out_dir / f"{number:0{width}}.wav" for number in range(1, len(texts) + 1)]
    else:
        paths = [options.out]
    speak = load_voice(model, scales)
    for path, clauses, clause_ids, (_, text) in zip(paths, sentences, all_ids, texts):
        pauses = [options.clause_silence if clause[-1].after == Boundary.COMMA else options.sentence_silence
                  for clause in clauses]
        audio = join_audio([speak(ids) for ids in clause_ids], pauses, sample_rate)
        write_wav(path, audio, sample_rate)
        print(f"{path}\t{len(audio) / sample_rate:.2f} s\t{text}")

    if options.batch:
        # The frontend reads a tab like a space, and here it would be a column.
        rows = [(path.name, text.replace("\t", " "), frontend.normalize(text), frontend.to_ipa(text),
                 " | ".join("".join(piper_symbols(clause, piper_map)) for clause in clauses))
                for path, (_, text), clauses in zip(paths, texts, sentences)]
        lines = ["# Columns: file, input, normalized, ipa, piper (what the voice gets, with a | between two clauses).",
                 *map("\t".join, rows)]
        (options.out_dir / "index.tsv").write_text("\n".join(lines) + "\n", encoding="utf-8")


def non_negative(text: str) -> float:
    value = float(text)
    if not (math.isfinite(value) and value >= 0):
        raise ValueError
    return value


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("text", nargs="?", help="what to speak")
    parser.add_argument("--out", type=Path, help="the WAV file for the text")
    parser.add_argument("--batch", type=Path, metavar="LIST_FILE", help="speak every line of this file")
    parser.add_argument("--out-dir", type=Path, help="the folder for the WAV files of --batch")
    parser.add_argument("--model-dir", type=Path, default=REPO / "bench/out/models")
    parser.add_argument("--data-dir", type=Path, default=REPO / "frontend/data")
    parser.add_argument("--map", type=Path, default=REPO / "tools/piper_map.tsv")
    parser.add_argument("--length-scale", type=non_negative, help="over 1 is slower; default: as the voice says")
    parser.add_argument("--noise-scale", type=non_negative, help="variation of the sound; default: as the voice says")
    parser.add_argument("--noise-w", type=non_negative, help="variation of the durations; default: as the voice says")
    parser.add_argument("--sentence-silence", type=non_negative, default=0.2, metavar="SECONDS",
                        help="silence behind . ? and ! if another clause follows; default: %(default)s")
    parser.add_argument("--clause-silence", type=non_negative, default=0.1, metavar="SECONDS",
                        help="silence behind a comma if another clause follows; default: %(default)s")
    options = parser.parse_args(argv)

    if options.batch:
        if options.text is not None or options.out or not options.out_dir:
            parser.error("--batch needs --out-dir, and neither a text nor --out")
    elif options.text is None or not options.out or options.out_dir:
        parser.error('expected "text" --out FILE or --batch LIST_FILE --out-dir DIR')
    if options.length_scale == 0:
        parser.error("--length-scale must be over 0")

    try:
        run(options)
    except (OSError, ValueError) as error:
        print(f"piper_listen: {error}", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
