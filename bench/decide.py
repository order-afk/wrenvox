"""Chooses the runtime and the model size from the raw T8 measurements, by the rule in Task 7 of the Phase 0 plan.

Usage: python bench/decide.py docs/measurements/t8-raw.jsonl

"none" is a result too: then the numbers do not settle the question and the project owner decides.
"""

import argparse
import json
from dataclasses import dataclass
from pathlib import Path

BACKENDS = ("ort", "ncnn")
SIZES = ("l", "m", "s")  # largest first
STRESS_ROUNDS = 500
NCNN_MAX_SLOWDOWN = 1.20
THERMAL_LIMIT = 1.15

# The targets for the T8 in the plan's Global Constraints, all with one thread.
# Mode, field, highest allowed value, text.
TARGETS = (
    ("speed", "rtf", 0.30, "real-time factor {} > {}"),
    ("speed", "first_audio_ms", 200, "first audio {} ms > {} ms"),
    ("speed", "peak_rss_mb", 100, "peak memory {} MB > {} MB"),
    ("cancel", "cancel_p95_ms", 30, "cancel p95 {} ms > {} ms"),
)


@dataclass
class Decision:
    backend: str | None
    size: str | None
    reasons: list[str]
    warnings: list[str]


def failure(row: dict | None) -> str | None:
    """Why a row has no numbers, or None if it has. The row of a killed wvbench has neither `error` nor `runs`."""
    if row is None:
        return "not measured"
    if row.get("ok") is True:
        return None
    if "signal" in row:
        return f"killed by signal {row['signal']}"
    return f"failed: {row.get('error') or 'unknown error'}"


def stress_problem(row: dict | None) -> str | None:
    problem = failure(row)
    if problem is None and row.get("runs") != STRESS_ROUNDS:
        problem = f"{row.get('runs')} rounds instead of {STRESS_ROUNDS}"
    return problem


def missed_targets(speed: dict | None, cancel: dict | None) -> list[str]:
    rows = {"speed": speed, "cancel": cancel}
    missed = [f"{mode} {problem}" for mode, row in rows.items() if (problem := failure(row))]
    for mode, field, limit, text in TARGETS:
        if failure(rows[mode]):
            continue
        value = rows[mode].get(field)
        if value is None:
            missed.append(f"{field} not measured")
        elif value > limit:
            missed.append(text.format(value, limit))
    return missed


def thermal_warnings(rows: list[dict]) -> list[str]:
    warnings = []
    for row in rows:
        first, last = row.get("rtf_first"), row.get("rtf_last")
        if first and last and last / first > THERMAL_LIMIT:
            warnings.append(f"{row['backend']} {row['model']}, {row['mode']}, {row['threads']} thread(s): the last "
                            f"repeat took {last / first:.2f} times as long as the first, the tablet may have been hot")
    return warnings


def choose_backend(single: dict[tuple, dict], reasons: list[str]) -> str | None:
    stable = []
    for backend in BACKENDS:
        problem = stress_problem(single.get((backend, "wv_m", "stress")))
        if problem:
            reasons.append(f"{backend} is eliminated: stress {problem}")
        else:
            reasons.append(f"{backend} completed {STRESS_ROUNDS} stress rounds")
            stable.append(backend)
    if not stable:
        reasons.append("no runtime is left: the project owner decides")
        return None
    if len(stable) == 1:
        return stable[0]

    speeds = {backend: single.get((backend, "wv_m", "speed")) for backend in BACKENDS}
    problems = [f"{backend} wv_m speed {problem}" for backend, row in speeds.items() if (problem := failure(row))]
    if problems:
        reasons.append(f"the runtimes cannot be compared ({', '.join(problems)}): the project owner decides")
        return None
    ort, ncnn = speeds["ort"]["rtf"], speeds["ncnn"]["rtf"]
    close = ncnn <= NCNN_MAX_SLOWDOWN * ort
    reasons.append(f"wv_m real-time factor: ncnn {ncnn}, ort {ort}. ncnn takes {ncnn / ort:.2f} times as long, "
                   f"{'within' if close else 'over'} the limit of {NCNN_MAX_SLOWDOWN:.2f}")
    return "ncnn" if close else "ort"


def choose_size(single: dict[tuple, dict], backend: str, reasons: list[str]) -> str | None:
    for size in SIZES:
        model = f"wv_{size}"
        missed = missed_targets(single.get((backend, model, "speed")), single.get((backend, model, "cancel")))
        if not missed:
            reasons.append(f"{model} on {backend} meets all four targets")
            return size
        reasons.append(f"{model} on {backend} misses: {'; '.join(missed)}")
    reasons.append(f"no size meets all four targets on {backend}: the project owner decides")
    return None


def decide(rows: list[dict]) -> Decision:
    abis = sorted({row["abi"] for row in rows})
    if len(abis) > 1:
        raise ValueError(f"the rows are from more than one ABI, decide on one at a time: {', '.join(abis)}")
    single = {(row["backend"], row["model"], row["mode"]): row for row in rows if row["threads"] == 1}
    reasons: list[str] = []
    backend = choose_backend(single, reasons)
    size = choose_size(single, backend, reasons) if backend else None
    return Decision(backend, size, reasons, thermal_warnings(rows))


def main() -> None:
    parser = argparse.ArgumentParser(description="Chooses the runtime and the model size from the T8 measurements.")
    parser.add_argument("raw", type=Path, help="the JSON lines written by bench/scripts/run_t8.sh")
    lines = parser.parse_args().raw.read_text(encoding="utf-8").splitlines()
    decision = decide([json.loads(line) for line in lines if line.strip()])

    print(f"backend: {decision.backend or 'none'}")
    print(f"size: {decision.size or 'none'}")
    for title, entries in (("reasons", decision.reasons), ("warnings", decision.warnings)):
        print(f"{title}:" if entries else f"{title}: none")
        for entry in entries:
            print(f"- {entry}")


if __name__ == "__main__":
    main()
