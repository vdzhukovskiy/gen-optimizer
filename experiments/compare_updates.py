"""Paired one-process sweeps on US county coverages, with a separate update sensitivity case."""
import argparse
import hashlib
import json
from pathlib import Path
import sqlite3
import statistics

from compare_vermont import run_report

HERE = Path(__file__).resolve().parent
STATES = {"VT": "50", "NH": "33", "MA": "25", "RI": "44"}


def geometries(path, key):
    # Both prepared inputs and outputs use the districts layer with a geom column.
    with sqlite3.connect(path.resolve().as_uri() + "?mode=ro", uri=True) as db:
        return dict(db.execute(f'SELECT "{key}", geom FROM districts'))


def signature(data):
    selected = data.get("selected", {})
    return (data["exit_code"], data["vertices_before"], data["features"],
            data["profile"], data["geos"], data["gdal"],
            tuple(selected.get(k) for k in ("tolerance_m", "vertices", "upper_m")),
            [(t["tolerance_m"], t.get("vertices"), t["accepted"]) for t in data["trials"]])


def compare(args, name, source, key, profile):
    folder = args.new_directory / name
    folder.mkdir()
    programs = {"publisher": args.publisher, "grid": args.grid}
    wall = {k: [] for k in programs}
    sizes = {k: [] for k in programs}
    reference = None
    for i in range(args.repeats):
        reports, layers = {}, {}
        order = list(programs)
        if i % 2:
            order.reverse()
        for tool in order:
            out = folder / f"{tool}-{i}"
            elapsed, data = run_report([programs[tool], source, "districts", key, profile, out], out)
            wall[tool].append(elapsed)
            reports[tool] = data
            if reference is None:
                reference = signature(data)
            if signature(data) != reference:
                raise RuntimeError(f"{out}: grid, decision or winner differs")
            path = out / "result.gpkg"
            if data["exit_code"] == 0:
                if not data["readback_verified"]:
                    raise RuntimeError(f"{out}: missing verification")
                layers[tool] = geometries(path, key)
                sizes[tool].append(path.stat().st_size)
            elif path.exists():
                raise RuntimeError(f"{out}: file on rejection")
        if layers and layers["grid"] != layers["publisher"]:
            raise RuntimeError(f"{folder}: different output geometry")
        pub = reports["publisher"]
        for a, b in zip(pub["trials"], reports["grid"]["trials"], strict=True):
            if a.get("deviation_status") == "skipped_ratio":
                if b["ratio"] <= pub["profile"]["max_ratio"] or a["upper_m"] is not None:
                    raise RuntimeError(f"{folder}: invalid skip")
            elif a.get("upper_m") != b.get("upper_m"):
                raise RuntimeError(f"{folder}: displacement mismatch")
    result = dict(name=name, input_sha256=hashlib.sha256(source.read_bytes()).hexdigest(),
                  input_bytes=source.stat().st_size, result_bytes=sizes,
                  wall_ms=wall, median_ms={k: statistics.median(v) for k, v in wall.items()},
                  skipped=sum(t.get("deviation_status") == "skipped_ratio" for t in pub["trials"]))
    for field in ("geos", "gdal", "profile", "features", "vertices_before", "exit_code", "selected"):
        result[field] = pub.get(field)
    print(name, result["vertices_before"], (result["selected"] or {}).get("vertices"),
          result["input_bytes"], sizes, result["skipped"], result["median_ms"], flush=True)
    return result


def aggregate(cases):
    totals = {tool: [sum(times) for times in zip(*(c["wall_ms"][tool] for c in cases), strict=True)]
              for tool in ("publisher", "grid")}
    return dict(published=sum(c["exit_code"] == 0 for c in cases), total=len(cases),
                skipped=sum(c["skipped"] for c in cases), total_ms=totals,
                median_total_ms={tool: statistics.median(times) for tool, times in totals.items()})


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("publisher", "grid", "inputs", "new_directory"):
        parser.add_argument(name, type=Path)
    parser.add_argument("--vermont", type=Path, help="Optional original 398-vertex demo")
    parser.add_argument("--repeats", type=int, default=4)
    args = parser.parse_args()
    if args.repeats < 1:
        parser.error("--repeats must be positive")
    args.new_directory.mkdir()
    cases, changed = [], {}
    for state, fips in STATES.items():
        previous = None
        for year in (2023, 2024):
            path = args.inputs / f"{fips}-{year}.gpkg"
            current = geometries(path, "GEOID")
            if previous is not None:
                if previous.keys() != current.keys() or previous == current:
                    raise RuntimeError(f"{state}: expected same IDs and changed geometry")
                changed[state] = sorted(k for k in current if current[k] != previous[k])
            previous = current
            cases.append(compare(args, f"{state}-{year}", path, "GEOID", HERE / "counties.json"))
    summary = dict(changed_geometry_blobs=changed, cases=cases, **aggregate(cases))
    print("Main series", summary["published"], "/", summary["total"], summary["median_total_ms"])
    summary["sensitivity"] = [
        compare(args, f"NH-strict-{year}", args.inputs / f"33-{year}.gpkg", "GEOID",
                HERE / "new_hampshire.json") for year in (2023, 2024)]
    if args.vermont:
        summary["demo"] = compare(args, "demo", args.vermont, "GEO_ID", HERE / "vermont.json")
    (args.new_directory / "comparison.json").write_text(json.dumps(summary, indent=2))


if __name__ == "__main__":
    main()
