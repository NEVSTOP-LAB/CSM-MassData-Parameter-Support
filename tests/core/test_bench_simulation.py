#!/usr/bin/env python3
"""Exercise the simulation benchmark and validate its reports."""

import argparse
import csv
import gzip
import json
import os
import pathlib
import subprocess
import sys
import tempfile
from unittest import mock

import bench_contention


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("--worker", required=True)
    args = parser.parse_args()
    script = pathlib.Path(__file__).with_name("bench_simulation.py")
    target = pathlib.Path("target.arg")
    with mock.patch.object(bench_contention.os, "name", "nt"), \
         mock.patch.object(pathlib.Path, "read_text", side_effect=[PermissionError(), "ready"]) as read, \
         mock.patch.object(bench_contention.time, "sleep"):
        assert bench_contention.read_target_argument(target) == "ready"
        assert read.call_count == 2
    with tempfile.TemporaryDirectory(prefix="csm-simulation-test-") as temp:
        output = pathlib.Path(temp)
        subprocess.run([sys.executable, str(script), "--worker", args.worker,
                        "--output-dir", str(output), "--smoke"],
                       check=True, encoding="utf-8")
        with (output / "simulation_throughput.csv").open(encoding="utf-8", newline="") as handle:
            throughput = list(csv.DictReader(handle))
        with (output / "simulation_cache_summary.csv").open(encoding="utf-8", newline="") as handle:
            cache = list(csv.DictReader(handle))
        with gzip.open(output / "simulation_cache_raw.csv.gz", "rt", encoding="utf-8", newline="") as handle:
            raw = list(csv.DictReader(handle))
        with (output / "simulation_scheduler.csv").open(encoding="utf-8", newline="") as handle:
            scheduling = list(csv.DictReader(handle))
        metadata = json.loads((output / "simulation_environment.json").read_text(encoding="utf-8"))
        assert [int(row["simulators"]) for row in throughput] == [0, 1, 2]
        assert int(throughput[0]["calls"]) == 0
        assert all(int(row["calls"]) > 0 and float(row["calls_per_second"]) > 0
                   for row in throughput[1:])
        assert len(cache) == 6 and len(raw) == 3 * 4 * 200
        assert all(int(row["total_calls"]) == 400 and int(row["errors"]) == 0 for row in cache)
        assert {row["role"] for row in cache} == {"read", "write"}
        assert metadata["platform"] and metadata["logical_cpus"] and metadata["command"]
        if sys.platform == "linux" and pathlib.Path("/proc/self/schedstat").is_file():
            assert len(scheduling) == 12
            assert all(int(row["running_ns"]) > 0 for row in scheduling)
        subprocess.run([sys.executable, str(script), "--worker", args.worker,
                        "--output-dir", str(output), "--smoke", "--repeat", "2"],
                       check=True, encoding="utf-8")
        with (output / "simulation_throughput.csv").open(encoding="utf-8", newline="") as handle:
            repeated = list(csv.DictReader(handle))
        assert [(int(row["repetition"]), int(row["simulators"])) for row in repeated] == [
            (1, 0), (1, 1), (1, 2), (2, 2), (2, 1), (2, 0)
        ]
        if sys.platform == "linux" and hasattr(os, "sched_getaffinity"):
            priority = max(10, os.getpriority(os.PRIO_PROCESS, 0))
            subprocess.run([sys.executable, str(script), "--worker", args.worker,
                            "--output-dir", str(output), "--smoke", "--cpu-count", "1",
                            "--simulation-nice", str(priority)],
                           check=True, encoding="utf-8")
            metadata = json.loads((output / "simulation_environment.json").read_text(encoding="utf-8"))
            assert len(metadata["selected_cpus"]) == 1
            assert metadata["simulation_nice"] == priority
    return 0


if __name__ == "__main__":
    raise SystemExit(main())