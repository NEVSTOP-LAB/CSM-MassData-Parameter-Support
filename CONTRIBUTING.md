# 贡献指南

## 开发流程

- 从目标开发分支创建特性分支，不在主分支或关键分支直接开发。
- 构建环境、命令与验证状态见 [docs/development.md](docs/development.md)。
- 共享核心的设计、接口与生命周期规则见 [docs/architecture.md](docs/architecture.md) 与 [docs/c-abi.md](docs/c-abi.md)。
- 提交前确保相关编译与测试全部通过；`git add` 指定具体文件，不暂存临时目录或未跟踪产物。
- PR 描述总结背景、修改内容和验证结果；涉及接口或行为变更时同步更新相关文档。

## 线程安全约束

共享核心（C ABI v2）的公开接口必须可从同一进程的任意线程并发调用。

- 公开函数不返回需要释放的内部指针；输入与输出缓冲区归调用者所有，输出写入调用者提供的缓冲区。
- 共享状态必须由现有同步机制保护：进程内使用本地读写锁、缓存锁、状态锁和附加锁，跨库副本与跨进程使用操作系统文件锁。
- 锁获取顺序保持 `local_lock → access_guard → cache_guard / status_guard`；不得在持有 `access_guard` 时阻塞等待操作系统文件锁。
- 本地读写锁保持写优先排队；POSIX 上本地读写锁初始化需保留写优先属性。
- 进程退出时先停止接受新调用并等待在途调用结束；POSIX `fork()` 出的子进程必须在首次调用时重新附加；附加完成前不得发布就绪状态。
- 并发写入和容量调整独占执行，读取可并行；不得改变参数覆盖与失效语义。
- 涉及并发、生命周期、缓存切换或 `fork()` 的修改必须补充 `tests/core/` 下的原生或生命周期测试，并在 Linux ThreadSanitizer 构建下通过。
- 修改接口行为或线程安全约定时，同步更新 `core/include/csm_massdata.h`、发布目录中的 `addons/MassData-Parameter/lib/include/csm_massdata.h`、`docs/c-abi.md`、`docs/architecture.md` 和两份 README。
