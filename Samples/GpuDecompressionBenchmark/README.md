# GpuDecompressionBenchmark
This sample provides a quick way to see the DirectStorage runtime decompression performance by reading the contents of a file, compressing it and then decompressing multiple ways while measuring the bandwidth and CPU usage.  Decompression is performed using the GPU as well as the CPU for comparison.

![GpuDecompressionBenchmark Render](GpuDecompressionBenchmarkRender.png)

## Features

- **Single file or directory input** — pass a directory to bundle all files into a single chunked archive, or pass a single file.
- **Configurable chunk size** — defaults to 256 KiB; adjustable via `-chunksize`.
- **Sustained throughput mode** — keeps the DirectStorage queue continuously fed for a specified duration to measure sustained performance (`-sustained`).
- **Validation mode** — compares decompressed output against the original uncompressed data to verify correctness (`-validate`).
- **Archive preparation mode** - generates or reuses the selected archives without running benchmarks (`-preparearchives`).
- **Configurable CPU decompression workers** - controls DirectStorage's built-in CPU worker count for GDeflate, Zstd, and GACL and the custom worker count for ZLib (`-cpudecompressionthreads`).
- **D3D12 adapter selection** - selects the D3D12 adapter used by DirectStorage queues (`-d3d12adapter`).
- **Configurable test selection** - runs one or more named scenarios with a single comma-separated `-test` argument.
- **GACL texture decompression** - benchmarks CPU or GPU Zstd decompression followed by GACL BCn unshuffle. GACL archives are generated on x64 and can be consumed on x64 or ARM64.
- **Archive caching** — compressed archives and metadata are cached on disk and reused when the archives and chunk size are unchanged.
- **Clipboard export** — results are automatically copied to the clipboard in a tab-separated format, ready to paste into the included [Excel workbook](Visualization.xlsx) for visualization.

## Benchmark Results
By default, the benchmark submits batches with idle gaps between iterations and averages the results. Use `-sustained` to measure sustained throughput with the DirectStorage queue kept continuously fed. This better reflects real-world loading scenarios where many requests are in flight.

The benchmark results will be copied to the clipboard, and ready to paste into this [Excel document](Visualization.xlsx) which will render graphs like the following.

![GpuDecompressionBenchmark Bandwidth Graph](stagingbuffersizevsbandwidth.png)


![GpuDecompressionBenchmark ProcessCycles Graph](stagingbuffersizevsprocesscycles.png)

# Build
Install [Visual Studio](http://www.visualstudio.com/downloads) or higher.

Open the following Visual Studio solution and build
```
Samples\GpuDecompressionBenchmark\GpuDecompressionBenchmark.sln
```

# Usage
```
GpuDecompressionBenchmark <path> [-test:<name,name,...>] [-chunksize:<KiB>] [-stagingbuffersizes:<MiB,MiB,...>] [-cpudecompressionthreads:<count>] [-d3d12adapter:<index>] [-listd3d12adapters] [-sustained:<seconds>] [-preparearchives] [-validate]
```
## Arguments

| Argument | Description |
|---|---|
| `<path>` | Required. Path to a single file or a directory. When a directory is specified, all files within it are collected into a single chunked archive. |
| `-test:<name,name,...>` | Optional. Run only the named scenarios. Names are case-insensitive; empty and duplicate names are ignored, while unknown or unavailable names are errors. Without this argument, all platform-available scenarios run. |
| `-chunksize:<KiB>` | Optional. Uncompressed chunk size in KiB. Default is `256`. |
| `-stagingbuffersizes:<MiB,MiB,...>` | Optional. Run only the specified staging buffer sizes, in MiB, in the order provided. Values must be from `1` through `4095`; duplicates are ignored. Without this argument, the benchmark uses powers of two from `1` through `1024` MiB. |
| `-cpudecompressionthreads:<count>` | Optional. Positive number of threads used by the CPU decompression scenarios. Configures DirectStorage's built-in workers for GDeflate, Zstd, and GACL and custom workers for ZLib. Defaults to `std::thread::hardware_concurrency()`; larger values are clamped to hardware concurrency. |
| `-d3d12adapter:<index>` | Optional. Select the compatible D3D12 adapter used by all DirectStorage queues, including CPU scenarios and validation. Hardware adapters are indexed in high-performance preference order, followed by WARP. Defaults to index `0`; an invalid or unavailable index falls back to `0`. |
| `-listd3d12adapters` | Optional. List compatible D3D12 adapters and their indices, then exit before archive generation. |
| `-sustained:<seconds>` | Optional. Measure sustained throughput for the given number of seconds with the DirectStorage queue kept continuously fed. |
| `-preparearchives` | Optional. Generate or reuse archives for the selected scenarios and exit before benchmarking. When combined with `-validate`, one DirectStorage validation pass runs for each selected scenario before exiting, including when its archive was already cached. |
| `-validate` | Optional. Compare decompressed output against the original uncompressed input on the first run to verify correctness. |

## Test scenarios

| Name | Description |
|---|---|
| `uncompressed` | DirectStorage file reads without decompression. |
| `cpuzlib` | Custom CPU ZLib decompression. Available on x64. |
| `cpugdeflate` | DirectStorage built-in CPU GDeflate decompression. |
| `gpugdeflate` | DirectStorage GPU GDeflate decompression. |
| `cpuzstd` | DirectStorage built-in CPU Zstd decompression. |
| `gpuzstd` | DirectStorage GPU Zstd decompression. |
| `cpugacl` | DirectStorage built-in CPU Zstd decompression followed by GPU GACL unshuffle. ARM64 requires an x64-generated cached GACL archive. |
| `gpugacl` | DirectStorage GPU Zstd decompression followed by GPU GACL unshuffle. ARM64 requires an x64-generated cached GACL archive. |

The uncompressed comparison archive is always generated, even when its timing scenario is not selected. ARM64 default runs omit ZLib and GACL. GACL can be explicitly selected on ARM64 when a valid x64-generated cache is available; explicitly selecting ZLib remains an error.

## DDS input conditioning

The benchmark recognizes DDS files using BC1, BC3, BC4, BC5, or BC7 formats. For those files, it omits the DDS header and chunks DirectXTex's complete contiguous pixel payload, which includes all mip levels, array items, cubemap faces, and depth slices. All selected codecs use that same conditioned dataset so their results remain comparable. Other files and unsupported DDS formats remain raw input.

Files with DDS magic must be parseable by DirectXTex. If parsing fails, archive generation fails for all scenarios and the benchmark reports the file and HRESULT rather than treating the file as raw input. This also prevents a selected GACL scenario from silently producing Zstd-only data for malformed DDS input.

When a GACL scenario is selected, only compatible BCn chunks from supported DDS files are GACL-conditioned. Non-DDS files, unsupported DDS formats, and chunks without an applicable GACL shuffle fall back to the DirectStorage Zstd codec. GACL-conditioned chunks use Zstd level 19 and GACL's default target block size. The standard Zstd archive also uses DirectStorage's best-ratio setting.

## Examples
Benchmark a single file with default settings:
```
Samples\GpuDecompressionBenchmark\x64\Debug\GpuDecompressionBenchmark.exe SomeDataFile.ext
```
Benchmark a directory of assets with 512 KiB chunks:
```
Samples\GpuDecompressionBenchmark\x64\Debug\GpuDecompressionBenchmark.exe C:\GameAssets -chunksize:512
```
Run the CPU decompression scenarios with eight worker threads:
```
Samples\GpuDecompressionBenchmark\x64\Debug\GpuDecompressionBenchmark.exe C:\GameAssets -test:cpugdeflate,cpuzstd,cpugacl -cpudecompressionthreads:8
```
Run a 10-second sustained throughput test with validation:
```
Samples\GpuDecompressionBenchmark\x64\Debug\GpuDecompressionBenchmark.exe C:\GameAssets -sustained:10 -validate
```
List compatible D3D12 adapters, then run on adapter 1:
```
Samples\GpuDecompressionBenchmark\x64\Debug\GpuDecompressionBenchmark.exe SomeDataFile.ext -listd3d12adapters
Samples\GpuDecompressionBenchmark\x64\Debug\GpuDecompressionBenchmark.exe SomeDataFile.ext -d3d12adapter:1
```

## Prepare GACL archives on x64 for ARM64

The GACL compression library is available only to the x64 build, but DirectStorage can consume the resulting archive from the ARM64 build. First run the x64 executable with `-preparearchives`. Selecting either GACL scenario creates the shared `.gacl` archive and its `.gacl.metadata` file:

```
Samples\GpuDecompressionBenchmark\x64\Debug\GpuDecompressionBenchmark.exe C:\GameAssets -test:cpugacl -preparearchives
```

Run the ARM64 executable against the same input path and chunk size. Both cache files must remain available beside the input-derived archive path:

```
Samples\GpuDecompressionBenchmark\ARM64\Debug\GpuDecompressionBenchmark.exe C:\GameAssets -test:cpugacl,gpugacl -validate
```

The ARM64 run loads the cached archive without invoking GACL compression. `-validate` performs one DirectStorage decompression validation pass for each selected scenario before benchmarking.

## Related links
* https://aka.ms/directstorage
* [DirectX Landing Page](https://devblogs.microsoft.com/directx/landing-page/)
* [Discord server](http://discord.gg/directx)
* [PIX on Windows](https://devblogs.microsoft.com/pix/documentation/)

