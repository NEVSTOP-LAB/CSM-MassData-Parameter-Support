#!/usr/bin/env python3
import argparse
import os
import pathlib
import sys
import time


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("--library", required=True)
    args = parser.parse_args()

    os.environ["CSM_MASSDATA_LIBRARY"] = str(pathlib.Path(args.library).resolve())
    os.environ.setdefault("CSM_MASSDATA_ARENA", f"bench-python-{os.getpid()}")
    root = pathlib.Path(__file__).resolve().parents[2]
    sys.path.insert(0, str(root / "example" / "5. multi-language" / "python"))
    import csm_massdata  # noqa: E402

    cases = (
        (64, 20000),
        (4096, 20000),
        (65536, 2000),
        (1024 * 1024, 200),
        (16 * 1024 * 1024, 20),
    )
    print("size,operation,calls,seconds,MiB/s,us_per_call")
    for size, count in cases:
        capacity = max(64 * 1024, size * 2)
        data = bytes((i * 17 + 5) & 0xFF for i in range(size))
        status = csm_massdata.CSM_ConfigMassDataParameterCacheSize(capacity)
        if status != csm_massdata.CsmMassDataStatus.OK:
            raise RuntimeError(status)
        for _ in range(10):
            status, argument = csm_massdata.CSM_ConvertMassDataToArgument(data)
            if status != csm_massdata.CsmMassDataStatus.OK:
                raise RuntimeError(status)
        started = time.perf_counter()
        for _ in range(count):
            status, argument = csm_massdata.CSM_ConvertMassDataToArgument(data)
            if status != csm_massdata.CsmMassDataStatus.OK:
                raise RuntimeError(status)
        elapsed = time.perf_counter() - started
        print(f"{size},write,{count},{elapsed:.6f},"
              f"{size * count / (1024 * 1024) / elapsed:.2f},"
              f"{elapsed * 1e6 / count:.1f}")

        status = csm_massdata.CSM_ConfigMassDataParameterCacheSize(capacity)
        if status != csm_massdata.CsmMassDataStatus.OK:
            raise RuntimeError(status)
        status, argument = csm_massdata.CSM_ConvertMassDataToArgument(data)
        if status != csm_massdata.CsmMassDataStatus.OK:
            raise RuntimeError(status)
        for _ in range(10):
            status, restored = csm_massdata.CSM_ConvertArgumentToMassData(argument)
            if status != csm_massdata.CsmMassDataStatus.OK:
                raise RuntimeError(status)
        started = time.perf_counter()
        for _ in range(count):
            status, restored = csm_massdata.CSM_ConvertArgumentToMassData(argument)
            if status != csm_massdata.CsmMassDataStatus.OK:
                raise RuntimeError(status)
        elapsed = time.perf_counter() - started
        if restored != data:
            raise RuntimeError("read mismatch")
        print(f"{size},read,{count},{elapsed:.6f},"
              f"{size * count / (1024 * 1024) / elapsed:.2f},"
              f"{elapsed * 1e6 / count:.1f}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
