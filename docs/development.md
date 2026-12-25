# 构建与测试

## 组成

- `core/`：共享核心和 C 接口。
- `example/multi-language/native/`：C 正弦波测试库 `csm_feature`、头文件与 Windows x86/x64 产物。
- `example/multi-language/csharp/`：C# 正弦波测试库 `CsmFeature` 与 Windows x86/x64 的 `net48`/`net8.0` 产物。
- `example/multi-language/python/`：Python 正弦波测试模块 `csm_feature.py` 与 Windows x86/x64 核心库。
- `tests/core/`：原生、Python、C# 和 LabVIEW 测试。
- `tests/core/python/csm_massdata.py`：核心 Python 测试和基准使用的包装模块。
- `tests/core/csharp/CsmMassData/`：核心 C# 测试和基准使用的包装类库。
- `tests/example/`：原生、Python、C# 示例测试程序。

示例随包安装，`core/`、`tests/` 不安装。示例 DLL/模块加载与进程位数匹配的核心库；同一进程可加载支持多副本行为的不同路径副本。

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

同时构建原生示例功能库和测试程序，配置时开启 `CSM_BUILD_FEATURE_EXAMPLE`：

```powershell
cmake -S core -B build/core -A x64 -DBUILD_TESTING=ON -DCSM_BUILD_FEATURE_EXAMPLE=ON
cmake --build build/core --config Release --target csm_feature test_csm_feature
```

## 自动发布核心库和示例产物

推送修改核心源码、发布检查使用的测试、工作流配置或多语言示例源码的提交时，GitHub Actions 在对应 runner 上构建并测试核心库和示例产物。全部构建成功后，工作流把产物提交到同一分支：

- 核心库与公开头文件：`addons/MassData-Parameter/lib/`。
- Windows x86/x64 原生示例：`example/multi-language/native/win32|win64/`。
- Windows x86/x64 C# 示例：`example/multi-language/csharp/win32|win64/net48|net8.0/`。
- Windows x86/x64 Python 核心库：`example/multi-language/python/win32/csm_massdata.x86.dll`、`win64/csm_massdata.x64.dll`。

Windows runner 还会在临时目录构建并运行各语言测试程序，不提交测试程序产物；Linux runner 只构建并测试核心库，不提交 Linux 示例产物。工作流使用 GitHub 自动提供的 `GITHUB_TOKEN`，需要仓库允许其写入内容；受保护分支还需要允许该令牌推送。工作流使用 `GITHUB_TOKEN` 推送的提交不会触发其他依赖 `push` 的 GitHub Actions 工作流。

- Windows x86：`win32/`。
- Windows x64：`win64/`。
- Linux x64：`linux64/`。
- Linux ARM64：`linux-arm64/`。
- NILRT：`nilinuxrt64/`，使用 [Ubuntu GCC 和 2017 SDK 的目标 sysroot](ni-linux-rt.md) 单独构建，随核心库一起发布。

Windows 共享库静态链接 C 运行时，不依赖 VC++ 可再发行组件，PE 导入仅包含 `KERNEL32.dll`（示例功能库另依赖 `csm_massdata`）；PE 子系统版本为 6.00。

桌面 Linux 共享库在 manylinux2014 容器中构建和测试，最低 glibc 基线为 2.17：

- x64：`quay.io/pypa/manylinux2014_x86_64`（CentOS 7，GCC 10）。
- ARM64：`quay.io/pypa/manylinux2014_aarch64`（CentOS 7，GCC 10）。

产物仅引用 `GLIBC_2.17` 及以下符号版本，可在 glibc 2.17 及以上的发行版加载（RHEL 7+、Debian 8+、Ubuntu 13.10+、AlibabaCloud 3 等）。

用 Docker 复现 Linux 共享库的构建、测试与打包：

```bash
docker run --rm -v "$PWD:/workspace" -w /workspace \
  -e HOST_UID="$(id -u)" -e HOST_GID="$(id -g)" \
  -e CSM_LIB_DIR=linux64 -e CSM_ARCH_TAG=x64 \
  quay.io/pypa/manylinux2014_x86_64 bash scripts/build_linux_manylinux.sh
```

ARM64 使用 `quay.io/pypa/manylinux2014_aarch64`、`CSM_LIB_DIR=linux-arm64`、`CSM_ARCH_TAG=arm64`。

[发布工作流运行 50751485229](https://github.com/NEVSTOP-LAB/CSM-MassData-Parameter-Support/actions/runs/50751485229) 对提交 `88c23b7` 的 Linux x64 和 ARM64 在上述 manylinux2014 容器构建、运行原生测试并检查 glibc 2.17 符号上限，均通过。

检查 Linux 共享库引用的 `GLIBC_*` 符号版本上限，超过基线时返回非零退出码：

```bash
bash scripts/check_linux_glibc.sh 2.17 \
  addons/MassData-Parameter/lib/linux64/libcsm_massdata.x64.so \
  addons/MassData-Parameter/lib/linux-arm64/libcsm_massdata.arm64.so
bash scripts/check_linux_runtime_deps.sh \
  addons/MassData-Parameter/lib/linux64/libcsm_massdata.x64.so \
  addons/MassData-Parameter/lib/linux-arm64/libcsm_massdata.arm64.so
```

[Core CI 运行 50751514674](https://github.com/NEVSTOP-LAB/CSM-MassData-Parameter-Support/actions/runs/50751514674) 检查了当时提交的 `linux64`、`linux-arm64` 和 `nilinuxrt64` 库，最高符号版本均为 `GLIBC_2.17`。桌面 x64 和 ARM64 库直接依赖 `libm.so.6`、`libpthread.so.0` 和 `libc.so.6`；当时的 NI Linux RT x64 库直接依赖 `libpthread.so.0` 和 `libc.so.6`。两个 x64 库均在 glibc 2.17 容器通过立即符号解析和加载。此检查不验证 ARM64 或 NI Linux RT 设备上的实际运行；该次检查使用的是当时已提交的 NI Linux RT 手工产物。

## 手动交叉编译

Windows 也可使用 Zig 0.14.1 直接调用 C 编译器：

```powershell
zig cc -target x86_64-windows-gnu -std=c11 -O2 -DCSM_MASSDATA_BUILD `
  -Icore/include -shared core/src/csm_massdata.c -o build/win64/csm_massdata.x64.dll `
  -Wl,--out-implib,build/win64/libcsm_massdata.x64.dll.a
```

Linux 桌面目标交叉编译：

```bash
zig cc -target x86_64-linux-gnu -std=c11 -O2 -fPIC -pthread `
  -DCSM_MASSDATA_BUILD -Icore/include -shared core/src/csm_massdata.c `
  -o build/linux64/libcsm_massdata.x64.so -lm
```

32 位 Windows 目标使用 `-target x86-windows-gnu` 并输出到 `build/win32`；32 位 Linux 使用 `-target x86-linux-gnu` 和 `build/linux32`。核心区域容量上限为 1 GiB；32 位进程仍必须能映射整个数据区。

Linux RT 目标使用目标 SDK 工具链，设备验证不能由 x86 Linux 桌面替代。候选库的 GitHub Actions 构建和本地复用方法见 [NI Linux RT x64 交叉编译](ni-linux-rt.md)。

## 测试

原生行为测试包含核心行为、C++17 内核/功能库测试和正弦波示例测试：

```powershell
ctest --test-dir build/core -L native --output-on-failure
```

Python 核心测试使用 `tests/core/python/csm_massdata.py` 包装，运行前设置独立区域和核心库路径：

```powershell
$env:CSM_MASSDATA_LIBRARY = (Resolve-Path "build\core\bin\Release\csm_massdata.x64.dll").Path
python tests\core\python\test_csm_massdata.py
```

跨进程用例需要 `mp_a`、`mp_b` 和 Python 工作进程；交叉语言用例还接受 C# 检查程序的 DLL：

```powershell
python tests\core\test_multiprocess.py --a build\win64\mp_a.exe --b build\win64\mp_b.exe
python tests\core\test_cross_language.py --library build\win64\csm_massdata.x64.dll `
  --c-exe build\win64\mp_b.exe --python-worker tests\core\mp_python_worker.py
python tests\core\test_csharp_cross.py --library build\win64\csm_massdata.x64.dll `
  --c-exe build\win64\mp_b.exe --csharp-dll tests\core\csharp\bin\Debug\net8.0\CsmMassDataCheck.x64.dll
```

强制结束写进程并验证恢复的用例：

```powershell
python tests\core\test_crash_recovery.py --library build\win64\csm_massdata.x64.dll `
  --python-worker tests\core\crash_writer.py
```

区域生命周期与锁的回归用例覆盖环境变量校验、退出清理、退出时有活动线程、附加与退出的竞争、中断写入恢复、同进程多副本并发与状态共享、多副本旧数据文件清理、跨进程状态隔离、控制记录序号、读负载下的写入延迟，以及 POSIX 上的 `fork()` 和多线程 `fork()`：

```powershell
python tests\core\test_lifecycle.py --library build\win64\csm_massdata.x64.dll `
  --worker build\win64\lifecycle_worker.exe
```

原生核心行为测试覆盖并发首次附加和同副本持续读负载下的写入进展；原生多副本测试覆盖 Windows x86/x64、Linux x86/x64 和 Linux ARM64；生命周期用例覆盖正式发布的四种平台。

默认实例隔离用例在没有显式区域名的两个子进程下运行，由名为 `labview.exe` 的启动器建立父进程关系：

```powershell
python tests\core\test_labview_scope.py --launcher build\win64\labview.exe `
  --a build\win64\mp_a.exe --b build\win64\mp_b.exe
```

POSIX 目录安全测试预建宽权限区域目录和符号链接，确认核心拒绝附加：

```bash
python tests/core/test_posix_directory_security.py --library build/linux64/libcsm_massdata.x64.so
```

跨位数用例把一个 32 位工作进程和一个 64 位工作进程放进同一个显式区域：

```powershell
python tests\core\test_multiprocess.py --a build\win32\mp_a.exe --b build\win64\mp_b.exe
```

示例验证包含 Python、原生 C 和 C# 的自测及三语言之间的双向生成/验证：

```powershell
python tests\core\test_examples.py `
  --library example\multi-language\python\win64\csm_massdata.x64.dll `
  --native example\multi-language\native\win64\csm_feature.x64.dll `
  --csharp-test tests\example\csharp\CsmFeature.Test\bin\Release\net8.0\CsmFeature.Test.x64.dll
```

跨进程并发争用与尾延迟基准需要先构建 `bench_contention_worker`（`BUILD_TESTING=ON` 时会自动构建）：

```bash
python tests/core/bench_contention.py --worker build/core/bin/bench_contention_worker --output-dir benchmark-results
```

默认运行 64 B、4 KiB、64 KiB 三个载荷用例，输出 `contention_summary.csv` 与 `contention_raw.csv.gz`；加 `--smoke` 可运行短用例验证测试框架。

模拟生成与真实缓存读写对照基准使用同一个工作进程：

```bash
python tests/core/bench_simulation.py --worker build/core/bin/bench_contention_worker --output-dir benchmark-results
ctest --test-dir build/core -R '^simulation_benchmark_smoke$' --output-on-failure
```

基准输出环境、模拟吞吐量、缓存延迟摘要及原始数据；运行结构和指标定义见 [performance.md](performance.md)。

Linux 上可使用 `--cpu-count` 限制进程组可用的 CPU 数、`--simulation-nice` 设置独立模拟进程的 nice 值、`--size` 选择缓存载荷，并使用 `--repeat` 交替顺序重复测量。`simulation_scheduler.csv` 保存缓存工作进程的内核调度统计，未提供统计的平台只输出表头。

[PR Core CI 运行 50757053582](https://github.com/NEVSTOP-LAB/CSM-MassData-Parameter-Support/actions/runs/50757053582) 的 Linux x64 与 ARM64 调度对照通过，延迟、吞吐量和运行队列统计见性能文档；nice 10 未表现出稳定的 p99 改善。

C# 核心测试包装位于 `tests/core/csharp/CsmMassData/`，需要 .NET 8 SDK。MSTest 测试项目使用 `Microsoft.NET.Test.Sdk`、`MSTest.TestAdapter` 和 `MSTest.TestFramework` 三个标准包，需要从 NuGet 还原。检查程序不依赖包：

```powershell
dotnet build tests\core\csharp\CsmMassDataCheck.csproj
dotnet tests\core\csharp\bin\Debug\net8.0\CsmMassDataCheck.x64.dll
dotnet test tests\core\csharp\mstest\CsmMassData.Tests.sln -c Release
```

## CI

`.github/workflows/core-ci.yml` 在 `main` 推送、相关 PR 变更或手动触发时，使用 `ubuntu-latest`、`ubuntu-24.04-arm` 和 `windows-latest` 托管运行器执行：

- CMake 配置和 Release 构建。
- 独立的 Native C/C++ 测试步骤：`core_behavior`、`native_cpp` 和 `example_feature`（CTest 标签 `native`）。
- 跨进程和恢复测试步骤（CTest 标签 `integration`）：进程通信、强制终止恢复、实例范围、混合位数、区域生命周期与锁。
- 标准 MSTest、Python 核心测试、C# 示例构建和示例跨语言检查。
- C、Python、C# 基准，结果作为 workflow artifact 上传。
- Linux runner 上的跨进程并发争用与尾延迟基准，结果作为 workflow artifact 上传。
- Linux runner 上的模拟生成吞吐量及其与真实缓存读写并发的延迟对照，结果作为 workflow artifact 上传。
- Linux runner 上的 CPU 配额与模拟进程优先级重复对照，调度统计和延迟数据作为 workflow artifact 上传。
- Linux ThreadSanitizer 构建和原生并发测试。
- Linux 共享库 glibc 基线检查：统计已提交 `linux64`/`linux-arm64`/`nilinuxrt64` 共享库的 `GLIBC_*` 符号版本上限，超过 2.17 时失败。
- Linux 共享库直接运行时依赖白名单检查；在 manylinux2014 x64 容器以 glibc 2.17 加载已提交的 `linux64` 和 `nilinuxrt64` 库。ARM64 只做 ELF 检查，不在该容器中加载。
- Windows 运行时依赖检查：确认构建出的 Windows 共享库仅导入 `KERNEL32.dll`（以及核心库之间的依赖）。
- POSIX 目录权限与符号链接拒绝测试。
- Linux ARM64 job 覆盖 ARM64 Linux 用户态构建、原生/跨进程测试、Python/.NET 检查与示例检查。

托管运行器的基准结果只用于报告和回归观察，不作固定性能阈值。

`.github/workflows/labview-ci.yml` 在自托管 `lv2017` runner 上检查 VI 并构建 VIP，由使用方维护。

单独运行原生 C/C++ 测试：

```powershell
ctest --test-dir build/core -L native --output-on-failure
```

## 当前验证状态

本地 Windows 10 已验证：

- x86/x64 核心行为测试。
- x86/x64 静态 CRT 构建的 `csm_massdata` 与 `csm_feature` 通过依赖检查：仅导入 `KERNEL32.dll` 及核心库，PE 子系统版本 6.00。
- x86/x64 `test_csm_feature.exe` 与 `test_native_cpp.exe` 通过，覆盖正弦波生成、MassData 写入、参数验证和残差检查。
- Python 核心测试 20 项通过；`test_csm_feature.py` 通过。
- C# `CsmFeature.Test` 的 `net48`/`net8.0` 与 x86/x64 组合均通过。
- `test_examples.py` 通过 Python/native/C# 自测及双向跨语言生成、解析检查。
- 示例产物目录中的 `csm_massdata.x86/x64.dll`、`csm_feature.x86/x64.dll` 与测试程序位数匹配。
- LabVIEW 中通过 CLFN、.NET 节点和 Python 节点加载示例 DLL/模块的完整界面交互验证。
- 32 位 LabVIEW、Python 和 .NET 运行时的完整交互验证。

不在本次范围或尚未验证：

- NI Linux RT 目标没有运行验证，见 [#50](https://github.com/NEVSTOP-LAB/CSM-MassData-Parameter-Support/issues/50)；`ubuntu-24.04-arm` 只覆盖 ARM64 Linux 用户态。
