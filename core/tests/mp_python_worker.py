#!/usr/bin/env python3
import os
import pathlib
import sys
import time


def wait_for(path: pathlib.Path, timeout: float) -> None:
    deadline = time.monotonic() + timeout
    while not path.exists():
        if time.monotonic() > deadline:
            raise TimeoutError(f"timed out waiting for {path}")
        time.sleep(0.01)


def write_atomic(path: pathlib.Path, text: str) -> None:
    temporary = path.with_suffix(path.suffix + ".tmp")
    temporary.write_text(text, encoding="ascii")
    os.replace(temporary, path)


def payload(size: int, seed: int) -> bytes:
    return bytes((i * 37 + seed) & 0xFF for i in range(size))


def main() -> int:
    if len(sys.argv) != 4 or sys.argv[1] not in ("a", "b"):
        print("usage: mp_python_worker.py <a|b> <dir> <size>", file=sys.stderr)
        return 2
    role, directory, size_arg = sys.argv[1], pathlib.Path(sys.argv[2]), int(sys.argv[3])
    root = pathlib.Path(__file__).resolve().parents[2]
    sys.path.insert(0, str(root / "example" / "5. multi-language" / "python"))
    import csm_massdata  # noqa: E402

    seed = 11 if role == "a" else 197
    status, argument = csm_massdata.CSM_ConvertMassDataToArgument(payload(size_arg, seed))
    if status != csm_massdata.CsmMassDataStatus.OK:
        print(f"{role}: write failed: {status}", file=sys.stderr)
        return 4
    write_atomic(directory / f"{role}.arg", argument)

    if role == "a":
        wait_for(directory / "b.arg", 15.0)
        other = (directory / "b.arg").read_text(encoding="ascii")
        status, data = csm_massdata.CSM_ConvertArgumentToMassData(other)
        if status != csm_massdata.CsmMassDataStatus.OK or data != payload(size_arg, 197):
            print(f"a: bad b data: {status}", file=sys.stderr)
            return 7
        write_atomic(directory / "b.ack", "ok")
    else:
        wait_for(directory / "a.arg", 15.0)
        other = (directory / "a.arg").read_text(encoding="ascii")
        status, data = csm_massdata.CSM_ConvertArgumentToMassData(other)
        if status != csm_massdata.CsmMassDataStatus.OK or data != payload(size_arg, 11):
            print(f"b: bad a data: {status}", file=sys.stderr)
            return 8
        wait_for(directory / "b.ack", 15.0)
    return 0


if __name__ == "__main__":
    sys.exit(main())
