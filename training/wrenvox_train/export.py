"""Writes the folder from which the core loads our own voice.

Usage: python -m wrenvox_train.export --untrained --out DIR

DIR gets encoder.onnx, frames.onnx, decoder.onnx and voice.tsv. Each line of voice.tsv is a key and its value, or "id",
a symbol and its number, with a tab between them. The folder does not go into the repo.

--untrained writes a model with random weights. It sounds like noise, but it is as fast as a trained one. Every phone
lasts 6 frames, because random durations would say nothing about the speed; the temporary voice has 5 to 7.
"""
import argparse
import copy
import math
import sys
from pathlib import Path

import onnx
import torch
from torch import Tensor, nn

from .model import FRAME_CHANNELS, HOP, N_FFT, SAMPLE_RATE, WIDTH, Wren
from .symbols import SYMBOLS

CHUNKS = (24, 48)  # frames of the first, second, ... chunk; the last one repeats
MIN_SNR = 60  # dB, of the spectrum of chunks against the undivided one
PHONE_FRAMES = 6  # of every phone, where the durations of the model do not count


class _Part(nn.Module):
    """One method of the model as a module, which is what the exporter takes."""

    def __init__(self, model: Wren, method: str):
        super().__init__()
        self.model = model
        self.method = method

    def forward(self, x: Tensor):
        return getattr(self.model, self.method)(x)


def _decode_in_chunks(model: Wren, frames: Tensor, overlap: int) -> Tensor:
    parts = []
    begin = 0
    while begin < frames.shape[2]:
        end = min(begin + CHUNKS[min(len(parts), len(CHUNKS) - 1)], frames.shape[2])
        left = max(begin - overlap, 0)
        parts.append(model.decode(frames[:, :, left : end + overlap])[:, :, begin - left : end - left])
        begin = end
    return torch.cat(parts, dim=2)


def _smallest_overlap(model: Wren) -> int:
    """The frames that the decoder needs on each side of a chunk. They depend on the weights."""
    hidden, _ = model.encode(torch.arange(len(SYMBOLS))[None])
    frames = model.frames(hidden.repeat_interleave(PHONE_FRAMES, dim=2))
    whole = model.decode(frames)
    allowed = whole.square().sum() / 10 ** (MIN_SNR / 10)
    overlap = 0
    # This ends: the decoder sees 21 frames to each side.
    while (_decode_in_chunks(model, frames, overlap) - whole).square().sum() >= allowed:
        overlap += 1
    return overlap


def _remove_notes(path: Path) -> None:
    """The exporter notes where each node comes from, with the folders of this computer. The voice goes into the app."""
    model = onnx.load(path)
    graph = model.graph
    for item in (model, graph, *graph.node, *graph.input, *graph.output, *graph.value_info, *graph.initializer):
        del item.metadata_props[:]
        item.doc_string = ""
    onnx.checker.check_model(model)
    onnx.save(model, path)


@torch.no_grad()
def export(model: Wren, out_dir: Path, trained_steps: int) -> None:
    """Writes the voice folder. The model itself does not change."""
    model = copy.deepcopy(model).cpu().float().eval()
    out_dir.mkdir(parents=True, exist_ok=True)
    parts = {
        "encoder": ("encode", torch.zeros(1, 16, dtype=torch.int64), "ids", ["hidden", "durations"]),
        "frames": ("frames", torch.zeros(1, WIDTH, 16), "stretched", ["frames"]),
        "decoder": ("decode", torch.zeros(1, FRAME_CHANNELS, 16), "frames", ["spectrum"]),
    }
    for name, (method, example, input_name, output_names) in parts.items():
        torch.onnx.export(
            _Part(model, method).eval(),
            (example,),
            out_dir / f"{name}.onnx",
            input_names=[input_name],
            output_names=output_names,
            dynamic_shapes=({example.dim() - 1: torch.export.Dim.DYNAMIC},),
            external_data=False,
            verbose=False,
        )
        _remove_notes(out_dir / f"{name}.onnx")

    rows = [
        ("type", "wren1"),
        ("sample_rate", SAMPLE_RATE),
        ("hop", HOP),
        ("n_fft", N_FFT),
        ("overlap", _smallest_overlap(model)),
        ("chunks", " ".join(map(str, CHUNKS))),
        ("trained_steps", trained_steps),
        *(("id", symbol, i) for i, symbol in enumerate(SYMBOLS)),
    ]
    text = "".join("\t".join(map(str, row)) + "\n" for row in rows)
    (out_dir / "voice.tsv").write_text(text, encoding="utf-8")


def _untrained() -> Wren:
    torch.manual_seed(0)
    model = Wren()
    last = model.duration[-1]
    nn.init.zeros_(last.weight)
    nn.init.constant_(last.bias, math.log(PHONE_FRAMES))
    return model


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--untrained", action="store_true", required=True, help="a model with random weights")
    parser.add_argument("--out", type=Path, required=True, metavar="DIR", help="the voice folder")
    options = parser.parse_args(argv)
    export(_untrained(), options.out, trained_steps=0)
    return 0


if __name__ == "__main__":
    sys.exit(main())
