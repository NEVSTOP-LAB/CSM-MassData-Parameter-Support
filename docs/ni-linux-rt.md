# NILRT 构建与发布

正式发布在 GitHub 托管的 Ubuntu 24.04 runner 上构建并检查 NILRT（NI Linux Real-Time x64）的 `.so`。**Ubuntu 是编译机器，NILRT 才是运行目标。** 编译使用 2017 SDK 的目标 sysroot（目标系统的头文件和运行库），保留 `GLIBC_2.17` 上限以兼容旧设备。

`build-ni-linux-rt.yml` 负责生成和检查产物，本身不写仓库。自动发布时，`publish-core-libraries.yml` 调用同一个流程；所有平台构建成功且源文件未在构建期间更新时，发布任务将通过检查的两个 NILRT 库文件同步到触发分支的 `addons/MassData-Parameter/lib/nilinuxrt64`。

## 1. 准备 SDK

工作流下载 [2017 Windows x64 SDK 归档](https://download.ni.com/support/softlib/labview/labview_rt/2017/Linux%20Toolchains/win32/oecore-i686-core2-64-toolchain-5.0.tar.bz2)，对照已固定的 SHA-256，然后只提取 `sysroots/core2-64-nilrt-linux`。归档中的 Windows 编译器不参与构建；使用 Ubuntu 的 `/usr/bin/gcc` 编译和链接。

**为什么不继续用 Ubuntu APT 安装新版 SDK？** [Ubuntu 托管试跑](https://github.com/NEVSTOP-LAB/CSM-MassData-Parameter-Support/actions/runs/51002199240) 用 `ni-ubuntu2404-drivers-2026Q3.deb` 注册 NI 静态源，成功安装 `ni-linuxrt-toolchain` `26.5.0.49352-0+f200`（GCC 13.4.0）并交叉编译。但产物要求 `GLIBC_2.38`，超过 `GLIBC_2.17` 上限，因此没有上传候选库。

### 切换依据

[独立试跑](https://github.com/NEVSTOP-LAB/CSM-MassData-Parameter-Support/actions/runs/51018173018) 使用 Ubuntu 24.04 自带的 GCC，只从上面的 2017 SDK 解出目标 sysroot（不运行其中的 Windows 编译器）。编译时确认启动对象和链接的 `libc.so.6` 都来自该 sysroot。产物最高需要 `GLIBC_2.17`，通过了 ELF 和依赖检查，也在 manylinux2014 容器里立即解析符号并成功加载，报告 C ABI 版本为 `2`。

项目维护者确认该次运行的候选库在 NILRT 真机上验证可用；设备型号和运行时版本未记录。现正式发布复用这套 Ubuntu 构建及检查步骤，旧的 Windows 构建和独立实验不再运行。

## 2. 生成候选文件

推送核心、测试、相关脚本或工作流变更后，在 **Actions → Publish core libraries** 查看 NILRT 构建和回写结果。以 `Dev_2026Q4` 为目标的 PR 中若修改相关文件，**Build NILRT candidate** 单独生成候选文件，不回写。仓库默认分支包含此 workflow 后，也可以从 Actions 页面手动触发候选构建。

同一个 Ubuntu 任务完成两步：

1. **编译并暂存**：用 CMake 和 Ninja 构建，检查启动对象和链接的 `libc.so.6` 都来自目标 sysroot，再将 `.so` 和 `.so.1` 复制成两个独立文件。`.so.1` 是库声明的运行时名字。
2. **检查并上传**：检查 ELF 架构、运行时名字和依赖，确认所需 glibc 符号版本不高于 2.17，并在 glibc 2.17 容器里加载库、解析读写符号及调用 ABI 版本接口。全部通过才上传 `nilinuxrt64-candidate-<构建提交 SHA>`。

### 本地复用同一构建配置

在 Ubuntu 24.04 x64 上准备 GCC、CMake、Ninja、binutils、curl、GNU tar 和 Docker。参照 [构建工作流](../.github/workflows/build-ni-linux-rt.yml) 的三个 `run:` 段从仓库根目录依次运行：下载并校验归档、指定 sysroot 构建、检查并加载。工作流通过 `GITHUB_ENV` 把 `NILRT_SYSROOT` 传给下一步；本地使用 `export NILRT_SYSROOT=实际的绝对路径`，并把 `RUNNER_TEMP` 设成专用的临时目录。安装前缀下的 `linux64` 只是 CMake 暂存目录。更换 SDK 时使用新的构建目录，不要复用旧的 CMake 缓存。

## 3. 在设备上验证

从成功的 Actions 运行页面下载 `nilinuxrt64-candidate-<构建提交 SHA>`。把两个库文件放到 NI Linux RT x64 测试设备的独立目录，不覆盖已部署的库。让 LabVIEW 测试程序明确加载该目录下的新库，确认能写入并读回已知数据；再在同一进程通过不同路径加载两份库，确认同一区域的数据和最近读取状态一致。

记录设备型号、NI Linux RT 和 LabVIEW RT 版本、Actions 运行链接及产物对应的提交 SHA，并记录结果。**ELF 检查不是设备验证。**更换 SDK 或修改兼容性基线时，先用候选构建重新上机验证，再将变更合入自动发布流程。
