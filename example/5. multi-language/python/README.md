# Python 正弦波测试模块

`csm_feature.py` 直接使用 ctypes 调用共享核心 `csm_massdata`，供 LabVIEW 示例、命令行或其他 Python 程序使用：

- `generate_sine_massdata(sample_count, sample_rate, frequency, amplitude, offset, phase)`：生成一帧 `1D DBL` 正弦波写入 MassData，返回带 `DataType:1D DBL` 的参数字符串。
- `verify_sine_massdata(argument, sample_rate)`：读取 MassData 中的 DBL 数组并计算正弦参数，返回 `[amplitude, frequency, phase, offset, residual]`。

出错时抛出 `CsmFeatureError`，通过 `status` 给出共享核心状态码。模块按解释器位数优先查找同目录的 `win32/csm_massdata.dll` 或 `win64/csm_massdata.dll`；也可通过 `CSM_MASSDATA_LIBRARY` 指定核心库路径，或用 `CSM_MASSDATA_ARENA` 指定共享区域。

波形使用 LabVIEW 扁平化一维 DBL 数组格式：大端 I32 元素数，后接大端 IEEE 754 双精度值。

## 命令行接口

`csm-massdata pythonnode example.vi` 通过 System Exec 调用以下子命令：

```powershell
python "example\5. multi-language\python\csm_feature.py" generate <sample_count> <sample_rate> <frequency> <amplitude> <offset> <phase>
python "example\5. multi-language\python\csm_feature.py" verify "<argument>" <sample_rate>
```

- `generate` 向标准输出写入 MassData 参数字符串。
- `verify` 向标准输出写入以空格分隔的 `[amplitude, frequency, phase, offset, residual]`。
- 出错时向标准错误写入错误信息并返回 1。

> [!NOTE]
> LabVIEW 示例 VI 需在定义 `CSM_MASSDATA_VERSION==2` 的工程中运行，使用 PATH 中的 `python` 命令，Python 解释器位数需与 LabVIEW 及所加载的 `csm_massdata` 库匹配。示例 VI 运行前会先调用 `CSM - MassData Parameter Status.vi` 附加共享核心，Python 子进程随后按父进程链进入同一共享区域。

运行测试：

```powershell
python "example\5. multi-language\python\test_csm_feature.py"
```

在其他进程中使用时，Python 进程与 LabVIEW 需要使用匹配的位数和相同的共享区域。
