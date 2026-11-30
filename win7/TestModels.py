"""Compare the compiled Win7 model labels against ONNX Runtime."""
import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile

import numpy as np

from GenerateModels import FEATURE_COUNT, generate, read_model


HERE = Path(__file__).resolve().parent
MODEL_DIR = HERE.parent / "StaticML"
CPP_DRIVER = r"""
#include <iostream>
#include "EmbeddedModels.h"

int main()
{
    EmbeddedModels::Features input;
    while (std::cin >> input[0]) {
        for (unsigned i = 1; i < input.size(); ++i)
            if (!(std::cin >> input[i])) return 1;

        std::cout << EmbeddedModels::RandomForest(input) << ' '
                  << EmbeddedModels::LogisticRegression(input) << ' '
                  << EmbeddedModels::Predict(input) << '\n';
    }
}
"""
ORT_DRIVER = """
import sys
from pathlib import Path
import numpy as np
import onnxruntime as ort

ort.disable_telemetry_events()
models = Path(sys.argv[1])
values = np.load('inputs.npy')
labels = []
for kind in ('rf', 'lr'):
    session = ort.InferenceSession(str(models / f'popup_{kind}.onnx'), providers=['CPUExecutionProvider'])
    labels.append(session.run(['output_label'], {'input': values})[0])
np.save('expected.npy', np.column_stack((*labels, labels[0] & labels[1])))
print(ort.__version__)
"""


def inputs():
    rng = np.random.default_rng(8617)
    samples = rng.integers(0, 2, size=(20000, FEATURE_COUNT)).astype(np.float32)
    samples[:, 17] = rng.integers(0, 257, len(samples))
    samples[:, 18] = rng.integers(0, 16, len(samples))
    samples[:, 22] = rng.random(len(samples)).astype(np.float32)

    manifest = json.loads((MODEL_DIR / "popup_models.json").read_text(encoding="utf-8"))
    rf, = read_model(MODEL_DIR, manifest, "rf", ["TreeEnsembleClassifier"])
    cases = [samples]
    branches = zip(rf["nodes_featureids"], rf["nodes_values"], rf["nodes_modes"], strict=True)
    for feature, threshold, mode in sorted(set(branches)):
        if mode == b"BRANCH_LEQ":
            edge = samples[rng.choice(len(samples), 3)].copy()
            threshold = np.float32(threshold)
            edge[:, feature] = (
                np.nextafter(threshold, np.float32(-np.inf)), threshold,
                np.nextafter(threshold, np.float32(np.inf)),
            )
            cases.append(edge)

    scaler, lr = read_model(MODEL_DIR, manifest, "lr", ["Scaler", "LinearClassifier"])
    offset = np.asarray(scaler["offset"], dtype=np.float64)
    scales = np.asarray(scaler["scale"], dtype=np.float64)
    coefficients = np.asarray(lr["coefficients"], dtype=np.float64).reshape(2, FEATURE_COUNT)
    margin = ((samples - offset) * scales) @ (coefficients[1] - coefficients[0])
    margin += lr["intercepts"][1] - lr["intercepts"][0]
    slope = (coefficients[1, 22] - coefficients[0, 22]) * scales[22]
    ties = samples[:, 22] - margin / slope
    valid = (ties > 0.001) & (ties < 0.999)
    assert valid.any(), "No logistic classification boundaries exercised"
    for delta in [-0.0001, 0.0001]:
        edge = samples[valid].copy()
        edge[:, 22] = ties[valid] + delta
        cases.append(edge)
    return np.vstack(cases)


def compiled_labels(values):
    with tempfile.TemporaryDirectory(prefix="popkiller-models-") as directory:
        work = Path(directory)
        (work / "EmbeddedModelsData.h").write_text(generate(MODEL_DIR), encoding="utf-8")
        (work / "predict.cpp").write_text(CPP_DRIVER, encoding="utf-8")
        if os.name == "nt":
            exe = work / "predict.exe"
            compile_args = ["cl", "/nologo", "/EHsc", "/std:c++17", "/O2", "/fp:precise",
                            "/I.", f"/I{HERE}", "predict.cpp", f"/Fe{exe}"]
        else:
            exe = work / "predict"
            compile_args = [os.environ.get("CXX", "c++"), "-std=c++17", "-O2", "-ffp-contract=off",
                            "-I", ".", "-I", str(HERE), "predict.cpp", "-o", str(exe)]
        subprocess.run(compile_args, cwd=work, check=True)
        data = "\n".join(" ".join(format(float(x), ".9g") for x in row) for row in values)
        run = subprocess.run([str(exe)], input=data, stdout=subprocess.PIPE, text=True, check=True)
    return np.fromstring(run.stdout, sep=" ", dtype=np.int64).reshape(-1, 3)


def main():
    values = inputs()
    # The runtime may create a telemetry session file in its working directory.
    with tempfile.TemporaryDirectory(prefix="popkiller-onnxruntime-") as directory:
        work = Path(directory)
        np.save(work / "inputs.npy", values)
        reference = subprocess.run([sys.executable, "-c", ORT_DRIVER, str(MODEL_DIR)],
                                   cwd=work, stdout=subprocess.PIPE, text=True, check=True)
        expected = np.load(work / "expected.npy")
    actual = compiled_labels(values)
    np.testing.assert_array_equal(actual, expected)
    print(f"ONNX Runtime {reference.stdout.strip()}: RF, LR and final vote agree for {len(values)} inputs")


if __name__ == "__main__":
    main()
