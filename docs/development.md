# 构建与测试

## 组成

- `core/`：共享核心、C 接口和原生/跨语言测试。
- `example/5. multi-language/python/`：Python 绑定 `csm_massdata.py` 与功能模块示例。
- `example/5. multi-language/csharp/`：C# 绑定 `CsmMassData`、功能程序集与演示程序。
- `core/tests/`：原生、Python、C# 和 LabVIEW 测试。
- `example/5. multi-language/native/`：原生功能库示例，用法见 [examples.md](examples.md)。
- `core/tests/csharp/`：不依赖 NuGet 的 C# 检查和基准程序。

示例随包安装，`core/` 与 `_test/` 不安装；示例不引用这两个目录，测试可以引用示例中的绑定。

## 构建核心

需要支持 C11 的编译器和 CMake 3.16 或更新版本。CMake 通过 `Threads::Threads` 查找平台线程库。

```bash
cmake -S core -B build/cmake -DBUILD_TESTING=ON
cmake --build build/cmake
ctest --test-dir build/cmake --output-on-failure
```

安装核心运行库和链接库到 `addons/MassData-Parameter/lib/<平台><位数>/`，公开头文件到 `addons/MassData-Parameter/lib/include/`：

```powershell
cmake --install build/cmake --config Release --prefix addons/MassData-Parameter/lib
```

目录名为 `win32`、`win64`、`linux32` 或 `linux64`，由构建目标决定。已有构建目录可能缓存旧的安装前缀，因此命令显式指定目标目录。每种平台和位数需使用对应的构建目录和工具链。

## 自动发布核心库

工作流首次加入分支时，以及推送包含 `core/src/`、`core/include/` 或 `core/CMakeLists.txt` 变更的提交时，GitHub Actions 在对应 runner 上构建并测试核心库，全部构建成功后将产物提交到同一分支的 `addons/MassData-Parameter/lib/`。工作流使用 GitHub 自动提供的 `GITHUB_TOKEN`，需要仓库允许其写入内容；受保护分支还需要允许该令牌推送。

- Windows x86：`win32/`。
- Windows x64：`win64/`。
- Linux x64：`linux64/`。
- Linux ARM64：`linux-arm64/`。

发布同时更新 `include/csm_massdata.h`。Linux 动态库由 Ubuntu runner 构建，目标系统需要兼容 runner 的 glibc 版本。工作流使用 `GITHUB_TOKEN` 推送的提交不会触发其他依赖 `push` 的 GitHub Actions 工作流。

## 手动交叉编译

Windows 也可使用 Zig 0.14.1 直接调用 C 编译器：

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

32 位 Windows 目标使用 `-target x86-windows-gnu` 并输出到 `build/win32`；32 位 Linux 使用 `-target x86-linux-gnu` 和 `build/linux32`。核心区域容量上限为 1 GiB；32 位进程仍必须能映射整个数据区。

Linux RT 目标需要使用实际设备或目标 SDK 的工具链，不能在 x86 Linux 桌面上代替验证。

## 测试

原生行为测试：

```powershell
.\build\win64\test_core.exe
```

Python 绑定测试需要 Python 3.8 或更新版本和已构建的核心库。测试在导入前设置独立区域和默认库路径。显式指定其他库时，设置 `CSM_MASSDATA_LIBRARY`。

```powershell
python core\tests\python\test_csm_massdata.py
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

区域生命周期与锁的回归用例覆盖环境变量校验、退出清理、附加与退出的竞争、中断写入的恢复范围、控制记录序号、读负载下的写入延迟，以及 POSIX 上的 `fork()`：

```powershell
python core\tests\test_lifecycle.py --library build\win64\csm_massdata.dll `
  --worker build\win64\lifecycle_worker.exe
```

默认实例隔离用例在没有显式区域名的两个子进程下运行，由名为 `labview.exe` 的启动器建立父进程关系。需要先构建同目录下的 `labview.exe`、`mp_a.exe` 和 `mp_b.exe`：

```powershell
python core\tests\test_labview_scope.py --launcher build\win64\labview.exe `
  --a build\win64\mp_a.exe --b build\win64\mp_b.exe
```

POSIX 目录安全测试预建宽权限区域目录和符号链接，确认核心拒绝附加：

```bash
python core/tests/test_posix_directory_security.py --library build/linux64/libcsm_massdata.so
```

跨位数用例把一个 32 位工作进程和一个 64 位工作进程放进同一个显式区域：

```powershell
python core\tests\test_multiprocess.py --a build\win32\mp_a.exe --b build\win64\mp_b.exe
```

示例验证需要先按 [examples.md](examples.md) 构建原生功能库和 C# 演示程序：

```powershell
python core\tests\test_examples.py --library build\win64\csm_massdata.dll `
  --native build\win64\csm_feature.dll `
  --csharp-demo "example\5. multi-language\csharp\CsmFeature.Demo\bin\Debug\net8.0\CsmFeature.Demo.dll"
```

跨进程并发争用与尾延迟基准需要先构建 `bench_contention_worker`（`BUILD_TESTING=ON` 时会自动构建）：

```bash
python core/tests/bench_contention.py --worker build/core/bin/bench_contention_worker --output-dir benchmark-results
```

默认运行 64 B、4 KiB、64 KiB 三个载荷用例，输出 `contention_summary.csv` 与 `contention_raw.csv.gz`；加 `--smoke` 可运行短用例验证测试框架。

C# 绑定需要 .NET 8 SDK。MSTest 测试项目使用 `Microsoft.NET.Test.Sdk`、`MSTest.TestAdapter` 和 `MSTest.TestFramework` 三个标准包，需要从 NuGet 还原。检查程序不依赖包：

```powershell
dotnet build core\tests\csharp\CsmMassDataCheck.csproj
dotnet core\tests\csharp\bin\Debug\net8.0\CsmMassDataCheck.dll
dotnet test core\tests\csharp\mstest\CsmMassData.Tests.sln -c Release
```

## CI

`.github/workflows/core-ci.yml` 在 `ubuntu-latest`、`ubuntu-24.04-arm` 和 `windows-latest` 上使用托管运行器执行：

- CMake 配置和 Release 构建。
- 独立的 Native C/C++ 测试步骤：`core_behavior` 和 `native_cpp`（CTest 标签 `native`）。
- 跨进程和恢复测试步骤（CTest 标签 `integration`）：进程通信、强制终止恢复、实例范围、混合位数、区域生命周期与锁。
- 标准 MSTest、Python 绑定测试和示例跨语言检查。
- C、Python、C# 基准，结果作为 workflow artifact 上传。
- Linux runner 上的跨进程并发争用与尾延迟基准，结果作为 workflow artifact 上传。
- Linux ThreadSanitizer 构建和原生并发测试。
- POSIX 目录权限与符号链接拒绝测试。
- Linux ARM64 job 覆盖 ARM64 Linux 用户态构建、原生/跨进程测试、Python/.NET 绑定和示例。

`native_cpp` 在 `BUILD_TESTING` 和 `CSM_BUILD_FEATURE_EXAMPLE` 同时开启时构建，分别验证功能库写后核心读取、核心写后功能库读取和旧参数读取覆盖后的数据。

本机没有可用的 NuGet 包源，MSTest 和 CI 中的完整构建通过该 workflow 验证。托管运行器的基准结果只用于报告和回归观察，不作固定性能阈值。

单独运行原生 C/C++ 测试：

```powershell
ctest --test-dir build/core -L native --output-on-failure
```

## 当前验证状态

GitHub Actions 的 Core CI 已在 `ubuntu-latest`、`ubuntu-24.04-arm` 和 `windows-latest` 上通过上述配置、构建、原生 C/C++ 测试、跨进程与恢复测试、MSTest、Python 测试、示例检查和基准。ARM64 job 已通过 Linux 用户态构建、测试和基准。Windows 10 本机另外通过：

- 核心行为测试。
- 独立 C++17 测试，验证功能库与核心双向读写及覆盖后的读取。
- Python 原有 15 个接口测试，包括并发和覆盖。
- 两个独立原生进程的双向读写。
- C 与 Python、C 与 C# 两个进程之间的双向读写。
- 强制结束写入程序 12 轮后的恢复和再次读写。
- C# 检查程序的接口检查和基准。
- 原生功能库与 Python 的双向读写；C# 与 Python 在写进程存活时的双向读写。
- 32 位 Windows 核心的行为测试，以及 32 位与 64 位进程之间的双向读写。
- 无显式区域名时，同一 LabVIEW 测试父进程下的子进程共享区域；混合 32/64 位也通过。
- 区域生命周期与锁回归：过长环境变量报错、最后参与者退出删除区域目录、等待中的 `init.lock` 被删除后重试附加、200 个短生命周期进程并发附加与退出、中断写入恢复、控制记录序号递增，以及 8 线程读负载下其他进程的写入不再被推迟到读负载结束；32 位核心通过其中不依赖 Python 加载核心的用例。
- Python 与 C# 绑定读取超出缓存容量的 256 MiB 参数时不按 `Size` 预分配。
- 原生功能库示例仅用 `addons/MassData-Parameter/lib/` 中的头文件和导入库构建。

区域生命周期与锁的回归用例（含 `fork()` 子进程重新附加、子进程退出后父进程区域仍可被新参与者读取）也在 Core CI 的 Linux x64 与 Linux ARM64 job 中通过。

跨进程并发争用与尾延迟基准（4 写进程 + 4 读进程、64 B / 4 KiB / 64 KiB 载荷）在 Core CI 的 Linux x64 与 Linux ARM64 job 中通过，所有调用无错误、读校验通过，分位数见 [performance.md](performance.md)。

不在本次范围或尚未验证：

- FGV 和公开 VI 的替换由项目维护者完成，替换约束见 [labview.md](labview.md)。
- Python Node 与 LabVIEW .NET 节点的实际加载未执行，只验证了对应的 Python 和 .NET 8 示例及跨进程共享。
- 32 位 LabVIEW、32 位 Python 和 32 位 .NET 运行时未实际运行。
- Windows 删除退出前解除映射的差异只在不支持 POSIX 删除语义的文件系统（如旧版 Windows、SMB 共享）上可见，本机未复现。
- 提权 LabVIEW 启动非提权子进程时的父进程识别未实际运行。
- Linux RT 目标没有运行验证，见 [#50](https://github.com/NEVSTOP-LAB/CSM-MassData-Parameter-Support/issues/50)；`ubuntu-24.04-arm` 只覆盖 ARM64 Linux 用户态，不代表树莓派硬件、NI Linux RT、专有驱动或实时调度行为。
