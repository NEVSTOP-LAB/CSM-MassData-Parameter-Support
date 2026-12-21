# 多语言正弦波示例

`example/multi-language/` 提供 C、C# 和 Python 三种正弦波测试实现，用来验证 MassData 在不同语言中的生成、解析和参数计算。每种语言只提供以下两个功能，内部直接调用共享核心 `csm_massdata`：

- 生成一帧参数可调的正弦波 DBL 数组，写入共享区域并返回带 `DataType:1D DBL` 的 MassData 参数。
- 读取 MassData 参数中的 DBL 波形，计算并返回正弦波参数与拟合残差。

LabVIEW 侧可通过 CLFN 调用 C DLL、通过 .NET 节点调用 C# DLL、通过 System Exec 调用 Python 模块命令行。生成函数每次调用写入一帧，LabVIEW 可循环调用并在 LabVIEW 中解析返回的参数字符串；验证函数接收 LabVIEW 打包后的 MassData 参数。

## 模拟数据示例

[example/5. Simulate MassData.vi](../example/5.%20Simulate%20MassData.vi) 使用共享核心的模拟描述。`Sine`、`Ramp`、`Pulse`、`Triangle`、`Square`、`Sawtooth` 和 `Noise` 支持数值数组及 Waveform，`Pulse` 还支持 Boolean 数组。模拟描述必须包含 `DataType` 或 `DT`，数据直接生成，不访问共享缓存。语法、默认值和长度查询见 [模拟参数](c-abi.md#模拟参数)；解码 VIM 对模拟描述的缓冲区处理尚未实测。

## 波形约定

波形按以下公式生成：

```text
x[i] = offset + amplitude * sin(2 * pi * frequency * i / sample_rate + phase)
```

参数为：

- `sample_count`：样本数，至少 4。
- `sample_rate`：采样率，单位 Hz，必须大于 0。
- `frequency`：频率，单位 Hz，必须满足 `0 < frequency < sample_rate / 2`。
- `amplitude`：幅值，非负有限值。
- `offset`：直流偏置，有限值。
- `phase`：初相位，单位弧度，有限值。

生成结果写入共享区域并返回：

```text
<MassData>Start:<N>;Size:<N>;DataType:1D DBL
```

MassData 数据采用 LabVIEW `Flatten To String` 的一维 DBL 数组格式：前 4 字节是大端有符号 I32 元素数，后面是逐个排列的大端 IEEE 754 双精度值。数据总长度为 `4 + 8 * 元素数`。示例不解析不带数组长度头的裸 DBL 字节。

验证函数读取数组并按以下顺序输出拟合结果：

```text
[amplitude, frequency, phase, offset, residual]
```

`frequency` 使用输入 `sample_rate` 换算为 Hz，`phase` 规范化到 `[-pi, pi]`，`residual` 为拟合残差的 RMS（与波形同单位）。验证接受带 `DataType:1D DBL` 或不带 DataType 的 MassData 参数；若类型不匹配、数组头与数据长度不一致、样本不足 4 个或包含非有限值，返回解析错误。

## 原生 C 功能库

文件位于 [example/multi-language/native/](../example/multi-language/native/)：

- `csm_feature.h`：导出声明与参数约定。
- `csm_feature.c`：正弦波生成与验证实现。
- `win32/`、`win64/`：已编译的功能库和匹配位数的核心库，文件名带位数标记：
  - `win32/csm_feature.x86.dll`、`csm_feature.x86.lib`，`win32/csm_massdata.x86.dll`、`csm_massdata.x86.lib`
  - `win64/csm_feature.x64.dll`、`csm_feature.x64.lib`，`win64/csm_massdata.x64.dll`、`csm_massdata.x64.lib`

测试程序源码位于 [tests/example/native/test_csm_feature.c](../tests/example/native/test_csm_feature.c)，不随示例产物提交。

导出函数：

| 函数 | 作用 |
| --- | --- |
| `csm_feature_generate_sine(sample_count, sample_rate, frequency, amplitude, offset, phase, argument, argument_cap)` | 生成一帧正弦波写入 MassData，把参数字符串写入 `argument` 并返回状态码 |
| `csm_feature_verify_sine(argument, sample_rate, amplitude, frequency, phase, offset, residual)` | 读取参数中的 DBL 波形，把拟合结果写入输出指针并返回状态码 |

`argument` 由调用方分配（通常使用 `CSM_MASSDATA_MAX_ARGUMENT_LEN` 即 256 字节），返回的参数以 NUL 结尾。返回值为共享核心状态码，`0` 表示成功；输出指针可以为空。尺寸使用 `int32_t`；CLFN 中参数类型直接对应 I32、Double 和字符串缓冲区。

本地构建可使用核心的 CMake 选项构建功能库和测试程序：

```powershell
cmake -S core -B build/core -A x64 -DBUILD_TESTING=ON -DCSM_BUILD_FEATURE_EXAMPLE=ON
cmake --build build/core --config Release --target csm_feature test_csm_feature
```

Linux 构建时目标输出为 `libcsm_feature.x64.so`（ARM64 为 `libcsm_feature.arm64.so`），链接核心库并设置 `$ORIGIN` 的 RPATH。

## C# 功能程序集

[example/multi-language/csharp/CsmFeature](../example/multi-language/csharp/CsmFeature/) 是直接通过 P/Invoke 调用 `csm_massdata` 的类库，目标框架为 `net48` 与 `net8.0`。公开类为 `CsmFeature.SineFeature`：

```csharp
string argument = SineFeature.GenerateSineMassData(
    512, 1000.0, 37.5, 2.25, -0.75, 0.4);
double[] result = SineFeature.VerifySineMassData(argument, 1000.0);
// result = [amplitude, frequency, phase, offset, residual]
```

参数无效或核心返回非零状态时抛出 `CsmFeatureException`，异常通过 `Status` 保存状态码。C# 功能库按位数和框架提供以下目录：

- `csharp/win32/net48/`
- `csharp/win32/net8.0/`
- `csharp/win64/net48/`
- `csharp/win64/net8.0/`

程序集名称包含语言、目标框架和位数，例如 `CsmFeature.CSharp.net48.x86.dll`、`CsmFeature.CSharp.net8.0.x64.dll`。各目录包含匹配位数的核心库，`win32/` 中为 `csm_massdata.x86.dll`，`win64/` 中为 `csm_massdata.x64.dll`。测试程序源码位于 [tests/example/csharp/CsmFeature.Test](../tests/example/csharp/CsmFeature.Test/)，既可直接运行自测，也支持 `generate` 与 `verify` 命令行模式用于跨语言检查，不随示例产物提交。

LabVIEW 的 .NET Framework 构造器节点选择与进程位数匹配的 `net48` 程序集，创建 `CsmFeature.LabViewSineFeature` 实例，并通过调用节点选择 `GenerateSineMassData` 或 `VerifySineMassData`。.NET 容器用于界面控件，不用于调用此普通类库。`net48` 目标需要安装 .NET Framework 4.8；旧程序集引用需要重新绑定。

构建 C# 功能库与测试程序：

```powershell
dotnet build "tests\example\csharp\CsmFeature.Test\CsmFeature.Test.csproj" -c Release -f net8.0 -p:PlatformTarget=x64
```

## Python 功能模块

[example/multi-language/python/csm_feature.py](../example/multi-language/python/csm_feature.py) 直接使用 ctypes 调用 `csm_massdata`，不依赖示例外的绑定模块。模块函数：

- `generate_sine_massdata(sample_count, sample_rate, frequency, amplitude, offset, phase) -> str`
- `verify_sine_massdata(argument, sample_rate) -> list[float]`，返回 `[amplitude, frequency, phase, offset, residual]`

命令行子命令（供 LabVIEW System Exec 等外部进程调用）：

```powershell
python "example\multi-language\python\csm_feature.py" generate <sample_count> <sample_rate> <frequency> <amplitude> <offset> <phase>
python "example\multi-language\python\csm_feature.py" verify "<argument>" <sample_rate>
```

`generate` 输出 MassData 参数；`verify` 输出以空格分隔的 `[amplitude, frequency, phase, offset, residual]`。出错时写入标准错误并返回 1。

参数无效或核心返回非零状态时抛出 `CsmFeatureError`，异常的 `status` 属性保存核心状态码。模块按解释器位数查找同目录的 `python/win64/csm_massdata.x64.dll` 或 `python/win32/csm_massdata.x86.dll`，也可通过 `CSM_MASSDATA_LIBRARY` 指定核心库路径。

> [!NOTE]
> `csm-massdata pythonnode example.vi` 需在定义 `CSM_MASSDATA_VERSION==2` 的工程中运行，通过 System Exec 调用上述命令，使用 PATH 中的 `python`，其位数需与 LabVIEW 和 `csm_massdata` 库匹配。

测试脚本：

```powershell
python "tests\example\python\test_csm_feature.py"
```

## 共享区域、生命周期与位数

所有语言调用同一共享核心。第一次调用核心时确定区域：

- LabVIEW 进程内加载的 DLL、C# 程序集和 Python 进程默认使用该 LabVIEW 实例的区域。
- 独立 Python 或 .NET 程序默认按自身进程号隔离；跨进程共享时在所有参与者设置相同的 `CSM_MASSDATA_ARENA`。
- 所有参与的进程、Python 解释器、.NET 运行时、LabVIEW 和功能库必须使用匹配的位数；每个平台目录中的核心库文件名带位数标记并与该目录位数一致。
- 如果所有持有区域的进程都退出，区域数据会被删除；跨进程测试应保持至少一个参与者存活，或使用相同的 LabVIEW 父进程。

参数只保存共享区域内的位置，不包含区域身份。生成函数每次都推进区域写游标，旧参数不检测覆盖或数据区替换；需要保留的波形应由调用方及时读取或复制。

## 跨语言测试

`tests/core/test_examples.py` 会验证 Python、原生 C 与 C# 的各自测试，并执行 Python/native/C# 之间的双向生成与解析检查：

```powershell
python tests\core\test_examples.py `
  --library example\multi-language\python\win64\csm_massdata.x64.dll `
  --native example\multi-language\native\win64\csm_feature.x64.dll `
  --csharp-test tests\example\csharp\CsmFeature.Test\bin\Release\net8.0\CsmFeature.Test.x64.dll
```

## 产物更新

`.github/workflows/publish-core-libraries.yml` 在核心源码或上述示例源码变化时，在 Windows x86/x64 runner 上重新构建各语言产物、运行测试程序，并把核心库和示例产物提交到仓库对应目录：

- `addons/MassData-Parameter/lib/<平台>/`
- `example/multi-language/native/win32/`、`win64/`
- `example/multi-language/csharp/win32/`、`win64/`
- `example/multi-language/python/win32/`、`win64/`

示例 DLL 和核心库只在 Windows 上构建并提交；测试程序在临时目录构建运行，不提交。Linux CI 构建临时使用的核心库与原生示例用于测试，不提交 Linux 示例产物。
