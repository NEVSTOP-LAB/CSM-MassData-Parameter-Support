#!/usr/bin/env python3
import argparse
import os
import pathlib
import subprocess
import sys


def run(command: list[str], env: dict[str, str], label: str) -> str:
    result = subprocess.run(command, env=env, capture_output=True, text=True)
    if result.returncode != 0:
        sys.stderr.write(f"{label} failed with exit code {result.returncode}\n")
        sys.stderr.write(result.stderr)
        raise SystemExit(1)
    sys.stderr.write(result.stderr)
    return result.stdout


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("--core-bench", default=os.environ.get("CSM_BENCH_CORE"))
    parser.add_argument("--library", default=os.environ.get("CSM_MASSDATA_LIBRARY"))
    parser.add_argument("--csharp-check", required=True)
    parser.add_argument("--output-dir", default="benchmark-results")
    args = parser.parse_args()
    if not args.core_bench or not args.library:
        parser.error("provide --core-bench and --library or their environment variables")

    root = pathlib.Path(__file__).resolve().parents[2]
    output = pathlib.Path(args.output_dir)
    output.mkdir(parents=True, exist_ok=True)
    env = os.environ.copy()
    env["CSM_MASSDATA_LIBRARY"] = str(pathlib.Path(args.library).resolve())
    env["PYTHONIOENCODING"] = "utf-8"

    benchmarks = {
        "core.csv": [str(pathlib.Path(args.core_bench).resolve())],
        "python.csv": [sys.executable, str(root / "core" / "tests" / "bench_python.py"),
                       "--library", env["CSM_MASSDATA_LIBRARY"]],
        "csharp.csv": ["dotnet", str(pathlib.Path(args.csharp_check).resolve()), "bench"],
    }
    for name, command in benchmarks.items():
        text = run(command, env, name)
        (output / name).write_text(text, encoding="utf-8")
        print(f"--- {name}")
        print(text, end="")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
