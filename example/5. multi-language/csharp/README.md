# CSM MassData Parameter Support —— C# 绑定

`CsmMassData/` 是调用共享核心库 `csm_massdata` 的类库，公开方法和异常状态与 LabVIEW 插件的用途一致；缓冲区、游标和覆盖判定都在核心中，数据与其他语言、进程共享。`CsmFeature/` 是基于该绑定、可在 LabVIEW .NET 节点中加载的功能类库示例，`CsmFeature.Demo/` 是命令行演示。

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

出错时抛出 `CsmMassDataException`，通过 `Status` 给出与 C 接口一致的状态。容量和最近写入状态是区域级的；最近读取状态只属于当前进程。改变容量会使该区域旧参数失效，相同容量配置不切换数据区。

读取超过 1 MiB 的参数时，绑定先由核心确认参数仍然有效，再分配数组；失效参数直接抛出 `Status` 为 `Overwritten` 的异常。
