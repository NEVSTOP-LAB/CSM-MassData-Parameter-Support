# CSM-Addon-MassData-Parameter-Support

[English](./README.md) | [中文](./README(zh-cn).md)

[![Image](https://www.vipm.io/package/nevstop_lib_csm_massdata_parameter_support/badge.svg?metric=installs)](https://www.vipm.io/package/nevstop_lib_csm_massdata_parameter_support/)
[![Image](https://www.vipm.io/package/nevstop_lib_csm_massdata_parameter_support/badge.svg?metric=stars)](https://www.vipm.io/package/nevstop_lib_csm_massdata_parameter_support/)
[![GitHub all releases](https://img.shields.io/github/downloads/NEVSTOP-LAB/CSM-MassData-Parameter-Support/total)](https://github.com/NEVSTOP-LAB/CSM-MassData-Parameter-Support/releases)

## 概述

CSM-MassData-Parameter-Support 是 Communicable State Machine (CSM) 框架的插件，用于在 CSM 模块间高效传递大型数据。它通过引用机制传递数据，而非直接将大型数据编码到 API 字符串中，从而突破了 API 字符串在大数据传输上的限制。

## 为什么需要 MassData Support？

在 LabVIEW 测试测量应用中，处理波形、一维/二维数组等大型数据类型十分常见，尤其是在高采样率和多通道系统中。使用传统 API 字符串方式传输此类数据存在以下问题：

- 纯文本编码带来额外的内存开销
- 大型数据的编解码性能开销较大
- 调试日志中充斥大量文本，可读性下降

## 工作原理

MassData Support 基于以下简单而有效的原理：

1. **编码**：将大型数据转换为紧凑的引用字符串（"地址"），而非直接编码数据本身
2. **传输**：通过 CSM 隐形总线传递该引用字符串
3. **解码**：接收端 CSM 模块根据引用字符串从共享内存中还原原始数据

引用字符串包含三个字段：`标志`、`起始位置` 和 `大小`，共同定位存储在共享内存缓冲区中的实际数据。

## 主要优势

1. **高效传输**：仅传递紧凑的引用字符串，无需复制完整数据
2. **节省内存**：大型数据只存储一份，无论有多少接收方
3. **日志简洁**：紧凑的引用字符串使 CSM 日志输出更简洁易读

## 数据生命周期

- MassData 内部使用循环缓冲区
- 缓冲区满后，新数据从头部开始覆盖旧数据
- 被覆盖的数据无法恢复，旧参数读取当前位置的数据，不检测覆盖
- 同一应用内的所有 CSM 模块共享同一 MassData 缓冲区

## 多线程安全

共享核心 v2（C ABI 版本 2）支持同一进程内的多个线程并发调用。完整约定见 [docs/c-abi.md](docs/c-abi.md)。

- 所有导出的 C 接口均可从任意线程并发调用；同一区域内的线程、同一进程内加载的多个库副本以及共享区域的进程由本地读写锁和操作系统文件锁协调。
- 读取可以并行；写入和容量配置独占执行，并发调用的结果与某个串行执行顺序一致。
- MassData 仍是单一循环缓冲区：并发写入可能覆盖已有参数引用的数据，旧参数读取当前位置，不检测覆盖。
- 输入与输出缓冲区归调用者所有；多个线程不得在无外部同步的情况下共享同一缓冲区。
- 进程退出期间核心停止接受访问共享区域的新调用并等待在途区域调用结束，新区域调用返回 `ERR_IO`；POSIX 上 `fork()` 出的子进程在首次访问区域时重新附加到同一区域。

以上并发约定适用于 `CSM_MASSDATA_VERSION==2` 选中的共享核心实现。

## 最佳实践

1. **避免长期持有数据**：不要使用 MassData 存储需要长期保留的数据
2. **合理配置缓存大小**：使用 `Config MassData Parameter Cache Size.vi` 设置缓冲区大小
   - 不要过大（避免浪费内存）
   - 不要过小（防止频繁覆盖）
3. **监控缓存使用情况**：使用内置调试工具观察缓存占用，调整最佳配置

## 安装

通过 VIPM（VI Package Manager）安装。安装后，可在 CSM 插件选板中找到。

## LabVIEW 共享核心实现

插件中的公开 VI 通过条件禁用结构选择共享核心实现：`CSM_MASSDATA_VERSION==2` 分支调用共享核心库，`Default` 分支保留旧 FGV 实现。本仓库工程在 `CCSymbols` 中定义 `CSM_MASSDATA_VERSION,2`。在其他 LabVIEW 工程中使用这些公开 VI 时，需要在该工程的条件禁用设置中定义同名符号，才能选中共享核心实现。详细说明见 [docs/labview.md](docs/labview.md)。

> [!NOTE]
> 未定义 `CSM_MASSDATA_VERSION==2` 时，公开 VI 使用 `Default` 分支中的旧 FGV 实现。

## 共享核心 v2 兼容性

共享核心 v2（`CSM_MASSDATA_VERSION==2`，C ABI 版本 2）保持公开 VI 名称与连接器不变，配置 VI 新增 `Reset` 输入（默认 `false`）。旧 FGV 分支与 v2 共享核心使用相同参数格式但存储各自独立，参数须由写入方所在实现读取。

预编译共享核心库与最低环境要求：

| 平台 | 库文件 | 环境要求 |
| --- | --- | --- |
| Windows x86 | `win32/csm_massdata.x86.dll` | Windows Vista 及以上 API 级别（PE 子系统 6.00）；仅导入 `KERNEL32.dll`，不依赖 VC++ 运行库 |
| Windows x64 | `win64/csm_massdata.x64.dll` | 同 Windows x86 |
| Linux x64 | `linux64/libcsm_massdata.x64.so` | glibc 2.17 及以上，通用 x86-64 |
| Linux ARM64 | `linux-arm64/libcsm_massdata.arm64.so` | glibc 2.17 及以上，ARMv8-A |
| NI Linux RT x64 | `nilinuxrt64/libcsm_massdata.x64.so` | glibc 2.17 及以上 |

- Linux 库在 manylinux2014 容器（CentOS 7、GCC 10）中构建，不依赖高于 `GLIBC_2.17` 的符号版本，覆盖 RHEL 7+、Debian 8+、Ubuntu 13.10+、AlibabaCloud 3 等发行版；AArch64 glibc 起始版本即 2.17，x64 与之一致。
- Windows 库静态链接 C 运行时，不要求目标机器安装 VC++ 可再发行组件，`dumpbin /dependents` 只显示 `KERNEL32.dll`。
- 同一区域的所有进程必须使用 ABI 版本 2 的核心库；32 位与 64 位进程可共享同一区域，同一进程可加载多个路径副本；区域中的 ABI 版本不兼容时返回 `ERR_ABI_MISMATCH`。
- 参数只包含 `Start`、`Size` 及可选 `DataType`，不包含区域身份和位数，不能跨区域或跨机器复用；旧 FGV 分支与 v2 共享核心不共享存储，参数须由写入方所在实现读取。
- 未提供 macOS、musl Linux（Alpine）及其他架构的预编译库。

> [!NOTE]
> NI Linux RT 尚无设备运行验证，见 [#50](https://github.com/NEVSTOP-LAB/CSM-MassData-Parameter-Support/issues/50)。

## 使用方法

1. 使用编码 VI 将大型数据转换为 MassData 参数
2. 通过 CSM 参数传递机制在模块间传递这些参数
3. 在接收端使用解码 VI 还原原始数据

共享核心 V2 的解码接口支持模拟描述，例如 `<MassData>Sim:Sine;DataType:1D DBL;Amp:2;Freq:5`；模拟数据直接生成，不访问共享缓存。`Sine`、`Ramp`、`Pulse`、`Triangle`、`Square`、`Sawtooth`、`Noise` 支持数值数组和 Waveform，`Pulse` 还支持 Boolean 数组。`CSM_MassDataResolveArgument` 可查询所需字节数和模拟标志。LabVIEW 调用方可从 prototype 获取必需的数据类型；现有解码 VI 处理模拟描述的行为尚未实测。旧 FGV 不实现模拟功能。类型和默认值见[模拟参数](docs/c-abi.md#模拟参数)。

## 示例

在示例文件夹中可找到以下演示：

1. MassData 参数格式
2. 在前面板显示 MassData 缓存状态
3. 在非 CSM 框架中使用 MassData
4. 在 CSM 框架中使用 MassData
5. 模拟 MassData（[参数](docs/c-abi.md#模拟参数)）
6. 与 C/C++、C#、Python 共享 MassData（[说明](docs/examples.md)）

## 开发环境

LabVIEW 2017 或更高版本

共享核心的设计、接口、构建和验证状态见 [docs](docs/README.md)。贡献指南与线程安全约束见 [CONTRIBUTING.md](CONTRIBUTING.md)。

## 许可证

本项目基于 MIT 许可证 — 详见 LICENSE 文件
