//
// Copyright (c) Microsoft. All rights reserved.
// This code is licensed under the MIT License (MIT).
// THIS CODE IS PROVIDED *AS IS* WITHOUT WARRANTY OF
// ANY KIND, EITHER EXPRESS OR IMPLIED, INCLUDING ANY
// IMPLIED WARRANTIES OF FITNESS FOR A PARTICULAR
// PURPOSE, MERCHANTABILITY, OR NON-INFRINGEMENT.
//

#define NOMINMAX

#include "Compression.h"
#include "CustomDecompression.h"
#include "Metadata.h"
#include "Validation.h"

#include "DStorageTestContext.h"

#include <dxgi1_6.h>
#include <winrt/windows.applicationmodel.datatransfer.h>

#include <chrono>
#include <filesystem>
#include <iostream>
#include <limits>
#include <memory>
#include <sstream>
#include <system_error>

using winrt::check_hresult;
using winrt::com_ptr;

void SetClipboardText(std::wstring const& str);

struct D3D12AdapterInfo
{
    com_ptr<IDXGIAdapter1> Adapter;
    DXGI_ADAPTER_DESC1 Description{};
    bool IsWarp = false;
};

static std::vector<D3D12AdapterInfo> EnumerateD3D12Adapters()
{
    com_ptr<IDXGIFactory6> factory;
    check_hresult(CreateDXGIFactory2(0, IID_PPV_ARGS(factory.put())));

    std::vector<D3D12AdapterInfo> adapters;
    for (uint32_t index = 0;; ++index)
    {
        com_ptr<IDXGIAdapter1> adapter;
        HRESULT hr = factory->EnumAdapterByGpuPreference(
            index,
            DXGI_GPU_PREFERENCE_HIGH_PERFORMANCE,
            IID_PPV_ARGS(adapter.put()));
        if (hr == DXGI_ERROR_NOT_FOUND)
        {
            break;
        }
        check_hresult(hr);

        DXGI_ADAPTER_DESC1 description{};
        check_hresult(adapter->GetDesc1(&description));
        if ((description.Flags & DXGI_ADAPTER_FLAG_SOFTWARE) != 0 ||
            FAILED(D3D12CreateDevice(adapter.get(), D3D_FEATURE_LEVEL_12_1, __uuidof(ID3D12Device), nullptr)))
        {
            continue;
        }

        adapters.push_back({std::move(adapter), description, false});
    }

    com_ptr<IDXGIAdapter1> warpAdapter;
    check_hresult(factory->EnumWarpAdapter(IID_PPV_ARGS(warpAdapter.put())));
    if (SUCCEEDED(D3D12CreateDevice(warpAdapter.get(), D3D_FEATURE_LEVEL_12_1, __uuidof(ID3D12Device), nullptr)))
    {
        DXGI_ADAPTER_DESC1 description{};
        check_hresult(warpAdapter->GetDesc1(&description));
        adapters.push_back({std::move(warpAdapter), description, true});
    }

    return adapters;
}

static void PrintD3D12Adapter(uint32_t index, D3D12AdapterInfo const& adapter)
{
    std::wcout << L"  [" << index << L"] " << adapter.Description.Description;
    if (adapter.IsWarp)
    {
        std::wcout << L" (WARP)";
    }
    std::wcout << std::endl;
}

void ShowHelpText()
{
    std::cout << "Compresses a file or set of files, saves it to disk, and then loads & decompresses using DirectStorage." << std::endl
              << std::endl;
    std::cout << "USAGE: GpuDecompressionBenchmark <path> [-test:<name,name,...>] [-chunksize:chunk size in KiB] [-stagingbuffersizes:<MiB,MiB,...>] [-cpudecompressionthreads:<count>] [-d3d12adapter:<index>] [-listd3d12adapters] [-sustained:seconds] [-preparearchives] [-validate]" << std::endl << std::endl;
    std::cout << "       <path>: If a directory is specifed then the contents of that directory will be enumerated and collected into a" << std::endl;
    std::cout << "               single chunked archive for benchmarking. " << std::endl;
    std::cout << "       [-test:<name,name,...>]: Run only the named tests. Names: uncompressed, cpuzlib, cpugdeflate," << std::endl;
    std::cout << "                                gpugdeflate, cpuzstd, gpuzstd, cpugacl, gpugacl." << std::endl;
    std::cout << "                                With no -test argument, all default tests for the platform run." << std::endl;
    std::cout << "                                ZLib is available on x64 only. ARM64 GACL tests require explicit" << std::endl;
    std::cout << "                                selection and an x64-generated cached GACL archive." << std::endl;
    std::cout << "       [-chunksize:chunk size in KiB]: Default chunk size is 256KiB." << std::endl;
    std::cout << "       [-stagingbuffersizes:<MiB,MiB,...>]: Run only the specified staging buffer sizes in MiB (1-4095); defaults to powers of two from 1-1024." << std::endl;
    std::cout << "       [-cpudecompressionthreads:<count>]: Number of threads used for CPU decompression scenarios." << std::endl;
    std::cout << "                                           Configures DirectStorage's built-in workers for GDeflate/Zstd/GACL and custom" << std::endl;
    std::cout << "                                           workers for ZLib. Defaults to hardware concurrency, or 1 when unavailable." << std::endl;
    std::cout << "                                           Values above hardware concurrency are clamped." << std::endl;
    std::cout << "       [-d3d12adapter:<index>]: Select the D3D12 adapter used by DirectStorage queues. Defaults to 0." << std::endl;
    std::cout << "                                Hardware adapters are ordered by high-performance preference, with WARP last." << std::endl;
    std::cout << "                                Invalid indices fall back to adapter 0." << std::endl;
    std::cout << "       [-listd3d12adapters]: List compatible D3D12 adapters and exit." << std::endl;
    std::cout << "       [-sustained:seconds]: Measure sustained throughput for N seconds with the DirectStorage queue kept continuously fed" << std::endl;
    std::cout << "       [-preparearchives]: Generate or reuse archives for the selected tests and exit before benchmarking." << std::endl;
    std::cout << "                            With -validate, run one DirectStorage validation pass per selected test before exiting." << std::endl;
    std::cout << "       [-validate]: Compare decompressed output against the uncompressed input on the first run" << std::endl;
}

static uint64_t GetProcessCycleTime()
{
    ULONG64 cycleTime;

    winrt::check_bool(QueryProcessCycleTime(GetCurrentProcess(), &cycleTime));

    return cycleTime;
}

struct TestResult
{
    double Bandwidth;
    uint64_t ProcessCycles;
};

TestResult RunTest(
    IDStorageFactory1* factory,
    IDXGIAdapter* adapter,
    uint32_t stagingSizeMiB,
    wchar_t const* sourceFilename,
    DSTORAGE_COMPRESSION_FORMAT compressionFormat,
    Metadata const& metadata,
    int numRuns)
{
    com_ptr<IDStorageFile> file;

    HRESULT hr = factory->OpenFile(sourceFilename, IID_PPV_ARGS(file.put()));
    if (FAILED(hr))
    {
        std::wcout << L"The file '" << sourceFilename << L"' could not be opened. HRESULT=0x" << std::hex << hr
                   << std::endl;
        std::abort();
    }

    DStorageTestContext ctx(
        factory,
        adapter,
        stagingSizeMiB,
        metadata.UncompressedSize,
        compressionFormat,
        metadata.UsesGaclShuffleTransform());

    std::cout << "  " << stagingSizeMiB << " MiB staging buffer: ";
    if (metadata.LargestCompressedChunkSize > ctx.StagingBufferSizeBytes)
    {
        std::cout << " SKIPPED! " << std::endl;
        return {0, 0};
    }

    uint64_t fenceValue = 1;
    double meanBandwidth = 0;
    uint64_t meanCycleTime = 0;

    for (int i = 0; i < numRuns; ++i)
    {
        check_hresult(ctx.Fence->SetEventOnCompletion(fenceValue, ctx.FenceEvent.get()));

        if (metadata.Chunks.size() >= (DSTORAGE_MAX_QUEUE_CAPACITY / 2))
        {
            std::cout << "The number of requests exceeds half the queue capacity. This would result in auto-submit. ("
                      << DSTORAGE_MAX_QUEUE_CAPACITY / 2 << ")." << std::endl;
        }

        // Enqueue requests to load each compressed chunk.
        EnqueueChunks(ctx.Queue.get(), file.get(), compressionFormat, ctx.BufferResource.get(), metadata);

        // Signal the fence when done
        ctx.Queue->EnqueueSignal(ctx.Fence.get(), fenceValue);

        auto startTime = std::chrono::high_resolution_clock::now();
        auto startCycleTime = GetProcessCycleTime();

        // Tell DirectStorage to start executing all queued items.
        ctx.Queue->Submit();

        // Wait for the submitted work to complete
        WaitForSingleObject(ctx.FenceEvent.get(), INFINITE);

        auto endCycleTime = GetProcessCycleTime();
        auto endTime = std::chrono::high_resolution_clock::now();

        ctx.TerminateIfError();

        {
            auto duration = endTime - startTime;

            using dseconds = std::chrono::duration<double>;

            double durationInSeconds = std::chrono::duration_cast<dseconds>(duration).count();
            double bandwidth = (metadata.UncompressedSize / durationInSeconds) / 1000.0 / 1000.0 / 1000.0;
            meanBandwidth += bandwidth;

            meanCycleTime += (endCycleTime - startCycleTime);

            std::cout << ".";
        }

        ++fenceValue;
    }

    meanBandwidth /= numRuns;
    meanCycleTime /= numRuns;

    std::cout << "  " << meanBandwidth << " GB/s"
              << " mean cycle time: " << std::dec << meanCycleTime << std::endl;

    return {meanBandwidth, meanCycleTime};
}

TestResult RunSustainedThroughputTest(
    IDStorageFactory1* factory,
    IDXGIAdapter* adapter,
    uint32_t stagingSizeMiB,
    wchar_t const* sourceFilename,
    DSTORAGE_COMPRESSION_FORMAT compressionFormat,
    Metadata const& metadata,
    uint32_t durationSeconds)
{
    com_ptr<IDStorageFile> file;

    HRESULT hr = factory->OpenFile(sourceFilename, IID_PPV_ARGS(file.put()));
    if (FAILED(hr))
    {
        std::wcout << L"The file '" << sourceFilename << L"' could not be opened. HRESULT=0x" << std::hex << hr
                   << std::endl;
        std::abort();
    }

    DStorageTestContext ctx(
        factory,
        adapter,
        stagingSizeMiB,
        metadata.UncompressedSize,
        compressionFormat,
        metadata.UsesGaclShuffleTransform());
    std::cout << "  " << stagingSizeMiB << " MiB staging buffer: ";
    if (metadata.LargestCompressedChunkSize > ctx.StagingBufferSizeBytes)
    {
        std::cout << " SKIPPED! " << std::endl;
        return {0, 0};
    }

    // Running total of requests currently enqueued across all in-flight passes.
    // Incremented in enqueuePass, decremented after each fence signals to
    // reflect only the requests still live in the queue.
    uint32_t totalEnqueuedRequests = 0;

    // Helper: enqueue all chunks for one pass and signal the given fence value.
    // Does NOT call Submit().
    auto enqueuePass = [&](uint64_t signalValue)
    {
        totalEnqueuedRequests += static_cast<uint32_t>(metadata.Chunks.size());
        if (totalEnqueuedRequests >= (DSTORAGE_MAX_QUEUE_CAPACITY / 2))
        {
            std::cout << "The number of requests exceeds half the queue capacity. This would result in auto-submit. (" << DSTORAGE_MAX_QUEUE_CAPACITY / 2 << ")." << std::endl;
        }

        EnqueueChunks(ctx.Queue.get(), file.get(), compressionFormat, ctx.BufferResource.get(), metadata);
        ctx.Queue->EnqueueSignal(ctx.Fence.get(), signalValue);
    };

    using dseconds = std::chrono::duration<double>;
    const dseconds targetDuration(durationSeconds);

    int numBatches = 1;
    uint64_t fenceValue = 1;

    // Enqueue the first batch, start the clock, then submit. The loop below
    // will immediately pre-submit batch 2 before waiting on batch 1, keeping
    // the pipeline continuously fed from the very first submit onwards.
    enqueuePass(fenceValue);
    auto measureStart = std::chrono::high_resolution_clock::now();
    auto measureStartCycles = GetProcessCycleTime();
    ctx.Queue->Submit();

    while (true)
    {
        // Pre-submit the next batch before waiting on the current one,
        // keeping the decompressor continuously fed.
        uint64_t nextFenceValue = fenceValue + 1;
        enqueuePass(nextFenceValue);
        ctx.Queue->Submit();

        check_hresult(ctx.Fence->SetEventOnCompletion(fenceValue, ctx.FenceEvent.get()));
        WaitForSingleObject(ctx.FenceEvent.get(), INFINITE);

        ctx.TerminateIfError();

        // The completed pass's requests have been retired from the queue.
        totalEnqueuedRequests -= static_cast<uint32_t>(metadata.Chunks.size());

        ++numBatches;
        fenceValue = nextFenceValue;

        double elapsedSeconds = std::chrono::duration_cast<dseconds>(std::chrono::high_resolution_clock::now() - measureStart).count();

        if (elapsedSeconds >= static_cast<double>(durationSeconds))
            break;
    }

    // Wait for the final pre-submitted batch to complete
    check_hresult(ctx.Fence->SetEventOnCompletion(fenceValue, ctx.FenceEvent.get()));
    WaitForSingleObject(ctx.FenceEvent.get(), INFINITE);

    ctx.TerminateIfError();

    auto measureEnd = std::chrono::high_resolution_clock::now();
    uint64_t measureEndCycles = GetProcessCycleTime();

    double totalElapsedSeconds = std::chrono::duration_cast<dseconds>(measureEnd - measureStart).count();
    double totalUncompressedBytes = static_cast<double>(metadata.UncompressedSize) * numBatches;
    double bandwidth = (totalUncompressedBytes / totalElapsedSeconds) / 1e9;
    uint64_t meanCycles = (measureEndCycles - measureStartCycles) / numBatches;

    std::cout << "  " << bandwidth << " GB/s"
              << " mean cycle time: " << std::dec << meanCycles << " (" << numBatches << " batches)" << std::endl;

    return {bandwidth, meanCycles};
}

int wmain(int argc, wchar_t* argv[])
{
    enum class TestCase
    {
        Uncompressed,
        CpuZLib,
        CpuGDeflate,
        GpuGDeflate,
        CpuZstd,
        GpuZstd,
        CpuGacl,
        GpuGacl
    };

    constexpr bool zlibTestAvailable = USE_ZLIB != 0;
    constexpr bool gaclCompressionAvailable = USE_GACL != 0;

    struct TestCaseInfo
    {
        TestCase Value;
        const wchar_t* ArgumentName;
        const wchar_t* DisplayName;
        bool Available;
        bool SelectedByDefault;
    };

    const TestCaseInfo testCaseInfos[] = {
        {TestCase::Uncompressed, L"uncompressed", L"Uncompressed", true, true},
        {TestCase::CpuZLib, L"cpuzlib", L"ZLib", zlibTestAvailable, zlibTestAvailable},
        {TestCase::CpuGDeflate, L"cpugdeflate", L"CPU GDEFLATE", true, true},
        {TestCase::GpuGDeflate, L"gpugdeflate", L"GPU GDEFLATE", true, true},
        {TestCase::CpuZstd, L"cpuzstd", L"CPU ZSTD", true, true},
        {TestCase::GpuZstd, L"gpuzstd", L"GPU ZSTD", true, true},
        {TestCase::CpuGacl, L"cpugacl", L"CPU GACL", true, gaclCompressionAvailable},
        {TestCase::GpuGacl, L"gpugacl", L"GPU GACL", true, gaclCompressionAvailable},
    };

    std::vector<TestCase> testCases;
    for (const TestCaseInfo& info : testCaseInfos)
    {
        if (info.SelectedByDefault)
        {
            testCases.push_back(info.Value);
        }
    }

    if (argc < 2 ||
        (!std::filesystem::is_regular_file(argv[1]) &&
         !std::filesystem::is_directory(argv[1])))
    {
        ShowHelpText();
        return -1;
    }

    const wchar_t* originalFilename = argv[1];

    std::wstring uncompressedFilename = std::wstring(originalFilename) + L".uncompressed";
    std::wstring gdeflateFilename = std::wstring(originalFilename) + L".gdeflate";
    std::wstring zstdFilename = std::wstring(originalFilename) + L".zstd";
    std::wstring gaclFilename = std::wstring(originalFilename) + L".gacl";
    std::wstring zlibFilename = std::wstring(originalFilename) + L".zlib";

    std::filesystem::path inputPath = argv[1];
    std::vector<std::filesystem::path> inputFiles;
    if (std::filesystem::is_directory(inputPath))
    {
        std::wcout << "Directory of files has been specified, archives will be built using all the files found in this directory." << std::endl;
        std::error_code ec;
        std::filesystem::directory_iterator dirIter(inputPath, ec);
        if (ec)
        {
            std::cerr << "Error reading directory: " << ec.message() << std::endl;
            return -1;
        }

        for (const auto& entry : dirIter)
        {
            if (std::filesystem::is_regular_file(entry.status()))
            {
                inputFiles.push_back(entry.path());
            }
        }
    }
    else
    {
        std::wcout << "Single file has been specified, archive will be built using this file." << std::endl;
        inputFiles.push_back(inputPath);
    }

    uint32_t chunkSizeKiB = 256; // 256 KiB
    bool bValidate = false;
    bool prepareArchives = false;
    uint32_t sustainedDurationSeconds = 0;
    uint32_t hardwareConcurrency = std::thread::hardware_concurrency();
    if (hardwareConcurrency == 0)
    {
        hardwareConcurrency = 1;
    }
    uint32_t cpuDecompressionThreadCount = hardwareConcurrency;
    bool testArgumentSpecified = false;
    bool listD3D12Adapters = false;
    int d3d12AdapterIndex = 0;
    std::vector<D3D12AdapterInfo> d3d12Adapters = EnumerateD3D12Adapters();
    constexpr uint32_t MAX_STAGING_BUFFER_SIZE_MIB =
        std::numeric_limits<uint32_t>::max() / (1024 * 1024);
    std::vector<uint32_t> stagingBufferSizesMiB = {1, 2, 4, 8, 16, 32, 64, 128, 256, 512, 1024};

    for (int i = 2; i < argc; ++i)
    {
        constexpr wchar_t kTestPrefix[] = L"-test:";
        constexpr size_t kTestPrefixLen = std::size(kTestPrefix) - 1;

        constexpr wchar_t kChunkSizePrefix[] = L"-chunksize:";
        constexpr size_t kChunkSizePrefixLen = std::size(kChunkSizePrefix) - 1;

        constexpr wchar_t kStagingBufferSizesPrefix[] = L"-stagingbuffersizes:";
        constexpr size_t kStagingBufferSizesPrefixLen = std::size(kStagingBufferSizesPrefix) - 1;

        constexpr wchar_t kCpuDecompressionThreadsPrefix[] = L"-cpudecompressionthreads:";
        constexpr size_t kCpuDecompressionThreadsPrefixLen = std::size(kCpuDecompressionThreadsPrefix) - 1;

        constexpr wchar_t kD3D12AdapterPrefix[] = L"-d3d12adapter:";
        constexpr size_t kD3D12AdapterPrefixLen = std::size(kD3D12AdapterPrefix) - 1;

        constexpr wchar_t kSustainedPrefix[] = L"-sustained:";
        constexpr size_t kSustainedPrefixLen = std::size(kSustainedPrefix) - 1;

        if (_wcsnicmp(argv[i], kTestPrefix, kTestPrefixLen) == 0)
        {
            if (testArgumentSpecified)
            {
                std::wcout << L"Invalid -test argument." << std::endl;
                return -1;
            }

            testArgumentSpecified = true;
            testCases.clear();
            std::wstring testList = argv[i] + kTestPrefixLen;

            size_t start = 0;
            while (start <= testList.size())
            {
                size_t separator = testList.find(L',', start);
                size_t count = separator == std::wstring::npos ? std::wstring::npos : separator - start;
                std::wstring name = testList.substr(start, count);

                if (!name.empty())
                {
                    const TestCaseInfo* parsedTestCase = nullptr;
                    for (const TestCaseInfo& info : testCaseInfos)
                    {
                        if (_wcsicmp(name.c_str(), info.ArgumentName) == 0)
                        {
                            parsedTestCase = &info;
                            break;
                        }
                    }

                    if (!parsedTestCase || !parsedTestCase->Available)
                    {
                        std::wcout << L"Invalid test name: " << name << std::endl;
                        return -1;
                    }

                    if (std::find(testCases.begin(), testCases.end(), parsedTestCase->Value) == testCases.end())
                    {
                        testCases.push_back(parsedTestCase->Value);
                    }
                }

                if (separator == std::wstring::npos)
                {
                    break;
                }
                start = separator + 1;
            }

            if (testCases.empty())
            {
                std::wcout << L"No tests selected." << std::endl;
                return -1;
            }
        }
        else if (_wcsnicmp(argv[i], kChunkSizePrefix, kChunkSizePrefixLen) == 0)
        {
            chunkSizeKiB = _wtoi(argv[i] + kChunkSizePrefixLen);
            if (chunkSizeKiB == 0)
            {
                ShowHelpText();
                std::wcout << L"Invalid chunk size: " << (argv[i] + kChunkSizePrefixLen) << std::endl;
                return -1;
            }
        }
        else if (_wcsnicmp(argv[i], kStagingBufferSizesPrefix, kStagingBufferSizesPrefixLen) == 0)
        {
            stagingBufferSizesMiB.clear();
            std::wstringstream sizeStream(argv[i] + kStagingBufferSizesPrefixLen);
            while (true)
            {
                uint32_t stagingBufferSizeMiB = 0;
                auto next = sizeStream.peek();
                if (next < L'0' || next > L'9' ||
                    !(sizeStream >> stagingBufferSizeMiB) ||
                    stagingBufferSizeMiB == 0 ||
                    stagingBufferSizeMiB > MAX_STAGING_BUFFER_SIZE_MIB)
                {
                    std::wcout << L"Invalid -stagingbuffersizes argument." << std::endl;
                    return -1;
                }

                if (std::find(stagingBufferSizesMiB.begin(), stagingBufferSizesMiB.end(), stagingBufferSizeMiB) ==
                    stagingBufferSizesMiB.end())
                {
                    stagingBufferSizesMiB.push_back(stagingBufferSizeMiB);
                }

                if (sizeStream.peek() == std::wstringstream::traits_type::eof())
                {
                    break;
                }

                if (sizeStream.get() != L',' ||
                    sizeStream.peek() == std::wstringstream::traits_type::eof())
                {
                    std::wcout << L"Invalid -stagingbuffersizes argument." << std::endl;
                    return -1;
                }
            }
        }
        else if (_wcsnicmp(argv[i], kCpuDecompressionThreadsPrefix, kCpuDecompressionThreadsPrefixLen) == 0)
        {
            int requestedThreadCount = _wtoi(argv[i] + kCpuDecompressionThreadsPrefixLen);
            if (requestedThreadCount <= 0)
            {
                ShowHelpText();
                std::wcout << L"Invalid CPU decompression thread count: " << (argv[i] + kCpuDecompressionThreadsPrefixLen) << std::endl;
                return -1;
            }

            cpuDecompressionThreadCount = static_cast<uint32_t>(requestedThreadCount);

            if (cpuDecompressionThreadCount > hardwareConcurrency)
            {
                std::wcout << L"CPU decompression thread count " << cpuDecompressionThreadCount
                           << L" exceeds hardware concurrency; using " << hardwareConcurrency << L"." << std::endl;
                cpuDecompressionThreadCount = hardwareConcurrency;
            }
        }
        else if (_wcsicmp(argv[i], L"-validate") == 0)
        {
            bValidate = true;
        }
        else if (_wcsicmp(argv[i], L"-preparearchives") == 0)
        {
            prepareArchives = true;
        }
        else if (_wcsicmp(argv[i], L"-listd3d12adapters") == 0)
        {
            listD3D12Adapters = true;
        }
        else if (_wcsnicmp(argv[i], kD3D12AdapterPrefix, kD3D12AdapterPrefixLen) == 0)
        {
            d3d12AdapterIndex = _wtoi(argv[i] + kD3D12AdapterPrefixLen);
        }
        else if (_wcsnicmp(argv[i], kSustainedPrefix, kSustainedPrefixLen) == 0)
        {
            sustainedDurationSeconds = _wtoi(argv[i] + kSustainedPrefixLen);
            if (sustainedDurationSeconds == 0)
            {
                ShowHelpText();
                std::wcout << L"Invalid sustained duration: " << (argv[i] + kSustainedPrefixLen) << std::endl;
                return -1;
            }
        }
        else
        {
            ShowHelpText();
            std::wcout << L"Unknown argument: " << argv[i] << std::endl;
            return -1;
        }
    }

    if (listD3D12Adapters)
    {
        if (d3d12Adapters.empty())
        {
            std::wcout << L"No compatible D3D12 adapters found." << std::endl;
        }
        else
        {
            std::wcout << L"Compatible D3D12 adapters (hardware in high-performance order, WARP last):" << std::endl;
            for (uint32_t index = 0; index < d3d12Adapters.size(); ++index)
            {
                PrintD3D12Adapter(index, d3d12Adapters[index]);
            }
        }
        return 0;
    }

    if (bValidate)
    {
        std::wcout << "Validation is enabled. The decompressed output will be compared against the original uncompressed file." << std::endl;
    }

    if (sustainedDurationSeconds > 0)
    {
        if (prepareArchives)
        {
            std::wcout << L"-sustained has no effect with -preparearchives." << std::endl;
        }
        else
        {
            std::wcout << "Sustained mode enabled. Throughput will be measured for " << sustainedDurationSeconds << " second(s) with the queue kept continuously fed." << std::endl;
        }
    }

    uint32_t chunkSizeBytes = chunkSizeKiB * 1024;

    bool runGdeflate =
        std::find(testCases.begin(), testCases.end(), TestCase::CpuGDeflate) != testCases.end() ||
        std::find(testCases.begin(), testCases.end(), TestCase::GpuGDeflate) != testCases.end();
    bool runZstd =
        std::find(testCases.begin(), testCases.end(), TestCase::CpuZstd) != testCases.end() ||
        std::find(testCases.begin(), testCases.end(), TestCase::GpuZstd) != testCases.end();
    bool runGacl =
        std::find(testCases.begin(), testCases.end(), TestCase::CpuGacl) != testCases.end() ||
        std::find(testCases.begin(), testCases.end(), TestCase::GpuGacl) != testCases.end();
    bool runZlib = std::find(testCases.begin(), testCases.end(), TestCase::CpuZLib) != testCases.end();

    Metadata gaclMetadata;
#if !USE_GACL
    if (runGacl)
    {
        if (!TryLoadMetadata(gaclFilename.c_str(), chunkSizeBytes, gaclMetadata))
        {
            std::wcerr << L"No valid cached GACL archive found for '" << gaclFilename
                       << L"'. Run the x64 benchmark with the same input path and -chunksize:" << chunkSizeKiB
                       << L" using -test:cpugacl -preparearchives to prepare the archives for this test, then rerun "
                          L"this command."
                       << std::endl;
            return -1;
        }

        std::wcout << L"Using cached archive: " << gaclFilename << std::endl;
    }
#endif

    Metadata uncompressedMetadata = CompressToArchive(DSTORAGE_COMPRESSION_FORMAT_NONE, inputFiles, uncompressedFilename.c_str(), chunkSizeBytes, bValidate);

    Metadata gdeflateMetadata;
    if (runGdeflate)
    {
        gdeflateMetadata = CompressToArchive(DSTORAGE_COMPRESSION_FORMAT_GDEFLATE, inputFiles, gdeflateFilename.c_str(), chunkSizeBytes, bValidate);
    }

    Metadata zstdMetadata;
    if (runZstd)
    {
        zstdMetadata = CompressToArchive(DSTORAGE_COMPRESSION_FORMAT_ZSTD, inputFiles, zstdFilename.c_str(), chunkSizeBytes, bValidate);
    }

#if USE_GACL
    if (runGacl)
    {
        gaclMetadata = CompressToArchive(
            DSTORAGE_COMPRESSION_FORMAT_ZSTD,
            inputFiles,
            gaclFilename.c_str(),
            chunkSizeBytes,
            bValidate,
            true);
    }
#endif

    Metadata zlibMetadata;
    if (runZlib)
    {
        zlibMetadata = CompressToArchive(DSTORAGE_CUSTOM_COMPRESSION_0, inputFiles, zlibFilename.c_str(), chunkSizeBytes, bValidate);
    }

    if (prepareArchives && !bValidate)
    {
        std::cout << "Archive preparation complete." << std::endl;
        return 0;
    }

    IDXGIAdapter* selectedD3D12Adapter = nullptr;
    if (!d3d12Adapters.empty())
    {
        if (d3d12AdapterIndex < 0 || static_cast<size_t>(d3d12AdapterIndex) >= d3d12Adapters.size())
        {
            std::wcout << L"Invalid or unavailable D3D12 adapter index '" << d3d12AdapterIndex
                       << L"'; using adapter 0." << std::endl;
            d3d12AdapterIndex = 0;
        }

        D3D12AdapterInfo const& adapterInfo = d3d12Adapters[d3d12AdapterIndex];
        selectedD3D12Adapter = adapterInfo.Adapter.get();
        std::wcout << L"Using D3D12 adapter:" << std::endl;
        PrintD3D12Adapter(static_cast<uint32_t>(d3d12AdapterIndex), adapterInfo);
    }

    struct Result
    {
        TestCase TestCase;
        uint32_t StagingBufferSizeMiB;
        TestResult Data;
    };

    std::vector<Result> results;

    for (TestCase testCase : testCases)
    {
        DStorageTestContext::ResetDecompressionPathOutput();

        DSTORAGE_COMPRESSION_FORMAT compressionFormat;
        DSTORAGE_CONFIGURATION config{};
        int numRuns = 0;
        Metadata* metadata = nullptr;
        wchar_t const* filename = nullptr;
        bool usesCustomDecompression = false;

        switch (testCase)
        {
        case TestCase::Uncompressed:
            compressionFormat = DSTORAGE_COMPRESSION_FORMAT_NONE;
            numRuns = 10;
            metadata = &uncompressedMetadata;
            filename = uncompressedFilename.c_str();
            std::cout << "Uncompressed:" << std::endl;
            break;

        case TestCase::CpuZLib:
            compressionFormat = DSTORAGE_CUSTOM_COMPRESSION_0;
            numRuns = 2;
            usesCustomDecompression = true;

            config.NumBuiltInCpuDecompressionThreads = DSTORAGE_DISABLE_BUILTIN_CPU_DECOMPRESSION;
            config.DisableGpuDecompression = true;

            metadata = &zlibMetadata;
            filename = zlibFilename.c_str();
            std::cout << "ZLib:" << std::endl;
            break;

        case TestCase::CpuGDeflate:
            compressionFormat = DSTORAGE_COMPRESSION_FORMAT_GDEFLATE;
            numRuns = 2;

            config.NumBuiltInCpuDecompressionThreads =
                static_cast<int32_t>(cpuDecompressionThreadCount);
            config.DisableGpuDecompression = true;

            metadata = &gdeflateMetadata;
            filename = gdeflateFilename.c_str();
            std::cout << "CPU GDEFLATE:" << std::endl;
            break;

        case TestCase::GpuGDeflate:
            compressionFormat = DSTORAGE_COMPRESSION_FORMAT_GDEFLATE;
            numRuns = 10;
            metadata = &gdeflateMetadata;
            filename = gdeflateFilename.c_str();
            std::cout << "GPU GDEFLATE:" << std::endl;
            break;

        case TestCase::CpuZstd:
            compressionFormat = DSTORAGE_COMPRESSION_FORMAT_ZSTD;
            numRuns = 5;

            config.NumBuiltInCpuDecompressionThreads =
                static_cast<int32_t>(cpuDecompressionThreadCount);
            config.DisableGpuDecompression = true;

            metadata = &zstdMetadata;
            filename = zstdFilename.c_str();
            std::cout << "CPU ZSTD:" << std::endl;
            break;

        case TestCase::GpuZstd:
            compressionFormat = DSTORAGE_COMPRESSION_FORMAT_ZSTD;
            numRuns = 10;
            metadata = &zstdMetadata;
            filename = zstdFilename.c_str();
            std::cout << "GPU ZSTD:" << std::endl;
            break;

        case TestCase::CpuGacl:
            compressionFormat = DSTORAGE_COMPRESSION_FORMAT_ZSTD;
            numRuns = 5;

            config.NumBuiltInCpuDecompressionThreads =
                static_cast<int32_t>(cpuDecompressionThreadCount);
            config.DisableGpuDecompression = true;

            metadata = &gaclMetadata;
            filename = gaclFilename.c_str();
            std::cout << "CPU GACL:" << std::endl;
            break;

        case TestCase::GpuGacl:
            compressionFormat = DSTORAGE_COMPRESSION_FORMAT_ZSTD;
            numRuns = 10;
            metadata = &gaclMetadata;
            filename = gaclFilename.c_str();
            std::cout << "GPU GACL:" << std::endl;
            break;

        default:
            std::terminate();
        }

        check_hresult(DStorageSetConfiguration(&config));

        com_ptr<IDStorageFactory1> factory;
        check_hresult(DStorageGetFactory(IID_PPV_ARGS(factory.put())));

        factory->SetDebugFlags(DSTORAGE_DEBUG_SHOW_ERRORS | DSTORAGE_DEBUG_BREAK_ON_ERROR);

        std::unique_ptr<CustomDecompression> customDecompression;
        if (usesCustomDecompression)
        {
            try
            {
                customDecompression = std::make_unique<CustomDecompression>(factory.get(), cpuDecompressionThreadCount);
            }
            catch (std::system_error const& error)
            {
                std::cerr << "Failed to create " << cpuDecompressionThreadCount
                          << " CPU decompression worker thread(s): " << error.what() << std::endl;
                return -1;
            }
        }

        // Validation runs once before benchmarking or exiting archive preparation mode.
        if (bValidate)
        {
            uint32_t validationStagingMiB = 1;
            while ((validationStagingMiB * 1024) < chunkSizeKiB)
                validationStagingMiB *= 2;

            std::cout << "  Validating decompressed output ... ";
            bool passed = ValidateDecompression(
                factory.get(),
                selectedD3D12Adapter,
                validationStagingMiB,
                filename,
                uncompressedFilename.c_str(),
                compressionFormat,
                *metadata);

            if (passed)
            {
                std::cout << " PASSED." << std::endl;
            }
            else
            {
                std::cerr << " FAILED! Decompressed output does not match original." << std::endl;
                std::terminate();
            }
        }

        if (prepareArchives)
        {
            continue;
        }

        for (uint32_t stagingSizeMiB : stagingBufferSizesMiB)
        {
            if ((stagingSizeMiB *1024) < chunkSizeKiB)
                continue;

            TestResult data = {};

            if (sustainedDurationSeconds > 0)
            {
                data = RunSustainedThroughputTest(
                    factory.get(),
                    selectedD3D12Adapter,
                    stagingSizeMiB,
                    filename,
                    compressionFormat,
                    *metadata,
                    sustainedDurationSeconds);
            }
            else
            {
                data = RunTest(
                    factory.get(),
                    selectedD3D12Adapter,
                    stagingSizeMiB,
                    filename,
                    compressionFormat,
                    *metadata,
                    numRuns);
            }

            results.push_back({testCase, stagingSizeMiB, data});
        }
    }

    if (prepareArchives)
    {
        std::cout << "\nArchive preparation and validation complete." << std::endl;
        return 0;
    }

    std::cout << "\n\n";

    std::wstringstream bandwidth;
    std::wstringstream cycles;

    std::wstringstream headerStream;
    headerStream << L"\"Staging Buffer Size MiB\"";
    for (TestCase testCase : testCases)
    {
        headerStream << L"\t\"" << testCaseInfos[static_cast<size_t>(testCase)].DisplayName << L"\"";
    }

    std::wstring header = headerStream.str();
    bandwidth << header << std::endl;
    cycles << header << std::endl;

    for (uint32_t stagingBufferSize : stagingBufferSizesMiB)
    {
        std::wstringstream bandwidthRow;
        std::wstringstream cyclesRow;

        bandwidthRow << stagingBufferSize << "\t";
        cyclesRow << stagingBufferSize << "\t";

        constexpr bool showEmptyRows = true;

        bool foundOne = false;

        for (auto& testCase : testCases)
        {
            auto it = std::find_if(
                results.begin(),
                results.end(),
                [&](Result const& r) { return r.TestCase == testCase && r.StagingBufferSizeMiB == stagingBufferSize; });

            if (it == results.end())
            {
                bandwidthRow << L"\t";
                cyclesRow << L"\t";
            }
            else
            {
                bandwidthRow << it->Data.Bandwidth << L"\t";
                cyclesRow << it->Data.ProcessCycles << L"\t";
                foundOne = true;
            }
        }

        if (showEmptyRows || foundOne)
        {
            bandwidth << bandwidthRow.str() << std::endl;
            cycles << cyclesRow.str() << std::endl;
        }
    }

    std::wstringstream combined;
    combined << "Bandwidth" << std::endl
             << bandwidth.str() << std::endl
             << std::endl
             << "Cycles" << std::endl
             << cycles.str() << std::endl;

    combined << std::endl << "Compression" << std::endl;
    combined << "Case\tSize\tRatio" << std::endl;

    auto ratioLine = [&](char const* name, Metadata const& metadata)
    {
        combined << name << "\t" << metadata.CompressedSize << "\t"
                 << static_cast<double>(metadata.CompressedSize) / static_cast<double>(metadata.UncompressedSize)
                 << std::endl;
    };

    ratioLine("Uncompressed", uncompressedMetadata);
    if (runZlib)
    {
        ratioLine("ZLib", zlibMetadata);
    }
    if (runGdeflate)
    {
        ratioLine("GDEFLATE", gdeflateMetadata);
    }
    if (runZstd)
    {
        ratioLine("ZSTD", zstdMetadata);
    }
    if (runGacl)
    {
        ratioLine("GACL", gaclMetadata);
    }

    combined << std::endl;

    std::wcout << combined.str();

    try
    {
        SetClipboardText(combined.str());
        std::wcout << "\nThese results have been copied to the clipboard, ready to paste into Excel." << std::endl;
        return 0;
    }
    catch (...)
    {
        std::wcout << "\nFailed to copy results to clipboard. Sorry." << std::endl;
    }

    return 0;
}

void SetClipboardText(std::wstring const& str)
{
    using namespace winrt::Windows::ApplicationModel::DataTransfer;

    DataPackage dataPackage;
    dataPackage.SetText(str);

    Clipboard::SetContent(dataPackage);
    Clipboard::Flush();
}
