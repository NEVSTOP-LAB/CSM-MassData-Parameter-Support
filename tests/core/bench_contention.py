#!/usr/bin/env python3
"""Measure cross-process contention and tail latency on one shared arena."""

import argparse
import csv
import gzip
import math
import os
import pathlib
import re
import subprocess
import sys
import tempfile
import time

CASES = (
    {
        "name": "64B",
        "size": 64,
        "capacity": 8 * 1024 * 1024,
        "writers": 4,
        "readers": 4,
        "write_calls": 10000,
        "read_calls": 10000,
        "warmup": 64,
    },
    {
        "name": "4KiB",
        "size": 4096,
        "capacity": 64 * 1024 * 1024,
        "writers": 4,
        "readers": 4,
        "write_calls": 3000,
        "read_calls": 3000,
        "warmup": 16,
    },
    {
        "name": "64KiB",
        "size": 65536,
        "capacity": 256 * 1024 * 1024,
        "writers": 4,
        "readers": 4,
        "write_calls": 1000,
        "read_calls": 1000,
        "warmup": 8,
    },
)

SMOKE_CASE = {
    "name": "64B-smoke",
    "size": 64,
    "capacity": 1024 * 1024,
    "writers": 2,
    "readers": 2,
    "write_calls": 200,
    "read_calls": 200,
    "warmup": 8,
}

ARG_PATTERN = re.compile(r"^<MassData>Start:(\d+);Size:(\d+)")


def wait_for_file(path: pathlib.Path, timeout: float, proc=None, label: str = "process") -> None:
    deadline = time.monotonic() + timeout
    while not path.exists():
        if proc is not None and proc.poll() is not None:
            _, err = proc.communicate()
            raise RuntimeError(
                f"{label} exited early with code {proc.returncode}: {err.strip()}"
            )
        if time.monotonic() >= deadline:
            raise TimeoutError(f"timed out waiting for {path.name}")
        time.sleep(0.01)


def parse_argument(text: str) -> tuple[int, int]:
    match = ARG_PATTERN.match(text.strip())
    if match is None:
        raise RuntimeError(f"unexpected MassData argument: {text!r}")
    return int(match.group(1)), int(match.group(2))


def read_target_argument(path: pathlib.Path) -> str:
    deadline = time.monotonic() + 2.0
    while True:
        try:
            return path.read_text(encoding="utf-8")
        except PermissionError:
            if os.name != "nt" or time.monotonic() >= deadline:
                raise
            time.sleep(0.01)


def percentile(sorted_values: list[int], fraction: float) -> int:
    if not sorted_values:
        return 0
    index = max(0, min(len(sorted_values) - 1, math.ceil(fraction * len(sorted_values)) - 1))
    return sorted_values[index]


def us(value: int) -> float:
    return round(value / 1000.0, 3)


def summarize(case: dict, role: str, values: list[int], calls_per_worker: int,
              wall_seconds: float) -> dict:
    ordered = sorted(values)
    total = len(ordered)
    mean = sum(ordered) / total if total else 0
    return {
        "case": case["name"],
        "payload_bytes": case["size"],
        "writers": case["writers"],
        "readers": case["readers"],
        "role": role,
        "workers": case["writers"] if role == "write" else case["readers"],
        "calls_per_worker": calls_per_worker,
        "total_calls": total,
        "errors": 0,
        "case_wall_seconds": round(wall_seconds, 3),
        "mean_us": us(mean),
        "p50_us": us(percentile(ordered, 0.50)),
        "p90_us": us(percentile(ordered, 0.90)),
        "p95_us": us(percentile(ordered, 0.95)),
        "p99_us": us(percentile(ordered, 0.99)),
        "p999_us": us(percentile(ordered, 0.999)),
        "max_us": us(ordered[-1] if ordered else 0),
    }


def run_case(worker: pathlib.Path, case: dict, raw_writer: csv.writer,
             simulation_results: list | None = None,
             scheduling_results: list | None = None) -> tuple[list[dict], float]:
    workers = []
    simulators = []
    init_proc = None
    with tempfile.TemporaryDirectory(prefix=f"csm-contention-{case['name']}-") as tmp_name:
        workdir = pathlib.Path(tmp_name)
        runtime = workdir / "runtime"
        runtime.mkdir(mode=0o700)
        raw_dir = workdir / "raw"
        raw_dir.mkdir()
        env = os.environ.copy()
        env["CSM_MASSDATA_ARENA"] = f"mpbench-{os.getpid()}-{case['name']}"
        env["CSM_MASSDATA_RUNTIME_DIR"] = str(runtime.resolve())
        env["PYTHONIOENCODING"] = "utf-8"
        try:
            init_proc = subprocess.Popen(
                [str(worker), "init", str(workdir), str(case["capacity"]), str(case["size"])],
                env=env, stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True, encoding="utf-8"
            )
            wait_for_file(workdir / "target.arg", 30.0, init_proc, "init worker")
            target_start, target_size = parse_argument(
                read_target_argument(workdir / "target.arg")
            )
            if target_size != case["size"]:
                raise RuntimeError(
                    f"target size {target_size} != expected {case['size']}"
                )
            write_budget = (
                case["writers"] * (case["warmup"] + case["write_calls"]) * case["size"]
            )
            if target_start + target_size + write_budget > case["capacity"]:
                raise RuntimeError(
                    "capacity too small: "
                    f"start={target_start}, size={target_size}, budget={write_budget}, "
                    f"capacity={case['capacity']}"
                )

            for index in range(case["writers"]):
                outfile = raw_dir / f"write_{index}.csv"
                proc = subprocess.Popen(
                    [
                        str(worker), "writer", str(workdir), str(case["size"]),
                        str(case["write_calls"]), str(case["warmup"]), str(outfile)
                    ],
                    env=env, stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True, encoding="utf-8"
                )
                workers.append(("write", index, outfile, proc))
            for index in range(case["readers"]):
                outfile = raw_dir / f"read_{index}.csv"
                proc = subprocess.Popen(
                    [
                        str(worker), "reader", str(workdir), str(case["size"]),
                        str(case["read_calls"]), str(case["warmup"]), str(outfile)
                    ],
                    env=env, stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True, encoding="utf-8"
                )
                workers.append(("read", index, outfile, proc))

            for index in range(case.get("simulators", 0)):
                outfile = raw_dir / f"simulation_{index}.csv"
                proc = subprocess.Popen(
                    [str(worker), "simulator", str(workdir), str(case["sim_count"]), str(outfile)],
                    env=env, stdout=subprocess.PIPE, stderr=subprocess.PIPE,
                    text=True, encoding="utf-8"
                )
                simulators.append((outfile, proc))
                if case.get("simulation_nice") is not None:
                    os.setpriority(os.PRIO_PROCESS, proc.pid, case["simulation_nice"])
                    if os.getpriority(os.PRIO_PROCESS, proc.pid) != case["simulation_nice"]:
                        raise RuntimeError(f"simulator {index} priority was not applied")

            for role, index, _, proc in workers:
                wait_for_file(
                    workdir / f"ready.{proc.pid}", 30.0, proc,
                    f"{role} worker {index}"
                )
            for index, (_, proc) in enumerate(simulators):
                wait_for_file(workdir / f"ready.{proc.pid}", 30.0, proc,
                              f"simulator {index}")
            if simulators:
                (workdir / "simulation.go").write_text("go", encoding="ascii")
                for index, (_, proc) in enumerate(simulators):
                    wait_for_file(workdir / f"started.{proc.pid}", 30.0, proc,
                                  f"simulator {index}")

            wall_start = time.monotonic()
            (workdir / "go").write_text("go", encoding="ascii")
            deadline = time.monotonic() + 180.0
            for role, index, _, proc in workers:
                remaining = max(0.1, deadline - time.monotonic())
                try:
                    _, err = proc.communicate(timeout=remaining)
                except subprocess.TimeoutExpired as exc:
                    raise RuntimeError(f"{role} worker {index} timed out") from exc
                if proc.returncode != 0:
                    raise RuntimeError(
                        f"{role} worker {index} failed with code {proc.returncode}: "
                        f"{err.strip()}"
                    )
            wall_seconds = time.monotonic() - wall_start
            (workdir / "simulation.stop").write_text("stop", encoding="ascii")
            for index, (outfile, proc) in enumerate(simulators):
                try:
                    _, err = proc.communicate(timeout=30)
                except subprocess.TimeoutExpired as exc:
                    raise RuntimeError(f"simulator {index} timed out") from exc
                if proc.returncode != 0:
                    raise RuntimeError(f"simulator {index} failed: {err.strip()}")
                calls, elapsed_ns = map(int, outfile.read_text(encoding="ascii").strip().split(","))
                if calls <= 0 or elapsed_ns <= 0:
                    raise RuntimeError(f"invalid simulator {index} result")
                if simulation_results is not None:
                    simulation_results.append((calls, elapsed_ns))
            (workdir / "stop").write_text("stop", encoding="ascii")
            try:
                _, init_err = init_proc.communicate(timeout=10)
            except subprocess.TimeoutExpired as exc:
                raise RuntimeError("init worker did not stop") from exc
            if init_proc.returncode != 0:
                raise RuntimeError(
                    f"init worker failed with code {init_proc.returncode}: {init_err.strip()}"
                )
            init_proc = None

            latencies = {"write": [], "read": []}
            for role, index, outfile, _ in workers:
                sched_file = pathlib.Path(str(outfile) + ".sched")
                if scheduling_results is not None and sched_file.is_file():
                    values = list(map(int, sched_file.read_text(encoding="ascii").strip().split(",")))
                    if len(values) != 5 or any(value < 0 for value in values):
                        raise RuntimeError(f"invalid scheduler statistics in {sched_file.name}")
                    scheduling_results.append([case["name"], role, index, *values])
                values = []
                with outfile.open("r", encoding="ascii") as handle:
                    for seq, line in enumerate(handle):
                        text = line.strip()
                        if not text:
                            continue
                        value = int(text)
                        if value < 0:
                            raise RuntimeError(f"negative latency in {outfile.name}")
                        values.append(value)
                        raw_writer.writerow(
                            [case["name"], case["size"], role, index, seq, value]
                        )
                expected_count = (
                    case["write_calls"] if role == "write" else case["read_calls"]
                )
                if len(values) != expected_count:
                    raise RuntimeError(
                        f"{role} worker {index} produced {len(values)} samples, "
                        f"expected {expected_count}"
                    )
                latencies[role].extend(values)

            summary = [
                summarize(
                    case, "write", latencies["write"], case["write_calls"], wall_seconds
                ),
                summarize(
                    case, "read", latencies["read"], case["read_calls"], wall_seconds
                ),
            ]
            return summary, wall_seconds
        finally:
            for _, proc in simulators:
                if proc.poll() is None:
                    proc.kill()
                    proc.wait(timeout=5)
            for _, _, _, proc in workers:
                if proc.poll() is None:
                    proc.kill()
                    try:
                        proc.wait(timeout=5)
                    except Exception:
                        pass
            if init_proc is not None and init_proc.poll() is None:
                try:
                    (workdir / "stop").write_text("stop", encoding="ascii")
                except OSError:
                    pass
                try:
                    init_proc.wait(timeout=5)
                except Exception:
                    init_proc.kill()
                    try:
                        init_proc.wait(timeout=5)
                    except Exception:
                        pass


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("--worker", required=True)
    parser.add_argument("--output-dir", default="benchmark-results")
    parser.add_argument("--smoke", action="store_true",
                        help="run one short case to validate the harness")
    args = parser.parse_args()

    worker = pathlib.Path(args.worker).resolve()
    if not worker.exists():
        sys.stderr.write(f"worker not found: {worker}\n")
        return 1
    output = pathlib.Path(args.output_dir)
    output.mkdir(parents=True, exist_ok=True)
    cases = (SMOKE_CASE,) if args.smoke else CASES
    fields = [
        "case", "payload_bytes", "writers", "readers", "role", "workers",
        "calls_per_worker", "total_calls", "errors", "case_wall_seconds",
        "mean_us", "p50_us", "p90_us", "p95_us", "p99_us", "p999_us", "max_us",
    ]
    rows = []
    with gzip.open(output / "contention_raw.csv.gz", "wt", encoding="utf-8", newline="") as handle:
        raw_writer = csv.writer(handle, lineterminator="\n")
        raw_writer.writerow(["case", "payload_bytes", "role", "worker", "seq", "latency_ns"])
        for case in cases:
            summary, _ = run_case(worker, case, raw_writer)
            rows.extend(summary)
            for row in summary:
                print(
                    f"{row['case']} {row['role']}: "
                    f"p50={row['p50_us']:.3f}us p99={row['p99_us']:.3f}us "
                    f"p99.9={row['p999_us']:.3f}us max={row['max_us']:.3f}us",
                    flush=True
                )
    with (output / "contention_summary.csv").open("w", encoding="utf-8", newline="") as handle:
        writer = csv.DictWriter(handle, fieldnames=fields, lineterminator="\n")
        writer.writeheader()
        writer.writerows(rows)
    print(f"summary: {output / 'contention_summary.csv'}")
    print(f"raw: {output / 'contention_raw.csv.gz'}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
