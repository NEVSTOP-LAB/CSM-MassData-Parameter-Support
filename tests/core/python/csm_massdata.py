"""CSM MassData Parameter Support 的 Python 绑定。

缓冲区、游标和并发控制由共享核心库提供，本模块负责 Python 数据与 C 缓冲区的转换。

库路径由 ``CSM_MASSDATA_LIBRARY`` 指定；未设置时依次尝试模块目录和仓库本地构建目录，
最后交给系统动态库搜索。区域名由 ``CSM_MASSDATA_ARENA`` 在进程首次使用
核心前指定；未设置时，核心按最近的 LabVIEW 父进程或当前进程确定默认区域。
"""

from __future__ import annotations

import ctypes
import enum
import os
import pathlib
import platform
import re
import struct
import sys
from typing import Optional, Tuple, Union

CSM_MASSDATA_DEFAULT_CACHE_SIZE: int = 50_000_000
_MAX_CACHE_SIZE: int = 1024 * 1024 * 1024
_DIRECT_READ_LIMIT: int = 1024 * 1024
CSM_MASSDATA_MAX_ARGUMENT_LEN: int = 256
CSM_MASSDATA_MAX_DATATYPE_LEN: int = 128


class CsmMassDataStatus(enum.IntEnum):
    """与核心 C 接口一致的返回状态。"""

    OK = 0
    ERR_INVALID_ARG = -1
    ERR_BUFFER_TOO_SMALL = -2
    ERR_PARSE = -3
    ERR_OVERWRITTEN = -4
    ERR_CACHE_TOO_SMALL = -5
    ERR_NO_MEMORY = -6
    ERR_IO = -7
    ERR_ABI_MISMATCH = -8
    ERR_ARENA_NAME = -9

    @classmethod
    def _missing_(cls, value: object) -> "CsmMassDataStatus | None":
        if not isinstance(value, int):
            return None
        unknown = int.__new__(cls, value)
        unknown._name_ = f"UNKNOWN_{value}"
        unknown._value_ = value
        return unknown


class CsmMassDataOperation:
    """最近一次读写操作的起始游标和字节数。"""

    __slots__ = ("start", "size", "total")

    def __init__(self, start: int = 0, size: int = 0, total: int = 0) -> None:
        self.start = int(start)
        self.size = int(size)
        self.total = int(total)

    def __eq__(self, other: object) -> bool:
        if not isinstance(other, CsmMassDataOperation):
            return NotImplemented
        return (self.start, self.size, self.total) == (other.start, other.size, other.total)

    def __repr__(self) -> str:  # pragma: no cover - 调试输出
        return f"CsmMassDataOperation(start={self.start}, size={self.size}, total={self.total})"


class _NativeOperation(ctypes.Structure):
    _fields_ = [("start", ctypes.c_int32), ("size", ctypes.c_int32), ("total", ctypes.c_int32)]


def _architecture_tag() -> str:
    if struct.calcsize("P") * 8 == 32:
        return "x86"
    machine = platform.machine().lower()
    if machine in ("arm64", "aarch64") or machine.startswith("arm64"):
        return "arm64"
    return "x64"


def _library_names() -> Tuple[str, ...]:
    tag = _architecture_tag()
    if sys.platform.startswith("win"):
        return (f"csm_massdata.{tag}.dll",)
    return (f"libcsm_massdata.{tag}.so", f"libcsm_massdata.{tag}.so.1")


def _library_path() -> str:
    configured = os.environ.get("CSM_MASSDATA_LIBRARY")
    if configured:
        return configured
    module_directory = pathlib.Path(__file__).resolve().parent
    root = module_directory.parents[2]
    names = _library_names()
    bits = struct.calcsize("P") * 8
    os_family = "win" if sys.platform.startswith("win") else "linux"
    for directory in (module_directory, root / "build" / f"{os_family}{bits}",
                      root / "build" / "bin"):
        for name in names:
            candidate = directory / name
            if candidate.is_file():
                return str(candidate)
    return names[0]


_lib = ctypes.CDLL(_library_path())

_lib.CSM_MassDataGetAbiVersion.argtypes = []
_lib.CSM_MassDataGetAbiVersion.restype = ctypes.c_uint32
if _lib.CSM_MassDataGetAbiVersion() != 2:
    raise OSError("csm_massdata ABI version does not match this Python binding")

_lib.CSM_ConfigMassDataParameterCacheSize.argtypes = [ctypes.c_int32, ctypes.c_int32]
_lib.CSM_ConfigMassDataParameterCacheSize.restype = ctypes.c_int

_lib.CSM_ConvertMassDataToArgument.argtypes = [
    ctypes.c_void_p,
    ctypes.c_size_t,
    ctypes.c_void_p,
    ctypes.c_size_t,
]
_lib.CSM_ConvertMassDataToArgument.restype = ctypes.c_int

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

_lib.CSM_SimulateMassData.argtypes = [
    ctypes.c_char_p,
    ctypes.c_char_p,
    ctypes.c_void_p,
    ctypes.c_size_t,
    ctypes.POINTER(ctypes.c_size_t),
]
_lib.CSM_SimulateMassData.restype = ctypes.c_int

_lib.CSM_MassDataResolveArgument.argtypes = [
    ctypes.c_char_p,
    ctypes.POINTER(ctypes.c_size_t),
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

_lib.CSM_MassDataParameterStatus.argtypes = [
    ctypes.POINTER(_NativeOperation),
    ctypes.POINTER(_NativeOperation),
    ctypes.POINTER(ctypes.c_int32),
]
_lib.CSM_MassDataParameterStatus.restype = ctypes.c_int

_lib.CSM_MassDataGetArenaInfo.argtypes = [
    ctypes.POINTER(ctypes.c_uint64),
    ctypes.POINTER(ctypes.c_uint64),
    ctypes.POINTER(ctypes.c_uint64),
    ctypes.POINTER(ctypes.c_uint64),
    ctypes.POINTER(ctypes.c_uint64),
]
_lib.CSM_MassDataGetArenaInfo.restype = ctypes.c_int


def _status(value: int) -> CsmMassDataStatus:
    return CsmMassDataStatus(value)


def _coerce_data(
        data: Optional[Union[bytes, bytearray, memoryview]]
) -> Optional[memoryview]:
    if data is None:
        return memoryview(b"")
    if not isinstance(data, (bytes, bytearray, memoryview)):
        return None
    try:
        view = memoryview(data)
    except TypeError:
        return None
    if (view.itemsize != 1 or view.ndim != 1) and view.c_contiguous:
        try:
            view = view.cast("B")
        except TypeError:
            return None
    return view


def _buffer_pointer(view: memoryview):
    if view.nbytes == 0:
        return None, None
    if view.readonly:
        if view.c_contiguous and isinstance(view.obj, bytes) and view.nbytes == len(view.obj):
            text = view.obj
        else:
            text = view.tobytes()
        pointer = ctypes.cast(ctypes.c_char_p(text), ctypes.c_void_p)
        return pointer, text
    try:
        array = (ctypes.c_char * view.nbytes).from_buffer(view)
    except (TypeError, BufferError):
        text = view.tobytes()
        pointer = ctypes.cast(ctypes.c_char_p(text), ctypes.c_void_p)
        return pointer, text
    return ctypes.cast(array, ctypes.c_void_p), array


def _encode(
        data: Optional[Union[bytes, bytearray, memoryview]],
        data_type: Optional[str],
) -> Tuple[CsmMassDataStatus, str]:
    view = _coerce_data(data)
    if view is None:
        return CsmMassDataStatus.ERR_INVALID_ARG, ""
    encoded_type: Optional[bytes] = None
    if data_type is not None:
        if not isinstance(data_type, str):
            return CsmMassDataStatus.ERR_INVALID_ARG, ""
        encoded_type = data_type.encode("utf-8")

    pointer, keepalive = _buffer_pointer(view)
    argument = ctypes.create_string_buffer(CSM_MASSDATA_MAX_ARGUMENT_LEN)
    if data_type is None:
        result = _lib.CSM_ConvertMassDataToArgument(
            pointer, view.nbytes, argument, len(argument)
        )
    else:
        result = _lib.CSM_ConvertMassDataToArgumentWithDataType(
            pointer, view.nbytes, encoded_type, argument, len(argument)
        )
    del keepalive
    if result != 0:
        return _status(result), ""
    return CsmMassDataStatus.OK, argument.value.decode("utf-8")


def CSM_ConfigMassDataParameterCacheSize(
        size: int, reset: bool = False) -> CsmMassDataStatus:
    """配置共享区域容量；reset 为 True 时重建数据区并重置读写状态。"""
    if not isinstance(size, int) or isinstance(size, bool) or size <= 0 or size > _MAX_CACHE_SIZE:
        return CsmMassDataStatus.ERR_INVALID_ARG
    if not isinstance(reset, bool):
        return CsmMassDataStatus.ERR_INVALID_ARG
    try:
        result = _lib.CSM_ConfigMassDataParameterCacheSize(size, 1 if reset else 0)
    except OverflowError:
        return CsmMassDataStatus.ERR_INVALID_ARG
    return _status(result)


def CSM_ConvertMassDataToArgument(
        data: Optional[Union[bytes, bytearray, memoryview]],
) -> Tuple[CsmMassDataStatus, str]:
    """把原始字节写入共享区域并返回不附类型标签的 MassData 参数。"""
    return _encode(data, None)


def CSM_ConvertMassDataToArgumentWithDataType(
        data: Optional[Union[bytes, bytearray, memoryview]],
        data_type: str,
) -> Tuple[CsmMassDataStatus, str]:
    """把原始字节写入共享区域并返回带类型标签的 MassData 参数。"""
    if data_type is None:
        return CsmMassDataStatus.ERR_INVALID_ARG, ""
    return _encode(data, data_type)


def CSM_ConvertArgumentToMassData(argument: str) -> Tuple[CsmMassDataStatus, bytes]:
    """读取参数字符串引用的共享数据，返回独立副本。"""
    if not isinstance(argument, str):
        return CsmMassDataStatus.ERR_INVALID_ARG, b""
    if not argument:
        return CsmMassDataStatus.OK, b""
    encoded = argument.encode("utf-8")
    match = re.match(
        r"<MassData>Start:([0-9]+);Size:([0-9]+)",
        argument,
    )
    if match is None:
        size = ctypes.c_size_t()
        result = _lib.CSM_MassDataResolveArgument(encoded, ctypes.byref(size))
        return _status(result), b""

    start_digits = match.group(1).lstrip("0") or "0"
    digits = match.group(2).lstrip("0") or "0"
    if any(
        len(value) > 20
        or (len(value) == 20 and value > "18446744073709551615")
        for value in (start_digits, digits)
    ):
        return CsmMassDataStatus.ERR_PARSE, b""
    required = int(digits)
    if required > ctypes.c_size_t(-1).value:
        return CsmMassDataStatus.ERR_PARSE, b""
    if required > _MAX_CACHE_SIZE:
        return CsmMassDataStatus.ERR_CACHE_TOO_SMALL, b""
    if required > _DIRECT_READ_LIMIT:
        resolved = ctypes.c_size_t()
        result = _lib.CSM_MassDataResolveArgument(encoded, ctypes.byref(resolved))
        if result != 0:
            return _status(result), b""

    for _ in range(2):
        try:
            buffer = ctypes.create_string_buffer(required) if required else None
        except (MemoryError, OverflowError):
            return CsmMassDataStatus.ERR_NO_MEMORY, b""
        out_size = ctypes.c_size_t()
        result = _lib.CSM_ConvertArgumentToMassData(
            encoded,
            buffer if buffer is not None else None,
            required,
            ctypes.byref(out_size),
        )
        if result == 0:
            if out_size.value == 0:
                return CsmMassDataStatus.OK, b""
            return CsmMassDataStatus.OK, ctypes.string_at(buffer, out_size.value)
        if result != CsmMassDataStatus.ERR_BUFFER_TOO_SMALL or out_size.value <= required:
            return _status(result), b""
        required = out_size.value
    return CsmMassDataStatus.ERR_BUFFER_TOO_SMALL, b""


def CSM_SimulateMassData(argument: str, data_type: str) -> Tuple[CsmMassDataStatus, bytes]:
    """按显式数据类型生成模拟数据，不访问共享缓存。"""
    if not isinstance(argument, str) or not isinstance(data_type, str):
        return CsmMassDataStatus.ERR_INVALID_ARG, b""
    if "\0" in argument or "\0" in data_type:
        return CsmMassDataStatus.ERR_PARSE, b""
    encoded = argument.encode("utf-8")
    encoded_type = data_type.encode("utf-8")
    size = ctypes.c_size_t()
    result = _lib.CSM_SimulateMassData(encoded, encoded_type, None, 0, ctypes.byref(size))
    if result != CsmMassDataStatus.ERR_BUFFER_TOO_SMALL:
        return _status(result), b""
    try:
        buffer = ctypes.create_string_buffer(size.value)
    except (MemoryError, OverflowError):
        return CsmMassDataStatus.ERR_NO_MEMORY, b""
    result = _lib.CSM_SimulateMassData(encoded, encoded_type, buffer, size.value, ctypes.byref(size))
    return (_status(result), ctypes.string_at(buffer, size.value) if result == 0 else b"")


def CSM_MassDataDataTypeString(
        argument: str,
) -> Tuple[CsmMassDataStatus, str, str]:
    """返回输入副本和参数字符串中的类型标签。"""
    if not isinstance(argument, str):
        return CsmMassDataStatus.ERR_INVALID_ARG, "", ""
    encoded = argument.encode("utf-8")
    data_type = ctypes.create_string_buffer(len(encoded) + 1)
    result = _lib.CSM_MassDataDataTypeString(
        encoded, None, 0, data_type, len(data_type)
    )
    if result != 0:
        return _status(result), argument, ""
    return CsmMassDataStatus.OK, argument, data_type.value.decode("utf-8")


def CSM_MassDataParameterStatus(
) -> Tuple[CsmMassDataStatus, CsmMassDataOperation, CsmMassDataOperation, int]:
    """读取区域内最近一次读写操作和当前容量。"""
    read = _NativeOperation()
    write = _NativeOperation()
    cache = ctypes.c_int32()
    result = _lib.CSM_MassDataParameterStatus(
        ctypes.byref(read), ctypes.byref(write), ctypes.byref(cache)
    )
    return (
        _status(result),
        CsmMassDataOperation(read.start, read.size, read.total),
        CsmMassDataOperation(write.start, write.size, write.total),
        cache.value,
    )


def _arena_info() -> Tuple[CsmMassDataStatus, int, int, int, int, int]:
    capacity = ctypes.c_uint64()
    generation = ctypes.c_uint64()
    total = ctypes.c_uint64()
    oldest = ctypes.c_uint64()
    instance = ctypes.c_uint64()
    result = _lib.CSM_MassDataGetArenaInfo(
        ctypes.byref(capacity),
        ctypes.byref(generation),
        ctypes.byref(total),
        ctypes.byref(oldest),
        ctypes.byref(instance),
    )
    return (
        _status(result),
        capacity.value,
        generation.value,
        total.value,
        oldest.value,
        instance.value,
    )


__all__ = [
    "CSM_MASSDATA_DEFAULT_CACHE_SIZE",
    "CSM_MASSDATA_MAX_ARGUMENT_LEN",
    "CSM_MASSDATA_MAX_DATATYPE_LEN",
    "CsmMassDataStatus",
    "CsmMassDataOperation",
    "CSM_ConfigMassDataParameterCacheSize",
    "CSM_ConvertMassDataToArgument",
    "CSM_ConvertMassDataToArgumentWithDataType",
    "CSM_ConvertArgumentToMassData",
    "CSM_MassDataDataTypeString",
    "CSM_MassDataParameterStatus",
]
