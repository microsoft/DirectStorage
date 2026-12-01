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
#include "UncompressedCodec.h"
#include "ZlibCodec.h"

#include <DirectXTex.h>

#if USE_GACL
#include <gacl/gacl.h>
#endif

#include <dstorage.h>
#include <winrt/base.h>

#include <algorithm>
#include <atomic>
#include <exception>
#include <filesystem>
#include <iostream>
#include <memory>
#include <mutex>
#include <thread>

using winrt::check_hresult;
using winrt::com_ptr;

// Serializes console logging from the per-file worker threads so that the
// progress messages from concurrently compressed files do not interleave.
static std::mutex g_compressLogMutex;

static size_t GetGaclBlockSize(DXGI_FORMAT format)
{
    switch (format)
    {
    case DXGI_FORMAT_BC1_TYPELESS:
    case DXGI_FORMAT_BC1_UNORM:
    case DXGI_FORMAT_BC1_UNORM_SRGB:
    case DXGI_FORMAT_BC4_TYPELESS:
    case DXGI_FORMAT_BC4_UNORM:
    case DXGI_FORMAT_BC4_SNORM:
        return 8;

    case DXGI_FORMAT_BC3_TYPELESS:
    case DXGI_FORMAT_BC3_UNORM:
    case DXGI_FORMAT_BC3_UNORM_SRGB:
    case DXGI_FORMAT_BC5_TYPELESS:
    case DXGI_FORMAT_BC5_UNORM:
    case DXGI_FORMAT_BC5_SNORM:
    case DXGI_FORMAT_BC7_TYPELESS:
    case DXGI_FORMAT_BC7_UNORM:
    case DXGI_FORMAT_BC7_UNORM_SRGB:
        return 16;

    default:
        return 0;
    }
}

com_ptr<IDStorageCompressionCodec> GetCodec(DSTORAGE_COMPRESSION_FORMAT format)
{
    com_ptr<IDStorageCompressionCodec> codec;
    switch (format)
    {
    case DSTORAGE_COMPRESSION_FORMAT_NONE:
        codec = winrt::make<UncompressedCodec>();
        break;
    case DSTORAGE_COMPRESSION_FORMAT_GDEFLATE:
        check_hresult(DStorageCreateCompressionCodec(format, 0, IID_PPV_ARGS(codec.put())));
        break;

    case DSTORAGE_COMPRESSION_FORMAT_ZSTD:
        check_hresult(DStorageCreateCompressionCodec(format, 0, IID_PPV_ARGS(codec.put())));
        break;

#if USE_ZLIB
    case DSTORAGE_CUSTOM_COMPRESSION_0:
        codec = winrt::make<ZLibCodec>();
        break;
#endif

    default:
        std::terminate();
    }

    return codec;
}

#if USE_GACL
static bool TryGaclShuffleCompress(
    const uint8_t* srcData,
    size_t srcSize,
    DXGI_FORMAT gaclFormat,
    std::vector<uint8_t>& chunkBuffer,
    size_t& compressedSize,
    uint32_t& transformType)
{
    if (gaclFormat == DXGI_FORMAT_UNKNOWN)
    {
        return false;
    }

    chunkBuffer.resize(srcSize);

    SHUFFLE_COMPRESS_PARAMETERS parameters{};
    parameters.SizeInBytes = srcSize;
    parameters.Format = gaclFormat;
    parameters.TextureData = srcData;
    parameters.CompressSettings.Default.ZstdCompressionLevel = 19;
    parameters.CompressSettings.Default.TargetBlockSize = 0;

    GACL_SHUFFLE_TRANSFORM transform = GACL_SHUFFLE_TRANSFORM_GROUP_DS_1_4_GA;
    HRESULT hr = GACL_ShuffleCompress_BCn(
        chunkBuffer.data(),
        &transform,
        &compressedSize,
        parameters);

    if (hr == S_FALSE)
    {
        return false;
    }

    check_hresult(hr);
    transformType = transform == GACL_SHUFFLE_TRANSFORM_ZSTD_ONLY
        ? DSTORAGE_GACL_SHUFFLE_TRANSFORM_NONE
        : static_cast<uint32_t>(transform);
    return true;
}
#endif

Metadata Compress(
    DSTORAGE_COMPRESSION_FORMAT format,
    const wchar_t* originalFilename,
    std::vector<uint8_t>& compressedData,
    uint32_t chunkSizeBytes,
    bool useGaclShuffle)
{
    HANDLE inputFile = CreateFile(
        originalFilename,
        GENERIC_READ,
        FILE_SHARE_READ,
        nullptr,
        OPEN_EXISTING,
        FILE_ATTRIBUTE_NORMAL,
        nullptr);
    winrt::check_bool(inputFile != INVALID_HANDLE_VALUE);
    ScopedHandle inHandle(inputFile);

    DWORD fileSize = GetFileSize(inHandle.get(), nullptr);

    ScopedHandle inMapping(CreateFileMapping(inHandle.get(), nullptr, PAGE_READONLY, 0, 0, nullptr));
    winrt::check_bool(inMapping.get());

    std::unique_ptr<void, decltype(&UnmapViewOfFile)> mappedView(
        MapViewOfFile(inMapping.get(), FILE_MAP_READ, 0, 0, fileSize),
        &UnmapViewOfFile);
    winrt::check_bool(mappedView.get());

    auto srcData = static_cast<uint8_t*>(mappedView.get());
    size_t size = fileSize;
    DXGI_FORMAT gaclFormat = DXGI_FORMAT_UNKNOWN;
    DirectX::ScratchImage texture;

    if (size >= 4 &&
        srcData[0] == 'D' &&
        srcData[1] == 'D' &&
        srcData[2] == 'S' &&
        srcData[3] == ' ')
    {
        DirectX::TexMetadata textureMetadata{};
        HRESULT hr = DirectX::LoadFromDDSFile(
            originalFilename,
            DirectX::DDS_FLAGS_NONE,
            &textureMetadata,
            texture);

        if (FAILED(hr))
        {
            std::wcerr << L"Failed to parse DDS file '" << originalFilename << L"'. HRESULT=0x" << std::hex << hr
                       << std::dec << std::endl;
            check_hresult(hr);
        }

        size_t blockSize = GetGaclBlockSize(textureMetadata.format);
        if (blockSize != 0)
        {
            srcData = texture.GetPixels();
            size = texture.GetPixelsSize();
            gaclFormat = textureMetadata.format;

            winrt::check_bool(srcData != nullptr);
            winrt::check_bool(size != 0);
            winrt::check_bool(size % blockSize == 0);
            winrt::check_bool(chunkSizeBytes % blockSize == 0);
        }
    }

    size_t numChunks = (size + chunkSizeBytes - 1) / chunkSizeBytes;

    if (useGaclShuffle)
    {
#if USE_GACL
        winrt::check_bool(format == DSTORAGE_COMPRESSION_FORMAT_ZSTD);
#else
        winrt::throw_hresult(HRESULT_FROM_WIN32(ERROR_NOT_SUPPORTED));
#endif
    }

    com_ptr<IDStorageCompressionCodec> codec = GetCodec(format);

    Metadata metadata;
    metadata.CompressedSize = 0;
    metadata.UncompressedSize = 0;
    metadata.LargestCompressedChunkSize = 0;

    uint32_t offset = 0;
    std::vector<uint8_t> chunkBuffer;

    for (size_t i = 0; i < numChunks; ++i)
    {
        size_t thisChunkOffset = i * chunkSizeBytes;
        size_t thisChunkSize = std::min<size_t>(size - thisChunkOffset, chunkSizeBytes);
        size_t compressedSize = 0;
        uint32_t transformType = DSTORAGE_GACL_SHUFFLE_TRANSFORM_NONE;

        bool compressedWithGacl = false;
#if USE_GACL
        if (useGaclShuffle)
        {
            compressedWithGacl = TryGaclShuffleCompress(
                srcData + thisChunkOffset,
                thisChunkSize,
                gaclFormat,
                chunkBuffer,
                compressedSize,
                transformType);
        }
#endif

        if (!compressedWithGacl)
        {
            chunkBuffer.resize(codec->CompressBufferBound(thisChunkSize));

            check_hresult(codec->CompressBuffer(
                srcData + thisChunkOffset,
                thisChunkSize,
                DSTORAGE_COMPRESSION_BEST_RATIO,
                chunkBuffer.data(),
                chunkBuffer.size(),
                &compressedSize));
        }

        // Append this chunk's compressed bytes directly to the file's buffer.
        compressedData.insert(compressedData.end(), chunkBuffer.data(), chunkBuffer.data() + compressedSize);

        ChunkMetadata chunkMetadata{};
        chunkMetadata.Offset = offset;
        chunkMetadata.CompressedSize = static_cast<uint32_t>(compressedSize);
        chunkMetadata.UncompressedSize = static_cast<uint32_t>(thisChunkSize);
        chunkMetadata.TransformType = transformType;
        metadata.Chunks.push_back(chunkMetadata);

        metadata.CompressedSize += chunkMetadata.CompressedSize;
        metadata.UncompressedSize += chunkMetadata.UncompressedSize;
        metadata.LargestCompressedChunkSize =
            std::max(metadata.LargestCompressedChunkSize, chunkMetadata.CompressedSize);

        offset += chunkMetadata.CompressedSize;
    }

    // This function is called from multiple threads, so we need to protect the log output.
    {
        std::lock_guard<std::mutex> lock(g_compressLogMutex);
        std::wcout << L"Compressed " << originalFilename << L": " << numChunks << L" x " << chunkSizeBytes / 1024
                   << L" KiB chunks, " << size << L" --> " << metadata.CompressedSize << L" bytes ("
                   << (size ? metadata.CompressedSize * 100.0 / size : 0.0) << L"%)" << std::endl;
    }

    return metadata;
}

// Archive Format
// ==============
// Archive file (.gdeflate / .zstd / .uncompressed / .zlib / .gacl / etc.):
//
//   +------------------------+-----------+-------+-------------+
//   |  Chunk 0 (compressed)  |  Chunk 1  |  ...  |  Chunk N-1  |
//   +------------------------+-----------+-------+-------------+
//
//   All input files are concatenated and split into fixed-size chunks
//   (default 256 KiB uncompressed). Each chunk is independently
//   compressed, so DirectStorage can decompress them in parallel.
//   Chunks are tightly packed with no padding or headers.
//
// Caching: If a valid metadata file already exists on disk for the
// requested chunk size, the archive is reused without recompressing.
//
Metadata CompressToArchive(
    DSTORAGE_COMPRESSION_FORMAT format,
    std::vector<std::filesystem::path>& files,
    const wchar_t* archiveFilename,
    uint32_t chunkSizeBytes,
    bool bValidate,
    bool useGaclShuffle)
{
    Metadata archiveMetadata = {};

    if (TryLoadMetadata(archiveFilename, chunkSizeBytes, archiveMetadata))
    {
        std::wcout << L"Using cached archive: " << archiveFilename << std::endl;
        return archiveMetadata;
    }
    else
    {
        std::wcout << L"No valid cached metadata found for " << archiveFilename << L", generating archive..." << std::endl;
    }

    HANDLE outputFile = CreateFile(
        archiveFilename,
        GENERIC_WRITE,
        FILE_SHARE_WRITE,
        nullptr,
        CREATE_ALWAYS,
        FILE_ATTRIBUTE_NORMAL,
        nullptr);
    winrt::check_bool(outputFile != INVALID_HANDLE_VALUE);
    ScopedHandle outHandle(outputFile);

    std::vector<Metadata> archiveFileMetadata(files.size());
    std::vector<std::vector<uint8_t>> perFileData(files.size());

    // Parallelize the fanout across CPU cores to process all the files
    // Each worker thread compresses a whole file. After all files are compressed,
    // the results are written in order.
    {
        std::atomic<size_t> nextFile = 0;
        std::atomic<bool> stop = false;

        unsigned int numThreads = std::thread::hardware_concurrency();
        if (numThreads == 0) numThreads = 1;

        numThreads = std::min<unsigned int>(numThreads, static_cast<unsigned int>(files.size()));

        std::vector<std::thread> threads;
        threads.reserve(numThreads);
        std::vector<std::exception_ptr> workerExceptions(numThreads);

        try
        {
            for (unsigned int t = 0; t < numThreads; ++t)
            {
                threads.emplace_back(
                    [&, t]()
                    {
                        try
                        {
                            while (!stop)
                            {
                                size_t fileIndex = nextFile.fetch_add(1);
                                if (fileIndex >= files.size())
                                    return;

                                archiveFileMetadata[fileIndex] = Compress(
                                    format,
                                    files[fileIndex].c_str(),
                                    perFileData[fileIndex],
                                    chunkSizeBytes,
                                    useGaclShuffle);
                            }
                        }
                        catch (...)
                        {
                            workerExceptions[t] = std::current_exception();
                            stop = true;
                        }
                    });
            }
        }
        catch (...)
        {
            stop = true;
            for (auto& thread : threads)
            {
                thread.join();
            }
            throw;
        }

        for (auto& thread : threads)
        {
            thread.join();
        }

        for (auto& exception : workerExceptions)
        {
            if (exception)
            {
                std::rethrow_exception(exception);
            }
        }
    }

    // Write in file order without allocating a second archive-sized buffer.
    for (auto& data : perFileData)
    {
        size_t written = 0;
        while (written < data.size())
        {
            DWORD toWrite = static_cast<DWORD>(std::min<size_t>(data.size() - written, MAXDWORD));
            DWORD bytesWritten = 0;
            winrt::check_bool(WriteFile(outHandle.get(), data.data() + written, toWrite, &bytesWritten, nullptr));
            if (bytesWritten == 0)
            {
                winrt::throw_hresult(HRESULT_FROM_WIN32(ERROR_WRITE_FAULT));
            }
            written += bytesWritten;
        }
        std::vector<uint8_t>().swap(data);
    }

    // Construct archive metadata and adjust chunk offsets
    uint32_t chunkOffset = 0;
    bool adjustOffsets = false;
    for (auto& fileMetadata : archiveFileMetadata)
    {
        int offset = 0;
        if (adjustOffsets)
        {
            // Grab the last chunk offset in the archive
            // and use it as the base offset for the next file's chunks.
            chunkOffset = archiveMetadata.Chunks.back().Offset + archiveMetadata.Chunks.back().CompressedSize;
        }

        for (auto& chunk : fileMetadata.Chunks)
        {
            ChunkMetadata chunkInArchive = chunk;
            chunkInArchive.Offset += chunkOffset;
            archiveMetadata.Chunks.push_back(chunkInArchive);
        }
        archiveMetadata.CompressedSize += fileMetadata.CompressedSize;
        archiveMetadata.UncompressedSize += fileMetadata.UncompressedSize;
        archiveMetadata.LargestCompressedChunkSize =
            std::max(archiveMetadata.LargestCompressedChunkSize, fileMetadata.LargestCompressedChunkSize);

        adjustOffsets = true;
    }

    outHandle.reset();

    // Capture the archive file's last-write time before saving the metadata
    WIN32_FILE_ATTRIBUTE_DATA archiveAttribs = {};
    winrt::check_bool(GetFileAttributesEx(archiveFilename, GetFileExInfoStandard, &archiveAttribs));
    archiveMetadata.ArchiveLastWriteTime = archiveAttribs.ftLastWriteTime;

    SaveMetadata(archiveFilename, chunkSizeBytes, archiveMetadata);

    if (bValidate)
    {
        Metadata loadedMetadata = {};
        if (!TryLoadMetadata(archiveFilename, chunkSizeBytes, loadedMetadata))
        {
            std::wcerr << L"Validation failed: could not reload saved metadata from disk." << std::endl;
            std::terminate();
        }

        if (archiveMetadata != loadedMetadata)
        {
            std::wcerr << L"Validation failed: saved metadata does not match the reloaded metadata." << std::endl;
            std::terminate();
        }

        std::wcout << L"Validation passed: saved metadata matches the reloaded metadata." << std::endl;
    }

    return archiveMetadata;
}
