# C# 正弦波测试功能库

`CsmFeature/` 是调用共享核心 `csm_massdata` 的 C# 功能类库，测试程序位于 [tests/example/csharp/CsmFeature.Test/](../../../../tests/example/csharp/CsmFeature.Test/)。类库同时面向 `net48` 和 `net8.0`；Windows x86/x64 的编译产物及匹配位数的 `csm_massdata.x86.dll`、`csm_massdata.x64.dll` 位于 `win32/`、`win64/` 下的 `net48/` 与 `net8.0/` 目录。

公开类为 `CsmFeature.SineFeature`：

- `GenerateSineMassData(sampleCount, sampleRate, frequency, amplitude, offset, phase)`：生成一帧 `1D DBL` 正弦波写入 MassData，返回带 `DataType:1D DBL` 的参数字符串。
- `VerifySineMassData(argument, sampleRate)`：读取 MassData 中的 DBL 数组，返回 `[amplitude, frequency, phase, offset, residual]`。

出错时抛出 `CsmFeatureException`，通过 `Status` 给出共享核心状态码。

波形使用 LabVIEW 扁平化一维 DBL 数组格式：大端 I32 元素数，后接大端 IEEE 754 双精度值。

LabVIEW 的 .NET Framework 构造器节点使用与 LabVIEW 位数匹配的程序集：

- 32 位：`win32/net48/CsmFeature.CSharp.net48.x86.dll`。
- 64 位：`win64/net48/CsmFeature.CSharp.net48.x64.dll`。

选择 `CsmFeature.LabViewSineFeature` 的无参构造器，将引用连接到调用节点，选择 `GenerateSineMassData` 或 `VerifySineMassData`。这两个方法也保留在静态类 `CsmFeature.SineFeature` 中。.NET 容器用于界面控件，不用于调用此普通类库。旧程序集身份已更改，引用它的程序需要重新生成或重新绑定。

确保该目录中的 `csm_massdata.x86.dll` 或 `csm_massdata.x64.dll` 与加载程序集的进程位数一致。LabVIEW 2017 的 32 位 .NET Framework 环境需要安装 .NET Framework 4.8；`net8.0` 目录中的程序集面向 .NET 8 运行时。

构建与测试：

```powershell
dotnet build "example\5. multi-language\csharp\CsmFeature\CsmFeature.csproj" -c Debug -f net48 -p:PlatformTarget=x86 -o "example\5. multi-language\csharp\win32\net48" -t:Rebuild
dotnet build "tests\example\csharp\CsmFeature.Test\CsmFeature.Test.csproj" -c Release -f net8.0 -p:PlatformTarget=x64
dotnet "tests\example\csharp\CsmFeature.Test\bin\Release\net8.0\CsmFeature.Test.x64.dll"
```

测试程序也支持 `generate <argument-file> <sample-count> <sample-rate> <frequency> <amplitude> <offset> <phase>` 和 `verify <argument-file> <sample-rate>` 命令，供跨语言测试使用。
