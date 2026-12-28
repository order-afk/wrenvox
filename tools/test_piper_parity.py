"""The C++ core speaks like piper_listen.py, with which the project owner approved the Piper voice: it gives the voice the
same ids, and the audio is the same if the voice has no noise.

Install the module, onnx and onnxruntime, and build wvsay first:
  pip install ./frontend/python onnx==1.24.0 onnxruntime==1.28.0
  cmake -S core -B build/core && cmake --build build/core
  pytest tools/test_piper_parity.py -v
WVSAY names a wvsay that is somewhere else. If the voice is not in bench/out/models, the first run downloads it (67 MB).
"""
import json
import os
import subprocess
import sys
import wave
from pathlib import Path

import numpy as np
import onnx
import pytest
from wrenvox_frontend import Frontend

import piper_listen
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


@pytest.fixture(scope="session")
def quiet_voice(tmp_path_factory):
    """The same without noise, so that every run gives the same audio."""
    out = tmp_path_factory.mktemp("quiet")
    assert main(["--out", str(out), "--no-noise"]) == 0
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
    ["--data", "a", "--voice", "b", "kâr"], ["--data", "a", "--voice", "b", "--out", "c"],
    ["--data", "a", "--voice", "b", "--out", "c", "kâr", "zarar"], ["--data", "a", "--voice", "b", "--out", "c", "--x"],
    ["--data", "a", "--voice", "b", "--out", "c", "--ids"], ["--data", "a", "--voice", "b", "--ids", "--rate", "1"],
    ["--data", "a", "--voice", "b", "--out", "c", "--rate", "fast", "kâr"],
    ["--data", "a", "--voice", "b", "--out", "c", "--threads", "0", "kâr"],
    ["--data", "a", "--voice", "b", "--out", "c", "--threads", "2x", "kâr"],
], ids=" ".join)
def test_wrong_arguments_are_rejected(arguments):
    done = subprocess.run([WVSAY, *arguments], input=b"", capture_output=True)
    assert (done.returncode, done.stdout) == (2, b"")
    assert b"usage: wvsay" in done.stderr


# --- The audio ---


def say(voice, out, *arguments):
    return subprocess.run([WVSAY, "--data", DATA, "--voice", voice, "--out", out, *arguments], capture_output=True)


def samples(path):
    with wave.open(str(path), "rb") as wav:
        assert (wav.getnchannels(), wav.getsampwidth(), wav.getframerate()) == (1, 2, 22050)
        return np.frombuffer(wav.readframes(wav.getnframes()), "<i2").astype(int)


@pytest.mark.parametrize("text", ["200 m sonra 2. çıkıştan çıkın.", "Geldin mi? Evet, geldim.", "-5°C"])
def test_wvsay_writes_the_audio_of_piper_listen(quiet_voice, tmp_path, text):
    expected, out = tmp_path / "expected.wav", tmp_path / "out.wav"
    assert piper_listen.main(["--out", str(expected), "--noise-scale", "0", "--noise-w", "0", "--", text]) == 0
    done = say(quiet_voice, out, text)
    assert (done.returncode, done.stderr) == (0, b"")
    want, got = samples(expected), samples(out)
    assert len(got) == len(want) > 22050 / 2
    assert np.abs(want).max() > 3000
    assert np.abs(got - want).max() <= 2  # of 32767: the chunks and another version of the runtime


def test_the_rate_and_the_threads_of_wvsay(quiet_voice, tmp_path):
    lengths = {}
    for rate in ("0.5", "1", "2"):
        assert say(quiet_voice, tmp_path / "out.wav", "--rate", rate, "--threads", "2", "Sağa dönün.").returncode == 0
        lengths[rate] = len(samples(tmp_path / "out.wav"))
    assert lengths["0.5"] > 1.5 * lengths["1"] and lengths["1"] > 1.3 * lengths["2"]


def test_wvsay_says_why_there_is_no_wav_file(quiet_voice, tmp_path):
    out = tmp_path / "out.wav"
    for done, message in [
        (say(tmp_path, out, "kâr"), f"{tmp_path}/voice.tsv: cannot read the file"),
        (say(quiet_voice, out, "👍"), "no word to speak"),
        (say(quiet_voice, tmp_path / "missing" / "out.wav", "kâr"), f"cannot write {tmp_path}/missing/out.wav"),
    ]:
        assert (done.returncode, done.stdout) == (1, b"")
        assert message in done.stderr.decode()
        assert not out.exists()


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


def test_without_noise_every_run_gives_the_same_audio(voice, quiet_voice):
    changed = [(old, new) for old, new in zip(rows(voice), rows(quiet_voice), strict=True) if old != new]
    assert changed == [(["noise_scale", "0.667"], ["noise_scale", "0"]), (["noise_w", "0.8"], ["noise_w", "0"])]


def test_the_tool_needs_no_pytorch():
    code = "import sys, prepare_piper_voice; print({'torch', 'onnxruntime', 'skeleton'} & set(sys.modules))"
    done = subprocess.run([sys.executable, "-c", code], env=os.environ | {"PYTHONPATH": str(REPO / "tools")},
                          capture_output=True, encoding="utf-8")
    assert (done.stdout, done.returncode) == ("set()\n", 0), done.stderr
