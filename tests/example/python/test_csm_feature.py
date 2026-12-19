#!/usr/bin/env python3
"""验证 csm_feature.py 的正弦波生成、MassData 写入与验证功能。"""

from __future__ import annotations

import io
import math
import os
import pathlib
import sys
from contextlib import redirect_stdout

ROOT = pathlib.Path(__file__).resolve().parents[3]
sys.path.insert(0, str(ROOT / "example" / "5. multi-language" / "python"))

os.environ.setdefault("CSM_MASSDATA_ARENA", f"csm-feature-python-test-{os.getpid()}")

from csm_feature import (  # noqa: E402
    MIN_SAMPLES,
    RESULT_COUNT,
    SINE_DATA_TYPE,
    CsmFeatureError,
    generate_sine_massdata,
    main,
    verify_sine_massdata,
)


def normalized_phase_difference(left: float, right: float) -> float:
    diff = (left - right + math.pi) % (2.0 * math.pi)
    if diff < 0.0:
        diff += 2.0 * math.pi
    return abs(diff - math.pi)


def check_case(sample_count: int, sample_rate: float, frequency: float,
               amplitude: float, offset: float, phase: float) -> None:
    argument = generate_sine_massdata(
        sample_count, sample_rate, frequency, amplitude, offset, phase)
    if f";DataType:{SINE_DATA_TYPE}" not in argument:
        raise AssertionError("生成参数缺少 DataType")
    result = verify_sine_massdata(argument, sample_rate)
    if len(result) != RESULT_COUNT:
        raise AssertionError(f"验证结果数量错误：{result}")
    got_amplitude, got_frequency, got_phase, got_offset, residual = result
    if abs(got_amplitude - amplitude) > 1e-6:
        raise AssertionError(f"amplitude mismatch: {result}")
    if abs(got_frequency - frequency) > 1e-6:
        raise AssertionError(f"frequency mismatch: {result}")
    if abs(got_offset - offset) > 1e-6:
        raise AssertionError(f"offset mismatch: {result}")
    if normalized_phase_difference(got_phase, phase) > 1e-6:
        raise AssertionError(f"phase mismatch: {result}")
    if residual > 1e-6:
        raise AssertionError(f"residual too large: {result}")


def check_cli() -> None:
    generate_output = io.StringIO()
    with redirect_stdout(generate_output):
        status = main(["generate", "64", "1000.0", "20.0", "1.0", "0.0", "0.0"])
    if status != 0:
        raise AssertionError(f"CLI generate 应成功：{status}")
    argument = generate_output.getvalue()
    if not argument.startswith("<MassData>") or f";DataType:{SINE_DATA_TYPE}" not in argument:
        raise AssertionError(f"CLI generate 输出错误：{argument}")

    verify_output = io.StringIO()
    with redirect_stdout(verify_output):
        status = main(["verify", argument, "1000.0"])
    if status != 0:
        raise AssertionError(f"CLI verify 应成功：{status}")
    values = [float(value) for value in verify_output.getvalue().split()]
    if len(values) != RESULT_COUNT:
        raise AssertionError(f"CLI verify 输出数量错误：{values}")


def main_entry() -> int:
    check_case(512, 1000.0, 37.5, 2.25, -0.75, 0.4)
    check_case(256, 1000.0, 50.0, 1.5, 0.25, -0.6)
    check_case(MIN_SAMPLES, 1000.0, 100.0, 1.0, 0.0, 0.3)
    check_cli()
    try:
        generate_sine_massdata(3, 1000.0, 50.0, 1.0, 0.0, 0.0)
    except CsmFeatureError:
        pass
    else:
        raise AssertionError("sample_count < MIN_SAMPLES 应报错")
    print("test_csm_feature passed")
    return 0


if __name__ == "__main__":
    raise SystemExit(main_entry())
