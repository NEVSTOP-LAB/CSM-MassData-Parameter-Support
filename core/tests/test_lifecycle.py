#!/usr/bin/env python3
"""区域生命周期、锁与控制记录的回归测试。

每个用例在独立子进程中运行，使用独立运行目录和区域名。
"""

import argparse
import ctypes
import os
import pathlib
import shutil
import struct
import subprocess
import sys
import tempfile
import time
import zlib

FNV_OFFSET = 1469598103934665603
FNV_PRIME = 1099511628211
SLOT_SIZE = 512
ACTIVE_OFFSET = 1024
HEADER_CRC_OFFSET = 232
ERR_OVERWRITTEN = -4
ERR_IO = -7
ERR_ARENA_NAME = -9


def arena_leaf(name: str) -> str:
    value = FNV_OFFSET
    for byte in name.encode("utf-8"):
        value ^= byte
        value = (value * FNV_PRIME) & 0xFFFFFFFFFFFFFFFF
    return f"{value:016x}"


def load_core(library: str) -> ctypes.CDLL:
    core = ctypes.CDLL(library)
    core.CSM_ConfigMassDataParameterCacheSize.argtypes = [ctypes.c_size_t]
    core.CSM_ConfigMassDataParameterCacheSize.restype = ctypes.c_int
    core.CSM_ConvertMassDataToArgument.argtypes = [
        ctypes.c_void_p, ctypes.c_size_t, ctypes.c_char_p, ctypes.c_size_t]
    core.CSM_ConvertMassDataToArgument.restype = ctypes.c_int
    core.CSM_ConvertArgumentToMassData.argtypes = [
        ctypes.c_char_p, ctypes.c_void_p, ctypes.c_size_t, ctypes.POINTER(ctypes.c_size_t)]
    core.CSM_ConvertArgumentToMassData.restype = ctypes.c_int
    return core


def write(core: ctypes.CDLL, payload: bytes) -> bytes:
    argument = ctypes.create_string_buffer(256)
    status = core.CSM_ConvertMassDataToArgument(payload, len(payload), argument, 256)
    if status != 0:
        raise AssertionError(f"write failed: {status}")
    return argument.value


def read(core: ctypes.CDLL, argument: bytes, capacity: int = 1 << 16):
    buffer = ctypes.create_string_buffer(capacity)
    size = ctypes.c_size_t()
    status = core.CSM_ConvertArgumentToMassData(argument, buffer, capacity, ctypes.byref(size))
    return status, buffer.raw[: size.value] if status == 0 else b""


def control_path() -> pathlib.Path:
    root = pathlib.Path(os.environ["CSM_MASSDATA_RUNTIME_DIR"])
    return root / arena_leaf(os.environ["CSM_MASSDATA_ARENA"]) / "control.bin"


def read_slots():
    raw = control_path().read_bytes()
    active = struct.unpack_from("<I", raw, ACTIVE_OFFSET)[0]
    slots = [bytearray(raw[i * SLOT_SIZE:(i + 1) * SLOT_SIZE]) for i in range(2)]
    return active, slots


def slot_seq(slot: bytearray) -> int:
    return struct.unpack_from("<I", slot, 12)[0]


# --------------------------------------------------------------------------
# 子进程用例
# --------------------------------------------------------------------------

def child_config_status(library: str, expected: int) -> int:
    status = load_core(library).CSM_ConfigMassDataParameterCacheSize(4096)
    if status != expected:
        print(f"status {status}, expected {expected}")
        return 1
    return 0


def child_recovery(library: str) -> int:
    core = load_core(library)
    if core.CSM_ConfigMassDataParameterCacheSize(4096) != 0:
        return 2
    payloads = [bytes([index + 1]) * 1000 for index in range(3)]
    arguments = [write(core, payload) for payload in payloads]
    active, slots = read_slots()
    header = slots[active]
    write_total = struct.unpack_from("<Q", header, 32)[0]
    struct.pack_into("<I", header, 8, 1)
    struct.pack_into("<I", header, 12, slot_seq(header) + 1)
    struct.pack_into("<Q", header, 48, write_total)
    struct.pack_into("<Q", header, 56, 2000)
    struct.pack_into("<I", header, HEADER_CRC_OFFSET, zlib.crc32(bytes(header[:HEADER_CRC_OFFSET])))
    with open(control_path(), "r+b") as control:
        control.seek(active * SLOT_SIZE)
        control.write(bytes(header))
    expected = [(ERR_OVERWRITTEN, b""), (0, payloads[1]), (0, payloads[2])]
    actual = [read(core, argument) for argument in arguments]
    if actual != expected:
        print("recovery result", [status for status, _ in actual])
        return 1
    return 0


def child_control_seq(library: str) -> int:
    core = load_core(library)
    if core.CSM_ConfigMassDataParameterCacheSize(4096) != 0:
        return 2
    write(core, b"x" * 16)
    active, slots = read_slots()
    committed = slot_seq(slots[active])
    pending = slot_seq(slots[1 - active])
    if committed != pending + 1:
        print(f"committed seq {committed}, pending seq {pending}")
        return 1
    return 0


def child_writer_latency(library: str, worker: str, directory: str) -> int:
    core = load_core(library)
    if core.CSM_ConfigMassDataParameterCacheSize(1 << 20) != 0:
        return 2
    ready = pathlib.Path(directory) / "load.ready"
    load = subprocess.Popen([worker, "load", directory, "8", "8"])
    try:
        deadline = time.monotonic() + 20
        while not ready.exists():
            if time.monotonic() > deadline or load.poll() is not None:
                print("load worker did not start")
                return 3
            time.sleep(0.01)
        time.sleep(0.5)
        worst = 0.0
        for _ in range(5):
            started = time.monotonic()
            write(core, b"w" * 64)
            worst = max(worst, time.monotonic() - started)
        print(f"worst writer latency under reader load: {worst:.3f}s")
        if load.wait(timeout=30) != 0:
            print(f"load worker failed: {load.returncode}")
            return 4
        return 0 if worst < 2.0 else 1
    finally:
        if load.poll() is None:
            load.kill()
            load.wait()


def child_fork(library: str) -> int:
    core = load_core(library)
    if core.CSM_ConfigMassDataParameterCacheSize(4096) != 0:
        return 2
    payload = b"fork-shared" * 8
    argument = write(core, payload)
    pid = os.fork()
    if pid == 0:
        status, restored = read(core, argument)
        child_argument = write(core, b"from-child")
        sys.stdout.write(f"child-read {status}\n")
        sys.stdout.flush()
        code = 0 if status == 0 and restored == payload and child_argument else 1
        sys.exit(code)
    _, wait_status = os.waitpid(pid, 0)
    if os.waitstatus_to_exitcode(wait_status) != 0:
        print("forked child could not read inherited arena")
        return 1
    status, restored = read(core, argument)
    if status != 0 or restored != payload:
        print(f"parent read after child exit: {status}")
        return 1
    probe = subprocess.run(
        [sys.executable, __file__, "--child", "read-argument", "--library", library,
         "--argument", argument.decode("ascii")],
        env=os.environ.copy(), capture_output=True, text=True)
    if probe.returncode != 0:
        print("new participant lost arena after forked child exit:", probe.stdout, probe.stderr)
        return 1
    return 0


def child_read_argument(library: str, argument: str) -> int:
    status, _ = read(load_core(library), argument.encode("ascii"))
    print(f"read status {status}")
    return 0 if status == 0 else 1


# --------------------------------------------------------------------------
# 父进程用例
# --------------------------------------------------------------------------

def run_child(args, case: str, name: str, runtime: pathlib.Path, *extra: str,
              env_update=None) -> subprocess.CompletedProcess:
    env = os.environ.copy()
    env["CSM_MASSDATA_ARENA"] = name
    env["CSM_MASSDATA_RUNTIME_DIR"] = str(runtime)
    if env_update:
        env.update(env_update)
    return subprocess.run(
        [sys.executable, __file__, "--child", case, "--library", args.library,
         "--worker", args.worker, *extra],
        env=env, capture_output=True, text=True, timeout=120)


def expect_ok(result: subprocess.CompletedProcess, label: str) -> None:
    if result.returncode != 0:
        raise AssertionError(f"{label} failed ({result.returncode}): {result.stdout}{result.stderr}")
    print(f"{label}: ok {result.stdout.strip()}")


def test_environment_limits(args, runtime: pathlib.Path) -> None:
    long_name = "n" * 200
    expect_ok(run_child(args, "config-status", long_name, runtime, "--expected", str(ERR_ARENA_NAME)),
              "overlong arena name is rejected")
    if sys.platform.startswith("win"):
        long_runtime = "C:\\" + "r" * 1100
    else:
        long_runtime = "/" + "r" * 1100
    expect_ok(run_child(args, "config-status", "long-runtime", runtime, "--expected", str(ERR_IO),
                        env_update={"CSM_MASSDATA_RUNTIME_DIR": long_runtime}),
              "overlong runtime directory is rejected")


def test_exit_cleanup(args, runtime: pathlib.Path) -> None:
    name = f"exit-cleanup-{os.getpid()}"
    env = os.environ.copy()
    env["CSM_MASSDATA_ARENA"] = name
    env["CSM_MASSDATA_RUNTIME_DIR"] = str(runtime)
    result = subprocess.run([args.worker, "once"], env=env, capture_output=True, text=True)
    if result.returncode != 0:
        raise AssertionError(f"worker failed: {result.stderr}")
    leaf = runtime / arena_leaf(name)
    if leaf.exists():
        raise AssertionError(f"arena directory left after last participant exit: "
                             f"{sorted(p.name for p in leaf.iterdir())}")
    print("last participant removes arena directory: ok")


class _HeldLock:
    """按核心的方式打开并独占锁定一个锁文件，允许持有期间删除。"""

    def __init__(self, path: pathlib.Path) -> None:
        self.path = path
        if sys.platform.startswith("win"):
            from ctypes import wintypes

            kernel32 = ctypes.WinDLL("kernel32", use_last_error=True)
            kernel32.CreateFileW.restype = wintypes.HANDLE
            kernel32.CreateFileW.argtypes = [
                wintypes.LPCWSTR, wintypes.DWORD, wintypes.DWORD, ctypes.c_void_p,
                wintypes.DWORD, wintypes.DWORD, wintypes.HANDLE]
            self._kernel32 = kernel32
            self._handle = kernel32.CreateFileW(str(path), 0xC0000000, 0x7, None, 4, 0x100, None)
            if self._handle in (None, wintypes.HANDLE(-1).value):
                raise OSError(ctypes.get_last_error(), "CreateFileW")
            self._overlapped = (ctypes.c_byte * 32)()
            if not kernel32.LockFileEx(wintypes.HANDLE(self._handle), 2, 0, 1, 0,
                                       ctypes.byref(self._overlapped)):
                raise OSError(ctypes.get_last_error(), "LockFileEx")
        else:
            import fcntl

            self._fd = os.open(path, os.O_RDWR | os.O_CREAT, 0o600)
            fcntl.flock(self._fd, fcntl.LOCK_EX)

    def release(self) -> None:
        if sys.platform.startswith("win"):
            from ctypes import wintypes

            self._kernel32.UnlockFileEx(wintypes.HANDLE(self._handle), 0, 1, 0,
                                        ctypes.byref(self._overlapped))
            self._kernel32.CloseHandle(wintypes.HANDLE(self._handle))
        else:
            os.close(self._fd)


def test_stale_init_lock(args, runtime: pathlib.Path) -> None:
    name = f"stale-init-{os.getpid()}"
    leaf = runtime / arena_leaf(name)
    leaf.mkdir(mode=0o700)
    held = _HeldLock(leaf / "init.lock")
    env = os.environ.copy()
    env["CSM_MASSDATA_ARENA"] = name
    env["CSM_MASSDATA_RUNTIME_DIR"] = str(runtime)
    worker = subprocess.Popen([args.worker, "once"], env=env, stderr=subprocess.PIPE, text=True)
    try:
        time.sleep(1.5)
        if worker.poll() is not None:
            raise AssertionError(f"worker did not wait for init lock: {worker.stderr.read()}")
        (leaf / "init.lock").unlink()
        leaf.rmdir()
    finally:
        held.release()
    _, stderr = worker.communicate(timeout=60)
    if worker.returncode != 0:
        raise AssertionError(f"attach behind a removed init lock failed "
                             f"({worker.returncode}): {stderr.strip()}")
    print("attach retries after the arena is removed under it: ok")


def test_attach_detach_race(args, runtime: pathlib.Path) -> None:
    name = f"attach-race-{os.getpid()}"
    env = os.environ.copy()
    env["CSM_MASSDATA_ARENA"] = name
    env["CSM_MASSDATA_RUNTIME_DIR"] = str(runtime)
    failures = []
    for round_index in range(args.race_rounds):
        workers = [subprocess.Popen([args.worker, "once"], env=env, stderr=subprocess.PIPE,
                                    text=True) for _ in range(8)]
        for worker in workers:
            _, stderr = worker.communicate()
            if worker.returncode != 0:
                failures.append((round_index, worker.returncode, stderr.strip()))
    if failures:
        raise AssertionError(f"{len(failures)} of {args.race_rounds * 8} short-lived participants "
                             f"failed, first: {failures[:3]}")
    print(f"concurrent attach/detach ({args.race_rounds * 8} processes): ok")


def test_recovery(args, runtime: pathlib.Path) -> None:
    expect_ok(run_child(args, "recovery", f"recovery-{os.getpid()}", runtime),
              "interrupted write only invalidates the overwritten range")


def test_control_seq(args, runtime: pathlib.Path) -> None:
    expect_ok(run_child(args, "control-seq", f"seq-{os.getpid()}", runtime),
              "committed control record has a newer sequence")


def test_writer_latency(args, runtime: pathlib.Path) -> None:
    directory = runtime.parent / "latency"
    directory.mkdir(exist_ok=True)
    expect_ok(run_child(args, "writer-latency", f"latency-{os.getpid()}", runtime, "--dir",
                        str(directory)),
              "remote writer progresses under reader load")


def test_fork(args, runtime: pathlib.Path) -> None:
    if not hasattr(os, "fork"):
        print("fork: skipped on this platform")
        return
    expect_ok(run_child(args, "fork", f"fork-{os.getpid()}", runtime),
              "forked child shares arena without breaking parent")


TESTS = {
    "environment": test_environment_limits,
    "exit-cleanup": test_exit_cleanup,
    "attach-race": test_attach_detach_race,
    "stale-init-lock": test_stale_init_lock,
    "recovery": test_recovery,
    "control-seq": test_control_seq,
    "writer-latency": test_writer_latency,
    "fork": test_fork,
}


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("--library", required=True)
    parser.add_argument("--worker", default="")
    parser.add_argument("--child")
    parser.add_argument("--expected", type=int, default=0)
    parser.add_argument("--dir", default="")
    parser.add_argument("--argument", default="")
    parser.add_argument("--race-rounds", type=int, default=25)
    parser.add_argument("--only", action="append", choices=sorted(TESTS))
    args = parser.parse_args()
    library = str(pathlib.Path(args.library).resolve())

    if args.child == "config-status":
        return child_config_status(library, args.expected)
    if args.child == "recovery":
        return child_recovery(library)
    if args.child == "control-seq":
        return child_control_seq(library)
    if args.child == "writer-latency":
        return child_writer_latency(library, args.worker, args.dir)
    if args.child == "fork":
        return child_fork(library)
    if args.child == "read-argument":
        return child_read_argument(library, args.argument)

    args.library = library
    args.worker = str(pathlib.Path(args.worker).resolve())
    base = pathlib.Path(tempfile.mkdtemp(prefix="csm-lifecycle-"))
    failed = []
    try:
        for name in args.only or TESTS:
            runtime = base / name / "runtime"
            runtime.mkdir(parents=True, mode=0o700)
            os.chmod(runtime, 0o700)
            try:
                TESTS[name](args, runtime)
            except AssertionError as error:
                failed.append(name)
                print(f"{name}: FAILED: {error}")
    finally:
        shutil.rmtree(base, ignore_errors=True)
    if failed:
        print("failed:", ", ".join(failed))
        return 1
    print("lifecycle tests passed")
    return 0


if __name__ == "__main__":
    sys.exit(main())
