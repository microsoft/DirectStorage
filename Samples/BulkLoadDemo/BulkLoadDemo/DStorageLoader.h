//
// Copyright (c) Microsoft. All rights reserved.
// This code is licensed under the MIT License (MIT).
// THIS CODE IS PROVIDED *AS IS* WITHOUT WARRANTY OF
// ANY KIND, EITHER EXPRESS OR IMPLIED, INCLUDING ANY
// IMPLIED WARRANTIES OF FITNESS FOR A PARTICULAR
// PURPOSE, MERCHANTABILITY, OR NON-INFRINGEMENT.
//

#pragma once

#include <dstorage.h>
#include <wrl/client.h>

void InitializeDStorage(bool disableGpuDecompression, DSTORAGE_COMPRESSION_FORMAT compressionFormat);
void ShutdownDStorage();

//
// Waits until both queues have completed everything enqueued so far.
//
void WaitForDStorageQueues();

extern Microsoft::WRL::ComPtr<IDStorageFactory1> g_dsFactory;
extern Microsoft::WRL::ComPtr<IDStorageQueue4> g_dsSystemMemoryQueue;
extern Microsoft::WRL::ComPtr<IDStorageQueue4> g_dsGpuQueue;

//
// Every request the demo makes goes through EnqueueRequest, so the overlay can
// show how many requests a load needed, and the largest uncompressed size of
// any GPU queue request enqueued since the demo started. Only GPU queue
// requests are held to an archive's request size, because requests into
// system memory are decompressed on the CPU.
//
void EnqueueRequest(IDStorageQueue* queue, DSTORAGE_REQUEST const& request);
void ResetRequestCount();
uint32_t GetRequestCount();
uint32_t GetLargestRequestSize();

//
// Returns how many requests failed on either queue since the last call, and
// an error code: the system memory queue's first failure if it had one,
// otherwise the GPU queue's.
//
uint32_t RetrieveFailedRequestCount(HRESULT* firstFailure);

//
// How the runtime decompresses the run's GDeflate or Zstd requests on the GPU
// queue: "GPU" (the driver's optimized support), "GPU fallback shader" or "CPU".
//
char const* GetDecompressionPath();

//
// ZLib is supported via custom compression.  The CUSTOM_COMPRESSION_FORMAT_ZLIB
// constant provides a more meaningful name that DSTORAGE_CUSTOM_COMPRESSION_0.
//

constexpr DSTORAGE_COMPRESSION_FORMAT CUSTOM_COMPRESSION_FORMAT_ZLIB = DSTORAGE_CUSTOM_COMPRESSION_0;

