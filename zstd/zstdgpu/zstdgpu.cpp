/**
 * Copyright (c) Microsoft. All rights reserved.
 * This code is licensed under the MIT License (MIT).
 * THIS CODE IS PROVIDED *AS IS* WITHOUT WARRANTY OF
 * ANY KIND, EITHER EXPRESS OR IMPLIED, INCLUDING ANY
 * IMPLIED WARRANTIES OF FITNESS FOR A PARTICULAR
 * PURPOSE, MERCHANTABILITY, OR NON-INFRINGEMENT.
 *
 * Advanced Technology Group (ATG)
 * Author(s):   Pavel Martishevsky (pamartis@microsoft.com)
 *
 * SPDX-FileCopyrightText: Copyright (c) 2026 NVIDIA CORPORATION & AFFILIATES. All rights reserved.
 */

#ifndef ZSTDGPU_ENABLE_TIMESTAMPS
#define ZSTDGPU_ENABLE_TIMESTAMPS 1
#endif

// 1 puts a barrier between [Decompress Sequences] and [Decompress Literals] in timestamped builds, so each of
// the two passes is timed alone. 0 (default) lets the two independent passes run concurrently, which shortens
// the batch; the [Decompress Literals] scope then times only what runs after the sequences finish.
#ifndef ZSTDGPU_PROFILE_SERIALIZE_PASSES
#define ZSTDGPU_PROFILE_SERIALIZE_PASSES 0
#endif

#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "zstdgpu.h"
#include "zstdgpu_shaders.h"

#if defined(_GAMING_XBOX_SCARLETT)
#   include <d3d12_xs.h>
#elif defined(_GAMING_XBOX_XBOXONE)
#   include <d3d12_x.h>
#else
#   include <d3d12.h>
#   include <dxgi1_6.h>
#   include <dxgidebug.h>
#endif

#include "zstdgpu_assert.h"

#define D3D12AID_CHECK(call)                            \
    do                                                  \
    {                                                   \
        HRESULT hr = call;                              \
        ZSTDGPU_ASSERT_MSG(S_OK == hr, "S_OK != 0x%08lx " #call "\n", hr); \
    }                                                   \
    while(0)

#define D3D12AID_ASSERT(cond) ZSTDGPU_ASSERT(cond)

#define D3D12AID_EXCLUDE_CMD_QUEUE 1
#define D3D12AID_API_STATIC 1
#include "d3d12aid.h"
#include <pix3.h>

#include "zstdgpu_resources.h"

ZSTDGPU_WARN_PUSH_MSVC()
ZSTDGPU_WARN_STOP_MSVC(4505) /**< warning C4505: 'function name': unreferenced function with internal linkage has been removed */
#include "srt_headers/zstdgpu_srt_bind.h"
ZSTDGPU_WARN_POP_MSVC()

#include "ZstdGpuComputeDestBlockOffsets.h"
#include "ZstdGpuWriteFrameResume.h"
#include "ZstdGpuComputePrefixSum.h"
#include "ZstdGpuDecodeHuffmanWeights.h"
#include "ZstdGpuDecompressHuffmanWeights.h"
#include "ZstdGpuDecompressSequences_MultiStream_4.h"
#include "ZstdGpuDecompressSequences_MultiStream_8.h"
#include "ZstdGpuDecompressSequences_MultiStream_8_LdsOutCache_128.h"
#include "ZstdGpuDecompressSequences_MultiStream_8_LdsOutCache_64.h"
#include "ZstdGpuDecompressSequences_MultiStream_4_LdsOutCache_64.h"
#include "ZstdGpuDecompressSequences_MultiStream_4_LdsOutCache_32.h"
#include "ZstdGpuDecompressSequences_MultiStream_4_LdsOutCache_32_FseElems.h"
#include "ZstdGpuDecompressSequences_MultiStream_2_LdsOutCache_32.h"
#include "ZstdGpuDecompressSequences_SingleStream_LdsFseCache128.h"
#include "ZstdGpuDecompressSequences_SingleStream_LdsFseCache64.h"
#include "ZstdGpuDecompressSequences_SingleStream_LdsFseCache32.h"
#include "ZstdGpuDecompressSequences_SingleStream_ScalarFseLoad128.h"
#include "ZstdGpuDecompressSequences_SingleStream_ScalarFseLoad64.h"
#include "ZstdGpuDecompressSequences_SingleStream_ScalarFseLoad32.h"
#include "ZstdGpuExecuteSequences128.h"
#include "ZstdGpuExecuteSequences64.h"
#include "ZstdGpuExecuteSequences32.h"
#include "ZstdGpuFinaliseSequenceOffsets.h"
#include "ZstdGpuInitFseTable.h"
#include "ZstdGpuInitHuffmanTableAndDecompressLiterals.h"
#include "ZstdGpuInitResources.h"
#include "ZstdGpuMemset.h"
#include "ZstdGpuMemsetMemcpy.h"
#include "ZstdGpuParseCompressedBlocks.h"
#include "ZstdGpuParseFrames.h"
#include "ZstdGpuPrefixSequenceOffsets.h"
#include "ZstdGpuPrefixSum.h"
#include "ZstdGpuPrefixSumInclusive.h"
#include "ZstdGpuPropagateFseIndex.h"
#include "ZstdGpuUpdateDispatchArgs.h"

static const int16_t kzstdgpuFseProbsDefault[] =
{
    // SEQ_LITERAL_LENGTH_DEFAULT_DIST
    4, 3, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 1, 1,  1,  2,  2,
    2, 2, 2, 2, 2, 2, 2, 3, 2, 1, 1, 1, 1, 1, -1, -1, -1, -1,

    // SEQ_OFFSET_DEFAULT_DIST
    1, 1, 1, 1, 1, 1, 2, 2, 2, 1,  1,  1,  1,  1, 1,
    1, 1, 1, 1, 1, 1, 1, 1, 1, -1, -1, -1, -1, -1,

    // SEQ_MATCH_LENGTH_DEFAULT_DIST
    1, 4, 3, 2, 2, 2, 2, 2, 2, 1, 1,  1,  1,  1,  1,  1,  1, 1,
    1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1,  1,  1,  1,  1,  1,  1, 1,
    1, 1, 1, 1, 1, 1, 1, 1, 1, 1, -1, -1, -1, -1, -1, -1, -1
};

struct zstdgpu_BlockInfo
{
    uint32_t litStreamCount;
    uint32_t seqStreamCount;
    uint32_t litByteCount;
    uint32_t seqElemCount;
};

/**
 *  This is copy and paste of `zstdgpu_ShaderEntry_ParseFrame` mostly due to a divergency of parameters
 */
static inline void zstdgpu_ParseFrame(zstdgpu_FrameInfo *outFrameInfo,
                                      zstdgpu_BlockInfo *outBlockInfo,
                                      zstdgpu_OffsetAndSize *outBlocksRAWRefs,
                                      zstdgpu_OffsetAndSize *outBlocksRLERefs,
                                      zstdgpu_OffsetAndSize *outBlocksCMPRefs,
                                      zstdgpu_Forward_BitBuffer & bits)
{
    ZSTDGPU_ASSERT(NULL != outFrameInfo);

    // "A content compressed by Zstandard is transformed into a Zstandard frame.
    // Multiple frames can be appended into a single file or stream. A frame is
    // totally independent, has a defined beginning and end, and a set of
    // parameters which tells the decoder how to decompress it."

    const uint32_t descriptor = zstdgpu_Forward_BitBuffer_Get(bits, 8);

    // check "Reserved_bit"
    // This bit is reserved for some future feature. Its value _must be zero_.
    // A decoder compliant with this specification version must ensure it is not set.
    // This bit may be used in a future revision, to signal a feature that must be interpreted to decode the frame correctly.
    if (0 != zstdgpu_BitFieldExtractU32(descriptor, 3, 1))
    {
        ZSTDGPU_BREAK();
    }

    const uint32_t singleSegmentFlag = zstdgpu_BitFieldExtractU32(descriptor, 5, 1);
    //
    if (0 == singleSegmentFlag)
    {
        const uint32_t windowDescriptor = zstdgpu_Forward_BitBuffer_Get(bits, 8);

        // "Provides guarantees on maximum back-reference distance that will be
        // used within compressed data. This information is important for
        // decoders to allocate enough memory.
        //
        // Bit numbers  7-3         2-0
        // Field name   Exponent    Mantissa"
        const uint32_t exponent = windowDescriptor >> 3;
        const uint32_t mantissa = windowDescriptor & 7;

        // Use the algorithm from the specification to compute window size
        // https://github.com/facebook/zstd/blob/dev/doc/zstd_compression_format.md#window_descriptor
        const uint64_t windowBase = 1ull << (10 + exponent);
        const uint64_t windowAdd = (windowBase / 8) * mantissa;
        outFrameInfo->windowSize = windowBase + windowAdd;
    }

    const uint32_t dictionaryIdFlag = zstdgpu_BitFieldExtractU32(descriptor, 0, 2);
    if (0 != dictionaryIdFlag)
    {
        // "This is a variable size field, which contains the ID of the
        // dictionary required to properly decode the frame. Note that this
        // field is optional. When it's not present, it's up to the caller to
        // make sure it uses the correct dictionary. Format is little-endian."
        const uint32_t byteCount[] = { 0u, 1u, 2u, 4u };
        const uint32_t bitCount = byteCount[dictionaryIdFlag] * 8u;

        outFrameInfo->dictionary = zstdgpu_Forward_BitBuffer_Get(bits, bitCount);
    }

    const uint32_t frameContentSizeFlag = zstdgpu_BitFieldExtractU32(descriptor, 6, 2);

    if (0 != singleSegmentFlag || 0 != frameContentSizeFlag)
    {
        // "This is the original (uncompressed) size. This information is
        // optional. The Field_Size is provided according to value of
        // Frame_Content_Size_flag. The Field_Size can be equal to 0 (not
        // present), 1, 2, 4 or 8 bytes. Format is little-endian."
        //
        // if frame_content_size_flag == 0 but single_segment_flag is set, we
        // still have a 1 byte field
        const uint32_t byteCount[] = { 1u, 2u, 4u, 8u };
        const uint32_t bitCount = byteCount[frameContentSizeFlag] * 8u;

        if (bitCount == 64)
        {
            outFrameInfo->uncompSize = zstdgpu_Forward_BitBuffer_Get(bits, 32);
            outFrameInfo->uncompSize |= (uint64_t)zstdgpu_Forward_BitBuffer_Get(bits, 32) << 32;
        }
        else
        {
            outFrameInfo->uncompSize = zstdgpu_Forward_BitBuffer_Get(bits, bitCount);
        }

        if (16u == bitCount)
        {
            // "When Field_Size is 2, the offset of 256 is added."
            outFrameInfo->uncompSize += 256;
        }
    }

    if (0 != singleSegmentFlag)
    {
        // "The Window_Descriptor byte is optional. It is absent when
        // Single_Segment_flag is set. In this case, the maximum back-reference
        // distance is the content size itself, which can be any value from 1 to
        // 2^64-1 bytes (16 EB)."
        outFrameInfo->windowSize = outFrameInfo->uncompSize;
    }

    //
    // "A frame encapsulates one or multiple blocks. Each block can be
    // compressed or not, and has a guaranteed maximum content size, which
    // depends on frame parameters. Unlike frames, each block depends on
    // previous blocks for proper decoding. However, each block can be
    // decompressed without waiting for its successor, allowing streaming
    // operations."
    uint32_t lastBlock = 0;
    do
    {
        // "Last_Block
        //
        // The lowest bit signals if this block is the last one. Frame ends
        // right after this block.
        //
        // Block_Type and Block_Size
        //
        // The next 2 bits represent the Block_Type, while the remaining 21 bits
        // represent the Block_Size. Format is little-endian."
        zstdgpu_Forward_BitBuffer_Refill(bits, 1 + 2 + 21);

        lastBlock = zstdgpu_Forward_BitBuffer_GetNoRefill(bits, 1);
        const uint32_t blockType = zstdgpu_Forward_BitBuffer_GetNoRefill(bits, 2);
        const uint32_t blockSize = zstdgpu_Forward_BitBuffer_GetNoRefill(bits, 21);
        const uint32_t blockBase = zstdgpu_Forward_BitBuffer_GetByteOffset(bits);

        if (/* Compressed block */ 2 == blockType)
        {
            if (outBlocksCMPRefs)
            {
                outBlocksCMPRefs[outFrameInfo->cmpBlockStart].offs = blockBase;
                outBlocksCMPRefs[outFrameInfo->cmpBlockStart].size = blockSize;
            }
            outFrameInfo->cmpBlockStart += 1;

            if (NULL == outBlockInfo)
            {
                zstdgpu_Forward_BitBuffer_Skip(bits, blockSize);
            }
            else
            {
                // Parse literal section header
                zstdgpu_Forward_BitBuffer_Refill(bits, 32);
                const uint32_t litBlockType  = zstdgpu_Forward_BitBuffer_GetNoRefill(bits, 2);
                const uint32_t litBlockSzFmt = zstdgpu_Forward_BitBuffer_GetNoRefill(bits, 2);

                uint32_t regeneratedSize = 0;
                uint32_t compressedSize  = 0;

                if (litBlockType <= 1)
                {
                    if (0 == zstdgpu_BitFieldExtractU32(litBlockSzFmt, 0, 1))
                    {
                        regeneratedSize = (zstdgpu_Forward_BitBuffer_Get(bits, 8 - 4) << 1) | zstdgpu_BitFieldExtractU32(litBlockSzFmt, 1, 1);
                    }
                    else if (litBlockSzFmt == 1)
                    {
                        regeneratedSize = zstdgpu_Forward_BitBuffer_Get(bits, 16 - 4);
                    }
                    else
                    {
                        regeneratedSize = zstdgpu_Forward_BitBuffer_Get(bits, 24 - 4);
                    }

                    compressedSize = (litBlockType == 0) ? regeneratedSize : 1;
                }
                else
                {
                    if (litBlockSzFmt <= 1)
                    {
                        zstdgpu_Forward_BitBuffer_Refill(bits, 10 + 10);
                        regeneratedSize = zstdgpu_Forward_BitBuffer_GetNoRefill(bits, 10);
                        compressedSize  = zstdgpu_Forward_BitBuffer_GetNoRefill(bits, 10);
                    }
                    else if (litBlockSzFmt == 2)
                    {
                        zstdgpu_Forward_BitBuffer_Refill(bits, 14 + 14);
                        regeneratedSize = zstdgpu_Forward_BitBuffer_GetNoRefill(bits, 14);
                        compressedSize  = zstdgpu_Forward_BitBuffer_GetNoRefill(bits, 14);
                    }
                    else
                    {
                        regeneratedSize = zstdgpu_Forward_BitBuffer_Get(bits, 18);
                        compressedSize  = zstdgpu_Forward_BitBuffer_Get(bits, 18);
                    }

                    outBlockInfo->litByteCount += regeneratedSize;
                    outBlockInfo->litStreamCount += 1;
                }

                // Skip past literal section data to reach sequence section header
                if (compressedSize > 0)
                {
                    zstdgpu_Forward_BitBuffer_Skip(bits, compressedSize);
                }

                // Parse sequence count
                const uint32_t seqByte0 = zstdgpu_Forward_BitBuffer_Get(bits, 8);
                uint32_t seqCount = 0;
                if (seqByte0 < 128)
                {
                    seqCount = seqByte0;
                }
                else if (seqByte0 < 255)
                {
                    seqCount = ((seqByte0 - 128) << 8) + zstdgpu_Forward_BitBuffer_Get(bits, 8);
                }
                else
                {
                    seqCount = zstdgpu_Forward_BitBuffer_Get(bits, 16) + 0x7F00;
                }

                outBlockInfo->seqElemCount += seqCount;
                outBlockInfo->seqStreamCount += seqCount > 0 ? 1 : 0;

                // Skip to the end of block
                const uint32_t blockCur = zstdgpu_Forward_BitBuffer_GetByteOffset(bits);
                const uint32_t blockEnd = blockBase + blockSize;
                if (blockEnd >= blockCur)
                {
                    zstdgpu_Forward_BitBuffer_Skip(bits, blockEnd - blockCur);
                }
                else
                {
                    ZSTDGPU_BREAK();
                }
            }
        }
        else if (/* RAW */ 0 == blockType)
        {
            if (outBlocksRAWRefs)
            {
                outBlocksRAWRefs[outFrameInfo->rawBlockStart].offs = blockBase;
                // `Raw_Block` - this is an uncompressed block. `Block_Content` contains `Block_Size` bytes.
                outBlocksRAWRefs[outFrameInfo->rawBlockStart].size = blockSize;
            }
            outFrameInfo->rawBlockStart += 1;
            outFrameInfo->rawBlockBytesStart += blockSize;

            zstdgpu_Forward_BitBuffer_Skip(bits, blockSize);
        }
        else if (/* RLE */ 1 == blockType)
        {
            if (outBlocksRLERefs)
            {
                outBlocksRLERefs[outFrameInfo->rleBlockStart].offs = zstdgpu_Forward_BitBuffer_Get(bits, 8);
                // `RLE_Block` - this is a single byte, repeated `Block_Size` times. `Block_Content` consists of a single byte.
                // On the decompression side, this byte must be repeated `Block_Size` times.
                outBlocksRLERefs[outFrameInfo->rleBlockStart].size = blockSize;
            }
            else
            {
                zstdgpu_Forward_BitBuffer_Skip(bits, 1);
            }
            outFrameInfo->rleBlockStart += 1;
            outFrameInfo->rleBlockBytesStart += blockSize;
        }
        else
        {
            ZSTDGPU_BREAK();
        }
    }
    while (0 == lastBlock);

    const uint32_t contentCheckSumFlag = zstdgpu_BitFieldExtractU32(descriptor, 2, 1);
    if (0 != contentCheckSumFlag)
    {
        zstdgpu_Forward_BitBuffer_Refill(bits, 32);
        zstdgpu_Forward_BitBuffer_Pop(bits, 32);
    }
}

void zstdgpu_CountFramesAndBlocks(zstdgpu_CountFramesAndBlocksInfo *outInfo, const void *memoryBlock, uint32_t memoryBlockSizeInBytes, uint32_t contentSizeInBytes)
{
    outInfo->rawBlockCount  = 0;
    outInfo->rleBlockCount  = 0;
    outInfo->cmpBlockCount  = 0;
    outInfo->frameCount     = 0;
    outInfo->frameByteCount = 0;

    uint32_t byteOfs = 0;

    zstdgpu_Forward_BitBuffer bits;
    zstdgpu_Forward_BitBuffer_Init(bits, (uint32_t *)memoryBlock, contentSizeInBytes, memoryBlockSizeInBytes);

    while (byteOfs < bits.datasz)
    {
        uint32_t magic = zstdgpu_Forward_BitBuffer_Get(bits, 32);

        /** skip over skipable frames */
        while (magic >= 0x184D2A50 && magic <= 0x184D2A5F)
        {
            const uint32_t frameSize = zstdgpu_Forward_BitBuffer_Get(bits, 32);
            zstdgpu_Forward_BitBuffer_Skip(bits, frameSize);
            byteOfs = zstdgpu_Forward_BitBuffer_GetByteOffset(bits);
            magic = zstdgpu_Forward_BitBuffer_Get(bits, 32);
        }

        if (magic == 0xFD2FB528U)
        {
            zstdgpu_FrameInfo frameInfo = {};
            zstdgpu_ParseFrame(&frameInfo, NULL, NULL, NULL, NULL, bits);

            byteOfs = zstdgpu_Forward_BitBuffer_GetByteOffset(bits);

            outInfo->rawBlockCount  += frameInfo.rawBlockStart;
            outInfo->rleBlockCount  += frameInfo.rleBlockStart;
            outInfo->cmpBlockCount  += frameInfo.cmpBlockStart;
            outInfo->frameCount     += 1u;
            outInfo->frameByteCount += frameInfo.uncompSize;
        }
        else
        {
            break;
        }
    }
}

void zstdgpu_CollectFrames(zstdgpu_OffsetAndSize *outFrames, zstdgpu_FrameInfo *outFrameInfos, uint32_t frameCount, const void *memoryBlock, uint32_t memoryBlockSizeInBytes, uint32_t contentSizeInBytes)
{
    uint32_t byteOfs = 0;

    zstdgpu_Forward_BitBuffer bits;
    zstdgpu_FrameInfo frameInfo = {};

    zstdgpu_Forward_BitBuffer_Init(bits, (uint32_t*)memoryBlock, contentSizeInBytes, memoryBlockSizeInBytes);

    for (uint32_t frameId = 0; frameId < frameCount; ++frameId)
    {
        uint32_t magic = zstdgpu_Forward_BitBuffer_Get(bits, 32);

        /** skip over skipable frames */
        while (magic >= 0x184D2A50 && magic <= 0x184D2A5F)
        {
            const uint32_t frameSize = zstdgpu_Forward_BitBuffer_Get(bits, 32);
            zstdgpu_Forward_BitBuffer_Skip(bits, frameSize);
            byteOfs = zstdgpu_Forward_BitBuffer_GetByteOffset(bits);
            magic = zstdgpu_Forward_BitBuffer_Get(bits, 32);
        }

        if (magic == 0xFD2FB528U)
        {
            outFrames[frameId].offs = byteOfs;

            // store prefix
            outFrameInfos[frameId].rawBlockStart      = frameInfo.rawBlockStart;
            outFrameInfos[frameId].rleBlockStart      = frameInfo.rleBlockStart;
            outFrameInfos[frameId].cmpBlockStart      = frameInfo.cmpBlockStart;
            outFrameInfos[frameId].rawBlockBytesStart = frameInfo.rawBlockBytesStart;
            outFrameInfos[frameId].rleBlockBytesStart = frameInfo.rleBlockBytesStart;

            frameInfo.windowSize         = 0;
            frameInfo.uncompSize         = 0;
            frameInfo.dictionary         = 0;
            frameInfo.rawBlockStart      = 0;
            frameInfo.rleBlockStart      = 0;
            frameInfo.cmpBlockStart      = 0;
            frameInfo.rawBlockBytesStart = 0;
            frameInfo.rleBlockBytesStart = 0;
            zstdgpu_ParseFrame(&frameInfo, NULL, NULL, NULL, NULL, bits);

            // store just retrieved data
            outFrameInfos[frameId].windowSize = frameInfo.windowSize;
            outFrameInfos[frameId].uncompSize = frameInfo.uncompSize;
            outFrameInfos[frameId].dictionary = frameInfo.dictionary;

            byteOfs = zstdgpu_Forward_BitBuffer_GetByteOffset(bits);
            outFrames[frameId].size = byteOfs - outFrames[frameId].offs;

            // accumulate previous prefix onto current frame's block counts
            frameInfo.rawBlockStart      += outFrameInfos[frameId].rawBlockStart;
            frameInfo.rleBlockStart      += outFrameInfos[frameId].rleBlockStart;
            frameInfo.cmpBlockStart      += outFrameInfos[frameId].cmpBlockStart;
            frameInfo.rawBlockBytesStart += outFrameInfos[frameId].rawBlockBytesStart;
            frameInfo.rleBlockBytesStart += outFrameInfos[frameId].rleBlockBytesStart;
        }
        else
        {
            break;
        }
    }
}

void zstdgpu_CollectBlocks(zstdgpu_OffsetAndSize *outBlocksRaw, zstdgpu_OffsetAndSize *outBlocksRLE, zstdgpu_OffsetAndSize *outBlocksCmp, const zstdgpu_OffsetAndSize *frames, const zstdgpu_FrameInfo *frameInfos, uint32_t frameIndex, uint32_t frameCount, const void *memoryBlock, uint32_t memoryBlockSizeInBytes, uint32_t contentSizeInBytes)
{
    uint32_t byteOfs = 0;

    zstdgpu_Forward_BitBuffer bits;
    zstdgpu_Forward_BitBuffer_InitWithSegment(bits, (uint32_t *)memoryBlock, frames[frameIndex], memoryBlockSizeInBytes);

    uint32_t magic = zstdgpu_Forward_BitBuffer_Get(bits, 32);

    /** skip over skipable frames */
    while (magic >= 0x184D2A50 && magic <= 0x184D2A5F)
    {
        const uint32_t frameSize = zstdgpu_Forward_BitBuffer_Get(bits, 32);
        zstdgpu_Forward_BitBuffer_Skip(bits, frameSize);
        magic = zstdgpu_Forward_BitBuffer_Get(bits, 32);
    }

    if (magic == 0xFD2FB528U)
    {
        zstdgpu_FrameInfo frameInfo = {};

        const uint32_t rawBlockStart = frameInfos[frameIndex].rawBlockStart;
        const uint32_t rleBlockStart = frameInfos[frameIndex].rleBlockStart;
        const uint32_t cmpBlockStart = frameInfos[frameIndex].cmpBlockStart;

        const uint32_t byteEnd = frameIndex < frameCount - 1u ? frames[frameIndex + 1u].offs : contentSizeInBytes;

        zstdgpu_ParseFrame(&frameInfo, NULL, &outBlocksRaw[rawBlockStart], &outBlocksRLE[rleBlockStart], &outBlocksCmp[cmpBlockStart], bits);
        byteOfs = zstdgpu_Forward_BitBuffer_GetByteOffset(bits);

        ZSTDGPU_ASSERT(byteOfs == byteEnd);
    }
}

void zstdgpu_CountCompressedLiteralsAndSequences(zstdgpu_CountLiteralAndSequenceInfo *outInfo, const zstdgpu_OffsetAndSize *frames, uint32_t frameCount, const void *memoryBlock, uint32_t memoryBlockSizeInBytes)
{
    outInfo->decodedLiteralsByteCount = 0;
    outInfo->sequenceCount              = 0;

    uint32_t byteOfs = 0;

    for (uint32_t frameIdx = 0; frameIdx < frameCount; ++frameIdx)
    {
        zstdgpu_Forward_BitBuffer bits;
        zstdgpu_Forward_BitBuffer_InitWithSegment(bits, (uint32_t *)memoryBlock, frames[frameIdx], memoryBlockSizeInBytes);

        uint32_t magic = zstdgpu_Forward_BitBuffer_Get(bits, 32);

        /** skip over skipable frames */
        while (magic >= 0x184D2A50 && magic <= 0x184D2A5F)
        {
            const uint32_t frameSize = zstdgpu_Forward_BitBuffer_Get(bits, 32);
            zstdgpu_Forward_BitBuffer_Skip(bits, frameSize);
            magic = zstdgpu_Forward_BitBuffer_Get(bits, 32);
        }

        if (magic == 0xFD2FB528U)
        {
            zstdgpu_FrameInfo frameInfo = {};
            zstdgpu_BlockInfo blockInfo = {};

            zstdgpu_ParseFrame(&frameInfo, &blockInfo, NULL, NULL, NULL, bits);
            byteOfs = zstdgpu_Forward_BitBuffer_GetByteOffset(bits);

            ZSTDGPU_ASSERT(byteOfs == frames[frameIdx].offs + frames[frameIdx].size);

            outInfo->decodedLiteralsByteCount    += blockInfo.litByteCount;
            outInfo->sequenceCount               += blockInfo.seqElemCount;
        }
    }
}

static uint32_t zstdgpu_Count_SRTs_Stage(uint32_t stageIndex)
{
    ZSTDGPU_ASSERT(stageIndex < _countof(zstdgpu_kSrtStageDescCount));
    return zstdgpu_kSrtStageDescCount[stageIndex];
}

#define ZSTDGPU_KERNEL_LIST()                                                                                                           \
    ZSTDGPU_KERNEL(ComputeDestBlockOffsets                          ,   L"Compute Destination Block Offsets")                                   \
    ZSTDGPU_KERNEL(ComputePrefixSum                                 ,   L"Compute Prefix of Literal and TG Count for Literal Decompression")    \
    ZSTDGPU_KERNEL(DecodeHuffmanWeights                             ,   L"Decode (from nibbles) Uncompressed Huffman Weights")                  \
    ZSTDGPU_KERNEL(DecompressHuffmanWeights                         ,   L"Decompress FSE-compressed Huffman Weights")                           \
    ZSTDGPU_KERNEL(DecompressSequences_SingleStream_LdsFseCache128  ,   L"Decompress Sequences (Single-Stream, LDS FSE Cache, TG Size=128)")    \
    ZSTDGPU_KERNEL(DecompressSequences_SingleStream_LdsFseCache64   ,   L"Decompress Sequences (Single-Stream, LDS FSE Cache, TG Size= 64)")    \
    ZSTDGPU_KERNEL(DecompressSequences_SingleStream_LdsFseCache32   ,   L"Decompress Sequences (Single-Stream, LDS FSE Cache, TG Size= 32)")    \
    ZSTDGPU_KERNEL(DecompressSequences_SingleStream_ScalarFseLoad128,   L"Decompress Sequences (Single-Stream, Scalar FSE Load, TG Size=128)")  \
    ZSTDGPU_KERNEL(DecompressSequences_SingleStream_ScalarFseLoad64 ,   L"Decompress Sequences (Single-Stream, Scalar FSE Load, TG Size= 64)")  \
    ZSTDGPU_KERNEL(DecompressSequences_SingleStream_ScalarFseLoad32 ,   L"Decompress Sequences (Single-Stream, Scalar FSE Load, TG Size= 32)")  \
    ZSTDGPU_KERNEL(DecompressSequences_MultiStream_4                ,   L"Decompress Sequences (Multi-Stream, Streams= 4)")                     \
    ZSTDGPU_KERNEL(DecompressSequences_MultiStream_8                ,   L"Decompress Sequences (Multi-Stream, Streams= 8)")                     \
    ZSTDGPU_KERNEL(DecompressSequences_MultiStream_8_LdsOutCache_128,   L"Decompress Sequences (Multi-Stream, Threads Per Stream=8, LDS Out Cache=128 Sequences)")    \
    ZSTDGPU_KERNEL(DecompressSequences_MultiStream_8_LdsOutCache_64 ,   L"Decompress Sequences (Multi-Stream, Threads Per Stream=8, LDS Out Cache= 64 Sequences)")    \
    ZSTDGPU_KERNEL(DecompressSequences_MultiStream_4_LdsOutCache_64 ,   L"Decompress Sequences (Multi-Stream, Threads Per Stream=4, LDS Out Cache= 64 Sequences)")    \
    ZSTDGPU_KERNEL(DecompressSequences_MultiStream_4_LdsOutCache_32 ,   L"Decompress Sequences (Multi-Stream, Threads Per Stream=4, LDS Out Cache= 32 Sequences)")    \
    ZSTDGPU_KERNEL(DecompressSequences_MultiStream_4_LdsOutCache_32_FseElems, L"Decompress Sequences (Multi-Stream, Threads Per Stream=4, LDS Out Cache= 32 Sequences, Persisted FSE Tables)") \
    ZSTDGPU_KERNEL(DecompressSequences_MultiStream_2_LdsOutCache_32 ,   L"Decompress Sequences (Multi-Stream, Threads Per Stream=2, LDS Out Cache= 32 Sequences)")    \
    ZSTDGPU_KERNEL(ExecuteSequences128                              ,   L"Execute Sequences 128")                                               \
    ZSTDGPU_KERNEL(ExecuteSequences64                               ,   L"Execute Sequences 64")                                                \
    ZSTDGPU_KERNEL(ExecuteSequences32                               ,   L"Execute Sequences 32")                                                \
    ZSTDGPU_KERNEL(FinaliseSequenceOffsets                          ,   L"Finalise Sequence Offsets")                                           \
    ZSTDGPU_KERNEL(InitFseTable                                     ,   L"Init Fse Table")                                                      \
    ZSTDGPU_KERNEL(InitHuffmanTableAndDecompressLiterals            ,   L"Init Huffman Table and Decompress Literals")                          \
    ZSTDGPU_KERNEL(InitResources                                    ,   L"Init Resources")                                                      \
    ZSTDGPU_KERNEL(Memset                                           ,   L"Memset")                                                              \
    ZSTDGPU_KERNEL(MemsetMemcpy                                     ,   L"Memset-Memcpy")                                                       \
    ZSTDGPU_KERNEL(ParseCompressedBlocks                            ,   L"Parse Compressed Blocks")                                             \
    ZSTDGPU_KERNEL(ParseFrames                                      ,   L"Parse Frames")                                                        \
    ZSTDGPU_KERNEL(PrefixSequenceOffsets                            ,   L"Prefix Sequence Offsets")                                             \
    ZSTDGPU_KERNEL(PrefixSum                                        ,   L"Prefix Sum")                                                          \
    ZSTDGPU_KERNEL(PrefixSumInclusive                               ,   L"Prefix Sum (Inclusive)")                                              \
    ZSTDGPU_KERNEL(PropagateFseIndex                                ,   L"Propagate FSE Index")                                                 \
    ZSTDGPU_KERNEL(UpdateDispatchArgs                               ,   L"Update Dispatch Args")                                                \
    ZSTDGPU_KERNEL(WriteFrameResume                                 ,   L"Write Per-Frame Resume State")

typedef enum zstdgpu_CompiledShaderId
{
#define ZSTDGPU_KERNEL(name, desc) kzstdgpu_CompiledShaderId_##name,
    ZSTDGPU_KERNEL_LIST()
#undef ZSTDGPU_KERNEL
    kzstdgpu_CompiledShaderId_Count,
    kzstdgpu_CompiledShaderId_MaxInt = 0x7fffffff
} zstdgpu_CompiledShaderId;

typedef struct zstdgpu_CompiledShader
{
    const void    *code;
    const uint32_t size;
    const wchar_t *desc;
} zstdgpu_CompiledShader;

static const zstdgpu_CompiledShader kzstdgpu_CompiledShaders [] =
{
#define ZSTDGPU_KERNEL(name, desc) { g_ZstdGpu##name, sizeof(g_ZstdGpu##name), desc },
    ZSTDGPU_KERNEL_LIST()
#undef ZSTDGPU_KERNEL
};

#define ZSTDGPU_DISPATCH32_CMD_SIG_LIST()                       \
    ZSTDGPU_DISPATCH32_CMD_SIG(ComputeDestBlockOffsets)           \
    ZSTDGPU_DISPATCH32_CMD_SIG(DecodeHuffmanWeights)              \
    ZSTDGPU_DISPATCH32_CMD_SIG(DecompressHuffmanWeights)          \
    ZSTDGPU_DISPATCH32_CMD_SIG(DecompressSequences)               \
    ZSTDGPU_DISPATCH32_CMD_SIG(FinaliseSequenceOffsets)           \
    ZSTDGPU_DISPATCH32_CMD_SIG(InitFseTable)                      \
    ZSTDGPU_DISPATCH32_CMD_SIG(InitHuffmanTableAndDecompressLiterals) \
    ZSTDGPU_DISPATCH32_CMD_SIG(Memset)                            \
    ZSTDGPU_DISPATCH32_CMD_SIG(MemsetMemcpy)                      \
    ZSTDGPU_DISPATCH32_CMD_SIG(PrefixSequenceOffsets)             \
    ZSTDGPU_DISPATCH32_CMD_SIG(PrefixSum)                         \
    ZSTDGPU_DISPATCH32_CMD_SIG(ComputePrefixSum)                  \
    ZSTDGPU_DISPATCH32_CMD_SIG(ParseCompressedBlocks)             \
    ZSTDGPU_DISPATCH32_CMD_SIG(PropagateFseIndex)

#define ZSTDGPU_RUNTIME_KERNEL_LIST_SHARED()        \
    ZSTDGPU_KERNEL(ComputeDestBlockOffsets)         \
    ZSTDGPU_KERNEL(ComputePrefixSum)                \
    ZSTDGPU_KERNEL(DecodeHuffmanWeights)            \
    ZSTDGPU_KERNEL(DecompressHuffmanWeights)        \
    ZSTDGPU_KERNEL(FinaliseSequenceOffsets)         \
    ZSTDGPU_KERNEL(InitFseTable)                    \
    ZSTDGPU_KERNEL(InitHuffmanTableAndDecompressLiterals) \
    ZSTDGPU_KERNEL(InitResources)                   \
    ZSTDGPU_KERNEL(Memset)                          \
    ZSTDGPU_KERNEL(MemsetMemcpy)                    \
    ZSTDGPU_KERNEL(ParseCompressedBlocks)           \
    ZSTDGPU_KERNEL(ParseFrames)                     \
    ZSTDGPU_KERNEL(PrefixSequenceOffsets)           \
    ZSTDGPU_KERNEL(PrefixSum)                       \
    ZSTDGPU_KERNEL(PropagateFseIndex)               \
    ZSTDGPU_KERNEL(UpdateDispatchArgs)               \
    ZSTDGPU_KERNEL(WriteFrameResume)

#define ZSTDGPU_RUNTIME_KERNEL_LIST_SPECIALISED()   \
    ZSTDGPU_KERNEL(DecompressSequences)             \
    ZSTDGPU_KERNEL(ExecuteSequences)

#define ZSTDGPU_RUNTIME_KERNEL_LIST()           \
    ZSTDGPU_RUNTIME_KERNEL_LIST_SHARED()        \
    ZSTDGPU_RUNTIME_KERNEL_LIST_SPECIALISED()

#define ZSTDGPU_KERNEL_SCOPE_LIST_STAGE_0() \
    ZSTDGPU_KERNEL_SCOPE_X(InitResources_CountBlocks            , L"Init Resources"             )   \
    ZSTDGPU_KERNEL_SCOPE_X(ParseFrames_CountBlocks              , L"Parse Frames"               )   \
    ZSTDGPU_KERNEL_SCOPE_X(PrefixSum                            , L"Prefix Sums"                )   \
    ZSTDGPU_KERNEL_SCOPE_X(UpdateDispatchArgs_Stage0            , L"UpdateDispatchArgs:: Stage0")

#define ZSTDGPU_KERNEL_SCOPE_LIST_STAGE_1() \
    ZSTDGPU_KERNEL_SCOPE_X(InitResources                        , L"Init Resources"             )   \
    ZSTDGPU_KERNEL_SCOPE_X(ParseFrames                          , L"Parse Frames"               )   \
    ZSTDGPU_KERNEL_SCOPE_X(ParseCompressedBlocks                , L"Parse Compressed Blocks"    )   \
    ZSTDGPU_KERNEL_SCOPE_X(PrefixBlockSizesRAW_RLE              , L"Prefix Block Sizes (RAW/RLE)")  \
    ZSTDGPU_KERNEL_SCOPE_X(PropagateFseIndex                    , L"Propagate FSE Index"        )   \
    ZSTDGPU_KERNEL_SCOPE_X(UpdateDispatchArgs_Stage1            , L"UpdateDispatchArgs:: Stage1")

#define ZSTDGPU_KERNEL_SCOPE_LIST_STAGE_2() \
    ZSTDGPU_KERNEL_SCOPE_X(UpdateDispatchArgs_DecompressLiterals, L"UpdateDispatchArgs:: Stage2")   \
    ZSTDGPU_KERNEL_SCOPE_X(ComputePrefixSum                     , L"Compute Prefix Sums"        )   \
    ZSTDGPU_KERNEL_SCOPE_X(InitFseTable                         , L"Init FSE Tables"            )   \
    ZSTDGPU_KERNEL_SCOPE_X(DecompressHuffmanWeights             , L"Decompress Huffman Weights" )   \
    ZSTDGPU_KERNEL_SCOPE_X(DecodeHuffmanWeights                 , L"Decode Huffman Weights"     )   \
    ZSTDGPU_KERNEL_SCOPE_X(DecompressLiterals                   , L"Decompress Literals"        )   \
    ZSTDGPU_KERNEL_SCOPE_X(DecompressSequences                  , L"Decompress Sequences"       )   \
    ZSTDGPU_KERNEL_SCOPE_X(PrefixSequenceOffsets                , L"Propagate Sequence Offsets" )   \
    ZSTDGPU_KERNEL_SCOPE_X(FinaliseSequenceOffsets              , L"Finalise Sequence Offsets"  )   \
    ZSTDGPU_KERNEL_SCOPE_X(ComputeDestBlockOffsets              , L"Compute Dest Block Offsets" )   \
    ZSTDGPU_KERNEL_SCOPE_X(ExecuteSequences                     , L"ExecuteSequences"           )   \
    ZSTDGPU_KERNEL_SCOPE_X(MemcpyRAW_MemsetRLE                  , L"Memcpy Raw/Memset RLE Blocks")  \
    ZSTDGPU_KERNEL_SCOPE_X(PrefixBlockSizes                     , L"Prefix Block Sizes"         )   \
    ZSTDGPU_KERNEL_SCOPE_X(WriteFrameResume                     , L"Write Frame Resume State"   )

#define ZSTDGPU_KERNEL_SCOPE_LIST()     \
    ZSTDGPU_KERNEL_SCOPE_LIST_STAGE_0() \
    ZSTDGPU_KERNEL_SCOPE_LIST_STAGE_1() \
    ZSTDGPU_KERNEL_SCOPE_LIST_STAGE_2()

enum zstdgpu_KernelScopeId
{
    kzstdgpu_KernelScope_Stage0_Start,
    kzstdgpu_KernelScope_Stage0_End,
    kzstdgpu_KernelScope_Stage1_Start,
    kzstdgpu_KernelScope_Stage1_End,
    kzstdgpu_KernelScope_Stage2_Start,
    kzstdgpu_KernelScope_Stage2_End,

#define ZSTDGPU_KERNEL_SCOPE_X(name, desc) kzstdgpu_KernelScope_##name,
    ZSTDGPU_KERNEL_SCOPE_LIST()
#undef  ZSTDGPU_KERNEL_SCOPE_X

    kzstdgpu_KernelScope_Count,

#define ZSTDGPU_KERNEL_SCOPE_X(name, desc) + 1
    kzstdgpu_KernelScope_Stage0Count = 0 + (ZSTDGPU_KERNEL_SCOPE_LIST_STAGE_0()),
    kzstdgpu_KernelScope_Stage1Count = 0 + (ZSTDGPU_KERNEL_SCOPE_LIST_STAGE_1()),
    kzstdgpu_KernelScope_Stage2Count = 0 + (ZSTDGPU_KERNEL_SCOPE_LIST_STAGE_2()),
#undef  ZSTDGPU_KERNEL_SCOPE_X

    kzstdgpu_KernelScope_StageSlotCount = kzstdgpu_KernelScope_Stage2_End + 1,
    kzstdgpu_KernelScope_Stage0Start = kzstdgpu_KernelScope_StageSlotCount,
    kzstdgpu_KernelScope_Stage1Start = kzstdgpu_KernelScope_Stage0Start + kzstdgpu_KernelScope_Stage0Count,
    kzstdgpu_KernelScope_Stage2Start = kzstdgpu_KernelScope_Stage1Start + kzstdgpu_KernelScope_Stage1Count,

    kzstdgpu_KernelScope_ForceInt    = 0x3fffffff
};

static const wchar_t * kzstdgpu_KernelScopeDesc[] =
{
#define ZSTDGPU_KERNEL_SCOPE_X(name, desc) desc,
    ZSTDGPU_KERNEL_SCOPE_LIST()
#undef  ZSTDGPU_KERNEL_SCOPE_X
};

struct zstdgpu_PersistentContextImpl
{
    void                    *thisMemoryBlock;
    ID3D12Device            *device;
    ID3D12CommandSignature  *dispatchCmdSig;

    #define ZSTDGPU_DISPATCH32_CMD_SIG(name) ID3D12CommandSignature *name##_CmdSig;
        ZSTDGPU_DISPATCH32_CMD_SIG_LIST()
    #undef ZSTDGPU_DISPATCH32_CMD_SIG

    #define ZSTDGPU_KERNEL(name) d3d12aid_ComputeRsPs name;
        ZSTDGPU_RUNTIME_KERNEL_LIST()
    #undef ZSTDGPU_KERNEL
    uint32_t                DecompressLiterals_StreamsPerGroup;
    uint32_t                DecompressSequences_StreamsPerGroup;
    uint32_t                DecompressSequences_FseArenaStreamCapacity;
    // Arena-backed [Decompress Sequences] kernel for batches beyond the FSE arena capacity; the default kernel
    // reads the FSE tables of every compressed block. NULL on adapters without an FSE arena (zero capacity).
    d3d12aid_ComputeRsPs    DecompressSequencesFseArena;
    ID3D12CommandSignature *DecompressSequencesFseArena_CmdSig;
    uint32_t                DecompressSequencesFseArena_StreamsPerGroup;

    d3d12aid_ComputeRsPs    PrefixSumInclusive;
    ID3D12CommandSignature *PrefixSumInclusive_CmdSig;
    bool                    executeIndirectWorkaround;
};

static const uint32_t kzstdgpu_SetupFlags_InputsCpuMemory       = (1u << 0);
static const uint32_t kzstdgpu_SetupFlags_InputsGpuMemory       = (1u << 1);
static const uint32_t kzstdgpu_SetupFlags_HasFrameInfoConstants = (1u << 2);
static const uint32_t kzstdgpu_SetupFlags_HasBlockInfoConstants = (1u << 3);
static const uint32_t kzstdgpu_SetupFlags_HasSingleSubmission   = (1u << 4);
static const uint32_t kzstdgpu_SetupFlags_AllowEstimatedBlocks  = (1u << 5);

static const uint32_t kzstdgpu_SetupFlags_InputsMask = kzstdgpu_SetupFlags_InputsCpuMemory | kzstdgpu_SetupFlags_InputsGpuMemory;

static uint32_t zstdgpu_HasFlag(uint32_t flags, uint32_t flag) { return (flags & flag) != 0; }

// Sizes the FSE arena so that [Decompress Sequences] groups rarely wait for a slot. One slot per 16 lanes
// (8 per 128-lane NVIDIA SM) exceeds the groups the kernel's LDS footprint lets reside on the GPU at once.
// The floor guards adapters reporting fewer lanes (an RX 6900 XT's 5,120 land on it); a batch below the
// capacity sizes the arena to its own blocks.
static uint32_t zstdgpu_ComputeFseArenaStreamCapacity(uint32_t totalLaneCount, uint32_t streamsPerGroup)
{
    const uint32_t streamCount = zstdgpu_AlignUp((totalLaneCount / 16u) * streamsPerGroup, kzstdgpu_FseArena_StreamAlign);
    return zstdgpu_MaxU32(streamCount, kzstdgpu_FseArena_MinStreamCapacity);
}

static const uint32_t kzstdgpu_MaxTrackedStates = 96;

typedef struct zstdgpu_TrackedState
{
    ID3D12Resource         *resource;
    D3D12_RESOURCE_STATES   first;
    D3D12_RESOURCE_STATES   last;
} zstdgpu_TrackedState;

struct zstdgpu_PerRequestContextImpl
{
    void                    *thisMemoryBlock;
    ID3D12Device            *device;
    ID3D12CommandSignature  *dispatchCmdSig;

    #define ZSTDGPU_DISPATCH32_CMD_SIG(name) ID3D12CommandSignature *name##_CmdSig;
        ZSTDGPU_DISPATCH32_CMD_SIG_LIST()
    #undef ZSTDGPU_DISPATCH32_CMD_SIG

    uint32_t                DecompressLiterals_StreamsPerGroup;
    uint32_t                DecompressSequences_StreamsPerGroup;
    uint32_t                DecompressSequences_FseArenaStreamCapacity;
    d3d12aid_ComputeRsPs    DecompressSequencesFseArena;
    ID3D12CommandSignature *DecompressSequencesFseArena_CmdSig;
    uint32_t                DecompressSequencesFseArena_StreamsPerGroup;
    d3d12aid_ComputeRsPs    PrefixSumInclusive;
    ID3D12CommandSignature *PrefixSumInclusive_CmdSig;
    bool                    executeIndirectWorkaround;

    zstdgpu_Srts            srts;
    zstdgpu_ResourceDataGpu resData;
    zstdgpu_ResourceInfo    resInfo;

    zstdgpu_UploadFrames   *uploadCallback;
    void                   *uploadUserdata;
    ID3D12Resource         *compressedFramesData;
    ID3D12Resource         *compressedFramesRefs;
    ID3D12Resource         *uncompressedFramesData;
    ID3D12Resource         *uncompressedFramesRefs;
    ID3D12Resource         *frameStatus;

    /*
     *  Partial decode (`zstdgpu_SetupPartialDecode`); active while `resumeRecord` is set. The caller's record
     *  is copied into the internal `PartialDecodeState` before stage 0 and back out after stage 2.
     */
    ID3D12Resource         *resumeRecord;
    uint32_t                partialFlags;
    uint32_t                partialLastFrameLimit;
    uint32_t                partialOutputBudget;
    uint32_t                partialBlockSlots;

    /*
     *  Set by a session (`zstdgpu_SubmitAllStagesWithExternalMemory`), which records several requests over one
     *  batch: `frameBase` is the request's first frame in the caller's batch-wide frame buffers, and the resume
     *  record is valid for a request only if it holds `resumeTag`; a completed request writes `resumeTagNext`.
     *  A per-request context uses 0 and 1 and 1.
     */
    uint32_t                frameBase;
    uint32_t                resumeTag;
    uint32_t                resumeTagNext;

    // See `zstdgpu_TrackTransition`.
    uint32_t                trackStates;
    uint32_t                trackedStateCount;
    zstdgpu_TrackedState    trackedStates[kzstdgpu_MaxTrackedStates];

    d3d12aid_Timestamps     timestamps;

    uint32_t                timestampSlot[kzstdgpu_KernelScope_Count];

    uint32_t                zstdFrameCount;
    uint32_t                zstdCompressedFramesByteCount;

    uint32_t                zstdUncompressedFrameCount;
    uint32_t                zstdUncompressedFramesByteCount;

    /**
     *  These the maximal number of blocks of each kind the context can process
     *
     *  Option A:
     *  If `zstdgpu_SetupFrameInfoConstants` was called on the context and these numbers
     *  were provided by the calling code, these numbers are used internally to conservatively
     *  allocate memory (so that specified number of blocks fit) and partition it statically
     *  into buffers/views.
     *
     *  Option B:
     *  If `zstdgpu_SetupFrameInfoConstants` was NOT called, these numbers are originally
     *  set to zero in `zstdgpu_CreatePerRequestContext`, meaning they can't be used to allocate
     *  memory until Zstd frames are parsed and the number of blocks read back to CPU
     *  either through `zstdgpu_SubmitWithInternalMemory` or `zstdgpu_GetGpuMemoryRequirement`
     */
    uint32_t                zstdRawBlockCountMax;
    uint32_t                zstdRleBlockCountMax;
    uint32_t                zstdCmpBlockCountMax;

    uint32_t                zstdUncompressedLitByteCountMax;
    uint32_t                zstdUncompressedSeqElemCountMax;

    uint32_t                setupFlags;
};

// A partial decode's block slots are an over-provisioned allowance; sizing FSE tables for each would cost 5 KB per
// slot. The arena kernel waits for a free arena slot, so a smaller arena only throttles concurrency: a quarter of the
// block slots covers the blocks real content puts in a request.
static uint32_t zstdgpu_PartialFseArenaStreamCapacity(uint32_t capacity, uint32_t blockSlots)
{
    if (0 == capacity)
        return 0;
    const uint32_t quarter = zstdgpu_AlignUp(zstdgpu_MaxU32(blockSlots / 4u, 1u), kzstdgpu_FseArena_StreamAlign);
    return zstdgpu_MinU32(capacity, quarter);
}

// The FSE arena capacity the current batch is sized with, or 0 when it keeps every compressed block's FSE tables.
// A batch the arena would not bound stays on the default kernel: its full tables take no more GPU memory than
// an arena sized to the batch, and the default kernel decodes such batches faster.
static uint32_t zstdgpu_GetBatchFseArenaStreamCapacity(const zstdgpu_PerRequestContextImpl *req)
{
    const uint32_t capacity = req->DecompressSequences_FseArenaStreamCapacity;
    ZSTDGPU_ASSERT(0 == capacity || NULL != req->DecompressSequencesFseArena.ps);
    if (0 != req->partialFlags)
    {
        return zstdgpu_PartialFseArenaStreamCapacity(capacity, req->partialBlockSlots);
    }
    return zstdgpu_AlignUp(req->zstdCmpBlockCountMax, kzstdgpu_FseArena_StreamAlign) <= capacity ? 0u : capacity;
}

static bool zstdgpu_UsesFseArenaKernel(const zstdgpu_PerRequestContextImpl *req)
{
    return 0 != zstdgpu_GetBatchFseArenaStreamCapacity(req);
}

// The arena-backed [Decompress Sequences] kernel shares the default kernel's SRT.
static const uint32_t kzstdgpu_SrtConstsRootSlot_DecompressSequencesFseArena = kzstdgpu_SrtConstsRootSlot_DecompressSequences;

// The inclusive PrefixSum variant shares the PrefixSum SRT.
static const uint32_t kzstdgpu_SrtConstsRootSlot_PrefixSumInclusive = kzstdgpu_SrtConstsRootSlot_PrefixSum;


uint32_t zstdgpu_GetPersistentContextRequiredMemorySizeInBytes(void)
{
    return sizeof(zstdgpu_PersistentContextImpl);
}

uint32_t zstdgpu_GetPerRequestContextRequiredMemorySizeInBytes(void)
{
    return sizeof(zstdgpu_PerRequestContextImpl);
}

ZSTDGPU_ENUM(Status) zstdgpu_CreatePersistentContext(zstdgpu_PersistentContext *outPersistentContext, ID3D12Device *device, void *memoryBlock, uint32_t memoryBlockSizeInBytes)
{
    uint32_t proceed = 1;

    proceed = proceed && (NULL != outPersistentContext);
    proceed = proceed && (NULL != device);
    proceed = proceed && (NULL != memoryBlock);
    proceed = proceed && (memoryBlockSizeInBytes >= zstdgpu_GetPersistentContextRequiredMemorySizeInBytes());

    ZSTDGPU_ASSERT(proceed > 0);

    if (proceed > 0)
    {
        zstdgpu_PersistentContextImpl *context = (zstdgpu_PersistentContextImpl *)memoryBlock;
        context->thisMemoryBlock = memoryBlock;

        context->device = device;
        device->AddRef();

        D3D12_INDIRECT_ARGUMENT_DESC dispatchArgDesc[2];
        dispatchArgDesc[0].Type = D3D12_INDIRECT_ARGUMENT_TYPE_DISPATCH;

        D3D12_COMMAND_SIGNATURE_DESC cmdSigDesc;
        cmdSigDesc.ByteStride       = sizeof(uint32_t) * 3;
        cmdSigDesc.NumArgumentDescs = 1;
        cmdSigDesc.pArgumentDescs   = dispatchArgDesc;
        cmdSigDesc.NodeMask         = 0x1;
        D3D12AID_CHECK(device->CreateCommandSignature(&cmdSigDesc, NULL, D3D12AID_IID_PPV_ARGS(&context->dispatchCmdSig)));

        dispatchArgDesc[0].Type                              = D3D12_INDIRECT_ARGUMENT_TYPE_CONSTANT;
        dispatchArgDesc[0].Constant.DestOffsetIn32BitValues  = 0;
        dispatchArgDesc[0].Constant.Num32BitValuesToSet      = 2;
        dispatchArgDesc[1].Type                              = D3D12_INDIRECT_ARGUMENT_TYPE_DISPATCH;

        cmdSigDesc.ByteStride        = sizeof(uint32_t) * kzstdgpu_DispatchSlot_CmdStrideInUInt32;
        cmdSigDesc.NumArgumentDescs  = 2;

        #define ZSTDGPU_KERNEL_GET(name) &kzstdgpu_CompiledShaders[kzstdgpu_CompiledShaderId_##name];
        #define ZSTDGPU_KERNEL_MAP(runtime, compiled) shader##runtime = ZSTDGPU_KERNEL_GET(compiled)

        #define ZSTDGPU_KERNEL(name) const zstdgpu_CompiledShader *shader##name = ZSTDGPU_KERNEL_GET(name);
            ZSTDGPU_RUNTIME_KERNEL_LIST_SHARED()
        #undef ZSTDGPU_KERNEL

        #define ZSTDGPU_KERNEL(name) const zstdgpu_CompiledShader *shader##name = NULL;
            ZSTDGPU_RUNTIME_KERNEL_LIST_SPECIALISED()
        #undef ZSTDGPU_KERNEL
        const zstdgpu_CompiledShader *shaderDecompressSequencesFseArena = NULL;
        const zstdgpu_CompiledShader *shaderPrefixSumInclusive = ZSTDGPU_KERNEL_GET(PrefixSumInclusive);

        context->DecompressLiterals_StreamsPerGroup = kzstdgpu_StreamsPerGroup_DecompressLiterals;
        context->DecompressSequences_FseArenaStreamCapacity = 0;
        context->DecompressSequencesFseArena_StreamsPerGroup = 0;
#if defined(_GAMING_XBOX)
        context->executeIndirectWorkaround = false;
#else
        // Certain GPUs don't honor root constants set on the command list for an indirect dispatch whose
        // command signature also sets root constants, so on PC every indirect dispatch uses a dispatch-only
        // command signature (see zstdgpu_DispatchExecuteIndirectWorkaround).
        context->executeIndirectWorkaround = true;
#endif

#if defined(_GAMING_XBOX_SCARLETT)
        ZSTDGPU_KERNEL_MAP(DecompressSequences, DecompressSequences_SingleStream_LdsFseCache32);
        context->DecompressSequences_StreamsPerGroup = 1;
        ZSTDGPU_KERNEL_MAP(ExecuteSequences, ExecuteSequences64);
#else
        D3D12_FEATURE_DATA_D3D12_OPTIONS1 featureOptions1;
        D3D12AID_CHECK(device->CheckFeatureSupport(D3D12_FEATURE_D3D12_OPTIONS1, ZSTDGPU_WARN_DISABLE_MSVC(6001, &featureOptions1), sizeof(featureOptions1)));
        ZSTDGPU_ASSERT(featureOptions1.Int64ShaderOps); // 64-bit integer shader ops required for Forward_BitBuffer

        const LUID luid = device->GetAdapterLuid();

        IDXGIAdapter* adapter = NULL;
        IDXGIFactory4 *factory = NULL;
        CreateDXGIFactory2(0, D3D12AID_IID_PPV_ARGS(&factory));
        D3D12AID_CHECK(factory->EnumAdapterByLuid(luid, D3D12AID_IID_PPV_ARGS(&adapter)));
        D3D12AID_SAFE_RELEASE(factory);

        DXGI_ADAPTER_DESC desc;
        D3D12AID_CHECK(adapter->GetDesc(&desc));
        D3D12AID_SAFE_RELEASE(adapter);

        if (desc.VendorId == 0x1002)
        {
            // The fused literal kernel decodes fewer streams per group on AMD PC parts; the
            // width is a runtime root constant, so no per-vendor shader variant is needed.
            context->DecompressLiterals_StreamsPerGroup = kzstdgpu_StreamsPerGroup_DecompressLiterals_AMD;
            ZSTDGPU_KERNEL_MAP(DecompressSequences, DecompressSequences_SingleStream_ScalarFseLoad32);
            context->DecompressSequences_StreamsPerGroup = 1;
            // Batches with more compressed blocks than the FSE arena holds switch to the arena-backed multi-stream
            // kernel, which bounds their FSE table memory and outpaces the single-stream kernel at that size.
            ZSTDGPU_KERNEL_MAP(DecompressSequencesFseArena, DecompressSequences_MultiStream_4_LdsOutCache_32);
            context->DecompressSequencesFseArena_StreamsPerGroup = kzstdgpu_TgSizeX_DecompressSequences / 4u;
            context->DecompressSequences_FseArenaStreamCapacity = zstdgpu_ComputeFseArenaStreamCapacity(featureOptions1.TotalLaneCount, context->DecompressSequencesFseArena_StreamsPerGroup);
            ZSTDGPU_KERNEL_MAP(ExecuteSequences, ExecuteSequences64);
        }
        else if (desc.VendorId == 0x10de)
        {
            // Nvidia
            // NOTE(pamartis): Enable multi-stream variant by default. This variant outperforms single-stream
            // variant in cases when the number of sequence streams large enough so GPU becomes fully saturated
            // with threadgroups/waves running single-stream shader. On the other side, because single-stream
            // variant waves/threadgroups are shorter individually, workloads not saturating GPU would perform
            // faster with single-stream variant and multi-stream version would be a pessimisation.
            //
            // But we choose "throughput" maximising kernel.
            ZSTDGPU_KERNEL_MAP(DecompressSequences, DecompressSequences_MultiStream_4_LdsOutCache_32_FseElems);
            context->DecompressSequences_StreamsPerGroup = kzstdgpu_TgSizeX_DecompressSequences / 4u;
            // Batches with more compressed blocks than the FSE arena holds switch to the arena-backed kernel,
            // which bounds their FSE table memory.
            ZSTDGPU_KERNEL_MAP(DecompressSequencesFseArena, DecompressSequences_MultiStream_4_LdsOutCache_32);
            context->DecompressSequencesFseArena_StreamsPerGroup = kzstdgpu_TgSizeX_DecompressSequences / 4u;
            context->DecompressSequences_FseArenaStreamCapacity = zstdgpu_ComputeFseArenaStreamCapacity(featureOptions1.TotalLaneCount, context->DecompressSequencesFseArena_StreamsPerGroup);

            ZSTDGPU_KERNEL_MAP(ExecuteSequences, ExecuteSequences64);
        }
        else if (featureOptions1.WaveLaneCountMax == 128)
        {
            ZSTDGPU_KERNEL_MAP(DecompressSequences, DecompressSequences_SingleStream_LdsFseCache128);
            context->DecompressSequences_StreamsPerGroup = 1;
            ZSTDGPU_KERNEL_MAP(ExecuteSequences, ExecuteSequences128);
        }
        else //if (desc.VendorId == 0x8086 || featureOptions1.WaveLaneCountMax == 32)
        {
            ZSTDGPU_KERNEL_MAP(DecompressSequences, DecompressSequences_MultiStream_4_LdsOutCache_32_FseElems);
            context->DecompressSequences_StreamsPerGroup = kzstdgpu_TgSizeX_DecompressSequences / 4u;
            // Batches with more compressed blocks than the FSE arena holds switch to the arena-backed kernel,
            // which bounds their FSE table memory.
            ZSTDGPU_KERNEL_MAP(DecompressSequencesFseArena, DecompressSequences_MultiStream_4_LdsOutCache_32);
            context->DecompressSequencesFseArena_StreamsPerGroup = kzstdgpu_TgSizeX_DecompressSequences / 4u;
            context->DecompressSequences_FseArenaStreamCapacity = zstdgpu_ComputeFseArenaStreamCapacity(featureOptions1.TotalLaneCount, context->DecompressSequencesFseArena_StreamsPerGroup);
            // Copy strides use WaveGetLaneCount(), so the group must cover the hardware wave.
            if (featureOptions1.WaveLaneCountMax == 64)
            {
                ZSTDGPU_KERNEL_MAP(ExecuteSequences, ExecuteSequences64);
            }
            else
            {
                ZSTDGPU_KERNEL_MAP(ExecuteSequences, ExecuteSequences32);
            }
        }
#endif
        #undef ZSTDGPU_KERNEL_GET
        #undef ZSTDGPU_KERNEL_MAP

        /** NOTE(pamartis): generate PipelineState / RootSignature initialisation through macro list */
        #define ZSTDGPU_KERNEL(name) \
            d3d12aid_ComputeRsPs_Create(&context->name, device, shader##name->code, shader##name->size);\
            context->name.rs->SetName(shader##name->desc);\
            context->name.ps->SetName(shader##name->desc);
            ZSTDGPU_RUNTIME_KERNEL_LIST()
        #undef ZSTDGPU_KERNEL

        /** NOTE(pamartis): generate CommandSignatures through macro list specifying what kernels/root signatures need command signatures for indirect dispatch */
        #define ZSTDGPU_DISPATCH32_CMD_SIG(name)                                                \
            dispatchArgDesc[0].Constant.RootParameterIndex = kzstdgpu_SrtConstsRootSlot_##name; \
            D3D12AID_CHECK(device->CreateCommandSignature(&cmdSigDesc, context->name.rs, D3D12AID_IID_PPV_ARGS(&context->name##_CmdSig)));

            ZSTDGPU_DISPATCH32_CMD_SIG_LIST()
        #undef ZSTDGPU_DISPATCH32_CMD_SIG

        context->DecompressSequencesFseArena.rs = NULL;
        context->DecompressSequencesFseArena.ps = NULL;
        context->DecompressSequencesFseArena_CmdSig = NULL;
        if (NULL != shaderDecompressSequencesFseArena)
        {
            d3d12aid_ComputeRsPs_Create(&context->DecompressSequencesFseArena, device, shaderDecompressSequencesFseArena->code, shaderDecompressSequencesFseArena->size);
            context->DecompressSequencesFseArena.rs->SetName(shaderDecompressSequencesFseArena->desc);
            context->DecompressSequencesFseArena.ps->SetName(shaderDecompressSequencesFseArena->desc);

            dispatchArgDesc[0].Constant.RootParameterIndex = kzstdgpu_SrtConstsRootSlot_DecompressSequencesFseArena;
            D3D12AID_CHECK(device->CreateCommandSignature(&cmdSigDesc, context->DecompressSequencesFseArena.rs, D3D12AID_IID_PPV_ARGS(&context->DecompressSequencesFseArena_CmdSig)));
        }

        d3d12aid_ComputeRsPs_Create(&context->PrefixSumInclusive, device, shaderPrefixSumInclusive->code, shaderPrefixSumInclusive->size);
        context->PrefixSumInclusive.rs->SetName(shaderPrefixSumInclusive->desc);
        context->PrefixSumInclusive.ps->SetName(shaderPrefixSumInclusive->desc);

        dispatchArgDesc[0].Constant.RootParameterIndex = kzstdgpu_SrtConstsRootSlot_PrefixSumInclusive;
        D3D12AID_CHECK(device->CreateCommandSignature(&cmdSigDesc, context->PrefixSumInclusive.rs, D3D12AID_IID_PPV_ARGS(&context->PrefixSumInclusive_CmdSig)));

        *outPersistentContext = context;
        return ZSTDGPU_ENUM_CONST(StatusSuccess);
    }
    return ZSTDGPU_ENUM_CONST(StatusInvalidArgument);
}


ZSTDGPU_ENUM(Status) zstdgpu_DestroyPersistentContext(void **outMemoryBlock, uint32_t *outMemoryBlockSizeInBytes, zstdgpu_PersistentContext inPersistentContext)
{
    const uint32_t proceed = inPersistentContext->thisMemoryBlock == (void *)inPersistentContext;
    ZSTDGPU_ASSERT(proceed > 0);

    if (proceed > 0)
    {
        #define ZSTDGPU_KERNEL(name) d3d12aid_ComputeRsPs_Release(&inPersistentContext->name);
            ZSTDGPU_RUNTIME_KERNEL_LIST()
        #undef ZSTDGPU_KERNEL
        d3d12aid_ComputeRsPs_Release(&inPersistentContext->DecompressSequencesFseArena);
        d3d12aid_ComputeRsPs_Release(&inPersistentContext->PrefixSumInclusive);

        D3D12AID_SAFE_RELEASE(inPersistentContext->dispatchCmdSig);

        #define ZSTDGPU_DISPATCH32_CMD_SIG(name) D3D12AID_SAFE_RELEASE(inPersistentContext->name##_CmdSig);
            ZSTDGPU_DISPATCH32_CMD_SIG_LIST()
        #undef ZSTDGPU_DISPATCH32_CMD_SIG
        D3D12AID_SAFE_RELEASE(inPersistentContext->DecompressSequencesFseArena_CmdSig);
        D3D12AID_SAFE_RELEASE(inPersistentContext->PrefixSumInclusive_CmdSig);

        D3D12AID_SAFE_RELEASE(inPersistentContext->device);

        if (NULL != outMemoryBlock)
            *outMemoryBlock = inPersistentContext->thisMemoryBlock;

        if (NULL != outMemoryBlockSizeInBytes)
            *outMemoryBlockSizeInBytes = zstdgpu_GetPersistentContextRequiredMemorySizeInBytes();

        inPersistentContext->thisMemoryBlock = NULL;

        return ZSTDGPU_ENUM_CONST(StatusSuccess);
    }
    return ZSTDGPU_ENUM_CONST(StatusInvalidArgument);
}

ZSTDGPU_ENUM(Status) zstdgpu_CreatePerRequestContext(zstdgpu_PerRequestContext *outPerRequestContext, zstdgpu_PersistentContext persistentContext, void *memoryBlock, uint32_t memoryBlockSizeInBytes)
{
    uint32_t proceed = 1;

    proceed = proceed && (NULL != outPerRequestContext);
    proceed = proceed && (NULL != persistentContext);
    proceed = proceed && (NULL != memoryBlock);
    proceed = proceed && (memoryBlockSizeInBytes >= zstdgpu_GetPerRequestContextRequiredMemorySizeInBytes());
    ZSTDGPU_ASSERT(proceed > 0);

    if (proceed > 0)
    {
        zstdgpu_PerRequestContextImpl *context = (zstdgpu_PerRequestContextImpl *)memoryBlock;
        context->thisMemoryBlock = memoryBlock;

        context->device = persistentContext->device;
        context->device->AddRef();

        context->dispatchCmdSig = persistentContext->dispatchCmdSig;
        context->dispatchCmdSig->AddRef();

        #define ZSTDGPU_DISPATCH32_CMD_SIG(name)                      \
            context->name##_CmdSig = persistentContext->name##_CmdSig;    \
            context->name##_CmdSig->AddRef();
            ZSTDGPU_DISPATCH32_CMD_SIG_LIST()
        #undef ZSTDGPU_DISPATCH32_CMD_SIG

        /** NOTE(pamartis): generate PipelineState / RootSignature initialisation through macro list */
        #define ZSTDGPU_KERNEL(name)                     \
            context->srts.name = persistentContext->name;\
            context->srts.name.rs->AddRef();             \
            context->srts.name.ps->AddRef();
            ZSTDGPU_RUNTIME_KERNEL_LIST()
        #undef ZSTDGPU_KERNEL
        context->DecompressLiterals_StreamsPerGroup = persistentContext->DecompressLiterals_StreamsPerGroup;
        context->DecompressSequences_StreamsPerGroup = persistentContext->DecompressSequences_StreamsPerGroup;
        context->DecompressSequences_FseArenaStreamCapacity = persistentContext->DecompressSequences_FseArenaStreamCapacity;
        context->DecompressSequencesFseArena = persistentContext->DecompressSequencesFseArena;
        context->DecompressSequencesFseArena_CmdSig = persistentContext->DecompressSequencesFseArena_CmdSig;
        context->DecompressSequencesFseArena_StreamsPerGroup = persistentContext->DecompressSequencesFseArena_StreamsPerGroup;
        if (NULL != context->DecompressSequencesFseArena.ps)
        {
            context->DecompressSequencesFseArena.rs->AddRef();
            context->DecompressSequencesFseArena.ps->AddRef();
            context->DecompressSequencesFseArena_CmdSig->AddRef();
        }
        context->PrefixSumInclusive = persistentContext->PrefixSumInclusive;
        context->PrefixSumInclusive_CmdSig = persistentContext->PrefixSumInclusive_CmdSig;
        context->PrefixSumInclusive.rs->AddRef();
        context->PrefixSumInclusive.ps->AddRef();
        context->PrefixSumInclusive_CmdSig->AddRef();
        context->executeIndirectWorkaround = persistentContext->executeIndirectWorkaround;

        context->srts.heap = NULL;
        context->srts.heapOffset = 0;
        zstdgpu_ResourceDataGpu_InitZero(&context->resData);
        zstdgpu_ResourceInfo_InitZero(&context->resInfo);

        context->uploadCallback                     = NULL;
        context->uploadUserdata                     = NULL;
        context->compressedFramesData               = NULL;
        context->compressedFramesRefs               = NULL;
        context->uncompressedFramesData             = NULL;
        context->uncompressedFramesRefs             = NULL;
        context->frameStatus                        = NULL;
        context->resumeRecord                       = NULL;
        context->partialFlags                       = 0;
        context->partialLastFrameLimit              = 0;
        context->partialOutputBudget                = 0;
        context->partialBlockSlots                  = 0;
        context->frameBase                          = 0;
        context->resumeTag                          = 1;
        context->resumeTagNext                      = 1;
        context->trackStates                        = 0;
        context->trackedStateCount                  = 0;

#if ZSTDGPU_ENABLE_TIMESTAMPS
        d3d12aid_Timestamps_Create(&context->timestamps, context->device, kzstdgpu_KernelScope_Count * 2, 1);
#endif

        context->zstdFrameCount                     = 0;
        context->zstdCompressedFramesByteCount      = 0;

        context->zstdUncompressedFrameCount         = 0;
        context->zstdUncompressedFramesByteCount    = 0;

        context->zstdRawBlockCountMax               = 0;
        context->zstdRleBlockCountMax               = 0;
        context->zstdCmpBlockCountMax               = 0;
        context->zstdUncompressedLitByteCountMax    = 0;
        context->zstdUncompressedSeqElemCountMax    = 0;
        context->setupFlags = 0;

        *outPerRequestContext = context;
        return ZSTDGPU_ENUM_CONST(StatusSuccess);
    }
    return ZSTDGPU_ENUM_CONST(StatusInvalidArgument);
}

ZSTDGPU_ENUM(Status) zstdgpu_DestroyPerRequestContext(void **outMemoryBlock, uint32_t *outMemoryBlockSizeInBytes, zstdgpu_PerRequestContext inPerRequestContext)
{
    const uint32_t proceed = inPerRequestContext->thisMemoryBlock == (void *)inPerRequestContext;
    ZSTDGPU_ASSERT(proceed > 0);

    if (proceed)
    {
#if ZSTDGPU_ENABLE_TIMESTAMPS
        d3d12aid_Timestamps_Release(&inPerRequestContext->timestamps);
#endif

        const uint32_t stageCount = ZSTDGPU_ENUM_CONST(ResourceAllocation_StageCount);
        for (uint32_t stage = 0; stage < stageCount; ++stage)
        {
            zstdgpu_ResourceDataGpu_Term(&inPerRequestContext->resData, stage);
        }

        D3D12AID_SAFE_RELEASE(inPerRequestContext->compressedFramesData);
        D3D12AID_SAFE_RELEASE(inPerRequestContext->compressedFramesRefs);
        D3D12AID_SAFE_RELEASE(inPerRequestContext->uncompressedFramesData);
        D3D12AID_SAFE_RELEASE(inPerRequestContext->uncompressedFramesRefs);
        D3D12AID_SAFE_RELEASE(inPerRequestContext->frameStatus);
        D3D12AID_SAFE_RELEASE(inPerRequestContext->resumeRecord);

        D3D12AID_SAFE_RELEASE(inPerRequestContext->srts.heap);

        #define ZSTDGPU_KERNEL(name) d3d12aid_ComputeRsPs_Release(&inPerRequestContext->srts.name);
            ZSTDGPU_RUNTIME_KERNEL_LIST()
        #undef ZSTDGPU_KERNEL
        d3d12aid_ComputeRsPs_Release(&inPerRequestContext->DecompressSequencesFseArena);
        d3d12aid_ComputeRsPs_Release(&inPerRequestContext->PrefixSumInclusive);

        D3D12AID_SAFE_RELEASE(inPerRequestContext->dispatchCmdSig);

        #define ZSTDGPU_DISPATCH32_CMD_SIG(name) D3D12AID_SAFE_RELEASE(inPerRequestContext->name##_CmdSig);
            ZSTDGPU_DISPATCH32_CMD_SIG_LIST()
        #undef ZSTDGPU_DISPATCH32_CMD_SIG
        D3D12AID_SAFE_RELEASE(inPerRequestContext->DecompressSequencesFseArena_CmdSig);
        D3D12AID_SAFE_RELEASE(inPerRequestContext->PrefixSumInclusive_CmdSig);

        D3D12AID_SAFE_RELEASE(inPerRequestContext->device);

        if (NULL != outMemoryBlock)
            *outMemoryBlock = inPerRequestContext->thisMemoryBlock;

        if (NULL != outMemoryBlockSizeInBytes)
            *outMemoryBlockSizeInBytes = zstdgpu_GetPersistentContextRequiredMemorySizeInBytes();

        return ZSTDGPU_ENUM_CONST(StatusSuccess);
    }
    return ZSTDGPU_ENUM_CONST(StatusInvalidArgument);
}

ZSTDGPU_ENUM(Status) zstdgpu_SetupInputsAsFramesInCpuMemory(uint32_t *outStageCount, zstdgpu_PerRequestContext inPerRequestContext, uint32_t frameCount, uint32_t framesMemorySizeInBytes, zstdgpu_UploadFrames *uploadCallback, void *uploadUserdata)
{
    uint32_t proceed = 1;
    proceed = proceed && (inPerRequestContext->thisMemoryBlock == (void *)inPerRequestContext);
    proceed = proceed && (NULL != outStageCount);
    proceed = proceed && (frameCount > 0);
    proceed = proceed && (framesMemorySizeInBytes > 0);
    proceed = proceed && (NULL != uploadCallback);
    proceed = proceed && (NULL != uploadUserdata);
    ZSTDGPU_ASSERT(proceed > 0);

    if (proceed)
    {
        if (zstdgpu_HasFlag(inPerRequestContext->setupFlags, kzstdgpu_SetupFlags_InputsGpuMemory))
        {
            // NOTE(pamartis): we only release ID3D12Resource with the PerRequest context.
            // ID3D12Resource within zstdgpu_ResourceDataGpu will be released with the zstdgpu_ResourceDataGpu_Term call.
            // which is going to be executed either by one of Submit functions or by destroying PerRequest context
            D3D12AID_SAFE_RELEASE(inPerRequestContext->compressedFramesData);
            D3D12AID_SAFE_RELEASE(inPerRequestContext->compressedFramesRefs);
        }

        inPerRequestContext->uploadCallback                 = uploadCallback;
        inPerRequestContext->uploadUserdata                 = uploadUserdata;
        inPerRequestContext->compressedFramesData           = NULL;
        inPerRequestContext->compressedFramesRefs           = NULL;
        inPerRequestContext->zstdFrameCount                 = frameCount;
        inPerRequestContext->zstdCompressedFramesByteCount  = framesMemorySizeInBytes;
        inPerRequestContext->setupFlags = (inPerRequestContext->setupFlags & ~kzstdgpu_SetupFlags_InputsMask) | kzstdgpu_SetupFlags_InputsCpuMemory;

        *outStageCount = 3u;
        return ZSTDGPU_ENUM_CONST(StatusSuccess);
    }
    return ZSTDGPU_ENUM_CONST(StatusInvalidArgument);
}

ZSTDGPU_ENUM(Status) zstdgpu_SetupInputsAsFramesInGpuMemory(uint32_t *outStageCount, zstdgpu_PerRequestContext inPerRequestContext, struct ID3D12Resource *framesMemory, uint32_t framesMemorySizeInBytes, struct ID3D12Resource *frames, uint32_t frameCount)
{
    uint32_t proceed = 1;
    proceed = proceed && (inPerRequestContext->thisMemoryBlock == (void *)inPerRequestContext);
    proceed = proceed && (NULL != outStageCount);
    proceed = proceed && (frameCount > 0);
    proceed = proceed && (framesMemorySizeInBytes > 0);
    proceed = proceed && (NULL != framesMemory);
    proceed = proceed && (NULL != frames);
    ZSTDGPU_ASSERT(proceed > 0);

    if (proceed)
    {
        if (zstdgpu_HasFlag(inPerRequestContext->setupFlags, kzstdgpu_SetupFlags_InputsGpuMemory))
        {
            // NOTE(pamartis): we only release ID3D12Resource with the PerRequest context.
            // ID3D12Resource within zstdgpu_ResourceDataGpu will be released with the zstdgpu_ResourceDataGpu_Term call.
            // which is going to be executed either by one of Submit functions or by destroying PerRequest context
            D3D12AID_SAFE_RELEASE(inPerRequestContext->compressedFramesData);
            D3D12AID_SAFE_RELEASE(inPerRequestContext->compressedFramesRefs);
        }

        inPerRequestContext->uploadCallback                 = NULL;
        inPerRequestContext->uploadUserdata                 = NULL;
        inPerRequestContext->compressedFramesData           = framesMemory;
        inPerRequestContext->compressedFramesData->AddRef();
        inPerRequestContext->compressedFramesRefs           = frames;
        inPerRequestContext->compressedFramesRefs->AddRef();
        inPerRequestContext->zstdFrameCount                 = frameCount;
        inPerRequestContext->zstdCompressedFramesByteCount  = framesMemorySizeInBytes;
        inPerRequestContext->setupFlags = (inPerRequestContext->setupFlags & ~kzstdgpu_SetupFlags_InputsMask) | kzstdgpu_SetupFlags_InputsGpuMemory;

        *outStageCount = 3u;
        return ZSTDGPU_ENUM_CONST(StatusSuccess);
    }
    return ZSTDGPU_ENUM_CONST(StatusInvalidArgument);
}

ZSTDGPU_API ZSTDGPU_ENUM(Status) zstdgpu_SetupOutputs(zstdgpu_PerRequestContext inPerRequestContext, struct ID3D12Resource *framesMemory, uint32_t framesMemorySizeInBytes, struct ID3D12Resource *frames, uint32_t frameCount, struct ID3D12Resource *frameStatus)
{
    uint32_t proceed = 1;
    proceed = proceed && (inPerRequestContext->thisMemoryBlock == (void *)inPerRequestContext);
    proceed = proceed && (frameCount > 0);
    proceed = proceed && (framesMemorySizeInBytes > 0);
    proceed = proceed && (NULL != framesMemory);
    proceed = proceed && (NULL != frames);
    proceed = proceed && (NULL != frameStatus);
    ZSTDGPU_ASSERT(proceed > 0);
    if (proceed)
    {
        // NOTE(pamartis): we only release ID3D12Resource with the PerRequest context.
        // ID3D12Resource within zstdgpu_ResourceDataGpu will be released with the zstdgpu_ResourceDataGpu_Term call.
        // which is going to be executed either by one of Submit functions or by destroying PerRequest context
        D3D12AID_SAFE_RELEASE(inPerRequestContext->uncompressedFramesData);
        D3D12AID_SAFE_RELEASE(inPerRequestContext->uncompressedFramesRefs);
        D3D12AID_SAFE_RELEASE(inPerRequestContext->frameStatus);

        inPerRequestContext->uncompressedFramesData = framesMemory;
        inPerRequestContext->uncompressedFramesData->AddRef();

        inPerRequestContext->uncompressedFramesRefs = frames;
        inPerRequestContext->uncompressedFramesRefs->AddRef();

        inPerRequestContext->frameStatus = frameStatus;
        inPerRequestContext->frameStatus->AddRef();

        inPerRequestContext->zstdUncompressedFrameCount         = frameCount;
        inPerRequestContext->zstdUncompressedFramesByteCount    = framesMemorySizeInBytes;
        return ZSTDGPU_ENUM_CONST(StatusSuccess);
    }
    return ZSTDGPU_ENUM_CONST(StatusInvalidArgument);
}

ZSTDGPU_ENUM(Status) zstdgpu_SetupAllStageSubmission(zstdgpu_PerRequestContext req)
{
    uint32_t proceed = 1;
    proceed = proceed && (NULL != req);
    proceed = proceed && (req->thisMemoryBlock == (void *)req);
    ZSTDGPU_ASSERT(proceed > 0);

    if (proceed)
    {
        req->setupFlags |= kzstdgpu_SetupFlags_HasSingleSubmission;
        return ZSTDGPU_ENUM_CONST(StatusSuccess);
    }
    return ZSTDGPU_ENUM_CONST(StatusInvalidArgument);
}

ZSTDGPU_ENUM(Status) zstdgpu_SetupAllowEstimatedBlockCounts(zstdgpu_PerRequestContext req)
{
    uint32_t proceed = 1;
    proceed = proceed && (NULL != req);
    proceed = proceed && (req->thisMemoryBlock == (void *)req);
    ZSTDGPU_ASSERT(proceed > 0);

    if (proceed)
    {
        req->setupFlags |= kzstdgpu_SetupFlags_AllowEstimatedBlocks;
        return ZSTDGPU_ENUM_CONST(StatusSuccess);
    }
    return ZSTDGPU_ENUM_CONST(StatusInvalidArgument);
}

ZSTDGPU_ENUM(Status) zstdgpu_SetupPartialDecode(zstdgpu_PerRequestContext req,
                                                struct ID3D12Resource *resumeRecord,
                                                uint32_t resumeFirstFrame,
                                                uint32_t lastFrameOutputLimit,
                                                uint32_t outputBudgetBytes,
                                                uint32_t blockSlotCount)
{
    uint32_t proceed = 1;
    proceed = proceed && (NULL != req);
    proceed = proceed && (req->thisMemoryBlock == (void *)req);
    proceed = proceed && (NULL == resumeRecord || (0 != outputBudgetBytes && 0 != blockSlotCount));
    ZSTDGPU_ASSERT(proceed > 0);

    if (proceed)
    {
        if (resumeRecord != req->resumeRecord)
        {
            D3D12AID_SAFE_RELEASE(req->resumeRecord);
            req->resumeRecord = resumeRecord;
            if (NULL != req->resumeRecord)
            {
                req->resumeRecord->AddRef();
            }
        }
        if (NULL == resumeRecord)
        {
            req->partialFlags = 0;
            req->partialLastFrameLimit = 0;
            req->partialOutputBudget = 0;
            req->partialBlockSlots = 0;
            return ZSTDGPU_ENUM_CONST(StatusSuccess);
        }
        req->partialFlags = kzstdgpu_PartialDecodeFlag_LastFramePartial
                          | ((0 != resumeFirstFrame) ? kzstdgpu_PartialDecodeFlag_ResumeFirstFrame : 0u);
        req->partialLastFrameLimit = lastFrameOutputLimit;
        req->partialOutputBudget = outputBudgetBytes;
        req->partialBlockSlots = zstdgpu_MaxU32(blockSlotCount, kzstdgpu_MinCount_Blocks);
        return ZSTDGPU_ENUM_CONST(StatusSuccess);
    }
    return ZSTDGPU_ENUM_CONST(StatusInvalidArgument);
}

uint32_t zstdgpu_PartialDecodeBlockSlotCount(uint32_t outputBudgetBytes, uint32_t frameCount)
{
    // Every frame takes at least one slot. On top of that, the zstd block splitter can emit blocks of a few
    // KiB in dense stretches of real content, so one slot per 8 KiB of output leaves headroom; the rest
    // covers the resumed frame's re-parsed table-defining blocks and the block that crosses the limit. This is an allowance, not a bound: content denser than this fails
    // loudly with `kzstdgpu_FrameStatus_BlockCountExceeded`.
    const uint64_t slots = (uint64_t)frameCount + (((uint64_t)outputBudgetBytes + 8191u) / 8192u) + 2u + 4u;
    return slots > 0xffffffffull ? 0xffffffffu : (uint32_t)slots;
}

ZSTDGPU_ENUM(Status) zstdgpu_SetupFrameInfoConstants(zstdgpu_PerRequestContext inPerRequestContext, uint32_t rawBlockCount, uint32_t rleBlockCount, uint32_t cmpBlockCount)
{
    uint32_t proceed = 1;
    proceed = proceed && (inPerRequestContext->thisMemoryBlock == (void *)inPerRequestContext);
    proceed = proceed && (0 != rawBlockCount + rleBlockCount + cmpBlockCount);
    ZSTDGPU_ASSERT(proceed > 0);

    if (proceed)
    {
        inPerRequestContext->zstdRawBlockCountMax = zstdgpu_MaxU32(rawBlockCount, kzstdgpu_MinCount_Blocks);
        inPerRequestContext->zstdRleBlockCountMax = zstdgpu_MaxU32(rleBlockCount, kzstdgpu_MinCount_Blocks);
        inPerRequestContext->zstdCmpBlockCountMax = zstdgpu_MaxU32(cmpBlockCount, kzstdgpu_MinCount_Blocks);
        inPerRequestContext->setupFlags |= kzstdgpu_SetupFlags_HasFrameInfoConstants;
        return ZSTDGPU_ENUM_CONST(StatusSuccess);
    }
    return ZSTDGPU_ENUM_CONST(StatusInvalidArgument);
}

ZSTDGPU_ENUM(Status) zstdgpu_SetupBlockInfoConstants(zstdgpu_PerRequestContext inPerRequestContext, uint32_t literalsByteCount, uint32_t sequenceCount)
{
    uint32_t proceed = 1;
    proceed = proceed && (inPerRequestContext->thisMemoryBlock == (void *)inPerRequestContext);
    ZSTDGPU_ASSERT(proceed > 0);

    if (proceed)
    {
        inPerRequestContext->zstdUncompressedLitByteCountMax = zstdgpu_MaxU32(literalsByteCount, kzstdgpu_MinCount_UncompressedLitBytes);
        inPerRequestContext->zstdUncompressedSeqElemCountMax = zstdgpu_MaxU32(sequenceCount, kzstdgpu_MinCount_UncompressedSeqElems);
        inPerRequestContext->setupFlags |= kzstdgpu_SetupFlags_HasBlockInfoConstants;
        return ZSTDGPU_ENUM_CONST(StatusSuccess);
    }
    return ZSTDGPU_ENUM_CONST(StatusInvalidArgument);
}

uint32_t zstdgpu_IsReadbackRequired(zstdgpu_PerRequestContext req, uint32_t stageIndex)
{
    // A partial decode sizes every stage from its block slots and output budget.
    if (0 != req->partialFlags)
    {
        return 0;
    }

    uint32_t reqFlags = 0;

    if (stageIndex == 0)
    {
        reqFlags = kzstdgpu_SetupFlags_HasFrameInfoConstants | kzstdgpu_SetupFlags_HasSingleSubmission;
    }
    else if (stageIndex == 1)
    {
        reqFlags = kzstdgpu_SetupFlags_HasBlockInfoConstants | kzstdgpu_SetupFlags_HasSingleSubmission;
    }

    if (stageIndex <= 1)
    {
        return 0 != (req->setupFlags & reqFlags) ? 0 : 1;
    }
    return 0;
}

uint32_t zstdgpu_IsAnyStageReadbackRequired(zstdgpu_PerRequestContext inPerRequestContext)
{
    if (0 != inPerRequestContext->partialFlags)
    {
        return 0;
    }
    uint32_t reqFlags = kzstdgpu_SetupFlags_HasFrameInfoConstants | kzstdgpu_SetupFlags_HasBlockInfoConstants;
    if (inPerRequestContext->setupFlags & kzstdgpu_SetupFlags_HasSingleSubmission)
    {
        return 0;
    }
    else if (reqFlags == (inPerRequestContext->setupFlags & reqFlags))
    {
        return 0;
    }
    return 1;
}

// In multi-submission mode stages 1 and 2 are sized from counters read back after the previous stage. Their CPU pointer
// is NULL when stage 0 failed to create its resources and released them.
static uint32_t zstdgpu_AreReadbackCountersMissing(zstdgpu_PerRequestContext req, uint32_t stageIndex)
{
    return (stageIndex > 0 && zstdgpu_IsReadbackRequired(req, stageIndex - 1) && NULL == req->resData.gpu2Cpu.CountersCpu) ? 1u : 0u;
}

static uint32_t zstdgpu_OutputSizeToBlockCount(uint32_t size)
{
    // NOTE: This is an ESTIMATE, not a bound. Block count cannot be bounded by decompressed size:
    // a block may regenerate as little as zero bytes (an empty RAW block costs 3 header bytes and
    // no payload), so real content can exceed this estimate by a wide margin. Callers that need
    // soundness must supply exact counts via `zstdgpu_SetupFrameInfoConstants` -- those come from a
    // block-header hop that does NOT descend into literal/sequence sections, so it is cheap.
    return (size + 4095) >> 12;
}

/**
 *  Refuses single submission with estimated block counts unless the caller opts in.
 *
 *  Single submission cannot read GPU counters back, so it must size per-block metadata before
 *  anything runs. With caller-supplied counts that is exact. Without them the only available
 *  number is `zstdgpu_OutputSizeToBlockCount`, which is an estimate and NOT a bound. When content
 *  exceeds it, the stage predicates skip the predicated work and every frame of the batch reports
 *  `kzstdgpu_FrameStatus_BlockCountExceeded`: nothing is decoded, so the caller has to retry.
 *
 *  That is why the configuration is opt-in rather than the default. It is not refused
 *  unconditionally, because `zstdgpu_SetupInputsAsFramesInGpuMemory` is a legitimate
 *  configuration in which the compressed bytes never touch the CPU and a host pre-scan is
 *  therefore impossible. Such a caller opts in with `zstdgpu_SetupAllowEstimatedBlockCounts` and
 *  handles the failure status.
 */
static uint32_t zstdgpu_IsBlockCountSourceSound(zstdgpu_PerRequestContext req)
{
    if (0 != req->partialFlags)
    {
        // Block slots are an over-provisioned allowance whose overflow is reported per frame.
        return 1;
    }
    if (!zstdgpu_HasFlag(req->setupFlags, kzstdgpu_SetupFlags_HasSingleSubmission))
    {
        // Staged submission reads the true counts back from GPU counters.
        return 1;
    }
    if (zstdgpu_HasFlag(req->setupFlags, kzstdgpu_SetupFlags_HasFrameInfoConstants))
    {
        // Caller-supplied counts are exact.
        return 1;
    }
    return zstdgpu_HasFlag(req->setupFlags, kzstdgpu_SetupFlags_AllowEstimatedBlocks) ? 1u : 0u;
}

#define ZSTDGPU_REJECT_UNSOUND_BLOCK_COUNTS(req)                                                        \
    if (!zstdgpu_IsBlockCountSourceSound(req))                                                          \
    {                                                                                                   \
        ZSTDGPU_ASSERT(!"zstdgpu: single submission without caller-supplied block counts. The block "    \
                        "count estimate is NOT a bound; when content exceeds it every frame of the "     \
                        "batch fails with BlockCountExceeded. Call zstdgpu_SetupFrameInfoConstants with "\
                        "exact counts from zstdgpu_CountFramesAndBlocks, or, if the compressed bytes "   \
                        "are GPU-resident and cannot be pre-scanned, opt in explicitly with "            \
                        "zstdgpu_SetupAllowEstimatedBlockCounts.");                                      \
        return ZSTDGPU_ENUM_CONST(StatusInvalidArgument);                                                \
    }

/**
 *  Provable upper bound on the number of sequences a batch can contain, derived purely from the
 *  decompressed size.
 *
 *  Every sequence emits at least `kzstdgpu_MinMatchLength` (3) output bytes (a match is never
 *  shorter than the zstd minimum match). Therefore, for any block with regenerated size S:
 *
 *      litRegenSize + 3 * nseq  <=  S
 *
 *  so nseq <= S/3, and summing over every block in the batch gives nseq_total <= dstBytes/3
 *  INDEPENDENTLY of how the batch happens to be divided into blocks. This is what makes the bound
 *  hold for adversarial content, which the previous `size >> 3` estimate did not: real content
 *  exceeds that estimate, and because the single-submission path enforces its limits with GPU
 *  predication, exceeding it silently skipped the predicated work and produced WRONG OUTPUT WITH A
 *  SUCCESS EXIT CODE.
 *
 *  The bound is tight: content made almost entirely of minimum-length matches approaches it.
 */
static uint32_t zstdgpu_OutputSizeToSequenceCount(uint32_t size)
{
    return size / kzstdgpu_MinMatchLength;
}


/**
 *  A partial decode's literal and sequence counts and arena size, derived from its output budget. The resumed
 *  frame and the whole frames decode at most their share of the budget. The last frame's blocks are chosen
 *  until a lower bound on their output (literals + 3 bytes per sequence) reaches its share, so they can exceed
 *  it by at most one block's lower bound, and one block's lower bound is at most 128 KiB. The same joint bound
 *  as whole-request sizing then applies to `budget + 128 KiB`.
 */
static void zstdgpu_PartialDecodeLitSeqCountsForBudget(uint32_t *outCntLit, uint32_t *outCntSeq, uint32_t *outArenaBytes, uint32_t outputBudgetBytes)
{
    const uint64_t bytes64 = (uint64_t)outputBudgetBytes + (uint64_t)kzstdgpu_MaxCount_LiteralBytes;
    const uint32_t bytes = bytes64 > 0xffffffffull ? 0xffffffffu : (uint32_t)bytes64;
    *outCntLit = zstdgpu_MaxU32(bytes, kzstdgpu_MinCount_UncompressedLitBytes);
    *outCntSeq = zstdgpu_MaxU32(zstdgpu_OutputSizeToSequenceCount(bytes), kzstdgpu_MinCount_UncompressedSeqElems);
    *outArenaBytes = zstdgpu_DecompressedSizeToArenaByteCount(bytes);
}

static void zstdgpu_PartialDecodeLitSeqCounts(uint32_t *outCntLit, uint32_t *outCntSeq, uint32_t *outArenaBytes, const zstdgpu_PerRequestContextImpl *req)
{
    zstdgpu_PartialDecodeLitSeqCountsForBudget(outCntLit, outCntSeq, outArenaBytes, req->partialOutputBudget);
}

/**
 *  The limits the stage count checks compare against. A partial decode uses its own (block slots and
 *  budget-derived counts) and leaves the constants the caller set for whole-frame requests untouched, so
 *  detaching it restores them. Stage 0's check runs before staged submission sizes stage 1, so the partial
 *  limits cannot wait for sizing.
 */
static void zstdgpu_GetCountLimits(uint32_t *outRaw, uint32_t *outRle, uint32_t *outCmp, uint32_t *outLit, uint32_t *outSeq, const zstdgpu_PerRequestContextImpl *req)
{
    if (0 != req->partialFlags)
    {
        uint32_t arenaBytes = 0;
        *outRaw = *outRle = *outCmp = req->partialBlockSlots;
        zstdgpu_PartialDecodeLitSeqCounts(outLit, outSeq, &arenaBytes, req);
    }
    else
    {
        *outRaw = req->zstdRawBlockCountMax;
        *outRle = req->zstdRleBlockCountMax;
        *outCmp = req->zstdCmpBlockCountMax;
        *outLit = req->zstdUncompressedLitByteCountMax;
        *outSeq = req->zstdUncompressedSeqElemCountMax;
    }
}

// Literal bytes can only come from compressed blocks, so a literal limit without a compressed-block limit is a
// configuration error.
static bool zstdgpu_CountLimitsAreConsistent(const zstdgpu_PerRequestContextImpl *req)
{
    uint32_t limRaw, limRle, limCmp, limLit, limSeq;
    zstdgpu_GetCountLimits(&limRaw, &limRle, &limCmp, &limLit, &limSeq, req);
    return 0 == limLit || limCmp > 0;
}

static void zstdgpu_RecomputeAndRetrieveFrameInfoConstants(uint32_t *outCntRaw, uint32_t *outCntRle, uint32_t *outCntCmp, zstdgpu_PerRequestContext req)
{
    uint32_t cntRaw, cntRle, cntCmp;
    if (0 != req->partialFlags)
    {
        // Every block type may take every slot.
        cntRaw = cntRle = cntCmp = req->partialBlockSlots;
    }
    else if (zstdgpu_HasFlag(req->setupFlags, kzstdgpu_SetupFlags_HasFrameInfoConstants))
    {
        ZSTDGPU_ASSERT(req->zstdRawBlockCountMax >= kzstdgpu_MinCount_Blocks);
        ZSTDGPU_ASSERT(req->zstdRleBlockCountMax >= kzstdgpu_MinCount_Blocks);
        ZSTDGPU_ASSERT(req->zstdCmpBlockCountMax >= kzstdgpu_MinCount_Blocks);

        cntRaw = req->zstdRawBlockCountMax;
        cntRle = req->zstdRleBlockCountMax;
        cntCmp = req->zstdCmpBlockCountMax;
    }
    else
    {
        if (zstdgpu_HasFlag(req->setupFlags, kzstdgpu_SetupFlags_HasSingleSubmission))
        {
            // NOTE: This is an ESTIMATE and is NOT sound -- block count cannot be bounded by the
            // decompressed size (see `zstdgpu_OutputSizeToBlockCount`). Reaching this line at all
            // means the caller explicitly opted in via `zstdgpu_SetupAllowEstimatedBlockCounts`;
            // the sizing entry points otherwise refuse the configuration outright (see
            // `zstdgpu_IsBlockCountSourceSound`). If the estimate is exceeded the stage count checks
            // fire, the predicated work is skipped and every frame of the batch reports
            // `kzstdgpu_FrameStatus_BlockCountExceeded`. That is why this path has to be opted into
            // rather than defaulted to.
            cntRle = cntRaw = cntCmp = zstdgpu_OutputSizeToBlockCount(req->zstdUncompressedFramesByteCount);
        }
        else
        {
            #define CNTRS(name) req->resData.gpu2Cpu.CountersCpu->name
            cntRaw = CNTRS(Blocks_RAW);
            cntRle = CNTRS(Blocks_RLE);
            cntCmp = CNTRS(Blocks_CMP);
            #undef CNTRS
        }
        // NOTE(pamartis): we clamp constants to `kzstdgpu_MinCount_Blocks` to make sure buffers are always allocated
        // and are never `NULL` so submission code doesn't need to check for NULL.
        // We do "Max" counts adjustment here and not on per-buffer level because doing this
        // per-buffer would be prone to errors when adding new buffers/changing between SoA/AoS / etc.
        cntRaw = zstdgpu_MaxU32(cntRaw, kzstdgpu_MinCount_Blocks);
        cntRle = zstdgpu_MaxU32(cntRle, kzstdgpu_MinCount_Blocks);
        cntCmp = zstdgpu_MaxU32(cntCmp, kzstdgpu_MinCount_Blocks);

        req->zstdRawBlockCountMax = cntRaw;
        req->zstdRleBlockCountMax = cntRle;
        req->zstdCmpBlockCountMax = cntCmp;
    }

    ZSTDGPU_ASSERT(0 != cntRaw + cntRle + cntCmp);

    *outCntRaw = cntRaw;
    *outCntRle = cntRle;
    *outCntCmp = cntCmp;
}

static void zstdgpu_RecomputeAndRetrieveBlockInfoConstants(uint32_t *outCntLit, uint32_t *outCntSeq, uint32_t *outArenaBytes, zstdgpu_PerRequestContext req)
{
    uint32_t cntLit, cntSeq;
    uint32_t arenaBytes = 0;
    if (0 != req->partialFlags)
    {
        // A partial decode is sized from its output budget, not from the frames' full sizes.
        zstdgpu_PartialDecodeLitSeqCounts(&cntLit, &cntSeq, &arenaBytes, req);
    }
    else if (zstdgpu_HasFlag(req->setupFlags, kzstdgpu_SetupFlags_HasBlockInfoConstants))
    {
        ZSTDGPU_ASSERT(req->zstdUncompressedLitByteCountMax >= kzstdgpu_MinCount_UncompressedLitBytes);
        ZSTDGPU_ASSERT(req->zstdUncompressedSeqElemCountMax >= kzstdgpu_MinCount_UncompressedSeqElems);

        cntLit = req->zstdUncompressedLitByteCountMax;
        cntSeq = req->zstdUncompressedSeqElemCountMax;

        // Caller-supplied counts are exact, so the arena is sized exactly to them.
        arenaBytes = 0;
    }
    else
    {
        if (zstdgpu_HasFlag(req->setupFlags, kzstdgpu_SetupFlags_HasSingleSubmission))
        {
            // Both of these are provable upper bounds derived purely from the decompressed size,
            // not estimates:
            //   - literals: a decompressed literal byte is an output byte, so litBytes <= dstBytes.
            //     (Only huffman-coded literal sections land in scratch; RAW/RLE literal sections are
            //      read in place from the compressed buffer, so this is slack, never a shortfall.)
            //   - sequences: every sequence emits >= 3 output bytes, so nseq <= dstBytes/3.
            // Because the single-submission path cannot read counters back from the GPU, an
            // underestimate here is not recoverable within the request -- the predicated work is
            // skipped and every frame fails with ScratchExceeded. These must remain bounds.
            cntLit = req->zstdUncompressedFramesByteCount;
            cntSeq = zstdgpu_OutputSizeToSequenceCount(req->zstdUncompressedFramesByteCount);

            // These two maxima are each individually provable, but they are NOT simultaneously
            // achievable, so the arena is sized from the joint bound rather than from their sum.
            // Consequence: neither count-vs-max check alone guards the arena any more -- the
            // occupancy check in `ZstdGpuUpdateDispatchArgs.hlsl` does. See
            // `zstdgpu_DecompressedSizeToArenaByteCount`.
            arenaBytes = zstdgpu_DecompressedSizeToArenaByteCount(req->zstdUncompressedFramesByteCount);
        }
        else
        {
            // NOTE(pamartis): this path is only triggered by multi-stage submission.
            // Block info constants are read back from GPU from previous stage.
            #define CNTRS(name) req->resData.gpu2Cpu.CountersCpu->name
            cntLit = CNTRS(HUF_Streams_DecodedBytes);
            cntSeq = CNTRS(Seq_Streams_DecodedItems);
            #undef CNTRS
        }

        // NOTE(pamartis): we clamp constants to `kzstdgpu_MinCount_Uncompressed{LitBytes,SeqElems}`
        // to make sure buffers are always allocated and are never `NULL` so submission code doesn't need to check for
        // NULL. We do "Max" counts adjustment here and not on per-buffer level because doing so per-buffer would be
        // prone to errors when adding new buffers/changing between SoA/AoS / etc.
        cntLit = zstdgpu_MaxU32(cntLit, kzstdgpu_MinCount_UncompressedLitBytes);
        cntSeq = zstdgpu_MaxU32(cntSeq, kzstdgpu_MinCount_UncompressedSeqElems);

        req->zstdUncompressedLitByteCountMax = cntLit;
        req->zstdUncompressedSeqElemCountMax = cntSeq;
    }
    *outCntSeq = cntSeq;
    *outCntLit = cntLit;
    *outArenaBytes = arenaBytes;
}

ZSTDGPU_ENUM(Status) zstdgpu_GetGpuMemoryRequirement(uint64_t *outDefaultHeapByteCount, uint64_t *outUploadHeapByteCount, uint64_t *outReadbackHeapByteCount, uint32_t *outShaderVisibleDescriptorCount, zstdgpu_PerRequestContext req, uint32_t stageIndex)
{
    uint32_t proceed = 1;
    uint32_t stageCount = ZSTDGPU_ENUM_CONST(ResourceAllocation_StageCount);

    proceed = proceed && (NULL != outDefaultHeapByteCount);
    proceed = proceed && (NULL != outUploadHeapByteCount);
    proceed = proceed && (NULL != outReadbackHeapByteCount);
    proceed = proceed && (NULL != outShaderVisibleDescriptorCount);
    proceed = proceed && (stageIndex < stageCount) && stageIndex < ZSTDGPU_ENUM_CONST(ResourceAllocation_StageCount);
    proceed = proceed && (req->thisMemoryBlock == (void *)req);
    proceed = proceed && (req->zstdFrameCount > 0);
    proceed = proceed && (req->zstdCompressedFramesByteCount > 0);
    proceed = proceed && (req->zstdUncompressedFrameCount == req->zstdFrameCount);
    proceed = proceed && (req->zstdUncompressedFramesByteCount > 0);
    ZSTDGPU_ASSERT(proceed > 0);

    if (proceed)
    {
        // Refuse before anything is sized: sizing mutates the request (estimated block maxima, resInfo).
        ZSTDGPU_REJECT_UNSOUND_BLOCK_COUNTS(req);

        if (zstdgpu_AreReadbackCountersMissing(req, stageIndex))
        {
            return ZSTDGPU_ENUM_CONST(StatusResourceCreationFailed);
        }

        if (stageIndex == 0)
        {
            zstdgpu_ResourceInfo_Stage_0_Init(&req->resInfo, req->zstdFrameCount, req->zstdCompressedFramesByteCount, zstdgpu_HasFlag(req->setupFlags, kzstdgpu_SetupFlags_InputsGpuMemory) ? 1u : 0u);
        }
        else if (stageIndex == 1)
        {
            uint32_t cntRaw, cntRle, cntCmp;
            zstdgpu_RecomputeAndRetrieveFrameInfoConstants(&cntRaw, &cntRle, &cntCmp, req);
            zstdgpu_ResourceInfo_Stage_1_Init(&req->resInfo, cntRaw, cntRle, cntCmp, zstdgpu_GetBatchFseArenaStreamCapacity(req));

        }
        else if (stageIndex == 2)
        {
            uint32_t cntLit, cntSeq, arenaBytes;
            zstdgpu_RecomputeAndRetrieveBlockInfoConstants(&cntLit, &cntSeq, &arenaBytes, req);
            zstdgpu_ResourceInfo_Stage_2_Init(&req->resInfo, cntLit, cntSeq, arenaBytes, req->zstdUncompressedFramesByteCount, req->zstdUncompressedFrameCount);
        }

        // Two distinct reasons this check must stay.
        //
        // 1. It is the backstop for the saturating arena bound. `zstdgpu_DecompressedSizeToArenaByteCount`
        //    computes `(R/3) * decompressedBytes` in 64 bits and clamps to UINT32_MAX rather than
        //    wrapping, which turns an impossible request into a merely enormous one. This check is
        //    what then rejects it. Remove this and saturation undersizes the arena.
        // 2. Single submission cannot read counters back from the GPU, so it sizes scratch from
        //    bounds rather than from observed counts. Those bounds are proportional to the
        //    decompressed size, so a large enough batch can still out-ask any heap.
        //
        // Reporting it here, where we still know WHY the requirement is large, beats letting it
        // surface later as an opaque E_INVALIDARG out of CreateHeap.
        //
        // (This was originally a stopgap justified by literals and sequences being sized
        //  separately, at `1 + R/3` times the decompressed size for an R-byte sequence record. The
        //  merged arena, at `R/3`, removed that justification -- but not reason 1.)
        if (req->resInfo.gpuOnly_ByteCount[stageIndex] >= kzstdgpu_MaxScratchHeapByteCount)
        {
            ZSTDGPU_ASSERT(!"zstdgpu: scratch requirement exceeds the maximum supported heap size. "
                            "Reduce the batch size (fewer frames per request), or use staged "
                            "submission so scratch can be sized from actual GPU counters.");
            return ZSTDGPU_ENUM_CONST(StatusInvalidArgument);
        }

        *outDefaultHeapByteCount            = req->resInfo.gpuOnly_ByteCount[stageIndex];
        *outUploadHeapByteCount             = req->resInfo.cpu2Gpu_ByteCount[stageIndex];
        *outReadbackHeapByteCount           = req->resInfo.gpu2Cpu_ByteCount[stageIndex];
        *outShaderVisibleDescriptorCount    = zstdgpu_Count_SRTs_Stage(stageIndex);

        return ZSTDGPU_ENUM_CONST(StatusSuccess);
    }
    return ZSTDGPU_ENUM_CONST(StatusInvalidArgument);
}

static void zstdgpu_GetAllStageGpuMemoryRequirementInternal(uint64_t *outDefaultHeapByteCount,
                                                            uint64_t *outUploadHeapByteCount,
                                                            uint64_t *outReadbackHeapByteCount,
                                                            zstdgpu_PerRequestContext req)
{
    uint32_t cntRaw, cntRle, cntCmp, cntLit, cntSeq, arenaBytes;
    zstdgpu_ResourceInfo_Stage_0_Init(&req->resInfo, req->zstdFrameCount, req->zstdCompressedFramesByteCount, zstdgpu_HasFlag(req->setupFlags, kzstdgpu_SetupFlags_InputsGpuMemory) ? 1u : 0u);

    zstdgpu_RecomputeAndRetrieveFrameInfoConstants(&cntRaw, &cntRle, &cntCmp, req);
    zstdgpu_ResourceInfo_Stage_1_Init(&req->resInfo, cntRaw, cntRle, cntCmp, zstdgpu_GetBatchFseArenaStreamCapacity(req));

    zstdgpu_RecomputeAndRetrieveBlockInfoConstants(&cntLit, &cntSeq, &arenaBytes, req);
    zstdgpu_ResourceInfo_Stage_2_Init(&req->resInfo, cntLit, cntSeq, arenaBytes, req->zstdUncompressedFramesByteCount, req->zstdUncompressedFrameCount);

    *outDefaultHeapByteCount    = req->resInfo.gpuOnly_ByteCount[0]
                                + req->resInfo.gpuOnly_ByteCount[1]
                                + req->resInfo.gpuOnly_ByteCount[2];

    *outUploadHeapByteCount     = req->resInfo.cpu2Gpu_ByteCount[0]
                                + req->resInfo.cpu2Gpu_ByteCount[1]
                                + req->resInfo.cpu2Gpu_ByteCount[2];

    *outReadbackHeapByteCount   = req->resInfo.gpu2Cpu_ByteCount[0]
                                + req->resInfo.gpu2Cpu_ByteCount[1]
                                + req->resInfo.gpu2Cpu_ByteCount[2];
}

ZSTDGPU_ENUM(Status) zstdgpu_GetAllStageGpuMemoryRequirement(uint64_t *outDefaultHeapByteCount,
                                                             uint64_t *outUploadHeapByteCount,
                                                             uint64_t *outReadbackHeapByteCount,
                                                             uint32_t *outShaderVisibleDescriptorCount,
                                                             zstdgpu_PerRequestContext req)
{
    uint32_t proceed = 1;

    proceed = proceed && (NULL != outDefaultHeapByteCount);
    proceed = proceed && (NULL != outUploadHeapByteCount);
    proceed = proceed && (NULL != outReadbackHeapByteCount);
    proceed = proceed && (NULL != outShaderVisibleDescriptorCount);
    proceed = proceed && (NULL != req);
    proceed = proceed && (req->thisMemoryBlock == (void *)req);
    proceed = proceed && (req->zstdFrameCount > 0);
    proceed = proceed && (req->zstdCompressedFramesByteCount > 0);
    proceed = proceed && (req->zstdUncompressedFrameCount == req->zstdFrameCount);
    proceed = proceed && (req->zstdUncompressedFramesByteCount > 0);
    proceed = proceed && (0 == zstdgpu_IsAnyStageReadbackRequired(req));
    ZSTDGPU_ASSERT(proceed > 0);

    if (proceed)
    {
        // Refuse before anything is sized: sizing mutates the request (estimated block maxima, resInfo).
        ZSTDGPU_REJECT_UNSOUND_BLOCK_COUNTS(req);

        zstdgpu_GetAllStageGpuMemoryRequirementInternal(outDefaultHeapByteCount, outUploadHeapByteCount, outReadbackHeapByteCount, req);

        // See the matching check in `zstdgpu_GetGpuMemoryRequirement` for why this must stay: it is
        // both the report path for an oversized batch AND the backstop that makes the saturating
        // arena bound safe.
        if (*outDefaultHeapByteCount >= kzstdgpu_MaxScratchHeapByteCount)
        {
            ZSTDGPU_ASSERT(!"zstdgpu: single-submission scratch requirement exceeds the maximum "
                            "supported heap size. Reduce the batch size (fewer frames per request), "
                            "or use staged submission so scratch can be sized from actual GPU counters.");
            return ZSTDGPU_ENUM_CONST(StatusInvalidArgument);
        }

        *outShaderVisibleDescriptorCount    = zstdgpu_Count_SRTs_Stage(0)
                                            + zstdgpu_Count_SRTs_Stage(1)
                                            + zstdgpu_Count_SRTs_Stage(2);

        return ZSTDGPU_ENUM_CONST(StatusSuccess);
    }
    return ZSTDGPU_ENUM_CONST(StatusInvalidArgument);
}

static void zstdgpu_SubmitStage0(zstdgpu_PerRequestContext inPerRequestContext, ID3D12GraphicsCommandList *cmdList);
static void zstdgpu_SubmitStage1(zstdgpu_PerRequestContext inPerRequestContext, ID3D12GraphicsCommandList *cmdList);
static void zstdgpu_SubmitStage2(zstdgpu_PerRequestContext inPerRequestContext, ID3D12GraphicsCommandList *cmdList);

ZSTDGPU_ENUM(Status) zstdgpu_SubmitWithExternalMemory(zstdgpu_PerRequestContext req,
                                                uint32_t stageIndex,
                                                struct ID3D12GraphicsCommandList *cmdList,
                                                struct ID3D12Heap *defaultHeap,
                                                uint64_t defaultHeapOffsetInBytes,
                                                struct ID3D12Heap *uploadHeap,
                                                uint64_t uploadHeapOffsetInBytes,
                                                struct ID3D12Heap *readbackHeap,
                                                uint64_t readbackHeap_OffsetInBytes,
                                                struct ID3D12DescriptorHeap *shaderVisibleHeap,
                                                uint32_t shaderVisibileHeapOffsetInDescriptors)
{
    uint32_t proceed = 1;
    uint32_t stageCount = ZSTDGPU_ENUM_CONST(ResourceAllocation_StageCount);
    uint64_t defaultHeapMemReq = 0;
    uint64_t uploadHeapMemReq = 0;
    uint64_t readbackHeapMemReq = 0;
    uint32_t shaderVisibleHeapDscCount = 0;
    ZSTDGPU_ENUM(Status) memReqStatus = zstdgpu_GetGpuMemoryRequirement(&defaultHeapMemReq, &uploadHeapMemReq, &readbackHeapMemReq, &shaderVisibleHeapDscCount, req, stageIndex);
    if (ZSTDGPU_ENUM_CONST(StatusResourceCreationFailed) == memReqStatus)
    {
        return memReqStatus;
    }
    proceed = ZSTDGPU_ENUM_CONST(StatusSuccess) == memReqStatus;
    proceed = proceed && (req->thisMemoryBlock == (void *)req);
    proceed = proceed && (req->zstdFrameCount > 0);
    proceed = proceed && (req->zstdCompressedFramesByteCount > 0);
    proceed = proceed && (req->zstdUncompressedFrameCount == req->zstdFrameCount);
    proceed = proceed && (req->zstdUncompressedFramesByteCount > 0);
    proceed = proceed && (stageIndex < stageCount);
    proceed = proceed && (NULL != cmdList);
    proceed = proceed && (NULL != defaultHeap || 0 == defaultHeapMemReq);
    proceed = proceed && (NULL != uploadHeap || 0 == uploadHeapMemReq);
    proceed = proceed && (NULL != readbackHeap || 0 == readbackHeapMemReq);
    proceed = proceed && (NULL != shaderVisibleHeap || 0 == shaderVisibleHeapDscCount);
    ZSTDGPU_ASSERT(proceed > 0);

    if (proceed)
    {
        if (stageIndex == 2)
        {
            ZSTDGPU_ASSERT(zstdgpu_CountLimitsAreConsistent(req));
        }

        zstdgpu_ResourceDataGpu_Term(&req->resData, stageIndex);

        if (NULL != defaultHeap)
            defaultHeap->AddRef();

        if (NULL != uploadHeap)
            uploadHeap->AddRef();

        if (NULL != readbackHeap)
            readbackHeap->AddRef();

        req->resData.gpuOnly_Heap[stageIndex] = defaultHeap;
        req->resData.gpuOnly_HeapOffset[stageIndex] = defaultHeapOffsetInBytes;

        req->resData.cpu2Gpu_Heap[stageIndex] = uploadHeap;
        req->resData.cpu2Gpu_HeapOffset[stageIndex] = uploadHeapOffsetInBytes;

        req->resData.gpu2Cpu_Heap[stageIndex] = readbackHeap;
        req->resData.gpu2Cpu_HeapOffset[stageIndex] = readbackHeap_OffsetInBytes;

        if (!zstdgpu_ResourceDataGpu_Init(&req->resData, &req->resInfo, req->device, stageIndex))
        {
            zstdgpu_ResourceDataGpu_Term(&req->resData, stageIndex);
            return ZSTDGPU_ENUM_CONST(StatusResourceCreationFailed);
        }
        if (zstdgpu_HasFlag(req->setupFlags, kzstdgpu_SetupFlags_InputsGpuMemory) && stageIndex == 0u)
        {
            zstdgpu_ResourceDataGpu_ReInitInputExternal(&req->resData, req->compressedFramesData, req->compressedFramesRefs);
        }

        // Swap in the caller's external FrameStatus (this UAV persists across stage-0/1).
        if (stageIndex == 0u)
        {
            zstdgpu_ResourceDataGpu_ReInitFrameStatusExternal(&req->resData, req->frameStatus);
        }

        if (stageIndex == 2u)
        {
            zstdgpu_ResourceDataGpu_ReInitOutputsExternal(&req->resData, req->uncompressedFramesData, req->uncompressedFramesRefs);
        }

        // NOTE(pamartis): we need to do call upload callback right after initialising resources of stage == 0
        if (stageIndex == 0)
        {
            if (zstdgpu_HasFlag(req->setupFlags, kzstdgpu_SetupFlags_InputsCpuMemory))
            {
                req->uploadCallback(req->resData.cpu2Gpu.CompressedDataCpu, req->zstdCompressedFramesByteCount, req->resData.cpu2Gpu.FramesRefsCpu, req->zstdFrameCount, req->uploadUserdata);
            }
            memcpy(req->resData.cpu2Gpu.FseProbsDefaultCpu, kzstdgpuFseProbsDefault, sizeof(kzstdgpuFseProbsDefault));
        }

        D3D12AID_SAFE_RELEASE(req->srts.heap);
        req->srts.heap = shaderVisibleHeap;
        req->srts.heap->AddRef();
        req->srts.heapOffset = shaderVisibileHeapOffsetInDescriptors;
        zstdgpu_Srt_InitBindGroups_Stage(req->srts, req->device, req->resInfo, req->resData.gpuOnly, stageIndex);
        ZSTDGPU_ASSERT(req->srts.heapOffset - shaderVisibileHeapOffsetInDescriptors == zstdgpu_Count_SRTs_Stage(stageIndex));

        if (stageIndex == 0)
        {
            zstdgpu_SubmitStage0(req, cmdList);
        }
        else if (stageIndex == 1)
        {
            zstdgpu_SubmitStage1(req, cmdList);
        }
        else if (stageIndex == 2)
        {
            zstdgpu_SubmitStage2(req, cmdList);
        }

        return ZSTDGPU_ENUM_CONST(StatusSuccess);
    }
    return ZSTDGPU_ENUM_CONST(StatusInvalidArgument);
}

static void zstdgpu_RestoreTrackedStates(zstdgpu_PerRequestContextImpl *req, ID3D12GraphicsCommandList *cmdList);

/*
 *  Session: one decompression command list, one scratch region and one descriptor ring, reused by every batch
 *  (see `zstdgpu_CreateSessionContext`). Internally a session owns a per-request context whose scratch resources
 *  are placed once, at creation, and sized for a partial decode of `outputBudgetBytes`; every batch is recorded as
 *  a series of such partial requests over sub-ranges of the batch's frames.
 */
struct zstdgpu_SessionContextImpl
{
    void                           *thisMemoryBlock;
    zstdgpu_PerRequestContextImpl   req;

    ID3D12GraphicsCommandList      *cmdList;
    ID3D12Resource                 *zeros;                 // upload buffer of zeros that clears the resume record once
    uint32_t                        resumeRecordCleared;
    ID3D12DescriptorHeap           *descriptorHeap;
    uint32_t                        descriptorOffset;
    uint32_t                        descriptorsPerBatch;

    uint32_t                        outputBudgetBytes;
    uint32_t                        maxFramesPerBatch;
    uint32_t                        maxBatchesInFlight;
    uint32_t                        nextResumeTag;

    uint64_t                        nextBatchId;
    uint64_t                        retiredBatchId;
};

typedef struct zstdgpu_SessionSizing
{
    zstdgpu_ResourceInfo    resInfo;
    uint64_t                defaultHeapByteCount;   // all three stages plus the resume record
    uint64_t                uploadHeapByteCount;
    uint64_t                resumeRecordOffset;     // relative to the start of the session's default heap range
    uint64_t                zerosOffset;            // relative to the start of the session's upload heap range
    uint32_t                blockSlots;
    uint32_t                descriptorsPerBatch;
} zstdgpu_SessionSizing;

static uint32_t zstdgpu_SessionBlockSlotCount(uint32_t outputBudgetBytes, uint32_t maxFramesPerBatch, uint32_t blockSlotsPerMiB)
{
    // The default is `zstdgpu_PartialDecodeBlockSlotCount`'s allowance: one slot per frame, one per 8 KiB of output, and a
    // few for the resumed frame's re-parsed table-defining blocks and the block that crosses the limit.
    const uint64_t perMiB = (0 != blockSlotsPerMiB) ? blockSlotsPerMiB : 128u;
    const uint64_t slots = (uint64_t)maxFramesPerBatch + (((uint64_t)outputBudgetBytes * perMiB + (1u << 20) - 1u) >> 20) + 2u + 4u;
    return zstdgpu_MaxU32(slots > 0xffffffffull ? 0xffffffffu : (uint32_t)slots, kzstdgpu_MinCount_Blocks);
}

/*
 *  Buffer element counts and byte sizes are 32-bit and computed without overflow checks, so the per-frame and
 *  per-block inputs are capped where no count or byte size can wrap: the largest per-block buffer (a compressed block's
 *  full FSE tables) stays below 4 GiB at the slot cap. Anything larger is rejected by the scratch ceiling anyway.
 */
static const uint32_t kzstdgpu_SessionMaxFramesPerBatch = 1u << 20;
static const uint32_t kzstdgpu_SessionMaxBlockSlots     = 1u << 19;

// Whether every buffer's byte size equals its element count times its element size, i.e. no size wrapped.
static uint32_t zstdgpu_ResourceInfo_SizesAreExact(const zstdgpu_ResourceInfo *info)
{
    #define ZSTDGPU_BUFFER(type, name) \
        if ((uint64_t)info->name##_Count * sizeof(type) != (uint64_t)info->name##_ByteSize) return 0;
        ZSTDGPU_ALL_BUFFERS_LIST()
    #undef ZSTDGPU_BUFFER
    return 1;
}

// Sizes a session. Content-independent: depends only on the arguments and the adapter (FSE arena capacity).
static uint32_t zstdgpu_SessionComputeSizing(zstdgpu_SessionSizing *out, const zstdgpu_PersistentContextImpl *persistent, uint32_t outputBudgetBytes, uint32_t maxFramesPerBatch, uint32_t blockSlotsPerMiB)
{
    if (0 == outputBudgetBytes || outputBudgetBytes > kzstdgpu_MaxSessionOutputBudgetBytes)
        return 0;
    if (0 == maxFramesPerBatch || maxFramesPerBatch > kzstdgpu_SessionMaxFramesPerBatch)
        return 0;

    zstdgpu_ResourceInfo *info = &out->resInfo;
    zstdgpu_ResourceInfo_InitZero(info);
    info->gpu2CpuDisabled = 1;

    out->blockSlots = zstdgpu_SessionBlockSlotCount(outputBudgetBytes, maxFramesPerBatch, blockSlotsPerMiB);
    if (out->blockSlots > kzstdgpu_SessionMaxBlockSlots)
        return 0;

    uint32_t cntLit, cntSeq, arenaBytes;
    zstdgpu_PartialDecodeLitSeqCountsForBudget(&cntLit, &cntSeq, &arenaBytes, outputBudgetBytes);

    // The caller's buffers take no scratch; their views are sized per batch.
    zstdgpu_ResourceInfo_Stage_0_Init(info, maxFramesPerBatch, 4u, /* externalData */ 1u);
    zstdgpu_ResourceInfo_Stage_1_Init(info, out->blockSlots, out->blockSlots, out->blockSlots,
                                      zstdgpu_PartialFseArenaStreamCapacity(persistent->DecompressSequences_FseArenaStreamCapacity, out->blockSlots));
    zstdgpu_ResourceInfo_Stage_2_Init(info, cntLit, cntSeq, arenaBytes, 4u, maxFramesPerBatch);

    if (!zstdgpu_ResourceInfo_SizesAreExact(info))
        return 0;
    for (uint32_t stage = 0; stage < kzstdgpu_ResourceAllocation_StageCount; ++stage)
    {
        if (info->gpuOnly_ByteCount[stage] >= kzstdgpu_MaxScratchHeapByteCount)
            return 0;
    }

    out->resumeRecordOffset   = info->gpuOnly_ByteCount[0] + info->gpuOnly_ByteCount[1] + info->gpuOnly_ByteCount[2];
    out->defaultHeapByteCount = out->resumeRecordOffset + ZSTDGPU_ALIGN_DEFAULT(kzstdgpu_ResumeRecordDwordCount * sizeof(uint32_t));
    out->zerosOffset          = info->cpu2Gpu_ByteCount[0] + info->cpu2Gpu_ByteCount[1] + info->cpu2Gpu_ByteCount[2];
    out->uploadHeapByteCount  = out->zerosOffset + ZSTDGPU_ALIGN_DEFAULT(kzstdgpu_ResumeRecordDwordCount * sizeof(uint32_t));
    out->descriptorsPerBatch  = zstdgpu_Count_SRTs_Stage(0) + zstdgpu_Count_SRTs_Stage(1) + zstdgpu_Count_SRTs_Stage(2);
    return 1;
}

uint32_t zstdgpu_GetSessionContextRequiredMemorySizeInBytes(void)
{
    return sizeof(zstdgpu_SessionContextImpl);
}

ZSTDGPU_ENUM(Status) zstdgpu_GetSessionRequirement(uint64_t *outDefaultHeapByteCount,
                                                   uint64_t *outUploadHeapByteCount,
                                                   uint32_t *outShaderVisibleDescriptorCount,
                                                   uint32_t *outSessionMemorySizeInBytes,
                                                   zstdgpu_PersistentContext inPersistentContext,
                                                   uint32_t outputBudgetBytes,
                                                   uint32_t maxFramesPerBatch,
                                                   uint32_t blockSlotsPerMiB,
                                                   uint32_t maxBatchesInFlight)
{
    uint32_t proceed = 1;
    proceed = proceed && (NULL != outDefaultHeapByteCount);
    proceed = proceed && (NULL != outUploadHeapByteCount);
    proceed = proceed && (NULL != outShaderVisibleDescriptorCount);
    proceed = proceed && (NULL != inPersistentContext);
    proceed = proceed && (inPersistentContext->thisMemoryBlock == (void *)inPersistentContext);
    proceed = proceed && (maxBatchesInFlight > 0);

    zstdgpu_SessionSizing sizing = {};
    proceed = proceed && zstdgpu_SessionComputeSizing(&sizing, inPersistentContext, outputBudgetBytes, maxFramesPerBatch, blockSlotsPerMiB);
    proceed = proceed && ((uint64_t)sizing.descriptorsPerBatch * maxBatchesInFlight <= 0xffffffffull);
    ZSTDGPU_ASSERT(proceed > 0);

    if (proceed)
    {
        *outDefaultHeapByteCount = sizing.defaultHeapByteCount;
        *outUploadHeapByteCount = sizing.uploadHeapByteCount;
        *outShaderVisibleDescriptorCount = sizing.descriptorsPerBatch * maxBatchesInFlight;
        if (NULL != outSessionMemorySizeInBytes)
        {
            *outSessionMemorySizeInBytes = zstdgpu_GetSessionContextRequiredMemorySizeInBytes();
        }
        return ZSTDGPU_ENUM_CONST(StatusSuccess);
    }
    return ZSTDGPU_ENUM_CONST(StatusInvalidArgument);
}

ZSTDGPU_ENUM(Status) zstdgpu_GetSessionBudgetForScratch(uint32_t *outOutputBudgetBytes,
                                                        zstdgpu_PersistentContext inPersistentContext,
                                                        uint64_t defaultHeapByteCount,
                                                        uint32_t maxFramesPerBatch,
                                                        uint32_t blockSlotsPerMiB)
{
    uint32_t proceed = 1;
    proceed = proceed && (NULL != outOutputBudgetBytes);
    proceed = proceed && (NULL != inPersistentContext);
    proceed = proceed && (inPersistentContext->thisMemoryBlock == (void *)inPersistentContext);
    proceed = proceed && (maxFramesPerBatch > 0);
    ZSTDGPU_ASSERT(proceed > 0);

    if (proceed)
    {
        // The requirement grows monotonically with the budget, so the largest budget that fits is found by bisection.
        zstdgpu_SessionSizing sizing = {};
        uint32_t lo = 0;
        uint32_t hi = kzstdgpu_MaxSessionOutputBudgetBytes;
        while (lo < hi)
        {
            const uint32_t mid = lo + (hi - lo + 1u) / 2u;
            if (zstdgpu_SessionComputeSizing(&sizing, inPersistentContext, mid, maxFramesPerBatch, blockSlotsPerMiB) && sizing.defaultHeapByteCount <= defaultHeapByteCount)
                lo = mid;
            else
                hi = mid - 1u;
        }
        if (0 != lo)
        {
            *outOutputBudgetBytes = lo;
            return ZSTDGPU_ENUM_CONST(StatusSuccess);
        }
    }
    return ZSTDGPU_ENUM_CONST(StatusInvalidArgument);
}

static uint64_t zstdgpu_HeapByteCount(ID3D12Heap *heap)
{
    return heap->GetDesc().SizeInBytes;
}

// Whether `[offset, offset + size)` lies within `heap`, without forming `offset + size`, which can wrap.
static uint32_t zstdgpu_HeapRangeFits(ID3D12Heap *heap, uint64_t offset, uint64_t size)
{
    const uint64_t heapSize = zstdgpu_HeapByteCount(heap);
    return (offset <= heapSize && size <= heapSize - offset) ? 1u : 0u;
}

static uint64_t zstdgpu_BufferByteCount(ID3D12Resource *buffer)
{
    return buffer->GetDesc().Width;
}

ZSTDGPU_ENUM(Status) zstdgpu_CreateSessionContext(zstdgpu_SessionContext *outSession,
                                                  zstdgpu_PersistentContext inPersistentContext,
                                                  struct ID3D12GraphicsCommandList *cmdList,
                                                  struct ID3D12Heap *defaultHeap,
                                                  uint64_t defaultHeapOffsetInBytes,
                                                  struct ID3D12Heap *uploadHeap,
                                                  uint64_t uploadHeapOffsetInBytes,
                                                  struct ID3D12DescriptorHeap *shaderVisibleHeap,
                                                  uint32_t shaderVisibleHeapOffsetInDescriptors,
                                                  uint32_t outputBudgetBytes,
                                                  uint32_t maxFramesPerBatch,
                                                  uint32_t blockSlotsPerMiB,
                                                  uint32_t maxBatchesInFlight,
                                                  void *memoryBlock,
                                                  uint32_t memoryBlockSizeInBytes)
{
    uint32_t proceed = 1;
    proceed = proceed && (NULL != outSession);
    proceed = proceed && (NULL != inPersistentContext);
    proceed = proceed && (inPersistentContext->thisMemoryBlock == (void *)inPersistentContext);
    proceed = proceed && (NULL != cmdList);
    proceed = proceed && (NULL != defaultHeap);
    proceed = proceed && (NULL != shaderVisibleHeap);
    proceed = proceed && (maxBatchesInFlight > 0);
    proceed = proceed && (NULL != memoryBlock);
    proceed = proceed && (memoryBlockSizeInBytes >= zstdgpu_GetSessionContextRequiredMemorySizeInBytes());
    proceed = proceed && ZSTDGPU_IS_DEFAULT_ALIGNED(defaultHeapOffsetInBytes);
    proceed = proceed && ZSTDGPU_IS_DEFAULT_ALIGNED(uploadHeapOffsetInBytes);

    zstdgpu_SessionSizing sizing = {};
    proceed = proceed && zstdgpu_SessionComputeSizing(&sizing, inPersistentContext, outputBudgetBytes, maxFramesPerBatch, blockSlotsPerMiB);
    proceed = proceed && (NULL != uploadHeap);
    proceed = proceed && zstdgpu_HeapRangeFits(defaultHeap, defaultHeapOffsetInBytes, sizing.defaultHeapByteCount);
    proceed = proceed && zstdgpu_HeapRangeFits(uploadHeap, uploadHeapOffsetInBytes, sizing.uploadHeapByteCount);
    if (proceed)
    {
        const D3D12_DESCRIPTOR_HEAP_DESC heapDesc = shaderVisibleHeap->GetDesc();
        proceed = proceed && (D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV == heapDesc.Type);
        proceed = proceed && (0 != (heapDesc.Flags & D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE));
        proceed = proceed && ((uint64_t)shaderVisibleHeapOffsetInDescriptors + (uint64_t)sizing.descriptorsPerBatch * maxBatchesInFlight <= heapDesc.NumDescriptors);
    }
    ZSTDGPU_ASSERT(proceed > 0);
    if (!proceed)
    {
        return ZSTDGPU_ENUM_CONST(StatusInvalidArgument);
    }

    zstdgpu_SessionContextImpl *session = (zstdgpu_SessionContextImpl *)memoryBlock;
    zstdgpu_PerRequestContext req = NULL;
    if (ZSTDGPU_ENUM_CONST(StatusSuccess) != zstdgpu_CreatePerRequestContext(&req, inPersistentContext, &session->req, sizeof(session->req)))
    {
        return ZSTDGPU_ENUM_CONST(StatusInvalidArgument);
    }

    req->setupFlags = kzstdgpu_SetupFlags_InputsGpuMemory | kzstdgpu_SetupFlags_HasSingleSubmission;
    req->partialOutputBudget = outputBudgetBytes;
    req->partialBlockSlots = sizing.blockSlots;
    req->partialFlags = kzstdgpu_PartialDecodeFlag_LastFramePartial | kzstdgpu_PartialDecodeFlag_KeepResumedStatus;
    req->trackStates = 1;
    req->resInfo = sizing.resInfo;

    uint64_t defaultOffs = defaultHeapOffsetInBytes;
    uint64_t uploadOffs = uploadHeapOffsetInBytes;
    for (uint32_t stage = 0; stage < kzstdgpu_ResourceAllocation_StageCount; ++stage)
    {
        defaultHeap->AddRef();
        req->resData.gpuOnly_Heap[stage] = defaultHeap;
        req->resData.gpuOnly_HeapOffset[stage] = defaultOffs;
        defaultOffs += req->resInfo.gpuOnly_ByteCount[stage];

        uploadHeap->AddRef();
        req->resData.cpu2Gpu_Heap[stage] = uploadHeap;
        req->resData.cpu2Gpu_HeapOffset[stage] = uploadOffs;
        uploadOffs += req->resInfo.cpu2Gpu_ByteCount[stage];
    }

    uint32_t success = 1;
    for (uint32_t stage = 0; stage < kzstdgpu_ResourceAllocation_StageCount; ++stage)
    {
        success = success && zstdgpu_ResourceDataGpu_Init(&req->resData, &req->resInfo, req->device, stage);
    }

    if (success)
    {
        D3D12_RESOURCE_DESC bufDesc;
        d3d12aid_Resource_InitAsBuffer(&bufDesc, kzstdgpu_ResumeRecordDwordCount * sizeof(uint32_t));
        bufDesc.Flags = D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;
        req->resumeRecord = d3d12aid_Resource_CreatePlaced(req->device, defaultHeap, defaultHeapOffsetInBytes + sizing.resumeRecordOffset, &bufDesc, D3D12_RESOURCE_STATE_COMMON);
        success = NULL != req->resumeRecord;
        if (success)
        {
            req->resumeRecord->SetName(L"ResumeRecord_Session");
        }
    }

    ID3D12Resource *zeros = NULL;
    if (success)
    {
        D3D12_RESOURCE_DESC bufDesc;
        d3d12aid_Resource_InitAsBuffer(&bufDesc, kzstdgpu_ResumeRecordDwordCount * sizeof(uint32_t));
        zeros = d3d12aid_Resource_CreatePlaced(req->device, uploadHeap, uploadHeapOffsetInBytes + sizing.zerosOffset, &bufDesc, D3D12_RESOURCE_STATE_GENERIC_READ);
        void *mapped = (NULL != zeros) ? d3d12aid_Resource_MapWrite(zeros) : NULL;
        success = NULL != mapped;
        if (success)
        {
            memset(mapped, 0, kzstdgpu_ResumeRecordDwordCount * sizeof(uint32_t));
            zeros->SetName(L"Zeros_Session");
        }
    }

    if (!success)
    {
        D3D12AID_SAFE_RELEASE(zeros);
        zstdgpu_DestroyPerRequestContext(NULL, NULL, req);
        return ZSTDGPU_ENUM_CONST(StatusResourceCreationFailed);
    }

    memcpy(req->resData.cpu2Gpu.FseProbsDefaultCpu, kzstdgpuFseProbsDefault, sizeof(kzstdgpuFseProbsDefault));

    session->thisMemoryBlock = memoryBlock;
    session->cmdList = cmdList;
    session->cmdList->AddRef();
    session->zeros = zeros;
    session->resumeRecordCleared = 0;
    session->descriptorHeap = shaderVisibleHeap;
    session->descriptorHeap->AddRef();
    session->descriptorOffset = shaderVisibleHeapOffsetInDescriptors;
    session->descriptorsPerBatch = sizing.descriptorsPerBatch;
    session->outputBudgetBytes = outputBudgetBytes;
    session->maxFramesPerBatch = maxFramesPerBatch;
    session->maxBatchesInFlight = maxBatchesInFlight;
    session->nextResumeTag = 1;
    session->nextBatchId = 1;
    session->retiredBatchId = 0;

    *outSession = session;
    return ZSTDGPU_ENUM_CONST(StatusSuccess);
}

ZSTDGPU_ENUM(Status) zstdgpu_DestroySessionContext(void **outMemoryBlock, uint32_t *outMemoryBlockSizeInBytes, zstdgpu_SessionContext inSession)
{
    const uint32_t proceed = (NULL != inSession) && (inSession->thisMemoryBlock == (void *)inSession);
    ZSTDGPU_ASSERT(proceed > 0);

    if (proceed)
    {
        zstdgpu_DestroyPerRequestContext(NULL, NULL, &inSession->req);
        D3D12AID_SAFE_RELEASE(inSession->zeros);
        D3D12AID_SAFE_RELEASE(inSession->cmdList);
        D3D12AID_SAFE_RELEASE(inSession->descriptorHeap);

        if (NULL != outMemoryBlock)
            *outMemoryBlock = inSession->thisMemoryBlock;

        if (NULL != outMemoryBlockSizeInBytes)
            *outMemoryBlockSizeInBytes = zstdgpu_GetSessionContextRequiredMemorySizeInBytes();

        inSession->thisMemoryBlock = NULL;
        return ZSTDGPU_ENUM_CONST(StatusSuccess);
    }
    return ZSTDGPU_ENUM_CONST(StatusInvalidArgument);
}

ZSTDGPU_ENUM(Status) zstdgpu_RetireSessionBatches(zstdgpu_SessionContext inSession, uint64_t completedBatchId)
{
    uint32_t proceed = 1;
    proceed = proceed && (NULL != inSession);
    proceed = proceed && (inSession->thisMemoryBlock == (void *)inSession);
    proceed = proceed && (completedBatchId < inSession->nextBatchId);
    ZSTDGPU_ASSERT(proceed > 0);

    if (proceed)
    {
        if (completedBatchId > inSession->retiredBatchId)
        {
            inSession->retiredBatchId = completedBatchId;
        }
        return ZSTDGPU_ENUM_CONST(StatusSuccess);
    }
    return ZSTDGPU_ENUM_CONST(StatusInvalidArgument);
}

static uint32_t zstdgpu_NextResumeTag(uint32_t tag)
{
    // 0 never names a valid record.
    return (0xffffffffu == tag) ? 1u : tag + 1u;
}

static void zstdgpu_SessionGlobalUavBarrier(ID3D12GraphicsCommandList *cmdList)
{
    D3D12_RESOURCE_BARRIER barrier;
    barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_UAV;
    barrier.Flags = D3D12_RESOURCE_BARRIER_FLAG_NONE;
    barrier.UAV.pResource = NULL;
    cmdList->ResourceBarrier(1, &barrier);
}

// Records one request of a batch: frames `[frameBase, frameBase + frameCount)`, the first resumed when `resumeFirstFrame`
// is non-zero, the last decoded up to `lastFrameLimit` bytes from its start.
static void zstdgpu_SessionRecordRequest(zstdgpu_SessionContextImpl *session, uint32_t frameBase, uint32_t frameCount, uint32_t resumeFirstFrame, uint32_t lastFrameLimit)
{
    zstdgpu_PerRequestContextImpl *req = &session->req;
    ID3D12GraphicsCommandList *cmdList = session->cmdList;

    const uint32_t tag = session->nextResumeTag;
    session->nextResumeTag = zstdgpu_NextResumeTag(tag);

    req->frameBase = frameBase;
    req->zstdFrameCount = frameCount;
    req->zstdUncompressedFrameCount = frameCount;
    req->partialFlags = kzstdgpu_PartialDecodeFlag_LastFramePartial
                      | kzstdgpu_PartialDecodeFlag_KeepResumedStatus
                      | ((0 != resumeFirstFrame) ? kzstdgpu_PartialDecodeFlag_ResumeFirstFrame : 0u);
    req->partialLastFrameLimit = lastFrameLimit;
    req->resumeTag = tag;
    req->resumeTagNext = session->nextResumeTag;

    // The previous request (of this batch or of an earlier one) wrote the same scratch, and its output is this
    // request's match history.
    zstdgpu_SessionGlobalUavBarrier(cmdList);

    zstdgpu_SubmitStage0(req, cmdList);
    zstdgpu_SubmitStage1(req, cmdList);
    zstdgpu_SubmitStage2(req, cmdList);

    zstdgpu_RestoreTrackedStates(req, cmdList);
}

ZSTDGPU_ENUM(Status) zstdgpu_SubmitAllStagesWithExternalMemory(uint64_t *outBatchId,
                                                               zstdgpu_SessionContext inSession,
                                                               struct ID3D12Resource *inFramesMemory,
                                                               uint32_t inFramesMemorySizeInBytes,
                                                               struct ID3D12Resource *inFrames,
                                                               uint32_t frameCount,
                                                               struct ID3D12Resource *outFramesMemory,
                                                               uint32_t outFramesMemorySizeInBytes,
                                                               struct ID3D12Resource *outFrames,
                                                               const zstdgpu_OffsetAndSize *outFramesCpu,
                                                               struct ID3D12Resource *frameStatus)
{
    uint32_t proceed = 1;
    proceed = proceed && (NULL != outBatchId);
    proceed = proceed && (NULL != inSession);
    proceed = proceed && (inSession->thisMemoryBlock == (void *)inSession);
    proceed = proceed && (frameCount > 0);
    proceed = proceed && (NULL != inSession && frameCount <= inSession->maxFramesPerBatch);
    proceed = proceed && (NULL != inFramesMemory && inFramesMemorySizeInBytes > 0);
    proceed = proceed && (NULL != inFrames);
    proceed = proceed && (NULL != outFramesMemory && outFramesMemorySizeInBytes > 0);
    proceed = proceed && (NULL != outFrames);
    proceed = proceed && (NULL != outFramesCpu);
    proceed = proceed && (NULL != frameStatus);
    // The views the library creates must lie within the caller's buffers.
    proceed = proceed && (zstdgpu_BufferByteCount(inFramesMemory) >= zstdgpu_AlignUp64(inFramesMemorySizeInBytes, 4));
    proceed = proceed && (zstdgpu_BufferByteCount(inFrames) >= (uint64_t)frameCount * sizeof(zstdgpu_OffsetAndSize));
    proceed = proceed && (zstdgpu_BufferByteCount(outFramesMemory) >= outFramesMemorySizeInBytes);
    proceed = proceed && (zstdgpu_BufferByteCount(outFrames) >= (uint64_t)frameCount * sizeof(zstdgpu_OffsetAndSize));
    proceed = proceed && (zstdgpu_BufferByteCount(frameStatus) >= (uint64_t)frameCount * sizeof(uint32_t));
    for (uint32_t i = 0; proceed && i < frameCount; ++i)
    {
        proceed = proceed && ((uint64_t)outFramesCpu[i].offs + outFramesCpu[i].size <= outFramesMemorySizeInBytes);
    }
    ZSTDGPU_ASSERT(proceed > 0);
    if (!proceed)
    {
        return ZSTDGPU_ENUM_CONST(StatusInvalidArgument);
    }

    // The CPU-written part of a batch (descriptors) lives in a ring of `maxBatchesInFlight` slots; refuse rather than
    // overwrite a slot the GPU may still read.
    if (inSession->nextBatchId - 1u - inSession->retiredBatchId >= inSession->maxBatchesInFlight)
    {
        return ZSTDGPU_ENUM_CONST(StatusBusy);
    }
    const uint32_t ringSlot = (uint32_t)((inSession->nextBatchId - 1u) % inSession->maxBatchesInFlight);

    zstdgpu_PerRequestContextImpl *req = &inSession->req;

    uint32_t stageCount = 0;
    ZSTDGPU_ENUM(Status) setupStatus = zstdgpu_SetupInputsAsFramesInGpuMemory(&stageCount, req, inFramesMemory, inFramesMemorySizeInBytes, inFrames, frameCount);
    if (ZSTDGPU_ENUM_CONST(StatusSuccess) == setupStatus)
    {
        setupStatus = zstdgpu_SetupOutputs(req, outFramesMemory, outFramesMemorySizeInBytes, outFrames, frameCount, frameStatus);
    }
    if (ZSTDGPU_ENUM_CONST(StatusSuccess) != setupStatus)
    {
        return setupStatus;
    }
    zstdgpu_ResourceDataGpu_ReInitInputExternal(&req->resData, inFramesMemory, inFrames);
    zstdgpu_ResourceDataGpu_ReInitOutputsExternal(&req->resData, outFramesMemory, outFrames);
    zstdgpu_ResourceDataGpu_ReInitFrameStatusExternal(&req->resData, frameStatus);

    // Views of the caller's buffers cover the whole batch; each request addresses its frames through `frameBase`.
    zstdgpu_ResourceInfo *info = &req->resInfo;
    info->CompressedData_Count          = (inFramesMemorySizeInBytes + 3u) / 4u;
    info->CompressedData_ByteSize       = info->CompressedData_Count * (uint32_t)sizeof(uint32_t);
    info->FramesRefs_Count              = frameCount;
    info->FramesRefs_ByteSize           = frameCount * (uint32_t)sizeof(zstdgpu_OffsetAndSize);
    info->FrameStatus_Count             = frameCount;
    info->FrameStatus_ByteSize          = frameCount * (uint32_t)sizeof(uint32_t);
    info->UnCompressedFramesData_Count  = outFramesMemorySizeInBytes;
    info->UnCompressedFramesData_ByteSize = outFramesMemorySizeInBytes;
    info->UnCompressedFramesRefs_Count  = frameCount;
    info->UnCompressedFramesRefs_ByteSize = frameCount * (uint32_t)sizeof(zstdgpu_OffsetAndSize);

    D3D12AID_SAFE_RELEASE(req->srts.heap);
    req->srts.heap = inSession->descriptorHeap;
    req->srts.heap->AddRef();
    const uint32_t descriptorStart = inSession->descriptorOffset + ringSlot * inSession->descriptorsPerBatch;
    req->srts.heapOffset = descriptorStart;
    zstdgpu_Srt_InitBindGroups_Stage0(req->srts, req->device, req->resInfo, req->resData.gpuOnly);
    zstdgpu_Srt_InitBindGroups_Stage1(req->srts, req->device, req->resInfo, req->resData.gpuOnly);
    zstdgpu_Srt_InitBindGroups_Stage2(req->srts, req->device, req->resInfo, req->resData.gpuOnly);
    ZSTDGPU_ASSERT(req->srts.heapOffset - descriptorStart == inSession->descriptorsPerBatch);

    // A resume record is valid only if it holds the tag the next request expects. Tags grow with every request, so a
    // stale record written by this session never matches; the record's initial contents are cleared once.
    if (0 == inSession->resumeRecordCleared)
    {
        ID3D12GraphicsCommandList *cmdList = inSession->cmdList;
        cmdList->CopyBufferRegion(req->resumeRecord, 0, inSession->zeros, 0, kzstdgpu_ResumeRecordDwordCount * sizeof(uint32_t));
        D3D12_RESOURCE_BARRIER barrier;
        d3d12aid_Resource_TransitionBarrier(&barrier, req->resumeRecord, D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
        cmdList->ResourceBarrier(1, &barrier);
        inSession->resumeRecordCleared = 1;
    }

    /*
     *  Plan the batch from the frames' output sizes alone. Each request takes at most `outputBudgetBytes` of output:
     *  whole frames while they fit, then the next frame up to the remaining budget. The following request resumes
     *  that frame. Every request takes at least one byte or one (empty) frame, so the plan terminates.
     */
    const uint32_t budget = inSession->outputBudgetBytes;
    uint32_t frame = 0;
    uint32_t frameOffset = 0;   // output of `frame` already taken by earlier requests
    while (frame < frameCount)
    {
        const uint32_t requestFirst = frame;
        const uint32_t resume = (0 != frameOffset) ? 1u : 0u;
        uint32_t budgetLeft = budget;
        uint32_t lastLimit = 0;
        uint32_t requestLast = frame;
        for (;;)
        {
            requestLast = frame;
            const uint32_t frameSize = outFramesCpu[frame].size;
            const uint32_t remaining = frameSize - frameOffset;
            if (remaining > budgetLeft)
            {
                lastLimit = frameOffset + budgetLeft;
                frameOffset = lastLimit;
                break;
            }
            budgetLeft -= remaining;
            lastLimit = frameSize;
            frameOffset = 0;
            ++frame;
            if (frame == frameCount || 0 == budgetLeft)
                break;
        }
        zstdgpu_SessionRecordRequest(inSession, requestFirst, requestLast - requestFirst + 1u, resume, lastLimit);
    }

    // Every write to the output and the frame status is complete for whatever the caller records next.
    zstdgpu_SessionGlobalUavBarrier(inSession->cmdList);

    *outBatchId = inSession->nextBatchId++;
    return ZSTDGPU_ENUM_CONST(StatusSuccess);
}

ZSTDGPU_ENUM(Status) zstdgpu_SubmitWithInternalMemory(zstdgpu_PerRequestContext req, uint32_t stageIndex, struct ID3D12GraphicsCommandList *cmdList)
{
    uint32_t proceed = 1;
    uint32_t stageCount = ZSTDGPU_ENUM_CONST(ResourceAllocation_StageCount);

    proceed = proceed && (req->thisMemoryBlock == (void *)req);
    proceed = proceed && (req->zstdFrameCount > 0);
    proceed = proceed && (req->zstdCompressedFramesByteCount > 0);
    proceed = proceed && (req->zstdUncompressedFrameCount == req->zstdFrameCount);
    proceed = proceed && (req->zstdUncompressedFramesByteCount > 0);
    proceed = proceed && (stageIndex < stageCount) && (stageIndex < ZSTDGPU_ENUM_CONST(ResourceAllocation_StageCount));
    proceed = proceed && (NULL != cmdList);
    ZSTDGPU_ASSERT(proceed > 0);

    if (proceed)
    {
        // Refuse before anything is sized: sizing mutates the request (estimated block maxima, resInfo).
        ZSTDGPU_REJECT_UNSOUND_BLOCK_COUNTS(req);

        if (zstdgpu_AreReadbackCountersMissing(req, stageIndex))
        {
            return ZSTDGPU_ENUM_CONST(StatusResourceCreationFailed);
        }

        #define CNTRS(name) req->resData.gpu2Cpu.CountersCpu->name

        // NOTE(pamartis): Recompute memory information for a given stage
        if (stageIndex == 0)
        {
            zstdgpu_ResourceInfo_Stage_0_Init(&req->resInfo, req->zstdFrameCount, req->zstdCompressedFramesByteCount, zstdgpu_HasFlag(req->setupFlags, kzstdgpu_SetupFlags_InputsGpuMemory) ? 1u : 0u);
        }
        else if (stageIndex == 1)
        {
            uint32_t cntRaw, cntRle, cntCmp;
            zstdgpu_RecomputeAndRetrieveFrameInfoConstants(&cntRaw, &cntRle, &cntCmp, req);
            zstdgpu_ResourceInfo_Stage_1_Init(&req->resInfo, cntRaw, cntRle, cntCmp, zstdgpu_GetBatchFseArenaStreamCapacity(req));
        }
        else if (stageIndex == 2)
        {
            uint32_t cntLit, cntSeq, arenaBytes;
            zstdgpu_RecomputeAndRetrieveBlockInfoConstants(&cntLit, &cntSeq, &arenaBytes, req);
            zstdgpu_ResourceInfo_Stage_2_Init(&req->resInfo, cntLit, cntSeq, arenaBytes, req->zstdUncompressedFramesByteCount, req->zstdUncompressedFrameCount);
        }

        /*
         *  The same ceiling `zstdgpu_GetGpuMemoryRequirement` enforces. This path sizes
         *  and allocates directly, so it never calls that entry point; without this check the guard
         *  is present on the public sizing API but absent on both internal-memory submit paths,
         *  which is worse than having none, because the guard then merely looks present.
         */
        if (req->resInfo.gpuOnly_ByteCount[stageIndex] >= kzstdgpu_MaxScratchHeapByteCount)
        {
            ZSTDGPU_ASSERT(!"zstdgpu: stage scratch requirement exceeds the maximum supported heap "
                            "size. Reduce the batch size (fewer frames per request).");
            return ZSTDGPU_ENUM_CONST(StatusInvalidArgument);
        }

        // NOTE(pamartis): if at least one heap from a given stage is too small, release all heaps and recreate
        // TODO(pamartis): consider releasing only single heap
        if (req->resData.gpuOnly_ByteCount[stageIndex] < req->resInfo.gpuOnly_ByteCount[stageIndex] ||
            req->resData.cpu2Gpu_ByteCount[stageIndex] < req->resInfo.cpu2Gpu_ByteCount[stageIndex] ||
            req->resData.gpu2Cpu_ByteCount[stageIndex] < req->resInfo.gpu2Cpu_ByteCount[stageIndex])
        {
            zstdgpu_ResourceDataGpu_Term(&req->resData, stageIndex);
        }
        // A single buffer can grow while the stage's heaps do not (e.g. FseElems holds every FSE table in a batch that does
        // not use the FSE arena). Keep the heaps and recreate all of the stage's buffers at the offsets of the new layout.
        else if (0 == zstdgpu_ResourceDataGpu_CanReuseBuffers(&req->resData, &req->resInfo, stageIndex))
        {
            zstdgpu_ResourceDataGpu_TermBuffers(&req->resData, stageIndex);
        }

        // NOTE(pamartis): try re-creating heap and then resources (will trigger only if they were released or never created)
        zstdgpu_ResourceDataGpu_InitHeap(&req->resData, &req->resInfo, req->device, stageIndex);
        uint32_t success = zstdgpu_ResourceDataGpu_Init(&req->resData, &req->resInfo, req->device, stageIndex);

        if (success && NULL == req->srts.heap)
        {
            const uint32_t srtCount = zstdgpu_Count_SRTs_Stage(0) + zstdgpu_Count_SRTs_Stage(1) + zstdgpu_Count_SRTs_Stage(2);
            req->srts.heap = d3d12aid_DescriptorHeap_Create(req->device, srtCount, D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV, D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE);
            req->srts.heapOffset = 0;
        }

        if (!success || NULL == req->srts.heap)
        {
            zstdgpu_ResourceDataGpu_Term(&req->resData, stageIndex);
            return ZSTDGPU_ENUM_CONST(StatusResourceCreationFailed);
        }

        if (zstdgpu_HasFlag(req->setupFlags, kzstdgpu_SetupFlags_InputsGpuMemory) && stageIndex == 0u)
        {
            zstdgpu_ResourceDataGpu_ReInitInputExternal(&req->resData, req->compressedFramesData, req->compressedFramesRefs);
        }

        // Swap in the caller's external FrameStatus (this UAV persists across stage-0/1).
        if (stageIndex == 0u)
        {
            zstdgpu_ResourceDataGpu_ReInitFrameStatusExternal(&req->resData, req->frameStatus);
        }

        if (stageIndex == 2u)
        {
            zstdgpu_ResourceDataGpu_ReInitOutputsExternal(&req->resData, req->uncompressedFramesData, req->uncompressedFramesRefs);
        }

        // NOTE(pamartis): we need to do call upload callback right after initialising resources of stage == 0
        if (stageIndex == 0)
        {
            if (zstdgpu_HasFlag(req->setupFlags, kzstdgpu_SetupFlags_InputsCpuMemory))
            {
                req->uploadCallback(req->resData.cpu2Gpu.CompressedDataCpu, req->zstdCompressedFramesByteCount, req->resData.cpu2Gpu.FramesRefsCpu, req->zstdFrameCount, req->uploadUserdata);
            }
            memcpy(req->resData.cpu2Gpu.FseProbsDefaultCpu, kzstdgpuFseProbsDefault, sizeof(kzstdgpuFseProbsDefault));
        }

        {
            uint32_t offset = 0;
            for (uint32_t s = 0; s < stageIndex; ++s)
            {
                offset += zstdgpu_Count_SRTs_Stage(s);
            }
            req->srts.heapOffset = offset;
        }
        #undef CNTRS
        zstdgpu_Srt_InitBindGroups_Stage(req->srts, req->device, req->resInfo, req->resData.gpuOnly, stageIndex);

        if (stageIndex == 0)
        {
            zstdgpu_SubmitStage0(req, cmdList);
        }
        else if (stageIndex == 1)
        {
            zstdgpu_SubmitStage1(req, cmdList);
        }
        else if (stageIndex == 2)
        {
            zstdgpu_SubmitStage2(req, cmdList);
        }

        return ZSTDGPU_ENUM_CONST(StatusSuccess);
    }
    return ZSTDGPU_ENUM_CONST(StatusInvalidArgument);
}

ZSTDGPU_ENUM(Status) zstdgpu_SubmitAllStagesWithInternalMemory(zstdgpu_PerRequestContext req,
                                                              ID3D12GraphicsCommandList *cmdList)
{
    uint32_t proceed = 1;
    proceed = proceed && (0 == zstdgpu_IsAnyStageReadbackRequired(req));
    proceed = proceed && (NULL != req);
    proceed = proceed && (NULL != cmdList);
    proceed = proceed && (req->thisMemoryBlock == (void *)req);
    proceed = proceed && (req->zstdFrameCount > 0);
    proceed = proceed && (req->zstdCompressedFramesByteCount > 0);
    proceed = proceed && (req->zstdUncompressedFrameCount == req->zstdFrameCount);
    proceed = proceed && (req->zstdUncompressedFramesByteCount > 0);
    ZSTDGPU_ASSERT(proceed > 0);

    if (proceed)
    {
        // Refuse before anything is sized: sizing mutates the request (estimated block maxima, resInfo).
        ZSTDGPU_REJECT_UNSOUND_BLOCK_COUNTS(req);

        ID3D12Device *device = req->device;
        uint32_t success = 1;
        uint64_t dflt, upld, rdbk;
        uint64_t dfltP, upldP, rdbkP;
        zstdgpu_GetAllStageGpuMemoryRequirementInternal(&dflt, &upld, &rdbk, req);

        /*
         *  The same ceiling the two public sizing entry points enforce.
         *
         *  This path allocates internally and so never calls either of them, which left the
         *  single-submission internal-memory path with NO backstop for the saturating arena bound.
         *  Above roughly 1.6 GB decompressed `zstdgpu_DecompressedSizeToArenaByteCount` saturates
         *  to UINT32_MAX, i.e. it reports an arena SMALLER than the content provably needs. If the
         *  oversized heap then happened to be allocatable, the joint occupancy predicate would fire
         *  and the whole batch would fail with `kzstdgpu_FrameStatus_ScratchExceeded` after the
         *  allocation. Rejecting here reports the oversized request at sizing time instead.
         */
        if (dflt >= kzstdgpu_MaxScratchHeapByteCount)
        {
            ZSTDGPU_ASSERT(!"zstdgpu: single-submission scratch requirement exceeds the maximum "
                            "supported heap size. Reduce the batch size (fewer frames per request), "
                            "or use staged submission so scratch can be sized from actual GPU counters.");
            return ZSTDGPU_ENUM_CONST(StatusInvalidArgument);
        }

        dfltP = req->resData.gpuOnly_ByteCount[0]
              + req->resData.gpuOnly_ByteCount[1]
              + req->resData.gpuOnly_ByteCount[2];

        upldP = req->resData.cpu2Gpu_ByteCount[0]
              + req->resData.cpu2Gpu_ByteCount[1]
              + req->resData.cpu2Gpu_ByteCount[2];

        rdbkP = req->resData.gpu2Cpu_ByteCount[0]
              + req->resData.gpu2Cpu_ByteCount[1]
              + req->resData.gpu2Cpu_ByteCount[2];

        // TODO(pamartis): currently we always re-create buffers because we don't track whether their position changed,
        //                 but this must be done at some point
        #define ZSTDGPU_BUFFER(type, name) D3D12AID_SAFE_RELEASE(req->resData.gpuOnly.name);
            ZSTDGPU_ALL_BUFFERS_LIST_STAGE_0()
            ZSTDGPU_ALL_BUFFERS_LIST_STAGE_1()
            ZSTDGPU_ALL_BUFFERS_LIST_STAGE_2()
        #undef ZSTDGPU_BUFFER

        #define ZSTDGPU_BUFFER(type, name) D3D12AID_SAFE_RELEASE(req->resData.cpu2Gpu.name);
            ZSTDGPU_BUFFERS_LIST_UPLOAD_STAGE_0()
            ZSTDGPU_BUFFERS_LIST_UPLOAD_STAGE_1()
            ZSTDGPU_BUFFERS_LIST_UPLOAD_STAGE_2()
        #undef ZSTDGPU_BUFFER

        #define ZSTDGPU_BUFFER(type, name) D3D12AID_SAFE_RELEASE(req->resData.gpu2Cpu.name);
            ZSTDGPU_BUFFERS_LIST_READBACK_STAGE_0()
            ZSTDGPU_BUFFERS_LIST_READBACK_STAGE_1()
            ZSTDGPU_BUFFERS_LIST_READBACK_STAGE_2()
        #undef ZSTDGPU_BUFFER

        // Release a heap when it is too small or when it is not a single heap shared by all stages (a per-stage submit
        // creates a heap per stage). A heap that is kept gets its stages laid out again below.
        if (dfltP < dflt ||
            req->resData.gpuOnly_Heap[0] != req->resData.gpuOnly_Heap[1] ||
            req->resData.gpuOnly_Heap[0] != req->resData.gpuOnly_Heap[2])
        {
            D3D12AID_SAFE_RELEASE(req->resData.gpuOnly_Heap[0]);
            D3D12AID_SAFE_RELEASE(req->resData.gpuOnly_Heap[1]);
            D3D12AID_SAFE_RELEASE(req->resData.gpuOnly_Heap[2]);
        }

        if (upldP < upld ||
            req->resData.cpu2Gpu_Heap[0] != req->resData.cpu2Gpu_Heap[1] ||
            req->resData.cpu2Gpu_Heap[0] != req->resData.cpu2Gpu_Heap[2])
        {
            D3D12AID_SAFE_RELEASE(req->resData.cpu2Gpu_Heap[0]);
            D3D12AID_SAFE_RELEASE(req->resData.cpu2Gpu_Heap[1]);
            D3D12AID_SAFE_RELEASE(req->resData.cpu2Gpu_Heap[2]);
        }

        if (rdbkP < rdbk ||
            req->resData.gpu2Cpu_Heap[0] != req->resData.gpu2Cpu_Heap[1] ||
            req->resData.gpu2Cpu_Heap[0] != req->resData.gpu2Cpu_Heap[2])
        {
            D3D12AID_SAFE_RELEASE(req->resData.gpu2Cpu_Heap[0]);
            D3D12AID_SAFE_RELEASE(req->resData.gpu2Cpu_Heap[1]);
            D3D12AID_SAFE_RELEASE(req->resData.gpu2Cpu_Heap[2]);
        }

        // NOTE(pamartis): when initialising a heap in single submission mode, we set exact memory requirement
        // use shared pointer
        #define INIT_HEAP(name, stage, heap)                                            \
            req->resData.name##_Heap[stage] = heap;                                     \
            req->resData.name##_HeapOffset[stage] = offs;                               \
            req->resData.name##_ByteCount[stage] = req->resInfo.name##_ByteCount[stage];\
            offs += req->resInfo.name##_ByteCount[stage];                               \
            ZSTDGPU_ASSERT(ZSTDGPU_IS_DEFAULT_ALIGNED(offs))

        if (NULL == req->resData.gpuOnly_Heap[0] && 0 != dflt)
        {
            ID3D12Heap *heap = d3d12aid_Heap_Create_WithHeapTypeAndFlags(device, dflt, 0, D3D12_HEAP_TYPE_DEFAULT, D3D12_HEAP_FLAG_ALLOW_ONLY_BUFFERS);
            uint64_t offs = 0;
            INIT_HEAP(gpuOnly, 0, heap);
            INIT_HEAP(gpuOnly, 1, heap);
            INIT_HEAP(gpuOnly, 2, heap);
            ZSTDGPU_ASSERT(offs == dflt);

            if (NULL != heap)
            {
                heap->AddRef();
                heap->AddRef();
            }
        }
        else if (NULL != req->resData.gpuOnly_Heap[0])
        {
            // The heap is reused, but the size of each stage may have changed: lay the stages out again. The last stage
            // keeps the unused end of the heap, so that the byte counts still add up to the heap size.
            ID3D12Heap *heap = req->resData.gpuOnly_Heap[0];
            uint64_t offs = 0;
            INIT_HEAP(gpuOnly, 0, heap);
            INIT_HEAP(gpuOnly, 1, heap);
            INIT_HEAP(gpuOnly, 2, heap);
            ZSTDGPU_ASSERT(offs == dflt && dflt <= dfltP);
            req->resData.gpuOnly_ByteCount[2] += dfltP - dflt;
        }
        // TODO(pamartis): currently we always re-create buffers because we don't track whether their position changed,
        //                 but this must be done at some point
        success = success && zstdgpu_ResourceDataGpu_Init_GpuOnly(&req->resData, &req->resInfo, device, 0);
        success = success && zstdgpu_ResourceDataGpu_Init_GpuOnly(&req->resData, &req->resInfo, device, 1);
        success = success && zstdgpu_ResourceDataGpu_Init_GpuOnly(&req->resData, &req->resInfo, device, 2);

        if (success && NULL == req->resData.cpu2Gpu_Heap[0] && 0 != upld)
        {
            ID3D12Heap *heap = d3d12aid_Heap_Create_WithHeapTypeAndFlags(device, upld, 0, D3D12_HEAP_TYPE_UPLOAD, D3D12_HEAP_FLAG_ALLOW_ONLY_BUFFERS);
            uint64_t offs = 0;
            INIT_HEAP(cpu2Gpu, 0, heap);
            INIT_HEAP(cpu2Gpu, 1, heap);
            INIT_HEAP(cpu2Gpu, 2, heap);
            ZSTDGPU_ASSERT(offs == upld);
            if (NULL != heap)
            {
                heap->AddRef();
                heap->AddRef();
            }
        }
        else if (NULL != req->resData.cpu2Gpu_Heap[0])
        {
            ID3D12Heap *heap = req->resData.cpu2Gpu_Heap[0];
            uint64_t offs = 0;
            INIT_HEAP(cpu2Gpu, 0, heap);
            INIT_HEAP(cpu2Gpu, 1, heap);
            INIT_HEAP(cpu2Gpu, 2, heap);
            ZSTDGPU_ASSERT(offs == upld && upld <= upldP);
            req->resData.cpu2Gpu_ByteCount[2] += upldP - upld;
        }
        // TODO(pamartis): currently we always re-create buffers because we don't track whether their position changed,
        //                 but this must be done at some point
        success = success && zstdgpu_ResourceDataGpu_Init_CpuToGpu(&req->resData, &req->resInfo, device, 0);
        success = success && zstdgpu_ResourceDataGpu_Init_CpuToGpu(&req->resData, &req->resInfo, device, 1);
        success = success && zstdgpu_ResourceDataGpu_Init_CpuToGpu(&req->resData, &req->resInfo, device, 2);

        if (success && NULL == req->resData.gpu2Cpu_Heap[0] && 0 != rdbk)
        {
            ID3D12Heap *heap = d3d12aid_Heap_Create_WithHeapTypeAndFlags(device, rdbk, 0, D3D12_HEAP_TYPE_READBACK, D3D12_HEAP_FLAG_ALLOW_ONLY_BUFFERS);
            uint64_t offs = 0;
            INIT_HEAP(gpu2Cpu, 0, heap);
            INIT_HEAP(gpu2Cpu, 1, heap);
            INIT_HEAP(gpu2Cpu, 2, heap);
            ZSTDGPU_ASSERT(offs == rdbk);
            if (NULL != heap)
            {
                heap->AddRef();
                heap->AddRef();
            }
        }
        else if (NULL != req->resData.gpu2Cpu_Heap[0])
        {
            ID3D12Heap *heap = req->resData.gpu2Cpu_Heap[0];
            uint64_t offs = 0;
            INIT_HEAP(gpu2Cpu, 0, heap);
            INIT_HEAP(gpu2Cpu, 1, heap);
            INIT_HEAP(gpu2Cpu, 2, heap);
            ZSTDGPU_ASSERT(offs == rdbk && rdbk <= rdbkP);
            req->resData.gpu2Cpu_ByteCount[2] += rdbkP - rdbk;
        }
        // TODO(pamartis): currently we always re-create buffers because we don't track whether their position changed,
        //                 but this must be done at some point
        success = success && zstdgpu_ResourceDataGpu_Init_GpuToCpu(&req->resData, &req->resInfo, device, 0);
        success = success && zstdgpu_ResourceDataGpu_Init_GpuToCpu(&req->resData, &req->resInfo, device, 1);
        success = success && zstdgpu_ResourceDataGpu_Init_GpuToCpu(&req->resData, &req->resInfo, device, 2);
        #undef INIT_HEAP

        if (success && NULL == req->srts.heap)
        {
            const uint32_t srtCount = zstdgpu_Count_SRTs_Stage(0)
                                    + zstdgpu_Count_SRTs_Stage(1)
                                    + zstdgpu_Count_SRTs_Stage(2);

            req->srts.heap = d3d12aid_DescriptorHeap_Create(req->device, srtCount, D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV, D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE);
        }

        if (!success || NULL == req->srts.heap)
        {
            zstdgpu_ResourceDataGpu_Term(&req->resData, 0);
            zstdgpu_ResourceDataGpu_Term(&req->resData, 1);
            zstdgpu_ResourceDataGpu_Term(&req->resData, 2);
            return ZSTDGPU_ENUM_CONST(StatusResourceCreationFailed);
        }

        if (zstdgpu_HasFlag(req->setupFlags, kzstdgpu_SetupFlags_InputsGpuMemory))
        {
            zstdgpu_ResourceDataGpu_ReInitInputExternal(&req->resData, req->compressedFramesData, req->compressedFramesRefs);
        }

        zstdgpu_ResourceDataGpu_ReInitOutputsExternal(&req->resData, req->uncompressedFramesData, req->uncompressedFramesRefs);

        zstdgpu_ResourceDataGpu_ReInitFrameStatusExternal(&req->resData, req->frameStatus);

        if (zstdgpu_HasFlag(req->setupFlags, kzstdgpu_SetupFlags_InputsCpuMemory))
        {
            req->uploadCallback(req->resData.cpu2Gpu.CompressedDataCpu, req->zstdCompressedFramesByteCount, req->resData.cpu2Gpu.FramesRefsCpu, req->zstdFrameCount, req->uploadUserdata);
        }
        memcpy(req->resData.cpu2Gpu.FseProbsDefaultCpu, kzstdgpuFseProbsDefault, sizeof(kzstdgpuFseProbsDefault));

        req->srts.heapOffset = 0;
        uint32_t heapOffsetCheck = 0;

        // TODO(pamartis): descriptors should be re-created only when buffers were re-created
        //                 but currently we always re-create buffers
        zstdgpu_Srt_InitBindGroups_Stage0(req->srts, req->device, req->resInfo, req->resData.gpuOnly);
        heapOffsetCheck += zstdgpu_Count_SRTs_Stage(0);
        ZSTDGPU_ASSERT(heapOffsetCheck == req->srts.heapOffset);

        zstdgpu_Srt_InitBindGroups_Stage1(req->srts, req->device, req->resInfo, req->resData.gpuOnly);
        heapOffsetCheck += zstdgpu_Count_SRTs_Stage(1);
        ZSTDGPU_ASSERT(heapOffsetCheck == req->srts.heapOffset);

        zstdgpu_Srt_InitBindGroups_Stage2(req->srts, req->device, req->resInfo, req->resData.gpuOnly);
        heapOffsetCheck += zstdgpu_Count_SRTs_Stage(2);
        ZSTDGPU_ASSERT(heapOffsetCheck == req->srts.heapOffset);

        zstdgpu_SubmitStage0(req, cmdList);
        zstdgpu_SubmitStage1(req, cmdList);
        zstdgpu_SubmitStage2(req, cmdList);

        return ZSTDGPU_ENUM_CONST(StatusSuccess);
    }
    return ZSTDGPU_ENUM_CONST(StatusInvalidArgument);
}

/*
 *  Resource-state tracking for requests recorded back to back into one command list (a session). Each request
 *  leaves some scratch buffers in a state other than the one it found them in: a fresh request relies on
 *  buffers starting in COMMON and being promoted implicitly, but within one command list nothing decays. While
 *  tracking is on, every explicit transition records the resource's state before its first transition and after
 *  its last one; `zstdgpu_RestoreTrackedStates` then returns each resource to the state it entered the request in.
 */
static void zstdgpu_TrackTransition(zstdgpu_PerRequestContextImpl *req, const D3D12_RESOURCE_BARRIER &barrier)
{
    if (0 == req->trackStates)
        return;

    ID3D12Resource *resource = barrier.Transition.pResource;
    for (uint32_t i = 0; i < req->trackedStateCount; ++i)
    {
        if (req->trackedStates[i].resource == resource)
        {
            req->trackedStates[i].last = barrier.Transition.StateAfter;
            return;
        }
    }
    ZSTDGPU_ASSERT(req->trackedStateCount < kzstdgpu_MaxTrackedStates);
    if (req->trackedStateCount < kzstdgpu_MaxTrackedStates)
    {
        zstdgpu_TrackedState &entry = req->trackedStates[req->trackedStateCount++];
        entry.resource = resource;
        entry.first = barrier.Transition.StateBefore;
        entry.last = barrier.Transition.StateAfter;
    }
}

static void zstdgpu_RestoreTrackedStates(zstdgpu_PerRequestContextImpl *req, ID3D12GraphicsCommandList *cmdList)
{
    D3D12_RESOURCE_BARRIER barriers[kzstdgpu_MaxTrackedStates];
    uint32_t bc = 0;
    for (uint32_t i = 0; i < req->trackedStateCount; ++i)
    {
        const zstdgpu_TrackedState &entry = req->trackedStates[i];
        if (entry.first != entry.last)
        {
            d3d12aid_Resource_TransitionBarrier(&barriers[bc++], entry.resource, entry.last, entry.first);
        }
    }
    if (bc > 0)
    {
        cmdList->ResourceBarrier(bc, barriers);
    }
    req->trackedStateCount = 0;
}

#define setResourceState(barriers, index, resource, stateNameBefore, stateNameAfter)    \
    do                                                                                  \
    {                                                                                   \
        const uint32_t slot = (index);                                                  \
        barriers[slot].Type                    = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;\
        barriers[slot].Flags                   = D3D12_RESOURCE_BARRIER_FLAG_NONE;      \
        barriers[slot].Transition.pResource    = resource;                              \
        barriers[slot].Transition.Subresource  = 0;                                     \
        barriers[slot].Transition.StateBefore  = D3D12_RESOURCE_STATE_##stateNameBefore;\
        barriers[slot].Transition.StateAfter   = D3D12_RESOURCE_STATE_##stateNameAfter; \
        zstdgpu_TrackTransition(req, barriers[slot]);                                   \
    }                                                                                   \
    while(0)

#define setResourceUavToSrvSync(barriers, index, resource)                              \
    do                                                                                  \
    {                                                                                   \
        const uint32_t slot = (index);                                                  \
        barriers[slot].Type                    = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;\
        barriers[slot].Flags                   = D3D12_RESOURCE_BARRIER_FLAG_NONE;      \
        barriers[slot].Transition.pResource    = resource;                              \
        barriers[slot].Transition.Subresource  = 0;                                     \
        barriers[slot].Transition.StateBefore  = D3D12_RESOURCE_STATE_UNORDERED_ACCESS; \
        barriers[slot].Transition.StateAfter   = D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE\
                                               | D3D12_RESOURCE_STATE_COPY_SOURCE;      \
        zstdgpu_TrackTransition(req, barriers[slot]);                                   \
    }                                                                                   \
    while(0)

#define setResourceSrvCopyIndirectToUavSync(barriers, index, resource)                  \
    do                                                                                  \
    {                                                                                   \
        const uint32_t slot = (index);                                                  \
        barriers[slot].Type                    = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;\
        barriers[slot].Flags                   = D3D12_RESOURCE_BARRIER_FLAG_NONE;      \
        barriers[slot].Transition.pResource    = resource;                              \
        barriers[slot].Transition.Subresource  = 0;                                     \
        barriers[slot].Transition.StateBefore  = D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE\
                                               | D3D12_RESOURCE_STATE_COPY_SOURCE       \
                                               | D3D12_RESOURCE_STATE_INDIRECT_ARGUMENT;\
        barriers[slot].Transition.StateAfter   = D3D12_RESOURCE_STATE_UNORDERED_ACCESS; \
        zstdgpu_TrackTransition(req, barriers[slot]);                                   \
    }                                                                                   \
    while(0)

#define setResourceUavToSrvCopyIndirectSync(barriers, index, resource)                  \
    do                                                                                  \
    {                                                                                   \
        const uint32_t slot = (index);                                                  \
        barriers[slot].Type                    = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;\
        barriers[slot].Flags                   = D3D12_RESOURCE_BARRIER_FLAG_NONE;      \
        barriers[slot].Transition.pResource    = resource;                              \
        barriers[slot].Transition.Subresource  = 0;                                     \
        barriers[slot].Transition.StateBefore  = D3D12_RESOURCE_STATE_UNORDERED_ACCESS; \
        barriers[slot].Transition.StateAfter   = D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE\
                                               | D3D12_RESOURCE_STATE_COPY_SOURCE       \
                                               | D3D12_RESOURCE_STATE_INDIRECT_ARGUMENT;\
        zstdgpu_TrackTransition(req, barriers[slot]);                                   \
    }                                                                                   \
    while(0)

#define setResourceUavSync(barriers, index, resource)                               \
    do                                                                              \
    {                                                                               \
        const uint32_t slot = (index);                                              \
        barriers[slot].Type                    = D3D12_RESOURCE_BARRIER_TYPE_UAV;   \
        barriers[slot].Flags                   = D3D12_RESOURCE_BARRIER_FLAG_NONE;  \
        barriers[slot].UAV.pResource           = resource;                          \
    }                                                                               \
    while(0)

#ifndef zstdgpu_PushReadback
// A buffer has no read-back copy when read-backs are disabled (a session allocates none).
#define zstdgpu_PushReadback(name) if (0 != req->resInfo.name##_ByteSizeInternal && NULL != req->resData.gpu2Cpu.name) cmdList->CopyResource(req->resData.gpu2Cpu.name, req->resData.gpuOnly.name)
#endif

#if ZSTDGPU_ENABLE_TIMESTAMPS == 0

#define ZSTDGPU_KERNEL_SCOPE(name, cmdList, statement)  \
    do                                                  \
    {                                                   \
        statement                                       \
    }                                                   \
    while (0)

#else

#define ZSTDGPU_KERNEL_SCOPE(name, cmdList, statement)                                  \
    do                                                                                  \
    {                                                                                   \
        req->timestampSlot[kzstdgpu_KernelScope_##name] = d3d12aid_Timestamps_Push(&req->timestamps, cmdList);\
        statement                                                                       \
        d3d12aid_Timestamps_Push(&req->timestamps, cmdList);                            \
    }                                                                                   \
    while (0)

#endif

// For executeIndirectWorkaround, this is the DispatchArg buffer's after state from before state UAV.
static const D3D12_RESOURCE_STATES D3D12_RESOURCE_STATE_INDIRECT_AND_SRV = D3D12_RESOURCE_STATE_INDIRECT_ARGUMENT |
                                                                           D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE;

static void zstdgpu_DispatchExecuteIndirectWorkaround(
    zstdgpu_PerRequestContext req,
    ID3D12GraphicsCommandList *cmdList,
    uint32_t srtRootConstSlot,
    uint32_t dispatchSlot)
{
    // zstdgpu_EmitDispatch keeps each dimension of this single record within the D3D12 limit of 65,535
    // thread groups (see the comments there).

    const uint32_t data[2] = { 0, ~dispatchSlot }; // { tgOffset, encoded workItemCount }
    cmdList->SetComputeRoot32BitConstants(srtRootConstSlot, 2, data, 0);

    cmdList->ExecuteIndirect(
        req->dispatchCmdSig, 1, // plain DispatchIndirect signature and MaxCommandCount=1
        req->resData.gpuOnly.DispatchArgs, // args buffer
        // The workaround does not change the layout of argument buffer, skip tgOffset and workItemCount to land in the grid dims:
        dispatchSlot * kzstdgpu_DispatchSlot_StrideInUInt32 * sizeof(uint32_t) + 2 * sizeof(uint32_t),
        nullptr, 0); // no indirect count
}

#define zstdgpu_DispatchIndirect(cmdList, kernelName, counterName) \
    (req->executeIndirectWorkaround \
        ? zstdgpu_DispatchExecuteIndirectWorkaround(req, cmdList, kzstdgpu_SrtConstsRootSlot_##kernelName, kzstdgpu_DispatchSlot_##counterName) \
        : cmdList->ExecuteIndirect(req->kernelName##_CmdSig, kzstdgpu_DispatchSlot_CmdsPerSlot, req->resData.gpuOnly.DispatchArgs, kzstdgpu_DispatchSlot_##counterName * kzstdgpu_DispatchSlot_StrideInUInt32 * sizeof(uint32_t), req->resData.gpuOnly.DispatchCnts, kzstdgpu_DispatchSlot_##counterName * sizeof(uint32_t)) \
    );

void zstdgpu_SubmitStage0(zstdgpu_PerRequestContext req, ID3D12GraphicsCommandList *cmdList)
{
#if ZSTDGPU_ENABLE_TIMESTAMPS
    // NOTE(pamartis): reset the per-scope timestamp slots to ~0u here.
    // Scopes that are pushed conditionally then remain ~0u and are ignored by zstdgpu_RetrieveTimestamps.
    for (uint32_t i = 0; i < kzstdgpu_KernelScope_Count; ++i)
        req->timestampSlot[i] = ~0u;
#endif
    {
        D3D12_RESOURCE_BARRIER barriers[3];
        uint32_t uploadBarrierCount = 0;

        #define zstdgpu_PushUpload(name) cmdList->CopyResource(req->resData.gpuOnly.name, req->resData.cpu2Gpu.name)

        if (zstdgpu_HasFlag(req->setupFlags, kzstdgpu_SetupFlags_InputsCpuMemory))
        {
            zstdgpu_PushUpload(CompressedData);
            zstdgpu_PushUpload(FramesRefs);
        }
        zstdgpu_PushUpload(FseProbsDefault);
        #undef zstdgpu_PushUpload

        setResourceState(barriers, 0, req->resData.gpuOnly.FseProbsDefault, COPY_DEST, NON_PIXEL_SHADER_RESOURCE);
        uploadBarrierCount += 1;
        if (zstdgpu_HasFlag(req->setupFlags, kzstdgpu_SetupFlags_InputsCpuMemory))
        {
            setResourceState(barriers, 1, req->resData.gpuOnly.CompressedData, COPY_DEST, NON_PIXEL_SHADER_RESOURCE);
            setResourceState(barriers, 2, req->resData.gpuOnly.FramesRefs, COPY_DEST, NON_PIXEL_SHADER_RESOURCE);
            uploadBarrierCount += 2;
        }
        cmdList->ResourceBarrier(uploadBarrierCount, barriers);
    }
#if ZSTDGPU_ENABLE_TIMESTAMPS
    // Each request starts from the first query slot. Without this, a reused per-request context
    // whose caller never called `zstdgpu_ReadbackTimestamps` keeps appending past the end of the
    // query heap, and the command list fails to close. Slots left unresolved by the previous
    // request are simply overwritten.
    req->timestamps.activatedSlotCount = 0;
    // NOTE(pamartis): So far we don't include upload into measurement intentionally
    req->timestampSlot[kzstdgpu_KernelScope_Stage0_Start] = d3d12aid_Timestamps_Push(&req->timestamps, cmdList);
#endif
    {
        const uint32_t initResourcesStage = 0;

        PIXBeginEvent(cmdList, PIX_COLOR_DEFAULT, L"[Init Resources :: Stage 0]");
        zstdgpu_Bind_InitResources_Stage0(cmdList, req->srts, req->resData.gpuOnly, initResourcesStage);
        ZSTDGPU_KERNEL_SCOPE(InitResources_CountBlocks, cmdList,
            cmdList->Dispatch(zstdgpu_InitResources_GetDispatchSizeX(initResourcesStage), 1, 1);
        );

        PIXEndEvent(cmdList);
    }
    {
        const uint32_t lookbackCount = zstdgpu_GetLookbackBlockCount(req->zstdFrameCount);
        const uint32_t tgCount = ZSTDGPU_TG_COUNT(lookbackCount, kzstdgpu_TgSizeX_Memset);

        PIXBeginEvent(cmdList, PIX_COLOR_DEFAULT, L"[InitResources :: Memset :: Stage 0]");

        zstdgpu_Bind_Memset_SeqStreamMinIdx(cmdList, req->srts, req->resData.gpuOnly, /* tgOffset */0, /* workItemCount */req->zstdFrameCount, /* memset value */~0u);
        cmdList->Dispatch(ZSTDGPU_TG_COUNT(req->zstdFrameCount, kzstdgpu_TgSizeX_Memset), 1, 1);

        // The maximum is seeded with 0 rather than ~0u because it is accumulated with InterlockedMax.
        // A frame with no sequence streams keeps 0, which is indistinguishable from "stream 0", so
        // validity is always decided by the minimum being ~0u -- never by this value.
        zstdgpu_Bind_Memset_SeqStreamMaxIdx(cmdList, req->srts, req->resData.gpuOnly, /* tgOffset */0, /* workItemCount */req->zstdFrameCount, /* memset value */0);
        cmdList->Dispatch(ZSTDGPU_TG_COUNT(req->zstdFrameCount, kzstdgpu_TgSizeX_Memset), 1, 1);

        zstdgpu_Bind_Memset_BlockCountRawLookback(cmdList, req->srts, req->resData.gpuOnly, /* tgOffset */0, /* workItemCount */lookbackCount, /* memset value */0);
        cmdList->Dispatch(tgCount, 1, 1);
        zstdgpu_Bind_Memset_BlockCountRleLookback(cmdList, req->srts, req->resData.gpuOnly, /* tgOffset */0, /* workItemCount */lookbackCount, /* memset value */0);
        cmdList->Dispatch(tgCount, 1, 1);
        zstdgpu_Bind_Memset_BlockCountCmpLookback(cmdList, req->srts, req->resData.gpuOnly, /* tgOffset */0, /* workItemCount */lookbackCount, /* memset value */0);
        cmdList->Dispatch(tgCount, 1, 1);
        zstdgpu_Bind_Memset_BlockCountAllLookback(cmdList, req->srts, req->resData.gpuOnly, /* tgOffset */0, /* workItemCount */lookbackCount, /* memset value */0);
        cmdList->Dispatch(tgCount, 1, 1);

        PIXEndEvent(cmdList);
    }
    if (0 != (req->partialFlags & kzstdgpu_PartialDecodeFlag_ResumeFirstFrame))
    {
        // The caller's resume record is copied into the library's own state, so no shader binds caller
        // memory; it is copied back out after stage 2. Caller resources stay in UNORDERED_ACCESS between uses.
        PIXBeginEvent(cmdList, PIX_COLOR_DEFAULT, L"[Copy :: Resume Record In]");
        D3D12_RESOURCE_BARRIER barriers[2];
        setResourceState(barriers, 0, req->resumeRecord, UNORDERED_ACCESS, COPY_SOURCE);
        setResourceState(barriers, 1, req->resData.gpuOnly.PartialDecodeState, UNORDERED_ACCESS, COPY_DEST);
        cmdList->ResourceBarrier(_countof(barriers), barriers);
        cmdList->CopyBufferRegion(req->resData.gpuOnly.PartialDecodeState, 0, req->resumeRecord, 0, kzstdgpu_ResumeRecordDwordCount * sizeof(uint32_t));
        setResourceState(barriers, 0, req->resumeRecord, COPY_SOURCE, UNORDERED_ACCESS);
        setResourceState(barriers, 1, req->resData.gpuOnly.PartialDecodeState, COPY_DEST, UNORDERED_ACCESS);
        cmdList->ResourceBarrier(_countof(barriers), barriers);
        PIXEndEvent(cmdList);
    }
    {
        PIXBeginEvent(cmdList, PIX_COLOR_DEFAULT, L"Barrier for [Parse Frames :: Count Blocks]");

        D3D12_RESOURCE_BARRIER barriers[11];
        uint32_t bc = 0;

        // last written by [Init Resources :: Stage 0]
        // next written/atomically updated by [Parse Frames :: Count Blocks]
        // triggers the barrier by immediate dependency between passes
        setResourceUavSync(barriers, bc ++, req->resData.gpuOnly.Counters);
        if (0 == zstdgpu_IsReadbackRequired(req, 0))
        {
            // last written by [InitResources :: Memset :: Stage 0]
            // next written/updated by [Parse Compressed Blocks]
            setResourceUavSync(barriers, bc ++, req->resData.gpuOnly.PerFrameSeqStreamMinIdx);
            setResourceUavSync(barriers, bc ++, req->resData.gpuOnly.PerFrameSeqStreamMaxIdx);
        }
        // last written by [InitResources :: Memset :: Stage 0]
        // next written by [Parse Frames :: Block Counts]
        setResourceUavSync(barriers, bc ++, req->resData.gpuOnly.PerFrameBlockCountRAW);
        setResourceUavSync(barriers, bc ++, req->resData.gpuOnly.PerFrameBlockCountRAWLookback);
        setResourceUavSync(barriers, bc ++, req->resData.gpuOnly.PerFrameBlockCountRLE);
        setResourceUavSync(barriers, bc ++, req->resData.gpuOnly.PerFrameBlockCountRLELookback);
        setResourceUavSync(barriers, bc ++, req->resData.gpuOnly.PerFrameBlockCountCMP);
        setResourceUavSync(barriers, bc ++, req->resData.gpuOnly.PerFrameBlockCountCMPLookback);
        setResourceUavSync(barriers, bc ++, req->resData.gpuOnly.PerFrameBlockCountAll);
        setResourceUavSync(barriers, bc ++, req->resData.gpuOnly.PerFrameBlockCountAllLookback);

        ZSTDGPU_ASSERT(bc <= _countof(barriers));
        cmdList->ResourceBarrier(bc, barriers);
        PIXEndEvent(cmdList);
    }
    {
        const uint32_t countBlocksOnly = 1;
        PIXBeginEvent(cmdList, PIX_COLOR_DEFAULT, L"[Parse Frames :: Count Blocks]");

        zstdgpu_Bind_ParseFrames_Stage0(cmdList, req->srts, req->resData.gpuOnly, req->zstdFrameCount, req->resInfo.CompressedData_ByteSize, countBlocksOnly, req->partialFlags, req->partialLastFrameLimit, (0 != req->partialFlags) ? req->partialBlockSlots : ~0u, req->frameBase, req->resumeTag);
        ZSTDGPU_KERNEL_SCOPE(ParseFrames_CountBlocks, cmdList,
            cmdList->Dispatch(ZSTDGPU_TG_COUNT(req->zstdFrameCount, kzstdgpu_TgSizeX_ParseCompressedBlocks), 1, 1);
        );
        PIXEndEvent(cmdList);
    }
    if (0 != req->partialFlags)
    {
        /*
         *  A partial decode's last frame is counted on its own, after every other frame: its window is chosen
         *  from the block slots those frames left, so it cannot run concurrently with them.
         */
        PIXBeginEvent(cmdList, PIX_COLOR_DEFAULT, L"[Parse Frames :: Plan Last Frame]");
        D3D12_RESOURCE_BARRIER barriers[6];
        // last written/atomically updated by [Parse Frames :: Count Blocks]
        // next read and atomically updated by [Parse Frames :: Plan Last Frame]
        setResourceUavSync(barriers, 0, req->resData.gpuOnly.Counters);
        // last read by [Parse Frames :: Count Blocks] (the resume record)
        // next written by [Parse Frames :: Plan Last Frame] (the chosen window)
        setResourceUavSync(barriers, 1, req->resData.gpuOnly.PartialDecodeState);
        // last written by [Parse Frames :: Count Blocks], which stores 0 for the last frame
        // next written by [Parse Frames :: Plan Last Frame], which stores the last frame's counts
        setResourceUavSync(barriers, 2, req->resData.gpuOnly.PerFrameBlockCountAll);
        setResourceUavSync(barriers, 3, req->resData.gpuOnly.PerFrameBlockCountRAW);
        setResourceUavSync(barriers, 4, req->resData.gpuOnly.PerFrameBlockCountRLE);
        setResourceUavSync(barriers, 5, req->resData.gpuOnly.PerFrameBlockCountCMP);
        cmdList->ResourceBarrier(_countof(barriers), barriers);

        zstdgpu_Bind_ParseFrames_Stage0(cmdList, req->srts, req->resData.gpuOnly, req->zstdFrameCount, req->resInfo.CompressedData_ByteSize, /* countBlocksOnly */ 1u,
                                        req->partialFlags | kzstdgpu_PartialDecodeFlag_PlanLastFrame, req->partialLastFrameLimit, req->partialBlockSlots, req->frameBase, req->resumeTag);
        cmdList->Dispatch(1, 1, 1);
        PIXEndEvent(cmdList);
    }
    {
        PIXBeginEvent(cmdList, PIX_COLOR_DEFAULT, L"Barrier for [PrefixSum :: Block Counts]");

        D3D12_RESOURCE_BARRIER barriers[9];
        uint32_t bc = 0;
        // next written/atomically updated by [Parse Frames :: Count Blocks]
        // next written by [PrefixSum :: Block Counts] to store prefix sum instead of counts
        setResourceUavSync(barriers, bc ++, req->resData.gpuOnly.PerFrameBlockCountRAW);
        setResourceUavSync(barriers, bc ++, req->resData.gpuOnly.PerFrameBlockCountRAWLookback);
        setResourceUavSync(barriers, bc ++, req->resData.gpuOnly.PerFrameBlockCountRLE);
        setResourceUavSync(barriers, bc ++, req->resData.gpuOnly.PerFrameBlockCountRLELookback);
        setResourceUavSync(barriers, bc ++, req->resData.gpuOnly.PerFrameBlockCountCMP);
        setResourceUavSync(barriers, bc ++, req->resData.gpuOnly.PerFrameBlockCountCMPLookback);
        setResourceUavSync(barriers, bc ++, req->resData.gpuOnly.PerFrameBlockCountAll);
        setResourceUavSync(barriers, bc ++, req->resData.gpuOnly.PerFrameBlockCountAllLookback);
        // last written by [Parse Frames :: Count Blocks]
        // next read by [Update Dispatch Args :: Stage 0] as RWStructuredBuffer (read-only)
        // NOTE: stays in UNORDERED_ACCESS because UpdateDispatchArgs binds Counters as UAV
        setResourceUavSync(barriers, bc ++, req->resData.gpuOnly.Counters);
        ZSTDGPU_ASSERT(bc <= _countof(barriers));
        cmdList->ResourceBarrier(bc, barriers);
        PIXEndEvent(cmdList);
    }
    {
        const uint32_t tgCountX = ZSTDGPU_TG_COUNT(req->zstdFrameCount, kzstdgpu_TgSizeX_PrefixSum);

        PIXBeginEvent(cmdList, PIX_COLOR_DEFAULT, L"[PrefixSum :: Block Counts]");
        /**
         *  TODO(pamartis): This is `tgOffset` that should be set up by EmitDispatch on GPU
         *  but because we haven't converted these dispatches to 32-bit indirect dispatches yet,
         *  we setup the constant that shader expects
         */
        ZSTDGPU_KERNEL_SCOPE(PrefixSum, cmdList,
        {
            zstdgpu_Bind_PrefixSum_BlockCountRaw(cmdList, req->srts, req->resData.gpuOnly, /* tgOffset*/0, req->zstdFrameCount, /* outputInclusive */0);
            cmdList->Dispatch(tgCountX, 1, 1);

            zstdgpu_Bind_PrefixSum_BlockCountRle(cmdList, req->srts, req->resData.gpuOnly, /* tgOffset*/0, req->zstdFrameCount, /* outputInclusive */0);
            cmdList->Dispatch(tgCountX, 1, 1);

            zstdgpu_Bind_PrefixSum_BlockCountCmp(cmdList, req->srts, req->resData.gpuOnly, /* tgOffset*/0, req->zstdFrameCount, /* outputInclusive */0);
            cmdList->Dispatch(tgCountX, 1, 1);

            zstdgpu_Bind_PrefixSum_BlockCountAll(cmdList, req->srts, req->resData.gpuOnly, /* tgOffset*/0, req->zstdFrameCount, /* outputInclusive */0);
            cmdList->Dispatch(tgCountX, 1, 1);
        });

        PIXEndEvent(cmdList);
    }
    // executeIndirectWorkaround: The prefix sums above bind DispatchArgs as a root-SRV as its first use.
    // UpdateDispatchArgs needs it in state UAV, otherwise the debug later will flag RESOURCE_BARRIER_BEFORE_AFTER_MISMATCH.
    {
        PIXBeginEvent(cmdList, PIX_COLOR_DEFAULT, L"[Barrier for ExecuteIndirectWorkaround]");
        D3D12_RESOURCE_BARRIER barriers[2];
        uint32_t bc = 0;
        setResourceState(barriers, bc++, req->resData.gpuOnly.DispatchArgs, NON_PIXEL_SHADER_RESOURCE, UNORDERED_ACCESS);
        // last written by an earlier request sharing the caller's status buffer
        // next written by [Update Dispatch Args :: Stage 0] when it reports a block-count overflow
        setResourceUavSync(barriers, bc++, req->resData.gpuOnly.FrameStatus);
        ZSTDGPU_ASSERT(bc <= _countof(barriers));
        cmdList->ResourceBarrier(bc, barriers);
        PIXEndEvent(cmdList);
    }
    {
        PIXBeginEvent(cmdList, PIX_COLOR_DEFAULT, L"[Update Dispatch Args :: Stage 0]");
        /*
         *  Without a readback the check below reports overflow, so it needs the block limits stage 1 will be sized
         *  with. On the per-stage submission path stage 1 has not been sized yet when stage 0 is recorded, so they
         *  are derived here from the same inputs stage-1 sizing uses; otherwise this would compare against limits
         *  left unset or left over from a previous request.
         */
        if (0 == zstdgpu_IsReadbackRequired(req, 0))
        {
            uint32_t cntRaw, cntRle, cntCmp;
            zstdgpu_RecomputeAndRetrieveFrameInfoConstants(&cntRaw, &cntRle, &cntCmp, req);
        }
        uint32_t limRaw, limRle, limCmp, limLit, limSeq;
        zstdgpu_GetCountLimits(&limRaw, &limRle, &limCmp, &limLit, &limSeq, req);
        (void)limLit;
        (void)limSeq;
        zstdgpu_Bind_UpdateDispatchArgs(cmdList, req->srts, req->resData.gpuOnly, req->DecompressSequences_StreamsPerGroup,
            /* stage */0,
            limCmp,
            limRaw,
            limRle,
            /* litByteCountMax, unused for stage 0 */0,
            /* seqElemCountMax, unused for stage 0 */0,
            req->executeIndirectWorkaround,
            /* arenaByteCount,  unused for stage 0 */0,
            req->zstdFrameCount,
            // Report only when the overflow would otherwise be acted on SILENTLY. This matches the
            // `SetPredication` condition below exactly: where readback is required the host re-sizes
            // from the counters it read back, so predication is never applied and there is nothing to
            // hide. Reporting there would be a false alarm.
            (0 == zstdgpu_IsReadbackRequired(req, 0)) ? 1u : 0u,
            req->frameBase
        );
        ZSTDGPU_KERNEL_SCOPE(UpdateDispatchArgs_Stage0, cmdList,
            cmdList->Dispatch(1, 1, 1);
        );
        PIXEndEvent(cmdList);
    }
    {
        PIXBeginEvent(cmdList, PIX_COLOR_DEFAULT, L"Barrier for [Readback Counters :: After Block Count] and [Parse Compressed Blocks]");
        D3D12_RESOURCE_BARRIER barriers[13];
        uint32_t bc = 0;

        if (zstdgpu_IsReadbackRequired(req, 0))
        {
            // last read by [Update Dispatch Args :: Stage 0]
            // next read by [Readback Counters :: After Block Count]
            setResourceState(barriers, bc ++, req->resData.gpuOnly.Counters, UNORDERED_ACCESS, COPY_SOURCE);
        }
        else
        {
            // last read by [Update Dispatch Args :: Stage 0]
            // next read by [Init Resources :: Stage 1]
            setResourceUavSync(barriers, bc ++, req->resData.gpuOnly.Counters);

            // last written by [Update Dispatch Args :: Stage 0]
            // next read by ExecuteIndirect calls as argument/count buffers
            setResourceState(barriers, bc ++, req->resData.gpuOnly.DispatchArgs, UNORDERED_ACCESS, INDIRECT_AND_SRV);
            setResourceState(barriers, bc ++, req->resData.gpuOnly.DispatchCnts, UNORDERED_ACCESS, INDIRECT_ARGUMENT);

            // last written by [Update Dispatch Args :: Stage 0]
            // next read by Stage 1/2 predication
            setResourceState(barriers, bc ++, req->resData.gpuOnly.Predicate, UNORDERED_ACCESS, PREDICATION);

            // last written by [PrefixSum :: Block Counts]
            // next read by [Parse Frames :: Collect Blocks] as UAV
            setResourceUavSync(barriers, bc ++, req->resData.gpuOnly.PerFrameBlockCountRAW);
            setResourceUavSync(barriers, bc ++, req->resData.gpuOnly.PerFrameBlockCountRAWLookback);
            setResourceUavSync(barriers, bc ++, req->resData.gpuOnly.PerFrameBlockCountRLE);
            setResourceUavSync(barriers, bc ++, req->resData.gpuOnly.PerFrameBlockCountRLELookback);
            setResourceUavSync(barriers, bc ++, req->resData.gpuOnly.PerFrameBlockCountCMP);
            setResourceUavSync(barriers, bc ++, req->resData.gpuOnly.PerFrameBlockCountCMPLookback);
            setResourceUavSync(barriers, bc ++, req->resData.gpuOnly.PerFrameBlockCountAll);
            setResourceUavSync(barriers, bc ++, req->resData.gpuOnly.PerFrameBlockCountAllLookback);
        }
        ZSTDGPU_ASSERT(bc <= _countof(barriers));
        cmdList->ResourceBarrier(bc, barriers);
        PIXEndEvent(cmdList);
    }
    if (zstdgpu_IsReadbackRequired(req, 0))
    {
        PIXBeginEvent(cmdList, PIX_COLOR_DEFAULT, L"[Readback Counters :: After Block Count]");
        zstdgpu_PushReadback(Counters);
        PIXEndEvent(cmdList);
    }
#if ZSTDGPU_ENABLE_TIMESTAMPS
    req->timestampSlot[kzstdgpu_KernelScope_Stage0_End] = d3d12aid_Timestamps_Push(&req->timestamps, cmdList);
#endif
}
void zstdgpu_SubmitStage1(zstdgpu_PerRequestContext req, ID3D12GraphicsCommandList *cmdList)
{
#if ZSTDGPU_ENABLE_TIMESTAMPS
    req->timestampSlot[kzstdgpu_KernelScope_Stage1_Start] = d3d12aid_Timestamps_Push(&req->timestamps, cmdList);
#endif
    /**
     *  NOTE(pamartis): We enable predication only when either Frame Info constants are setup
     *  or single submission mode is requested without providing any up-front information about frame
     *  because in this case the submission happens into a single command list because
     *  `zstdgpu_IsReadbackRequired` returns `0`, so the calling code is free to submit every
     *  stage in a single command list, therefore there's a risk that not sufficiently large
     *  memory was allocated. We use predication on GPU to guard against it.
     *
     *  When Frame Info constants are not set and single submission mode is not requested,
     * `zstdgpu_IsReadbackRequired` returns `1`,
     *  so the calling code must wait for the fence after every stage, so readbacks
     *  get completed, and correct Frame Info constants are read back from GPU to CPU,
     *  so the memory allocation is always correct (unless calling forgets to call `zstdgpu_GetGpuMemoryRequirement`)
     */
    if (0 == zstdgpu_IsReadbackRequired(req, 0))
    {
        cmdList->SetPredication(req->resData.gpuOnly.Predicate, 0 /* Stage 1 predicate */, D3D12_PREDICATION_OP_NOT_EQUAL_ZERO);
    }
    {
        const uint32_t initResourcesStage = 1;

        PIXBeginEvent(cmdList, PIX_COLOR_DEFAULT, L"[Init Resources :: Stage 1]");
        zstdgpu_Bind_InitResources_Stage1(cmdList, req->srts, req->resData.gpuOnly, initResourcesStage);
        ZSTDGPU_KERNEL_SCOPE(InitResources, cmdList,
            cmdList->Dispatch(zstdgpu_InitResources_GetDispatchSizeX(initResourcesStage), 1, 1);
        );

        PIXEndEvent(cmdList);
    }
    {
        PIXBeginEvent(cmdList, PIX_COLOR_DEFAULT, L"[InitResources :: Memset :: Stage 1]");

        // NOTE: Slots 0 (tgOffset) and 1 (workItemCount) are set by command signature via indirect dispatch

        // Group 1: {Raw,Rle}BlockLookback-sized regions
        zstdgpu_Bind_Memset_RawBlockSizePrefixLookback(cmdList, req->srts, req->resData.gpuOnly, /* memset value */0);
        zstdgpu_DispatchIndirect(cmdList, Memset, Memset_RawBlockLookback);

        zstdgpu_Bind_Memset_RleBlockSizePrefixLookback(cmdList, req->srts, req->resData.gpuOnly, /* memset value */0);
        zstdgpu_DispatchIndirect(cmdList, Memset, Memset_RleBlockLookback);

        // Group 2: CmpBlockLookback-sized regions (6 UAV rebinds, same dispatch slot)
        zstdgpu_Bind_Memset_LitGroupEndPerHuffmanTableLookback(cmdList, req->srts, req->resData.gpuOnly, /* memset value */0);
        zstdgpu_DispatchIndirect(cmdList, Memset, Memset_CmpBlockLookback);
        zstdgpu_Bind_Memset_PerSeqStreamFinalOffset1Lookback(cmdList, req->srts, req->resData.gpuOnly, /* memset value */0);
        zstdgpu_DispatchIndirect(cmdList, Memset, Memset_CmpBlockLookback);
        zstdgpu_Bind_Memset_PerSeqStreamFinalOffset2Lookback(cmdList, req->srts, req->resData.gpuOnly, /* memset value */0);
        zstdgpu_DispatchIndirect(cmdList, Memset, Memset_CmpBlockLookback);
        zstdgpu_Bind_Memset_PerSeqStreamFinalOffset3Lookback(cmdList, req->srts, req->resData.gpuOnly, /* memset value */0);
        zstdgpu_DispatchIndirect(cmdList, Memset, Memset_CmpBlockLookback);
        zstdgpu_Bind_Memset_SeqCountPrefixLookback(cmdList, req->srts, req->resData.gpuOnly, /* memset value */0);
        zstdgpu_DispatchIndirect(cmdList, Memset, Memset_CmpBlockLookback);
        zstdgpu_Bind_Memset_BlockSeqCountPrefixLookback(cmdList, req->srts, req->resData.gpuOnly, /* memset value */0);
        zstdgpu_DispatchIndirect(cmdList, Memset, Memset_CmpBlockLookback);
        zstdgpu_Bind_Memset_LitStreamCountPrefixLookback(cmdList, req->srts, req->resData.gpuOnly, /* memset value */0);
        zstdgpu_DispatchIndirect(cmdList, Memset, Memset_CmpBlockLookback);
        zstdgpu_Bind_Memset_HufLitCompactionLookback(cmdList, req->srts, req->resData.gpuOnly, /* memset value */0);
        zstdgpu_DispatchIndirect(cmdList, Memset, Memset_CmpBlockLookback);

        // Group 3: FseIndexLookback{HufW,LLen,Offs,MLen} -- same shape as CmpBlockLookback (lookbackBlockCount uint32 each)
        zstdgpu_Bind_Memset_FseIndexLookbackLLen(cmdList, req->srts, req->resData.gpuOnly, /* memset value */0);
        zstdgpu_DispatchIndirect(cmdList, Memset, Memset_CmpBlockLookback);
        zstdgpu_Bind_Memset_FseIndexLookbackOffs(cmdList, req->srts, req->resData.gpuOnly, /* memset value */0);
        zstdgpu_DispatchIndirect(cmdList, Memset, Memset_CmpBlockLookback);
        zstdgpu_Bind_Memset_FseIndexLookbackMLen(cmdList, req->srts, req->resData.gpuOnly, /* memset value */0);
        zstdgpu_DispatchIndirect(cmdList, Memset, Memset_CmpBlockLookback);

        // Group 4: HufWIdToHufLitId -- init to ~0 marking all potential Huffman table indices as unused. [Parse Compressed Blocks]
        // would fill in this table with corresponding literal blocks.
        zstdgpu_Bind_Memset_HufWIdToHufLitId(cmdList, req->srts, req->resData.gpuOnly, /* memset value */~0u);
        zstdgpu_DispatchIndirect(cmdList, Memset, Memset_CmpBlockCount);

        PIXEndEvent(cmdList);
    }

    {
        PIXBeginEvent(cmdList, PIX_COLOR_DEFAULT, L"[InitResources :: Memset :: Stage 1 :: BlockSize Lookback]");
        // Group 5: BlockSizePrefix lookback (allBlockCount-sized)
        zstdgpu_Bind_Memset_BlockSizePrefixLookback(cmdList, req->srts, req->resData.gpuOnly, /* memset value */0);
        zstdgpu_DispatchIndirect(cmdList, Memset, Memset_AllBlockLookback);

        PIXEndEvent(cmdList);
    }
    if (0 != zstdgpu_GetBatchFseArenaStreamCapacity(req))
    {
        PIXBeginEvent(cmdList, PIX_COLOR_DEFAULT, L"[InitResources :: Memset :: Stage 1 :: FSE Arena Slots]");
        // Marks every FSE arena slot as free for [Decompress Sequences].
        const uint32_t headerDwCount = zstdgpu_FseArena_HeaderDwCount(req->resInfo.FseArena_StreamCount);
        zstdgpu_Bind_Memset_FseArenaHeader(cmdList, req->srts, req->resData.gpuOnly, /* tgOffset */0, /* workItemCount */headerDwCount, /* memset value */0);
        cmdList->Dispatch(ZSTDGPU_TG_COUNT(headerDwCount, kzstdgpu_TgSizeX_Memset), 1, 1);
        PIXEndEvent(cmdList);
    }
    {
        // Resources needed by for Parse Frames
        PIXBeginEvent(cmdList, PIX_COLOR_DEFAULT, L"Barrier for [Parse Frames :: Collect Blocks]");
        D3D12_RESOURCE_BARRIER barriers[2];
        // last written by [Init Resources :: Stage 1]
        // next written/updated by [Parse Frames :: Collect Blocks]
        setResourceUavSync(barriers, 0, req->resData.gpuOnly.Counters);
        // last written by [Parse Frames :: Plan Last Frame]
        // next read by [Parse Frames :: Collect Blocks]
        setResourceUavSync(barriers, 1, req->resData.gpuOnly.PartialDecodeState);
        cmdList->ResourceBarrier(_countof(barriers), barriers);
        PIXEndEvent(cmdList);
    }
    {
        const uint32_t countBlocksOnly = 0;
        PIXBeginEvent(cmdList, PIX_COLOR_DEFAULT, L"[Parse Frames :: Collect Blocks]");

        zstdgpu_Bind_ParseFrames_Stage1(cmdList, req->srts, req->resData.gpuOnly, req->zstdFrameCount, req->resInfo.CompressedData_ByteSize, countBlocksOnly, req->partialFlags, req->partialLastFrameLimit, (0 != req->partialFlags) ? req->partialBlockSlots : ~0u, req->frameBase, req->resumeTag);
        ZSTDGPU_KERNEL_SCOPE(ParseFrames, cmdList,
            cmdList->Dispatch(ZSTDGPU_TG_COUNT(req->zstdFrameCount, kzstdgpu_TgSizeX_ParseCompressedBlocks), 1, 1);
        );
        PIXEndEvent(cmdList);
    }
    {
        PIXBeginEvent(cmdList, PIX_COLOR_DEFAULT, L"Barrier with Resources for [Parse Compressed Blocks] and [Memcpy RAW blocks, Memset RLE blocks]");
        D3D12_RESOURCE_BARRIER barriers[29];

        uint32_t bc = 0;
        {
            // last written by [Parse Frames :: Collect Blocks]
            // next written/updated by [Parse Compressed Blocks] with non-intersecting memory ranges with [Parse Frames :: Collect Blocks]
            // so TODO: check if can remove
            setResourceUavSync(barriers, bc ++, req->resData.gpuOnly.Counters);
            // last written by [Init Resources :: Stage 1]
            // next written/updated by [Parse Compressed Blocks] with non-intersecting memory range with [Init Resources :: Stage 1]
            // so TODO: check if can remove
            setResourceUavSync(barriers, bc ++, req->resData.gpuOnly.FseInfos);
            setResourceUavSync(barriers, bc ++, req->resData.gpuOnly.FseProbs);
            // last written by [InitResources :: Memset :: Stage 1] into Lookback and [Parse Frames :: Collect Blocks] into payload
            // next written/updated by [Prefix RAW/RLE Block Sizes]
            setResourceUavSync(barriers, bc ++, req->resData.gpuOnly.RawBlockSizePrefix);
            setResourceUavSync(barriers, bc ++, req->resData.gpuOnly.RawBlockSizePrefixLookback);
            setResourceUavSync(barriers, bc ++, req->resData.gpuOnly.RleBlockSizePrefix);
            setResourceUavSync(barriers, bc ++, req->resData.gpuOnly.RleBlockSizePrefixLookback);
            // last written by [InitResources :: Memset :: Stage 1]
            // next written/updated by [Propagate FSE Index]
            setResourceUavSync(barriers, bc ++, req->resData.gpuOnly.FseIndexLookbackLLen);
            setResourceUavSync(barriers, bc ++, req->resData.gpuOnly.FseIndexLookbackOffs);
            setResourceUavSync(barriers, bc ++, req->resData.gpuOnly.FseIndexLookbackMLen);
            // last written by [InitResources :: Memset :: Stage 1] to initialise "lookback" region.
            // next written/updated by [Compute `Per-Huffman Table` Literal Stream Count Prefix]
            setResourceUavSync(barriers, bc ++, req->resData.gpuOnly.LitGroupEndPerHuffmanTable);
            setResourceUavSync(barriers, bc ++, req->resData.gpuOnly.LitGroupEndPerHuffmanTableLookback);
            // last written by [Parse Frames :: Collect Blocks]
            // next read by [Parse Compressed Blocks]
            setResourceUavToSrvSync(barriers, bc ++, req->resData.gpuOnly.BlocksCMPRefs);
            // last bound as UAV to [Parse Frames :: Collect Blocks]
            // next read by [Parse Compressed Blocks]
            setResourceUavToSrvSync(barriers, bc ++, req->resData.gpuOnly.PerFrameBlockCountCMP);
            // last bound as UAV to [Parse Frames :: Collect Blocks]
            // next read by [Prefix Sequence Offsets] and [Finalise Sequence Offsets]
            setResourceUavToSrvSync(barriers, bc ++, req->resData.gpuOnly.PerFrameBlockCountAll);
            // last written by [InitResources :: Memset :: Stage 1]
            // next written/updated by [Parse Compressed Blocks]
            setResourceUavSync(barriers, bc ++, req->resData.gpuOnly.SeqCountPrefixLookback);
            setResourceUavSync(barriers, bc ++, req->resData.gpuOnly.BlockSeqCountPrefixLookback);
            setResourceUavSync(barriers, bc ++, req->resData.gpuOnly.LitStreamCountPrefixLookback);
            setResourceUavSync(barriers, bc ++, req->resData.gpuOnly.HufLitCompactionLookback);
            setResourceUavSync(barriers, bc ++, req->resData.gpuOnly.HufWIdToHufLitId);
            // last written by [Parse Frames :: Collect Blocks]
            // next read by [Parse Compressed Blocks] -- to be able to get global index to index into BlockSizePrefix
            setResourceUavToSrvSync(barriers, bc ++, req->resData.gpuOnly.GlobalBlockIndexPerCmpBlock);
            // last written by [Parse Frames :: Collect Blocks]
            // next written/updated by [Parse Compressed Blocks] - sets literal size to be uncompressed block size
            setResourceUavSync(barriers, bc ++, req->resData.gpuOnly.BlockSizePrefix);
            setResourceUavSync(barriers, bc ++, req->resData.gpuOnly.BlockSizePrefixLookback);
            if (0 == zstdgpu_IsReadbackRequired(req, 1))
            {
                // last written by [Parse Frames :: Collect Blocks]
                // next read by [Memcpy RAW blocks, Memset RLE blocks]
                setResourceUavToSrvSync(barriers, bc ++, req->resData.gpuOnly.BlocksRAWRefs);
                setResourceUavToSrvSync(barriers, bc ++, req->resData.gpuOnly.BlocksRLERefs);
                setResourceUavToSrvSync(barriers, bc ++, req->resData.gpuOnly.GlobalBlockIndexPerRawBlock);
                setResourceUavToSrvSync(barriers, bc ++, req->resData.gpuOnly.GlobalBlockIndexPerRleBlock);
                // last read by [Parse Frames :: Collect Blocks] as UAV
                // next read by [Memcpy RAW blocks, Memset RLE blocks]
                setResourceUavToSrvSync(barriers, bc ++, req->resData.gpuOnly.PerFrameBlockCountRAW);
                setResourceUavToSrvSync(barriers, bc ++, req->resData.gpuOnly.PerFrameBlockCountRLE);
            }
        }

        ZSTDGPU_ASSERT(bc <= _countof(barriers));
        cmdList->ResourceBarrier(bc, barriers);
        PIXEndEvent(cmdList);
    }

    {
        PIXBeginEvent(cmdList, PIX_COLOR_DEFAULT, L"[Parse Compressed Blocks]");
        zstdgpu_Bind_ParseCompressedBlocks_Stage1(cmdList, req->srts, req->resData.gpuOnly, req->resInfo.CompressedData_ByteSize, req->zstdFrameCount);
        // NOTE: Slots 0 (tgOffset) and 1 (workItemCount) are set by command signature via indirect dispatch

        ZSTDGPU_KERNEL_SCOPE(ParseCompressedBlocks, cmdList,
            zstdgpu_DispatchIndirect(cmdList, ParseCompressedBlocks, ParseCompressedBlocks);
        );
        PIXEndEvent(cmdList);
    }

    {
        PIXBeginEvent(cmdList, PIX_COLOR_DEFAULT, L"[Prefix RAW/RLE Block Sizes]");

        // NOTE: Slots 0 (tgOffset) and 1 (workItemCount) are set by command signature via indirect dispatch
        ZSTDGPU_KERNEL_SCOPE(PrefixBlockSizesRAW_RLE, cmdList,
            zstdgpu_Bind_PrefixSum_BlockSizesRaw(cmdList, req->srts, req->resData.gpuOnly, /* outputInclusive */0);
            zstdgpu_DispatchIndirect(cmdList, PrefixSum, PrefixBlockSizesRAW);

            zstdgpu_Bind_PrefixSum_BlockSizesRle(cmdList, req->srts, req->resData.gpuOnly, /* outputInclusive */0);
            zstdgpu_DispatchIndirect(cmdList, PrefixSum, PrefixBlockSizesRLE);
        );

        PIXEndEvent(cmdList);
    }

    {
        PIXBeginEvent(cmdList, PIX_COLOR_DEFAULT, L"Barrier for [Readback Counters :: After Block Parse] and [Update Dispatch Args] and [Compute `Per-Huffman Table` Literal Stream Count Prefix]");
        D3D12_RESOURCE_BARRIER barriers[21];
        uint32_t bc = 0;
        {
            // last written by [Parse Compressed Blocks]
            // next read by [Update Dispatch Args :: Stage 1] as UAV
            setResourceUavSync(barriers, bc ++, req->resData.gpuOnly.Counters);
            // last written by [Parse Frames :: Collect Blocks] (every frame's status)
            // next read and conditionally overwritten by [Update Dispatch Args :: Stage 1]
            setResourceUavSync(barriers, bc ++, req->resData.gpuOnly.FrameStatus);
            // last written by [Parse Compressed Blocks]
            // next written/updated by [Decompress Sequences]
            setResourceUavSync(barriers, bc ++, req->resData.gpuOnly.BlockSizePrefix);
            setResourceUavSync(barriers, bc ++, req->resData.gpuOnly.BlockSizePrefixLookback);
            // last written by [Parse Compressed Blocks]
            // next read by [Prefix Sequence Offsets]
            setResourceUavToSrvSync(barriers, bc ++, req->resData.gpuOnly.PerFrameSeqStreamMinIdx);
            // last written by [Parse Compressed Blocks]
            // next read by [Write Frame Resume State]
            setResourceUavToSrvSync(barriers, bc ++, req->resData.gpuOnly.PerFrameSeqStreamMaxIdx);
            // last written by [Prefix RAW/RLE Block Sizes]
            // next read by [Memcpy RAW blocks, Memset RLE blocks]
            if (0 == zstdgpu_IsReadbackRequired(req, 1))
            {
                setResourceUavToSrvSync(barriers, bc ++, req->resData.gpuOnly.RawBlockSizePrefix);
                setResourceUavToSrvSync(barriers, bc ++, req->resData.gpuOnly.RleBlockSizePrefix);
            }

            // last written by [Init Resources :: Stage 1] with zero values to lookback data
            // next written by [Decompress Sequences] with encoded "final" offsets per block
            setResourceUavSync(barriers, bc ++, req->resData.gpuOnly.PerSeqStreamFinalOffset1);
            setResourceUavSync(barriers, bc ++, req->resData.gpuOnly.PerSeqStreamFinalOffset1Lookback);
            setResourceUavSync(barriers, bc ++, req->resData.gpuOnly.PerSeqStreamFinalOffset2);
            setResourceUavSync(barriers, bc ++, req->resData.gpuOnly.PerSeqStreamFinalOffset2Lookback);
            setResourceUavSync(barriers, bc ++, req->resData.gpuOnly.PerSeqStreamFinalOffset3);
            setResourceUavSync(barriers, bc ++, req->resData.gpuOnly.PerSeqStreamFinalOffset3Lookback);
            // last written by [Parse Compressed Blocks]
            // next read by [Finalise Sequence Offsets]
            setResourceUavToSrvSync(barriers, bc ++, req->resData.gpuOnly.PerSeqStreamSeqStart);

            // last written by [Parse Compressed Blocks] with un-propagated values
            // next read+written by [Propagate FSE Index] (in-place propagation, indexed by sequence stream)
            setResourceUavSync(barriers, bc ++, req->resData.gpuOnly.SeqStreamToLLenFseId);
            setResourceUavSync(barriers, bc ++, req->resData.gpuOnly.SeqStreamToOffsFseId);
            setResourceUavSync(barriers, bc ++, req->resData.gpuOnly.SeqStreamToMLenFseId);
            // last written by [Parse Compressed Blocks] with un-propagated values
            // next read by [Propagate FSE Index] HufW dispatch (in-place propagation, indexed by cmp block)
            //setResourceUavToSrvCopyIndirectSync(barriers, bc ++, req->resData.gpuOnly.HufLitIdToHufWId_DBG);
        }

        // last read by ExecuteIndirect as INDIRECT_ARGUMENT
        // next written by [Update Dispatch Args :: Stage 1]
        setResourceState(barriers, bc ++, req->resData.gpuOnly.DispatchArgs, INDIRECT_AND_SRV, UNORDERED_ACCESS);
        setResourceState(barriers, bc ++, req->resData.gpuOnly.DispatchCnts, INDIRECT_ARGUMENT, UNORDERED_ACCESS);

        if (0 == zstdgpu_IsReadbackRequired(req, 0))
        {
            // last read by SetPredication as PREDICATION
            // next written by [Update Dispatch Args :: Stage 1]
            setResourceState(barriers, bc ++, req->resData.gpuOnly.Predicate, PREDICATION, UNORDERED_ACCESS);
        }

        ZSTDGPU_ASSERT(bc <= _countof(barriers));
        cmdList->ResourceBarrier(bc, barriers);
        PIXEndEvent(cmdList);
    }

    {
        PIXBeginEvent(cmdList, PIX_COLOR_DEFAULT, L"[Update Dispatch Args :: Stage 1]");

        /*
         *  The arena occupancy check needs the size stage 2 will allocate. On the per-stage
         *  submission path stage 2 has not been sized yet when stage 1 is recorded, so the size is
         *  derived here from the same inputs stage-2 sizing uses. When stage 1 needs a readback,
         *  stage 2 is sized from the counters read back, its predicate is never applied and
         *  nothing is reported, so the value passed is irrelevant.
         */
        uint32_t arenaByteCount = req->resInfo.DecompressedLiterals_ByteSize;
        if (0 == zstdgpu_IsReadbackRequired(req, 1))
        {
            uint32_t cntLit, cntSeq, arenaBytes;
            zstdgpu_RecomputeAndRetrieveBlockInfoConstants(&cntLit, &cntSeq, &arenaBytes, req);
            arenaByteCount = zstdgpu_ResourceInfo_Stage_2_ArenaByteCount(cntLit, cntSeq, arenaBytes);
        }

        uint32_t limRaw, limRle, limCmp, limLit, limSeq;
        zstdgpu_GetCountLimits(&limRaw, &limRle, &limCmp, &limLit, &limSeq, req);
        zstdgpu_Bind_UpdateDispatchArgs(cmdList, req->srts, req->resData.gpuOnly,
            zstdgpu_UsesFseArenaKernel(req) ? req->DecompressSequencesFseArena_StreamsPerGroup : req->DecompressSequences_StreamsPerGroup,
            1 /* stage */,
            limCmp,
            limRaw,
            limRle,
            limLit,
            limSeq,
            req->executeIndirectWorkaround,
            arenaByteCount,
            req->zstdFrameCount,
            // Matches the stage 2 `SetPredication` condition -- see the stage 0 site for why.
            (0 == zstdgpu_IsReadbackRequired(req, 1)) ? 1u : 0u,
            req->frameBase
        );
        ZSTDGPU_KERNEL_SCOPE(UpdateDispatchArgs_Stage1, cmdList,
            cmdList->Dispatch(1, 1, 1);
        );
        PIXEndEvent(cmdList);
    }

    {
        PIXBeginEvent(cmdList, PIX_COLOR_DEFAULT, L"Barrier for [Propagate FSE Index] and [Compute `Per-Huffman Table` Literal Stream Count Prefix]");
        D3D12_RESOURCE_BARRIER barriers[4];
        uint32_t bc = 0;
        // last written by [Update Dispatch Args]
        // next read by [Propagate FSE Index] / [Compute `Per-Huffman Table` Literal Stream Count Prefix] via ExecuteIndirect
        setResourceState(barriers, bc ++, req->resData.gpuOnly.DispatchArgs, UNORDERED_ACCESS, INDIRECT_AND_SRV);
        setResourceState(barriers, bc ++, req->resData.gpuOnly.DispatchCnts, UNORDERED_ACCESS, INDIRECT_ARGUMENT);

        if (0 == zstdgpu_IsReadbackRequired(req, 1))
        {
            // last written by [Update Dispatch Args :: Stage 1]
            // next read by SetPredication as PREDICATION
            setResourceState(barriers, bc ++, req->resData.gpuOnly.Predicate, UNORDERED_ACCESS, PREDICATION);
        }
        else
        {
            // last read by [Update Dispatch Args :: Stage 1] as UAV
            // next read by [Readback Counters :: After Block Parse]
            setResourceState(barriers, bc ++, req->resData.gpuOnly.Counters, UNORDERED_ACCESS, COPY_SOURCE);
        }

        ZSTDGPU_ASSERT(bc <= _countof(barriers));
        cmdList->ResourceBarrier(bc, barriers);
        PIXEndEvent(cmdList);
    }

    {
        PIXBeginEvent(cmdList, PIX_COLOR_DEFAULT, L"[Propagate FSE Index]");

        ZSTDGPU_KERNEL_SCOPE(PropagateFseIndex, cmdList,
        {
            // NOTE: Slot 0 (tgOffset, workItemCount) is set by command signature via indirect dispatch

            // Propagate LLen FSE indices across sequence streams
            zstdgpu_Bind_PropagateFseIndex_LLen(cmdList, req->srts, req->resData.gpuOnly);
            zstdgpu_DispatchIndirect(cmdList, PropagateFseIndex, PropagateFseIndex);

            // Propagate Offs FSE indices across sequence streams
            zstdgpu_Bind_PropagateFseIndex_Offs(cmdList, req->srts, req->resData.gpuOnly);
            zstdgpu_DispatchIndirect(cmdList, PropagateFseIndex, PropagateFseIndex);

            // Propagate MLen FSE indices across sequence streams
            zstdgpu_Bind_PropagateFseIndex_MLen(cmdList, req->srts, req->resData.gpuOnly);
            zstdgpu_DispatchIndirect(cmdList, PropagateFseIndex, PropagateFseIndex);
        });
        PIXEndEvent(cmdList);
    }

    {
        PIXBeginEvent(cmdList, PIX_COLOR_DEFAULT, L"Barrier for [Compute `Per-Huffman Table` Literal Stream Group Count Prefix]");
        D3D12_RESOURCE_BARRIER barriers[2];
        uint32_t bc = 0;
        // last written by [Parse Compressed Blocks]
        // next read by [Compute `Per-Huffman Table` Literal Stream Group Count Prefix]
        setResourceUavToSrvSync(barriers, bc ++, req->resData.gpuOnly.HufWIdToHufLitId);
        setResourceUavToSrvSync(barriers, bc ++, req->resData.gpuOnly.HufLitIdToLitStreamId);
        ZSTDGPU_ASSERT(bc <= _countof(barriers));
        cmdList->ResourceBarrier(bc, barriers);
        PIXEndEvent(cmdList);
    }

    // Unset predication
    if (0 == zstdgpu_IsReadbackRequired(req, 0))
    {
        cmdList->SetPredication(NULL, 0, D3D12_PREDICATION_OP_EQUAL_ZERO);
    }

    if (zstdgpu_IsReadbackRequired(req, 1))
    {
        PIXBeginEvent(cmdList, PIX_COLOR_DEFAULT, L"[Readback Counters :: After Block Parse]");
        zstdgpu_PushReadback(Counters);
        PIXEndEvent(cmdList);
    }
#if ZSTDGPU_ENABLE_TIMESTAMPS
    req->timestampSlot[kzstdgpu_KernelScope_Stage1_End] = d3d12aid_Timestamps_Push(&req->timestamps, cmdList);
#endif
}

void zstdgpu_SubmitStage2(zstdgpu_PerRequestContext req, ID3D12GraphicsCommandList *cmdList)
{
#if ZSTDGPU_ENABLE_TIMESTAMPS
    req->timestampSlot[kzstdgpu_KernelScope_Stage2_Start] = d3d12aid_Timestamps_Push(&req->timestamps, cmdList);
#endif
    // NOTE(pamartis): enable predication for stage2 in case when either single submission mode is requested or
    // block information is specified
    if (0 == zstdgpu_IsReadbackRequired(req, 1))
    {
        cmdList->SetPredication(req->resData.gpuOnly.Predicate, sizeof(uint64_t) /* Stage 2 predicate */, D3D12_PREDICATION_OP_NOT_EQUAL_ZERO);
    }

    {
        /*
         *  Zero the per-frame resume state: every frame starts with the frame-start repeat offsets and at
         *  its first output byte. A partial decode then seeds its resumed first frame from the record, whose
         *  offsets and cursor are laid out exactly like a frame's entry here.
         */
        PIXBeginEvent(cmdList, PIX_COLOR_DEFAULT, L"[Memset :: Frame Resume State]");

        const uint32_t resumeDwordCount = req->zstdFrameCount * kzstdgpu_FrameResumeDwordCount;
        zstdgpu_Bind_Memset_FrameResumeState(cmdList, req->srts, req->resData.gpuOnly, /* tgOffset */0, /* workItemCount */resumeDwordCount, /* memset value */0);
        cmdList->Dispatch(ZSTDGPU_TG_COUNT(resumeDwordCount, kzstdgpu_TgSizeX_Memset), 1, 1);

        D3D12_RESOURCE_BARRIER barriers[2];
        setResourceUavSync(barriers, 0, req->resData.gpuOnly.FrameResumeState);
        cmdList->ResourceBarrier(1, barriers);

        if (0 != (req->partialFlags & kzstdgpu_PartialDecodeFlag_ResumeFirstFrame))
        {
            setResourceState(barriers, 0, req->resData.gpuOnly.FrameResumeState, UNORDERED_ACCESS, COPY_DEST);
            setResourceState(barriers, 1, req->resData.gpuOnly.PartialDecodeState, UNORDERED_ACCESS, COPY_SOURCE);
            cmdList->ResourceBarrier(_countof(barriers), barriers);
            cmdList->CopyBufferRegion(req->resData.gpuOnly.FrameResumeState, 0, req->resData.gpuOnly.PartialDecodeState,
                                      kzstdgpu_ResumeRecord_Offset1 * sizeof(uint32_t), kzstdgpu_FrameResumeDwordCount * sizeof(uint32_t));
            setResourceState(barriers, 0, req->resData.gpuOnly.FrameResumeState, COPY_DEST, UNORDERED_ACCESS);
            setResourceState(barriers, 1, req->resData.gpuOnly.PartialDecodeState, COPY_SOURCE, UNORDERED_ACCESS);
            cmdList->ResourceBarrier(_countof(barriers), barriers);
        }

        PIXEndEvent(cmdList);
    }

    {
        PIXBeginEvent(cmdList, PIX_COLOR_DEFAULT, L"[Compute `Per-Huffman Table` Literal Stream Count Prefix]");

        // NOTE: Slots 0 (tgOffset) and 1 (workItemCount) are set by command signature via indirect dispatch
        // Prefix boundaries must use the stride of the selected literal shader variant.
        const uint32_t literalsPerGroup = req->DecompressLiterals_StreamsPerGroup;
        zstdgpu_Bind_ComputePrefixSum(cmdList, req->srts, req->resData.gpuOnly, literalsPerGroup);

        ZSTDGPU_KERNEL_SCOPE(ComputePrefixSum, cmdList,
            zstdgpu_DispatchIndirect(cmdList, ComputePrefixSum, ComputePrefixSum);
        );
        PIXEndEvent(cmdList);
    }

    // NOTE(pamartis): `ComputePrefixSum` writes `DecompressLiteralsGroups` to `Counters`.
    // A separate `UpdateDispatchArgs` pass populates `DecompressLiterals` dispatch slot
    // because `ComputePrefixSum` can't write DispatchArgs (it's in INDIRECT_ARGUMENT state).
    {
        PIXBeginEvent(cmdList, PIX_COLOR_DEFAULT, L"Barrier for [Update Dispatch Args :: DecompressLiterals]");
        D3D12_RESOURCE_BARRIER barriers[3];
        // last written by [Compute `Per-Huffman Table` Literal Stream Count Prefix]
        // next read by [Update Dispatch Args :: DecompressLiterals]
        setResourceUavSync(barriers, 0, req->resData.gpuOnly.Counters);
        // last read by [Compute `Per-Huffman Table` Literal Stream Count Prefix] as INDIRECT_ARGUMENT
        // next written by [Update Dispatch Args :: DecompressLiterals]
        setResourceState(barriers, 1, req->resData.gpuOnly.DispatchArgs, INDIRECT_AND_SRV, UNORDERED_ACCESS);
        setResourceState(barriers, 2, req->resData.gpuOnly.DispatchCnts, INDIRECT_ARGUMENT, UNORDERED_ACCESS);
        cmdList->ResourceBarrier(_countof(barriers), barriers);
        PIXEndEvent(cmdList);
    }

    {
        PIXBeginEvent(cmdList, PIX_COLOR_DEFAULT, L"[Update Dispatch Args :: DecompressLiterals]");
        uint32_t limRaw, limRle, limCmp, limLit, limSeq;
        zstdgpu_GetCountLimits(&limRaw, &limRle, &limCmp, &limLit, &limSeq, req);
        (void)limLit;
        (void)limSeq;
        zstdgpu_Bind_UpdateDispatchArgs(cmdList, req->srts, req->resData.gpuOnly,
            req->DecompressSequences_StreamsPerGroup,
            2 /* stage */,
            limCmp,
            limRaw,
            limRle,
            /* litByteCountMax, unused for stage == 2 */0,
            /* seqElemCountMax, unused for stage == 2 */0,
            req->executeIndirectWorkaround,
            /* arenaByteCount,  unused for stage == 2 */0,
            req->zstdFrameCount,
            /* reportsScratchOverflow: stage 2 performs no overflow check */0u,
            req->frameBase
        );
        ZSTDGPU_KERNEL_SCOPE(UpdateDispatchArgs_DecompressLiterals, cmdList,
            cmdList->Dispatch(1, 1, 1);
        );
        PIXEndEvent(cmdList);
    }

    {
        PIXBeginEvent(cmdList, PIX_COLOR_DEFAULT, L"Barrier with Resources for [Init FSE Table] and [Group Lilteral Streams]");
        D3D12_RESOURCE_BARRIER barriers[18];
        uint32_t bc = 0;
        // last written by [Update Dispatch Args] and [Compute `Per-Huffman Table` Literal Stream Count Prefix]
        // next read by [Group Lilteral Streams] and [Init FSE Table] and [Decompress Literals]
        setResourceUavToSrvCopyIndirectSync(barriers, bc ++, req->resData.gpuOnly.Counters);
        // last written by [Update Dispatch Args] and [Compute `Per-Huffman Table` Literal Stream Count Prefix]
        // next read by ExecuteIndirect calls as argument buffer
        setResourceState(barriers, bc ++, req->resData.gpuOnly.DispatchArgs, UNORDERED_ACCESS, INDIRECT_AND_SRV);
        // last written by [Update Dispatch Args] and [Compute `Per-Huffman Table` Literal Stream Count Prefix]
        // next read by ExecuteIndirect calls as count buffer
        setResourceState(barriers, bc ++, req->resData.gpuOnly.DispatchCnts, UNORDERED_ACCESS, INDIRECT_ARGUMENT);
        // last written by [Parse Compressed Blocks]
        // next read by [Init FSE Table]
        // CAN MOVE EARLIER
        setResourceUavToSrvSync(barriers, bc ++, req->resData.gpuOnly.FseProbs);
        setResourceUavToSrvSync(barriers, bc ++, req->resData.gpuOnly.FseInfos);
        // last written by [Parse Compressed Blocks]
        // next read by [Init Huffman Table and Decompress Literals] and [DEBUG READBACK]
        setResourceUavToSrvSync(barriers, bc ++, req->resData.gpuOnly.CompressedBlocks);
        // last written by [Parse Compressed Blocks]
        // next read by [Decompress Huffman Weights] and [Decode Uncompressed Huffman Weights] and [DEBUG READBACK]
        setResourceUavToSrvSync(barriers, bc ++, req->resData.gpuOnly.HufRefs);
        // last written by [Compute `Per-Huffman Table` Literal Stream Count Prefix]
        // next read by [Init Huffman Table and Decompress Literals]
        setResourceUavToSrvSync(barriers, bc ++, req->resData.gpuOnly.LitGroupEndPerHuffmanTable);
        // last written by [Parse Compressed Blocks]
        // next read by [Init Huffman Table and Decompress Literals]
        setResourceUavToSrvSync(barriers, bc ++, req->resData.gpuOnly.LitRefs);
        // NOTE: HufWIdToHufLitId + HufLitIdToLitStreamId were already transitioned UAV->SRV before
        // [Compute Prefix Sum] and stay SRV for [Init Huffman Table and Decompress Literals].
        // last written by [Parse Compressed Blocks]
        // next read by [Decompress Sequences]
        setResourceUavToSrvSync(barriers, bc ++, req->resData.gpuOnly.SeqStreamToRef);
        // last written by [Propagate FSE Index]
        // next read by [Decompress Sequences]
        setResourceUavToSrvSync(barriers, bc ++, req->resData.gpuOnly.SeqStreamToLLenFseId);
        setResourceUavToSrvSync(barriers, bc ++, req->resData.gpuOnly.SeqStreamToOffsFseId);
        setResourceUavToSrvSync(barriers, bc ++, req->resData.gpuOnly.SeqStreamToMLenFseId);
        setResourceUavToSrvSync(barriers, bc ++, req->resData.gpuOnly.SeqStreamToBlockId);
        // last written by [Parse Compressed Blocks]
        // next read by [Write Frame Resume] (partial decode)
        setResourceUavToSrvSync(barriers, bc ++, req->resData.gpuOnly.BlockTableDefs);
        // last written by [Parse Compressed Blocks]
        // next written by [Decompress Huffman Weights] and read as UAV by [Decode Uncompressed Huffman Weights]
        setResourceUavSync(barriers, bc ++, req->resData.gpuOnly.DecompressedHuffmanWeightCount);

        ZSTDGPU_ASSERT(bc <= _countof(barriers));
        cmdList->ResourceBarrier(bc, barriers);
        PIXEndEvent(cmdList);
    }

    {
        // Run FSE Table Initialisation
        ZSTDGPU_KERNEL_SCOPE(InitFseTable, cmdList,
        {
            PIXBeginEvent(cmdList, PIX_COLOR_DEFAULT, L"[Init FSE Table]");
            zstdgpu_Bind_InitFseTable_Stage2(cmdList, req->srts, req->resData.gpuOnly, 0u);
            // NOTE: we run 4 ExecuteIndirects (per argument) in order to be able to (but we don't do this for prototype)
            // switch PSO to more optimial (depending on maximal FSE table size) because D3D12 doesn't allow to switch PSOs in ExecuteIndirect.

            // NOTE: Slots 0 (tgOffset) and 1 (workItemCount) are set by command signature via indirect dispatch.
            // Slot 2 = table type (0=HufW, 1=LLen, 2=Offs, 3=MLen); the shader derives the bases from Counters.

            PIXBeginEvent(cmdList, PIX_COLOR_DEFAULT, L"FSEs for Huffman Weights");
            cmdList->SetComputeRoot32BitConstant(kzstdgpu_SrtConstsRootSlot_InitFseTable, 0u /* HufW */, 2);
            zstdgpu_DispatchIndirect(cmdList, InitFseTable, FseHufW);
            PIXEndEvent(cmdList);

            // [Decompress Sequences] builds its own sequence tables in the FSE arena.
            if (0 == zstdgpu_GetBatchFseArenaStreamCapacity(req))
            {
                PIXBeginEvent(cmdList, PIX_COLOR_DEFAULT, L"FSEs for Literal Lengths");
                cmdList->SetComputeRoot32BitConstant(kzstdgpu_SrtConstsRootSlot_InitFseTable, 1u /* LLen */, 2);
                zstdgpu_DispatchIndirect(cmdList, InitFseTable, FseLLen);
                PIXEndEvent(cmdList);

                PIXBeginEvent(cmdList, PIX_COLOR_DEFAULT, L"FSEs for Offsets");
                cmdList->SetComputeRoot32BitConstant(kzstdgpu_SrtConstsRootSlot_InitFseTable, 2u /* Offs */, 2);
                zstdgpu_DispatchIndirect(cmdList, InitFseTable, FseOffs);
                PIXEndEvent(cmdList);

                PIXBeginEvent(cmdList, PIX_COLOR_DEFAULT, L"FSEs for Match Lengths");
                cmdList->SetComputeRoot32BitConstant(kzstdgpu_SrtConstsRootSlot_InitFseTable, 3u /* MLen */, 2);
                zstdgpu_DispatchIndirect(cmdList, InitFseTable, FseMLen);
                PIXEndEvent(cmdList);
            }
            PIXEndEvent(cmdList);
        });
    }

    // Needed by readback
    {
        PIXBeginEvent(cmdList, PIX_COLOR_DEFAULT, L"Barrier with Resources for [Huffman Weights Decompression] and [Decompress Literals]");
        D3D12_RESOURCE_BARRIER barriers[1];
        // last written by [Init FSE Table]
        // next read by [Decompress Huffman Weights] and [Decompress Sequences]
        setResourceUavToSrvSync(barriers, 0, req->resData.gpuOnly.FseElems);
        cmdList->ResourceBarrier(_countof(barriers), barriers);
        PIXEndEvent(cmdList);
    }

    // Run Decompression of FSE-compressed Huffman Weights
    {
        PIXBeginEvent(cmdList, PIX_COLOR_DEFAULT, L"[Decompress Huffman Weights]");
        // NOTE: Slots 0 (tgOffset) and 1 (workItemCount) are set by command signature via indirect dispatch
        zstdgpu_Bind_DecompressHuffmanWeights_Stage2(cmdList, req->srts, req->resData.gpuOnly);

        ZSTDGPU_KERNEL_SCOPE(DecompressHuffmanWeights, cmdList,
            zstdgpu_DispatchIndirect(cmdList, DecompressHuffmanWeights, DecompressHuffmanWeights);
        );
        PIXEndEvent(cmdList);
    }
    // Run Decoding of Uncompressed Huffman Weights (can merge with FSE decompression before barrier)
    {
        PIXBeginEvent(cmdList, PIX_COLOR_DEFAULT, L"[Decode Uncompressed Huffman Weights]");
        // NOTE: Slots 0 (tgOffset) and 1 (workItemCount) are set by command signature via indirect dispatch
        zstdgpu_Bind_DecodeHuffmanWeights_Stage2(cmdList, req->srts, req->resData.gpuOnly, req->resInfo.CompressedData_ByteSize);

        ZSTDGPU_KERNEL_SCOPE(DecodeHuffmanWeights, cmdList,
            zstdgpu_DispatchIndirect(cmdList, DecodeHuffmanWeights, DecodeHuffmanWeights);
        );
        PIXEndEvent(cmdList);
    }

    // Needed by Initialisation of Huffman Tables
    {
        PIXBeginEvent(cmdList, PIX_COLOR_DEFAULT, L"Barrier with Resources for [Init Huffman Table]");
        D3D12_RESOURCE_BARRIER barriers[3];
        uint32_t bc = 0;
        // last written by [Decompress Huffman Weights] and [Decode Uncompressed Huffman Weights]
        // next read by [Init Huffman Table and Decompress Literals]
        setResourceUavToSrvSync(barriers, bc++, req->resData.gpuOnly.DecompressedHuffmanWeights);
        // last written by [Decompress Huffman Weights]
        // next read by [Init Huffman Table and Decompress Literals]
        setResourceUavToSrvSync(barriers, bc++, req->resData.gpuOnly.DecompressedHuffmanWeightCount);
        if (0 != zstdgpu_GetBatchFseArenaStreamCapacity(req))
        {
            // last written by [InitResources :: Memset :: Stage 1 :: FSE Arena Slots]
            // next read/written by [Decompress Sequences]. Issued here, ahead of both concurrent passes: drivers
            // implement a UAV barrier as a wait for all prior dispatches, so one between [Decompress Sequences] and
            // [Decompress Literals] would serialise them.
            setResourceUavSync(barriers, bc++, req->resData.gpuOnly.FseArena);
        }
        cmdList->ResourceBarrier(bc, barriers);
        PIXEndEvent(cmdList);
    }

    // NOTE(pamartis): (can run in parallel with FSE-compressed Huffman Weight Decompression, right after FSE table initialisation)
    // No barrier between this pass and [Decompress Literals]: they share no resource (literals and sequence records
    // occupy opposite ends of DecompressedLiterals, separated by the guard band), so the two run concurrently.
    // Dispatched first: groups launch in dispatch order, so once the groups of the two passes do not all fit on the
    // GPU together, the groups of the second pass wait for groups to finish. The sequence streams are the longest
    // serial chains of the two passes, so they all start at once and the literal groups fill in around them.
    {
        PIXBeginEvent(cmdList, PIX_COLOR_DEFAULT, L"[Decompress Sequences]");
        // NOTE: Slots 0 (tgOffset) and 1 (workItemCount) are set by command signature via indirect dispatch
        if (zstdgpu_UsesFseArenaKernel(req))
        {
            // Same SRT as the default kernel: only the pipeline differs.
            zstdgpu_Srts srts = req->srts;
            srts.DecompressSequences = req->DecompressSequencesFseArena;
            zstdgpu_Bind_DecompressSequences_Stage2(cmdList, srts, req->resData.gpuOnly, req->resInfo.FseArena_StreamCount, zstdgpu_ArenaTopDwords(&req->resInfo));

            ZSTDGPU_KERNEL_SCOPE(DecompressSequences, cmdList,
                zstdgpu_DispatchIndirect(cmdList, DecompressSequencesFseArena, DecompressSequences);
            );
        }
        else
        {
            zstdgpu_Bind_DecompressSequences_Stage2(cmdList, req->srts, req->resData.gpuOnly, req->resInfo.FseArena_StreamCount, zstdgpu_ArenaTopDwords(&req->resInfo));

            ZSTDGPU_KERNEL_SCOPE(DecompressSequences, cmdList,
                zstdgpu_DispatchIndirect(cmdList, DecompressSequences, DecompressSequences);
            );
        }
        PIXEndEvent(cmdList);
    }

#if ZSTDGPU_ENABLE_TIMESTAMPS && ZSTDGPU_PROFILE_SERIALIZE_PASSES
    {
        PIXBeginEvent(cmdList, PIX_COLOR_DEFAULT, L"DUMMY Barrier for Profiling");
        D3D12_RESOURCE_BARRIER barriers[1];
        setResourceUavSync(barriers, 0, NULL);
        cmdList->ResourceBarrier(_countof(barriers), barriers);
        PIXEndEvent(cmdList);
    }
#endif

    {
        PIXBeginEvent(cmdList, PIX_COLOR_DEFAULT, L"[Decompress Literals]");
        // NOTE: Slots 0 (tgOffset) and 1 (workItemCount) are set by command signature via indirect dispatch
        zstdgpu_Bind_InitHuffmanTableAndDecompressLiterals_Stage2(cmdList, req->srts, req->resData.gpuOnly, req->DecompressLiterals_StreamsPerGroup);
        ZSTDGPU_KERNEL_SCOPE(DecompressLiterals, cmdList,
            zstdgpu_DispatchIndirect(cmdList, InitHuffmanTableAndDecompressLiterals, DecompressLiterals);
        );
        PIXEndEvent(cmdList);
    }
    {
        PIXBeginEvent(cmdList, PIX_COLOR_DEFAULT, L"Barrier with Resources for [Prefix Block Sizes] and [Prefix Sequence Offsets] and [Execute Sequences]");
        D3D12_RESOURCE_BARRIER barriers[12];
        uint32_t bc = 0;
        // last written/updated by [Decompress Sequences]
        // next written/updated by [Prefix Block Sizes]
        setResourceUavSync(barriers, bc + 0, req->resData.gpuOnly.BlockSizePrefix);
        setResourceUavSync(barriers, bc + 1, req->resData.gpuOnly.BlockSizePrefixLookback);
        // last written by [Decompress Sequences]
        // next read/written by [Prefix Sequence Offsets]
        setResourceUavSync(barriers, bc + 2, req->resData.gpuOnly.PerSeqStreamFinalOffset1);
        setResourceUavSync(barriers, bc + 3, req->resData.gpuOnly.PerSeqStreamFinalOffset2);
        setResourceUavSync(barriers, bc + 4, req->resData.gpuOnly.PerSeqStreamFinalOffset3);
        setResourceUavSync(barriers, bc + 5, req->resData.gpuOnly.PerSeqStreamFinalOffset1Lookback);
        setResourceUavSync(barriers, bc + 6, req->resData.gpuOnly.PerSeqStreamFinalOffset2Lookback);
        setResourceUavSync(barriers, bc + 7, req->resData.gpuOnly.PerSeqStreamFinalOffset3Lookback);
        // last written/updated by [Decompress Sequences] and by [Init Huffman Table and Decompress
        // Literals]
        // next written/updated by [Finalise Sequence Offsets] (offset field), then read by
        // [Execute Sequences]. Literals and sequence records now share a single resource, so this
        // must stay a UAV barrier: [Finalise Sequence Offsets] still writes the sequence half
        // afterwards. The transition to SRV happens once, after that last writer, instead of
        // literals transitioning here and sequences transitioning separately later.
        setResourceUavSync(barriers, bc + 8, req->resData.gpuOnly.DecompressedLiterals);
        bc += 9;
        cmdList->ResourceBarrier(bc, barriers);
        PIXEndEvent(cmdList);
    }
    {
        PIXBeginEvent(cmdList, PIX_COLOR_DEFAULT, L"[Prefix Block Sizes]");

        // NOTE: Certain drivers have a bug where this ExecuteIndirect runs with the `outputInclusive` value (0) of
        // the direct [Prefix Sums] dispatches of the same shader instead of (1) as set in the root constant. Use a
        // separate PSO with `outputInclusive` hardcoded to work around that issue until it is addressed by the IHV.
        zstdgpu_Srts srts = req->srts;
        srts.PrefixSum = req->PrefixSumInclusive;

        // NOTE: Slots 0 (tgOffset) and 1 (workItemCount) are set by command signature via indirect dispatch
        ZSTDGPU_KERNEL_SCOPE(PrefixBlockSizes, cmdList,
            zstdgpu_Bind_PrefixSum_BlockSizesAll(cmdList, srts, req->resData.gpuOnly, /* outputInclusive */1);
            zstdgpu_DispatchIndirect(cmdList, PrefixSumInclusive, PrefixBlockSizesAll);
        );

        PIXEndEvent(cmdList);
    }
    {
        PIXBeginEvent(cmdList, PIX_COLOR_DEFAULT, L"[Prefix Sequence Offsets]");

        // NOTE: Slots 0 (tgOffset) and 1 (workItemCount) are set by command signature via indirect dispatch
        zstdgpu_Bind_PrefixSequenceOffsets(cmdList, req->srts, req->resData.gpuOnly, req->zstdFrameCount);

        ZSTDGPU_KERNEL_SCOPE(PrefixSequenceOffsets, cmdList,
            zstdgpu_DispatchIndirect(cmdList, PrefixSequenceOffsets, PrefixSequenceOffsets);
        );

        PIXEndEvent(cmdList);
    }
    {
        PIXBeginEvent(cmdList, PIX_COLOR_DEFAULT, L"Barrier with Resources for [Finalise Sequence Offsets]");
        D3D12_RESOURCE_BARRIER barriers[4];
        uint32_t bc = 0;
        {
            // last written by [Prefix Sequence Offsets]
            // next read by [Finalise Sequence Offsets]
            setResourceUavToSrvSync(barriers, bc + 0, req->resData.gpuOnly.PerSeqStreamFinalOffset1);
            setResourceUavToSrvSync(barriers, bc + 1, req->resData.gpuOnly.PerSeqStreamFinalOffset2);
            setResourceUavToSrvSync(barriers, bc + 2, req->resData.gpuOnly.PerSeqStreamFinalOffset3);
            bc += 3;
        }

        // last written by [Prefix Block Sizes]
        // next read by [Compute Dest Block Offsets], [Memcpy RAW blocks, Memset RLE blocks], and [Execute Sequences]
        setResourceUavToSrvSync(barriers, bc + 0, req->resData.gpuOnly.BlockSizePrefix);
        bc += 1;
        cmdList->ResourceBarrier(bc, barriers);
        PIXEndEvent(cmdList);
    }

    {
        PIXBeginEvent(cmdList, PIX_COLOR_DEFAULT, L"[Compute Dest Block Offsets]");

        zstdgpu_Bind_ComputeDestBlockOffsets(cmdList, req->srts, req->resData.gpuOnly, req->zstdFrameCount,
                                             (0 != req->partialFlags) ? req->zstdFrameCount - 1u : ~0u, req->partialLastFrameLimit, req->frameBase);
        // NOTE: Slots 0 (tgOffset) and 1 (workItemCount) are set by command signature via indirect dispatch

        ZSTDGPU_KERNEL_SCOPE(ComputeDestBlockOffsets, cmdList,
            zstdgpu_DispatchIndirect(cmdList, ComputeDestBlockOffsets, PrefixBlockSizesAll);
        );

        PIXEndEvent(cmdList);
    }

    {
        PIXBeginEvent(cmdList, PIX_COLOR_DEFAULT, L"[Finalise Sequence Offsets]");
        zstdgpu_Bind_FinaliseSequenceOffsets(cmdList, req->srts, req->resData.gpuOnly, zstdgpu_ArenaTopDwords(&req->resInfo));
        // NOTE: Slots 0 (tgOffset) and 1 (workItemCount) are set by command signature via indirect dispatch

        ZSTDGPU_KERNEL_SCOPE(FinaliseSequenceOffsets, cmdList,
            zstdgpu_DispatchIndirect(cmdList, FinaliseSequenceOffsets, FinaliseSequenceOffsets);
        );

        PIXEndEvent(cmdList);
    }

    if (0 != req->partialFlags)
    {
        /*
         *  A partial decode writes its resume record from the sizes [Prefix Block Sizes] found, the repeat offsets
         *  [Prefix Sequence Offsets] resolved and the frame statuses, then copies it back to the caller. This runs
         *  under stage 2's predication: a request whose scratch overflowed decodes nothing, reports that in its
         *  frame statuses, and leaves the caller's record as it was.
         */
        PIXBeginEvent(cmdList, PIX_COLOR_DEFAULT, L"[Write Frame Resume State]");
        D3D12_RESOURCE_BARRIER barriers[3];
        setResourceUavSync(barriers, 0, req->resData.gpuOnly.FrameResumeState);
        setResourceUavSync(barriers, 1, req->resData.gpuOnly.PartialDecodeState);
        setResourceUavSync(barriers, 2, req->resData.gpuOnly.FrameStatus);
        cmdList->ResourceBarrier(_countof(barriers), barriers);

        zstdgpu_Bind_WriteFrameResume(cmdList, req->srts, req->resData.gpuOnly, req->zstdFrameCount, req->partialFlags, req->partialLastFrameLimit, req->frameBase, req->resumeTag, req->resumeTagNext);
        ZSTDGPU_KERNEL_SCOPE(WriteFrameResume, cmdList,
            cmdList->Dispatch(1, 1, 1);
        );

        D3D12_RESOURCE_BARRIER copyBarriers[2];
        setResourceState(copyBarriers, 0, req->resData.gpuOnly.PartialDecodeState, UNORDERED_ACCESS, COPY_SOURCE);
        setResourceState(copyBarriers, 1, req->resumeRecord, UNORDERED_ACCESS, COPY_DEST);
        cmdList->ResourceBarrier(_countof(copyBarriers), copyBarriers);
        cmdList->CopyBufferRegion(req->resumeRecord, 0, req->resData.gpuOnly.PartialDecodeState, 0, kzstdgpu_ResumeRecordDwordCount * sizeof(uint32_t));
        setResourceState(copyBarriers, 0, req->resData.gpuOnly.PartialDecodeState, COPY_SOURCE, UNORDERED_ACCESS);
        setResourceState(copyBarriers, 1, req->resumeRecord, COPY_DEST, UNORDERED_ACCESS);
        cmdList->ResourceBarrier(_countof(copyBarriers), copyBarriers);

        PIXEndEvent(cmdList);
    }

    {
        PIXBeginEvent(cmdList, PIX_COLOR_DEFAULT, L"Barrier with Resources for [Memcpy RAW blocks, Memset RLE blocks] and [Execute Sequences]");
        D3D12_RESOURCE_BARRIER barriers[2];
        // last written/updated by [Finalise Sequence Offsets]
        // next read by [Execute Sequences], through both the literal byte view and the sequence
        // record view - one transition now covers both, since they share a resource
        setResourceUavToSrvSync(barriers, 0, req->resData.gpuOnly.DecompressedLiterals);
        // last written by [Compute Dest Block Offsets]
        // next read by [Memcpy RAW blocks, Memset RLE blocks], [Execute Sequences], and [Compute Dest Sequence Offsets]
        setResourceUavToSrvSync(barriers, 1, req->resData.gpuOnly.BlockDestOffs);
        cmdList->ResourceBarrier(_countof(barriers), barriers);
        PIXEndEvent(cmdList);
    }

    {
        PIXBeginEvent(cmdList, PIX_COLOR_DEFAULT, L"[Memcpy RAW blocks, Memset RLE blocks]");
        ZSTDGPU_KERNEL_SCOPE(MemcpyRAW_MemsetRLE, cmdList,
        {
            {
                // NOTE: Slots 0 (tgOffset) and 1 (workItemCount) are set by command signature via indirect dispatch
                zstdgpu_Bind_MemsetMemcpy_MemcpyRAW_Stage2(cmdList, req->srts, req->resData.gpuOnly, /* flags, 1 means RAW */ 1);
                zstdgpu_DispatchIndirect(cmdList, MemsetMemcpy, MemcpyRAW);
            }

            {
                // NOTE: Slots 0 (tgOffset) and 1 (workItemCount) are set by command signature via indirect dispatch
                zstdgpu_Bind_MemsetMemcpy_MemsetRLE_Stage2(cmdList, req->srts, req->resData.gpuOnly, /* flags, 0 means RLE */ 0);
                zstdgpu_DispatchIndirect(cmdList, MemsetMemcpy, MemsetRLE);
            }
        });
        PIXEndEvent(cmdList);
    }
    {
        PIXBeginEvent(cmdList, PIX_COLOR_DEFAULT, L"Barrier with Resources for [Execute Sequences]");
        D3D12_RESOURCE_BARRIER barriers[1];
        uint32_t bc = 0;
        {
            // in case if the number of RAW+RLE blocks > 0, [Memcpy RAW blocks, Memset RLE blocks] has written to 'UnCompressedFramesData'
            // next read by [Execute Sequences]
            setResourceUavSync(barriers, bc + 0, req->resData.gpuOnly.UnCompressedFramesData);
            bc += 1;
        }
        // Counters is only read by [Execute Sequences] (bound as an SRV), so it stays in its read state - no UAV transition needed.

        cmdList->ResourceBarrier(bc, barriers);
        PIXEndEvent(cmdList);
    }

    {
        PIXBeginEvent(cmdList, PIX_COLOR_DEFAULT, L"[Execute Sequences]");
        zstdgpu_Bind_ExecuteSequences_Stage2(cmdList, req->srts, req->resData.gpuOnly, zstdgpu_ArenaTopDwords(&req->resInfo));

        ZSTDGPU_KERNEL_SCOPE(ExecuteSequences, cmdList,
            cmdList->Dispatch(req->zstdFrameCount, 1, 1);
        );
        PIXEndEvent(cmdList);
    }
    /* Read back the final Counters accumulated by the block-parse and decompression passes */
    {
        PIXBeginEvent(cmdList, PIX_COLOR_DEFAULT, L"[Readback Counters :: After Block Decompression]");
        zstdgpu_PushReadback(Counters);
        PIXEndEvent(cmdList);
    }

    // Unset predication
    if (0 == zstdgpu_IsReadbackRequired(req, 1))
    {
        cmdList->SetPredication(NULL, 0, D3D12_PREDICATION_OP_EQUAL_ZERO);
    }
#if ZSTDGPU_ENABLE_TIMESTAMPS
    req->timestampSlot[kzstdgpu_KernelScope_Stage2_End] = d3d12aid_Timestamps_Push(&req->timestamps, cmdList);
#endif
}

ZSTDGPU_API void zstdgpu_ReadbackGpuResults(zstdgpu_PerRequestContext req, ID3D12GraphicsCommandList *cmdList)
{
#if ZSTDGPU_ENABLE_GPU_RESULTS_READBACK
    // NOTE(pamartis): these are required to make sure D3D12 validation doesn't complain about state mismatch when
    // Read-only resource from the last stage (== 2) get a NON_PS_RESOURCE state as a result of promotion from COMMON state
    // (which happens in case if the stage prior to it (==1) is submitted in a separate CommandList/ExecuteCommandList)
    // and then used as COPY_SOURCE for debug readback
    D3D12_RESOURCE_BARRIER barriers[13];
    uint32_t bc = 0;
    if (zstdgpu_IsReadbackRequired(req, 1))
    {
        setResourceState(barriers, 0, req->resData.gpuOnly.PerFrameBlockCountCMP, NON_PIXEL_SHADER_RESOURCE, COPY_SOURCE);
        setResourceState(barriers, 1, req->resData.gpuOnly.PerFrameBlockCountAll, NON_PIXEL_SHADER_RESOURCE, COPY_SOURCE);
        setResourceState(barriers, 2, req->resData.gpuOnly.PerFrameSeqStreamMinIdx, NON_PIXEL_SHADER_RESOURCE, COPY_SOURCE);
        bc += 3;
        {
            setResourceState(barriers, bc + 0, req->resData.gpuOnly.GlobalBlockIndexPerCmpBlock, NON_PIXEL_SHADER_RESOURCE, COPY_SOURCE);
            setResourceState(barriers, bc + 1, req->resData.gpuOnly.PerSeqStreamSeqStart, NON_PIXEL_SHADER_RESOURCE, COPY_SOURCE);
            bc += 2;
        }
        {
            setResourceState(barriers, bc + 0, req->resData.gpuOnly.GlobalBlockIndexPerRawBlock, NON_PIXEL_SHADER_RESOURCE, COPY_SOURCE);
            setResourceState(barriers, bc + 1, req->resData.gpuOnly.RawBlockSizePrefix, NON_PIXEL_SHADER_RESOURCE, COPY_SOURCE);
            setResourceState(barriers, bc + 2, req->resData.gpuOnly.BlocksRAWRefs, NON_PIXEL_SHADER_RESOURCE, COPY_SOURCE);
            bc += 3;
        }
        {
            setResourceState(barriers, bc + 0, req->resData.gpuOnly.GlobalBlockIndexPerRleBlock, NON_PIXEL_SHADER_RESOURCE, COPY_SOURCE);
            setResourceState(barriers, bc + 1, req->resData.gpuOnly.RleBlockSizePrefix, NON_PIXEL_SHADER_RESOURCE, COPY_SOURCE);
            setResourceState(barriers, bc + 2, req->resData.gpuOnly.BlocksRLERefs, NON_PIXEL_SHADER_RESOURCE, COPY_SOURCE);
            bc += 3;
        }
        setResourceState(barriers, bc + 0, req->resData.gpuOnly.HufWIdToHufLitId, NON_PIXEL_SHADER_RESOURCE, COPY_SOURCE);
        setResourceState(barriers, bc + 1, req->resData.gpuOnly.HufLitIdToLitStreamId, NON_PIXEL_SHADER_RESOURCE, COPY_SOURCE);
        bc += 2;
    }

    if (bc > 0)
    {
        cmdList->ResourceBarrier(bc, barriers);
    }

    #define ZSTDGPU_BUFFER(type, name) zstdgpu_PushReadback(name);
        ZSTDGPU_BUFFERS_LIST_READBACK_STAGE_0()
        ZSTDGPU_BUFFERS_LIST_READBACK_STAGE_1()
        ZSTDGPU_BUFFERS_LIST_READBACK_STAGE_2()
    #undef  ZSTDGPU_BUFFER
#else
    // Read-back buffers are not created, so there is nothing to copy. Stage 2 already reads back Counters.
    ZSTDGPU_UNUSED(req);
    ZSTDGPU_UNUSED(cmdList);
#endif
}

// Returns 1 when the read-back GPU results are available. Returns 0 and zeroes `outGpuResources` when the library
// was built with ZSTDGPU_ENABLE_GPU_RESULTS_READBACK=0, so callers must not dereference any of its pointers.
ZSTDGPU_API uint32_t zstdgpu_RetrieveGpuResults(zstdgpu_ResourceDataCpu *outGpuResources, zstdgpu_PerRequestContext req)
{
#if ZSTDGPU_ENABLE_GPU_RESULTS_READBACK
    zstdgpu_ResourceDataCpu_InitFromResourceDataGpu(outGpuResources, &req->resData);
    return 1;
#else
    ZSTDGPU_UNUSED(req);
    memset(outGpuResources, 0, sizeof(*outGpuResources));
    return 0;
#endif
}

// Returns 1 when the library was built with ZSTDGPU_ENABLE_TIMESTAMPS=1. With 0, zstdgpu_RetrieveTimestamps always
// returns zero and callers must not report its results as measurements.
ZSTDGPU_API uint32_t zstdgpu_AreTimestampsEnabled(void)
{
    return ZSTDGPU_ENABLE_TIMESTAMPS ? 1u : 0u;
}

ZSTDGPU_API uint32_t zstdgpu_RetrieveArenaTopDwords(zstdgpu_PerRequestContext req)
{
    return zstdgpu_ArenaTopDwords(&req->resInfo);
}

ZSTDGPU_API void zstdgpu_ReadbackTimestamps(zstdgpu_PerRequestContext req, ID3D12GraphicsCommandList *cmdList)
{
#if ZSTDGPU_ENABLE_TIMESTAMPS
    d3d12aid_Timestamps_AdvanceFrame(&req->timestamps, cmdList);
#else
    ZSTDGPU_UNUSED(req);
    ZSTDGPU_UNUSED(cmdList);
#endif
}

ZSTDGPU_API uint64_t zstdgpu_RetrieveTimestamps(const wchar_t **outTimestampScopeNames, uint64_t *outTimestampScopeClocks, uint32_t *inoutTimestampScopeCnt, zstdgpu_PerRequestContext req, uint32_t stageIndex)
{
#if ZSTDGPU_ENABLE_TIMESTAMPS
    const uint32_t start = 0 == stageIndex ? kzstdgpu_KernelScope_Stage0Start : (1 == stageIndex ? kzstdgpu_KernelScope_Stage1Start : kzstdgpu_KernelScope_Stage2Start);
    const uint32_t count = 0 == stageIndex ? kzstdgpu_KernelScope_Stage0Count : (1 == stageIndex ? kzstdgpu_KernelScope_Stage1Count : kzstdgpu_KernelScope_Stage2Count);

    const uint32_t stageStartSlot = 0 == stageIndex ? kzstdgpu_KernelScope_Stage0_Start : (1 == stageIndex ? kzstdgpu_KernelScope_Stage1_Start : kzstdgpu_KernelScope_Stage2_Start);
    const uint32_t stageEndSlot   = 0 == stageIndex ? kzstdgpu_KernelScope_Stage0_End   : (1 == stageIndex ? kzstdgpu_KernelScope_Stage1_End   : kzstdgpu_KernelScope_Stage2_End);

    uint32_t outSlotCount = 0;
    uint32_t reqSlotCount = 0;

    for (uint32_t i = start; i < start + count; ++i)
    {
        reqSlotCount += ~0u != req->timestampSlot[i] ? 1u : 0u;
    }

    if (reqSlotCount <= *inoutTimestampScopeCnt)
    {
        for (uint32_t i = start; i < start + count; ++i)
        {
            if (~0u != req->timestampSlot[i])
            {
                outTimestampScopeNames[outSlotCount] = kzstdgpu_KernelScopeDesc[i - kzstdgpu_KernelScope_StageSlotCount];
                outTimestampScopeClocks[outSlotCount ++] = d3d12aid_Timestamps_GetScopeDelta(&req->timestamps, 0, req->timestampSlot[i]);
            }
        }
    }

    *inoutTimestampScopeCnt = outSlotCount;
    return d3d12aid_Timestamps_GetDelta(&req->timestamps, 0, req->timestampSlot[stageStartSlot], req->timestampSlot[stageEndSlot]);
#else
    *inoutTimestampScopeCnt = 0;

    ZSTDGPU_UNUSED(outTimestampScopeNames);
    ZSTDGPU_UNUSED(outTimestampScopeClocks);
    ZSTDGPU_UNUSED(req);
    ZSTDGPU_UNUSED(stageIndex);
    return 0;
#endif /* #if ZSTDGPU_ENABLE_TIMESTAMPS */
}
