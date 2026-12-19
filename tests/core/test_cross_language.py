#!/usr/bin/env python3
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


def run_pair(library: pathlib.Path, c_exe: pathlib.Path, python_worker: pathlib.Path,
             a_is_python: bool, size: int) -> None:
    with tempfile.TemporaryDirectory(prefix="csm-cross-") as tmp:
        directory = pathlib.Path(tmp)
        runtime = directory / "runtime"
        runtime.mkdir(mode=0o700)
        env = os.environ.copy()
        env["CSM_MASSDATA_LIBRARY"] = str(library)
        env["CSM_MASSDATA_RUNTIME_DIR"] = str(runtime)
        env["CSM_MASSDATA_ARENA"] = f"cross-{os.getpid()}-{size}-{int(a_is_python)}"

        c_command = [str(c_exe), "a" if not a_is_python else "b", str(directory), str(size)]
        python_command = [sys.executable, str(python_worker),
                          "a" if a_is_python else "b", str(directory), str(size)]
        first, second = (python_command, c_command) if a_is_python else (c_command, python_command)
        first_proc = subprocess.Popen(first, env=env, stdout=subprocess.PIPE,
                                      stderr=subprocess.PIPE, text=True)
        try:
            wait_for(directory / "a.arg", 20.0)
            second_proc = subprocess.Popen(second, env=env, stdout=subprocess.PIPE,
                                           stderr=subprocess.PIPE, text=True)
            first_out, first_err = first_proc.communicate(timeout=30)
            second_out, second_err = second_proc.communicate(timeout=30)
        finally:
            if first_proc.poll() is None:
                first_proc.kill()
                first_proc.wait()
        if first_proc.returncode != 0:
            raise AssertionError(f"first failed: {first_out}\n{first_err}")
        if second_proc.returncode != 0:
            raise AssertionError(f"second failed: {second_out}\n{second_err}")
        first_language = "python" if a_is_python else "c"
        second_language = "c" if a_is_python else "python"
        print(f"size {size}: {first_language} -> {second_language} -> {first_language} passed")


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("--library", required=True)
    parser.add_argument("--c-exe", required=True)
    parser.add_argument("--python-worker", required=True)
    args = parser.parse_args()
    for size in (300, 2048):
        for a_is_python in (False, True):
            run_pair(pathlib.Path(args.library), pathlib.Path(args.c_exe),
                     pathlib.Path(args.python_worker), a_is_python, size)
    return 0


if __name__ == "__main__":
    sys.exit(main())
