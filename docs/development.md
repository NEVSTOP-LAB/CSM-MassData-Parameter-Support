# 构建与测试

## 组成

- `core/`：共享核心、C 接口和原生/跨语言测试。
- `_test/python/`：调用核心的 Python 绑定及原有测试。
- `_test/csharp/`：调用核心的 C# 绑定及原有 MSTest 测试。
- `_test/c/`：原有独立 C 接口实现，保留作比较和参考字符串格式参考。
- `core/tests/csharp/`：不依赖 NuGet 的 C# 检查和基准程序。

## 构建核心

需要支持 C11 的编译器和 CMake 3.16 或更新版本。Linux 还需要 pthread。

```bash
cmake -S core -B build/cmake -DBUILD_TESTING=ON
cmake --build build/cmake
ctest --test-dir build/cmake --output-on-failure
```

当前 Windows 验证使用 Zig 0.14.1 直接调用 C 编译器，未在本机执行 CMake 配置步骤：

```powershell
zig cc -target x86_64-windows-gnu -std=c11 -O2 -DCSM_MASSDATA_BUILD `
  -Icore/include -shared core/src/csm_massdata.c -o build/win64/csm_massdata.dll `
  -Wl,--out-implib,build/win64/libcsm_massdata.dll.a
```

Linux 桌面目标交叉编译：

```bash
zig cc -target x86_64-linux-gnu -std=c11 -O2 -fPIC -pthread `
  -DCSM_MASSDATA_BUILD -Icore/include -shared core/src/csm_massdata.c `
  -o build/linux64/libcsm_massdata.so
```

Linux RT 目标需要使用实际设备或目标 SDK 的工具链，不能在 x86 Linux 桌面上代替验证。

## 测试

原生行为测试：

```powershell
.\build\win64\test_core.exe
```

Python 绑定测试需要 Python 3.8 或更新版本和已构建的核心库。测试在导入前设置独立区域和默认库路径。显式指定其他库时，设置 `CSM_MASSDATA_LIBRARY`。

```powershell
python _test\python\_test\test_csm_massdata.py
```

跨进程用例需要 `mp_a`、`mp_b` 和 Python 工作进程；交叉语言用例还接受 C# 检查程序的 DLL：

```powershell
python core\tests\test_multiprocess.py --a build\win64\mp_a.exe --b build\win64\mp_b.exe
python core\tests\test_cross_language.py --library build\win64\csm_massdata.dll `
  --c-exe build\win64\mp_b.exe --python-worker core\tests\mp_python_worker.py
python core\tests\test_csharp_cross.py --library build\win64\csm_massdata.dll `
  --c-exe build\win64\mp_b.exe --csharp-dll core\tests\csharp\bin\Debug\net8.0\CsmMassDataCheck.dll
```

强制结束写进程并验证恢复的用例：

```powershell
python core\tests\test_crash_recovery.py --library build\win64\csm_massdata.dll `
  --python-worker core\tests\crash_writer.py
```

C# 绑定需要 .NET 8 SDK。检查程序不依赖 NuGet，原 MSTest 测试依赖 MSTest 包还原：

```powershell
dotnet build core\tests\csharp\CsmMassDataCheck.csproj
dotnet core\tests\csharp\bin\Debug\net8.0\CsmMassDataCheck.dll
dotnet test _test\csharp\_test\vs\CsmMassData.Tests.sln
```

## 当前验证状态

在 Windows 10 上已经执行并通过：

- 核心行为测试。
- Python 原有 15 个接口测试，包括并发和覆盖。
- 两个独立原生进程的双向读写。
- C 与 Python、C 与 C# 两个进程之间的双向读写。
- 强制结束写入程序 12 轮后的恢复和再次读写。
- C# 检查程序的接口检查和基准。
- Windows 与 Linux x86_64 共享库的编译。

尚未完成：

- CMake 配置和 CTest 入口未在本机执行，实际构建使用上面的 Zig 命令。
- MSTest 测试因 MSTest 包无法还原而没有执行，C# 检查程序覆盖了公开接口的基本路径。
- LabVIEW VI 替换和 LabVIEW 验收尚未开始，见 [labview.md](labview.md)。LabVIEW MCP 的运行环境已经可以启动和连接 LabVIEW。
- Python Node 和 LabVIEW .NET 节点验收。
- Linux 共享库没有在 Linux 上运行，Linux RT 目标没有验证。
- 跨进程并发争用和尾延迟尚未测量，见 [performance.md](performance.md)。
