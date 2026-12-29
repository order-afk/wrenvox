import pytest
import torch

from wrenvox_train.model import Wren
from wrenvox_train.symbols import SYMBOLS


@pytest.fixture(scope="module")
def model():
    torch.manual_seed(0)
    return Wren().eval()


@pytest.mark.parametrize("phones", [1, 7])
def test_the_parts_fit_together(model, phones):
    with torch.no_grad():
        hidden, durations = model.encode(torch.arange(phones)[None])
        assert hidden.shape == (1, 128, phones)
        assert durations.shape == (1, 1, phones)
        frames = model.frames(hidden.repeat_interleave(5, dim=2))
        assert frames.shape == (1, 192, 5 * phones)
        assert model.decode(frames).shape == (1, 1026, 5 * phones)


def test_every_symbol_has_an_embedding(model):
    with torch.no_grad():
        hidden, _ = model.encode(torch.arange(len(SYMBOLS))[None])
    assert hidden.isfinite().all()
    with pytest.raises(IndexError):
        model.encode(torch.tensor([[len(SYMBOLS)]]))


def test_durations_are_frames_and_not_their_logarithm(model):
    with torch.no_grad():
        _, before = model.encode(torch.arange(63)[None])
        bias = model.duration[-1].bias
        bias += 1
        _, after = model.encode(torch.arange(63)[None])
        bias -= 1
    assert (before > 0).all()
    torch.testing.assert_close(after, before * torch.e)


def test_the_predicted_pitch_reaches_the_neighbors_of_a_phone(model):
    ids = torch.arange(9)[None]
    with torch.no_grad():
        pitch = model.pitch(model.encoder(model.embedding(ids).transpose(1, 2)))
        assert pitch.shape == (1, 1, 9)
        added = model.pitch_embedding(pitch)
        hidden, _ = model.encode(ids)
        torch.testing.assert_close(hidden, model.encoder(model.embedding(ids).transpose(1, 2)) + added)
        pitch[0, 0, 4] += 1
        changed = (model.pitch_embedding(pitch) != added).any(dim=1)[0]
    assert changed.nonzero().flatten().tolist() == [3, 4, 5]


def test_the_decoder_sees_21_frames_to_each_side(model):
    frames = torch.randn(1, 192, 60)
    changed = frames.clone()
    changed[:, :, 30] += 1
    with torch.no_grad():
        moved = (model.decode(changed) - model.decode(frames)).abs().amax(dim=1)[0].nonzero().flatten()
    assert moved.min() >= 30 - 21 and moved.max() <= 30 + 21
    assert moved.max() - moved.min() > 20
