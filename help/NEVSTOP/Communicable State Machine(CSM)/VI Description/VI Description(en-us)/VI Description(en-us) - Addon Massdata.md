# CSM Massdata Addon

## API

> [!NOTE]
> <b>CSM Massdata Argument Support</b>
>
> CSM Massdata argument support provides an efficient argument passing mechanism for transferring large amounts of data within CSM. By using a memory-efficient reference mechanism instead of direct data transfer, CSM Massdata improves the efficiency and performance of argument passing.
> - The argument type defined by CSM Massdata is `<MassData>`, which can be obtained using the CSM - Argument Type VI.
> - Data transmission of CSM Massdata is completely lossless. However, it is not suitable for storing data that requires indefinite persistence.
>
> <b>Note</b>: CSM Massdata internally uses a circular buffer mechanism. All CSM modules within the same application share the same Massdata buffer space. When the buffer is full, new data will overwrite old data starting from the beginning. Therefore, you need to set a reasonable buffer size to ensure that data is not overwritten before use, avoiding data loss.

> [!NOTE]
> <b>CSM Massdata Argument Format</b>
>
> A typical Massdata data format is: `<MassData>Start:8057;Size:4004;DataType:1D I32`.
>
> where:
> - `Start`: The starting address of the data in memory.
> - `Size`: The size of the data in bytes.
> - `DataType(optional)`: The type of the data, defined by the CSM Data Type String VI.

> [!NOTE]
> <b>CSM Massdata Simulation Argument Format (Sim)</b>
>
> The shared core V2 decode interface can generate simulated data directly from a `<MassData>Sim:` description without reading or writing the shared cache, so cache read/write status is unchanged. `DataType` (abbreviation `DT`) is required, and the legacy FGV implementation does not support simulation. Examples:
> - `<MassData>Sim:Sine;DataType:Waveform`
> - `<MassData>Sim:Sine;DT:1D DBL;Amp:2;Freq:5`
> - `<MassData>Sim:Ramp;DT:1D I32;Start:0;Inc:1;Cnt:1000`
> - `<MassData>Sim:Pulse;DT:1D Boolean;Per:100;Hi:50`
> - `<MassData>Sim:Noise;DT:1D DBL;Amp:2;Seed:7`
>
> `Sim` accepts `Sine`, `Ramp`, `Pulse`, `Triangle`, `Square`, `Sawtooth`, and `Noise`. `DataType` accepts `Waveform`, `1D Double Float` (or `1D DBL`), `1D SGL`, `1D I8/I16/I32/I64`, `1D U8/U16/U32/U64`, and `1D Boolean`, case-insensitively. Tags are case-insensitive, field order is free, and only the full names or abbreviations listed below are accepted. All fields except `DataType` may be omitted and use their default values:
> - `DataType` / `DT`: Required, target data type
> - `Amplitude` / `Amp`: Default `1`, amplitude of periodic waves or noise
> - `Frequency` / `Freq`: Default `10`, frequency of periodic waves (Hz)
> - `Phase` / `Ph`: Default `0`, initial phase of periodic waves (radians)
> - `Offset` / `Off`: Default `0`, offset of periodic waves or noise
> - `SampleRate` / `SR`: Default `1000`, sample rate (Hz)
> - `Count` / `Cnt`: Default `1000`, number of points, range `0..1000000`
> - `Start` / `St`: Default `0`, first value of the ramp
> - `Step` / `Inc`: Default `1`, increment between ramp values
> - `Period` / `Per`: Default `100`, pulse period in points
> - `High` / `Hi`: Default `50`, high-level points per period
> - `Seed` / `Sd`: Default `1`, noise seed (U32)
>
> `Sine`, `Ramp`, `Triangle`, `Square`, `Sawtooth`, and `Noise` support `Waveform` and all numeric array types listed above; `Pulse` also supports `1D Boolean`. If `DataType` / `DT` appears more than once, the first value wins; any other duplicate, unknown, or inapplicable field reports an error. Unsupported combinations, non-finite values, out-of-range `Count`, `SampleRate <= 0`, and out-of-range `Period` / `High` all report errors. When passing a simulation description through a CSM message, process separators such as semicolons with the existing argument escaping rules. See the simulation parameters section of `docs/c-abi.md` for the complete rules.

> [!NOTE]
> <b>Conditional Disable Symbol</b>
>
> The public VIs select the shared-core implementation through the Conditional Disable Structure. The `CSM_MASSDATA_VERSION==2` branch calls the shared core library; the `Default` branch keeps the legacy FGV implementation. This repository's project defines `CSM_MASSDATA_VERSION,2` in `CCSymbols`. When using these VIs in another LabVIEW project, define the same symbol in that project's Conditional Disable Settings; otherwise the public VIs use the legacy FGV implementation. See `docs/labview.md` for details.

### CSM - Config MassData Parameter Cache Size.vi
Configures the Massdata background cache size. The default value is 50 MB.

It is recommended to configure an appropriate cache size that is not too large to avoid wasting memory and not too small to prevent frequent overwrites. You can use the provided debugging tools to monitor cache usage and determine the optimal configuration.

> [!WARNING]
> DO NOT adjust the cache size while the application is running. Adjusting the cache size will reallocate memory, potentially leading to data loss.
> It is recommended to configure the cache size before application startup to ensure it meets the application's requirements.

> - Ref: CSM Massdata Argument Support

-- <b>Controls</b> --
- <b>Size (50M)</b>: Cache size in bytes. The default is 50 MB.
- <b>Reset</b>: When true, rebuilds the shared data area and resets read/write positions and status to zero. The default is false.

### CSM - Convert Argument to MassData.vim
Converts a Massdata argument back to raw data.

Shared core V2 supports both regular cache references and `<MassData>Sim:` simulation descriptions; simulation descriptions generate data directly without accessing the shared cache.

> - Ref: CSM Massdata Argument Format

-- <b>Controls</b> --
- <b>MassData Argument</b>: Input Massdata argument.
- <b>Type</b>: Data type.

-- <b>Indicators</b> --
- <b>Data</b>: The restored raw data.

### CSM - Convert MassData to Argument.vim
Converts data into a Massdata argument. The Massdata argument obtained from this conversion does not contain data type information.

> - Ref: CSM Massdata Argument Format

-- <b>Controls</b> --
- <b>Data</b>: Input data.

-- <b>Indicators</b> --
- <b>MassData Argument</b>: The converted Massdata argument.

### CSM - Convert MassData to Argument With DataType.vim
Converts data into a Massdata argument. The Massdata argument obtained from this conversion contains data type information.

> - Ref: CSM Massdata Argument Format

-- <b>Controls</b> --
- <b>Data</b>: Input data.

-- <b>Indicators</b> --
- <b>MassData Argument</b>: The converted Massdata argument.

### CSM - MassData Data Type String.vi
Extracts the data type string from a Massdata argument.

> - Ref: CSM Massdata Argument Format

-- <b>Controls</b> --
- <b>MassData Argument</b>: Input Massdata argument.

-- <b>Indicators</b> --
- <b>MassData Argument(dup)</b>: A copy of the input Massdata argument.
- <b>Data Type String</b>: The parsed data type string.

### CSM - MassData Parameter Status.vi
Reads the status information of the Massdata background cache.

-- <b>Indicators</b> --
- <b>Active Read Operation</b>: Information about the last read operation, including start address and length.
- <b>Active Write Operation</b>: Information about the last write operation, including start address and length.
- <b>Cache Size</b>: Background cache size in bytes.

### CSM - MassData Update Status Indicator.vi
Helper VI to update the specified Massdata cache display control on the UI based on the cache status, allowing for a more intuitive visualization of cache usage.

-- <b>Controls</b> --
- <b>MassData Status Indicator</b>: Reference to the Massdata cache display control.

## Debugging Tools

### CSM-MassData Cache Status Viewer.vi
CSM Massdata cache status viewing tool that allows for an intuitive view of Massdata cache usage, helping to debug and optimize cache configuration.

> - Ref: CSM Massdata Argument Support

