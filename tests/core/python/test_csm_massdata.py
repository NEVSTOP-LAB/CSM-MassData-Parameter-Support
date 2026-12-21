"""CSM MassData Python API 的独立测试套件。

覆盖 ``csm_massdata`` 模块公开的所有 API：

  - 缓冲区配置与状态查询
  - 不带数据类型的编码 / 解码往返
  - 带数据类型的编码 / 解码往返
  - 数据类型解析（CSM - MassData Data Type String）
  - 解析错误的处理
    - 环形缓冲区覆盖后的读取
  - 输出缓冲区与缓存容量边界
  - 并发访问下的线程安全

任意断言失败时进程以非零状态退出，方便在交互模式与 CI 流水线中
同时使用。
"""

from __future__ import annotations

import os
import random
import struct
import sys
import threading
import unittest

os.environ.setdefault("CSM_MASSDATA_ARENA", f"python-test-{os.getpid()}")
sys.path.insert(0, os.path.abspath(os.path.join(
    os.path.dirname(__file__))))

from csm_massdata import (  # noqa: E402  (path manipulation must come first)
    CSM_MASSDATA_MAX_ARGUMENT_LEN,
    CSM_MASSDATA_MAX_DATATYPE_LEN,
    CSM_ConfigMassDataParameterCacheSize,
    CSM_ConvertArgumentToMassData,
    CSM_ConvertMassDataToArgument,
    CSM_ConvertMassDataToArgumentWithDataType,
    CSM_MassDataDataTypeString,
    CSM_MassDataParameterStatus,
    CsmMassDataStatus,
    _status,
)


class CsmMassDataTests(unittest.TestCase):
    """覆盖共享核心 Python 绑定的公开接口。"""

    def setUp(self) -> None:
        self.assertEqual(
            CSM_ConfigMassDataParameterCacheSize(4096), CsmMassDataStatus.OK
        )

    # 测试：缓冲区配置与状态查询
    def test_config_and_status(self) -> None:
        self.assertEqual(
            CSM_ConfigMassDataParameterCacheSize(0),
            CsmMassDataStatus.ERR_INVALID_ARG,
        )
        self.assertEqual(
            CSM_ConfigMassDataParameterCacheSize(-1),
            CsmMassDataStatus.ERR_INVALID_ARG,
        )
        self.assertEqual(
            CSM_ConfigMassDataParameterCacheSize(2**32 + 1),
            CsmMassDataStatus.ERR_INVALID_ARG,
        )
        self.assertEqual(
            CSM_ConfigMassDataParameterCacheSize(1024), CsmMassDataStatus.OK
        )
        status, r, w, cache = CSM_MassDataParameterStatus()
        self.assertEqual(status, CsmMassDataStatus.OK)
        self.assertEqual(cache, 1024)
        self.assertEqual(r.size, 0)
        self.assertEqual(w.size, 0)
        self.assertEqual(r.total, 1024)
        self.assertEqual(w.total, 1024)

    def test_config_reset(self) -> None:
        self.assertEqual(
            CSM_ConfigMassDataParameterCacheSize(1024, True), CsmMassDataStatus.OK
        )
        status, arg = CSM_ConvertMassDataToArgument(b"payload")
        self.assertEqual(status, CsmMassDataStatus.OK)
        self.assertIn("Start:0;Size:7", arg)

        self.assertEqual(
            CSM_ConfigMassDataParameterCacheSize(1024, False), CsmMassDataStatus.OK
        )
        status, restored = CSM_ConvertArgumentToMassData(arg)
        self.assertEqual(status, CsmMassDataStatus.OK)
        self.assertEqual(restored, b"payload")

        self.assertEqual(
            CSM_ConfigMassDataParameterCacheSize(1024, True), CsmMassDataStatus.OK
        )
        status, r, w, cache = CSM_MassDataParameterStatus()
        self.assertEqual(status, CsmMassDataStatus.OK)
        self.assertEqual(cache, 1024)
        self.assertEqual((r.start, r.size, r.total), (0, 0, 1024))
        self.assertEqual((w.start, w.size, w.total), (0, 0, 1024))
        status, restored = CSM_ConvertArgumentToMassData(arg)
        self.assertEqual(status, CsmMassDataStatus.OK)
        self.assertEqual(restored, bytes(7))
        status, arg = CSM_ConvertMassDataToArgument(b"abc")
        self.assertEqual(status, CsmMassDataStatus.OK)
        self.assertIn("Start:0;Size:3", arg)

    # 测试：不带数据类型的编码 / 解码往返
    def test_roundtrip_plain(self) -> None:
        source = struct.pack("<8i", 10, 20, 30, 40, 50, 60, 70, 80)
        status, arg = CSM_ConvertMassDataToArgument(source)
        self.assertEqual(status, CsmMassDataStatus.OK)
        self.assertTrue(arg.startswith("<MassData>Start:"),
                        msg=f"unexpected argument: {arg!r}")

        status, restored = CSM_ConvertArgumentToMassData(arg)
        self.assertEqual(status, CsmMassDataStatus.OK)
        self.assertEqual(len(restored), len(source))
        self.assertEqual(restored, source)

    # 测试：带数据类型的编码 / 解码往返
    def test_roundtrip_with_type(self) -> None:
        source = struct.pack("<4d", 1.5, -2.5, 3.5, -4.5)
        status, arg = CSM_ConvertMassDataToArgumentWithDataType(source, "1D DBL")
        self.assertEqual(status, CsmMassDataStatus.OK)
        self.assertIn(";DataType:1D DBL", arg)

        status, dup, dtype = CSM_MassDataDataTypeString(arg)
        self.assertEqual(status, CsmMassDataStatus.OK)
        self.assertEqual(dtype, "1D DBL")
        self.assertEqual(dup, arg)

        status, restored = CSM_ConvertArgumentToMassData(arg)
        self.assertEqual(status, CsmMassDataStatus.OK)
        self.assertEqual(len(restored), len(source))
        self.assertEqual(restored, source)

    def test_simulated_data(self) -> None:
        argument = "<MassData>Sim:Sine;DataType:1D DBL;Amp:2;freq:250;SR:1000;Cnt:4"
        before = CSM_MassDataParameterStatus()
        status, data = CSM_ConvertArgumentToMassData(argument)
        self.assertEqual(status, CsmMassDataStatus.OK)
        self.assertEqual(struct.unpack_from(">I", data)[0], 4)
        for actual, expected in zip(struct.unpack_from(">4d", data, 4), (0, 2, 0, -2)):
            self.assertAlmostEqual(actual, expected)
        status, waveform = CSM_ConvertArgumentToMassData(argument.replace("1D DBL", "Waveform"))
        self.assertEqual((status, len(waveform)), (CsmMassDataStatus.OK, 89))
        self.assertEqual(CSM_ConvertArgumentToMassData("<MassData>Sim:Sine")[0],
                 CsmMassDataStatus.ERR_PARSE)
        self.assertEqual(CSM_MassDataParameterStatus(), before)
        status, data = CSM_ConvertArgumentToMassData("<MassData>Sim:Sine;DataType:Waveform;Cnt:0")
        self.assertEqual((status, len(data)), (CsmMassDataStatus.OK, 57))
        self.assertEqual(struct.unpack_from(">dI", data, 16), (0.001, 0))

    def test_simulated_duplicate_data_type_uses_first(self) -> None:
        for fields in ("DT:1D I32;DataType:1D DBL", "DataType:1D I32;DT:Waveform"):
            with self.subTest(fields=fields):
                status, data = CSM_ConvertArgumentToMassData(
                    f"<MassData>Sim:Ramp;{fields};Start:1;Step:2;Cnt:3")
                self.assertEqual(status, CsmMassDataStatus.OK)
                self.assertEqual(struct.unpack(">I3i", data), (3, 1, 3, 5))

        status, _ = CSM_ConvertArgumentToMassData(
            "<MassData>Sim:Ramp;DT:unknown;DataType:1D I32;Cnt:3")
        self.assertEqual(status, CsmMassDataStatus.ERR_INVALID_ARG)

    def test_simulated_new_waveforms(self) -> None:
        cases = {
            "Triangle": (-1.0, 0.0, 1.0, 0.0),
            "Square": (1.0, 1.0, -1.0, -1.0),
            "Sawtooth": (-1.0, -0.5, 0.0, 0.5),
        }
        for mode, expected in cases.items():
            with self.subTest(mode=mode):
                status, data = CSM_ConvertArgumentToMassData(
                    f"<MassData>Sim:{mode};DT:1D DBL;Freq:1;SR:4;Cnt:4")
                self.assertEqual(status, CsmMassDataStatus.OK)
                self.assertEqual(struct.unpack(">I4d", data), (4, *expected))

        argument = "<MassData>Sim:Noise;DT:1D DBL;Cnt:4;Seed:7;Amp:2;Off:3"
        status, first = CSM_ConvertArgumentToMassData(argument)
        self.assertEqual(status, CsmMassDataStatus.OK)
        self.assertEqual(first[4:12], bytes.fromhex("3fff482f6e800000"))
        self.assertEqual(CSM_ConvertArgumentToMassData(argument), (status, first))

    def test_simulated_integer_ramp_boundaries(self) -> None:
        cases = [
            ("U64", 2**64 - 1, -1),
            ("U64", 2**64 - 1, -(2**63)),
            ("U64", -(2**64 - 1), 2**64 - 1),
            ("I64", -(2**63), 1),
            ("I64", -(2**63), 2**63 + 1),
            ("I64", 2**63 - 1, -(2**64 - 1)),
        ]
        generator = random.Random(23)
        for _ in range(128):
            data_type = generator.choice(("I8", "I16", "I32", "I64", "U8", "U16", "U32", "U64"))
            start = generator.getrandbits(64) * generator.choice((-1, 1))
            step = generator.getrandbits(64) * generator.choice((-1, 1))
            cases.append((data_type, start, step))
        for data_type, start, step in cases:
            signed = data_type.startswith("I")
            bits = int(data_type[1:])
            minimum = -(2**(bits - 1)) if signed else 0
            maximum = 2**(bits - 1) - 1 if signed else 2**bits - 1
            argument = (f"<MassData>Sim:Ramp;DataType:1D {data_type};"
                        f"Start:{start};Step:{step};Cnt:4")
            expected = struct.pack(">I", 4) + b"".join(
                max(minimum, min(maximum, start + index * step)).to_bytes(bits // 8, "big", signed=signed)
                for index in range(4)
            )
            with self.subTest(data_type=data_type, start=start, step=step):
                status, output = CSM_ConvertArgumentToMassData(argument)
                self.assertEqual(status, CsmMassDataStatus.OK)
                self.assertEqual(output, expected)

    # 测试：参数中没有数据类型字段时，解析结果应为空字符串
    def test_datatype_absent(self) -> None:
        payload = bytes([0xAA, 0xBB, 0xCC])
        status, arg = CSM_ConvertMassDataToArgument(payload)
        self.assertEqual(status, CsmMassDataStatus.OK)
        status, dup, dtype = CSM_MassDataDataTypeString(arg)
        self.assertEqual(status, CsmMassDataStatus.OK)
        self.assertEqual(dtype, "")
        self.assertEqual(dup, arg)

    # 测试：解析非法字符串时返回 PARSE 错误
    def test_parse_errors(self) -> None:
        for bad in (
            "garbage",
            "<MassData>Start:abc;Size:1",
            # 超出 64 位无符号整数范围
            "<MassData>Start:18446744073709551616;Size:0",
        ):
            status, data = CSM_ConvertArgumentToMassData(bad)
            self.assertEqual(status, CsmMassDataStatus.ERR_PARSE,
                             msg=f"argument should fail to parse: {bad!r}")
            self.assertEqual(data, b"")

        status, data = CSM_ConvertArgumentToMassData("")
        self.assertEqual((status, data), (CsmMassDataStatus.OK, b""))
        status, argument = CSM_ConvertMassDataToArgument(b"value")
        self.assertEqual(status, CsmMassDataStatus.OK)
        status, data = CSM_ConvertArgumentToMassData(argument + ";other")
        self.assertEqual((status, data), (CsmMassDataStatus.OK, b"value"))

    # 测试：旧参数读取当前位置的数据
    def test_overwritten_argument_reads_current_data(self) -> None:
        # 缓冲区故意设得很小，后续写入会把第一份数据挤掉。
        self.assertEqual(
            CSM_ConfigMassDataParameterCacheSize(32), CsmMassDataStatus.OK
        )
        status, first_arg = CSM_ConvertMassDataToArgument(bytes(range(1, 9)))
        self.assertEqual(status, CsmMassDataStatus.OK)
        status, _filler_arg = CSM_ConvertMassDataToArgument(bytes(range(32)))
        self.assertEqual(status, CsmMassDataStatus.OK)
        status, restored = CSM_ConvertArgumentToMassData(first_arg)
        self.assertEqual(status, CsmMassDataStatus.OK)
        self.assertEqual(restored, bytes(range(24, 32)))

    # 测试：写入数据大于缓冲区容量时返回 CACHE_TOO_SMALL
    def test_cache_too_small(self) -> None:
        self.assertEqual(
            CSM_ConfigMassDataParameterCacheSize(16), CsmMassDataStatus.OK
        )
        status, arg = CSM_ConvertMassDataToArgument(bytes(64))
        self.assertEqual(status, CsmMassDataStatus.ERR_CACHE_TOO_SMALL)
        self.assertEqual(arg, "")

    # 测试：状态查询应当反映最近一次的读 / 写操作
    def test_status_reflects_last_ops(self) -> None:
        self.assertEqual(
            CSM_ConfigMassDataParameterCacheSize(1024), CsmMassDataStatus.OK
        )
        payload = bytes([9, 8, 7, 6, 5])
        status, arg = CSM_ConvertMassDataToArgument(payload)
        self.assertEqual(status, CsmMassDataStatus.OK)
        status, restored = CSM_ConvertArgumentToMassData(arg)
        self.assertEqual(status, CsmMassDataStatus.OK)
        self.assertEqual(restored, payload)

        status, r, w, cache = CSM_MassDataParameterStatus()
        self.assertEqual(status, CsmMassDataStatus.OK)
        self.assertEqual(w.size, len(payload))
        self.assertEqual(r.size, len(payload))
        self.assertEqual(cache, 1024)

    def test_encode_preserves_data_type(self) -> None:
        for data_type in (";", "<", ">", "1D I32;extra"):
            status, arg = CSM_ConvertMassDataToArgumentWithDataType(b"x", data_type)
            self.assertEqual(status, CsmMassDataStatus.OK)
            self.assertTrue(arg.endswith(";DataType:" + data_type))

        too_long = "x" * CSM_MASSDATA_MAX_DATATYPE_LEN
        status, arg = CSM_ConvertMassDataToArgumentWithDataType(b"x", too_long)
        self.assertEqual(status, CsmMassDataStatus.OK)
        self.assertTrue(arg.endswith(too_long))

    def test_unknown_status_is_preserved(self) -> None:
        status = _status(-1234)
        self.assertEqual(int(status), -1234)
        self.assertEqual(status.name, "UNKNOWN_-1234")

    # 测试：编码后的引用字符串长度受 ``CSM_MASSDATA_MAX_ARGUMENT_LEN`` 约束
    def test_argument_length_bound(self) -> None:
        status, arg = CSM_ConvertMassDataToArgument(b"hello world")
        self.assertEqual(status, CsmMassDataStatus.OK)
        # 含末尾 NUL 的等价长度上限校验
        self.assertLess(len(arg) + 1, CSM_MASSDATA_MAX_ARGUMENT_LEN)

    # 测试：类型提取保留输入副本
    def test_data_type_string_invalid(self) -> None:
        status, dup, dtype = CSM_MassDataDataTypeString("garbage")
        self.assertEqual(status, CsmMassDataStatus.OK)
        self.assertEqual(dup, "garbage")
        self.assertEqual(dtype, "")

        status, dup, dtype = CSM_MassDataDataTypeString("prefix DataType:I32;other")
        self.assertEqual((status, dup, dtype),
                 (CsmMassDataStatus.OK, "prefix DataType:I32;other", "I32"))

        status, dup, dtype = CSM_MassDataDataTypeString(None)  # type: ignore[arg-type]
        self.assertEqual(status, CsmMassDataStatus.ERR_INVALID_ARG)
        self.assertEqual(dup, "")
        self.assertEqual(dtype, "")

    # 测试：多线程并发编码 / 解码不会损坏内部状态
    def test_thread_safety(self) -> None:
        self.assertEqual(
            CSM_ConfigMassDataParameterCacheSize(1024 * 1024),
            CsmMassDataStatus.OK,
        )
        errors: list[str] = []
        barrier = threading.Barrier(8)

        def worker(tid: int) -> None:
            barrier.wait()
            for i in range(200):
                payload = struct.pack("<2I", tid, i) * 8  # 64 字节
                status, arg = CSM_ConvertMassDataToArgument(payload)
                if status != CsmMassDataStatus.OK:
                    errors.append(f"encode failed: {status!r}")
                    return
                status, restored = CSM_ConvertArgumentToMassData(arg)
                if status != CsmMassDataStatus.OK:
                    errors.append(f"decode failed: {status!r}")
                    return
                if restored != payload:
                    errors.append(
                        f"data mismatch on tid={tid} i={i}: "
                        f"expected {payload!r}, got {restored!r}"
                    )
                    return

        threads = [threading.Thread(target=worker, args=(t,)) for t in range(8)]
        for t in threads:
            t.start()
        for t in threads:
            t.join()
        self.assertEqual(errors, [], msg="\n".join(errors))


    # 测试：超长数字串应被快速拒绝（不构造任意精度大整数）
    def test_parse_long_digit_run_rejected_fast(self) -> None:
        bad = "<MassData>Start:" + ("9" * 1_000_000) + ";Size:0"
        status, data = CSM_ConvertArgumentToMassData(bad)
        self.assertEqual(status, CsmMassDataStatus.ERR_PARSE)
        self.assertEqual(data, b"")

    def test_parse_long_data_type(self) -> None:
        too_long = "x" * CSM_MASSDATA_MAX_DATATYPE_LEN
        arg = f"<MassData>Start:0;Size:0;DataType:{too_long}"
        status, dup, dtype = CSM_MassDataDataTypeString(arg)
        self.assertEqual(status, CsmMassDataStatus.OK)
        self.assertEqual(dup, arg)
        self.assertEqual(dtype, too_long)

    def test_decode_rejects_size_above_core_limit(self) -> None:
        status, data = CSM_ConvertArgumentToMassData(
            "<MassData>Start:0;Size:1073741825"
        )
        self.assertEqual(status, CsmMassDataStatus.ERR_CACHE_TOO_SMALL)
        self.assertEqual(data, b"")

    # 测试：传入 ``memoryview`` / ``bytearray`` 时不会被多余拷贝破坏数据
    def test_accepts_bytearray_and_memoryview(self) -> None:
        ba = bytearray(b"hello world")
        status, arg = CSM_ConvertMassDataToArgument(ba)
        self.assertEqual(status, CsmMassDataStatus.OK)
        status, restored = CSM_ConvertArgumentToMassData(arg)
        self.assertEqual(status, CsmMassDataStatus.OK)
        self.assertEqual(restored, bytes(ba))

        mv = memoryview(b"another payload")
        status, arg = CSM_ConvertMassDataToArgument(mv)
        self.assertEqual(status, CsmMassDataStatus.OK)
        status, restored = CSM_ConvertArgumentToMassData(arg)
        self.assertEqual(status, CsmMassDataStatus.OK)
        self.assertEqual(restored, bytes(mv))

        reversed_view = memoryview(b"abcdef")[::-1]
        status, arg = CSM_ConvertMassDataToArgument(reversed_view)
        self.assertEqual(status, CsmMassDataStatus.OK)
        status, restored = CSM_ConvertArgumentToMassData(arg)
        self.assertEqual(status, CsmMassDataStatus.OK)
        self.assertEqual(restored, b"fedcba")

    # 测试：超出容量的 Size 不触发按 Size 的预分配
    def test_oversized_argument_does_not_allocate(self) -> None:
        import tracemalloc

        argument = "<MassData>Start:0;Size:268435456"
        tracemalloc.start()
        try:
            status, data = CSM_ConvertArgumentToMassData(argument)
            _, peak = tracemalloc.get_traced_memory()
        finally:
            tracemalloc.stop()
        self.assertEqual(status, CsmMassDataStatus.ERR_INVALID_ARG)
        self.assertEqual(data, b"")
        self.assertLess(peak, 16 * 1024 * 1024)

    # 测试：有效的大块数据仍可读取
    def test_large_valid_argument_roundtrip(self) -> None:
        self.assertEqual(
            CSM_ConfigMassDataParameterCacheSize(8 * 1024 * 1024), CsmMassDataStatus.OK
        )
        payload = bytes(range(256)) * (4 * 1024 * 1024 // 256)
        status, arg = CSM_ConvertMassDataToArgument(payload)
        self.assertEqual(status, CsmMassDataStatus.OK)
        status, restored = CSM_ConvertArgumentToMassData(arg)
        self.assertEqual(status, CsmMassDataStatus.OK)
        self.assertEqual(restored, payload)


if __name__ == "__main__":
    unittest.main(verbosity=2)
