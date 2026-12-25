# CSM MassData Support Addon

> [!NOTE]
> The public VIs select the shared-core implementation with the Conditional Disable Structure symbol `CSM_MASSDATA_VERSION==2`. This repository's project defines `CSM_MASSDATA_VERSION,2` in `CCSymbols`; in another LabVIEW project, define the same symbol in the project's Conditional Disable Settings. Without the symbol, the `Default` branch keeps the legacy FGV implementation. See `docs/labview.md` for details.

## MassData Argument Format (1. MassData Argument Format.vi)

### Overview

MassData arguments are used within the CSM framework to transfer large amounts of data, such as arrays and waveform data. MassData arguments are also used for lossless transfer of complex data types. This example demonstrates the MassData argument formats supported by the CSM API.

### Introduction

This example simulates the generation of two sets of data: a set of I32 array data and a set of waveform data. Both sets are converted into MassData arguments.

CSM supports the following MassData argument format:

```
<massdata>Start:8057;Size:4004;DataType:1D I32
```

The meaning of each part is as follows:

- `<massdata>`: Indicates that this is a MassData argument.
- `Start`: The starting address of the MassData in memory.
- `Size`: The size of the MassData (in bytes).
- `DataType`: (Optional) The data type of the MassData. Depending on the conversion function selected, this part may not be included.

### Steps

- Step 1: I32 array data. The conversion function selected for this step is `CSM - Convert MassData to Argument With DataType.vim`, so it includes the `DataType` section.
  - Step 1.1: Construct raw data, which in a real-world program comes from hardware acquisition, data reception, etc.
  - Step 1.2: Call `CSM - Convert MassData to Argument With DataType.vim` to convert the raw data into a MassData argument. You can view the converted argument format on the front panel.
  - Step 1.3: Use `CSM - MassData Data Type String.vi` to retrieve the data type from the MassData argument string.
  - Step 1.4: Use `CSM - Argument Type.vi` to retrieve the CSM argument tag, which in this case is `<massdata>`.
  - Step 1.5: Convert the MassData argument back to raw data. You can view the converted data on the front panel. The converted data should match the original data exactly.
- Step 2: Waveform Data. The conversion function selected for this section is `CSM - Convert MassData to Argument.vim`, so it does not include the `DataType` section.
  - Step 2.1: Construct raw data, which in a real-world program comes from hardware acquisition, data reception, etc.
  - Step 2.2: Call `CSM - Convert MassData to Argument.vim` to convert the raw data into a MassData argument. You can view the converted argument format on the front panel. The `DataType` section is not included.
  - Step 2.3: Use `CSM - Argument Type.vi` to retrieve the CSM argument tag, which in this case is `<massdata>`.
  - Step 2.4: Convert the MassData argument back to raw data. You can view the converted data on the front panel. The converted data should match the original data exactly.



## View MassData Cache Status (2. Show MassData Cache Status in FP.vi)

### Overview

MassData uses a background circular queue to cache data. You can configure the size of the queue via the CSM API parameters. This example demonstrates how to view the MassData cache status.

### Introduction

MassData provides a helper function, `CSM - MassData Update Status Indicator.vi`, for viewing the status of the cache. This example illustrates how to use this function.

### Steps

- Step 1: Use `CSM - Config MassData Parameter Cache Size.vi` to set the cache size. You can visually verify on the interface that this setting takes effect.
- Step 2: In every loop iteration, construct a new set of data.
- Step 3: Use the CSM MassData API to pack and unpack the data, simulating usage in an actual program.
- Step 4: Use `CSM - MassData Update Status Indicator.vi` to update the vertical cache status indicator on the UI.
- Step 5: Use `CSM - MassData Update Status Indicator.vi` to update the horizontal cache status indicator on the UI.
- Step 6: Loop interval. Steps 3 through 4 are repeated in each iteration.
- Step 7: (Optional) You can use the CSM Tool provided by this addon to view the MassData cache status more quickly.



## Using MassData in a Non-CSM Framework (3. MassData in Non-CSM Framework.vi)

### Overview

You can use MassData in non-CSM framework. This example demonstrates how to utilize MassData in a non-CSM framework.

### Introduction

Using a Producer/Consumer design pattern example, this VI demonstrates how to use MassData in a non-CSM framework. The data producer is responsible for generating data, packing data into a MassData argument, and transmitting data to the data consumer via a queue. The data consumer is responsible for consuming the data, unpacking the MassData format back into raw data, and processing the raw data. This example illustrates the entire process.

### Steps

- Step 1: Use `CSM - Config MassData Parameter Cache Size.vi` to set the cache size.
- Step 2: Data producer loop
  - Step 2.1: Construct raw data, which in a real-world program comes from hardware acquisition, data reception, etc.
  - Step 2.2: Call `CSM - Convert MassData to Argument.vim` to convert the raw data into a MassData argument.
  - Step 2.3: Transmit the converted MassData argument to the data consumer via a queue.
- Step 3: Data consumer loop
  - Step 3.1: Receive the MassData argument from the queue.
  - Step 3.2: Call `CSM - Convert Argument to MassData.vim` to convert the MassData argument back into raw data.
  - Step 3.3: (Optional) Use `CSM - MassData Update Status Indicator.vi` to update the cache status indicator on the UI.



## Using MassData in the CSM Framework (4. MassData in CSM.vi)

### Overview

Demonstrates how to use MassData within the CSM framework.

### Introduction

This example uses a Producer/Consumer scenario to show how MassData operates within the CSM context.

A non-CSM loop acts as the data producer, responsible for generating data, packing the data into a MassData argument, and sending the data via a synchronous message to the CSM module, which acts as the data consumer. This example demonstrates this process.

### Steps

- Step 1: Use `CSM - Config MassData Parameter Cache Size.vi` to set the cache size.
- Step 2: Data producer loop. This loop is not a CSM module.
  - Step 2.1: Construct raw data, which in a real-world program comes from hardware acquisition, data reception, etc. Call `CSM - Convert MassData to Argument.vim` to convert the raw data into a MassData argument.
  - Step 2.2: Use `CSM - Wait and Send Message for Reply.vi` to send the data as an argument for `API: Update Waveform` to the CSM module, marking the sender as data producer.
  - Step 2.3: Data is sent only when the Generate button is pressed.
  - Step 2.4: (Optional) Use `CSM - MassData Update Status Indicator.vi` to update the cache status indicator on the UI.
- Step 3: Data consumer loop. This loop is a CSM module named "CSM".
  - Step 3.1: In the `API: Update Waveform` case, take the received argument and use `CSM - Convert Argument to MassData.vim` to convert the MassData argument back to raw data and display the data.
  - Step 3.3: (Optional) Other cases remain consistent with the template and are unmodified.
- Step 4: During the program exit process, use `CSM - Wait and Send Message for Reply.vi` to send the synchronous message "Macro: Exit" to the CSM module, causing the CSM module to shut down.

## Simulated MassData (5. Simulate MassData.vi)

### Overview

Shared core V2 can generate simulated data directly from a `<MassData>Sim:` description, for demonstrating, testing, and validating MassData argument transfer. Simulated data is neither written to the shared cache nor reflected in the cache read/write status.

### Introduction

A simulation description consists of `Sim:<mode>` and named `Tag:Value` fields. `Sim` accepts `Sine`, `Ramp`, `Pulse`, `Triangle`, `Square`, `Sawtooth`, and `Noise`.

```text
<MassData>Sim:Sine;DataType:Waveform
<MassData>Sim:Sine;DT:1D DBL;Amp:2;Freq:5
<MassData>Sim:Ramp;DT:1D I32;Start:0;Inc:1;Cnt:1000
<MassData>Sim:Pulse;DT:1D Boolean;Per:100;Hi:50
<MassData>Sim:Noise;DT:1D DBL;Amp:2;Seed:7
```

`DataType` (abbreviation `DT`) is required and accepts `Waveform`, `1D Double Float` (or `1D DBL`), `1D SGL`, `1D I8/I16/I32/I64`, `1D U8/U16/U32/U64`, and `1D Boolean`, case-insensitively.

| Field | Abbreviation | Default | Meaning |
| --- | --- | --- | --- |
| `DataType` | `DT` | Required | Target data type |
| `Amplitude` | `Amp` | `1` | Amplitude of periodic waves or noise |
| `Frequency` | `Freq` | `10` | Frequency of periodic waves, Hz |
| `Phase` | `Ph` | `0` | Initial phase of periodic waves, radians |
| `Offset` | `Off` | `0` | Offset of periodic waves or noise |
| `SampleRate` | `SR` | `1000` | Sample rate, Hz |
| `Count` | `Cnt` | `1000` | Number of output points |
| `Start` | `St` | `0` | First value of the ramp |
| `Step` | `Inc` | `1` | Increment between ramp values |
| `Period` | `Per` | `100` | Pulse period in points |
| `High` | `Hi` | `50` | High-level points per period |
| `Seed` | `Sd` | `1` | Noise seed, U32 integer |

### Rules and Limits

- Field order is free, tags are case-insensitive, and surrounding whitespace is ignored; only full names or abbreviations listed above are accepted.
- All fields except `DataType` may be omitted and use their default values. If `DataType` / `DT` appears more than once, the first value wins; any other duplicate, unknown, or inapplicable field reports an error.
- `Sine`, `Ramp`, `Triangle`, `Square`, `Sawtooth`, and `Noise` support `Waveform` and all numeric array types listed above; `Pulse` also supports `1D Boolean`. Unsupported combinations report an error.
- Point `i` of `Sine` is `Offset + Amplitude * sin(Phase + 2*pi*Frequency*i/SampleRate)`; point `i` of `Ramp` is `Start + i*Step`; `Noise` uses a deterministic pseudo-random sequence starting from `Seed`, so the same parameters always generate the same data, and it does not accept `Frequency` / `Phase`.
- `Pulse` outputs a high level for the first `High` points of each period and requires `Period > 0` and `High <= Period`.
- Integer arrays round values half away from zero and saturate to the target type range. `Count` is an integer in `0..1000000`; `SampleRate` must be greater than zero with a finite reciprocal; `Ramp`, `Pulse`, and `Noise` accept `SampleRate` only when the output type is `Waveform`.
- `Waveform` uses a zero timestamp and `dt = 1/SampleRate`. Numbers use `.` as the decimal separator and support scientific notation; non-finite values are rejected.
- When passing a simulation description through a CSM message, process separators such as semicolons with the existing argument escaping rules so that the complete description reaches the decode entry point.

### Difference from Cache References

- A regular `<MassData>Start:<N>;Size:<N>` reference points to data already written to the shared cache by the encoding VI and may omit `DataType`.
- A simulation description generates data directly from its fields without writing to the shared cache or updating the cache read/write status; the result depends only on the description and output type, and the same description can be reused by multiple receivers.
- Simulation is implemented only by the shared core V2 decode interface and is not supported by the legacy FGV branch.
- `CSM_MassDataResolveArgument` queries the required byte count before buffer allocation and also reports the simulation flag on success. See the simulation parameters section of `docs/c-abi.md` for the complete rules and examples.