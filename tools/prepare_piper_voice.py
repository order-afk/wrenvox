"""Writes the folder from which the core loads the temporary Piper voice.

Usage: python tools/prepare_piper_voice.py --out DIR [--no-noise]

Install onnx first (version: bench/models/requirements.txt). If the voice is not in bench/out/models, it is downloaded
(67 MB). It is for development only: neither the voice nor the folder goes into the repo or into a package.

DIR gets acoustic.onnx, decoder.onnx, piper_map.tsv (a copy of the one in tools) and voice.tsv. Each line of voice.tsv
is a key and its value, or "id", a symbol of the voice and its number, with a tab between them.

--no-noise writes 0 for noise_scale and noise_w, so that every run gives the same audio. Only tests use it.
"""
import argparse
import json
import shutil
import sys
from pathlib import Path

REPO = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(REPO / "bench/models"))

from prepare import fetch_piper, split_piper  # noqa: E402

# Frames that the decoder needs on each side of the ones it is asked for, as in bench/src/backend.h.
OVERLAP = 12
# Frames of the first, second, ... chunk; the last one repeats. The T8 cannot keep up with smaller ones, and it computes
# larger ones for much longer than the 500 ms that Android buffers.
CHUNKS = "48 48 64"


def prepare(out_dir: Path, no_noise: bool) -> None:
    model = fetch_piper(REPO / "bench/out/models")
    config = json.loads(model.with_name("piper.onnx.json").read_text(encoding="utf-8"))
    out_dir.mkdir(parents=True, exist_ok=True)
    hop = split_piper(model, out_dir).hop
    (out_dir / "piper_a.onnx").replace(out_dir / "acoustic.onnx")
    (out_dir / "piper_b.onnx").replace(out_dir / "decoder.onnx")
    shutil.copyfile(REPO / "tools/piper_map.tsv", out_dir / "piper_map.tsv")

    inference = config["inference"]
    rows = [
        ("sample_rate", config["audio"]["sample_rate"]),
        ("hop", hop),
        ("overlap", OVERLAP),
        ("chunks", CHUNKS),
        ("noise_scale", 0 if no_noise else inference["noise_scale"]),
        ("length_scale", inference["length_scale"]),
        ("noise_w", 0 if no_noise else inference["noise_w"]),
    ]
    for symbol, (number,) in config["phoneme_id_map"].items():
        rows.append(("id", symbol, number))
    text = "".join("\t".join(map(str, row)) + "\n" for row in rows)
    (out_dir / "voice.tsv").write_text(text, encoding="utf-8")


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--out", type=Path, required=True, metavar="DIR", help="the voice folder")
    parser.add_argument("--no-noise", action="store_true", help="every run gives the same audio")
    options = parser.parse_args(argv)
    prepare(options.out, options.no_noise)
    return 0


if __name__ == "__main__":
    sys.exit(main())
