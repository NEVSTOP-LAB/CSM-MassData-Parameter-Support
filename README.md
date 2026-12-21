# CSM-Addon-MassData-Parameter-Support

[English](./README.md) | [中文](./README(zh-cn).md)

[![Image](https://www.vipm.io/package/nevstop_lib_csm_massdata_parameter_support/badge.svg?metric=installs)](https://www.vipm.io/package/nevstop_lib_csm_massdata_parameter_support/)
[![Image](https://www.vipm.io/package/nevstop_lib_csm_massdata_parameter_support/badge.svg?metric=stars)](https://www.vipm.io/package/nevstop_lib_csm_massdata_parameter_support/)
[![GitHub all releases](https://img.shields.io/github/downloads/NEVSTOP-LAB/CSM-MassData-Parameter-Support/total)](https://github.com/NEVSTOP-LAB/CSM-MassData-Parameter-Support/releases)

## Overview

CSM-MassData-Parameter-Support is an add-on for the Communicable State Machine (CSM) framework that enables efficient transfer of large datasets between CSM modules. Instead of encoding large data directly into the API string, it uses a reference mechanism to pass data by reference, overcoming the limitations of API strings for large data transfer.

## Why MassData Support?

In LabVIEW test and measurement applications, handling large data types such as waveforms and 1D/2D arrays is common, especially in high-sampling-rate and multi-channel systems. Transferring such data using traditional API string encoding is inefficient due to:

- Extra memory overhead from plaintext encoding
- Performance cost of encoding/decoding large data
- Excessive log noise that degrades debug readability

## How It Works

MassData Support is based on the following principle:

1. **Encode**: Convert large data into a compact reference string ("address") instead of encoding the data inline
2. **Transmit**: Send the reference string through CSM's invisible bus
3. **Decode**: The receiving CSM module uses the reference string to retrieve the original data

The reference string contains three fields — `flag`, `start position`, and `size` — which together act as a locator for the actual data stored in a shared memory buffer.

## Key Benefits

1. **Efficient Transmission**: Only a compact reference string is transferred, avoiding full data copies
2. **Memory Efficient**: Large data is stored once regardless of the number of receivers
3. **Cleaner Logs**: Compact reference strings keep CSM log output concise and readable

## Data Lifecycle

- MassData uses a circular buffer internally
- When the buffer is full, new data overwrites old data from the beginning
- Overwritten data cannot be recovered; an old reference reads the current contents without detecting overwrite
- All CSM modules in the same application share the same MassData buffer

## Thread Safety

Shared core v2 (C ABI version 2) supports concurrent calls from multiple threads in the same process. See [docs/c-abi.md](docs/c-abi.md) for the detailed contract.

- All exported C API functions may be called concurrently from any thread. Threads, multiple library copies loaded in one process, and processes sharing an arena are coordinated by a local read-write lock and OS file locks.
- Reads may run in parallel. Writes and cache-size configuration are exclusive; concurrent calls produce results consistent with some serial execution order.
- MassData still uses one ring buffer: concurrent writes may overwrite data referenced by existing parameters, and old parameters read the current contents without detecting overwrite.
- Input and output buffers belong to the caller; do not share the same buffer between concurrent calls without caller-side synchronization.
- During process exit the core stops accepting new shared-arena calls and waits for in-flight arena calls to finish; new arena calls return `ERR_IO`. On POSIX, a child created by `fork()` reattaches to the same arena on its first arena call.

The concurrency contract above applies to the shared core implementation selected by `CSM_MASSDATA_VERSION==2`.

## Best Practices

1. **Avoid Long-Lived Data**: Do not use MassData for data that must persist indefinitely
2. **Set an Appropriate Cache Size**: Use `Config MassData Parameter Cache Size.vi` to configure the buffer size
   - Too large wastes memory
   - Too small causes frequent overwrites
3. **Monitor Cache Usage**: Use the provided debugging tools to observe cache usage and tune the configuration

## Installation

Install via VIPM (VI Package Manager). After installation, find it in the CSM add-ons palette.

## LabVIEW Shared Core

The public VIs in this add-on use a Conditional Disable Structure to select the shared-core implementation. The `CSM_MASSDATA_VERSION==2` branch calls the shared core library, while the `Default` branch keeps the legacy FGV implementation. This repository's project defines `CSM_MASSDATA_VERSION,2` in `CCSymbols`. When using these VIs in another LabVIEW project, define the same symbol in that project's Conditional Disable Settings to select the shared-core implementation. See [docs/labview.md](docs/labview.md) for details.

> [!NOTE]
> Without the `CSM_MASSDATA_VERSION==2` symbol, the public VIs use the legacy FGV implementation in the `Default` branch.

## Shared Core v2 Compatibility

Shared core v2 (`CSM_MASSDATA_VERSION==2`, C ABI version 2) keeps the public VI names and connector panes; the configuration VI adds a `Reset` input (default `false`). The legacy FGV branch and the v2 shared core use the same parameter format but separate storage; parameters written by one branch are not valid in the other.

Prebuilt shared core libraries and minimum platform requirements:

| Platform | Library | Requirement |
| --- | --- | --- |
| Windows x86 | `win32/csm_massdata.x86.dll` | Windows Vista+ API level (PE subsystem 6.00); imports only `KERNEL32.dll`, no VC++ runtime required |
| Windows x64 | `win64/csm_massdata.x64.dll` | Same as Windows x86 |
| Linux x64 | `linux64/libcsm_massdata.x64.so` | glibc 2.17+, generic x86-64 |
| Linux ARM64 | `linux-arm64/libcsm_massdata.arm64.so` | glibc 2.17+, ARMv8-A |
| NI Linux RT x64 | `nilinuxrt64/libcsm_massdata.x64.so` | glibc 2.17+ |

- Linux libraries are built in manylinux2014 containers (CentOS 7, GCC 10) and require no symbol version newer than `GLIBC_2.17`, covering RHEL 7+, Debian 8+, Ubuntu 13.10+, AlibabaCloud 3, and similar distributions. AArch64 glibc starts at 2.17, so x64 uses the same baseline.
- Windows libraries link the C runtime statically and load without the VC++ Redistributable; `dumpbin /dependents` shows only `KERNEL32.dll`.
- All processes sharing an arena must use ABI version 2 libraries. 32-bit and 64-bit processes can share one arena, and multiple library copies can be loaded in one process. An arena created by an incompatible ABI version returns `ERR_ABI_MISMATCH`.
- Parameters contain only `Start`, `Size`, and optional `DataType`, without arena identity or bitness, so they cannot be reused across arenas or machines. The legacy FGV branch and the v2 shared core do not share storage; a parameter must be read by the implementation that wrote it.
- No prebuilt libraries are provided for macOS, musl-based Linux (Alpine), or other architectures.

> [!NOTE]
> NI Linux RT has no device runtime verification yet; see [#50](https://github.com/NEVSTOP-LAB/CSM-MassData-Parameter-Support/issues/50).

## Usage

1. Use encoding VIs to convert large data into MassData arguments
2. Pass these arguments between CSM modules via CSM's parameter passing mechanism
3. Use decoding VIs at the receiving end to retrieve the original data

The shared core v2 decoder accepts simulation descriptions such as
`<MassData>Sim:Sine;DataType:1D DBL;Amp:2;Freq:5` without accessing the shared
cache. `Sine`, `Ramp`, `Pulse`, `Triangle`, `Square`, `Sawtooth`, and `Noise`
support numeric arrays and waveforms; `Pulse` also supports Boolean arrays.
`CSM_MassDataResolveArgument` reports the required
size and whether the description is simulated. LabVIEW callers can obtain the
required data type from a prototype; the decoding VI's handling of simulation
descriptions has not yet been verified. The legacy FGV does not implement simulation.
See [simulation parameters](docs/c-abi.md#模拟参数) for types and defaults.

## Examples

See the example folder for demonstrations of:

1. MassData argument format
2. Displaying MassData cache status on the front panel
3. Using MassData in non-CSM frameworks
4. Using MassData with CSM
5. Simulated MassData ([parameters](docs/c-abi.md#模拟参数))
6. Sharing MassData with C/C++, C# and Python ([guide](docs/examples.md))

## Development Environment

LabVIEW 2017 or later

Shared-core design, interfaces, build and verification status are documented under [docs](docs/README.md). Contribution guidelines and thread-safety requirements are in [CONTRIBUTING.md](CONTRIBUTING.md).

## License

This project is licensed under the MIT License — see the LICENSE file for details.

