"""The kernel that training/kaggle_run.sh starts on Kaggle. It runs one step of the repo at one commit.

Kaggle gets only this file, and it cannot get arguments: kaggle_run.sh writes the step and the commit into it. Only what
a step writes to WORKING is output that can be fetched. Everything else goes to SCRATCH.
"""
import subprocess
import sys
import time
from pathlib import Path

STEP = "@STEP@"
COMMIT = "@COMMIT@"

REPO = "https://github.com/order-afk/wrenvox.git"
WORKING = Path("/kaggle/working")
INPUT = Path("/kaggle/input")
SCRATCH = Path("/tmp")


def call(*command) -> None:
    print("+", *command, flush=True)
    subprocess.run([str(part) for part in command], check=True)


def clone() -> Path:
    folder = SCRATCH / "wrenvox"
    call("git", "init", "-q", folder)
    call("git", "-C", folder, "fetch", "-q", "--depth", "1", REPO, COMMIT)
    call("git", "-C", folder, "checkout", "-q", "FETCH_HEAD")
    return folder


def write_file() -> None:
    """Leaves a file, and what is there of the one that the version before has left."""
    before = [f"{path}: {path.read_text()}" for path in sorted(INPUT.rglob("file.txt"))]
    (WORKING / "previous.txt").write_text("".join(before) or "nothing\n")
    (WORKING / "file.txt").write_text(f"{COMMIT} at {time.strftime('%Y-%m-%d %H:%M:%S')}\n")
    print("the files are written", flush=True)


def ends_finish() -> None:
    write_file()


def ends_error() -> None:
    write_file()
    raise RuntimeError("this step ends with an error on purpose")


def ends_timeout() -> None:
    write_file()
    for _ in range(30):
        time.sleep(60)
    raise RuntimeError("Kaggle did not end this run at its time limit. Is --max-hours below 0.5?")


def probe() -> None:
    """VoxCPM2 in both number formats, one after the other, so that each has the card and the memory for itself."""
    repo = clone()
    # Not ./training: it would replace the PyTorch that Kaggle has for its cards.
    call(sys.executable, "-m", "pip", "install", "-q", repo / "frontend/python", "voxcpm==2.0.3")
    for dtype in ("float16", "bfloat16"):
        call(sys.executable, repo / "training/kaggle/probe.py", "--dtype", dtype, "--weights", SCRATCH / "voxcpm2",
             "--out", WORKING)


# kaggle_run.sh reads the names from here.
STEPS = {
    "ends-finish": ends_finish,
    "ends-error": ends_error,
    "ends-timeout": ends_timeout,
    "probe": probe,
}


def main(step: str) -> None:
    print(f"step {step} of commit {COMMIT}", flush=True)
    STEPS[step]()


if __name__ == "__main__":
    main(STEP)
