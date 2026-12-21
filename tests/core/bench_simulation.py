#!/usr/bin/env python3
"""Measure simulation throughput alongside cache contention."""

import argparse
import csv
import gzip
import json
import os
import pathlib
import platform
import sys

from bench_contention import CASES, SMOKE_CASE, run_case


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("--worker", required=True)
    parser.add_argument("--output-dir", default="benchmark-results")
    parser.add_argument("--smoke", action="store_true")
    args = parser.parse_args()
    worker = pathlib.Path(args.worker).resolve()
    if not worker.is_file():
        parser.error(f"worker not found: {worker}")
    output = pathlib.Path(args.output_dir)
    output.mkdir(parents=True, exist_ok=True)
    cases = (SMOKE_CASE,) if args.smoke else CASES
    concurrency = (0, 1, 2) if args.smoke else (0, 1, 4)
    counts = (8,) if args.smoke else (8, 512, 8192)
    metadata = {
        "platform": platform.platform(),
        "machine": platform.machine(),
        "processor": platform.processor(),
        "logical_cpus": os.cpu_count(),
        "python": sys.version,
        "command": sys.argv,
        "worker": str(worker),
    }
    cpuinfo = pathlib.Path("/proc/cpuinfo")
    if cpuinfo.is_file():
        metadata["cpuinfo"] = cpuinfo.read_text(encoding="utf-8", errors="replace")
    (output / "simulation_environment.json").write_text(
        json.dumps(metadata, ensure_ascii=False, indent=2) + "\n", encoding="utf-8"
    )
    cache_rows = []
    simulation_rows = []
    with gzip.open(output / "simulation_cache_raw.csv.gz", "wt", encoding="utf-8", newline="") as handle:
        raw = csv.writer(handle, lineterminator="\n")
        raw.writerow(["case", "payload_bytes", "role", "worker", "seq", "latency_ns"])
        for base, count in zip(cases, counts):
            for simulators in concurrency:
                case = dict(base, name=f"{base['name']}-sim{simulators}",
                            simulators=simulators, sim_count=count)
                results = []
                rows, wall = run_case(worker, case, raw, results)
                for row in rows:
                    row.update(simulators=simulators, sim_elements=count)
                cache_rows.extend(rows)
                calls = sum(result[0] for result in results)
                rate = sum(result[0] * 1e9 / result[1] for result in results)
                simulation_rows.append({
                    "case": case["name"], "simulators": simulators,
                    "elements": count, "payload_bytes": 4 + 8 * count,
                    "calls": calls, "case_wall_seconds": wall,
                    "calls_per_second": rate,
                    "mib_per_second": rate * (4 + 8 * count) / (1024 * 1024),
                    "worker_elapsed_ns": ";".join(str(result[1]) for result in results),
                })
                print(f"{case['name']}: {rate:.1f} simulation calls/s", flush=True)
    for filename, rows in (("simulation_cache_summary.csv", cache_rows),
                           ("simulation_throughput.csv", simulation_rows)):
        with (output / filename).open("w", encoding="utf-8", newline="") as handle:
            writer = csv.DictWriter(handle, fieldnames=list(rows[0]), lineterminator="\n")
            writer.writeheader()
            writer.writerows(rows)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())