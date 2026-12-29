"""Speaks 20 training texts with VoxCPM2 and a designed voice: how fast is it on this card, and is the audio clean?

Usage, on a machine with a GPU, voxcpm 2.0.3 and the text frontend:
  python training/kaggle/probe.py --dtype float16 --weights FOLDER --out FOLDER

The weights are downloaded into the folder if it has no config.json. Writes for each number format:
  NN-DTYPE.flac      the clips. The same number is the same text and seed in both formats
  clips-DTYPE.tsv    the time for each clip
  result-DTYPE.json  the real-time factor, the memory and the GPU hours for the pilot
"""
import argparse
import json
import random
import sys
import time
from pathlib import Path

import numpy as np

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))  # wrenvox_train, which is not installed here

from wrenvox_train import texts  # noqa: E402

MODEL, REVISION = "openbmb/VoxCPM2", "7936080b41163874f38610f46f438e2c0757f9fd"  # of 29 December 2026
DESCRIPTION = "An adult man with a calm, clear voice who speaks at a moderate pace"  # only for this probe
COUNT = 20
REJECTED = 0.30  # the part of the clips that the plan expects to lose
LIMIT_HOURS = 10  # for one hour of accepted clips


def choose() -> list[texts.Text]:
    return random.Random(6).sample(texts.build(), COUNT)


def set_dtype(weights: Path, dtype: str) -> None:
    # generate has no option for it.
    path = weights / "config.json"
    config = json.loads(path.read_text(encoding="utf-8"))
    if "dtype" not in config:
        raise KeyError(f"{path} has no dtype")
    config["dtype"] = dtype
    path.write_text(json.dumps(config, indent=4), encoding="utf-8")


def gpu_hours(rtf: float) -> float:
    """The hours of one card for one hour of accepted clips."""
    return rtf / (1 - REJECTED)


def speak(generate, seed, save, chosen: list[texts.Text], out: Path, dtype: str) -> dict:
    """Speaks and saves the texts and gives the numbers of all clips together.

    generate(text) gives the audio at 48 kHz, seed(number) sets the random numbers and save(path, audio) writes a clip.
    """
    def clip(text: texts.Text, number: int) -> np.ndarray:
        seed(number)
        return np.asarray(generate(f"({DESCRIPTION}){text.spoken}"))

    clip(chosen[0], 0)  # not measured: the first call also compiles the model
    rows, spent, length, broken, peak = [], 0.0, 0.0, 0, 0.0
    for number, text in enumerate(chosen):
        begin = time.perf_counter()
        audio = clip(text, number)
        took, seconds = time.perf_counter() - begin, len(audio) / 48000
        broken += int(np.count_nonzero(~np.isfinite(audio)))
        audio = np.nan_to_num(audio, nan=0.0, posinf=0.0, neginf=0.0)
        peak = max(peak, float(np.abs(audio).max(initial=0)))
        save(out / f"{number + 1:02}-{dtype}.flac", audio)
        rows.append(f"{number + 1:02}\t{text.id}\t{seconds:.2f}\t{took:.2f}\t{text.spoken}\n")
        print(rows[-1], end="", flush=True)
        spent, length = spent + took, length + seconds
    (out / f"clips-{dtype}.tsv").write_text("number\tid\tseconds\ttook\tspoken\n" + "".join(rows), encoding="utf-8")
    return {"dtype": dtype, "seconds": length, "rtf": spent / length, "broken": broken, "peak": peak}


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--dtype", choices=["float16", "bfloat16"], required=True)
    parser.add_argument("--weights", type=Path, required=True)
    parser.add_argument("--out", type=Path, required=True)
    options = parser.parse_args()

    import soundfile
    import torch
    from huggingface_hub import snapshot_download
    from voxcpm import VoxCPM

    if not (options.weights / "config.json").exists():
        snapshot_download(MODEL, revision=REVISION, local_dir=options.weights)
    set_dtype(options.weights, options.dtype)
    model = VoxCPM.from_pretrained(str(options.weights), load_denoiser=False, device="cuda:0")
    if model.tts_model.sample_rate != 48000:
        raise ValueError(f"{model.tts_model.sample_rate} Hz instead of 48000")

    options.out.mkdir(parents=True, exist_ok=True)
    result = speak(lambda text: model.generate(text=text), torch.manual_seed,
                   lambda path, audio: soundfile.write(path, audio, 48000), choose(), options.out, options.dtype)
    result |= {
        "memory_gb": torch.cuda.max_memory_reserved() / 1e9,
        "card": torch.cuda.get_device_name(),
        "torch": torch.__version__,
        "revision": REVISION,
        "gpu_hours": gpu_hours(result["rtf"]),
        "within_limit": gpu_hours(result["rtf"]) <= LIMIT_HOURS,
    }
    text = json.dumps(result, indent=2)
    (options.out / f"result-{options.dtype}.json").write_text(text + "\n", encoding="utf-8")
    print(text, flush=True)


if __name__ == "__main__":
    main()
