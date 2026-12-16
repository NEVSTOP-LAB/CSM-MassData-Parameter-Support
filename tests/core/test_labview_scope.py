#!/usr/bin/env python3
import argparse
import os
import pathlib
import subprocess
import sys
import tempfile


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("--launcher", required=True)
    parser.add_argument("--a", required=True)
    parser.add_argument("--b", required=True)
    args = parser.parse_args()

    for size in (300, 2048):
        with tempfile.TemporaryDirectory(prefix="csm-scope-") as tmp:
            directory = pathlib.Path(tmp)
            runtime = directory / "runtime"
            runtime.mkdir(mode=0o700)
            env = os.environ.copy()
            env.pop("CSM_MASSDATA_ARENA", None)
            env["CSM_MASSDATA_RUNTIME_DIR"] = str(runtime)
            result = subprocess.run(
                [str(pathlib.Path(args.launcher).resolve()),
                 str(pathlib.Path(args.a).resolve()),
                 str(pathlib.Path(args.b).resolve()),
                 str(directory), str(size)],
                env=env,
                stdout=subprocess.PIPE,
                stderr=subprocess.PIPE,
                text=True,
                timeout=40,
            )
            if result.returncode != 0:
                raise AssertionError(
                    f"scope case {size} failed: {result.stdout}\n{result.stderr}"
                )
            print(f"size {size}: child processes shared the LabVIEW instance arena")
    return 0


if __name__ == "__main__":
    sys.exit(main())
