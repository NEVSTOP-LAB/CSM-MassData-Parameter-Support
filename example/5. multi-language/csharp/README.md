# C# 正弦波测试功能库

`CsmFeature/` 是调用共享核心 `csm_massdata` 的 C# 功能类库，`CsmFeature.Test/` 是对应的测试程序。类库同时面向 `net48` 和 `net8.0`；Windows x86/x64 的编译产物及匹配位数的 `csm_massdata.dll` 位于 `win32/`、`win64/` 下的 `net48/` 与 `net8.0/` 目录。

公开类为 `CsmFeature.SineFeature`：

- `GenerateSineMassData(sampleCount, sampleRate, frequency, amplitude, offset, phase)`：生成一帧 `1D DBL` 正弦波写入 MassData，返回带 `DataType:1D DBL` 的参数字符串。
- `VerifySineMassData(argument, sampleRate)`：读取 MassData 中的 DBL 数组，返回 `[amplitude, frequency, phase, offset, residual]`。

出错时抛出 `CsmFeatureException`，通过 `Status` 给出共享核心状态码。

在 LabVIEW .NET 节点中加载时，选择与 LabVIEW 位数和 .NET 运行时匹配的目录，并确保该目录中的 `csm_massdata.dll` 与加载程序集的进程位数一致。LabVIEW 2017 的 32 位 .NET Framework 环境使用 `win32/net48`；支持 .NET 8 的较新 LabVIEW 使用对应位数的 `net8.0` 目录。

构建与测试：

```powershell
dotnet build "example\5. multi-language\csharp\CsmFeature.Test\CsmFeature.Test.csproj" -c Release -f net8.0 -p:PlatformTarget=x64
dotnet "example\5. multi-language\csharp\CsmFeature.Test\bin\Release\net8.0\CsmFeature.Test.dll"
```

测试程序也支持 `generate <argument-file> <sample-count> <sample-rate> <frequency> <amplitude> <offset> <phase>` 和 `verify <argument-file> <sample-rate>` 命令，供跨语言测试使用。
