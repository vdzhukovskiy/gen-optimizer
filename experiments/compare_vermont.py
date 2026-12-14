"""Compare complete CLI workflows on the Vermont demo. Uses only Python's standard library."""

import argparse
import hashlib
import json
import os
from pathlib import Path
import statistics
import subprocess
import time

PROFILE = Path(__file__).with_name("vermont.json").resolve()
QGIS = ["qgis_process", "--skip-loading-plugins", "--no-python", "run"]


def timed(command, expected=(0,)):
    start = time.perf_counter()
    result = subprocess.run(command, capture_output=True, text=True)
    elapsed = (time.perf_counter() - start) * 1000
    if result.returncode not in expected:
        raise RuntimeError(f"{command}\n{result.stdout}\n{result.stderr}")
    return elapsed, result.stdout, result.returncode


def run_report(command, folder):
    elapsed, _, code = timed(command, (0, 2, 3))
    data = json.loads((folder / "report.json").read_text())
    kind = data.get("failure_kind")
    if (data.get("exit_code") != code or data.get("calculation_errors", 0) or
            (code == 0 and kind is not None) or
            (code != 0 and kind != "candidate_rejected")):
        raise RuntimeError(f"{folder}: {kind}, exit {code}: {data.get('message')}")
    return elapsed, data


def qgis_trial(base, folder, tolerance):
    output = folder / "candidate.gpkg"
    folder.mkdir()
    duration, _, _ = timed(QGIS + [
        "native:coveragesimplify", "--", f"INPUT={base[1]}|layername=districts",
        f"TOLERANCE={tolerance}", "PRESERVE_BOUNDARY=1", f"OUTPUT={output}",
    ])
    report = folder / "verification"
    check, data = run_report(base + [report, "--check", output, "candidate"], report)
    accepted = data["exit_code"] == 0
    evaluation = data["evaluation"] if accepted else data.get("evaluation", {})
    return dict(evaluation, accepted=accepted, failure_kind=data.get("failure_kind"),
                message=data["message"],
                tolerance_m=tolerance, qgis_ms=duration, check_ms=check)


def qgis_series(base, folder, tolerances):
    folder.mkdir()
    trials = [qgis_trial(base, folder / str(i), t) for i, t in enumerate(tolerances)]
    best = min((t for t in trials if t["accepted"]),
               key=lambda t: (t["upper_m"], t["vertices"]), default=None)
    return dict(runs=len(trials), selected=best, trials=trials,
                wall_ms=sum(t["qgis_ms"] + t["check_ms"] for t in trials))


def compare(base, folder, grid):
    folder.mkdir()
    fixed = qgis_series(base, folder / "fixed", [2000])
    sweep = qgis_series(base, folder / "grid", grid)
    output = folder / "publication"
    elapsed, publication = run_report(base + [output], output)
    publication["wall_ms"] = elapsed
    # Extra cross-check outside the timed interval: QGIS must open the published file.
    if publication["exit_code"] == 0:
        _, text, _ = timed(QGIS + [
            "native:coveragevalidate", "--",
            f"INPUT={output / 'result.gpkg'}|layername=districts", "GAP_WIDTH=0",
        ])
        (folder / "qgis-validation.txt").write_text(text)
        if not any("IS_VALID" in line and line.split()[-1].lower() in ("true", "1")
                   for line in text.splitlines()):
            raise RuntimeError(text)
    return dict(fixed=fixed, grid=sweep, publication=publication)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("publisher", type=Path)
    parser.add_argument("input", type=Path)
    parser.add_argument("new_directory", type=Path)
    parser.add_argument("--repeats", type=int, default=3)
    args = parser.parse_args()
    if args.repeats < 1:
        parser.error("--repeats must be positive")
    os.environ.setdefault("QT_QPA_PLATFORM", "offscreen")
    profile = json.loads(PROFILE.read_text())
    count = profile["budget"]
    grid = [profile["max_tolerance_m"] * (i / count) for i in range(1, count + 1)]
    base = [args.publisher.resolve(), args.input.resolve(), "districts", "GEO_ID", PROFILE]
    root = args.new_directory.resolve()
    root.mkdir()
    versions = timed(["qgis_process", "--version"])[1]
    results = [compare(base, root / str(i), grid) for i in range(args.repeats)]
    medians = {k: statistics.median(r[k]["wall_ms"] for r in results) for k in results[0]}
    summary = dict(qgis=versions, profile=profile, repeats=results, median_ms=medians,
                   input_sha256=hashlib.sha256(args.input.read_bytes()).hexdigest())
    (root / "comparison.json").write_text(json.dumps(summary, indent=2))
    print("Median elapsed ms", medians)


if __name__ == "__main__":
    main()
