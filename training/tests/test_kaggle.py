"""Run with: pytest training/tests/test_kaggle.py -v

What runs on Kaggle, without Kaggle: the kernel with folders of its own, and the probe with a fake VoxCPM2.
"""
import importlib.util
import json
import subprocess
import sys
from pathlib import Path

import numpy as np
import pytest

KAGGLE = Path(__file__).resolve().parents[1] / "kaggle"


def load(name):
    spec = importlib.util.spec_from_file_location(f"kaggle_{name}", KAGGLE / f"{name}.py")
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


@pytest.fixture
def kernel(tmp_path, monkeypatch):
    run = load("run")
    for name in ("WORKING", "INPUT", "SCRATCH"):
        folder = tmp_path / name.lower()
        folder.mkdir()
        monkeypatch.setattr(run, name, folder)
    monkeypatch.setattr(run, "COMMIT", "this commit")
    return run


@pytest.fixture(scope="module")
def probe():
    return load("probe")


def test_the_step_that_finishes_leaves_a_file(kernel):
    kernel.main("ends-finish")
    assert "this commit" in (kernel.WORKING / "file.txt").read_text()


def test_the_step_with_an_error_leaves_a_file_first(kernel):
    with pytest.raises(RuntimeError):
        kernel.main("ends-error")
    assert (kernel.WORKING / "file.txt").exists()


def test_the_step_that_waits_leaves_a_file_and_is_no_success_if_kaggle_does_not_end_it(kernel, monkeypatch):
    waited = []
    monkeypatch.setattr(kernel.time, "sleep", waited.append)
    with pytest.raises(RuntimeError, match="time limit"):
        kernel.main("ends-timeout")
    assert (kernel.WORKING / "file.txt").exists()
    assert sum(waited) >= 1800


def test_a_kernel_says_what_it_can_read_of_the_version_before(kernel):
    kernel.main("ends-finish")
    assert (kernel.WORKING / "previous.txt").read_text() == "nothing\n"
    before = kernel.INPUT / "notebooks/somebody/wrenvox-ends-finish/file.txt"
    before.parent.mkdir(parents=True)
    before.write_text("written by an older commit\n")
    kernel.main("ends-finish")
    assert "written by an older commit" in (kernel.WORKING / "previous.txt").read_text()


def test_the_repo_is_cloned_at_the_commit_and_not_into_the_output(kernel, tmp_path, monkeypatch):
    def git(*arguments):
        command = ["git", "-c", "user.name=t", "-c", "user.email=t@example.com", "-C", tmp_path / "github", *arguments]
        return subprocess.run(command, check=True, capture_output=True, text=True).stdout.strip()

    (tmp_path / "github").mkdir()
    git("init", "-q", "-b", "main")
    for content in ("old", "new"):
        (tmp_path / "github/file").write_text(content)
        git("add", ".")
        git("commit", "-q", "-m", content)
    monkeypatch.setattr(kernel, "REPO", (tmp_path / "github").as_uri())
    monkeypatch.setattr(kernel, "COMMIT", git("rev-parse", "HEAD~1"))
    folder = kernel.clone()
    assert (folder / "file").read_text() == "old"
    assert not list(kernel.WORKING.iterdir())


def test_only_the_dtype_of_the_config_changes(probe, tmp_path):
    config = {"architecture": "voxcpm2", "dtype": "bfloat16", "max_length": 8192}
    (tmp_path / "config.json").write_text(json.dumps(config))
    probe.set_dtype(tmp_path, "float16")
    assert json.loads((tmp_path / "config.json").read_text()) == {**config, "dtype": "float16"}


def test_a_config_without_a_dtype_is_an_error(probe, tmp_path):
    # Then the key has another name in this version of the weights, and both runs would use the same type.
    (tmp_path / "config.json").write_text("{}")
    with pytest.raises(KeyError):
        probe.set_dtype(tmp_path, "float16")


def test_the_probe_has_the_same_20_training_texts_each_time(probe):
    from wrenvox_train import texts

    chosen = probe.choose()
    assert len({text.id for text in chosen}) == 20
    assert chosen == probe.choose()
    assert all(text in texts.build() for text in chosen)
    assert {text.source for text in chosen} >= {"navigation", "general", "numbers"}


class FakeVoice:
    """One second of audio for each text, which takes two seconds on the fake clock."""

    def __init__(self, probe, monkeypatch, wav):
        self.now, self.seeds, self.spoken, self.wav = 0.0, [], [], wav
        monkeypatch.setattr(probe.time, "perf_counter", lambda: self.now)

    def seed(self, value):
        self.seeds.append(value)

    def generate(self, text, **settings):
        self.now += 2.0
        self.spoken.append(text)
        return self.wav


def test_the_probe_measures_and_keeps_each_clip(probe, tmp_path, monkeypatch):
    voice, saved = FakeVoice(probe, monkeypatch, np.full(48000, 0.5, dtype=np.float32)), {}
    chosen = probe.choose()[:3]
    result = probe.speak(voice.generate, voice.seed, saved.__setitem__, chosen, tmp_path, "float16")
    assert result["seconds"] == 3
    assert result["rtf"] == 2
    assert result["broken"] == 0
    assert result["peak"] == pytest.approx(0.5)
    # The first one is spoken twice: the first call also compiles the model and is not measured.
    assert [text.split(")", 1)[1] for text in voice.spoken] == [chosen[0].spoken] + [text.spoken for text in chosen]
    assert voice.seeds[1:] == [0, 1, 2]
    assert sorted(saved) == [tmp_path / f"0{i}-float16.flac" for i in (1, 2, 3)]
    rows = (tmp_path / "clips-float16.tsv").read_text(encoding="utf-8").splitlines()
    assert len(rows) == 4 and chosen[0].spoken in rows[1]


def test_broken_audio_is_counted(probe, tmp_path, monkeypatch):
    wav = np.zeros(48000, dtype=np.float32)
    wav[:7] = np.nan
    voice, saved = FakeVoice(probe, monkeypatch, wav), {}
    result = probe.speak(voice.generate, voice.seed, saved.__setitem__, probe.choose()[:2], tmp_path, "float16")
    assert result["broken"] == 14
    assert all(np.isfinite(clip).all() for clip in saved.values())


@pytest.mark.parametrize("rtf, hours, fits", [(7.0, 10.0, True), (7.01, 10.01, False), (0.7, 1.0, True)])
def test_gpu_hours_for_one_hour_of_accepted_clips(probe, rtf, hours, fits):
    assert probe.gpu_hours(rtf) == pytest.approx(hours, abs=0.005)
    assert (probe.gpu_hours(rtf) <= probe.LIMIT_HOURS) == fits


def test_the_description_names_nobody_and_fits_the_format(probe):
    assert "like" not in probe.DESCRIPTION.lower()
    assert not set("()") & set(probe.DESCRIPTION)


def test_the_probe_starts_without_the_packages_of_kaggle():
    subprocess.run([sys.executable, KAGGLE / "probe.py", "--help"], check=True, capture_output=True)
