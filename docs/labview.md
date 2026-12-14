# LabVIEW 接入

现有 FGV 的存储尚未替换为共享核心，公开 VI 也还没有按新核心重做，因此 LabVIEW 验收尚未完成。

## 已核实的现有结构

内部 `FGV-MassData.vi` 只有 9 个已连接端子：输入 `Operation`、`Data in`、`Start`、`Size`、`Error in`，输出 `Data out`、`Active Read Oper`、`Active Write Oper`、`Error out`。操作类型是 `Initialize`、`Read`、`Write`、`Status`、`Release`。读写操作记录由 `Start`、`Size`、`Total` 三个 Int32 字段组成，`Cache Size` 由状态 VI 输出。

公开的六个 VI 分别是配置容量、写入字节、写入带类型标签的字节、读取字节、解析类型标签和读取状态。写入 VI 先把 LabVIEW 数据扁平化，再转换为字节交给 FGV；读取 VI 做反向转换。公开 VI 是兼容边界，内部 FGV 可以更换实现。

当前公开 VI 保存的是 FGV 返回的引用和记录；它们不保存跨调用缓存。FGV 是不可重入 VI，之前的状态保存在 VI 自身。

## 替换约束

- 保留公开 VI 的名称和连接器。
- FGV 的历史状态不再作为数据所有者。写入、读取、配置和状态操作都通过核心的 C 接口完成。
- 写入请求把已扁平化的字节交给核心，成功后才返回参数；读取先校验所需大小，再分配 LabVIEW 内存并复制。分配后数据被覆盖时返回 LabVIEW 错误，不返回部分数据。
- `Size`、`Start` 和操作记录的 LabVIEW 类型必须继续满足现有 VI 的连接器。逻辑游标增长后如何映射到旧记录字段需要按公开 VI 的实际行为确定，不能直接截断。
- FGV 的共享库调用路径按 Windows `.dll` 和 Linux `.so` 分别部署，不能引用开发机的绝对路径。

## 环境阻塞

本机 LabVIEW 由 LabVIEW MCP 启动时运行在低完整性级别，启动过程报告 `error 8 creating temporary LVSB resource file`，模态框会阻止所有 VI 操作。正常权限启动的 LabVIEW 又因为与低完整性 MCP 服务之间的完整性边界而无法被 MCP 附加。MCP 服务自身的可执行文件和内置 Python 也带低完整性标记，其缓存和临时目录已经调整为可写，但这没有解决 LabVIEW 启动临时资源的问题。

要继续，需要让 MCP 服务和它启动的 LabVIEW 在可用的权限环境下运行，或由人在交互桌面启动 LabVIEW 并确认 MCP 能够连接。环境可用后，先保存旧 VI 的行为结果，再替换 FGV 并运行回归测试。
