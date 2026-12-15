# LabVIEW 接入

FGV 替换和公开 VI 改造由项目维护者完成。本仓库提供核心、语言绑定和调用 DLL 的示例，不修改 FGV 或公开 VI。本文记录读取到的现有协议和替换约束，供替换实现使用。

## 已核实的现有结构

内部 `FGV-MassData.vi` 只有 9 个已连接端子：输入 `Operation`、`Data in`、`Start`、`Size`、`Error in`，输出 `Data out`、`Active Read Oper`、`Active Write Oper`、`Error out`。操作类型是 `Initialize`、`Read`、`Write`、`Status`、`Release`。读写操作记录由 `Start`、`Size`、`Total` 三个 Int32 字段组成，`Cache Size` 由状态 VI 输出。

公开的六个 VI 分别是配置容量、写入字节、写入带类型标签的字节、读取字节、解析类型标签和读取状态。写入 VI 先把 LabVIEW 数据扁平化，再转换为字节交给 FGV；读取 VI 做反向转换。公开 VI 是兼容边界，内部 FGV 可以更换实现。

当前公开 VI 保存的是 FGV 返回的引用和记录；它们不保存跨调用缓存。FGV 是不可重入 VI，之前的状态保存在 VI 自身。

## 替换约束

- 保留公开 VI 的名称和连接器。
- FGV 的历史状态不再作为数据所有者。写入、读取、配置和状态操作都通过核心的 C 接口完成。
- 写入请求把已扁平化的字节交给核心，成功后才返回参数；读取先校验所需大小，再分配 LabVIEW 内存并复制。参数不检测覆盖。
- 带类型标签的写入由 LabVIEW 适配层生成类型字符串并传入核心；空参数时适配层返回连接器指定的默认数据。
- `Size`、`Start` 和状态记录使用 LabVIEW 连接器的类型。状态记录的 `Start`、`Size`、`Total` 为 I32，`Start` 是环形位置，`Total` 是缓存容量。
- FGV 的共享库调用路径按 Windows `.dll` 和 Linux `.so` 分别部署，不能引用开发机的绝对路径。

## 错误转换

[CSM MassData Status to Error.vi](../example/5.%20multi-language/labview/CSM%20MassData%20Status%20to%20Error.vi) 接收 C 接口的 I32 状态码和 `error in`，输出 `error out`。已有错误优先；状态码为 0 时原样传递输入，包括警告。状态码 -1 至 -9 分别映射为 LabVIEW 错误码 500001 至 500009，其他非零值映射为 500000；新错误的 source 包含原始状态码和对应的英文说明。ABI 版本返回值不是状态码，不应传入该 VI。

该 VI 由 LabVIEW 2026 工具链生成，尚未验证 LabVIEW 2017 兼容性。

## 当前状态

共享核心的测试环境和示例运行条件已经具备。LabVIEW MCP 服务和它启动的 LabVIEW 运行在低完整性级别，需要用户临时目录允许低完整性写入；本机已完成该环境配置。核心和示例不依赖位于该 LabVIEW 实例内的原 FGV 状态。

替换实现需要先保存旧 VI 的行为结果，再按上面的约束接入核心并运行回归测试。公开 VI 的连接器是兼容边界。
