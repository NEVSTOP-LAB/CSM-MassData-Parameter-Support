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
    parser.add_argument("--repeat", type=int, default=1)
    parser.add_argument("--cpu-count", type=int)
    parser.add_argument("--simulation-nice", type=int)
    parser.add_argument("--size", type=int, choices=(64, 4096, 65536))
    args = parser.parse_args()
    if args.repeat < 1:
        parser.error("--repeat must be positive")
    if args.simulation_nice is not None:
        if not hasattr(os, "setpriority") or not hasattr(os, "PRIO_PROCESS"):
            parser.error("--simulation-nice requires POSIX process priorities")
        if args.simulation_nice < 0 or args.simulation_nice > 19:
            parser.error("--simulation-nice must be between 0 and 19")
    available_cpus = None
    if hasattr(os, "sched_getaffinity"):
        available_cpus = sorted(os.sched_getaffinity(0))
    if args.cpu_count is not None:
        if available_cpus is None:
            parser.error("--cpu-count requires Linux CPU affinity support")
        if args.cpu_count < 1 or args.cpu_count > len(available_cpus):
            parser.error(f"--cpu-count must be between 1 and {len(available_cpus)}")
        os.sched_setaffinity(0, available_cpus[:args.cpu_count])
    worker = pathlib.Path(args.worker).resolve()
    if not worker.is_file():
        parser.error(f"worker not found: {worker}")
    output = pathlib.Path(args.output_dir)
    output.mkdir(parents=True, exist_ok=True)
    cases = (SMOKE_CASE,) if args.smoke else CASES
    concurrency = (0, 1, 2) if args.smoke else (0, 1, 4)
    counts = (8,) if args.smoke else (8, 512, 8192)
    configurations = [(base, count) for base, count in zip(cases, counts)
                      if args.size is None or base["size"] == args.size]
    if not configurations:
        parser.error("--size does not match the selected cases")
    metadata = {
        "platform": platform.platform(),
        "machine": platform.machine(),
        "processor": platform.processor(),
        "logical_cpus": os.cpu_count(),
        "available_cpus": available_cpus,
        "selected_cpus": sorted(os.sched_getaffinity(0)) if available_cpus is not None else None,
        "simulation_nice": args.simulation_nice,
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
    scheduling_rows = []
    with gzip.open(output / "simulation_cache_raw.csv.gz", "wt", encoding="utf-8", newline="") as handle:
        raw = csv.writer(handle, lineterminator="\n")
        raw.writerow(["case", "payload_bytes", "role", "worker", "seq", "latency_ns"])
        for repetition in range(args.repeat):
            groups = [(base, count, simulators) for base, count in configurations
                      for simulators in concurrency]
            if repetition % 2:
                groups.reverse()
            for base, count, simulators in groups:
                case = dict(base, name=f"{base['name']}-sim{simulators}",
                            simulators=simulators, sim_count=count,
                            simulation_nice=args.simulation_nice)
                if args.repeat > 1:
                    case["name"] += f"-run{repetition + 1}"
                results = []
                rows, wall = run_case(worker, case, raw, results, scheduling_rows)
                for row in rows:
                    row.update(simulators=simulators, sim_elements=count, repetition=repetition + 1)
                cache_rows.extend(rows)
                calls = sum(result[0] for result in results)
                rate = sum(result[0] * 1e9 / result[1] for result in results)
                simulation_rows.append({
                    "case": case["name"], "repetition": repetition + 1, "simulators": simulators,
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
    with (output / "simulation_scheduler.csv").open("w", encoding="utf-8", newline="") as handle:
        writer = csv.writer(handle, lineterminator="\n")
        writer.writerow(["case", "role", "worker", "running_ns", "runnable_wait_ns",
                         "timeslices", "voluntary_switches", "involuntary_switches"])
        writer.writerows(scheduling_rows)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())