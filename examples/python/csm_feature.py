"""通过 Python 调用共享 MassData 核心的示例。

模块中的 write_text/read_text 可由 LabVIEW Python Node 直接调用。
独立运行时执行本文件可完成一次写入和读取。
"""

from __future__ import annotations

import pathlib
import sys
import time

_ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(_ROOT / "_test" / "python"))

from csm_massdata import (  # noqa: E402
    CSM_ConvertArgumentToMassData,
    CSM_ConvertMassDataToArgument,
    CsmMassDataStatus,
)


def _check(status: CsmMassDataStatus) -> None:
    if status != CsmMassDataStatus.OK:
        raise RuntimeError(f"MassData 调用失败: {status.name}")


def write_text(text: str) -> str:
    """写入 UTF-8 文本，返回可交给其他语言和进程的 MassData 参数。"""
    if not isinstance(text, str):
        raise TypeError("text 必须是 str")
    status, argument = CSM_ConvertMassDataToArgument(text.encode("utf-8"))
    _check(status)
    return argument


def read_text(argument: str) -> str:
    """读取参数引用的字节并按 UTF-8 解码。"""
    if not isinstance(argument, str):
        raise TypeError("argument 必须是 str")
    status, data = CSM_ConvertArgumentToMassData(argument)
    _check(status)
    return data.decode("utf-8")


def write_bytes(data: bytes) -> str:
    """写入任意字节，返回 MassData 参数。"""
    if not isinstance(data, bytes):
        raise TypeError("data 必须是 bytes")
    status, argument = CSM_ConvertMassDataToArgument(data)
    _check(status)
    return argument


def read_bytes(argument: str) -> bytes:
    """读取参数引用的原始字节。"""
    if not isinstance(argument, str):
        raise TypeError("argument 必须是 str")
    status, data = CSM_ConvertArgumentToMassData(argument)
    _check(status)
    return data


def _main(argv: list[str]) -> int:
    if not argv:
        message = "hello from Python"
        argument = write_text(message)
        restored = read_text(argument)
        if restored != message:
            print("roundtrip mismatch", file=sys.stderr)
            return 1
        print(argument)
        print(restored)
        return 0

    if argv[0] == "write" and len(argv) == 3:
        argument = write_text(argv[2])
        pathlib.Path(argv[1]).write_text(argument, encoding="ascii")
        print(argument)
        return 0

    if argv[0] == "write-hold" and len(argv) == 4:
        argument = write_text(argv[3])
        pathlib.Path(argv[1]).write_text(argument, encoding="ascii")
        print(argument)
        deadline = time.monotonic() + 30.0
        while not pathlib.Path(argv[2]).exists():
            if time.monotonic() > deadline:
                print("timed out waiting for reader", file=sys.stderr)
                return 3
            time.sleep(0.02)
        return 0

    if argv[0] == "read" and len(argv) == 2:
        argument = pathlib.Path(argv[1]).read_text(encoding="ascii")
        print(read_text(argument))
        return 0

    print("usage: csm_feature.py [write <argument-file> <text> | "
          "write-hold <argument-file> <done-file> <text> | read <argument-file>]",
          file=sys.stderr)
    return 2


if __name__ == "__main__":
    raise SystemExit(_main(sys.argv[1:]))
