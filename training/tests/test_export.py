import math
from pathlib import Path

import numpy as np
import onnx
import onnxruntime
import pytest
import torch
from wrenvox_frontend import process

from wrenvox_train.export import export, main
from wrenvox_train.model import Wren
from wrenvox_train.symbols import SYMBOLS, clauses

PARTS = ("encoder", "frames", "decoder")


@pytest.fixture(scope="module")
def untrained(tmp_path_factory):
    """The voice folder that the command writes."""
    out = tmp_path_factory.mktemp("untrained") / "new" / "voice"
    assert main(["--untrained", "--out", str(out)]) == 0
    return out


@pytest.fixture(scope="module")
def random(tmp_path_factory):
    """A model with random weights and the folder of its voice."""
    out = tmp_path_factory.mktemp("random")
    torch.manual_seed(1)
    model = Wren()
    export(model, out, trained_steps=7)
    return model.eval(), out


def run(folder, part, data):
    options = onnxruntime.SessionOptions()
    options.log_severity_level = 3
    session = onnxruntime.InferenceSession(folder / f"{part}.onnx", options, providers=["CPUExecutionProvider"])
    name, = (i.name for i in session.get_inputs())
    return session.run(None, {name: data})


def rows(folder):
    return [line.split("\t") for line in (folder / "voice.tsv").read_text(encoding="utf-8").splitlines()]


def values(folder):
    return {row[0]: row[1] for row in rows(folder) if row[0] != "id"}


def snr(got, want):
    assert got.shape == want.shape and np.isfinite(got).all()
    noise = np.sum((got.astype(np.float64) - want) ** 2)
    return math.inf if noise == 0 else 10 * math.log10(np.sum(want.astype(np.float64) ** 2) / noise)


def test_the_folder_has_the_parts_and_the_table(untrained):
    assert sorted(path.name for path in untrained.iterdir()) == [
        "decoder.onnx", "encoder.onnx", "frames.onnx", "voice.tsv"]


def test_the_table_of_the_voice(untrained, random):
    found = values(untrained)
    assert 0 <= int(found.pop("overlap")) <= 21
    assert found == {
        "type": "wren1", "sample_rate": "24000", "hop": "256", "n_fft": "1024", "chunks": "24 48", "trained_steps": "0"}
    assert values(random[1])["trained_steps"] == "7"
    assert [row for row in rows(untrained) if row[0] == "id"] == [
        ["id", symbol, str(i)] for i, symbol in enumerate(SYMBOLS)]


def test_the_exported_parts_have_at_most_2_5_million_parameters(untrained):
    sizes = [math.prod(t.dims) for part in PARTS for t in onnx.load(untrained / f"{part}.onnx").graph.initializer]
    assert 2_000_000 < sum(sizes) <= 2_500_000


def test_the_models_do_not_name_folders_of_this_computer(untrained):
    # They go into the app, and the exporter adds the path of every line of code that it came through.
    for part in PARTS:
        content = (untrained / f"{part}.onnx").read_bytes()
        assert b"model.py" not in content and str(Path.home()).encode() not in content, part


def test_every_phone_of_the_untrained_voice_lasts_6_frames(untrained):
    durations = run(untrained, "encoder", np.arange(63, dtype=np.int64)[None])[1]
    np.testing.assert_allclose(durations, np.full((1, 1, 63), 6), atol=1e-4)


def test_the_untrained_voice_is_the_same_every_time(untrained, tmp_path):
    assert main(["--untrained", "--out", str(tmp_path)]) == 0
    for path in untrained.iterdir():
        assert (tmp_path / path.name).read_bytes() == path.read_bytes(), path.name


@pytest.mark.parametrize("phones", [1, 37, 120])
def test_the_exported_voice_computes_what_pytorch_computes(random, phones):
    model, folder = random
    ids = torch.randint(len(SYMBOLS), (1, phones), generator=torch.Generator().manual_seed(phones))
    with torch.no_grad():
        hidden, durations = model.encode(ids)
        stretched = hidden.repeat_interleave(6, dim=2)
        frames = model.frames(stretched)
        spectrum = model.decode(frames)
    got = run(folder, "encoder", ids.numpy())
    got += run(folder, "frames", stretched.numpy()) + run(folder, "decoder", frames.numpy())
    for ours, theirs in zip(got, (hidden, durations, frames, spectrum), strict=True):
        np.testing.assert_allclose(ours, theirs.numpy(), rtol=0, atol=1e-4)


def chunked(folder, frames, sizes, overlap):
    """The spectrum as the core computes it: chunk by chunk, each with the overlap around it."""
    parts, begin = [], 0
    while begin < frames.shape[2]:
        end = min(begin + sizes[min(len(parts), len(sizes) - 1)], frames.shape[2])
        left = max(begin - overlap, 0)
        part, = run(folder, "decoder", frames[:, :, left : end + overlap])
        parts.append(part[:, :, begin - left : end - left])
        begin = end
    return np.concatenate(parts, axis=2)


@pytest.mark.parametrize("voice", ["untrained", "random"])
def test_the_overlap_is_the_smallest_without_a_seam(voice, untrained, random):
    folder = untrained if voice == "untrained" else random[1]
    # A later clause, because the first one of a text is short.
    _, clause = clauses(process("Evet, üç yüz metre sonra 1453. Sokak yönünde Sağa dönün."))
    hidden, _ = run(folder, "encoder", np.array([clause], np.int64))
    frames, = run(folder, "frames", hidden.repeat(6, axis=2))
    whole, = run(folder, "decoder", frames)
    sizes = [int(size) for size in values(folder)["chunks"].split(" ")]
    assert frames.shape[2] > 3 * sizes[-1]
    enough = [overlap for overlap in range(22) if snr(chunked(folder, frames, sizes, overlap), whole) > 60]
    assert enough == list(range(enough[0], 22))
    assert int(values(folder)["overlap"]) == enough[0]


@pytest.mark.parametrize("arguments", [[], ["--untrained"], ["--out", "voice"]], ids=" ".join)
def test_wrong_arguments_are_rejected(arguments, tmp_path, monkeypatch, capsys):
    monkeypatch.chdir(tmp_path)
    with pytest.raises(SystemExit) as stop:
        main(arguments)
    assert stop.value.code == 2 and "usage:" in capsys.readouterr().err
    assert list(tmp_path.iterdir()) == []
