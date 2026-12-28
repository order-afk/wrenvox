"""Prepares every model the benchmark runs. Usage: python bench/models/prepare.py [OUT_DIR]

Downloads the Piper voice, splits it into an acoustic part and a decoder and builds the
untrained skeletons.
"""
import hashlib
import math
import shutil
import sys
import tarfile
import tempfile
import urllib.request
from pathlib import Path
from typing import NamedTuple

import onnx
import onnx.utils

# For measurement only: this voice goes into no package.
PIPER_URL = (
    "https://github.com/k2-fsa/sherpa-onnx/releases/download/tts-models/"
    "vits-piper-tr_TR-fahrettin-medium.tar.bz2"
)
PIPER_SHA256 = "2ee3c18b5dc0a5faf913f995b027163befa6e7a6ad2f5c6b8a2e99fe1aad8b6d"
PIPER_MODEL = "vits-piper-tr_TR-fahrettin-medium/tr_TR-fahrettin-medium.onnx"
PIPER_CONFIG = "vits-piper-tr_TR-fahrettin-medium/tr_TR-fahrettin-medium.onnx.json"


class SplitInfo(NamedTuple):
    cut: str  # name of the tensor between the two parts
    channels: int  # channels of that tensor
    hop: int  # audio samples per frame


def fetch(url: str, sha256: str, member: str, dest: Path) -> None:
    """Downloads a .tar.bz2 archive, verifies it and extracts one file of it to dest."""
    fetch_all(url, sha256, {member: dest.name}, dest.parent)


def fetch_all(url: str, sha256: str, members: dict[str, str], out_dir: Path) -> None:
    """The same for several files of one archive. members has the name of each in out_dir."""
    out_dir.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(dir=out_dir) as tmp:
        archive = Path(tmp, "archive")
        with urllib.request.urlopen(url) as src, archive.open("wb") as out:
            shutil.copyfileobj(src, out)
        with archive.open("rb") as f:
            actual = hashlib.file_digest(f, "sha256").hexdigest()
        if actual != sha256:
            raise ValueError(f"SHA-256 of {url} is {actual}, expected {sha256}")
        with tarfile.open(archive, "r:bz2") as tar:
            for member, name in members.items():
                with Path(tmp, name).open("wb") as out:
                    shutil.copyfileobj(tar.extractfile(member), out)
        for name in members.values():
            Path(tmp, name).replace(out_dir / name)  # only a verified, complete file gets the final name


def fetch_piper(out_dir: Path) -> Path:
    """Returns the voice. Its config, which has the phone ids, is next to it as piper.onnx.json."""
    members = {PIPER_MODEL: "piper.onnx", PIPER_CONFIG: "piper.onnx.json"}
    if not all((out_dir / name).exists() for name in members.values()):
        fetch_all(PIPER_URL, PIPER_SHA256, members, out_dir)
    return out_dir / "piper.onnx"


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


def main(out_dir: Path) -> None:
    from skeleton import SIZES, build_skeleton  # here, because tools/prepare_piper_voice.py needs no PyTorch

    print(split_piper(fetch_piper(out_dir), out_dir))
    for size in SIZES:
        print(f"wv_{size}: {build_skeleton(size, out_dir)} parameters")


if __name__ == "__main__":
    root = Path(__file__).parents[1]
    main(Path(sys.argv[1]) if len(sys.argv) > 1 else root / "out" / "models")
