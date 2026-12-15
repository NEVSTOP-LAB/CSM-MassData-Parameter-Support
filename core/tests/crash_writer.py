#!/usr/bin/env python3
import os
import pathlib
import struct
import sys
import time


def build_payload(iteration: int, size: int) -> bytes:
    header = struct.pack("<Q", iteration)
    block = bytes(((i + iteration) & 0xFF) for i in range(4096))
    body = (block * ((size - 8 + len(block) - 1) // len(block)))[: size - 8]
    return header + body


def main() -> int:
    directory = pathlib.Path(sys.argv[1])
    size = int(sys.argv[2])
    root = pathlib.Path(__file__).resolve().parents[2]
    sys.path.insert(0, str(root / "example" / "5. multi-language" / "python"))
    import csm_massdata  # noqa: E402

    iteration = 0
    while True:
        status, argument = csm_massdata.CSM_ConvertMassDataToArgument(
            build_payload(iteration, size)
        )
        if status != csm_massdata.CsmMassDataStatus.OK:
            print(f"write failed: {status}", file=sys.stderr)
            return 4
        temporary = directory / "latest.arg.tmp"
        temporary.write_text(argument, encoding="ascii")
        os.replace(temporary, directory / "latest.arg")
        iteration += 1
        time.sleep(0.005)


if __name__ == "__main__":
    sys.exit(main())
