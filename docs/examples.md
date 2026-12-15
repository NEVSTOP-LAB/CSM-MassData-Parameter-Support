# 调用 DLL 的示例

这些示例只调用共享核心。共享核心同样用于 `addons/MassData-Parameter/` 中的公开 VI 与 FGV 替换，接入方式见 [labview.md](labview.md)。

示例和核心必须使用同一份动态库实例。一个进程只加载一份匹配位数的核心库，进程内各语言绑定共享该实例；跨进程通过相同区域名通信。

示例只依赖随包安装的 `example/` 和 `addons/MassData-Parameter/lib/`，不引用 `core/` 或 `_test/`。Python 与 C# 绑定位于 `example/5. multi-language/` 对应语言目录中，核心公开头文件由 `cmake --install` 安装到 `addons/MassData-Parameter/lib/include/`。

## 默认区域与共享

第一次调用核心时：

- 在 LabVIEW 进程内加载的功能库使用该 LabVIEW 进程的区域。
- 由该 LabVIEW 启动并调用核心的子进程解析到同一个区域。
- 不同 LabVIEW 实例使用不同区域，默认互不可见。
- 不在 LabVIEW 进程树中的独立程序默认按自身进程号隔离。

需要让独立程序、另一个 LabVIEW 实例或非 LabVIEW 进程树中的 Python 宿主读取同一区域时，在这些进程中设置相同的 `CSM_MASSDATA_ARENA`。例如：

```powershell
$env:CSM_MASSDATA_ARENA = "my-session"
```

变量在进程首次调用核心后固定。不同 LabVIEW 实例不需要设置它；如果主动设置成同一个值，它们会共享同一区域。

## 32 位和 64 位

核心按目标架构构建，共享记录本身不区分位数，32 位和 64 位进程可以打开同一区域。每个进程必须加载匹配位数的库；Python 解释器、.NET 运行时、LabVIEW 和功能 DLL 之间的位数也必须一致。Python 绑定按解释器位数选择 `build/win32`、`build/win64`、`build/linux32` 或 `build/linux64`。

32 位进程要映射完整数据区，因此跨位数使用时容量不能超过 32 位参与者的可用地址空间。详见 [C 接口约定](c-abi.md)。

## 原生功能动态库

文件在 [example/5. multi-language/native/](../example/5.%20multi-language/native/)：

- `csm_feature.h`：C/C++ 可包含的导出声明。
- `csm_feature.c`：调用共享核心的实现。

导出函数：

| 函数 | 作用 |
| --- | --- |
| `csm_feature_write(data, data_size, argument, argument_cap)` | 写入字节并生成参数 |
| `csm_feature_size(argument, data_size)` | 取得参数当前引用的字节数 |
| `csm_feature_read(argument, data, data_cap, data_size)` | 读取参数引用的字节 |

尺寸在导出接口中使用 `int32_t`，便于直接对应 LabVIEW 的 I32 端子；超过 `INT32_MAX` 时返回无效参数。返回值为共享核心的状态码，`0` 表示成功。

构建时链接共享核心，不能把核心源码一起编入功能库。以下命令以 Windows x64 为例，其他目标替换目录和工具链：

```powershell
zig cc -target x86_64-windows-gnu -std=c11 -O2 -DCSM_FEATURE_BUILD `
  "-Iaddons\MassData-Parameter\lib\include" "-Iexample\5. multi-language\native" -shared `
  "example\5. multi-language\native\csm_feature.c" `
  build\win64\libcsm_massdata.dll.a -o build\win64\csm_feature.dll `
  -Wl,--out-implib,build\win64\libcsm_feature.dll.a
```

这里用 Zig 作为示例工具链，也可换成其他能链接核心导入库并生成 DLL 的 C/C++ 编译器。`csm_feature.dll` 加载时从同目录找到 `csm_massdata.dll`。32 位目标使用 `x86-windows-gnu` 和 `build\win32`。Linux 使用 `libcsm_feature.so`，链接时加入 `-Lbuild/linux64 -lcsm_massdata` 和 `-Wl,-rpath,$ORIGIN`。

在 LabVIEW 中通过函数调用节点使用：

- `data`、`argument` 是字节/字符串缓冲区；`argument` 和读取的 `data` 在调用前分配容量。
- `data_size`、`data_cap`、`argument_cap` 用 I32 传值。
- 输出长度通过 I32 指针输出。未知长度时先调用 `csm_feature_size`，再分配读取缓冲区。
- 函数不保存状态；写入方把返回的参数交给另一个 VI，另一个 VI 调用读取函数。当前区域的生命周期规则仍然适用：如果所有持有区域的进程都退出，数据不再可读。

## C# 功能程序集

[example/5. multi-language/csharp/CsmFeature](../example/5.%20multi-language/csharp/CsmFeature/) 是可在 LabVIEW .NET 节点中加载的 `net8.0` 类库，提供：

- `WriteText(string)`、`ReadText(string)`
- `WriteBytes(byte[])`、`ReadBytes(string)`

它引用同目录下 [CsmMassData](../example/5.%20multi-language/csharp/CsmMassData/) 绑定，用法见该目录的 [README](../example/5.%20multi-language/csharp/README.md)。构建并准备运行时文件：

```powershell
dotnet build "example\5. multi-language\csharp\CsmFeature.Demo\CsmFeature.Demo.csproj"
```

在 LabVIEW 中加载 `CsmFeature.dll` 时，确认同一目录或运行时搜索路径中存在 `CsmMassData.dll` 和与进程位数匹配的 `csm_massdata.dll`。绑定会从环境变量、当前应用目录和程序集目录查找核心库。LabVIEW 需要支持 .NET (Core) 8，例如 2025 Q1 及更高版本。

命令行演示可验证两种使用方式：

```powershell
dotnet "example\5. multi-language\csharp\CsmFeature.Demo\bin\Debug\net8.0\CsmFeature.Demo.dll"
dotnet "example\5. multi-language\csharp\CsmFeature.Demo\bin\Debug\net8.0\CsmFeature.Demo.dll" write c:\temp\a.arg "hello"
dotnet "example\5. multi-language\csharp\CsmFeature.Demo\bin\Debug\net8.0\CsmFeature.Demo.dll" read c:\temp\a.arg
```

## Python 与 Python Node

[example/5. multi-language/python/csm_feature.py](../example/5.%20multi-language/python/csm_feature.py) 提供可由 Python Node 调用的函数：

- `write_text(text)`、`read_text(argument)`
- `write_bytes(data)`、`read_bytes(argument)`

模块从自身目录导入同目录的 `csm_massdata.py` 绑定，用法见该目录的 [README](../example/5.%20multi-language/python/README.md)。Python 需要与核心库位数匹配，并能在 `CSM_MASSDATA_LIBRARY` 指定的位置、模块目录或源码仓库的 `build/<平台><位数>` 找到核心库。

直接运行：

```powershell
python "example\5. multi-language\python\csm_feature.py"
```

命令行模式与 C# 演示一致：

```powershell
python "example\5. multi-language\python\csm_feature.py" write c:\temp\a.arg "hello"
python "example\5. multi-language\python\csm_feature.py" write-hold c:\temp\a.arg c:\temp\a.done "hello"
python "example\5. multi-language\python\csm_feature.py" read c:\temp\a.arg
```

Python Node 的 Python 进程如果是该 LabVIEW 实例派生的子进程，默认区域会自动一致；如果它由共享宿主或其他实例启动，需要给 Python 和 LabVIEW 两侧设置相同的 `CSM_MASSDATA_ARENA`。

## 跨进程使用时注意生命周期

独立的 `write` 命令写完就退出。若此时没有其他进程仍在使用该区域，区域会被销毁，随后启动的读进程拿不到数据。跨进程演示应使用 `write-hold` 让写进程等到读取完成，或由 LabVIEW 保持进程存活。写入参数只包含区域内的位置，不包含区域名，也不延长区域寿命。

## 已做的验证

- 原生功能库写入后由 Python 绑定读取，以及 Python 写入后由原生功能库读取。
- C# 与 Python 通过 `write-hold` 保持写进程存活，双向读取通过。
- Windows x86 与 x64 核心之间的双向跨进程读取通过。
- 在名为 `labview.exe` 的测试父进程下，无显式区域名的两个子进程解析到同一实例区域并完成双向读写，同位数和混合位数都通过。
- C# 和 Python 各自的独立演示通过。

以上验证覆盖原生功能库、Python 与 C# 绑定以及跨进程共享；LabVIEW 公开 VI 与 FGV 的接入方式见 [labview.md](labview.md)。
