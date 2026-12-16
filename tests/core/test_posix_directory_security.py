#!/usr/bin/env python3
import argparse
import ctypes
import os
import pathlib
import subprocess
import sys
import tempfile


FNV_OFFSET = 1469598103934665603
FNV_PRIME = 1099511628211


def arena_leaf(name: str) -> str:
    value = FNV_OFFSET
    for byte in name.encode("utf-8"):
        value ^= byte
        value = (value * FNV_PRIME) & 0xFFFFFFFFFFFFFFFF
    return f"{value:016x}"


def child(library: str, expected_status: int) -> int:
    core = ctypes.CDLL(library)
    core.CSM_ConfigMassDataParameterCacheSize.argtypes = [ctypes.c_int32, ctypes.c_int32]
    core.CSM_ConfigMassDataParameterCacheSize.restype = ctypes.c_int
    status = core.CSM_ConfigMassDataParameterCacheSize(4096, 0)
    return 0 if status == expected_status else 1


def run_attach(library: str, name: str, root: pathlib.Path, expected_status: int) -> None:
    env = os.environ.copy()
    env["CSM_MASSDATA_ARENA"] = name
    env["CSM_MASSDATA_RUNTIME_DIR"] = str(root)
    env["CSM_MASSDATA_LIBRARY"] = library
    result = subprocess.run(
        [
            sys.executable,
            __file__,
            "--child",
            "--library",
            library,
            "--expected-status",
            str(expected_status),
        ],
        env=env,
        capture_output=True,
        text=True,
    )
    if result.returncode != 0:
        raise AssertionError(f"attach failed: {result.stdout}{result.stderr}")


def run_case(library: str, mode: str, root: pathlib.Path) -> None:
    name = f"security-{mode}-{os.getpid()}"
    leaf = root / arena_leaf(name)
    if mode == "permissions":
        leaf.mkdir(mode=0o777)
        leaf.chmod(0o777)
    else:
        target = root / "symlink-target"
        target.mkdir(mode=0o700)
        leaf.symlink_to(target, target_is_directory=True)

    try:
        run_attach(library, name, root, -7)
    except AssertionError as error:
        raise AssertionError(f"{mode} was accepted") from error


def test_stale_cleanup(library: str, root: pathlib.Path) -> None:
    stale_name = f"stale-{os.getpid()}"
    stale = root / arena_leaf(stale_name)
    stale.mkdir(mode=0o700)
    for name in (
        "init.lock",
        "life.lock",
        "access.lock",
        "control.bin",
        "data-0000000000000001.bin",
    ):
        (stale / name).touch(mode=0o600)

    run_attach(library, f"cleanup-{os.getpid()}", root, 0)
    if stale.exists():
        raise AssertionError("unlocked stale arena was not removed")


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("--library", required=True)
    parser.add_argument("--child", action="store_true")
    parser.add_argument("--expected-status", type=int, default=-7)
    args = parser.parse_args()
    if args.child:
        return child(args.library, args.expected_status)

    with tempfile.TemporaryDirectory(prefix="csm-security-") as temp:
        root = pathlib.Path(temp)
        root.chmod(0o700)
        run_case(args.library, "permissions", root)
        run_case(args.library, "symlink", root)
        test_stale_cleanup(args.library, root)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())