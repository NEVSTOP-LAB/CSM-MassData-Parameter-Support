# CSM MassData Parameter Support —— Python 绑定

`csm_massdata.py` 调用共享核心库 `csm_massdata`，公开函数名称、参数顺序和返回形式与 LabVIEW 插件一致。缓冲区、游标和覆盖判定都在核心中，同一区域可被其他语言和其他进程访问。`csm_feature.py` 是基于该绑定的功能模块示例。

## 前置条件

- Python 3.8 或更新版本。
- 与 Python 位数匹配的 `csm_massdata` 核心库。
- 核心库查找顺序：
  - `CSM_MASSDATA_LIBRARY` 指定的路径。
  - 模块目录。
  - 源码仓库中的 `build/<平台><位数>`、`build/bin`。
  - 系统库搜索路径。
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

所有函数返回状态码。容量和最近写入状态是区域级的；最近读取状态只属于当前进程。改变容量会使该区域旧参数失效，相同容量配置不切换数据区。区域不延长参数生命。

读取超过 1 MiB 的参数时，绑定先由核心确认参数仍然有效，再分配缓冲区；失效参数直接返回 `ERR_OVERWRITTEN`。
