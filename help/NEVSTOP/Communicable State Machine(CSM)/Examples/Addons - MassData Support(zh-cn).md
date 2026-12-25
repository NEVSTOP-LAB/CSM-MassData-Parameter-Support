# CSM MassData Support Addon

> [!NOTE]
> 插件公开 VI 通过条件禁用结构符号 `CSM_MASSDATA_VERSION==2` 选择共享核心实现。本仓库工程在 `CCSymbols` 中定义 `CSM_MASSDATA_VERSION,2`；在其他 LabVIEW 工程中使用这些 VI 时，需要在该工程的条件禁用设置中定义同名符号，否则 `Default` 分支保留旧 FGV 实现。详细说明见 `docs/labview.md`。

## MassData参数格式 (1. MassData Argument Format.vi)

### Overview

Massdata 参数用于在 CSM 框架中传递大量数据，例如：数组、波形数据等。也用于无损的传递复杂数据类型数据等场景。本范例用于展示CSM API参数中支持的MassData参数格式。

### Introduction

本范例中模拟产生了两组数据：一组是I32数组数据，一组是波形数据，并将这两组数据转换为massdata 参数。

CSM的参数中支持的MassData参数格式如下：

```
<massdata>Start:8057;Size:4004;DataType:1D I32
```

每个部分的含义如下：

- <massdata>: 表示这是一个 MassData 参数。
- Start：MassData 数据在内存中的起始地址。
- Size：MassData 数据的大小（字节数）。
- DataType：(optional) MassData 数据的类型, 选择的打包函数不同，可以不包含该部分。

### Steps

- Step1: I32数组数据, 此部分选择的打包函数为`CSM - Convert MassData to Argument With DataType.vim`，因此包含DataType部分。
    - step1.1: 构造原始数据，在实际程序中来源与硬件采集、数据接收等情况。
    - step1.2: 调用`CSM - Convert MassData to Argument With DataType.vim`，将原始数据转换为massdata 参数。可以在前面板查看转换后的参数格式。
    - step1.3: 使用CSM - MassData Data Type String.vi 获取MassData 参数字符串中的数据类型。
    - step1.4: 使用CSM - Argument Type.vi 获取CSM参数标签，在这里是 <massdata>。
    - step1.5: 将 CSM massdata 参数转换回原始数据，可以在前面板查看转换后的数据，应该与原始数据完全匹配。

- Step2: 波形数据, 此部分选择的打包函数为`CSM - Convert MassData to Argument.vim`，因此不包含DataType部分。
    - step2.1: 构造原始数据，在实际程序中来源与硬件采集、数据接收等情况。
    - step2.2: 调用`CSM - Convert MassData to Argument.vim`，将原始数据转换为massdata 参数。可以在前面板查看转换后的参数格式，选择这个打包函数，不包含DataType部分。
    - step2.3: 使用CSM - Argument Type.vi 获取CSM参数标签，在这里是 <massdata>。
    - step2.4: 将 CSM massdata 参数转换回原始数据，可以在前面板查看转换后的数据，应该与原始数据完全匹配。


## 查看massdata缓存状态 (2. Show MassData Cache Status in FP.vi)

### Overview

Massdata 使用一个后台环形队列来缓存数据，队列的大小可以在CSM API参数中配置。本范例用于展示如何查看MassData缓存状态。

### Introduction

MassData 提供了一个帮助函数 CSM - MassData Update Status Indicator.vi，用于查看MassData缓存状态。本范例展示了如何使用这个函数。

### Steps

- step1: 使用 CSM - Config MassData Parameter Cache Size.vi 设置缓存大小，可以在界面直观的看到这个设置是生效的。
- step2: 每次循环中，构造一组新的数据。
- step3: 使用 CSM MassData 的API对数据进行打包解包，模拟实际程序中的使用情况。
- step4: 使用 CSM - MassData Update Status Indicator.vi 更新垂直方向的UI界面缓存状态控件刷新。
- step5: 使用 CSM - MassData Update Status Indicator.vi 更新水平方向的UI界面缓存状态控件刷新。
- Step6：循环间隔，每个循环会重复 step3~step4。
- Step7：(optional) 可以通过本插件提供的 CSM-Tool 更加快捷的查看MassData缓存状态。

## 在非CSM框架中使用MassData(3. MassData in Non-CSM Framework.vi)

### Overview

MassData 也可以在非CSM框架中使用。本范例用于展示如何在非CSM框架中使用MassData。

### Introduction

通过一个生产者消费者框架的范例，展示了如何在非CSM框架中使用MassData。数据生产者负责生产数据，将数据打包为MassData 参数，并通过队列传输给数据消费者，数据消费者负责消费数据，将MassData格式的数据解包为原始数据，并进行处理。本范例展示了这个过程。

### Steps

- step1: 使用 CSM - Config MassData Parameter Cache Size.vi 设置缓存大小。
- step2: 数据生产者循环
    - step2.1: 构造原始数据，在实际程序中来源与硬件采集、数据接收等情况。
    - step2.2: 调用 CSM - Convert MassData to Argument.vim 将原始数据转换为MassData参数。
    - step2.3: 将转换后的MassData参数通过队列传输给数据消费者。
- step3: 数据消费者循环
    - step3.1: 从队列中接收MassData 参数。
    - step3.2: 调用 CSM - Convert Argument to MassData.vim 将massdata 参数转换为原始数据。
    - step3.3: (optional) 使用 CSM - MassData Update Status Indicator.vi 更新UI界面缓存状态控件刷新。


## 在CSM框架中使用MassData(4. MassData in CSM.vi)

### Overview

本范例用于展示如何在CSM框架中使用MassData。

### Introduction

本范例通过一个生产者消费者的场景，展示了如何在CSM框架中使用MassData。

使用一个非CSM循环生成数据生产者负责生产数据，将数据打包为MassData 参数，并通过同步消息发送给作为数据消费者的CSM模块。本范例展示了这个过程。

### Steps

- step1: 使用 CSM - Config MassData Parameter Cache Size.vi 设置缓存大小。
- step2: 数据生产者循环，这个循环不是CSM模块。
    - step2.1: 构造原始数据，在实际程序中来源与硬件采集、数据接收等情况, 调用 CSM - Convert MassData to Argument.vim 将原始数据转换为MassData 参数。
    - step2.2: 使用 CSM - Wait and Send Message for Reply.vi 将数据作为 API: Update Waveform 的参数，发送给CSM模块，并标记发送者为Producer。
    - step2.3: 在 Generate 按钮为按下状态时，才发送数据。
    - step2.4: (optional) 使用 CSM - MassData Update Status Indicator.vi 更新UI界面缓存状态控件刷新。
- step3: 数据消费者循环，这个循环是CSM模块，名称为"CSM"。
    - step3.1: 在 API: Update Waveform 分支中，将收到的参数使用 CSM - Convert Argument to MassData.vim 将MassData 参数转换为原始数据并显示。
    - step3.3: (Optional) 其他分支和 template 一致，没有修改。
- step4: 程序退出过程中，使用 CSM - Wait and Send Message for Reply.vi 发送同步消息“Macro: Exit” 给 CSM 模块，使CSM模块退出。
## 模拟MassData (5. Simulate MassData.vi)

### Overview

共享核心 V2 支持通过 `<MassData>Sim:` 描述直接生成模拟数据，用于演示、测试和验证 MassData 参数传递。模拟数据不写入共享缓存，也不更新缓存读写状态。

### Introduction

模拟描述由 `Sim:<模式>` 和具名 `Tag:Value` 字段组成。`Sim` 的值支持 `Sine`、`Ramp`、`Pulse`、`Triangle`、`Square`、`Sawtooth`、`Noise`。

```text
<MassData>Sim:Sine;DataType:Waveform
<MassData>Sim:Sine;DT:1D DBL;Amp:2;Freq:5
<MassData>Sim:Ramp;DT:1D I32;Start:0;Inc:1;Cnt:1000
<MassData>Sim:Pulse;DT:1D Boolean;Per:100;Hi:50
<MassData>Sim:Noise;DT:1D DBL;Amp:2;Seed:7
```

`DataType`（缩写 `DT`）必填，可选择 `Waveform`、`1D Double Float`（或 `1D DBL`）、`1D SGL`、`1D I8/I16/I32/I64`、`1D U8/U16/U32/U64`、`1D Boolean`，大小写不敏感。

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

### 规则与限制

- 字段顺序不限，标签不区分大小写，忽略字段两侧空白；只接受上表中的完整名称或缩写。
- 除 `DataType` 外的字段均可省略并使用默认值。重复的 `DataType` / `DT` 以第一次出现的值为准；其他重复、未知或当前模式不适用的字段报错。
- `Sine`、`Ramp`、`Triangle`、`Square`、`Sawtooth`、`Noise` 支持 `Waveform` 与上述数值数组类型；`Pulse` 还支持 `1D Boolean`。不支持的组合报错。
- `Sine` 的第 `i` 点为 `Offset + Amplitude * sin(Phase + 2*pi*Frequency*i/SampleRate)`；`Ramp` 的第 `i` 点为 `Start + i*Step`；`Noise` 使用确定性的 `Seed` 伪随机序列，相同参数生成相同数据，且不接受 `Frequency` / `Phase`。
- `Pulse` 每周期前 `High` 点为高电平，要求 `Period > 0` 且 `High <= Period`。
- 整数数组四舍五入（半值远离零），超出目标类型范围时饱和。`Count` 为 `0..1000000` 的整数；`SampleRate` 必须大于零且倒数有限；`Ramp`、`Pulse`、`Noise` 仅在输出 `Waveform` 时接受 `SampleRate`。
- `Waveform` 使用零时间戳，`dt = 1/SampleRate`。数值使用 `.` 作为小数点并支持科学记数法，不接受非有限值。
- 在 CSM 消息中传递模拟描述时，需按现有参数转义规则处理分号等分隔符，确保完整描述到达解码入口。

### 与缓存引用的区别

- 普通 `<MassData>Start:<N>;Size:<N>` 引用共享缓存中已由编码 VI 写入的数据，可以不带 `DataType`。
- 模拟描述按字段直接生成数据，不写入共享缓存，也不更新缓存读写状态；读取结果仅取决于描述和输出类型，同一描述可被多个接收者重复使用。
- 模拟功能仅由共享核心 V2 解码接口实现，旧 FGV 分支不支持。
- `CSM_MassDataResolveArgument` 可在分配缓冲区前查询模拟描述所需字节数，成功时同时返回模拟标志。完整字段规则与示例见 `docs/c-abi.md` 的模拟参数章节。