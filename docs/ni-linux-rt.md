# NI Linux RT x64 交叉编译

这个流程用 GitHub 托管的 Windows runner 生成 NI Linux RT x64 的 `.so`，再由 Ubuntu runner 检查它。**NI Linux RT 才是运行目标。**兼容性主要由编译时使用的 NI sysroot（目标系统的头文件和运行库）决定，不由 runner 的操作系统决定。本流程优先兼容要求 glibc 2.17 的旧设备。

`build-ni-linux-rt.yml` 负责生成和检查产物，本身不写仓库。自动发布时，`publish-core-libraries.yml` 调用同一个流程；所有平台构建成功且源文件未在构建期间更新时，发布任务将 NI 通过检查的两个库文件同步到触发分支的 `addons/MassData-Parameter/lib/nilinuxrt64`。

## 1. 准备 SDK

工作流使用 [NI 2017 Windows x64 工具链归档](https://download.ni.com/support/softlib/labview/labview_rt/2017/Linux%20Toolchains/win32/oecore-i686-core2-64-toolchain-5.0.tar.bz2)；选择 Windows 是因为归档里的编译器是 Windows 可执行文件。下载后对照已固定的 SHA-256，再用 7-Zip 分两层解包，方法参见 [NI 工具链配置指南](https://nilrt-docs.ni.com/cross_compile/config_vs_code.html)。

**为什么不继续用 Ubuntu APT 安装新版 SDK？** [Ubuntu 托管试跑](https://github.com/NEVSTOP-LAB/CSM-MassData-Parameter-Support/actions/runs/51002199240) 用 `ni-ubuntu2404-drivers-2026Q3.deb` 注册 NI 静态源，成功安装 `ni-linuxrt-toolchain` `26.5.0.49352-0+f200`（GCC 13.4.0）并交叉编译。但产物要求 `GLIBC_2.38`，超过 `GLIBC_2.17` 上限，因此没有上传候选库。

### Ubuntu + 旧 sysroot 实验

[独立试跑](https://github.com/NEVSTOP-LAB/CSM-MassData-Parameter-Support/actions/runs/51018173018) 使用 Ubuntu 24.04 自带的 GCC，只从上面的 2017 SDK 解出目标 sysroot（不运行其中的 Windows 编译器）。编译时确认启动对象和链接的 `libc.so.6` 都来自该 sysroot。产物最高需要 `GLIBC_2.17`，通过了 ELF 和依赖检查，也在 manylinux2014 容器里立即解析符号并成功加载，报告 C ABI 版本为 `2`。

项目维护者确认该次运行的候选库在 NILRT 真机上验证可用；设备型号和运行时版本未记录。实验工作流 `try-nilrt-ubuntu.yml` 只上传 `nilrt-ubuntu-candidate-<构建提交 SHA>`，不写回仓库，现行发布仍使用已验证的 Windows 路径。

## 2. 生成候选文件

推送核心、测试、相关脚本或工作流变更后，在 **Actions → Publish core libraries** 查看 NI 构建和回写结果。以 `Dev_2026Q4` 为目标的 PR 中若修改相关文件，**Build NI Linux RT candidate** 单独生成候选文件，不回写。仓库默认分支包含此 workflow 后，也可以从 Actions 页面手动触发候选构建。

构建日志分两段：

1. **Windows 构建**：下载并解包 NI SDK，用 CMake 和 Ninja 交叉编译，把 `.so` 和 `.so.1` 复制成两个独立文件。`.so.1` 是库声明的运行时名字。
2. **Ubuntu 检查 ELF**：检查两个文件内容一致、是 x86-64 共享库、运行时名字和读写导出符号正确、依赖符合允许列表，且所需 glibc 符号版本不高于 2.17。通过后才上传 `nilinuxrt64-candidate-<构建提交 SHA>`；`nilinuxrt64-unchecked` 只是任务间传递的文件，不用于部署。

[首次通过的托管构建](https://github.com/NEVSTOP-LAB/CSM-MassData-Parameter-Support/actions/runs/51007191543) 使用 NI GCC 4.9.2，产物所需的最高 glibc 符号版本为 `GLIBC_2.17`。项目维护者反馈该候选库在硬件上验证可用，设备型号和运行时版本未记录。

### 本地复用同一构建配置

在 Windows 上安装 CMake 和 Ninja。解包时保留符号链接；NI 提醒，Windows 解压账户需要创建符号链接的权限。把根目录设置为实际包含 `sysroots` 的目录，再从仓库根目录执行：

```powershell
$env:NILRT_SDK_ROOT = 'C:\build\17.0\x64'
$env:PATH = "$env:NILRT_SDK_ROOT\sysroots\i686-nilrtsdk-mingw32\usr\bin;$env:PATH"

cmake -S core -B build\ni-linux-rt -G Ninja `
  '-DCMAKE_TOOLCHAIN_FILE=cmake/ni-linux-rt-x64.cmake' `
  -DCMAKE_BUILD_TYPE=Release -DBUILD_TESTING=OFF -DCSM_BUILD_FEATURE_EXAMPLE=OFF
if ($LASTEXITCODE -ne 0) { throw 'CMake configuration failed.' }
cmake --build build\ni-linux-rt --parallel
if ($LASTEXITCODE -ne 0) { throw 'NI Linux RT build failed.' }
cmake --install build\ni-linux-rt --prefix (Join-Path $PWD 'build\ni-linux-rt-install')
if ($LASTEXITCODE -ne 0) { throw 'NI Linux RT staging failed.' }
```

安装前缀下的 `linux64` 是 CMake 暂存目录，不表示使用了桌面 Linux 工具链。切换 SDK 时使用新的构建目录，不要复用旧的 CMake 缓存。

## 3. 在设备上验证

从成功的 Actions 运行页面下载 `nilinuxrt64-candidate-<构建提交 SHA>`。把两个库文件放到 NI Linux RT x64 测试设备的独立目录，不覆盖已部署的库。让 LabVIEW 测试程序明确加载该目录下的新库，确认能写入并读回已知数据；再在同一进程通过不同路径加载两份库，确认同一区域的数据和最近读取状态一致。

记录设备型号、NI Linux RT 和 LabVIEW RT 版本、Actions 运行链接及产物对应的提交 SHA，并记录结果。**ELF 检查不是设备验证。**更换 SDK 或修改兼容性基线时，先用候选构建重新上机验证，再将变更合入自动发布流程。
