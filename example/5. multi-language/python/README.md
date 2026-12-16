# Python 正弦波测试模块

`csm_feature.py` 直接使用 ctypes 调用共享核心 `csm_massdata`，供 LabVIEW Python 节点或其他 Python 程序使用：

- `generate_sine_massdata(sample_count, sample_rate, frequency, amplitude, offset, phase)`：生成一帧 `1D DBL` 正弦波写入 MassData，返回带 `DataType:1D DBL` 的参数字符串。
- `verify_sine_massdata(argument, sample_rate)`：读取 MassData 中的 DBL 数组并计算正弦参数，返回 `[amplitude, frequency, phase, offset, residual]`。

出错时抛出 `CsmFeatureError`，通过 `status` 给出共享核心状态码。模块按解释器位数优先查找同目录的 `win32/csm_massdata.dll` 或 `win64/csm_massdata.dll`；也可通过 `CSM_MASSDATA_LIBRARY` 指定核心库路径，或用 `CSM_MASSDATA_ARENA` 指定共享区域。

波形使用 LabVIEW 扁平化一维 DBL 数组格式：大端 I32 元素数，后接大端 IEEE 754 双精度值。

运行测试：

```powershell
python "example\5. multi-language\python\test_csm_feature.py"
```

在其他进程中使用时，Python 进程与 LabVIEW 需要使用匹配的位数和相同的共享区域。
