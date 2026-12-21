# C 接口约定

头文件是 `core/include/csm_massdata.h`，动态库名是 `csm_massdata`，文件名带架构标记，例如 `csm_massdata.x86.dll`、`csm_massdata.x64.dll`、`libcsm_massdata.x64.so`、`libcsm_massdata.arm64.so`。公开符号使用 C 调用约定，ABI 版本为 2。配置容量和状态容量均使用 I32；状态结构体依次包含 `int32_t start`、`size` 和 `total`，对应 LabVIEW 状态簇。

同一区域的所有进程须使用 ABI 版本 2 的核心库。平台与最低环境要求见根目录 README 的兼容性说明：Windows DLL 静态链接 C 运行时且仅依赖 `KERNEL32.dll`，Linux 预编译库最低 glibc 为 2.17。

## 区域

进程第一次调用核心时确定区域，之后在本进程内不可更改。确定顺序如下：

1. 环境变量 `CSM_MASSDATA_ARENA` 非空时直接使用该名称。
2. 否则沿当前进程的父进程链查找最近的 LabVIEW 进程；找到时使用 `labview-<该进程号>`。
3. 否则使用 `process-<当前进程号>`。

`CSM_MASSDATA_ARENA` 达到 128 字节或无法转换为 UTF-8 时返回 `ERR_ARENA_NAME`；`CSM_MASSDATA_RUNTIME_DIR` 达到 1024 字节、无法转换或不是绝对路径时返回 `ERR_IO`。两者都不退回默认值。

同一用户、会话和 `CSM_MASSDATA_RUNTIME_DIR` 下，同名区域互相可见。Windows 默认目录是 `%LOCALAPPDATA%\CSM\MassData\s<会话>\`，Linux 使用 `XDG_RUNTIME_DIR`、`/dev/shm` 或 `/tmp` 下的 `csm-massdata-<uid>`。目录名由区域名散列得到，控制记录保存完整区域名。

不同 LabVIEW 实例有不同的进程号，默认落在不同区域。加载在该实例进程内的功能库，以及它启动并调用核心的子进程，都解析到同一个 `labview-<进程号>`；Linux 上的 `labview64` 也会被识别。Application Builder 生成的 EXE 或其他非 LabVIEW 进程名不会自动归入 LabVIEW 区域，宿主与参与者必须显式设置相同的 `CSM_MASSDATA_ARENA`。不在 LabVIEW 进程树中的独立程序默认按自身进程号隔离。由共享宿主进程代管并服务多个 LabVIEW 实例的调用也必须显式指定区域。

父进程链在以下情况中断，退回 `process-<当前进程号>`：

- Windows：父进程已退出、进程号已被复用（创建时间不早于子进程），或无法以查询权限打开，例如提权运行的 LabVIEW 启动的非提权子进程。
- POSIX：父进程信息从 `/proc/<进程号>/stat` 读取；没有 `/proc` 的系统（如 macOS）总是使用当前进程号。

这些场景需要在所有参与进程中显式设置相同的 `CSM_MASSDATA_ARENA`。

数据区是映射文件，可能被操作系统换出，不保证始终驻留物理内存。同一进程可加载不同路径的核心库副本；使用同一区域的副本通过文件锁同步，并共享该进程的最近读取状态。所有副本须使用支持此行为的核心版本；旧版本副本的最近读取状态仍各自独立。

## 位数

共享记录使用固定宽度整数和显式打包，不保存指针，32 位和 64 位进程可以打开同一区域。已验证 Windows x86 写入、x64 读取以及反向。每个进程必须加载与自身位数匹配的核心库；Python、.NET 和 LabVIEW 进程的位数也必须与加载的核心库一致。

核心将区域容量限制为 1 GiB，使 32 位和 64 位参与者使用同一容量上限。32 位进程仍需把整个数据区映射到自己的地址空间；若该进程无法映射当前区域，会返回 `ERR_CACHE_TOO_SMALL`。

## 函数

- `CSM_ConfigMassDataParameterCacheSize(size, reset)`：在独占锁内配置容量。`reset` 为 0 时，容量与当前值相同则不切换数据区；容量不同则替换数据区并从旧写游标 + 1 继续。`reset` 非 0 时即使容量相同也重建数据区，写游标、最早有效游标和最近读写状态归零。成功配置后本进程最近读状态归零；旧参数不检测数据区替换；失败时保留原数据区。
- `CSM_ConvertMassDataToArgument`、`CSM_ConvertMassDataToArgumentWithDataType`：先验证参数字符串输出容量，再写入字节并生成 `<MassData>Start:<N>;Size:<N>[;DataType:<T>]`。输出容量不足时不提交写入。
- `CSM_MassDataResolveArgument(argument, data_size_out, is_simulated_out)`：验证普通缓存引用或模拟描述；成功时返回状态码 `OK`，通过 `data_size_out` 写入所需字节数，并在 `is_simulated_out` 非空时写入模拟标志，不复制或生成数据。模拟描述为 `1`，普通引用和空参数为 `0`；失败时不写入模拟标志。
- `CSM_ConvertArgumentToMassData`：复制缓存引用的数据，或解析模拟描述并生成数据。空参数返回零字节；缓冲不足时在写入前返回所需大小。调用返回后，内存由调用者持有。
- `CSM_MassDataDataTypeString`：查找 `DataType:` 后、下一个分号前的类型标签；非空 `argument_dup` 接收输入副本。
- `CSM_MassDataParameterStatus`：返回本进程最近一次成功读、区域最近一次成功写和当前容量。
- `CSM_MassDataGetArenaInfo`：返回容量、当前数据代、写游标、最早有效游标和区域实例标识，用于部署诊断和测试。
- `CSM_MassDataGetAbiVersion`：返回当前接口版本。

核心不返回需要调用者释放的指针。所有输出写入调用者缓冲区；参数和数据的所有权仍属于调用者。`Size` 为零时数据指针可以为空。

`CSM_MASSDATA_MAX_DATATYPE_LEN` 为兼容保留的缓冲区参考值，不限制类型字符串长度；调用者根据输入长度提供输出缓冲区。

## 模拟参数

V2 的解码接口接受以下模拟描述；`DataType` 或其缩写 `DT` 必须存在。LabVIEW 调用方可从 prototype 获取类型后写入描述。解码入口解析描述并调用模拟函数，直接生成 LabVIEW 扁平化数据，不读写共享缓存或改变缓存状态；V1 FGV 不支持模拟功能。输出缓冲区由调用者提供，模拟生成与其他核心调用可以并发执行。普通缓存引用不要求 `DataType`。

```text
<MassData>Sim:Sine;DataType:Waveform
<MassData>Sim:Sine;DataType:1D Double Float
<MassData>Sim:Sine;DT:1D DBL;Amp:2;freq:5
<MassData>Sim:Ramp;DT:1D I32;Start:0;Inc:1;Cnt:1000
<MassData>Sim:Pulse;DT:1D Boolean;Per:100;Hi:50
<MassData>Sim:Pulse;DT:1D DBL;Per:100;Hi:50
<MassData>Sim:Triangle;DT:1D DBL;Freq:5
<MassData>Sim:Square;DT:Waveform;Freq:5
<MassData>Sim:Sawtooth;DT:1D SGL;Freq:5
<MassData>Sim:Noise;DT:1D DBL;Amp:2;Seed:7
```

`Sim` 的值可为 `Sine`、`Ramp`、`Pulse`、`Triangle`、`Square`、`Sawtooth`、`Noise`。`DataType` 可为 `Waveform`、`1D Double Float`（或 `1D DBL`）、`1D SGL`、`1D I8/I16/I32/I64`、`1D U8/U16/U32/U64` 或 `1D Boolean`，大小写不敏感。字段顺序不限，标签不区分大小写，允许字段两侧空格或制表符；只接受下表列出的完整名称或缩写。除 `DataType` 外的字段可省略，使用对应默认值。重复的 `DataType` / `DT` 以第一次出现的值为准，后续值忽略；首次值无效时仍报错。其他重复、未知或不适用的字段报错。数值使用点作为小数分隔符，支持十进制和科学记数法，不接受非有限值或超出浮点表示范围的数值。

| 字段 | 缩写 | 默认值 | 含义 |
| --- | --- | --- | --- |
| `DataType` | `DT` | 必填 | 目标数据类型 |
| `Amplitude` | `Amp` | `1` | 周期波或噪声幅值 |
| `Frequency` | `Freq` | `10` | 周期波频率，Hz |
| `Phase` | `Ph` | `0` | 周期波初相位，弧度 |
| `Offset` | `Off` | `0` | 周期波或噪声偏移 |
| `SampleRate` | `SR` | `1000` | 采样率，Hz |
| `Count` | `Cnt` | `1000` | 点数 |
| `Start` | `St` | `0` | 斜坡首点 |
| `Step` | `Inc` | `1` | 斜坡步长 |
| `Period` | `Per` | `100` | 脉冲周期点数 |
| `High` | `Hi` | `50` | 每周期高电平点数 |
| `Seed` | `Sd` | `1` | 噪声种子，U32 整数 |

- `Sine`、`Ramp`、`Triangle`、`Square`、`Sawtooth` 和 `Noise` 支持 `Waveform` 及所有上述数值数组类型。`Sine` 和 `Ramp` 的第 `i` 点分别为 `Offset + Amplitude * sin(Phase + 2*pi*Frequency*i/SampleRate)` 和 `Start + i*Step`。
- 周期波令 `cycle` 为 `Phase/(2*pi) + Frequency*i/SampleRate` 的小数部分，范围为 `[0, 1)`。`Triangle`、`Square`、`Sawtooth` 分别输出 `Offset + Amplitude * shape`，其中 `shape` 依次为 `1 - 4*abs(cycle - 0.5)`、`cycle < 0.5 ? 1 : -1`、`2*cycle - 1`。
- `Noise` 输出均匀伪随机数 `Offset + Amplitude * u`，`u` 的范围为 `[-1, 1)`。每次生成从 `Seed` 开始独立计算：U32 状态按 `state = state * 1664525 + 1013904223` 模 `2^32` 更新，`u = state / 2147483648 - 1`；相同参数生成相同数据。`Noise` 不接受 `Frequency` 或 `Phase`。
- 整数数组的采样值四舍五入，正负半值均远离零；超出目标类型范围时饱和到最小值或最大值。整数斜坡的整数起点和步长按精确整数运算，支持完整 U64/I64 范围；其他数值按二进制双精度计算。
- `Pulse` 支持 `Waveform`、所有上述数值数组及 `1D Boolean`。每周期前 `High` 点为 `1`（Boolean 为 `true`），其余为 `0`（Boolean 为 `false`）；`Period` 和 `High` 是 U32 整数，`Period > 0` 且 `High <= Period`。
- `SampleRate` 必须大于零且倒数有限。`Ramp`、`Pulse` 和 `Noise` 仅在输出 `Waveform` 时接受该字段。
- `Count` 是 `0..1000000` 的整数。`Waveform` 使用零时间戳、`dt = 1/SampleRate`、空错误簇和空属性；数组使用大端长度及大端元素。
- `CSM_MassDataResolveArgument` 可查询模拟描述所需字节数；`CSM_ConvertArgumentToMassData` 在缓冲不足时返回 `ERR_BUFFER_TOO_SMALL` 和所需大小。缺少类型、其他字段重复或非法描述返回 `ERR_PARSE`，未知数据类型返回 `ERR_INVALID_ARG`。
- `CSM_MassDataDataTypeString` 保持原有查找 `DataType:` 的行为；普通缓存引用的解析和存储逻辑不变。
- 若通过 CSM 消息传递，必须保证分号等分隔符经过现有参数转义规则处理后，完整描述能够到达解码入口。

例如，查询 `<MassData>Sim:Sine;DT:1D DBL;Cnt:2` 时，状态码为 `OK`，`data_size_out` 为 20 字节，`is_simulated_out` 为 `1`。使用该大小分配缓冲区后，可将同一描述传给 `CSM_ConvertArgumentToMassData`。不需要模拟标志时，第三个参数传入 `NULL`。

## 参数和失效

`Start` 是环形缓冲区位置。`reset` 为 0 时，内部写游标在容量调整后继续递增，因此调整容量后的首个 `Start` 不保证为零；`reset` 非 0 时数据区重建且写游标归零，首个 `Start` 为 0。容量变化、重置或数据覆盖后，旧参数仍指向当前位置，不能判断原数据是否仍然存在。

`Start` 必须小于当前容量，`Size` 不得大于当前容量。参数不含区域身份，不能跨区域或跨机器使用。

## 返回状态

| 状态 | 含义 |
| --- | --- |
| `OK` | 成功 |
| `ERR_INVALID_ARG` | 空指针、零容量或非法数据类型 |
| `ERR_BUFFER_TOO_SMALL` | 调用者缓冲区不足 |
| `ERR_PARSE` | 参数语法错误 |
| `ERR_OVERWRITTEN` | 保留状态码，当前接口不检测覆盖 |
| `ERR_CACHE_TOO_SMALL` | 数据大于当前容量 |
| `ERR_NO_MEMORY` | 分配或长度计算失败 |
| `ERR_IO` | 文件、映射或系统锁操作失败，或运行目录变量无效 |
| `ERR_ABI_MISMATCH` | 区域由不兼容的核心接口版本创建 |
| `ERR_ARENA_NAME` | 区域名无效、过长，或散列目录中的名称与请求名称冲突 |

`CSM_MassDataResolveArgument` 检查位置和大小，可用于分配前校验。两次调用之间数据可能被覆盖，读取不会报告覆盖。

## 接口线程安全

- 所有导出函数均可从同一进程的任意线程并发调用。
- 输入与输出缓冲区归调用者所有；并发调用不得共享同一输入或输出缓冲区。
- 读取之间可并行；写入与容量调整独占执行；并发调用的结果与某个串行执行顺序一致，参数覆盖与失效规则不因并发改变。
- `CSM_MassDataDataTypeString`、`CSM_MassDataGetAbiVersion` 和模拟描述解码不访问共享状态。
- 进程退出期间访问共享区域的新调用返回 `ERR_IO`；退出清理等待已进入共享区域的调用结束。
- POSIX `fork()` 在已进入的调用结束后执行；子进程首次调用时重新附加到同一区域。

## 线程与进程

每个核心库副本由本地读写锁协调线程，不同副本和进程由操作系统文件锁协调。读取复制期间持有共享锁，写入和配置持有独占锁。本地读写锁采用写优先排队，持续的读负载不会无限推迟同副本写入；POSIX 上同时配置读写锁写优先属性。每个副本保持一个访问锁句柄，并将本副本的并发读者合并到共享文件锁中。最近读取状态按进程和区域隔离，同一进程的不同副本共享该状态。

写入者先独占 `gate.lock` 再等待访问锁，取得访问锁后释放 `gate.lock`。读者在取得或加入共享访问锁前确认 `gate.lock` 未被独占；有写入者等待时，本进程的新读者等已有读者全部退出后再排队。持续的读负载不会使其他进程的写入无限等待。

参与者首次使用后核心在当前进程保持加载。首个参与者创建或重置区域，后续参与者按名附加。正常退出时核心先停止接受新调用并等待已进入的调用结束，再尝试删除最后一个参与者的区域文件；Windows 上先解除本进程的映射并关闭锁句柄。下次附加会扫描同一运行目录，只清理能同时 try-lock `init.lock` 和 `life.lock` 的陈旧区域。

附加时取得 `init.lock` 后确认锁住的仍是目录中当前的文件；锁文件或区域目录在等待期间被退出的参与者删除时，重新打开并重试，约 2 秒后仍失败则返回 `ERR_IO`。清理和退出删除只在锁住当前 `init.lock` 时执行。

POSIX 上 `fork()` 出的子进程不沿用父进程的句柄和映射，首次调用时用父进程的区域名重新附加；多线程进程中调用 `fork()` 会等待已进入的核心调用结束；子进程退出不影响父进程的区域。

进程异常退出后，文件锁由系统释放，下一次操作进入恢复流程：

- 数据文件完好时，只把最早有效游标推进到未完成写入的结束位置减去容量；未被这次写入覆盖的旧数据仍可读取，写游标保持在未完成写入的起点。
- 数据文件缺失或尺寸不符，或活动控制记录无效时，丢弃全部旧数据，有效范围从旧写游标之后重新开始。

旧格式参数不能识别失效范围，可能读取已覆盖或部分写入的数据。

`CSM_MASSDATA_RUNTIME_DIR` 可用于隔离测试或改变共享目录，必须是绝对路径；Windows 支持盘符路径和 UNC 路径。所有参与者必须使用相同值。POSIX 上运行目录及区域目录必须由当前用户拥有且组/其他用户不可访问，文件按已校验的目录描述符打开。区域名、用户和会话不构成访问认证；同一范围内的进程能读写其中的数据。
