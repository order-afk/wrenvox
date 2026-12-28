"""The C++ core gives the Piper voice the same ids as piper_listen.py, with which the project owner approved the voice.

Install the module and onnx, and build wvsay first:
  pip install ./frontend/python onnx==1.24.0
  cmake -S core -B build/core && cmake --build build/core
  pytest tools/test_piper_parity.py -v
WVSAY names a wvsay that is somewhere else. If the voice is not in bench/out/models, the first run downloads it (67 MB).
No test runs the voice.
"""
import json
import os
import subprocess
import sys
from pathlib import Path

import onnx
import pytest
from wrenvox_frontend import Frontend

from golden_report import read_golden
from piper_listen import piper_clauses, piper_ids, read_map
from prepare_piper_voice import main

REPO = Path(__file__).resolve().parents[1]
DATA = REPO / "frontend/data"
MAP = REPO / "tools/piper_map.tsv"
CONFIG = REPO / "bench/out/models/piper.onnx.json"
WVSAY = Path(os.environ.get("WVSAY", REPO / "build/core/wvsay"))


@pytest.fixture(scope="session")
def voice(tmp_path_factory):
    """The voice folder, as the app gets it."""
    out = tmp_path_factory.mktemp("piper") / "new" / "voice"
    assert main(["--out", str(out)]) == 0
    return out


def rows(voice):
    return [line.split("\t") for line in (voice / "voice.tsv").read_text(encoding="utf-8").splitlines()]


def wvsay(voice, text):
    return subprocess.run([WVSAY, "--data", DATA, "--voice", voice, "--ids"], input=text.encode(), capture_output=True)


def test_wvsay_gives_the_ids_of_piper_listen(voice):
    categories, problems = read_golden(REPO / "frontend/tests/golden")
    assert problems == []
    texts = [row.text for category in categories.values() for row in category]
    assert len(texts) >= 653

    frontend, piper_map = Frontend(DATA), read_map(MAP)
    id_map = json.loads(CONFIG.read_text(encoding="utf-8"))["phoneme_id_map"]
    expected = [" | ".join(" ".join(map(str, piper_ids(clause, piper_map, id_map)))
                           for clause in piper_clauses(frontend.process(text))) for text in texts]
    done = wvsay(voice, "".join(f"{text}\n" for text in texts))
    assert (done.returncode, done.stderr) == (0, b"")
    lines = done.stdout.decode().split("\n")
    assert len(lines) == len(texts) + 1 and lines.pop() == ""
    assert [row for row in zip(texts, expected, lines) if row[1] != row[2]] == []


def test_a_text_without_a_word_is_an_empty_line(voice):
    assert wvsay(voice, "👍\n\nkâr\r\n").stdout == b"\n\n1 0 23 0 22 0 120 0 14 0 122 0 30 0 10 0 2\n"


def test_wvsay_names_what_is_missing(voice, tmp_path):
    done = wvsay(tmp_path, "kâr\n")
    assert (done.returncode, done.stdout) == (1, b"")
    assert f"{tmp_path}/voice.tsv: cannot read the file" in done.stderr.decode()
    done = subprocess.run([WVSAY, "--data", tmp_path, "--voice", voice, "--ids"], input=b"", capture_output=True)
    assert (done.returncode, done.stdout) == (1, b"")
    assert str(tmp_path) in done.stderr.decode()


@pytest.mark.parametrize("arguments", [
    [], ["--ids"], ["--data", "a", "--ids"], ["--voice", "a", "--ids"], ["--data", "a", "--voice", "b"],
    ["--data", "a", "--ids", "--voice"], ["--data", "a", "--voice", "b", "--ids", "kâr"],
], ids=" ".join)
def test_wrong_arguments_are_rejected(arguments):
    done = subprocess.run([WVSAY, *arguments], input=b"", capture_output=True)
    assert (done.returncode, done.stdout) == (2, b"")
    assert b"usage: wvsay" in done.stderr


# --- The voice folder ---


def test_the_folder_has_the_voice_and_its_tables(voice):
    assert sorted(path.name for path in voice.iterdir()) == ["acoustic.onnx", "decoder.onnx", "piper_map.tsv", "voice.tsv"]
    assert (voice / "piper_map.tsv").read_bytes() == MAP.read_bytes()
    inputs = {name: [i.name for i in onnx.load(voice / name).graph.input] for name in ("acoustic.onnx", "decoder.onnx")}
    assert inputs["acoustic.onnx"] == ["input", "input_lengths", "scales"]
    assert len(inputs["decoder.onnx"]) == 1


def test_the_values_and_ids_of_the_voice(voice):
    assert dict(row for row in rows(voice) if row[0] != "id") == {
        "sample_rate": "22050", "hop": "256", "overlap": "12", "chunks": "48 48 64",
        "noise_scale": "0.667", "length_scale": "1", "noise_w": "0.8"}
    id_map = json.loads(CONFIG.read_text(encoding="utf-8"))["phoneme_id_map"]
    assert len(id_map) == 159
    assert {row[1]: [int(row[2])] for row in rows(voice) if row[0] == "id"} == id_map


def test_without_noise_every_run_gives_the_same_audio(voice, tmp_path):
    assert main(["--out", str(tmp_path), "--no-noise"]) == 0
    changed = [(old, new) for old, new in zip(rows(voice), rows(tmp_path), strict=True) if old != new]
    assert changed == [(["noise_scale", "0.667"], ["noise_scale", "0"]), (["noise_w", "0.8"], ["noise_w", "0"])]


def test_the_tool_needs_no_pytorch():
    code = "import sys, prepare_piper_voice; print({'torch', 'onnxruntime', 'skeleton'} & set(sys.modules))"
    done = subprocess.run([sys.executable, "-c", code], env=os.environ | {"PYTHONPATH": str(REPO / "tools")},
                          capture_output=True, encoding="utf-8")
    assert (done.stdout, done.returncode) == ("set()\n", 0), done.stderr
