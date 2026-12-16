#!/usr/bin/env python3
"""Run two independent processes against one shared MassData arena."""

import argparse
import os
import pathlib
import subprocess
import sys
import tempfile
import time


def wait_for(path: pathlib.Path, timeout: float) -> None:
    deadline = time.monotonic() + timeout
    while not path.exists():
        if time.monotonic() > deadline:
            raise TimeoutError(f"timed out waiting for {path}")
        time.sleep(0.01)


def run_case(exe_a: pathlib.Path, exe_b: pathlib.Path, size: int) -> None:
    with tempfile.TemporaryDirectory(prefix="csm-mp-") as tmp:
        tmp_path = pathlib.Path(tmp)
        runtime = tmp_path / "runtime"
        runtime.mkdir(mode=0o700)
        env = os.environ.copy()
        env["CSM_MASSDATA_ARENA"] = f"mp-test-{os.getpid()}-{size}"
        env["CSM_MASSDATA_RUNTIME_DIR"] = str(runtime)

        proc_a = subprocess.Popen(
            [str(exe_a), "a", str(tmp_path), str(size)],
            env=env,
            stdout=subprocess.PIPE,
            stderr=subprocess.PIPE,
            text=True,
        )
        try:
            wait_for(tmp_path / "a.arg", 20.0)
            proc_b = subprocess.Popen(
                [str(exe_b), "b", str(tmp_path), str(size)],
                env=env,
                stdout=subprocess.PIPE,
                stderr=subprocess.PIPE,
                text=True,
            )
            a_out, a_err = proc_a.communicate(timeout=30)
            b_out, b_err = proc_b.communicate(timeout=30)
        finally:
            if proc_a.poll() is None:
                proc_a.kill()
                proc_a.wait()
        if proc_a.returncode != 0:
            raise AssertionError(
                f"A failed ({proc_a.returncode}): {a_out}\n{a_err}"
            )
        if proc_b.returncode != 0:
            raise AssertionError(
                f"B failed ({proc_b.returncode}): {b_out}\n{b_err}"
            )
        print(f"size {size}: A/B cross-process roundtrip passed")


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("--a", required=True)
    parser.add_argument("--b", required=True)
    args = parser.parse_args()
    for size in (300, 2048):
        run_case(pathlib.Path(args.a), pathlib.Path(args.b), size)
    return 0


if __name__ == "__main__":
    sys.exit(main())
