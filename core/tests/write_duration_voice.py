"""Writes a voice folder with three tiny models, for the tests of the durations in test_wren_voice.cpp.

Usage: python core/tests/write_duration_voice.py --out DIR

Install the training tools first: pip install ./frontend/python -e ./training

A trained model can predict any number for a phone, but none does it on demand. Here the duration of a phone is
DURATIONS[id % 8], and every frame of it holds id + 1, so a test sees how many frames each phone got.
"""
import argparse
import sys
from pathlib import Path

import numpy as np
import onnx
from onnx import TensorProto, helper, numpy_helper

from wrenvox_train.symbols import SYMBOLS

# The test has the same list.
DURATIONS = [0, -1, float("nan"), float("inf"), 10000, 8, 2, 100]

N_FFT = 1024


def save(path: Path, nodes: list, inputs: list, outputs: list, constants: dict[str, np.ndarray]) -> None:
    graph = helper.make_graph(nodes, path.stem, inputs, outputs,
                              [numpy_helper.from_array(value, name) for name, value in constants.items()])
    model = helper.make_model(graph, opset_imports=[helper.make_opsetid("", 18)], ir_version=10)
    onnx.checker.check_model(model)
    onnx.save(model, path)


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--out", type=Path, required=True, metavar="DIR", help="the voice folder")
    out = parser.parse_args(argv).out
    out.mkdir(parents=True, exist_ok=True)

    def tensor(name: str, *shape, kind=TensorProto.FLOAT):
        return helper.make_tensor_value_info(name, kind, shape)

    durations = np.array([DURATIONS[i % len(DURATIONS)] for i in range(len(SYMBOLS))], np.float32)
    save(out / "encoder.onnx", [
        helper.make_node("Unsqueeze", ["ids", "axis"], ["row"]),
        helper.make_node("Cast", ["row"], ["number"], to=TensorProto.FLOAT),
        helper.make_node("Add", ["number", "one"], ["hidden"]),
        helper.make_node("Gather", ["table", "row"], ["durations"]),
    ], [tensor("ids", 1, "T", kind=TensorProto.INT64)], [tensor("hidden", 1, 1, "T"), tensor("durations", 1, 1, "T")],
         {"axis": np.array([1]), "one": np.array(1, np.float32), "table": durations})
    save(out / "frames.onnx", [helper.make_node("Identity", ["stretched"], ["frames"])],
         [tensor("stretched", 1, 1, "F")], [tensor("frames", 1, 1, "F")], {})
    save(out / "decoder.onnx", [helper.make_node("Tile", ["frames", "repeats"], ["spectrum"])],
         [tensor("frames", 1, 1, "F")], [tensor("spectrum", 1, N_FFT + 2, "F")],
         {"repeats": np.array([1, N_FFT + 2, 1])})

    rows = ["type\twren1", "sample_rate\t24000", "hop\t256", f"n_fft\t{N_FFT}", "overlap\t0", "chunks\t24 48",
            "trained_steps\t0", *(f"id\t{symbol}\t{i}" for i, symbol in enumerate(SYMBOLS))]
    (out / "voice.tsv").write_text("".join(f"{row}\n" for row in rows), encoding="utf-8")
    return 0


if __name__ == "__main__":
    sys.exit(main())
