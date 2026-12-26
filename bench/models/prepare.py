"""Prepares every model the benchmark runs. Usage: python bench/models/prepare.py [OUT_DIR]

Downloads the Piper voice, splits it into an acoustic part and a decoder, builds the untrained
skeletons and converts everything except the acoustic part of Piper to ncnn.
"""
import hashlib
import math
import shutil
import subprocess
import sys
import tarfile
import tempfile
import urllib.request
from pathlib import Path
from typing import NamedTuple

import ncnn
import onnx
import onnx.utils
import pnnx

from skeleton import FRAME_CHANNELS, SIZES, build_skeleton

# For measurement only: this voice goes into no package.
PIPER_URL = (
    "https://github.com/k2-fsa/sherpa-onnx/releases/download/tts-models/"
    "vits-piper-tr_TR-fahrettin-medium.tar.bz2"
)
PIPER_SHA256 = "2ee3c18b5dc0a5faf913f995b027163befa6e7a6ad2f5c6b8a2e99fe1aad8b6d"
PIPER_MODEL = "vits-piper-tr_TR-fahrettin-medium/tr_TR-fahrettin-medium.onnx"


class SplitInfo(NamedTuple):
    cut: str  # name of the tensor between the two parts
    channels: int  # channels of that tensor
    hop: int  # audio samples per frame


def fetch(url: str, sha256: str, member: str, dest: Path) -> None:
    """Downloads a .tar.bz2 archive, verifies it and extracts one file of it to dest."""
    dest.parent.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(dir=dest.parent) as tmp:
        archive, model = Path(tmp, "archive"), Path(tmp, "model")
        with urllib.request.urlopen(url) as src, archive.open("wb") as out:
            shutil.copyfileobj(src, out)
        with archive.open("rb") as f:
            actual = hashlib.file_digest(f, "sha256").hexdigest()
        if actual != sha256:
            raise ValueError(f"SHA-256 of {url} is {actual}, expected {sha256}")
        with tarfile.open(archive, "r:bz2") as tar, model.open("wb") as out:
            shutil.copyfileobj(tar.extractfile(member), out)
        model.replace(dest)  # only a verified, complete file gets the final name


def fetch_piper(out_dir: Path) -> Path:
    model = out_dir / "piper.onnx"
    if not model.exists():
        fetch(PIPER_URL, PIPER_SHA256, PIPER_MODEL, model)
    return model


def split_piper(src: Path, out_dir: Path) -> SplitInfo:
    """Cuts a Piper voice in front of its decoder into piper_a.onnx and piper_b.onnx."""
    graph = onnx.load(src).graph
    decoder = [n for n in graph.node if n.name.startswith("/dec/")]
    known = {t.name for t in graph.initializer}
    known |= {name for n in graph.node if n.op_type == "Constant" for name in n.output}
    known |= {name for n in decoder for name in n.output}
    cuts = sorted({name for n in decoder for name in n.input if name and name not in known})
    if len(cuts) != 1:
        raise ValueError(f"expected one input into the decoder of {src}, found {cuts}")
    cut = cuts[0]

    weights = {t.name: t for t in graph.initializer}
    first = next(n for n in decoder if cut in n.input)
    channels = weights[first.input[1]].dims[1]
    hop = math.prod(
        a.ints[0]
        for n in decoder
        if n.op_type == "ConvTranspose"
        for a in n.attribute
        if a.name == "strides"
    )

    inputs = [i.name for i in graph.input]
    outputs = [o.name for o in graph.output]
    # The published file repeats its metadata keys, which the ONNX checker does not accept.
    onnx.utils.extract_model(src, out_dir / "piper_a.onnx", inputs, [cut], check_model=False)
    onnx.utils.extract_model(src, out_dir / "piper_b.onnx", [cut], outputs, check_model=False)
    return SplitInfo(cut, channels, hop)


def to_ncnn(onnx_path: Path, shape_a: str, shape_b: str) -> Path:
    """Converts a model with one input to ncnn and returns the .param file; .bin is next to it.

    The shapes are in pnnx notation, such as "[1,192,24]f32". The axes in which they differ
    stay variable.
    """
    param = onnx_path.with_suffix(".ncnn.param")
    with tempfile.TemporaryDirectory() as tmp:  # pnnx leaves many files next to its input
        model = onnx.load(onnx_path)
        for node in model.graph.node:
            # pnnx recognizes an embedding only if the default axis is not written out.
            if node.op_type == "Gather" and [a.i for a in node.attribute] == [0]:
                del node.attribute[:]
        onnx.save(model, Path(tmp, "model.onnx"))
        done = subprocess.run(
            [pnnx.EXEC_PATH, "model.onnx", f"inputshape={shape_a}", f"inputshape2={shape_b}"],
            cwd=tmp,
            stdout=subprocess.PIPE,
            stderr=subprocess.STDOUT,
            text=True,
        )
        result = Path(tmp, "model.ncnn.param")
        # pnnx also reports success for layers that ncnn does not have, so load the result.
        if done.returncode != 0 or ncnn.Net().load_param(str(result)) != 0:
            raise RuntimeError(f"pnnx could not convert {onnx_path}:\n{done.stdout}")
        shutil.move(result, param)
        shutil.move(result.with_suffix(".bin"), param.with_suffix(".bin"))
    return param


def main(out_dir: Path) -> None:
    print(split_piper(fetch_piper(out_dir), out_dir))
    to_ncnn(out_dir / "piper_b.onnx", "[1,192,24]f32", "[1,192,48]f32")
    for size, (width, _) in SIZES.items():
        print(f"wv_{size}: {build_skeleton(size, out_dir)} parameters")
        to_ncnn(out_dir / f"wv_{size}_enc.onnx", "[1,110]i64", "[1,60]i64")
        for part, channels in (("frame", width), ("dec", FRAME_CHANNELS)):
            to_ncnn(
                out_dir / f"wv_{size}_{part}.onnx",
                f"[1,{channels},24]f32",
                f"[1,{channels},48]f32",
            )


if __name__ == "__main__":
    root = Path(__file__).parents[1]
    main(Path(sys.argv[1]) if len(sys.argv) > 1 else root / "out" / "models")
