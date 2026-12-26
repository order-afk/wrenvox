"""Untrained Wrenvox skeletons in three sizes.

They have the layers of the planned model, so they show its speed and memory use before any
training. Their output is noise.
"""
from pathlib import Path

import torch
from torch import nn

SYMBOLS = 96
FRAME_CHANNELS = 192
SPEC_CHANNELS = 1026  # real and imaginary parts of the 513 bins of n_fft = 1024
SIZES = {"s": (128, 6), "m": (192, 8), "l": (256, 8)}  # width, decoder blocks


class Block(nn.Module):
    def __init__(self, width):
        super().__init__()
        self.layers = nn.Sequential(
            nn.Conv1d(width, width, 7, padding=3, groups=width),
            nn.Conv1d(width, 3 * width, 1),
            nn.ReLU(),
            nn.Conv1d(3 * width, width, 1),
        )

    def forward(self, x):
        return x + self.layers(x)


def blocks(width, count):
    return [Block(width) for _ in range(count)]


class Encoder(nn.Module):
    """Phone ids (1, T) to hidden states (1, width, T) and durations (1, 1, T)."""

    def __init__(self, width):
        super().__init__()
        self.embedding = nn.Embedding(SYMBOLS, width)
        self.blocks = nn.Sequential(*blocks(width, 6))
        self.durations = nn.Sequential(Block(width), nn.Conv1d(width, 1, 1))

    def forward(self, ids):
        hidden = self.blocks(self.embedding(ids).transpose(1, 2))
        return hidden, self.durations(hidden)


def build_skeleton(size: str, out_dir: Path) -> int:
    """Writes wv_{size}_{enc,frame,dec}.onnx and returns the total parameter count."""
    width, dec_blocks = SIZES[size]
    torch.manual_seed(0)
    enc = Encoder(width)
    frame = nn.Sequential(*blocks(width, 6), nn.Conv1d(width, FRAME_CHANNELS, 1))
    dec = nn.Sequential(
        nn.Conv1d(FRAME_CHANNELS, width, 7, padding=3),
        *blocks(width, dec_blocks),
        nn.Conv1d(width, SPEC_CHANNELS, 1),
    )
    parts = {
        "enc": (enc, torch.zeros(1, 16, dtype=torch.int64), ["hidden", "durations"]),
        "frame": (frame, torch.zeros(1, width, 16), ["frames"]),
        "dec": (dec, torch.zeros(1, FRAME_CHANNELS, 16), ["spec"]),
    }
    for name, (module, example, outputs) in parts.items():
        torch.onnx.export(
            module.eval(),
            (example,),
            out_dir / f"wv_{size}_{name}.onnx",
            input_names=["input"],
            output_names=outputs,
            dynamic_shapes=({example.dim() - 1: torch.export.Dim.DYNAMIC},),
            external_data=False,
            verbose=False,
        )
    return sum(p.numel() for module, _, _ in parts.values() for p in module.parameters())
