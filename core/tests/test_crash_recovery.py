#!/usr/bin/env python3
import argparse
import os
import pathlib
import shutil
import struct
import subprocess
import sys
import tempfile
import time


class _TempDir:
    def __init__(self, prefix: str) -> None:
        self.prefix = prefix
        self.path = None

    def __enter__(self) -> pathlib.Path:
        self.path = pathlib.Path(tempfile.mkdtemp(prefix=self.prefix))
        return self.path

    def __exit__(self, exc_type, exc, tb) -> bool:
        if self.path is not None:
            shutil.rmtree(self.path, ignore_errors=True)
        return False


def build_payload(iteration: int, size: int) -> bytes:
    header = struct.pack("<Q", iteration)
    block = bytes(((i + iteration) & 0xFF) for i in range(4096))
    body = (block * ((size - 8 + len(block) - 1) // len(block)))[: size - 8]
    return header + body


def wait_for(path: pathlib.Path, timeout: float) -> None:
    deadline = time.monotonic() + timeout
    while not path.exists():
        if time.monotonic() > deadline:
            raise TimeoutError(f"timed out waiting for {path}")
        time.sleep(0.005)


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("--library", required=True)
    parser.add_argument("--python-worker", required=True)
    args = parser.parse_args()

    with _TempDir(prefix="csm-crash-") as directory:
        runtime = directory / "runtime"
        runtime.mkdir(mode=0o700)
        os.environ["CSM_MASSDATA_LIBRARY"] = str(pathlib.Path(args.library).resolve())
        os.environ["CSM_MASSDATA_RUNTIME_DIR"] = str(runtime)
        os.environ["CSM_MASSDATA_ARENA"] = f"crash-test-{os.getpid()}"
        root = pathlib.Path(__file__).resolve().parents[2]
        sys.path.insert(0, str(root / "example" / "5. multi-language" / "python"))
        import csm_massdata  # noqa: E402

        capacity = 16 * 1024 * 1024
        payload_size = 8 * 1024 * 1024
        assert csm_massdata.CSM_ConfigMassDataParameterCacheSize(capacity) == 0

        for round_index in range(12):
            for stale in (directory / "latest.arg", directory / "latest.arg.tmp"):
                if stale.exists():
                    stale.unlink()
            writer = subprocess.Popen(
                [sys.executable, args.python_worker, str(directory), str(payload_size)],
                env=os.environ.copy(),
                stdout=subprocess.PIPE,
                stderr=subprocess.PIPE,
                text=True,
            )
            try:
                wait_for(directory / "latest.arg", 20.0)
                time.sleep(0.03)
                writer.kill()
                writer.wait(timeout=10)
            finally:
                if writer.poll() is None:
                    writer.kill()
                    writer.wait()

            latest = (directory / "latest.arg").read_text(encoding="ascii")
            status, restored = csm_massdata.CSM_ConvertArgumentToMassData(latest)
            if status == csm_massdata.CsmMassDataStatus.OK:
                if len(restored) != payload_size:
                    raise AssertionError(f"round {round_index}: wrong size")
                iteration = struct.unpack("<Q", restored[:8])[0]
                expected = build_payload(iteration, payload_size)
                if restored != expected:
                    raise AssertionError(f"round {round_index}: corrupt data returned")
            elif status not in (
                csm_massdata.CsmMassDataStatus.ERR_OVERWRITTEN,
                csm_massdata.CsmMassDataStatus.ERR_IO,
            ):
                raise AssertionError(f"round {round_index}: unexpected status {status}")

            marker = struct.pack("<Q", 0xFFFFFFFFFFFFFFFF) + b"after-crash"
            status, argument = csm_massdata.CSM_ConvertMassDataToArgument(marker)
            if status != csm_massdata.CsmMassDataStatus.OK:
                raise AssertionError(f"round {round_index}: recovery write failed: {status}")
            status, restored = csm_massdata.CSM_ConvertArgumentToMassData(argument)
            if status != csm_massdata.CsmMassDataStatus.OK or restored != marker:
                raise AssertionError(f"round {round_index}: recovered read failed: {status}")
            print(f"round {round_index}: writer killed and arena recovered")
    return 0


if __name__ == "__main__":
    sys.exit(main())
