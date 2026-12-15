# C 接口约定

头文件是 `core/include/csm_massdata.h`，动态库名是 `csm_massdata`。公开符号使用 C 调用约定，结构体只由固定宽度整数组成。

## 区域

进程第一次调用核心时确定区域，之后在本进程内不可更改。确定顺序如下：

1. 环境变量 `CSM_MASSDATA_ARENA` 非空时直接使用该名称。
2. 否则沿当前进程的父进程链查找最近的 LabVIEW 进程；找到时使用 `labview-<该进程号>`。
3. 否则使用 `process-<当前进程号>`。

同一用户、会话和 `CSM_MASSDATA_RUNTIME_DIR` 下，同名区域互相可见。Windows 默认目录是 `%LOCALAPPDATA%\CSM\MassData\s<会话>\`，Linux 使用 `XDG_RUNTIME_DIR`、`/dev/shm` 或 `/tmp` 下的 `csm-massdata-<uid>`。目录名由区域名散列得到，控制记录保存完整区域名。

不同 LabVIEW 实例有不同的进程号，默认落在不同区域。加载在该实例进程内的功能库，以及它启动并调用核心的子进程，都解析到同一个 `labview-<进程号>`。不在 LabVIEW 进程树中的独立程序默认按自身进程号隔离。需要跨这些边界共享时，所有参与者必须显式设置相同的 `CSM_MASSDATA_ARENA`。由共享宿主进程代管并服务多个 LabVIEW 实例的调用不在默认自动共享范围内，必须显式指定区域。

数据区是映射文件，可能被操作系统换出，不保证始终驻留物理内存。同一进程只应加载一份核心库；模块副本各自持有进程内锁，不能组成一个锁域。

## 位数

共享记录使用固定宽度整数和显式打包，不保存指针，32 位和 64 位进程可以打开同一区域。已验证 Windows x86 写入、x64 读取以及反向。每个进程必须加载与自身位数匹配的核心库；Python、.NET 和 LabVIEW 进程的位数也必须与加载的核心库一致。

32 位进程把整个数据区映射到自己的地址空间，因此区域容量必须能由该进程映射；64 位进程可以把容量配置得更大，但这样的区域不能由 32 位参与者访问。跨位数使用时应按最小参与者的地址空间配置容量。

## 函数

- `CSM_ConfigMassDataParameterCacheSize(size)`：在独占锁内替换数据区。成功后区域内所有旧参数失效，最近读写状态归零。失败时保留原数据区。
- `CSM_ConvertMassDataToArgument`、`CSM_ConvertMassDataToArgumentWithDataType`：写入字节并生成 `<MassData>Start:<N>;Size:<N>[;DataType:<T>]`。写入成功后才格式化输出；输出容量不足时数据已写入，但函数返回缓冲不足。
- `CSM_MassDataResolveArgument`：解析参数并确认当前数据范围有效，返回所需字节数，不复制数据。
- `CSM_ConvertArgumentToMassData`：复制参数引用的数据。缓冲不足时在复制前返回所需大小。调用返回后，内存由调用者持有。
- `CSM_MassDataDataTypeString`：解析并返回类型标签；非空 `argument_dup` 接收输入副本。
- `CSM_MassDataParameterStatus`：返回区域最近一次成功读、成功写和当前容量。
- `CSM_MassDataGetArenaInfo`：返回容量、当前数据代、写游标、最早有效游标和区域实例标识，用于部署诊断和测试。
- `CSM_MassDataGetAbiVersion`：返回当前接口版本。

核心不返回需要调用者释放的指针。所有输出写入调用者缓冲区；参数和数据的所有权仍属于调用者。`Size` 为零时数据指针可以为空。

## 参数和失效

`Start` 在容量调整后继续递增，不回到零。容量或区域被替换后，旧参数满足 `Start` 小于最早有效游标的条件，返回 `CSM_MASSDATA_ERR_OVERWRITTEN`。

有效范围是 `[floor, write_total)`，其中缓冲区容量改变时 `floor` 也随容量推进。`Size` 为零时只要求起点位于有效范围。参数不含区域身份，不能跨区域或跨机器使用。

## 返回状态

| 状态 | 含义 |
| --- | --- |
| `OK` | 成功 |
| `ERR_INVALID_ARG` | 空指针、零容量或非法数据类型 |
| `ERR_BUFFER_TOO_SMALL` | 调用者缓冲区不足 |
| `ERR_PARSE` | 参数语法错误 |
| `ERR_OVERWRITTEN` | 数据已被覆盖或已因恢复而失效 |
| `ERR_CACHE_TOO_SMALL` | 数据大于当前容量 |
| `ERR_NO_MEMORY` | 分配或长度计算失败 |
| `ERR_IO` | 文件、映射或系统锁操作失败 |
| `ERR_ABI_MISMATCH` | 区域由不兼容的核心接口版本创建 |
| `ERR_ARENA_NAME` | 区域名为空或过长 |

`CSM_MassDataResolveArgument` 与读取接口在数据有效性和大小两方面的检查顺序不同：解析和大小检查先于数据有效性检查，读取接口在缓冲区足够后才检查覆盖。需要先分配再读取的调用者应先用 `CSM_MassDataResolveArgument`，再分配，再读取；两次调用之间数据可能被覆盖，第二次按覆盖错误返回。

## 线程与进程

同一进程内由本地读写锁协调线程，进程间由操作系统文件锁协调。读取复制期间持有共享锁，写入和配置持有独占锁。读取状态更新在复制后使用独占锁，若期间发生容量调整，则不覆盖新区域的最近状态。

参与者首次使用后核心在当前进程保持加载。首个参与者创建或重置区域，后续参与者按名附加。最后一个参与者断开时删除区域数据；进程异常退出后，文件锁由系统释放，下一次操作进入恢复流程。恢复会丢弃未完成写入和全部旧数据，不会把部分写入返回给读者。

`CSM_MASSDATA_RUNTIME_DIR` 可用于隔离测试或改变共享目录。所有参与者必须使用相同值。区域名、用户和会话不构成访问认证；同一范围内的进程能读写其中的数据。
