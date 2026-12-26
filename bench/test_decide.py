import json
import subprocess
import sys
from pathlib import Path

import pytest

from decide import decide

SCRIPT = Path(__file__).with_name("decide.py")


def row(backend, model, mode, threads=1, **fields):
    return {"backend": backend, "model": model, "threads": threads, "abi": "armeabi-v7a", "mode": mode, "ok": True,
            "error": None, **fields}


def signal_row(backend, model, mode, threads=1):
    """What run_t8.sh writes when wvbench is killed: no `runs`, no `error` and no numbers."""
    return {"backend": backend, "model": model, "threads": threads, "abi": "armeabi-v7a", "mode": mode, "ok": False,
            "signal": 7}


def matrix():
    """Rows in which both runtimes are stable and equally fast, and every size meets every target."""
    rows = []
    for backend in ("ort", "ncnn"):
        for model in ("wv_s", "wv_m", "wv_l"):
            rows.append(row(backend, model, "speed", rtf=0.10, rtf_first=0.10, rtf_last=0.10, first_audio_ms=100.0,
                            peak_rss_mb=50.0, runs=9))
            rows.append(row(backend, model, "cancel", cancel_p95_ms=10.0, peak_rss_mb=50.0, runs=50))
        rows.append(row(backend, "wv_m", "stress", rtf=0.10, rtf_first=0.10, rtf_last=0.10, peak_rss_mb=50.0, runs=500))
    return rows


def find(rows, backend, model, mode):
    return next(r for r in rows if (r["backend"], r["model"], r["mode"]) == (backend, model, mode))


def replace(rows, new):
    """Puts `new` in the place of the row for the same measurement."""
    old = find(rows, new["backend"], new["model"], new["mode"])
    return [new if r is old else r for r in rows]


def without(rows, *measurement):
    return [r for r in rows if r is not find(rows, *measurement)]


def test_crashing_runtime_is_eliminated():
    # ncnn would lose on speed, so only the crash can make it win.
    rows = replace(matrix(), signal_row("ort", "wv_m", "stress"))
    find(rows, "ncnn", "wv_m", "speed")["rtf"] = 0.20
    decision = decide(rows)
    assert decision.backend == "ncnn"
    assert any("ort" in reason and "signal 7" in reason for reason in decision.reasons)


def test_ncnn_wins_when_speeds_are_close():
    rows = matrix()
    find(rows, "ncnn", "wv_m", "speed")["rtf"] = 0.12  # exactly the limit of 1.20 times
    assert decide(rows).backend == "ncnn"


def test_ort_wins_when_ncnn_is_clearly_slower():
    rows = matrix()
    find(rows, "ncnn", "wv_m", "speed")["rtf"] = 0.20
    assert decide(rows).backend == "ort"


def test_largest_size_that_meets_targets():
    rows = matrix()
    find(rows, "ncnn", "wv_l", "speed")["peak_rss_mb"] = 130.0
    decision = decide(rows)
    assert decision.size == "m"
    assert any("wv_l" in reason and "130" in reason for reason in decision.reasons)


@pytest.mark.parametrize("mode, field, target", [
    ("speed", "rtf", 0.30),
    ("speed", "first_audio_ms", 200.0),
    ("speed", "peak_rss_mb", 100.0),
    ("cancel", "cancel_p95_ms", 30.0),
])
def test_every_target_counts_and_its_limit_is_allowed(mode, field, target):
    rows = matrix()
    large = find(rows, "ncnn", "wv_l", mode)
    large[field] = target
    assert decide(rows).size == "l"
    large[field] = target + 0.0001
    assert decide(rows).size == "m"


def test_owner_decides_when_nothing_fits():
    rows = matrix()
    for model in ("wv_s", "wv_m", "wv_l"):
        find(rows, "ncnn", model, "speed")["first_audio_ms"] = 329.7532
    decision = decide(rows)
    assert decision.backend == "ncnn"
    assert decision.size is None
    for model in ("wv_s", "wv_m", "wv_l"):
        assert any(model in reason and "329.7532" in reason and "200" in reason for reason in decision.reasons)
    assert any("project owner" in reason for reason in decision.reasons)


def test_thermal_warning():
    rows = matrix()
    find(rows, "ort", "wv_s", "speed")["rtf_last"] = 0.115  # exactly 1.15 times is allowed
    assert decide(rows).warnings == []
    find(rows, "ort", "wv_s", "speed")["rtf_last"] = 0.116
    warnings = decide(rows).warnings
    assert len(warnings) == 1
    assert "ort wv_s" in warnings[0]


def test_both_crash():
    rows = replace(matrix(), signal_row("ort", "wv_m", "stress"))
    rows = replace(rows, signal_row("ncnn", "wv_m", "stress"))
    decision = decide(rows)
    assert decision.backend is None
    assert decision.size is None
    assert decision.reasons


def test_stress_that_stopped_early_is_eliminated():
    rows = matrix()
    find(rows, "ncnn", "wv_m", "stress")["runs"] = 499
    assert decide(rows).backend == "ort"


def test_stress_that_failed_is_eliminated():
    rows = matrix()
    find(rows, "ncnn", "wv_m", "stress").update(ok=False, error="invalid_output")
    decision = decide(rows)
    assert decision.backend == "ort"
    assert any("invalid_output" in reason for reason in decision.reasons)


def test_missing_stress_is_not_a_pass():
    decision = decide(without(matrix(), "ncnn", "wv_m", "stress"))
    assert decision.backend == "ort"
    assert any("ncnn" in reason and "not measured" in reason for reason in decision.reasons)


@pytest.mark.parametrize("mode", ["speed", "cancel"])
def test_size_that_crashed_does_not_fit(mode):
    decision = decide(replace(matrix(), signal_row("ncnn", "wv_l", mode)))
    assert decision.size == "m"
    assert any("wv_l" in reason and "signal 7" in reason for reason in decision.reasons)


@pytest.mark.parametrize("mode", ["speed", "cancel"])
def test_size_that_was_not_measured_does_not_fit(mode):
    decision = decide(without(matrix(), "ncnn", "wv_l", mode))
    assert decision.size == "m"
    assert any("wv_l" in reason and "not measured" in reason for reason in decision.reasons)


@pytest.mark.parametrize("backend", ["ort", "ncnn"])
def test_stable_runtimes_without_a_speed_cannot_be_compared(backend):
    decision = decide(replace(matrix(), signal_row(backend, "wv_m", "speed")))
    assert decision.backend is None
    assert decision.size is None
    assert any(backend in reason and "signal 7" in reason for reason in decision.reasons)


def test_four_threads_do_not_count():
    rows = matrix()
    find(rows, "ncnn", "wv_l", "speed")["rtf"] = 0.50
    fast = row("ncnn", "wv_l", "speed", threads=4, rtf=0.10, rtf_first=0.10, rtf_last=0.10, first_audio_ms=100.0,
               peak_rss_mb=50.0, runs=9)
    assert decide([fast, *rows]).size == "m"


def test_two_abis_are_rejected():
    rows = matrix()
    with pytest.raises(ValueError, match="arm64-v8a"):
        decide(rows + [{**r, "abi": "arm64-v8a"} for r in rows])


def test_command_line(tmp_path):
    rows = replace(matrix(), signal_row("ort", "wv_m", "stress"))
    raw = tmp_path / "raw.jsonl"
    raw.write_text("".join(json.dumps(r) + "\n" for r in rows) + "\n")
    result = subprocess.run([sys.executable, SCRIPT, raw], capture_output=True, text=True)
    assert result.returncode == 0, result.stderr
    lines = result.stdout.splitlines()
    assert lines[:2] == ["backend: ncnn", "size: l"]
    assert "warnings: none" in lines


def test_command_line_without_a_decision(tmp_path):
    raw = tmp_path / "raw.jsonl"
    raw.write_text("")
    result = subprocess.run([sys.executable, SCRIPT, raw], capture_output=True, text=True)
    assert result.returncode == 0, result.stderr
    assert result.stdout.splitlines()[:2] == ["backend: none", "size: none"]
