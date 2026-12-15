#!/usr/bin/env python3
import argparse
import ctypes
import os
import pathlib
import subprocess
import sys
import tempfile
import time


def wait_for(path: pathlib.Path, timeout: float) -> None:
    deadline = time.monotonic() + timeout
    while not path.exists():
        if time.monotonic() > deadline:
            raise TimeoutError(f"timed out waiting for {path}")
        time.sleep(0.02)


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("--library", default=os.environ.get("CSM_MASSDATA_LIBRARY"))
    parser.add_argument("--native", default=os.environ.get("CSM_FEATURE_LIBRARY"))
    parser.add_argument("--csharp-demo", default=os.environ.get("CSM_CSHARP_DEMO"))
    args = parser.parse_args()
    if not args.library or not args.native or not args.csharp_demo:
        parser.error("provide --library, --native and --csharp-demo")
    root = pathlib.Path(__file__).resolve().parents[2]
    library = str(pathlib.Path(args.library).resolve())
    native = str(pathlib.Path(args.native).resolve())
    demo_dll = str(pathlib.Path(args.csharp_demo).resolve())
    example_dir = root / "example" / "5. multi-language"
    python_example = example_dir / "python" / "csm_feature.py"

    os.environ["CSM_MASSDATA_LIBRARY"] = library
    os.environ["CSM_MASSDATA_ARENA"] = f"examples-test-{os.getpid()}"
    sys.path.insert(0, str(example_dir / "python"))
    import csm_feature  # noqa: E402

    feature = ctypes.CDLL(native)
    feature.csm_feature_write.argtypes = [
        ctypes.c_void_p, ctypes.c_int32, ctypes.c_void_p, ctypes.c_int32]
    feature.csm_feature_write.restype = ctypes.c_int32
    feature.csm_feature_size.argtypes = [
        ctypes.c_char_p, ctypes.POINTER(ctypes.c_int32)]
    feature.csm_feature_size.restype = ctypes.c_int32
    feature.csm_feature_read.argtypes = [
        ctypes.c_char_p, ctypes.c_void_p, ctypes.c_int32,
        ctypes.POINTER(ctypes.c_int32)]
    feature.csm_feature_read.restype = ctypes.c_int32

    payload = b"native feature -> python"
    out = ctypes.create_string_buffer(256)
    assert feature.csm_feature_write(payload, len(payload), out, len(out)) == 0
    argument = out.value.decode()
    assert csm_feature.read_bytes(argument) == payload
    argument = csm_feature.write_bytes(b"python -> native")
    size = ctypes.c_int32()
    assert feature.csm_feature_size(argument.encode(), ctypes.byref(size)) == 0
    in_buffer = ctypes.create_string_buffer(size.value)
    copied = ctypes.c_int32()
    assert feature.csm_feature_read(
        argument.encode(), in_buffer, len(in_buffer), ctypes.byref(copied)) == 0
    assert in_buffer.raw[:copied.value] == b"python -> native"
    print("native feature <-> Python passed")

    env = os.environ.copy()
    demo = ["dotnet", demo_dll]
    with tempfile.TemporaryDirectory(prefix="csm-example-") as tmp:
        directory = pathlib.Path(tmp)

        argument_file = directory / "csharp.arg"
        done_file = directory / "csharp.done"
        writer = subprocess.Popen(
            demo + ["write-hold", str(argument_file), str(done_file), "C# to Python"],
            env=env)
        try:
            wait_for(argument_file, 20.0)
            assert csm_feature.read_text(argument_file.read_text("ascii")) == "C# to Python"
            done_file.write_text("ok", encoding="ascii")
            assert writer.wait(timeout=20) == 0
        finally:
            if writer.poll() is None:
                writer.kill()
                writer.wait()
        print("C# -> Python passed")

        argument_file = directory / "python.arg"
        done_file = directory / "python.done"
        writer = subprocess.Popen(
            [sys.executable, str(python_example), "write-hold",
             str(argument_file), str(done_file), "Python to C#"],
            env=env)
        try:
            wait_for(argument_file, 20.0)
            result = subprocess.run(
                demo + ["read", str(argument_file)],
                env=env, check=True, capture_output=True, text=True, timeout=20)
            assert result.stdout.strip() == "Python to C#", result.stdout
            done_file.write_text("ok", encoding="ascii")
            assert writer.wait(timeout=20) == 0
        finally:
            if writer.poll() is None:
                writer.kill()
                writer.wait()
        print("Python -> C# passed")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
