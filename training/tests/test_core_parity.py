"""The C++ core speaks like the training: it gives the model the same ids, and the audio is that of PyTorch.

Build wvsay first; bench/scripts/fetch_runtimes.sh gets what it needs:
  cmake -S core -B build/core && cmake --build build/core
  pytest training/tests/test_core_parity.py -v
WVSAY names a wvsay that is somewhere else.
"""
import math
import os
import subprocess
import wave
from pathlib import Path

import numpy as np
import pytest
import torch
from wrenvox_frontend import process

from wrenvox_train.export import export
from wrenvox_train.model import HOP, N_FFT, Wren
from wrenvox_train.symbols import clauses

REPO = Path(__file__).resolve().parents[2]
WVSAY = Path(os.environ.get("WVSAY", REPO / "build/core/wvsay"))


@pytest.fixture(scope="module")
def voice(tmp_path_factory):
    """A model with random weights and the folder of its voice. Every phone has another duration."""
    torch.manual_seed(1)
    model = Wren().eval()
    with torch.no_grad():
        model.duration[-1].bias += math.log(4)
        # Louder, but not over 1: the rounding to 16 bits would hide a difference otherwise.
        model.decoder[-1].weight *= 10
        model.decoder[-1].bias *= 10
    out = tmp_path_factory.mktemp("voice")
    export(model, out, trained_steps=0)
    return model, out


def wvsay(folder, *arguments, text=""):
    return subprocess.run([WVSAY, "--data", REPO / "frontend/data", "--voice", folder, *arguments],
                          input=text.encode(), capture_output=True)


def test_wvsay_gives_the_ids_of_the_training(voice):
    # The first column of every row: see tools/golden_report.py.
    texts = [line.split("\t")[0] for path in sorted((REPO / "frontend/tests/golden").glob("*.tsv"))
             for line in path.read_text(encoding="utf-8").split("\n") if line and not line.startswith("# ")]
    assert len(texts) >= 653
    # Long ones too: the first clause has at most 31 phones and a later one 120.
    texts += [" ".join(texts[i : i + 40]) for i in range(0, 400, 40)]
    texts += ["kar " * 90, "kar, " + "kar " * 90, "a" * 400, "", "👍"]
    expected = [" | ".join(" ".join(map(str, clause)) for clause in clauses(process(text))) for text in texts]
    done = wvsay(voice[1], "--ids", text="".join(f"{text}\n" for text in texts))
    assert (done.returncode, done.stderr) == (0, b"")
    lines = done.stdout.decode().split("\n")
    assert len(lines) == len(texts) + 1 and lines.pop() == ""
    assert [row for row in zip(texts, expected, lines) if row[1] != row[2]] == []


@torch.no_grad()
def pytorch_audio(model, clause, rate):
    """The audio of a clause, and its number of frames. torch.istft drops the first and the last 128 samples."""
    hidden, durations = model.encode(torch.tensor([clause]))
    counts = (durations[0, 0] / rate + 0.5).floor().clamp(1, 200).long()
    assert len(counts.unique()) > 3
    spectrum = model.decode(model.frames(hidden.repeat_interleave(counts, dim=2)))[0]
    real, imaginary = spectrum.chunk(2)
    audio = torch.istft(torch.complex(real, imaginary), N_FFT, HOP, window=torch.hann_window(N_FFT))
    return audio.numpy(), int(counts.sum())


@pytest.mark.parametrize("rate", [1, 0.5, 2])
@pytest.mark.parametrize("text", ["Sağa dönün.", "Üç yüz metre sonra 1453. Sokak yönünde Sağa dönün."])
def test_the_audio_of_the_core_is_that_of_pytorch(voice, tmp_path, text, rate):
    model, folder = voice
    done = wvsay(folder, "--out", tmp_path / "out.wav", "--rate", str(rate), text)
    assert (done.returncode, done.stderr) == (0, b"")
    with wave.open(str(tmp_path / "out.wav"), "rb") as wav:
        assert (wav.getnchannels(), wav.getsampwidth(), wav.getframerate()) == (1, 2, 24000)
        got = np.frombuffer(wav.readframes(wav.getnframes()), "<i2") / 32767

    # The second text has a first clause that is cut. There is no pause behind it.
    edge = HOP // 2
    for clause in clauses(process(text)):
        want, frames = pytorch_audio(model, clause, rate)
        part, got = got[: frames * HOP], got[frames * HOP :]
        assert len(want) == len(part) - 2 * edge
        assert 0.1 < np.abs(want).max() < 1
        noise = np.sum((part[edge:-edge] - want) ** 2)
        assert 10 * math.log10(np.sum(want.astype(np.float64) ** 2) / noise) > 60
    assert len(got) == 0


def test_a_folder_without_a_symbol_does_not_load(voice, tmp_path):
    for path in voice[1].glob("*.onnx"):
        (tmp_path / path.name).symlink_to(path)
    table = (voice[1] / "voice.tsv").read_text(encoding="utf-8")
    (tmp_path / "voice.tsv").write_text(table.replace("id\tˈaː\t11\n", ""), encoding="utf-8")
    done = wvsay(tmp_path, "--ids", text="kâr\n")
    assert (done.returncode, done.stdout) == (1, b"")
    assert done.stderr.decode() == f'wvsay: {tmp_path}/voice.tsv: the symbol "ˈaː" is missing\n'
