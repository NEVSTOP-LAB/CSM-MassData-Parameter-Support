"""正弦波 MassData 测试模块。

模块直接调用共享核心 ``csm_massdata``，供 LabVIEW Python 节点、命令行或
其他 Python 程序使用：
- ``generate_sine_massdata``：生成一帧 1D DBL 正弦波并返回 MassData 参数；
- ``verify_sine_massdata``：读取 MassData 中的 1D DBL 波形并计算正弦参数。
- 命令行 ``generate`` 与 ``verify`` 子命令供 System Exec 等外部进程调用。
"""

from __future__ import annotations

import argparse
import ctypes
import math
import os
import pathlib
import platform
import struct
import sys
from typing import List, Optional, Sequence

SINE_DATA_TYPE = "1D DBL"
MIN_SAMPLES = 4
RESULT_COUNT = 5
MAX_ARGUMENT_LEN = 256
MAX_DATATYPE_LEN = 128
_ABI_VERSION = 2
_MAX_CACHE_SIZE = 1024 * 1024 * 1024

CSM_MASSDATA_OK = 0
CSM_MASSDATA_ERR_INVALID_ARG = -1
CSM_MASSDATA_ERR_BUFFER_TOO_SMALL = -2
CSM_MASSDATA_ERR_PARSE = -3
CSM_MASSDATA_ERR_OVERWRITTEN = -4
CSM_MASSDATA_ERR_CACHE_TOO_SMALL = -5
CSM_MASSDATA_ERR_NO_MEMORY = -6
CSM_MASSDATA_ERR_IO = -7
CSM_MASSDATA_ERR_ABI_MISMATCH = -8
CSM_MASSDATA_ERR_ARENA_NAME = -9


class CsmFeatureError(RuntimeError):
    """共享核心返回非零状态或参数无效时抛出的异常。"""

    def __init__(self, status: int, message: str) -> None:
        super().__init__(message)
        self.status = int(status)


def _architecture_tag() -> str:
    if struct.calcsize("P") * 8 == 32:
        return "x86"
    machine = platform.machine().lower()
    if machine in ("arm64", "aarch64") or machine.startswith("arm64"):
        return "arm64"
    return "x64"


def _library_names() -> Sequence[str]:
    tag = _architecture_tag()
    if sys.platform.startswith("win"):
        return (f"csm_massdata.{tag}.dll",)
    return (f"libcsm_massdata.{tag}.so", f"libcsm_massdata.{tag}.so.1")


def _library_candidates() -> List[pathlib.Path]:
    configured = os.environ.get("CSM_MASSDATA_LIBRARY")
    if configured:
        return [pathlib.Path(configured)]
    module_dir = pathlib.Path(__file__).resolve().parent
    root = module_dir.parents[2]
    bits = struct.calcsize("P") * 8
    os_family = "win" if sys.platform.startswith("win") else "linux"
    directories = [
        module_dir / f"{os_family}{bits}",
        root / "build" / f"{os_family}{bits}",
        root / "build" / "bin",
        module_dir,
    ]
    names = _library_names()
    return [directory / name for directory in directories for name in names]


def _load_library() -> ctypes.CDLL:
    candidates = _library_candidates()
    for candidate in candidates:
        if candidate.is_file():
            return ctypes.CDLL(str(candidate))
    if os.environ.get("CSM_MASSDATA_LIBRARY"):
        raise OSError(f"CSM_MASSDATA_LIBRARY 指向的核心库无法加载：{candidates[0]}")
    return ctypes.CDLL(_library_names()[0])


_lib = _load_library()
_lib.CSM_MassDataGetAbiVersion.argtypes = []
_lib.CSM_MassDataGetAbiVersion.restype = ctypes.c_uint32
if _lib.CSM_MassDataGetAbiVersion() != _ABI_VERSION:
    raise OSError("csm_massdata ABI version does not match this Python module")

_lib.CSM_ConfigMassDataParameterCacheSize.argtypes = [ctypes.c_int32, ctypes.c_int32]
_lib.CSM_ConfigMassDataParameterCacheSize.restype = ctypes.c_int

_lib.CSM_ConvertMassDataToArgumentWithDataType.argtypes = [
    ctypes.c_void_p,
    ctypes.c_size_t,
    ctypes.c_char_p,
    ctypes.c_void_p,
    ctypes.c_size_t,
]
_lib.CSM_ConvertMassDataToArgumentWithDataType.restype = ctypes.c_int

_lib.CSM_ConvertArgumentToMassData.argtypes = [
    ctypes.c_char_p,
    ctypes.c_void_p,
    ctypes.c_size_t,
    ctypes.POINTER(ctypes.c_size_t),
]
_lib.CSM_ConvertArgumentToMassData.restype = ctypes.c_int

_lib.CSM_MassDataResolveArgument.argtypes = [
    ctypes.c_char_p,
    ctypes.POINTER(ctypes.c_size_t),
    ctypes.POINTER(ctypes.c_uint8),
]
_lib.CSM_MassDataResolveArgument.restype = ctypes.c_int

_lib.CSM_MassDataDataTypeString.argtypes = [
    ctypes.c_char_p,
    ctypes.c_void_p,
    ctypes.c_size_t,
    ctypes.c_void_p,
    ctypes.c_size_t,
]
_lib.CSM_MassDataDataTypeString.restype = ctypes.c_int


def _is_finite(value: float) -> bool:
    return math.isfinite(value)


def _check_status(status: int, action: str) -> None:
    if status != CSM_MASSDATA_OK:
        raise CsmFeatureError(status, f"{action}，状态码 {status}。")


def _validate_generation(sample_count: int, sample_rate: float, frequency: float,
                         amplitude: float, offset: float, phase: float) -> None:
    if isinstance(sample_count, bool) or not isinstance(sample_count, int):
        raise CsmFeatureError(CSM_MASSDATA_ERR_INVALID_ARG, "sample_count 必须是整数。")
    if sample_count < MIN_SAMPLES:
        raise CsmFeatureError(CSM_MASSDATA_ERR_INVALID_ARG, "sample_count 至少为 4。")
    if sample_count > 0x7fffffff or sample_count > (sys.maxsize - 4) // 8:
        raise CsmFeatureError(CSM_MASSDATA_ERR_INVALID_ARG, "sample_count 超出有效范围。")
    values = (sample_rate, frequency, amplitude, offset, phase)
    if not all(isinstance(value, (int, float)) and not isinstance(value, bool)
               for value in values):
        raise CsmFeatureError(CSM_MASSDATA_ERR_INVALID_ARG, "正弦参数必须是数值。")
    sample_rate = float(sample_rate)
    frequency = float(frequency)
    amplitude = float(amplitude)
    offset = float(offset)
    phase = float(phase)
    if not _is_finite(sample_rate) or sample_rate <= 0.0:
        raise CsmFeatureError(CSM_MASSDATA_ERR_INVALID_ARG, "sample_rate 必须为正。")
    if not _is_finite(frequency) or frequency <= 0.0 or frequency >= sample_rate * 0.5:
        raise CsmFeatureError(
            CSM_MASSDATA_ERR_INVALID_ARG,
            "frequency 必须满足 0 < frequency < sample_rate / 2。")
    if (not _is_finite(amplitude) or amplitude < 0.0 or
            not _is_finite(offset) or not _is_finite(phase)):
        raise CsmFeatureError(CSM_MASSDATA_ERR_INVALID_ARG, "amplitude/offset/phase 无效。")


def generate_sine_massdata(sample_count: int, sample_rate: float, frequency: float,
                           amplitude: float, offset: float, phase: float) -> str:
    """生成一帧正弦波写入共享区域，返回带 DataType:1D DBL 的 MassData 参数。"""
    _validate_generation(sample_count, sample_rate, frequency, amplitude, offset, phase)
    omega = 2.0 * math.pi * float(frequency) / float(sample_rate)
    values = [
        float(offset) + float(amplitude) * math.sin(omega * i + float(phase))
        for i in range(sample_count)
    ]
    raw = struct.pack(f">i{sample_count}d", sample_count, *values)
    data_buffer = ctypes.create_string_buffer(raw, len(raw))
    data_type = (SINE_DATA_TYPE + "\0").encode("utf-8")
    argument = ctypes.create_string_buffer(MAX_ARGUMENT_LEN)
    status = _lib.CSM_ConvertMassDataToArgumentWithDataType(
        ctypes.cast(data_buffer, ctypes.c_void_p),
        len(raw),
        data_type,
        ctypes.cast(argument, ctypes.c_void_p),
        len(argument),
    )
    _check_status(status, "生成 MassData 参数失败")
    return argument.value.decode("utf-8")


def _estimate_sine_omega(data: Sequence[float]) -> float:
    count = len(data)
    pairs = count - 2
    sum_y = 0.0
    sum_neighbor = 0.0
    sum_yy = 0.0
    sum_y_neighbor = 0.0
    for i in range(1, count - 1):
        y = data[i]
        neighbor = data[i - 1] + data[i + 1]
        sum_y += y
        sum_neighbor += neighbor
        sum_yy += y * y
        sum_y_neighbor += y * neighbor
    denominator = pairs * sum_yy - sum_y * sum_y
    if not _is_finite(denominator) or denominator <= 1e-18:
        raise CsmFeatureError(CSM_MASSDATA_ERR_PARSE, "无法从波形估算频率：信号无有效振荡。")
    slope = (pairs * sum_y_neighbor - sum_y * sum_neighbor) / denominator
    cos_omega = max(-1.0, min(1.0, slope * 0.5))
    omega = math.acos(cos_omega)
    if not _is_finite(omega) or omega <= 1e-9 or omega >= math.pi - 1e-9:
        raise CsmFeatureError(CSM_MASSDATA_ERR_PARSE, "估算得到的频率超出有效范围。")
    return omega


def _solve_sine_fit(data: Sequence[float], omega: float):
    count = len(data)
    sum_cos = sum_sin = 0.0
    sum_cos_cos = sum_sin_sin = sum_cos_sin = 0.0
    sum_y = sum_y_cos = sum_y_sin = 0.0
    for i, y in enumerate(data):
        angle = omega * i
        c = math.cos(angle)
        s = math.sin(angle)
        sum_cos += c
        sum_sin += s
        sum_cos_cos += c * c
        sum_sin_sin += s * s
        sum_cos_sin += c * s
        sum_y += y
        sum_y_cos += y * c
        sum_y_sin += y * s

    matrix = [
        [float(count), sum_cos, sum_sin, sum_y],
        [sum_cos, sum_cos_cos, sum_cos_sin, sum_y_cos],
        [sum_sin, sum_cos_sin, sum_sin_sin, sum_y_sin],
    ]
    for col in range(3):
        pivot = max(range(col, 3), key=lambda row: abs(matrix[row][col]))
        if abs(matrix[pivot][col]) < 1e-14:
            raise CsmFeatureError(CSM_MASSDATA_ERR_PARSE, "正弦拟合矩阵不可逆。")
        if pivot != col:
            matrix[col], matrix[pivot] = matrix[pivot], matrix[col]
        for row in range(col + 1, 3):
            factor = matrix[row][col] / matrix[col][col]
            for j in range(col, 4):
                matrix[row][j] -= factor * matrix[col][j]
    solution = [0.0, 0.0, 0.0]
    for row in range(2, -1, -1):
        value = matrix[row][3]
        for col in range(row + 1, 3):
            value -= matrix[row][col] * solution[col]
        solution[row] = value / matrix[row][row]

    sse = 0.0
    for i, y in enumerate(data):
        angle = omega * i
        fit = solution[0] + solution[1] * math.cos(angle) + solution[2] * math.sin(angle)
        diff = y - fit
        sse += diff * diff
    return solution[0], solution[1], solution[2], sse


def verify_sine_massdata(argument: str, sample_rate: float) -> List[float]:
    """读取 MassData 参数中的 1D DBL 波形，返回正弦参数列表。

    返回顺序为 ``[amplitude, frequency, phase, offset, residual]``，其中
    frequency 使用 Hz，phase 使用弧度，residual 为拟合残差的 RMS。
    """
    if not isinstance(argument, str):
        raise CsmFeatureError(CSM_MASSDATA_ERR_INVALID_ARG, "argument 必须是 str。")
    if "\0" in argument:
        raise CsmFeatureError(CSM_MASSDATA_ERR_PARSE, "argument 包含 NUL 字符。")
    if not isinstance(sample_rate, (int, float)) or isinstance(sample_rate, bool):
        raise CsmFeatureError(CSM_MASSDATA_ERR_INVALID_ARG, "sample_rate 必须是数值。")
    sample_rate = float(sample_rate)
    if not _is_finite(sample_rate) or sample_rate <= 0.0:
        raise CsmFeatureError(CSM_MASSDATA_ERR_INVALID_ARG, "sample_rate 必须为正。")

    text = argument.encode("utf-8") + b"\0"
    data_type_buffer = ctypes.create_string_buffer(MAX_DATATYPE_LEN)
    status = _lib.CSM_MassDataDataTypeString(
        text,
        None,
        0,
        ctypes.cast(data_type_buffer, ctypes.c_void_p),
        len(data_type_buffer),
    )
    _check_status(status, "解析 MassData DataType 失败")
    data_type = data_type_buffer.value.decode("utf-8")
    if data_type and data_type != SINE_DATA_TYPE:
        raise CsmFeatureError(
            CSM_MASSDATA_ERR_PARSE,
            f"MassData DataType 不是 {SINE_DATA_TYPE}：{data_type}")

    size = ctypes.c_size_t()
    status = _lib.CSM_MassDataResolveArgument(text, ctypes.byref(size), None)
    _check_status(status, "解析 MassData 参数失败")
    if size.value < 4 + MIN_SAMPLES * 8 or (size.value - 4) % 8 != 0:
        raise CsmFeatureError(CSM_MASSDATA_ERR_PARSE, "MassData 数据不是有效的 1D DBL 波形。")
    if size.value > _MAX_CACHE_SIZE:
        raise CsmFeatureError(CSM_MASSDATA_ERR_CACHE_TOO_SMALL, "MassData 数据超出缓存容量上限。")
    if size.value > sys.maxsize:
        raise CsmFeatureError(CSM_MASSDATA_ERR_NO_MEMORY, "MassData 数据超出当前进程可表示范围。")

    buffer = ctypes.create_string_buffer(size.value)
    copied = ctypes.c_size_t()
    status = _lib.CSM_ConvertArgumentToMassData(
        text,
        ctypes.cast(buffer, ctypes.c_void_p),
        size.value,
        ctypes.byref(copied),
    )
    _check_status(status, "读取 MassData 数据失败")
    if copied.value != size.value:
        raise CsmFeatureError(CSM_MASSDATA_ERR_OVERWRITTEN, "读取期间 MassData 数据大小发生变化。")

    count = struct.unpack_from(">i", buffer.raw)[0]
    if count < MIN_SAMPLES or count != (size.value - 4) // 8:
        raise CsmFeatureError(CSM_MASSDATA_ERR_PARSE, "MassData 数组长度与数据不匹配。")
    data = struct.unpack_from(f">{count}d", buffer.raw, 4)
    if not all(_is_finite(value) for value in data):
        raise CsmFeatureError(CSM_MASSDATA_ERR_PARSE, "MassData 波形包含非有限值。")

    omega = _estimate_sine_omega(data)
    offset, cos_coeff, sin_coeff, sse = _solve_sine_fit(data, omega)
    amplitude = math.hypot(cos_coeff, sin_coeff)
    phase = math.atan2(cos_coeff, sin_coeff)
    frequency = omega * sample_rate / (2.0 * math.pi)
    residual = math.sqrt(sse / count)
    return [amplitude, frequency, phase, offset, residual]


def _build_parser() -> argparse.ArgumentParser:
    parser = argparse.ArgumentParser(description="正弦波 MassData 命令行接口。")
    subparsers = parser.add_subparsers(dest="command", required=True)

    generate_parser = subparsers.add_parser("generate", help="生成正弦波并输出 MassData 参数。")
    generate_parser.add_argument("sample_count", type=int)
    generate_parser.add_argument("sample_rate", type=float)
    generate_parser.add_argument("frequency", type=float)
    generate_parser.add_argument("amplitude", type=float)
    generate_parser.add_argument("offset", type=float)
    generate_parser.add_argument("phase", type=float)

    verify_parser = subparsers.add_parser("verify", help="解析 MassData 参数并输出拟合参数。")
    verify_parser.add_argument("argument")
    verify_parser.add_argument("sample_rate", type=float)
    return parser


def main(argv: Optional[Sequence[str]] = None) -> int:
    """执行命令行接口，成功时把结果写入标准输出，失败时写入标准错误并返回 1。"""
    args = _build_parser().parse_args(argv)
    try:
        if args.command == "generate":
            argument = generate_sine_massdata(
                args.sample_count,
                args.sample_rate,
                args.frequency,
                args.amplitude,
                args.offset,
                args.phase,
            )
            sys.stdout.write(argument)
        else:
            result = verify_sine_massdata(args.argument, args.sample_rate)
            sys.stdout.write(" ".join(f"{value:.17g}" for value in result))
    except CsmFeatureError as error:
        sys.stderr.write(f"{error}\n")
        return 1
    return 0


__all__ = [
    "SINE_DATA_TYPE",
    "RESULT_COUNT",
    "CsmFeatureError",
    "generate_sine_massdata",
    "verify_sine_massdata",
    "main",
]


if __name__ == "__main__":
    raise SystemExit(main())
