# NI Linux RT x64 交叉编译

这个流程用 GitHub 托管的 Ubuntu 24.04 runner 生成并检查 NI Linux RT x64 的 `.so`。**Ubuntu 是编译机器，NI Linux RT 才是运行目标。**这里用的是 NI 工具链所带的 sysroot（目标系统的头文件和运行库），不是 Ubuntu 的开发环境。

候选构建使用 `build-ni-linux-rt.yml`，与自动提交库文件的 `publish-core-libraries.yml` 分开。它只上传待上机验证的文件，不会改写 `addons/MassData-Parameter/lib/nilinuxrt64`。

## 1. 准备 SDK

跟随 NI 的 [Linux 安装方式](https://nilrt-docs.ni.com/cross_compile/config_dev_system.html#id2)，先注册 NI 软件源，再用 APT 安装 `ni-linuxrt-toolchain`。[2026 Q3 官方压缩包](https://download.ni.com/support/softlib/MasterRepository/LinuxDrivers2026Q3/NILinux2026Q3DeviceDrivers.zip) 中的 `ni-ubuntu2404-drivers-2026Q3.deb` 只是软件源注册包，不是编译器本身。工作流选择这个带季度号的静态源，而不使用持续更新的 stream 源，并把实际安装的工具链版本写入日志。

APT 路线使用新版 SDK，**不是旧 Windows 2017 SDK 的等价替换**。新版 sysroot 可能生成需要更高 glibc 版本的库，因此仍按项目原来的 2.17 上限检查。

[Ubuntu 托管试跑](https://github.com/NEVSTOP-LAB/CSM-MassData-Parameter-Support/actions/runs/51002199240) 安装了 `ni-linuxrt-toolchain` `26.5.0.49352-0+f200`（GCC 13.4.0）。交叉编译成功，产物通过了 ELF 架构、运行时名字和读写导出符号检查，但要求 `GLIBC_2.38`，超过项目的 `GLIBC_2.17` 上限，因此没有上传候选库。若要继续支持 2.17，应换用面向旧目标系统的 NI SDK 并重新检查，而不是放宽检查来发布此产物。

## 2. 生成候选文件

推送此 workflow 文件的变更，或在以 `Dev_2026Q4` 为目标的 PR 中更新核心与检查脚本，都会触发构建。打开仓库的 **Actions → Build NI Linux RT candidate** 查看任务。仓库默认分支包含此 workflow 后，也可以从 Actions 页面手动触发。

构建日志分两段：

1. **安装并编译**：注册 NI 软件源，用 CMake 和 Ninja 交叉编译，把 `.so` 和 `.so.1` 复制成两个独立文件。`.so.1` 是库声明的运行时名字。如果下载收到 403，先确认 runner 能访问 NI 的下载站；如果显示找不到 `ni-linuxrt-toolchain`，先检查 `apt-cache policy ni-linuxrt-toolchain` 的输出。
2. **检查 ELF**：检查两个文件内容一致、是 x86-64 共享库、运行时名字和读写导出符号正确、依赖符合允许列表，且所需 glibc 符号版本不高于 2.17。通过后才上传 `nilinuxrt64-candidate-<构建提交 SHA>`；检查未通过时不发布候选库。

### 本地复用同一构建配置

在 Ubuntu 24.04 上从官方压缩包提取 `.deb`，在它所在目录执行：

```bash
sudo apt-get install ./ni-ubuntu2404-drivers-2026Q3.deb
sudo apt-get update
sudo apt-get install ni-linuxrt-toolchain cmake ninja-build binutils
```

工具链默认安装在 `/usr/local/oecore-x86_64`。从仓库根目录执行：

```bash
cmake -S core -B build/ni-linux-rt -G Ninja \
  -DCMAKE_TOOLCHAIN_FILE=cmake/ni-linux-rt-x64.cmake \
  -DCMAKE_BUILD_TYPE=Release -DBUILD_TESTING=OFF -DCSM_BUILD_FEATURE_EXAMPLE=OFF
cmake --build build/ni-linux-rt --parallel
cmake --install build/ni-linux-rt --prefix "$PWD/build/ni-linux-rt-install"
```

安装前缀下的 `linux64` 是 CMake 暂存目录，不表示使用了桌面 Linux 工具链。切换 SDK 时使用新的构建目录，不要复用旧的 CMake 缓存。

## 3. 在设备上验证

从成功的 Actions 运行页面下载 `nilinuxrt64-candidate-<构建提交 SHA>`。把两个库文件放到 NI Linux RT x64 测试设备的独立目录，不覆盖已部署的库。让 LabVIEW 测试程序明确加载该目录下的新库，确认能写入并读回已知数据；再在同一进程通过不同路径加载两份库，确认同一区域的数据和最近读取状态一致。

记录设备型号、NI Linux RT 和 LabVIEW RT 版本、Actions 运行链接及产物对应的提交 SHA，并记录结果。**ELF 检查不是设备验证。**设备验证前，不把候选文件接入自动回写，也不把仓库中原有手工产物视为这次构建的结果。
