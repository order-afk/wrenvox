"""Run with: pytest bench/models -v

The first run downloads the Piper voice (67 MB) into bench/out/models.
"""
import io
import math
import tarfile
from pathlib import Path

import ncnn
import numpy as np
import onnx
import onnxruntime
import pytest
from onnx import TensorProto, helper

from prepare import fetch, fetch_piper, split_piper, to_ncnn
from skeleton import build_skeleton

HOP = 256

# "iki yüz metre sonra." in Piper's phone ids: ^ (1) first, $ (2) last, _ (0) after every phone.
SENTENCE = [21, 23, 21, 3, 22, 37, 38, 3, 25, 18, 32, 92, 18, 3, 31, 27, 26, 92, 14, 10]
PIPER_IDS = [1, 0] + [i for phone in SENTENCE for i in (phone, 0)] + [2]

# The two lengths each model is converted with. The tests run it with a third one.
NCNN_SHAPES = {
    "piper_b": ("[1,192,24]f32", "[1,192,48]f32"),
    "wv_m_enc": ("[1,110]i64", "[1,60]i64"),
    "wv_m_frame": ("[1,192,200]f32", "[1,192,90]f32"),
    "wv_m_dec": ("[1,192,24]f32", "[1,192,48]f32"),
}


@pytest.fixture(scope="session")
def piper():
    return fetch_piper(Path(__file__).parents[1] / "out" / "models")


def snr(got, want):
    """Signal-to-noise ratio in dB. For several outputs, the worst one."""
    assert len(got) == len(want) > 0
    worst = math.inf
    for g, w in zip(got, want):
        g, w = g.astype(np.float64).ravel(), w.astype(np.float64).ravel()
        assert g.size == w.size
        assert np.isfinite(g).all() and np.isfinite(w).all()
        signal, noise = np.sum(w**2), np.sum((g - w) ** 2)
        assert signal > 0
        if noise > 0:
            worst = min(worst, 10 * math.log10(signal / noise))
    return worst


def ort_run(path, *inputs):
    options = onnxruntime.SessionOptions()
    options.log_severity_level = 3
    session = onnxruntime.InferenceSession(path, options, providers=["CPUExecutionProvider"])
    names = [i.name for i in session.get_inputs()]
    assert len(names) == len(inputs)
    return session.run(None, dict(zip(names, inputs)))


def piper_inputs():
    ids = np.array([PIPER_IDS], np.int64)
    return ids, np.array([ids.size], np.int64), np.array([0, 1, 0], np.float32)


def run_whole(model):
    return ort_run(model, *piper_inputs())


def latents(directory):
    return ort_run(directory / "piper_a.onnx", *piper_inputs())[0]


def run_split(directory):
    return ort_run(directory / "piper_b.onnx", latents(directory))


def run_chunked(directory, chunk, overlap):
    z = latents(directory)
    frames = z.shape[2]
    assert frames > 2 * chunk
    pcm = []
    for begin in range(0, frames, chunk):
        end = min(begin + chunk, frames)
        left, right = max(begin - overlap, 0), min(end + overlap, frames)
        out = ort_run(directory / "piper_b.onnx", z[:, :, left:right])[0].ravel()
        pcm.append(out[(begin - left) * HOP : (end - left) * HOP])
    return [np.concatenate(pcm)]


def model_input(directory, name):
    rng = np.random.default_rng(1)
    if name == "piper_b":
        return latents(directory)
    if name.endswith("_enc"):
        return rng.integers(0, 96, (1, 37), np.int64)
    return rng.standard_normal((1, 192, 31), np.float32)


def run_ort(directory, name):
    return ort_run(directory / f"{name}.onnx", model_input(directory, name))


def run_ncnn(directory, name):
    param = to_ncnn(directory / f"{name}.onnx", *NCNN_SHAPES[name])
    net = ncnn.Net()
    assert net.load_param(str(param)) == 0
    assert net.load_model(str(param.with_suffix(".bin"))) == 0
    x = model_input(directory, name)[0]  # ncnn has no batch axis
    if x.dtype == np.int64:
        x = x.astype(np.int32)  # ncnn's Embed layer reads 32-bit ids
    extractor = net.create_extractor()
    assert extractor.input(net.input_names()[0], ncnn.Mat(x)) == 0
    outputs = []
    for name in net.output_names():
        status, mat = extractor.extract(name)
        assert status == 0
        outputs.append(np.array(mat))
    return outputs


def test_parameter_counts(tmp_path):
    n = {s: build_skeleton(s, tmp_path) / 1e6 for s in "sml"}
    assert n["s"] == pytest.approx(2.2, abs=0.2)
    assert n["m"] == pytest.approx(5.2, abs=0.2)
    assert n["l"] == pytest.approx(9.0, abs=0.3)


@pytest.mark.parametrize("size, width", [("s", 128), ("m", 192), ("l", 256)])
def test_skeleton_parts_fit_together(tmp_path, size, width):
    build_skeleton(size, tmp_path)
    phones, frames = 7, 50
    ids = np.arange(phones, dtype=np.int64)[None]
    hidden, durations = ort_run(tmp_path / f"wv_{size}_enc.onnx", ids)
    assert hidden.shape == (1, width, phones)
    assert durations.shape == (1, 1, phones)
    stretched = hidden[:, :, np.arange(frames) * phones // frames]
    mel = ort_run(tmp_path / f"wv_{size}_frame.onnx", stretched)[0]
    assert mel.shape == (1, 192, frames)
    spec = ort_run(tmp_path / f"wv_{size}_dec.onnx", mel)[0]
    assert spec.shape == (1, 1026, frames)


def test_skeleton_weights_are_the_same_every_time(tmp_path):
    (tmp_path / "a").mkdir()
    (tmp_path / "b").mkdir()
    for d in "ab":
        build_skeleton("s", tmp_path / d)
    for part in ("enc", "frame", "dec"):
        a, b = (onnx.load(tmp_path / d / f"wv_s_{part}.onnx").graph.initializer for d in "ab")
        assert [t.SerializeToString() for t in a] == [t.SerializeToString() for t in b]


def test_split_piper_matches_whole(piper, tmp_path):
    info = split_piper(piper, tmp_path)
    assert (info.channels, info.hop) == (192, 256)
    assert snr(run_split(tmp_path), run_whole(piper)) > 100  # scales = [0, 1, 0]


def test_two_decoder_inputs_are_rejected(tmp_path):
    x, y, z = (helper.make_tensor_value_info(n, TensorProto.FLOAT, [1]) for n in "xyz")
    nodes = [
        helper.make_node("Neg", ["x"], ["p"], "/enc/Neg"),
        helper.make_node("Neg", ["y"], ["q"], "/enc/Neg_1"),
        helper.make_node("Add", ["p", "q"], ["z"], "/dec/Add"),
    ]
    onnx.save(helper.make_model(helper.make_graph(nodes, "g", [x, y], [z])), tmp_path / "in.onnx")
    with pytest.raises(ValueError, match="p.*q"):
        split_piper(tmp_path / "in.onnx", tmp_path)


def test_12_frame_overlap_leaves_no_seam(piper, tmp_path):
    split_piper(piper, tmp_path)
    assert snr(run_chunked(tmp_path, chunk=24, overlap=12), run_split(tmp_path)) > 100


def test_ncnn_gives_the_same_result(piper, tmp_path):
    split_piper(piper, tmp_path)
    build_skeleton("m", tmp_path)
    for name in ("piper_b", "wv_m_enc", "wv_m_frame", "wv_m_dec"):
        assert snr(run_ncnn(tmp_path, name), run_ort(tmp_path, name)) > 50


def test_layer_missing_in_ncnn_is_an_error(tmp_path):
    x, y = (helper.make_tensor_value_info(n, TensorProto.FLOAT, [1, 4, 4]) for n in "xy")
    graph = helper.make_graph([helper.make_node("Hardmax", ["x"], ["y"], "n")], "g", [x], [y])
    opsets = [helper.make_opsetid("", 18)]
    onnx.save(helper.make_model(graph, opset_imports=opsets, ir_version=9), tmp_path / "bad.onnx")
    with pytest.raises(RuntimeError, match="bad.onnx"):
        to_ncnn(tmp_path / "bad.onnx", "[1,4,4]f32", "[1,4,4]f32")
    assert not (tmp_path / "bad.ncnn.param").exists()


def test_download_with_a_wrong_checksum_is_rejected(tmp_path):
    archive = tmp_path / "voice.tar.bz2"
    with tarfile.open(archive, "w:bz2") as tar:
        entry = tarfile.TarInfo("voice/model.onnx")
        entry.size = 5
        tar.addfile(entry, io.BytesIO(b"model"))
    dest = tmp_path / "out" / "model.onnx"
    with pytest.raises(ValueError, match="SHA-256"):
        fetch(archive.as_uri(), "0" * 64, "voice/model.onnx", dest)
    assert not dest.exists()
