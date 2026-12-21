# LabVIEW 接入

`addons/MassData-Parameter/` 中的公开 VI 与内部 FGV 已接入共享核心。公开 VI 保留原有名称；配置 VI 新增 `Reset` 输入，其余连接器保持不变。公开 VI 通过条件禁用结构在 `CSM_MASSDATA_VERSION==2` 分支调用核心，`Default` 分支保留旧 FGV 实现。本仓库工程在 `CCSymbols` 中定义 `CSM_MASSDATA_VERSION,2`；在其他工程中使用这些 VI 时，需要在该工程定义同名符号才能选中共享核心实现。

## 公开 VI

`CSM MassData Parameter Support.lvlib` 对外提供以下 VI：

- `CSM - Config MassData Parameter Cache Size.vi`：调用 `CSM_ConfigMassDataParameterCacheSize` 配置核心缓存容量；`Reset` 为 true 时重建数据区并把读写游标和状态重置为 0，默认 false。
- `CSM - Convert MassData to Argument.vim`：把输入数据扁平化为字节数组，再调用 `CSM_ConvertMassDataToArgument` 生成 `<MassData>Start:<N>;Size:<N>` 参数。
- `CSM - Convert MassData to Argument With DataType.vim`：把输入数据扁平化为字节数组并读取类型字符串，生成带 `;DataType:<T>` 后缀的参数。
- `CSM - Convert Argument to MassData.vim`：调用 `CSM_ConvertArgumentToMassData` 读取数据；读取缓冲区在共享核心实现中复用并按需扩展。
- `CSM - MassData Data Type String.vi`：从参数中解析 `DataType:` 字段。
- `CSM - MassData Parameter Status.vi`：调用 `CSM_MassDataParameterStatus`，输出 `Active Read Operation`、`Active Write Operation` 和 `Cache Size`。

共享核心 V2 的 `CSM_ConvertArgumentToMassData` 识别包含 `DataType` 的模拟描述，解析后直接生成扁平化数据，不访问共享缓存。LabVIEW 调用方可从 prototype 获取类型并写入模拟描述；现有解码 VIM 对模拟描述的缓冲区处理尚未实测。普通引用继续使用现有格式和解码接口，V1 FGV 不实现模拟功能。类型、字段与默认值见 [c-abi.md](c-abi.md#模拟参数)。

`CSM_MassDataResolveArgument` 可在分配缓冲区前查询模拟描述所需字节数。函数返回 I32 状态码；成功时 `data_size_out` 指针接收 `size_t` 字节数，32 位进程使用 U32，64 位进程使用 U64。第三个参数 `is_simulated_out` 是 U8 指针，成功时模拟描述输出 `1`，普通引用或空参数输出 `0`；失败时不写入。调用节点必须配置并传入第三个参数。

共享核心通过 `addons/MassData-Parameter/lib/<平台>/` 中与进程位数匹配的动态库加载，Windows 文件名为 `csm_massdata.x86.dll` 或 `csm_massdata.x64.dll`，Linux 文件名为 `libcsm_massdata.x64.so` 或 `libcsm_massdata.arm64.so`，接口约定见 [c-abi.md](c-abi.md)。状态记录的 `Start`、`Size`、`Total` 为 I32；`Active Read Operation` 与 `Active Write Operation` 对应核心的读写操作记录。

## 内部 FGV

`_support/FGV-MassData.vi` 保留 9 个已连接端子：输入 `Operation`、`Data in`、`Start`、`Size`、`Error in`，输出 `Data out`、`Active Read Oper`、`Active Write Oper`、`Error out`。共享核心实现不依赖 FGV 保存跨调用状态；数据由核心的共享区域持有，最近读取状态记录在进程内。

## 错误转换

[_support/CSM - RetVal to Error.vi](../addons/MassData-Parameter/_support/CSM%20-%20RetVal%20to%20Error.vi) 接收 C 接口的 I32 状态码和 `error in`，输出 `error out`。已有错误优先；状态码为 0 时原样传递输入，包括警告。状态码 -1 至 -9 分别映射为 LabVIEW 错误码 500001 至 500009，其他非零值映射为 500000；新错误的 source 包含原始状态码和对应的英文说明。ABI 版本返回值不是状态码，不应传入该 VI。

该 VI 由 LabVIEW 2026 工具链生成，尚未验证 LabVIEW 2017 兼容性。
