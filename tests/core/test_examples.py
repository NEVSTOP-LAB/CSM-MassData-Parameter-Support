#!/usr/bin/env python3
"""验证 C、C#、Python 示例的正弦波 MassData 生成、解析与跨语言互操作。"""

from __future__ import annotations

import argparse
import ctypes
import math
import os
import pathlib
import struct
import subprocess
import sys
import tempfile

ROOT = pathlib.Path(__file__).resolve().parents[2]
EXAMPLE_DIR = ROOT / "example" / "5. multi-language"
PYTHON_DIR = EXAMPLE_DIR / "python"

DEFAULT_CASE = (512, 1000.0, 37.5, 2.25, -0.75, 0.4)


def normalized_phase_difference(left: float, right: float) -> float:
    diff = (left - right + math.pi) % (2.0 * math.pi)
    if diff < 0.0:
        diff += 2.0 * math.pi
    return abs(diff - math.pi)


def check_parameters(result, expected, label: str) -> None:
    sample_count, sample_rate, frequency, amplitude, offset, phase = expected
    del sample_count, sample_rate
    got_amplitude, got_frequency, got_phase, got_offset, residual = result
    if abs(got_amplitude - amplitude) > 1e-6:
        raise AssertionError(f"{label}: amplitude mismatch {result}")
    if abs(got_frequency - frequency) > 1e-6:
        raise AssertionError(f"{label}: frequency mismatch {result}")
    if abs(got_offset - offset) > 1e-6:
        raise AssertionError(f"{label}: offset mismatch {result}")
    if normalized_phase_difference(got_phase, phase) > 1e-6:
        raise AssertionError(f"{label}: phase mismatch {result}")
    if residual > 1e-6:
        raise AssertionError(f"{label}: residual too large {result}")


def load_native(path: pathlib.Path):
    if hasattr(os, "add_dll_directory"):
        os.add_dll_directory(str(path.parent))
    native = ctypes.CDLL(str(path))
    native.csm_feature_generate_sine.argtypes = [
        ctypes.c_int32,
        ctypes.c_double,
        ctypes.c_double,
        ctypes.c_double,
        ctypes.c_double,
        ctypes.c_double,
        ctypes.c_void_p,
        ctypes.c_int32,
    ]
    native.csm_feature_generate_sine.restype = ctypes.c_int32
    native.csm_feature_verify_sine.argtypes = [
        ctypes.c_char_p,
        ctypes.c_double,
        ctypes.POINTER(ctypes.c_double),
        ctypes.POINTER(ctypes.c_double),
        ctypes.POINTER(ctypes.c_double),
        ctypes.POINTER(ctypes.c_double),
        ctypes.POINTER(ctypes.c_double),
    ]
    native.csm_feature_verify_sine.restype = ctypes.c_int32
    return native


def native_generate(native, case) -> str:
    sample_count, sample_rate, frequency, amplitude, offset, phase = case
    argument = ctypes.create_string_buffer(256)
    status = native.csm_feature_generate_sine(
        sample_count,
        sample_rate,
        frequency,
        amplitude,
        offset,
        phase,
        ctypes.cast(argument, ctypes.c_void_p),
        len(argument),
    )
    if status != 0:
        raise AssertionError(f"native generate failed: {status}")
    return argument.value.decode("utf-8")


def native_verify(native, argument: str, sample_rate: float):
    values = [ctypes.c_double() for _ in range(5)]
    status = native.csm_feature_verify_sine(
        argument.encode("utf-8"),
        sample_rate,
        *[ctypes.byref(value) for value in values],
    )
    if status != 0:
        raise AssertionError(f"native verify failed: {status}")
    return [value.value for value in values]


def csharp_command(path: pathlib.Path, arguments: list[str]) -> list[str]:
    if path.suffix.lower() == ".dll":
        return ["dotnet", str(path), *arguments]
    return [str(path), *arguments]


def run_csharp(command: list[str], env: dict[str, str]) -> str:
    result = subprocess.run(
        command,
        env=env,
        check=False,
        capture_output=True,
        encoding="utf-8",
        errors="replace",
        timeout=30,
    )
    if result.returncode != 0:
        raise AssertionError(
            f"C# test failed ({result.returncode}): {result.stdout}\n{result.stderr}"
        )
    return result.stdout


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("--library", default=os.environ.get("CSM_MASSDATA_LIBRARY"))
    parser.add_argument("--native", default=os.environ.get("CSM_FEATURE_LIBRARY"))
    parser.add_argument("--csharp-test", default=os.environ.get("CSM_CSHARP_TEST"))
    args = parser.parse_args()
    if not args.library or not args.native or not args.csharp_test:
        parser.error("provide --library, --native and --csharp-test")

    library = pathlib.Path(args.library).resolve()
    native_path = pathlib.Path(args.native).resolve()
    csharp_test = pathlib.Path(args.csharp_test).resolve()

    os.environ["CSM_MASSDATA_LIBRARY"] = str(library)
    os.environ["CSM_MASSDATA_ARENA"] = f"examples-test-{os.getpid()}"
    sys.path.insert(0, str(PYTHON_DIR))
    sys.path.insert(0, str(ROOT / "core" / "tests" / "python"))
    import csm_feature  # noqa: E402
    import csm_massdata  # noqa: E402

    expected = DEFAULT_CASE
    sample_count, sample_rate, frequency, amplitude, offset, phase = expected
    samples = [offset + amplitude * math.sin(2.0 * math.pi * frequency * index /
                                            sample_rate + phase)
               for index in range(sample_count)]
    labview_data = struct.pack(f">i{sample_count}d", sample_count, *samples)

    def check_labview_bytes(argument: str, label: str) -> None:
        status, data = csm_massdata.CSM_ConvertArgumentToMassData(argument)
        if status != 0 or len(data) != len(labview_data):
            raise AssertionError(f"{label}: wrong flattened data size: {status}, {len(data)}")
        if data[:4] != struct.pack(">i", sample_count):
            raise AssertionError(f"{label}: wrong LabVIEW array header")
        values = struct.unpack_from(f">{sample_count}d", data, 4)
        if any(abs(actual - reference) > 1e-12 for actual, reference in zip(values, samples)):
            raise AssertionError(f"{label}: wrong LabVIEW DBL data")

    status, labview_argument = csm_massdata.CSM_ConvertMassDataToArgumentWithDataType(
        labview_data, "1D DBL")
    if status != 0:
        raise AssertionError(f"LabVIEW fixture write failed: {status}")

    # Python 自测
    python_argument = csm_feature.generate_sine_massdata(*expected)
    check_labview_bytes(python_argument, "Python")
    if ";DataType:1D DBL" not in python_argument:
        raise AssertionError("Python 生成的参数缺少 DataType")
    check_parameters(
        csm_feature.verify_sine_massdata(python_argument, sample_rate),
        expected,
        "Python self",
    )
    print("Python self passed")

    plain_python_argument = python_argument.replace(";DataType:1D DBL", "")
    check_parameters(
        csm_feature.verify_sine_massdata(plain_python_argument, sample_rate),
        expected,
        "Python plain",
    )
    print("Python plain parameter passed")
    check_parameters(csm_feature.verify_sine_massdata(labview_argument, sample_rate),
                     expected, "LabVIEW -> Python")

    # 原生 DLL 自测与跨语言
    native = load_native(native_path)
    native_argument = native_generate(native, expected)
    check_labview_bytes(native_argument, "native")
    check_parameters(native_verify(native, native_argument, sample_rate), expected,
                     "native self")
    check_parameters(
        csm_feature.verify_sine_massdata(native_argument, sample_rate),
        expected,
        "native -> Python",
    )
    check_parameters(
        native_verify(native, python_argument, sample_rate),
        expected,
        "Python -> native",
    )
    check_parameters(
        native_verify(native, plain_python_argument, sample_rate),
        expected,
        "Python plain -> native",
    )
    check_parameters(native_verify(native, labview_argument, sample_rate),
                     expected, "LabVIEW -> native")
    print("Python <-> native passed")

    env = os.environ.copy()
    env["CSM_MASSDATA_LIBRARY"] = str(library)
    env["CSM_MASSDATA_ARENA"] = os.environ["CSM_MASSDATA_ARENA"]
    csharp_base = csharp_command(csharp_test, [])

    # C# 自测
    output = run_csharp(csharp_base, env)
    if "CsmFeature test passed" not in output:
        raise AssertionError(f"C# self test unexpected output: {output!r}")
    print("C# self passed")

    with tempfile.TemporaryDirectory(prefix="csm-example-sine-") as temp_dir:
        directory = pathlib.Path(temp_dir)

        argument_file = directory / "python.arg"
        argument_file.write_text(python_argument, encoding="ascii")
        run_csharp(
            csharp_base + ["verify", str(argument_file), repr(sample_rate)],
            env,
        )
        print("Python -> C# passed")

        argument_file = directory / "plain-python.arg"
        argument_file.write_text(plain_python_argument, encoding="ascii")
        run_csharp(
            csharp_base + ["verify", str(argument_file), repr(sample_rate)],
            env,
        )
        print("Python plain -> C# passed")

        argument_file = directory / "native.arg"
        argument_file.write_text(native_argument, encoding="ascii")
        run_csharp(
            csharp_base + ["verify", str(argument_file), repr(sample_rate)],
            env,
        )
        print("native -> C# passed")

        argument_file = directory / "labview.arg"
        argument_file.write_text(labview_argument, encoding="ascii")
        output = run_csharp(csharp_base + ["verify", str(argument_file), repr(sample_rate)], env)
        check_parameters([float(value) for value in output.strip().split(",")],
                 expected, "LabVIEW -> C#")

        argument_file = directory / "csharp.arg"
        run_csharp(
            csharp_base
            + [
                "generate",
                str(argument_file),
                str(sample_count),
                repr(sample_rate),
                repr(frequency),
                repr(amplitude),
                repr(offset),
                repr(phase),
            ],
            env,
        )
        csharp_argument = argument_file.read_text(encoding="ascii")
        check_labview_bytes(csharp_argument, "C#")
        check_parameters(
            csm_feature.verify_sine_massdata(csharp_argument, sample_rate),
            expected,
            "C# -> Python",
        )
        print("C# -> Python passed")
        check_parameters(
            native_verify(native, csharp_argument, sample_rate),
            expected,
            "C# -> native",
        )
        print("C# -> native passed")

        for invalid_data in (struct.pack(">i", sample_count - 1) + labview_data[4:],
                             labview_data[:-1], struct.pack(">i", -1) + labview_data[4:]):
            status, invalid_argument = csm_massdata.CSM_ConvertMassDataToArgument(invalid_data)
            if status != 0:
                raise AssertionError(f"invalid fixture write failed: {status}")
            try:
                csm_feature.verify_sine_massdata(invalid_argument, sample_rate)
            except csm_feature.CsmFeatureError as error:
                if error.status != csm_feature.CSM_MASSDATA_ERR_PARSE:
                    raise
            else:
                raise AssertionError("Python accepted invalid flattened array")
            output_values = [ctypes.c_double() for _ in range(5)]
            if native.csm_feature_verify_sine(
                    invalid_argument.encode("ascii"), sample_rate,
                    *[ctypes.byref(value) for value in output_values]) != -3:
                raise AssertionError("native accepted invalid flattened array")
            argument_file.write_text(invalid_argument, encoding="ascii")
            result = subprocess.run(
                csharp_base + ["verify", str(argument_file), repr(sample_rate)],
                env=env, capture_output=True, encoding="utf-8", errors="replace", timeout=30)
            if result.returncode == 0 or "CsmFeatureException status=-3:" not in result.stderr:
                raise AssertionError(f"C# did not reject invalid flattened array: {result.stderr}")

    return 0


if __name__ == "__main__":
    raise SystemExit(main())
