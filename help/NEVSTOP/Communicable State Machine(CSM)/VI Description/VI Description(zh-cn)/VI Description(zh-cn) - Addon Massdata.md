# CSM Massdata Addon

## API

> [!NOTE]
> <b>CSM Massdata参数支持</b>
>
> CSM Massdata参数支持提供了一种高效的参数传递机制，用于在CSM中传递大量数据。通过使用内存高效的引用机制而非直接传输数据，从而提高了参数传递的效率和性能。
> - CSM Massdata定义的参数类型为`<MassData>`，可以通过CSM - Argument Type VI获取。
> - CSM Massdata数据传输是完全无损的，但不适合存储需要无限期持久化的数据。
>
> 注意: Massdata Support内部使用循环缓冲区机制，同一应用程序内的所有CSM模块共享相同的Massdata缓冲区空间。当缓冲区满时，新数据将从开始位置覆盖旧数据。因此需要设置合理的缓冲区大小，确保数据在使用完毕前未被覆盖，避免数据丢失。

> [!NOTE]
> <b>CSM Massdata参数格式</b>
>
> 典型的Massdata数据格式为: `<MassData>Start:8057;Size:4004;DataType:1D I32`。其中:
> - `Start`: 数据在内存中的起始地址
> - `Size`: 数据的大小(字节数)
> - `DataType(optional)`: 数据的类型，由CSM Data Type String VI定义

> [!NOTE]
> <b>CSM Massdata模拟参数格式(Sim)</b>
>
> 共享核心 V2 的解码接口支持通过 `<MassData>Sim:` 描述直接生成模拟数据，不读写共享缓存，也不改变缓存写入和读取状态。`DataType`(缩写 `DT`)必填，旧 FGV 实现不支持模拟功能。示例:
> - `<MassData>Sim:Sine;DataType:Waveform`
> - `<MassData>Sim:Sine;DT:1D DBL;Amp:2;Freq:5`
> - `<MassData>Sim:Ramp;DT:1D I32;Start:0;Inc:1;Cnt:1000`
> - `<MassData>Sim:Pulse;DT:1D Boolean;Per:100;Hi:50`
> - `<MassData>Sim:Noise;DT:1D DBL;Amp:2;Seed:7`
>
> `Sim` 支持 `Sine`、`Ramp`、`Pulse`、`Triangle`、`Square`、`Sawtooth`、`Noise`。`DataType` 支持 `Waveform`、`1D Double Float`(或 `1D DBL`)、`1D SGL`、`1D I8/I16/I32/I64`、`1D U8/U16/U32/U64`、`1D Boolean`，大小写不敏感。标签不区分大小写，字段顺序不限，只接受下列完整名称或缩写；除 `DataType` 外均可省略并使用默认值:
> - `DataType` / `DT`: 必填，目标数据类型
> - `Amplitude` / `Amp`: 默认 `1`，周期波或噪声幅值
> - `Frequency` / `Freq`: 默认 `10`，周期波频率(Hz)
> - `Phase` / `Ph`: 默认 `0`，周期波初相位(弧度)
> - `Offset` / `Off`: 默认 `0`，周期波或噪声偏移
> - `SampleRate` / `SR`: 默认 `1000`，采样率(Hz)
> - `Count` / `Cnt`: 默认 `1000`，点数，范围 `0..1000000`
> - `Start` / `St`: 默认 `0`，斜坡首点
> - `Step` / `Inc`: 默认 `1`，斜坡步长
> - `Period` / `Per`: 默认 `100`，脉冲周期点数
> - `High` / `Hi`: 默认 `50`，每周期高电平点数
> - `Seed` / `Sd`: 默认 `1`，噪声种子(U32)
>
> `Sine`、`Ramp`、`Triangle`、`Square`、`Sawtooth`、`Noise` 支持 `Waveform` 及上述数值数组类型；`Pulse` 还支持 `1D Boolean`。重复的 `DataType` / `DT` 以第一次出现的值为准，其他重复、未知或不适用的字段报错；不支持的组合、非有限值、超出范围的 `Count`、`SampleRate <= 0`、`Period` / `High` 越界均报错。在 CSM 消息中传递时需按现有参数转义规则处理分号等分隔符。完整规则见 `docs/c-abi.md` 的模拟参数章节。

> [!NOTE]
> <b>条件禁用符号</b>
>
> 插件公开 VI 通过条件禁用结构选择共享核心实现：`CSM_MASSDATA_VERSION==2` 分支调用共享核心库，`Default` 分支保留旧 FGV 实现。本仓库工程在 `CCSymbols` 中定义 `CSM_MASSDATA_VERSION,2`。在其他 LabVIEW 工程中使用这些 VI 时，需要在该工程的条件禁用设置中定义同名符号，否则公开 VI 使用旧 FGV 实现。详细说明见 `docs/labview.md`。

### CSM - Config MassData Parameter Cache Size.vi
配置Massdata后台缓存大小，默认值为50 MB。

建议配置适当的缓存大小: 不要太大(避免浪费内存)，也不要太小(防止频繁覆盖)。可以利用提供的调试工具监控缓存使用情况，确定最佳配置。

> [!WARNING]
> 建议不要在运行过程中调整缓存大小，调整缓存会重新分配内存，正在运行中的数据会丢失。
> 推荐在应用程序启动前就配置缓存大小，确保缓存大小符合应用需求。

> - Ref: CSM Massdata参数支持


-- <b>输入控件(Controls)</b> --
- <b>Size (50M)</b>: 缓存大小，单位为字节(Byte)。
- <b>Reset</b>: 为 true 时重建数据区，并将读写位置和状态重置为 0。默认值为 false。

### CSM - Convert Argument to MassData.vim
将Massdata参数转换为原始数据。

共享核心 V2 同时支持普通缓存引用和 `<MassData>Sim:` 模拟描述；模拟描述直接生成数据，不访问共享缓存。

> - Ref: CSM Massdata参数格式

-- <b>输入控件(Controls)</b> --
- <b>MassData Argument</b>: 输入的Massdata参数。
- <b>Type</b>: 数据类型。

-- <b>输出控件(Indicators)</b> --
- <b>Data</b>: 恢复出的原始数据。

### CSM - Convert MassData to Argument.vim
将数据转换为Massdata参数，此转换得到的Massdata参数不包含数据类型信息。

> - Ref: CSM Massdata参数格式

-- <b>输入控件(Controls)</b> --
- <b>Data</b>: 输入数据。

-- <b>输出控件(Indicators)</b> --
- <b>MassData Argument</b>: 转换后的Massdata参数。

### CSM - Convert MassData to Argument With DataType.vim
将数据转换为Massdata参数，此转换得到的Massdata参数包含数据类型信息。

> - Ref: CSM Massdata参数格式

-- <b>输入控件(Controls)</b> --
- <b>Data</b>: 输入数据。

-- <b>输出控件(Indicators)</b> --
- <b>MassData Argument</b>: 转换后的Massdata参数。

### CSM - MassData Data Type String.vi
从Massdata参数中提取数据类型字符串。

> - Ref: CSM Massdata参数格式

-- <b>输入控件(Controls)</b> --
- <b>MassData Argument</b>: 输入的Massdata参数。

-- <b>输出控件(Indicators)</b> --
- <b>MassData Argument(dup)</b>: 输入的 massdata 参数副本。
- <b>Data Type String</b>: 解析出的数据类型字符串。

### CSM - MassData Parameter Status.vi
读取Massdata后台缓存的状态信息。

-- <b>输出控件(Indicators)</b> --
- <b>Active Read Operation</b>: 上次读操作的信息，包括起始地址与长度。
- <b>Active Write Operation</b>: 上次写操作的信息，包括起始地址与长度。
- <b>Cache Size</b>: 后台缓存大小，单位为字节(Byte)。

### CSM - MassData Update Status Indicator.vi
辅助VI，用于根据缓存状态更新界面指定的Massdata缓存显示控件，可更加直观地展示缓存的使用情况。

-- <b>输入控件(Controls)</b> --
- <b>MassData Status Indicator</b>: Massdata缓存显示控件引用。

## 调试工具

### 查看CSM Massdata缓存状态(CSM-MassData Cache Status Viewer.vi)
CSM Massdata 缓存状态查看工具，可以直观地查看Massdata缓存的使用情况，帮助调试和优化缓存配置。

> - Ref: CSM Massdata参数支持
