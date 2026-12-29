"""The model of our own voice, size S.

It is deterministic: phones -> durations and pitch -> frames -> spectrum. The core stretches the hidden states between
`encode` and `frames` by the durations, and turns the spectrum into audio.
"""
from torch import Tensor, nn

from .symbols import SYMBOLS

SAMPLE_RATE = 24000
N_FFT = 1024
HOP = 256
WIDTH = 128
FRAME_CHANNELS = 192
SPECTRUM_CHANNELS = N_FFT + 2  # real and imaginary parts of the N_FFT / 2 + 1 bins


class Block(nn.Module):
    """As in bench/models/skeleton.py, whose speed was measured on the T8."""

    def __init__(self):
        super().__init__()
        self.layers = nn.Sequential(
            nn.Conv1d(WIDTH, WIDTH, 7, padding=3, groups=WIDTH),
            nn.Conv1d(WIDTH, 3 * WIDTH, 1),
            nn.ReLU(),
            nn.Conv1d(3 * WIDTH, WIDTH, 1),
        )

    def forward(self, x: Tensor) -> Tensor:
        return x + self.layers(x)


def _blocks(count: int) -> list[Block]:
    return [Block() for _ in range(count)]


class Wren(nn.Module):
    def __init__(self):
        super().__init__()
        self.embedding = nn.Embedding(len(SYMBOLS), WIDTH)
        self.encoder = nn.Sequential(*_blocks(6))
        self.pitch = nn.Sequential(*_blocks(2), nn.Conv1d(WIDTH, 1, 1))
        self.pitch_embedding = nn.Conv1d(1, WIDTH, 3, padding=1)
        self.duration = nn.Sequential(Block(), nn.Conv1d(WIDTH, 1, 1))  # the logarithm of the frames
        self.frame_blocks = nn.Sequential(*_blocks(6), nn.Conv1d(WIDTH, FRAME_CHANNELS, 1))
        self.decoder = nn.Sequential(
            nn.Conv1d(FRAME_CHANNELS, WIDTH, 7, padding=3), *_blocks(6), nn.Conv1d(WIDTH, SPECTRUM_CHANNELS, 1))

    def encode(self, ids: Tensor) -> tuple[Tensor, Tensor]:
        """Ids (1, T) to hidden states (1, 128, T) and durations (1, 1, T) in frames, which are not rounded."""
        hidden = self.encoder(self.embedding(ids).transpose(1, 2))
        return hidden + self.pitch_embedding(self.pitch(hidden)), self.duration(hidden).exp()

    def frames(self, stretched: Tensor) -> Tensor:
        """Hidden states (1, 128, F), each repeated for the duration of its phone, to frames (1, 192, F)."""
        return self.frame_blocks(stretched)

    def decode(self, frames: Tensor) -> Tensor:
        """Frames (1, 192, F) to the spectrum (1, 1026, F): the real parts of all bins, then the imaginary ones."""
        return self.decoder(frames)
