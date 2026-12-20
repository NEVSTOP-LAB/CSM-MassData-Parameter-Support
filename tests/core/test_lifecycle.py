#!/usr/bin/env python3
"""区域生命周期、锁与控制记录的回归测试。

每个用例在独立子进程中运行，使用独立运行目录和区域名。
"""

import argparse
import concurrent.futures
import ctypes
import os
import pathlib
import shutil
import struct
import subprocess
import sys
import tempfile
import threading
import time
import zlib

FNV_OFFSET = 1469598103934665603
FNV_PRIME = 1099511628211
SLOT_SIZE = 512
ACTIVE_OFFSET = 1024
HEADER_CRC_OFFSET = 232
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
    core.CSM_ConfigMassDataParameterCacheSize.argtypes = [ctypes.c_int32, ctypes.c_int32]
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
    status = load_core(library).CSM_ConfigMassDataParameterCacheSize(4096, 0)
    if status != expected:
        print(f"status {status}, expected {expected}")
        return 1
    return 0


def child_recovery(library: str) -> int:
    core = load_core(library)
    if core.CSM_ConfigMassDataParameterCacheSize(4096, 0) != 0:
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
    expected = [(0, payload) for payload in payloads]
    actual = [read(core, argument) for argument in arguments]
    if actual != expected:
        print("recovery result", [status for status, _ in actual])
        return 1
    return 0


def child_control_seq(library: str) -> int:
    core = load_core(library)
    if core.CSM_ConfigMassDataParameterCacheSize(4096, 0) != 0:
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
    if core.CSM_ConfigMassDataParameterCacheSize(1 << 20, 0) != 0:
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
    if core.CSM_ConfigMassDataParameterCacheSize(4096, 0) != 0:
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


def child_exit_during_load(library: str, worker: str) -> int:
    env = os.environ.copy()
    result = subprocess.run([worker, "exit-load", "4"], env=env,
                            capture_output=True, text=True, timeout=60)
    if result.returncode != 0:
        print(f"exit-load worker failed ({result.returncode}): {result.stderr}")
        return 1
    leaf = (pathlib.Path(os.environ["CSM_MASSDATA_RUNTIME_DIR"]) /
            arena_leaf(os.environ["CSM_MASSDATA_ARENA"]))
    if leaf.exists():
        print("arena directory left after exit during load: "
              f"{sorted(p.name for p in leaf.iterdir())}")
        return 1
    return 0


def child_threaded_fork(library: str) -> int:
    core = load_core(library)
    if core.CSM_ConfigMassDataParameterCacheSize(1 << 20, 1) != 0:
        return 2
    payload = b"threaded-fork" * 4
    argument = write(core, payload)
    stop = threading.Event()
    errors = []

    def reader() -> None:
        while not stop.is_set():
            status, data = read(core, argument, len(payload))
            if status != 0 or data != payload:
                errors.append(status)
                return

    readers = [threading.Thread(target=reader, daemon=True) for _ in range(4)]
    for thread in readers:
        thread.start()
    time.sleep(0.05)
    pid = os.fork()
    if pid == 0:
        status, restored = read(core, argument, len(payload))
        child_argument = write(core, b"child-after-fork")
        code = 0 if status == 0 and restored == payload and child_argument else 1
        os._exit(code)
    _, wait_status = os.waitpid(pid, 0)
    stop.set()
    for thread in readers:
        thread.join(timeout=10)
    if any(thread.is_alive() for thread in readers):
        print("parent reader threads did not stop")
        return 1
    if os.waitstatus_to_exitcode(wait_status) != 0:
        print("child failed after threaded fork")
        return 1
    if errors:
        print(f"parent reads failed during or after fork: {errors[:3]}")
        return 1
    status, restored = read(core, argument, len(payload))
    if status != 0 or restored != payload:
        print(f"parent read after threaded fork: {status}")
        return 1
    return 0


def child_stale_data_cleanup(library: str, second_library: str) -> int:
    first = load_core(library)
    second = load_core(second_library)
    first.CSM_MassDataGetArenaInfo.argtypes = [ctypes.POINTER(ctypes.c_uint64)] * 5
    first.CSM_MassDataGetArenaInfo.restype = ctypes.c_int
    if first.CSM_ConfigMassDataParameterCacheSize(4096, 1) != 0:
        return 2
    payload = b"cleanup" * 8
    argument = write(first, payload)
    status, data = read(second, argument, len(payload))
    if status != 0 or data != payload:
        print(f"second copy read failed: {status}")
        return 3
    if first.CSM_ConfigMassDataParameterCacheSize(8192, 1) != 0:
        return 4
    status, _ = read(second, argument, len(payload))
    if status != 0:
        print(f"second copy read after resize failed: {status}")
        return 5
    capacity = ctypes.c_uint64()
    generation = ctypes.c_uint64()
    total = ctypes.c_uint64()
    oldest = ctypes.c_uint64()
    instance = ctypes.c_uint64()
    if first.CSM_MassDataGetArenaInfo(ctypes.byref(capacity), ctypes.byref(generation),
                                      ctypes.byref(total), ctypes.byref(oldest),
                                      ctypes.byref(instance)) != 0:
        return 6
    leaf = (pathlib.Path(os.environ["CSM_MASSDATA_RUNTIME_DIR"]) /
            arena_leaf(os.environ["CSM_MASSDATA_ARENA"]))
    expected = f"data-{generation.value:016x}.bin"
    data_files = sorted(p.name for p in leaf.iterdir()
                        if p.name.startswith("data-") and p.name.endswith(".bin"))
    if data_files != [expected]:
        print(f"stale data files: {data_files}, expected [{expected}]")
        return 7
    return 0


def child_multiple_libraries(library: str, second_library: str) -> int:
    class Operation(ctypes.Structure):
        _fields_ = [("start", ctypes.c_int32), ("size", ctypes.c_int32),
                    ("total", ctypes.c_int32)]

    first = load_core(library)
    second = load_core(second_library)
    argument = write(first, b"multiple-library-payload")
    status, payload = read(second, argument)
    if status != 0 or payload != b"multiple-library-payload":
        print(f"cross-library read failed: {status}")
        return 1
    for core in (first, second):
        core.CSM_MassDataParameterStatus.argtypes = [
            ctypes.POINTER(Operation), ctypes.POINTER(Operation), ctypes.POINTER(ctypes.c_int32)]
        core.CSM_MassDataParameterStatus.restype = ctypes.c_int

    def read_status(core):
        operation = Operation()
        result = core.CSM_MassDataParameterStatus(ctypes.byref(operation), None, None)
        if result != 0:
            raise AssertionError(f"status query failed: {result}")
        return (operation.start, operation.size, operation.total)

    operations = [read_status(core) for core in (first, second)]
    if operations[0] != operations[1] or operations[0][1] != len(payload):
        print(f"read status differs between libraries: {operations}")
        return 1
    child = subprocess.run(
        [sys.executable, __file__, "--child", "isolated-read-status", "--library", library,
         "--argument", argument.decode("ascii")],
        env=os.environ.copy(), capture_output=True, text=True, timeout=30)
    if child.returncode != 0 or read_status(first) != operations[0]:
        print(f"process read status was not isolated: {child.stdout}{child.stderr}")
        return 1

    barrier = threading.Barrier(6)

    def exercise(index):
        source = (first, second)[index % 2]
        target = (second, first)[index % 2]
        barrier.wait(timeout=10)
        for iteration in range(100):
            value = bytes([index + 1]) * (64 + iteration % 8)
            current = write(source, value)
            result, actual = read(target, current)
            if result != 0 or actual != value:
                raise AssertionError(f"parallel read mismatch: {result}")

    with concurrent.futures.ThreadPoolExecutor(max_workers=6) as executor:
        list(executor.map(exercise, range(6)))

    barrier = threading.Barrier(6)

    def exercise_resize(index):
        source = (first, second)[index % 2]
        target = (second, first)[index % 2]
        barrier.wait(timeout=10)
        for iteration in range(100):
            if index < 2:
                capacity = 4096 if iteration % 2 == 0 else 8192
                if source.CSM_ConfigMassDataParameterCacheSize(capacity, 1) != 0:
                    raise AssertionError("parallel reset failed")
            elif index < 4:
                value = bytes([index + 1]) * 64
                current = write(source, value)
                result, actual = read(target, current)
                if result not in (0, -1) or (result == 0 and len(actual) != len(value)):
                    raise AssertionError(f"read during reset failed: {result}")
            else:
                read_status(source)

    with concurrent.futures.ThreadPoolExecutor(max_workers=6) as executor:
        list(executor.map(exercise_resize, range(6)))
    if first.CSM_ConfigMassDataParameterCacheSize(4096, 1) != 0:
        raise AssertionError("reset failed")
    operations = [read_status(core) for core in (first, second)]
    if operations[0] != (0, 0, 4096) or operations[1] != operations[0]:
        raise AssertionError(f"reset read status differs: {operations}")
    return 0


def child_isolated_read_status(library: str, argument: str) -> int:
    class Operation(ctypes.Structure):
        _fields_ = [("start", ctypes.c_int32), ("size", ctypes.c_int32),
                    ("total", ctypes.c_int32)]

    core = load_core(library)
    core.CSM_MassDataParameterStatus.argtypes = [
        ctypes.POINTER(Operation), ctypes.POINTER(Operation), ctypes.POINTER(ctypes.c_int32)]
    operation = Operation()
    if core.CSM_MassDataParameterStatus(ctypes.byref(operation), None, None) != 0 or operation.size != 0:
        return 1
    status, payload = read(core, argument.encode("ascii"))
    return 0 if status == 0 and payload == b"multiple-library-payload" else 1


def child_crash_after_write(library: str) -> None:
    write(load_core(library), b"crashed participant")
    os._exit(0)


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


def test_multiple_libraries(args, runtime: pathlib.Path) -> None:
    second_library = runtime / pathlib.Path(args.library).name
    shutil.copy2(args.library, second_library)
    result = run_child(args, "multiple-libraries", f"multiple-libraries-{os.getpid()}",
                       runtime, "--second-library", str(second_library))
    expect_ok(result, "same-process library copies share read status")


def test_status_crash_cleanup(args, runtime: pathlib.Path) -> None:
    name = f"status-crash-{os.getpid()}"
    expect_ok(run_child(args, "crash-after-write", name, runtime), "crashed participant")
    expect_ok(run_child(args, "config-status", name, runtime, "--expected", "0"),
              "reattach after crashed participant")
    if (runtime / arena_leaf(name)).exists():
        raise AssertionError("arena remains after crashed participant recovery")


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
              "interrupted write preserves unchanged data")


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


def test_exit_during_load(args, runtime: pathlib.Path) -> None:
    expect_ok(run_child(args, "exit-load", f"exit-load-{os.getpid()}", runtime),
              "exit waits for active calls and cleans arena")


def test_threaded_fork(args, runtime: pathlib.Path) -> None:
    if not hasattr(os, "fork"):
        print("threaded-fork: skipped on this platform")
        return
    expect_ok(run_child(args, "threaded-fork", f"threaded-fork-{os.getpid()}", runtime),
              "fork while other threads use the arena")


def test_stale_data_cleanup(args, runtime: pathlib.Path) -> None:
    second_library = runtime / pathlib.Path(args.library).name
    shutil.copy2(args.library, second_library)
    expect_ok(run_child(args, "stale-data-cleanup", f"stale-data-{os.getpid()}",
                        runtime, "--second-library", str(second_library)),
              "old data files are removed after remap")


TESTS = {
    "multiple-libraries": test_multiple_libraries,
    "status-crash-cleanup": test_status_crash_cleanup,
    "environment": test_environment_limits,
    "exit-cleanup": test_exit_cleanup,
    "exit-during-load": test_exit_during_load,
    "attach-race": test_attach_detach_race,
    "stale-init-lock": test_stale_init_lock,
    "stale-data-cleanup": test_stale_data_cleanup,
    "recovery": test_recovery,
    "control-seq": test_control_seq,
    "writer-latency": test_writer_latency,
    "fork": test_fork,
    "threaded-fork": test_threaded_fork,
}


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("--library", required=True)
    parser.add_argument("--second-library", default="")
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
    if args.child == "exit-load":
        return child_exit_during_load(library, args.worker)
    if args.child == "threaded-fork":
        return child_threaded_fork(library)
    if args.child == "stale-data-cleanup":
        return child_stale_data_cleanup(library, args.second_library)
    if args.child == "read-argument":
        return child_read_argument(library, args.argument)
    if args.child == "multiple-libraries":
        return child_multiple_libraries(library, args.second_library)
    if args.child == "isolated-read-status":
        return child_isolated_read_status(library, args.argument)
    if args.child == "crash-after-write":
        child_crash_after_write(library)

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
