# CSM MassData Parameter Support —— Python 绑定

[csm_massdata.py](../example/5.%20multi-language/python/csm_massdata.py) 调用仓库 [core](../core) 中的共享核心。Python 不再保存环形缓冲区或游标，公开函数名称和返回形式保持不变；配置接口新增可选 `reset=False` 参数。

接口与区域语义见 [C 接口约定](c-abi.md)。同一区域可被其他语言、其他进程访问。

## 前置条件

- Python 3.8 或更新版本。
- 与 Python 位数匹配的 `csm_massdata` 核心库。
- `CSM_MASSDATA_LIBRARY` 指向核心库；未设置时依次尝试仓库 `build/win64`、`build/linux64`、`build/bin` 和模块目录，最后交给系统库搜索。
- `CSM_MASSDATA_ARENA` 可选，用来指定共享区域；未设置时按当前 LabVIEW 实例或当前进程隔离。首次调用核心后不能更改。

## 使用

```python
from csm_massdata import (
    CSM_ConvertArgumentToMassData,
    CSM_ConvertMassDataToArgumentWithDataType,
    CsmMassDataStatus,
)

status, argument = CSM_ConvertMassDataToArgumentWithDataType(b"data", "1D U8")
assert status == CsmMassDataStatus.OK
status, restored = CSM_ConvertArgumentToMassData(argument)
assert status == CsmMassDataStatus.OK and restored == b"data"
```

所有函数返回状态码。容量和最近写入状态是区域级的；最近读取状态只属于当前进程。改变容量会替换数据区；相同容量且 `reset=False` 时不切换数据区；`reset=True` 时强制重建数据区并把写游标、最早有效游标和最近读写状态重置为 0。旧参数不检测覆盖或数据区替换。

## 测试

先构建核心，再运行原有接口测试：

```bash
python core/tests/python/test_csm_massdata.py
```

测试会在导入前设置独立区域，并默认使用仓库本地构建目录的核心库。跨进程和与其他语言交互的用例在 `core/tests/`，命令见 [构建与测试](development.md)。