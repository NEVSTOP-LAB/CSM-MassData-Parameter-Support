# 文档索引

本目录记录共享 MassData 核心的设计、接口、部署和验证方法。根目录与语言目录的说明只保留用途、入口和必要用法。

| 文档 | 内容 |
| --- | --- |
| [architecture.md](architecture.md) | 共享区域、参数失效、并发和进程终止后的恢复规则 |
| [c-abi.md](c-abi.md) | C 接口、状态码、区域、所有权和线程安全约定 |
| [csharp-binding.md](csharp-binding.md) | C# 绑定的使用与测试 |
| [python-binding.md](python-binding.md) | Python 绑定的使用与测试 |
| [examples.md](examples.md) | 原生功能库、C# 程序集和 Python 模块的调用示例 |
| [development.md](development.md) | 构建、测试命令和当前验证状态 |
| [performance.md](performance.md) | 已测载荷、语言路径、结果和环境条件 |
| [labview.md](labview.md) | 公开 VI、FGV 与共享核心的接入方式和错误转换 |

公开 VI 与 FGV 已接入共享核心，接入方式和条件禁用符号要求见 [labview.md](labview.md)。开发文档列出的未验证项目不能视为已交付能力。
