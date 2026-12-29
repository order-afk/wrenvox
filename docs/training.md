# Training

How the data and the voice of [Phase 3a](superpowers/plans/2026-12-29-phase3a-pilot.md) are made. The work runs on Kaggle and is started from the owner's computer. A field that was not measured stays "not measured".

## Kaggle, once

1. Make an account on kaggle.com and verify the phone number. Without that, a kernel has neither internet nor a GPU.
2. Install the client. The script reads its messages, so the version is pinned. The first command makes a Python environment of its own, and the second one is needed in every new terminal:

   ```bash
   python3 -m venv ~/.venvs/kaggle
   ```
   ```bash
   source ~/.venvs/kaggle/bin/activate
   ```
   ```bash
   pip install kaggle==2.2.6
   ```
3. Create an API token in the Kaggle settings and save it as `~/.kaggle/access_token`, readable only for you (`chmod 600`). It stays there: never in the repo, a log, a kernel or a chat.
4. `kaggle config view` must show your user name. It does not show the token.

## Running a step

```bash
training/kaggle_run.sh STEP [--accelerator none|t4] [--max-hours H]
```

The script starts the private kernel `wrenvox-STEP`, waits for its end and puts its output into `training/out/STEP/`, which git ignores. The kernel clones the public repo at the current commit, so commit and push first. The exit code is 1 if the run failed, was cancelled or reached its time limit, and its output is fetched then as well, if Kaggle has kept it. An earlier output is moved to `training/out/STEP.1`, `STEP.2` and so on.

If the computer is switched off in the meantime, the run goes on. `kaggle kernels status USER/wrenvox-STEP` shows its state, and `kaggle kernels output USER/wrenvox-STEP -p training/out/STEP` fetches the output.

The steps are in `training/kaggle/run.py`. A new one is a function there and a line in `STEPS`.

## How runs end

Each of these steps writes `file.txt` and then ends in its own way. `previous.txt` has what the kernel could read of the version before, or `nothing`. No GPU is needed.

Run all three, and then all three again: only the second version has one before it.

```bash
training/kaggle_run.sh ends-finish
```
```bash
training/kaggle_run.sh ends-error
```
```bash
training/kaggle_run.sh ends-timeout --max-hours 0.1
```

| The run | State | `file.txt` can be fetched | The next version can read it |
|---|---|---|---|
| finishes | not measured | not measured | not measured |
| raises an exception | not measured | not measured | not measured |
| reaches its time limit | not measured | not measured | not measured |

**Storage of the checkpoints:** not decided. If the output of a run that was ended is kept, they stay in `/kaggle/working`. If not, they go to a private Kaggle dataset every 30 minutes.

## VoxCPM2 on a T4

```bash
training/kaggle_run.sh probe --accelerator t4 --max-hours 2
```

It speaks 20 training texts with `voxcpm` 2.0.3 and a designed voice, first in `float16` and then in `bfloat16`, on one card. The numbers are in `result-float16.json` and `result-bfloat16.json`. To listen, compare `NN-float16.flac` with `NN-bfloat16.flac` for five numbers. The text and the seed of a pair are the same, but the voice can differ between two numbers, because each clip designs it again.

| | `float16` | `bfloat16` |
|---|---|---|
| Real-time factor (`rtf`) | not measured | not measured |
| Memory (`memory_gb`) | not measured | not measured |
| Samples that are not a number (`broken`) | not measured | not measured |
| Loudest sample (`peak`) | not measured | not measured |
| Five pairs, by ear | not done | not done |

**GPU hours for Task 8:** not measured. With 30% rejected clips, one hour of accepted clips takes the real-time factor divided by 0.7 in hours of one card (`gpu_hours`). The limit of 10 hours is reached at a real-time factor of 7. The probe has no reference clip, and the clips of Task 8 do; that can make them slower.
