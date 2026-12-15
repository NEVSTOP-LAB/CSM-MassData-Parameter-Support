# CSM MassData Parameter Support —— C# 绑定

[C# 类库](../example/5.%20multi-language/csharp/CsmMassData/)调用仓库 [core](../core) 中的共享核心。C# 不再保存环形缓冲区或游标，公开方法和异常状态保持原有用途。

接口与区域语义见 [C 接口约定](c-abi.md)。程序集可作为 LabVIEW 的 .NET 节点调用的功能类库，数据与其他语言、进程共享。

## 前置条件

- .NET 8 SDK 或兼容的 .NET 8 运行时。
- 与进程位数匹配的 `csm_massdata` 核心库。
- 核心库放在程序集旁、系统库搜索路径中，或用 `CSM_MASSDATA_LIBRARY` 指定。
- `CSM_MASSDATA_ARENA` 可选，用来指定共享区域；未设置时按当前 LabVIEW 实例或当前进程隔离。首次调用核心后不能更改。

## 使用

```csharp
using Csm.MassData;

CsmMassData.ConfigMassDataParameterCacheSize(4096);
string argument = CsmMassData.ConvertMassDataToArgument(new byte[] { 1, 2, 3 });
byte[] restored = CsmMassData.ConvertArgumentToMassData(argument);
```

出错时抛出 `CsmMassDataException`，通过 `Status` 给出与 C 接口一致的状态。容量和最近写入状态是区域级的；最近读取状态只属于当前进程。改变容量会替换数据区；相同容量且 `reset=false` 时不切换数据区；`reset=true` 时强制重建数据区并把写游标、最早有效游标和最近读写状态重置为 0。旧参数不检测覆盖或数据区替换。

## 检查与测试

不依赖 NuGet 的检查程序：

```bash
dotnet build core/tests/csharp/CsmMassDataCheck.csproj
dotnet core/tests/csharp/bin/Debug/net8.0/CsmMassDataCheck.dll
```

MSTest 测试位于 `core/tests/csharp/mstest`，使用标准 MSTest 包，需要从 NuGet 还原：

```bash
dotnet test core/tests/csharp/mstest/CsmMassData.Tests.sln
```

测试启动代码设置独立区域和本地核心库路径。跨进程及与 C 交互的用例位于 `core/tests/`。