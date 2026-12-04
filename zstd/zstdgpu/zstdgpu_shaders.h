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
 * Contains definitions of various routines shared between CPU and GPU.
 */

#pragma once

#ifndef ZSTDGPU_SHADERS_H
#define ZSTDGPU_SHADERS_H

#ifdef _MSC_VER
    // NOTE(pamartis): Make sure 4505 is not leaked into a file including this header. 4505 is fine because some non-inlined function may be unused
    __pragma(warning(push))
    __pragma(warning(disable : 4505))   /**< warning C4505: 'function name': unreferenced function with internal linkage has been removed */
#endif

#include "zstdgpu_structs.h"
#include "zstdgpu_lds.h"

static void zstdgpu_TypedStoreU8(ZSTDGPU_RW_TYPED_BUFFER(uint32_t, uint8_t) inoutBuffer, uint32_t index, uint32_t value)
{
#ifdef __hlsl_dx_compiler
    inoutBuffer[index] = value;
#else
    ZSTDGPU_ASSERT(value < (1u << 8u));
    inoutBuffer[index] = (uint8_t)value;
#endif
}

static void zstdgpu_TypedStoreU16(ZSTDGPU_RW_TYPED_BUFFER(uint32_t, uint16_t) inoutBuffer, uint32_t index, uint32_t value)
{
#ifdef __hlsl_dx_compiler
    inoutBuffer[index] = value;
#else
    ZSTDGPU_ASSERT(value < (1u << 16u));
    inoutBuffer[index] = (uint16_t)value;
#endif
}

#ifdef __hlsl_dx_compiler
static uint32_t zstdgpu_ConvertTo32BitGroupId(uint32_t2 groupId, uint32_t tgOffset)
{
#if defined(__XBOX_SCARLETT) || defined(__XBOX_ONE)
    // NOTE(pamartis): tgOffset is always zero and groupId.x contains 32-bit value
    return groupId.x;
#else
    return tgOffset + ((groupId.y << kzstdgpu_MaxCount_ThreadGroupsPerDimensionLog2) + groupId.x);
#endif
}
#endif

static void zstdgpu_EmitDispatch(ZSTDGPU_RW_BUFFER(uint32_t) dispatchArgs, ZSTDGPU_RW_BUFFER(uint32_t) dispatchCnts, uint32_t slot, uint32_t elemCount, uint32_t elemsPerTGroup, bool executeIndirectWorkaround)
{
    const uint32_t tgCount = ZSTDGPU_TG_COUNT(elemCount, elemsPerTGroup);
    const uint32_t baseIdx = slot * kzstdgpu_DispatchSlot_StrideInUInt32;

#if defined(_GAMING_XBOX) || defined(__XBOX_SCARLETT) || defined(__XBOX_ONE)
    const bool writeSingleArgumentRecordOnly = true;
    const uint32_t tgCountMaxX = ~0u; // zstdgpu_ConvertTo32BitGroupId reads the whole group id from X
#else
    // The executeIndirectWorkaround needs MaxCommandCount=1 and no indirect count buffer, so each dispatch is a
    // single record. A record with more than 65,535 thread groups, the D3D12 limit per dimension, launches rows of
    // 2^kzstdgpu_MaxCount_ThreadGroupsPerDimensionLog2 groups, which is the layout zstdgpu_ConvertTo32BitGroupId
    // expects. The last row can launch groups past tgCount, so every indirectly dispatched kernel must return
    // without side effects for a group that has no work.
    const bool writeSingleArgumentRecordOnly = executeIndirectWorkaround;
    const uint32_t tgCountMaxX = 65535u; // D3D12_CS_DISPATCH_MAX_THREAD_GROUPS_PER_DIMENSION
#endif

    if (writeSingleArgumentRecordOnly)
    {
        // dispatch 0: all thread groups, in rows when tgCount exceeds tgCountMaxX
        const bool useRows = tgCount > tgCountMaxX;
        dispatchArgs[baseIdx + 0] = 0;          // tgOffset
        dispatchArgs[baseIdx + 1] = elemCount;  // workItemCount
        dispatchArgs[baseIdx + 2] = useRows ? (1u << kzstdgpu_MaxCount_ThreadGroupsPerDimensionLog2) : tgCount;
        dispatchArgs[baseIdx + 3] = useRows ? ((tgCount - 1u) >> kzstdgpu_MaxCount_ThreadGroupsPerDimensionLog2) + 1u : 1u;
        dispatchArgs[baseIdx + 4] = 1;
        dispatchCnts[slot] = 1;
    }
    else
    {
        const uint32_t tgCountY = tgCount >> kzstdgpu_MaxCount_ThreadGroupsPerDimensionLog2;
        const uint32_t tgCountX = tgCount & ((1u << kzstdgpu_MaxCount_ThreadGroupsPerDimensionLog2) - 1u);

        if (tgCountY > 0)
        {
            // dispatch 0: most of threadgroups are launched via 2d dispatch with the maximal possible number of threadgroups per dimension
            dispatchArgs[baseIdx + 0] = 0;          // tgOffset
            dispatchArgs[baseIdx + 1] = elemCount;  // workItemCount
            dispatchArgs[baseIdx + 2] = 1u << kzstdgpu_MaxCount_ThreadGroupsPerDimensionLog2;
            dispatchArgs[baseIdx + 3] = tgCountY;
            dispatchArgs[baseIdx + 4] = 1;

            // dispatch 1: the remaining threadgroups are launched via 1d dispatch
            dispatchArgs[baseIdx + 5] = tgCountY << kzstdgpu_MaxCount_ThreadGroupsPerDimensionLog2;  // tgOffset
            dispatchArgs[baseIdx + 6] = elemCount;  // workItemCount
            dispatchArgs[baseIdx + 7] = tgCountX;
            dispatchArgs[baseIdx + 8] = 1;
            dispatchArgs[baseIdx + 9] = 1;
            dispatchCnts[slot] = 2;
        }
        else
        {
            // dispatch 0: all threadgroups fit into the limit of single dimension
            dispatchArgs[baseIdx + 0] = 0;          // tgOffset
            dispatchArgs[baseIdx + 1] = elemCount;  // workItemCount
            dispatchArgs[baseIdx + 2] = tgCount;
            dispatchArgs[baseIdx + 3] = 1;
            dispatchArgs[baseIdx + 4] = 1;
            // dispatch 1: zeroed (unused but written)
            dispatchArgs[baseIdx + 5] = 0;
            dispatchArgs[baseIdx + 6] = elemCount;  // workItemCount
            dispatchArgs[baseIdx + 7] = 0;
            dispatchArgs[baseIdx + 8] = 1;
            dispatchArgs[baseIdx + 9] = 1;
            dispatchCnts[slot] = 1;
        }
    }
}

static uint32_t zstdgpu_GlobalExclusivePrefixSum(ZSTDGPU_RW_BUFFER_GLC(uint32_t) lookback,
                                                 uint32_t vgprExclusivePrefix,
                                                 uint32_t vgprCount,
                                                 uint32_t globalThreadIdx,
                                                 uint32_t tgroupThreadCnt)
{
    const uint32_t lookbackBlockSize = zstdgpu_MinU32(tgroupThreadCnt, WaveGetLaneCount());

    const uint32_t thisBlockIndex = WaveReadLaneFirst(globalThreadIdx >> zstdgpu_FindFirstBitHiU32(lookbackBlockSize));
    const uint32_t lastLaneId = WaveActiveCountBits(true) - 1u;
    const uint32_t currLaneId = WavePrefixCountBits(true);

    const uint32_t vgprInclusivePrefix = vgprExclusivePrefix + vgprCount;

    uint32_t thisBlockExclusivePrefix = 0;

    // NOTE(pamartis): the last element writes the sum of the exclusive prefix and the it's own element --
    // which is the cross-block sum, this cuts down on WaveActiveSum and re-uses WavePrefixSum instead
    if (lastLaneId == currLaneId)
    {
        // NOTE(pamartis): we limit to size of total prefix to 30 bits because upper 2 bits are used
        // to mark to mark whether the value is actual "sum" or "prefix"
        const uint32_t vgprInclusivePrefixEncoded = zstdgpu_Encode30BitLookbackSelf(vgprInclusivePrefix);
        #if 0
            lookback[thisBlockIndex] = vgprInclusivePrefixEncoded;
        #else
            InterlockedCompareStore(lookback[thisBlockIndex], 0, vgprInclusivePrefixEncoded);
        #endif

        if (thisBlockIndex > 0)
        {
            uint32_t prevBlockIndex = thisBlockIndex - 1u;

            for (;;)
            {
                #if 0
                    // BUG(pamartis): this varaint of code reads incorrect values on some HW,
                    // so it looks like `globallycoherent` keyword doesn't work for reads
                    const uint32_t prevBlockPrefixOrSumEncoded = lookback[prevBlockIndex];
                #else
                    uint32_t prevBlockPrefixOrSumEncoded;
                    InterlockedAdd(lookback[prevBlockIndex], 0, prevBlockPrefixOrSumEncoded);
                #endif
                const uint32_t flags = zstdgpu_Decode30BitLookbackFlags(prevBlockPrefixOrSumEncoded);
                if (flags > 0)
                {
                    /* NOTE(pamartis): this is the sum of the previous block or prefix sum of all previous blocks, so we accumulate it */
                    thisBlockExclusivePrefix += zstdgpu_Decode30BitLookbackValue(prevBlockPrefixOrSumEncoded);

                    /* ... and if it's a prefix sum or we reached the first block, we break ...*/
                    if (zstdgpu_Check30BitLookbackFull(flags) > 0 || prevBlockIndex == 0)
                    {
                        break;
                    }
                    else
                    {
                        /* in case we encountered a sum -- we already accumulated it*/
                        /* at the same time we didn't reach the first block, so we go backward */
                        --prevBlockIndex;
                    }
                }
                /* else -- just loop waiting for the current block */
            }
            const uint32_t thisBlockInclusivePrefixEncoded = zstdgpu_Encode30BitLookbackFull(thisBlockExclusivePrefix + vgprInclusivePrefix);
            #if 0
                lookback[thisBlockIndex] = thisBlockInclusivePrefixEncoded;
            #else
                InterlockedCompareStore(lookback[thisBlockIndex], vgprInclusivePrefixEncoded, thisBlockInclusivePrefixEncoded);
            #endif
        }
    }
    return WaveReadLaneAt(thisBlockExclusivePrefix, lastLaneId) + vgprExclusivePrefix;
}

static inline uint32_t zstdgpu_OrderedAppendIndex(ZSTDGPU_RW_BUFFER_GLC(uint32_t) lookback,
                                                  bool     threadAppendCnd,
                                                  uint32_t globalThreadIdx,
                                                  uint32_t tgroupThreadCnt)
{
    return zstdgpu_GlobalExclusivePrefixSum(lookback, WavePrefixCountBits(threadAppendCnd), threadAppendCnd ? 1u : 0u, globalThreadIdx, tgroupThreadCnt);
}

static inline uint32_t zstdgpu_OrderedAppendIndex(ZSTDGPU_RW_BUFFER_GLC(uint32_t) lookback,
                                                  uint32_t threadAppendCnt,
                                                  uint32_t globalThreadIdx,
                                                  uint32_t tgroupThreadCnt)
{
    return zstdgpu_GlobalExclusivePrefixSum(lookback, WavePrefixSum(threadAppendCnt), threadAppendCnt, globalThreadIdx, tgroupThreadCnt);
}

static inline uint32_t zstdgpu_BinarySearch(ZSTDGPU_RO_BUFFER(uint32_t) sortedSequence, uint32_t start, uint32_t count, uint32_t threadId)
{
    uint32_t rangeBase = start;
    uint32_t rangeSize = count;

    while (rangeSize > 1)
    {
        const uint32_t rangeTest = rangeSize >> 1;
        const uint32_t rangeNext = rangeBase + rangeTest;

        const uint32_t value = sortedSequence[rangeNext];
        rangeBase = threadId < value ? rangeBase : rangeNext;
        rangeSize -= rangeTest;
    }

    return rangeBase;
}

static inline uint32_t zstdgpu_BinarySearchLds(ZSTDGPU_PARAM_LDS_IN(uint32_t) GS_Base, uint32_t start, uint32_t count, uint32_t key, uint32_t tstMask)
{
    uint32_t rangeBase = start;
    uint32_t rangeSize = count;

    while (rangeSize > 1)
    {
        const uint32_t rangeTest = rangeSize >> 1;
        const uint32_t rangeNext = rangeBase + rangeTest;

        const uint32_t tst = zstdgpu_LdsLoadU32(GS_Base + rangeNext) & tstMask;
        rangeBase = key < tst ? rangeBase : rangeNext;
        rangeSize -= rangeTest;
    }

    return rangeBase;
}

static inline void zstdgpu_GroupBallotLdsStore(uint32_t laneCnt, uint32_t VGPR, ZSTDGPU_PARAM_LDS_INOUT(uint32_t) ballot_GroupDwStart, uint32_t ballot_GroupDwCountPerBit, uint32_t waveId, uint32_t bitIdx)
{
    const uint32_t4 b = WaveActiveBallot((VGPR & (1u << bitIdx)) != 0);
    if (laneCnt <= 16)
    {
        uint32_t offsetInDw = ballot_GroupDwCountPerBit * (bitIdx);
        const uint32_t ballotMaskCntPerDw = 32 / laneCnt;
        offsetInDw += (waveId) / ballotMaskCntPerDw;
        const uint32_t ballotMaskIdInDw = (waveId) % ballotMaskCntPerDw;
        zstdgpu_LdsAtomicOrU32(ballot_GroupDwStart + offsetInDw, b.x << (ballotMaskIdInDw * laneCnt));
    }
    else if (laneCnt == 32)
    {
        const uint32_t offsetInDw = ballot_GroupDwCountPerBit * (bitIdx) + (waveId);
        zstdgpu_LdsStoreU32(ballot_GroupDwStart + offsetInDw + 0, b.x);
    }
    else if (laneCnt == 64)
    {
        const uint32_t offsetInDw = ballot_GroupDwCountPerBit * (bitIdx) + (waveId) * 2;
        zstdgpu_LdsStoreU32(ballot_GroupDwStart + offsetInDw + 0, b.x);
        zstdgpu_LdsStoreU32(ballot_GroupDwStart + offsetInDw + 1, b.y);
    }
    /* for some GPUs with 128-wide waves, store extra masks*/
    else
    {
        const uint32_t offsetInDw = ballot_GroupDwCountPerBit * (bitIdx) + (waveId) * 4;
        zstdgpu_LdsStoreU32(ballot_GroupDwStart + offsetInDw + 0, b.x);
        zstdgpu_LdsStoreU32(ballot_GroupDwStart + offsetInDw + 1, b.y);
        zstdgpu_LdsStoreU32(ballot_GroupDwStart + offsetInDw + 2, b.z);
        zstdgpu_LdsStoreU32(ballot_GroupDwStart + offsetInDw + 3, b.w);
    }
}

static inline void zstdgpu_ParseFrameHeader(ZSTDGPU_PARAM_INOUT(uint64_t) windowSize,
                                            ZSTDGPU_PARAM_INOUT(uint64_t) uncompSize,
                                            ZSTDGPU_PARAM_INOUT(uint32_t) dictionary,
                                            ZSTDGPU_PARAM_INOUT(uint32_t) statusFlag,
                                            ZSTDGPU_PARAM_INOUT(zstdgpu_Forward_BitBuffer) bits)
{
    // "A content compressed by Zstandard is transformed into a Zstandard frame.
    // Multiple frames can be appended into a single file or stream. A frame is
    // totally independent, has a defined beginning and end, and a set of
    // parameters which tells the decoder how to decompress it."
    windowSize = 0;
    uncompSize = 0;
    dictionary = 0;
    statusFlag = 0;

    const uint32_t descriptor = zstdgpu_Forward_BitBuffer_Get(bits, 8);

    // check "Reserved_bit"
    // This bit is reserved for some future feature. Its value _must be zero_.
    // A decoder compliant with this specification version must ensure it is not set.
    // This bit may be used in a future revision, to signal a feature that must be interpreted to decode the frame correctly.
    if (0 != zstdgpu_BitFieldExtractU32(descriptor, 3, 1))
    {
        statusFlag |= kzstdgpu_FrameStatusFlag_ReservedBitSet;
    }

    const uint32_t contentCheckSumFlag = zstdgpu_BitFieldExtractU32(descriptor, 2, 1);
    if (0 != contentCheckSumFlag)
    {
        statusFlag |= kzstdgpu_FrameStatusFlag_ChecksumBitSet;
    }

    const uint32_t singleSegmentFlag = zstdgpu_BitFieldExtractU32(descriptor, 5, 1);
    //
    ZSTDGPU_BRANCH if (0 == singleSegmentFlag)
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
        windowSize = windowBase + windowAdd;
    }

    const uint32_t dictionaryIdFlag = zstdgpu_BitFieldExtractU32(descriptor, 0, 2);
    ZSTDGPU_BRANCH if (0 != dictionaryIdFlag)
    {
        // "This is a variable size field, which contains the ID of the
        // dictionary required to properly decode the frame. Note that this
        // field is optional. When it's not present, it's up to the caller to
        // make sure it uses the correct dictionary. Format is little-endian."
        const uint32_t byteCount[] = { 0u, 1u, 2u, 4u };
        const uint32_t bitCount = byteCount[dictionaryIdFlag] * 8u;

        dictionary = zstdgpu_Forward_BitBuffer_Get(bits, bitCount);

        statusFlag |= kzstdgpu_FrameStatusFlag_DictionaryUsed;
    }

    const uint32_t frameContentSizeFlag = zstdgpu_BitFieldExtractU32(descriptor, 6, 2);

    ZSTDGPU_BRANCH if (0 != singleSegmentFlag || 0 != frameContentSizeFlag)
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
            uncompSize = zstdgpu_Forward_BitBuffer_Get(bits, 32);
            uncompSize |= (uint64_t)zstdgpu_Forward_BitBuffer_Get(bits, 32) << 32;
        }
        else
        {
            uncompSize = zstdgpu_Forward_BitBuffer_Get(bits, bitCount);
        }

        if (16u == bitCount)
        {
            // "When Field_Size is 2, the offset of 256 is added."
            uncompSize += 256;
        }
    }
    else
    {
        // Frame_Content_Size is absent (Single_Segment_flag clear and
        // Frame_Content_Size_flag == 0). This decoder needs the decompressed
        // size up front to allocate output, so such a frame cannot be decoded.
        statusFlag |= kzstdgpu_FrameStatusFlag_ContentSizeAbsent;
    }

    ZSTDGPU_BRANCH if (0 != singleSegmentFlag)
    {
        // "The Window_Descriptor byte is optional. It is absent when
        // Single_Segment_flag is set. In this case, the maximum back-reference
        // distance is the content size itself, which can be any value from 1 to
        // 2^64-1 bytes (16 EB)."
        windowSize = uncompSize;
    }
}

// Map the frame-header flags + window size to a per-frame HRESULT status.
static inline uint32_t zstdgpu_FrameStatusFromHeader(uint32_t statusFlag, uint64_t windowSize)
{
    if (0 != (statusFlag & kzstdgpu_FrameStatusFlag_ReservedBitSet))
    {
        return kzstdgpu_FrameStatus_ReservedBitSet;
    }
    if (0 != (statusFlag & kzstdgpu_FrameStatusFlag_DictionaryUsed))
    {
        return kzstdgpu_FrameStatus_DictionaryUnsupported;
    }
    if (windowSize > (1ull << kzstdgpu_SeqOffset_Encoded_BitBase) - 1ull)
    {
        return kzstdgpu_FrameStatus_WindowTooLarge;
    }
    if (0 != (statusFlag & kzstdgpu_FrameStatusFlag_ContentSizeAbsent))
    {
        return kzstdgpu_FrameStatus_MissingContentSize;
    }
    return kzstdgpu_FrameStatus_Success;
}

// zstd's Block_Maximum_Size: no block decompresses to more than min(Window_Size, 128 KiB).
static const uint32_t kzstdgpu_MaxBlockDecompressedByteCount = 128u * 1024u;

/**
 *  A lower bound on a compressed block's decompressed size, read from its headers alone: the literals
 *  section's regenerated size plus 3 bytes for every sequence (a match is never shorter than 3). Decoding
 *  the sequences is the only way to learn the exact size, so this is what lets the frame parser choose a
 *  partial decode's last block before anything is decoded. It is never larger than the real size.
 */
static inline uint32_t zstdgpu_CompressedBlockLowerBound(ZSTDGPU_RO_BUFFER(uint32_t) compressedData, uint32_t blockOffs, uint32_t blockSize, uint32_t bufferByteSize)
{
    zstdgpu_OffsetAndSize segment;
    segment.offs = blockOffs;
    segment.size = blockSize;

    zstdgpu_Forward_BitBuffer bits;
    zstdgpu_Forward_BitBuffer_InitWithSegment(bits, compressedData, segment, bufferByteSize);

    zstdgpu_Forward_BitBuffer_Refill(bits, 8);
    const uint32_t b0 = zstdgpu_Forward_BitBuffer_Get(bits, 8);
    const uint32_t litType = b0 & 3u;
    const uint32_t sizeFormat = (b0 >> 2u) & 3u;

    uint32_t regenSize = 0;
    uint32_t sectionSize = 0;
    if (litType < 2u) // Raw or RLE literals
    {
        if (0u == (sizeFormat & 1u))
        {
            regenSize = b0 >> 3u;
            sectionSize = 1u;
        }
        else if (1u == sizeFormat)
        {
            regenSize = (b0 >> 4u) + (zstdgpu_Forward_BitBuffer_Get(bits, 8) << 4u);
            sectionSize = 2u;
        }
        else
        {
            regenSize = (b0 >> 4u) + (zstdgpu_Forward_BitBuffer_Get(bits, 16) << 4u);
            sectionSize = 3u;
        }
        sectionSize += (0u == litType) ? regenSize : 1u;
    }
    else // Compressed or Treeless literals
    {
        uint32_t compSize = 0;
        if (sizeFormat < 2u)
        {
            const uint32_t v = (b0 >> 4u) | (zstdgpu_Forward_BitBuffer_Get(bits, 16) << 4u);
            regenSize = v & 0x3ffu;
            compSize = v >> 10u;
            sectionSize = 3u;
        }
        else if (2u == sizeFormat)
        {
            const uint32_t v = (b0 >> 4u) | (zstdgpu_Forward_BitBuffer_Get(bits, 24) << 4u);
            regenSize = v & 0x3fffu;
            compSize = v >> 14u;
            sectionSize = 4u;
        }
        else
        {
            const uint32_t lo = zstdgpu_Forward_BitBuffer_Get(bits, 24);
            const uint32_t hi = zstdgpu_Forward_BitBuffer_Get(bits, 8);
            regenSize = ((b0 >> 4u) | (lo << 4u)) & 0x3ffffu;
            compSize = (lo >> 14u) | (hi << 10u);
            sectionSize = 5u;
        }
        sectionSize += compSize;
    }

    uint32_t seqCount = 0;
    if (sectionSize < blockSize)
    {
        zstdgpu_Forward_BitBuffer_Skip(bits, sectionSize - zstdgpu_MinU32(sectionSize, zstdgpu_Forward_BitBuffer_GetByteOffset(bits) - blockOffs));
        const uint32_t s0 = zstdgpu_Forward_BitBuffer_Get(bits, 8);
        if (s0 < 128u)
            seqCount = s0;
        else if (s0 < 255u)
            seqCount = ((s0 - 128u) << 8u) + zstdgpu_Forward_BitBuffer_Get(bits, 8);
        else
            seqCount = zstdgpu_Forward_BitBuffer_Get(bits, 16) + 0x7f00u;
    }
    return regenSize + 3u * seqCount;
}

static inline uint32_t zstdgpu_IsTableDefiningOrdinal(uint32_t ordinal, uint32_t def0, uint32_t def1, uint32_t def2, uint32_t def3)
{
    return (ordinal == def0 || ordinal == def1 || ordinal == def2 || ordinal == def3) ? 1u : 0u;
}

static inline uint32_t zstdgpu_ShaderEntry_ParseFrame(ZSTDGPU_PARAM_INOUT(zstdgpu_FrameInfo) outFrameInfo,
                                                  ZSTDGPU_RW_BUFFER(zstdgpu_OffsetAndSize) outBlocksRAWRefs,
                                                  ZSTDGPU_RW_BUFFER(zstdgpu_OffsetAndSize) outBlocksRLERefs,
                                                  ZSTDGPU_RW_BUFFER(zstdgpu_OffsetAndSize) outBlocksCMPRefs,
                                                  ZSTDGPU_RW_BUFFER(uint32_t) outPerBlockUncompressedSize,
                                                  ZSTDGPU_RW_BUFFER(uint32_t) outGlobalBlockIndexPerRawBlock,
                                                  ZSTDGPU_RW_BUFFER(uint32_t) outGlobalBlockIndexPerRleBlock,
                                                  ZSTDGPU_RW_BUFFER(uint32_t) outGlobalBlockIndexPerCmpBlock,
                                                  ZSTDGPU_RW_BUFFER(uint32_t) outRawBlockSizes,
                                                  ZSTDGPU_RW_BUFFER(uint32_t) outRleBlockSizes,
                                                  ZSTDGPU_PARAM_INOUT(zstdgpu_Forward_BitBuffer) bits,
                                                  uint32_t outputBlockInfo,
                                                  uint32_t blockStart,
                                                  uint32_t blockLimit,
                                                  uint32_t defOrdinal0,
                                                  uint32_t defOrdinal1,
                                                  uint32_t defOrdinal2,
                                                  uint32_t defOrdinal3,
                                                  uint32_t needBytes,
                                                  uint32_t capRaw,
                                                  uint32_t capRle,
                                                  uint32_t capCmp,
                                                  uint32_t windowByteCap,
                                                  ZSTDGPU_PARAM_INOUT(uint32_t) outWindowCount,
                                                  ZSTDGPU_PARAM_INOUT(uint32_t) outEntropyOnlyCount,
                                                  ZSTDGPU_PARAM_INOUT(uint32_t) outWindowReachesEnd)
{
    outWindowCount = 0;
    outEntropyOnlyCount = 0;
    outWindowReachesEnd = 0;
    uint32_t statusFlag;
    zstdgpu_ParseFrameHeader(outFrameInfo.windowSize, outFrameInfo.uncompSize, outFrameInfo.dictionary, statusFlag, bits);

    const uint32_t frameStatus = zstdgpu_FrameStatusFromHeader(statusFlag, outFrameInfo.windowSize);

    // Any unsupported frame (missing content size, dictionary required, reserved
    // bit set, or window too large) reports its reject status and collects no
    // blocks, so the decode stages skip it entirely and it cannot drive
    // out-of-range work. Both the count and the real pass take this early return,
    // so per-frame block counts stay consistent.
    ZSTDGPU_BRANCH if (kzstdgpu_FrameStatus_Success != frameStatus)
    {
        return frameStatus;
    }

    //
    // "A frame encapsulates one or multiple blocks. Each block can be
    // compressed or not, and has a guaranteed maximum content size, which
    // depends on frame parameters. Unlike frames, each block depends on
    // previous blocks for proper decoding. However, each block can be
    // decompressed without waiting for its successor, allowing streaming
    // operations."
    uint32_t lastBlock = 0;

    /*
     *  Ordinal of the block about to be parsed, counted from the start of the frame and independent
     *  of the per-type output cursors below. The emitted window is
     *  `[blockStart, blockStart + blockLimit)`, with `blockLimit == 0` meaning "to the end of the
     *  frame"; the default `blockStart == 0, blockLimit == 0` is the whole frame.
     *
     *  The walk itself always runs from the first block to the last. Block boundaries are only
     *  discoverable sequentially, so neither skipping ahead nor stopping early saves any parsing --
     *  and the loop's termination condition is the last-block flag, which lives in the stream rather
     *  than in any count we hold.
     */
    uint32_t blockOrdinal = 0;
    uint32_t windowClosed = 0;
    uint32_t lowerBoundTaken = 0;
    uint32_t upperBoundTaken = 0;
    uint32_t takenRaw = 0;
    uint32_t takenRle = 0;
    uint32_t takenCmp = 0;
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

        const bool isRaw = 0 == blockType;
        const bool isRle = 1 == blockType;
        const bool isCmp = 2 == blockType;

        uint32_t blockOffs = 0;
        if (isRle)
        {
            blockOffs = zstdgpu_Forward_BitBuffer_Get(bits, 8);
        }
        else
        {
            blockOffs = zstdgpu_Forward_BitBuffer_GetByteOffset(bits);
            zstdgpu_Forward_BitBuffer_Skip(bits, blockSize);
        }

        /*
         *  A block outside the window is parsed (its boundary is needed to reach the next one) but
         *  normally contributes nothing: no emitted record, and no advance of the per-type cursors,
         *  which double as output indices. Advancing them would leave gaps that the consuming
         *  passes read as uninitialised blocks.
         *
         *  The one exception is a COMPRESSED block BEFORE the window that last defined one of the
         *  entropy tables (`defOrdinal*`, carried by a partial decode's resume record). zstd lets a
         *  block reuse the previous Huffman table (`Treeless_Literals_Block`) or FSE tables
         *  (`Repeat_Mode`), so an in-window block can depend on a table defined by an earlier one.
         *  Those blocks are emitted "entropy only": parsed for their table descriptors alone, with
         *  no literals, no sequences and no output bytes. At most four blocks are needed, however
         *  far into the frame the window starts.
         *
         *  Blocks AFTER the window need no such treatment -- table definitions only ever flow
         *  forwards, so nothing past the window can be required inside it.
         *
         *  `kzstdgpu_BlockWindowSkipFrame` as the start ordinal means "decode nothing from this
         *  frame", which suppresses the entropy-only carry too.
         *
         *  A partial decode's last frame passes `needBytes`: the window then closes at the first
         *  block once the blocks taken are guaranteed (by `zstdgpu_CompressedBlockLowerBound`) to
         *  reach that many output bytes, or once a block type's slot cap is reached.
         *
         *  The lower bound can be far below a compressed block's real size (a block that is one long
         *  match counts as 3 bytes), so the blocks taken can produce many times `needBytes`. Their
         *  real output is bounded instead by `windowByteCap`: a block is taken only if the window's
         *  largest possible output -- `kzstdgpu_MaxBlockDecompressedByteCount` per compressed block,
         *  the exact size of any other -- stays within it.
         */
        const uint32_t skipFrame      = (kzstdgpu_BlockWindowSkipFrame == blockStart) ? 1u : 0u;
        const uint32_t atOrAfterStart = (blockOrdinal >= blockStart) ? 1u : 0u;
        uint32_t inWindow             = (0 == skipFrame && 0 == windowClosed && 0 != zstdgpu_BlockWindowContains(blockOrdinal, blockStart, blockLimit)) ? 1u : 0u;
        if (0 != inWindow)
        {
            const uint32_t upperBound = isCmp ? kzstdgpu_MaxBlockDecompressedByteCount : blockSize;
            const uint32_t byteCapHit = (~0u != windowByteCap && upperBound > windowByteCap - upperBoundTaken) ? 1u : 0u;
            const uint32_t capHit = (isRaw && takenRaw >= capRaw) || (isRle && takenRle >= capRle) || (isCmp && takenCmp >= capCmp) || 0 != byteCapHit;
            if ((~0u != needBytes && lowerBoundTaken >= needBytes) || 0 != capHit)
            {
                windowClosed = 1u;
                inWindow = 0u;
            }
        }
        const uint32_t entropyOnly    = (0 == skipFrame && isCmp && 0 == atOrAfterStart &&
                                         0 != zstdgpu_IsTableDefiningOrdinal(blockOrdinal, defOrdinal0, defOrdinal1, defOrdinal2, defOrdinal3)) ? 1u : 0u;
        const uint32_t emitBlock      = (0 != inWindow || 0 != entropyOnly) ? 1u : 0u;
        ++blockOrdinal;
        outWindowReachesEnd = inWindow;

        if (0 != inWindow)
        {
            outWindowCount += 1u;
            takenRaw += isRaw ? 1u : 0u;
            takenRle += isRle ? 1u : 0u;
            takenCmp += isCmp ? 1u : 0u;
            ZSTDGPU_BRANCH if (~0u != needBytes)
            {
                const uint32_t lowerBound = isCmp ? zstdgpu_CompressedBlockLowerBound(bits.buffer, blockOffs, blockSize, bits.bytesz) : blockSize;
                lowerBoundTaken = (lowerBound > ~0u - lowerBoundTaken) ? ~0u : lowerBoundTaken + lowerBound;
            }
            ZSTDGPU_BRANCH if (~0u != windowByteCap)
            {
                // A block is taken only if this stays within `windowByteCap`, so the sum cannot wrap.
                upperBoundTaken += isCmp ? kzstdgpu_MaxBlockDecompressedByteCount : blockSize;
            }
        }
        if (0 != entropyOnly)
        {
            outEntropyOnlyCount += 1u;
            takenCmp += 1u;
        }

        if (0 != outputBlockInfo && 0 != emitBlock)
        {
            const uint32_t blockIndex = outFrameInfo.rawBlockStart
                                      + outFrameInfo.rleBlockStart
                                      + outFrameInfo.cmpBlockStart;

            // NOTE(pamartis): Without branch, there's out-of-bounds access detected by validation layer when outBlock{Type}Refs aren't bound
            // so, it's either DXC or IHV compiler not preserving branches with memory accesses.
            ZSTDGPU_BRANCH if (isRaw)
            {
                outBlocksRAWRefs[outFrameInfo.rawBlockStart].offs = blockOffs;
                outBlocksRAWRefs[outFrameInfo.rawBlockStart].size = blockSize;

                outRawBlockSizes[outFrameInfo.rawBlockStart] = blockSize;
                outGlobalBlockIndexPerRawBlock[outFrameInfo.rawBlockStart] = blockIndex;
            }

            ZSTDGPU_BRANCH if (isRle)
            {
                outBlocksRLERefs[outFrameInfo.rleBlockStart].offs = blockOffs;
                outBlocksRLERefs[outFrameInfo.rleBlockStart].size = blockSize;

                outRleBlockSizes[outFrameInfo.rleBlockStart] = blockSize;
                outGlobalBlockIndexPerRleBlock[outFrameInfo.rleBlockStart] = blockIndex;
            }

            ZSTDGPU_BRANCH if (isCmp)
            {
                outBlocksCMPRefs[outFrameInfo.cmpBlockStart].offs = blockOffs;
                outBlocksCMPRefs[outFrameInfo.cmpBlockStart].size = zstdgpu_EncodeEntropyOnlyIntoBlockSize(blockSize, entropyOnly);

                outGlobalBlockIndexPerCmpBlock[outFrameInfo.cmpBlockStart] = blockIndex;
            }

            outPerBlockUncompressedSize[blockIndex] = isCmp ? 0 : blockSize;
        }

        // `Raw_Block` - this is an uncompressed block. `Block_Content` contains `Block_Size` bytes.
        outFrameInfo.rawBlockStart += (isRaw && 0 != inWindow) ? 1 : 0;

        // `RLE_Block` - this is a single byte, repeated `Block_Size` times. `Block_Content` consists of a single byte.
        // On the decompression side, this byte must be repeated `Block_Size` times.
        outFrameInfo.rleBlockStart += (isRle && 0 != inWindow) ? 1 : 0;

        // `Compressed_Block` - this is a Zstandard compressed block. `Block_Size` is the length of `Block_Content`, the compressed data.
        // The decompressed size is not known, but its maximum possible value is guaranteed (see below).
        // Entropy-only blocks take a slot here too: they must reach `ParseCompressedBlocks` to have
        // their tables built, and their zero-byte output leaves the block size prefix sum unchanged.
        outFrameInfo.cmpBlockStart += (isCmp && 0 != emitBlock) ? 1 : 0;

        outFrameInfo.rawBlockBytesStart += (isRaw && 0 != inWindow) ? blockSize : 0;
        outFrameInfo.rleBlockBytesStart += (isRle && 0 != inWindow) ? blockSize : 0;
    }
    while (0 == lastBlock);

    if (statusFlag & kzstdgpu_FrameStatusFlag_ChecksumBitSet)
    {
        zstdgpu_Forward_BitBuffer_Refill(bits, 32);
        zstdgpu_Forward_BitBuffer_Pop(bits, 32);
    }

    return frameStatus;
}

static inline void zstdgpu_ShaderEntry_ParseFrames(ZSTDGPU_PARAM_INOUT(zstdgpu_ParseFrames_SRT) srt, uint32_t threadId)
{
    const uint32_t partialFlags = srt.partialFlags;
    const uint32_t planLastFrame = (0 != (partialFlags & kzstdgpu_PartialDecodeFlag_PlanLastFrame)) ? 1u : 0u;

    // The planning dispatch chooses the last frame's window alone, on one thread, after the count pass
    // has counted every other frame (see `zstdgpu_SetupPartialDecode`).
    uint32_t frameIdx = threadId;
    if (0 != planLastFrame)
    {
        if (0 != threadId || 0 == srt.frameCount)
            return;
        frameIdx = srt.frameCount - 1u;
    }

    if (frameIdx < srt.frameCount)
    {
        // Caller buffers (input refs, frame status) hold the whole batch; this dispatch's frames start at `frameBase`.
        const uint32_t callerFrameIdx = srt.frameBase + frameIdx;

        zstdgpu_Forward_BitBuffer bits;
        zstdgpu_Forward_BitBuffer_InitWithSegment(bits, srt.inCompressedData, srt.inFramesRefs[callerFrameIdx], srt.compressedBufferSizeInBytes);

        uint32_t magic = zstdgpu_Forward_BitBuffer_Get(bits, 32);

        // TODO: need to find/inject some skippable frames to make sure this works
        while (magic >= 0x184D2A50 && magic <= 0x184D2A5F)
        {
            const uint32_t frameSize = zstdgpu_Forward_BitBuffer_Get(bits, 32);
            zstdgpu_Forward_BitBuffer_Skip(bits, frameSize);
            magic = zstdgpu_Forward_BitBuffer_Get(bits, 32);
        }

        if (magic == 0xFD2FB528U)
        {
            zstdgpu_FrameInfo frameInfo;

            /*
             *  The block window. A whole frame is `(0, 0)`. In a partial decode:
             *   - frame 0, when resumed, starts at the record's next block and re-parses the blocks that
             *     last defined each entropy table; a record that is no longer valid means the frame was
             *     already finished and is skipped;
             *   - the last frame's window is chosen by the planning dispatch, which the count pass
             *     therefore skips, and reproduced by the collect pass from the stored choice.
             */
            const uint32_t isLastPartial = (0 != (partialFlags & kzstdgpu_PartialDecodeFlag_LastFramePartial) && frameIdx + 1u == srt.frameCount) ? 1u : 0u;
            const uint32_t isResumed     = (0 != (partialFlags & kzstdgpu_PartialDecodeFlag_ResumeFirstFrame) && 0u == frameIdx) ? 1u : 0u;

            uint32_t frameBlockStart = 0;
            uint32_t frameBlockLimit = 0;
            uint32_t def0 = ~0u, def1 = ~0u, def2 = ~0u, def3 = ~0u;
            uint32_t cursorStart = 0;
            uint32_t resumeSkipped = 0;
            if (0 != isResumed)
            {
                // The record is valid only if the previous request wrote it for this one (`resumeTag`). A request
                // whose stage 2 was skipped (count checks) leaves an older record behind, which must not be resumed.
                if (0 != srt.resumeTag && srt.resumeTag == srt.inoutPartialDecodeState[kzstdgpu_ResumeRecord_Valid])
                {
                    frameBlockStart = srt.inoutPartialDecodeState[kzstdgpu_ResumeRecord_NextOrdinal];
                    cursorStart     = srt.inoutPartialDecodeState[kzstdgpu_ResumeRecord_Cursor];
                    def0 = srt.inoutPartialDecodeState[kzstdgpu_ResumeRecord_DefHuf];
                    def1 = srt.inoutPartialDecodeState[kzstdgpu_ResumeRecord_DefLLen];
                    def2 = srt.inoutPartialDecodeState[kzstdgpu_ResumeRecord_DefOffs];
                    def3 = srt.inoutPartialDecodeState[kzstdgpu_ResumeRecord_DefMLen];
                }
                else
                {
                    frameBlockStart = kzstdgpu_BlockWindowSkipFrame;
                    resumeSkipped = 1u;
                }
            }

            uint32_t needBytes = ~0u;
            uint32_t windowByteCap = ~0u;
            uint32_t capRaw = ~0u, capRle = ~0u, capCmp = ~0u;
            if (0 != isLastPartial)
            {
                if (0 != planLastFrame)
                {
                    needBytes = (srt.lastFrameLimit > cursorStart) ? srt.lastFrameLimit - cursorStart : 0u;
                    const uint32_t usedRaw = srt.inoutCounters[0].Blocks_RAW;
                    const uint32_t usedRle = srt.inoutCounters[0].Blocks_RLE;
                    const uint32_t usedCmp = srt.inoutCounters[0].Blocks_CMP;
                    capRaw = srt.blockSlotCap > usedRaw ? srt.blockSlotCap - usedRaw : 0u;
                    capRle = srt.blockSlotCap > usedRle ? srt.blockSlotCap - usedRle : 0u;
                    capCmp = srt.blockSlotCap > usedCmp ? srt.blockSlotCap - usedCmp : 0u;

                    /*
                     *  Block output offsets are 30-bit prefix sums, so the request's real output must stay within
                     *  `kzstdgpu_MaxRequestUncompressedByteSize`. The count pass accepted every other frame's exact
                     *  output plus this frame's planned part P = min(needBytes, rest of frame). The window may
                     *  produce up to the limit's remaining room plus `needBytes`: when P == needBytes the request
                     *  then ends at the limit at most, and otherwise the window cannot go past the frame's end, P.
                     */
                    const uint32_t accepted = srt.inoutCounters[0].Frames_AcceptedUncompressedByteSize;
                    const uint32_t room = (0 == srt.inoutCounters[0].Frames_RequestTooLarge && accepted < kzstdgpu_MaxRequestUncompressedByteSize)
                                        ? kzstdgpu_MaxRequestUncompressedByteSize - accepted : 0u;
                    windowByteCap = (room > (~0u - 1u) - needBytes) ? (~0u - 1u) : needBytes + room;
                }
                else if (srt.countBlocksOnly > 0)
                {
                    frameBlockStart = kzstdgpu_BlockWindowSkipFrame;
                }
                else if (kzstdgpu_BlockWindowSkipFrame != frameBlockStart)
                {
                    // Reproduce the planned window exactly. A planned window of no blocks still re-parses
                    // the same table-defining blocks, so it is expressed as an immediately closed window
                    // rather than as a limit of 0, which would mean "to the end of the frame".
                    frameBlockLimit = srt.inoutPartialDecodeState[kzstdgpu_PartialDecode_WindowCount];
                    needBytes = (0u == frameBlockLimit) ? 0u : ~0u;
                }
            }

            if (srt.countBlocksOnly > 0)
            {
                frameInfo.rawBlockStart = 0;
                frameInfo.rleBlockStart = 0;
                frameInfo.cmpBlockStart = 0;
                frameInfo.rawBlockBytesStart = 0;
                frameInfo.rleBlockBytesStart = 0;
            }
            else
            {
                frameInfo.rawBlockStart = srt.inoutPerFrameBlockCountRAW[frameIdx];
                frameInfo.rleBlockStart = srt.inoutPerFrameBlockCountRLE[frameIdx];
                frameInfo.cmpBlockStart = srt.inoutPerFrameBlockCountCMP[frameIdx];
            }

            uint32_t windowCount = 0;
            uint32_t entropyOnlyCount = 0;
            uint32_t windowReachesEnd = 0;
            const uint32_t frameStatus = zstdgpu_ShaderEntry_ParseFrame(
                frameInfo,
                srt.inoutBlocksRAWRefs,
                srt.inoutBlocksRLERefs,
                srt.inoutBlocksCMPRefs,
                srt.inoutBlockSizePrefix,
                srt.inoutGlobalBlockIndexPerRawBlock,
                srt.inoutGlobalBlockIndexPerRleBlock,
                srt.inoutGlobalBlockIndexPerCmpBlock,
                srt.inoutRawBlockSizePrefix,
                srt.inoutRleBlockSizePrefix,
                bits,
                srt.countBlocksOnly > 0 ? 0u : 1u,
                frameBlockStart,
                frameBlockLimit,
                def0, def1, def2, def3,
                needBytes,
                capRaw, capRle, capCmp,
                windowByteCap,
                windowCount,
                entropyOnlyCount,
                windowReachesEnd
            );

            if (0 != planLastFrame)
            {
                // The frame itself (status, size, request-size accounting) was counted by the count pass;
                // only its blocks are added here.
                srt.inoutPartialDecodeState[kzstdgpu_PartialDecode_WindowStart] = frameBlockStart;
                srt.inoutPartialDecodeState[kzstdgpu_PartialDecode_WindowCount] = windowCount;
                srt.inoutPartialDecodeState[kzstdgpu_PartialDecode_EntropyOnlyCount] = entropyOnlyCount;
                srt.inoutPartialDecodeState[kzstdgpu_PartialDecode_WindowReachesEnd] = windowReachesEnd;

                srt.inoutPerFrameBlockCountRAW[frameIdx] = frameInfo.rawBlockStart;
                srt.inoutPerFrameBlockCountRLE[frameIdx] = frameInfo.rleBlockStart;
                srt.inoutPerFrameBlockCountCMP[frameIdx] = frameInfo.cmpBlockStart;
                srt.inoutPerFrameBlockCountAll[frameIdx] = frameInfo.rawBlockStart
                                                         + frameInfo.rleBlockStart
                                                         + frameInfo.cmpBlockStart;

                InterlockedAdd(srt.inoutCounters[0].Blocks_RAW, frameInfo.rawBlockStart);
                InterlockedAdd(srt.inoutCounters[0].Blocks_RLE, frameInfo.rleBlockStart);
                InterlockedAdd(srt.inoutCounters[0].Blocks_CMP, frameInfo.cmpBlockStart);
                InterlockedAdd(srt.inoutCounters[0].BlocksBytes_RAW, frameInfo.rawBlockBytesStart);
                InterlockedAdd(srt.inoutCounters[0].BlocksBytes_RLE, frameInfo.rleBlockBytesStart);
            }
            else if (srt.countBlocksOnly > 0)
            {
                srt.inoutPerFrameBlockCountRAW[frameIdx] = frameInfo.rawBlockStart;
                srt.inoutPerFrameBlockCountRLE[frameIdx] = frameInfo.rleBlockStart;
                srt.inoutPerFrameBlockCountCMP[frameIdx] = frameInfo.cmpBlockStart;
                srt.inoutPerFrameBlockCountAll[frameIdx] = frameInfo.rawBlockStart
                                                         + frameInfo.rleBlockStart
                                                         + frameInfo.cmpBlockStart;

                const uint32_t rawBlockCount = WaveActiveSum(frameInfo.rawBlockStart);
                const uint32_t rleBlockCount = WaveActiveSum(frameInfo.rleBlockStart);
                const uint32_t cmpBlockCount = WaveActiveSum(frameInfo.cmpBlockStart);
                const uint32_t rawBlockByteCount = WaveActiveSum(frameInfo.rawBlockBytesStart);
                const uint32_t rleBlockByteCount = WaveActiveSum(frameInfo.rleBlockBytesStart);

                const uint32_t uncompSize = (uint32_t)WaveActiveSum(frameInfo.uncompSize);
                const uint32_t frameCount = WaveActiveCountBits(true);

                // Request-size limit check (see kzstdgpu_MaxRequestUncompressedByteSize). Only accepted
                // frames produce output, and a partial decode's resumed and last frames produce only the part
                // of the frame this request takes. Sizes are clamped per lane and per wave to (limit + 1), so the
                // 64-bit wave sum cannot wrap and each atomic add is at most 2^30. The add that first takes
                // the running total past the limit therefore sees an exact (unwrapped) previous total.
                const uint64_t sizeLimitPlusOne = (uint64_t)kzstdgpu_MaxRequestUncompressedByteSize + 1u;
                const uint64_t portionEnd = (0 != isLastPartial && (uint64_t)srt.lastFrameLimit < (uint64_t)frameInfo.uncompSize) ? (uint64_t)srt.lastFrameLimit : (uint64_t)frameInfo.uncompSize;
                const uint64_t portionStart = (0 == isResumed) ? 0u : ((0 != resumeSkipped) ? portionEnd : (uint64_t)cursorStart);
                const uint64_t portionSize = portionEnd > portionStart ? portionEnd - portionStart : 0u;
                const uint64_t acceptedSize = (kzstdgpu_FrameStatus_Success == frameStatus) ? portionSize : 0u;
                const uint64_t laneClampedSize = acceptedSize < sizeLimitPlusOne ? acceptedSize : sizeLimitPlusOne;
                const uint64_t waveClampedSize = WaveActiveSum(laneClampedSize);
                const uint32_t acceptedByteCount = (uint32_t)(waveClampedSize < sizeLimitPlusOne ? waveClampedSize : sizeLimitPlusOne);

                if (WaveIsFirstLane())
                {
                    InterlockedAdd(srt.inoutCounters[0].Blocks_RAW, rawBlockCount);
                    InterlockedAdd(srt.inoutCounters[0].Blocks_RLE, rleBlockCount);
                    InterlockedAdd(srt.inoutCounters[0].Blocks_CMP, cmpBlockCount);
                    InterlockedAdd(srt.inoutCounters[0].BlocksBytes_RAW, rawBlockByteCount);
                    InterlockedAdd(srt.inoutCounters[0].BlocksBytes_RLE, rleBlockByteCount);
                    InterlockedAdd(srt.inoutCounters[0].Frames, frameCount);
                    InterlockedAdd(srt.inoutCounters[0].Frames_UncompressedByteSize, uncompSize);

                    uint32_t prevAcceptedByteCount = 0;
                    InterlockedAdd(srt.inoutCounters[0].Frames_AcceptedUncompressedByteSize, acceptedByteCount, prevAcceptedByteCount);
                    if ((uint64_t)prevAcceptedByteCount + acceptedByteCount > (uint64_t)kzstdgpu_MaxRequestUncompressedByteSize)
                    {
                        InterlockedOr(srt.inoutCounters[0].Frames_RequestTooLarge, 1u);
                    }
                }
            }
            else
            {
                // Real (block-output) pass: record this frame's accept/reject status.
                // The count pass already fixed this frame's block layout, so an over-limit
                // request still collects (and decodes) its blocks; only the status reports
                // that the output is undefined.
                uint32_t status = frameStatus;
                if (kzstdgpu_FrameStatus_Success == status && 0 != srt.inoutCounters[0].Frames_RequestTooLarge)
                {
                    status = kzstdgpu_FrameStatus_RequestTooLarge;
                }
                // In a session the status buffer spans the batch, so a resumed frame's slot was written by the request
                // that started the frame; keep a failure reported there (for example a count check that skipped that
                // request's decode) rather than overwrite it.
                const uint32_t keepEarlierFailure = (0 != isResumed && 0 != (partialFlags & kzstdgpu_PartialDecodeFlag_KeepResumedStatus)) ? 1u : 0u;
                if (0 == keepEarlierFailure || kzstdgpu_FrameStatus_Success == srt.inoutFrameStatus[callerFrameIdx])
                {
                    srt.inoutFrameStatus[callerFrameIdx] = status;
                }
            }
        }
        else if (0 == planLastFrame)
        {
            // Input is not a zstd frame (bad / absent magic).
            if (srt.countBlocksOnly > 0)
            {
                // Count pass: this frame contributes no blocks. Write zero explicitly so the
                // block-count prefix sum can't pick up stale counts -- these buffers are reused
                // across requests and only their lookback regions are cleared at init.
                srt.inoutPerFrameBlockCountRAW[frameIdx] = 0;
                srt.inoutPerFrameBlockCountRLE[frameIdx] = 0;
                srt.inoutPerFrameBlockCountCMP[frameIdx] = 0;
                srt.inoutPerFrameBlockCountAll[frameIdx] = 0;
            }
            else
            {
                // Real pass: record the reject status (written exactly once per frame).
                srt.inoutFrameStatus[srt.frameBase + frameIdx] = kzstdgpu_FrameStatus_NotZstdFrame;
            }
        }
    }
}

static void zstdgpu_ShaderEntry_InitResources(ZSTDGPU_PARAM_INOUT(zstdgpu_InitResources_SRT) srt, uint32_t threadId)
{
    ZSTDGPU_UNUSED(threadId);

    // "Per-frame" resources are initialized during right before "Frame Parsing"
    if (srt.initResourcesStage == 0)
    {
        // Initialize counters struct: dispatch slots get (X, 1, 1), plain counters get 0
        // FseHufW starts at 0 because we may have no Huffman weights to decompress
        // FseLLen/Offs/MLen start at 1 because we always decode "Default" tables at index 0
        if (threadId == 0)
        {
            srt.inoutCounters[0].FseHufW                                     = 0;
            srt.inoutCounters[0].FseLLen                                     = 1;
            srt.inoutCounters[0].FseOffs                                     = 1;
            srt.inoutCounters[0].FseMLen                                     = 1;
            srt.inoutCounters[0].DecompressLiteralsGroups                    = 0;
            srt.inoutCounters[0].HUF_WgtStreams                              = 0;
            srt.inoutCounters[0].Seq_Streams_DecodedItems                    = 0;
            srt.inoutCounters[0].HUF_Streams_DecodedBytes                    = 0;
            srt.inoutCounters[0].Seq_Streams                                 = 0;
            srt.inoutCounters[0].HUF_Streams                                 = 0;
            srt.inoutCounters[0].HufLit                                      = 0;
            srt.inoutCounters[0].RAW_Streams                                 = 0;
            srt.inoutCounters[0].RLE_Streams                                 = 0;
            srt.inoutCounters[0].Blocks_RAW                                  = 0;
            srt.inoutCounters[0].Blocks_RLE                                  = 0;
            srt.inoutCounters[0].Blocks_CMP                                  = 0;
            srt.inoutCounters[0].BlocksBytes_RAW                             = 0;
            srt.inoutCounters[0].BlocksBytes_RLE                             = 0;
            srt.inoutCounters[0].Frames                                      = 0;
            srt.inoutCounters[0].Frames_UncompressedByteSize                 = 0;
            srt.inoutCounters[0].Frames_AcceptedUncompressedByteSize         = 0;
            srt.inoutCounters[0].Frames_RequestTooLarge                      = 0;
        }
        return;
    }

    const uint32_t cmpBlockCnt = srt.inoutCounters[0].Blocks_CMP;

    ZSTDGPU_FOR_WORK_ITEMS(i, 1, threadId, kzstdgpu_TgSizeX_InitCounters)
    {
        srt.inoutFseInfos[zstdgpu_ComputeFseIndexLLen(0, cmpBlockCnt)] = zstdgpu_CreateFseInfo(kzstdgpu_FseDefaultProbCount_LLen, kzstdgpu_FseDefaultProbAccuracy_LLen);
        srt.inoutFseInfos[zstdgpu_ComputeFseIndexOffs(0, cmpBlockCnt)] = zstdgpu_CreateFseInfo(kzstdgpu_FseDefaultProbCount_Offs, kzstdgpu_FseDefaultProbAccuracy_Offs);
        srt.inoutFseInfos[zstdgpu_ComputeFseIndexMLen(0, cmpBlockCnt)] = zstdgpu_CreateFseInfo(kzstdgpu_FseDefaultProbCount_MLen, kzstdgpu_FseDefaultProbAccuracy_MLen);
    }

    // Initialize 256 dense RLE entries at the beginning of FSE element buffers.
    // RLE table with symbol S uses FseElems[S] = PackFseElem(S, 0, 0).
    // FseInfos[S] = {0, 0}: accuracyLog=0 so decode reads 0 bits for initial state -> state=0 -> reads element[0].
    ZSTDGPU_FOR_WORK_ITEMS(i, kzstdgpu_FseRleTableCount, threadId, kzstdgpu_TgSizeX_InitCounters)
    {
        srt.inoutFseElems[i] = zstdgpu_PackFseElem(i, 0, 0);

        zstdgpu_FseInfo rleInfo;
        rleInfo.fseProbCountAndAccuracyLog2 = 0;
        srt.inoutFseInfos[i] = rleInfo;
    }

    // The default LL, OF and ML probabilities go to the slots of the default tables (Huffman weights have none).
    uint32_t dstStart = zstdgpu_FseProbOffset(zstdgpu_ComputeFseIndexLLen(0, cmpBlockCnt), cmpBlockCnt);
    uint32_t srcStart = 0;

    ZSTDGPU_FOR_WORK_ITEMS(i, kzstdgpu_FseDefaultProbCount_LLen, threadId, kzstdgpu_TgSizeX_InitCounters)
    {
        srt.inoutFseProbs[dstStart + i] = srt.inFseProbsDefault[srcStart + i];
    }

    dstStart = zstdgpu_FseProbOffset(zstdgpu_ComputeFseIndexOffs(0, cmpBlockCnt), cmpBlockCnt);
    srcStart += kzstdgpu_FseDefaultProbCount_LLen;

    ZSTDGPU_FOR_WORK_ITEMS(i, kzstdgpu_FseDefaultProbCount_Offs, threadId, kzstdgpu_TgSizeX_InitCounters)
    {
        srt.inoutFseProbs[dstStart + i] = srt.inFseProbsDefault[srcStart + i];
    }

    dstStart = zstdgpu_FseProbOffset(zstdgpu_ComputeFseIndexMLen(0, cmpBlockCnt), cmpBlockCnt);
    srcStart += kzstdgpu_FseDefaultProbCount_Offs;

    ZSTDGPU_FOR_WORK_ITEMS(i, kzstdgpu_FseDefaultProbCount_MLen, threadId, kzstdgpu_TgSizeX_InitCounters)
    {
        srt.inoutFseProbs[dstStart + i] = srt.inFseProbsDefault[srcStart + i];
    }
}

static void zstdgpu_ParseFseHeader(ZSTDGPU_PARAM_INOUT(zstdgpu_Forward_BitBuffer) buffer,
                                   ZSTDGPU_RW_BUFFER(zstdgpu_FseInfo) outFseInfo,
                                   ZSTDGPU_RW_TYPED_BUFFER(int32_t, int16_t) outFseProb,
                                   uint32_t outFseTableIndex,
                                   uint32_t accuracyLog2Max,
                                   uint32_t cmpBlockCount)
{
    const uint32_t outFseProbTableOffset = zstdgpu_FseProbOffset(outFseTableIndex, cmpBlockCount);
    const uint32_t symbolCap = zstdgpu_FseProbStride(outFseTableIndex, cmpBlockCount);
    if (accuracyLog2Max > 15)
    {
        ZSTDGPU_BREAK();
    }

    uint32_t accuracyLog2 = 5u + zstdgpu_Forward_BitBuffer_Get(buffer, 4);
    if (accuracyLog2 > accuracyLog2Max)
    {
        // Corrupt input. Clamp so the table built from this header stays inside its fixed-size slot.
        ZSTDGPU_BREAK();
        accuracyLog2 = accuracyLog2Max;
    }

    // `remain` is in range [32; 512]; we use uint32_t only due to HLSL.
    int32_t remain = 1u << accuracyLog2;
    uint32_t symbol = 0;

    while (remain > 0 && symbol < symbolCap)
    {
        uint32_t bits = zstdgpu_FindFirstBitHiU32(remain + 1u) + 1u;
        zstdgpu_Forward_BitBuffer_Refill(buffer, bits);

        uint32_t val = zstdgpu_Forward_BitBuffer_Top(buffer, bits);

        // Try to mask out the lower bits to see if it qualifies for the "small
        // value" threshold
        const uint32_t lowerMask = (1u << (bits - 1)) - 1u;
        const uint32_t threshold = (1u << bits) - 1u - (remain + 1u);

        if ((val & lowerMask) < threshold)
        {
            zstdgpu_Forward_BitBuffer_Pop(buffer, bits - 1);
            val = val & lowerMask;
        }
        else if (val > lowerMask)
        {
            zstdgpu_Forward_BitBuffer_Pop(buffer, bits);
            val = val - threshold;
        }
        else
        {
            zstdgpu_Forward_BitBuffer_Pop(buffer, bits);
        }

        // "Probability is obtained from Value decoded by following formula :
        // Proba = value - 1"
        const int32_t prob = (int32_t)val - 1;

        // "It means value 0 becomes negative probability -1. -1 is a special
        // probability, which means "less than 1". Its effect on distribution
        // table is described in next paragraph. For the purpose of calculating
        // cumulated distribution, it counts as one."
        remain -= prob < 0 ? -prob : prob;

#ifdef __hlsl_dx_compiler
        outFseProb[outFseProbTableOffset + symbol] = prob;
#else
        outFseProb[outFseProbTableOffset + symbol] = (int16_t)prob;
#endif
        symbol += 1;

        // "When a symbol has a probability of zero, it is followed by a 2-bits
        // repeat flag. This repeat flag tells how many probabilities of zeroes
        // follow the current one. It provides a number ranging from 0 to 3. If
        // it is a 3, another 2-bits repeat flag follows, and so on."
        if (prob == 0)
        {
            // Read the next two bits to see how many more 0s
            uint32_t repeat = zstdgpu_Forward_BitBuffer_Get(buffer, 2);

            do
            {
                for (uint32_t i = 0; i < repeat && symbol < symbolCap; ++i)
                {
                    outFseProb[outFseProbTableOffset + symbol] = 0;
                    symbol += 1;
                }
                if (repeat == 3)
                {
                    repeat = zstdgpu_Forward_BitBuffer_Get(buffer, 2);
                }
                else
                {
                    break;
                }
            }
            while (true);
        }
    }
    zstdgpu_Forward_BitBuffer_ByteAlign(buffer);
    if (remain != 0 || symbol >= symbolCap)
    {
        // "When last symbol reaches cumulated total of 1 << Accuracy_Log, decoding is complete.
        // If the last symbol makes cumulated total go above 1 << Accuracy_Log, distribution is considered corrupted."
        ZSTDGPU_BREAK(); // Corruption
    }
    outFseInfo[outFseTableIndex] = zstdgpu_CreateFseInfo(symbol, accuracyLog2);
}

#ifdef __hlsl_dx_compiler

static uint32_t zstdgpu_PropagateFseTableIndex(ZSTDGPU_RW_BUFFER_GLC(uint32_t) inoutLookback,
                                               uint32_t fseIndex,
                                               uint32_t threadId)
{
    const uint32_t blockSize = min(WaveGetLaneCount(), kzstdgpu_TgSizeX_PropagateFseIndex);
    const uint32_t thisBlockIndex = WaveReadLaneFirst(threadId / blockSize);
    const uint32_t lastLocalIndex = WaveActiveCountBits(true) - 1u;

    #define WAVE_SHUFFLE(v, and_mask, or_mask, xor_mask) WaveReadLaneAt(v, ((WaveGetLaneIndex() & (and_mask)) | (or_mask)) ^ (xor_mask))
    #define WAVE_BROADCAST(v, group_size, group_lane) WAVE_SHUFFLE(v, ~(group_size - 1u), group_lane, 0)
    #define WAVE_PROPAGATE_STEP(p, group_size)                                                                  \
        if (blockSize >= group_size /** this condition is expected to be a compile-time condition, so no real branch */) \
        {                                                                                                       \
            /* for every group of `group_size` consecutive lanes, broadcast the value from the last lane of the "odd" sub-group of 2x smaller size) */ \
            uint32_t b = WAVE_BROADCAST(p, group_size, group_size / 2u - 1u);                                   \
            /* for every group of `group_size` consecutive lanes */                                             \
            /* propagate element from the last lane of the "odd" sub-group of 2x smaller size  */               \
            /* into all elements of the "even" sub-group of 2x smaller size when propagated value makes sense */\
            [flatten] if ((WaveGetLaneIndex() & (group_size / 2u)))                                             \
            {                                                                                                   \
                /* We propagate only non-Repeat and not-Unused values to lanes containing Repeat/Unused values*/\
                if (p >= kzstdgpu_FseProbTableIndex_Repeat && b < kzstdgpu_FseProbTableIndex_Repeat)            \
                    p = b;                                                                                      \
            }                                                                                                   \
        }

    // To propagate FSE table indices, we use a variant of "Decoupled Lookback"
    //      1. Each block (a group of `blockSize` threads) looks at indices of each type of FSE table
    //         and checks for each of FSE table type if there's any FSE table "index" that is not `Unused`
    //         and is not `Repeat` which means the block can propagate its last not `Repeat` and not `Unused` value
    //         to the next block. If the block can propagate indices for all FSE table types, it does so and stores
    //         the result in the Lookback buffer (so the next block can read it sooner) and marks them as 'Ready'
    //      2. If the block can't propagate all indices to the succeeding blocks because it contains only `Repeat` and `Unused`
    //         indices, it also marks the buffer as 'Ready' (but stored indices are still `Unused` or `Repeat`)
    //      3. If the block needs previous block to complete (the first "index" that is not `Unused` has `Repeat` for any of the FSE table types)
    //         it does the lookback (it goes looking for the first `Ready' block, it skips `Ready` block with `Unused` values, and stops at `Ready' block with valid values)
    //      4. The block uses previous indices to do propagation and stores its own results, it also stores "lookback"
    //         indices for succeeding block if it didn't do so in Step 1.
    const bool indexValid = fseIndex < kzstdgpu_FseProbTableIndex_Repeat;

    // STEP 2. All lanes of this index are `Repeat` or `Unused` -- mark `Ready` with `Unused`.
    if (WaveActiveAllTrue(!indexValid))
    {
        if (WaveIsFirstLane())
        {
            InterlockedCompareStore(inoutLookback[thisBlockIndex], 0, zstdgpu_Encode31BitLookbackFull(kzstdgpu_FseProbTableIndex_Unused));
        }
    }

    // STEP 1. At least one lane is valid -- propagate within wave and store the last propagated value.
    if (WaveActiveAnyTrue(indexValid))
    {
        uint32_t x = fseIndex;
        WAVE_PROPAGATE_STEP(x, 2)
        WAVE_PROPAGATE_STEP(x, 4)
        WAVE_PROPAGATE_STEP(x, 8)
        WAVE_PROPAGATE_STEP(x, 16)
        WAVE_PROPAGATE_STEP(x, 32)
        const uint32_t xLast = WaveReadLaneAt(x, lastLocalIndex);
        if (WaveIsFirstLane())
        {
            InterlockedCompareStore(inoutLookback[thisBlockIndex], 0, zstdgpu_Encode31BitLookbackFull(xLast));
        }
    }

    // STEP 3. Determine if we need to lookback to a preceding block to resolve `Repeat`.
    bool needsLookback = false;
    if (fseIndex != kzstdgpu_FseProbTableIndex_Unused)
    {
        needsLookback = WaveReadLaneFirst(fseIndex) == kzstdgpu_FseProbTableIndex_Repeat;
    }
    const bool needsLookbackUniform = WaveActiveAnyTrue(needsLookback);

    uint32_t fseIndexPropagated = fseIndex;

    if (0 != thisBlockIndex && needsLookbackUniform)
    {
        uint32_t fseTableIndexLookback = fseIndex;
        if (WaveIsFirstLane())
        {
            uint32_t prevBlockIndex = thisBlockIndex - 1u;
            bool needsLookbackLoop = needsLookbackUniform;
            while (needsLookbackLoop)
            {
                uint32_t lookbackIndex;
                InterlockedAdd(inoutLookback[prevBlockIndex], 0, lookbackIndex);
                if (zstdgpu_Decode31BitLookbackFlags(lookbackIndex) > 0)
                {
                    const uint32_t maskedLookbackIndex = zstdgpu_Decode31BitLookbackValue(lookbackIndex);
                    if (maskedLookbackIndex == kzstdgpu_FseProbTableIndex_Unused)
                    {
                        /**
                         *  NOTE(pamartis): There's no useful data in the current `lookback`
                         *  so proceed to the next one (backward).
                         *  If we reach the first `lookback` which always contain the correct indices for propagation,
                         *  we terminate early without going into the next iteration
                         */
                        if (prevBlockIndex == 0)
                        {
                            needsLookbackLoop = false;
                        }
                        else
                        {
                            --prevBlockIndex;
                        }
                        /**
                         *  NOTE(pamartis): We found the `lookback` index in `Ready` state that is `Unused`,
                         *  and decremented the block index for lookback, so continue into the next iteration
                         */
                    }
                    else
                    {
                        /** NOTE(pamartis): We found the `lookback` index in `Ready` state other than `Unused` */
                        needsLookbackLoop = false;
                        fseTableIndexLookback = maskedLookbackIndex;
                    }
                }
            }
        }

        // Replace the first lane's `Repeat` value with the value from the preceding block.
        const uint32_t fseTableIndexLookbackUniform = WaveReadLaneFirst(fseTableIndexLookback);
        if (needsLookback)
        {
            if (WaveIsFirstLane())
            {
                fseIndexPropagated = fseTableIndexLookbackUniform;
            }
        }
    }

    // STEP 4. With the first lane resolved, propagate across the wave to fill remaining `Repeat` lanes.
    const bool needPropagateAcrossWave = fseIndexPropagated == kzstdgpu_FseProbTableIndex_Repeat;
    if (WaveActiveAnyTrue(needPropagateAcrossWave))
    {
        uint32_t x = fseIndexPropagated;
        WAVE_PROPAGATE_STEP(x, 2)
        WAVE_PROPAGATE_STEP(x, 4)
        WAVE_PROPAGATE_STEP(x, 8)
        WAVE_PROPAGATE_STEP(x, 16)
        WAVE_PROPAGATE_STEP(x, 32)
        if (needPropagateAcrossWave)
        {
            fseIndexPropagated = x;
        }
    }

    #undef WAVE_PROPAGATE_STEP
    #undef WAVE_BROADCAST
    #undef WAVE_SHUFFLE

    return fseIndexPropagated;
}

#else

#define zstdgpu_PropagateFseIndexCpu(inoutFseIndex, inoutLastFseIndex)  \
    do                                                                  \
    {                                                                   \
        if (inoutFseIndex < kzstdgpu_FseProbTableIndex_Repeat)          \
        {                                                               \
            inoutLastFseIndex = inoutFseIndex;                          \
        }                                                               \
        else if (inoutFseIndex == kzstdgpu_FseProbTableIndex_Repeat)    \
        {                                                               \
            inoutFseIndex = inoutLastFseIndex;                          \
        }                                                               \
    }                                                                   \
    while (0)

#endif

static void zstdgpu_ShaderEntry_ParseCompressedBlocks(ZSTDGPU_PARAM_INOUT(zstdgpu_ParseCompressedBlocks_SRT) srt, uint32_t threadId)
{
    if (threadId >= srt.compressedBlockCount)
        return;

    zstdgpu_Forward_BitBuffer buffer;
    zstdgpu_OffsetAndSize blockRef = srt.inBlocksCMPRefs[threadId];

    /*
     *  An entropy-only block sits before the decoded window and exists solely so the tables it
     *  defines are available to in-window blocks that reuse them. Its headers are parsed in full --
     *  that is the point -- but it emits no literal streams, no sequences and no output bytes.
     */
    const uint32_t entropyOnly = zstdgpu_DecodeBlockIsEntropyOnly(blockRef.size);
    blockRef.size = zstdgpu_DecodeBlockSize(blockRef.size);

    zstdgpu_Forward_BitBuffer_InitWithSegment(buffer, srt.inCompressedData, blockRef, srt.compressedBufferSizeInBytes);

    zstdgpu_CompressedBlockData outBlockData;
    zstdgpu_Init_CompressedBlockData(outBlockData);

    uint32_t fseTableIndexHufW = kzstdgpu_FseProbTableIndex_Unused;

    zstdgpu_Forward_BitBuffer_Refill(buffer, 2 + 2);

    // Literals can be stored uncompressed or compressed using Huffman prefix codes.
    // When compressed, a tree description may optionally be present, followed by 1 or 4 streams.

    // Header is in charge of describing how literals are packed.
    // It's a byte-aligned variable-size bitfield, ranging from 1 to 5 bytes, using little-endian convention.
    //
    //  | `Literals_Block_Type` | `Size_Format` | `Regenerated_Size` | [`Compressed_Size`] |
    //  | --------------------- | ------------- | ------------------ | ------------------- |
    //  |       2 bits          |  1 - 2 bits   |    5 - 20 bits     |     0 - 18 bits     |
    //
    // `Literals_Block_Type`
    //
    //  This field uses 2 lowest bits of first byte, describing 4 different block types :
    //
    //      | `Literals_Block_Type`       | Value |
    //      | --------------------------- | ----- |
    //      | `Raw_Literals_Block`        |   0   |
    //      | `RLE_Literals_Block`        |   1   |
    //      | `Compressed_Literals_Block` |   2   |
    //      | `Treeless_Literals_Block`   |   3   |
    const uint32_t literalBlockType = zstdgpu_Forward_BitBuffer_GetNoRefill(buffer, 2);

    //
    const uint32_t literalBlockSzFmt = zstdgpu_Forward_BitBuffer_GetNoRefill(buffer, 2);

    #ifdef __hlsl_dx_compiler
        const uint32_t hufLitStreamCount = (0 != entropyOnly)
                                         ? 0u
                                         : ((literalBlockType >= 2u) ? ((0x0u == literalBlockSzFmt) ? 1u : 4u) : 0u);
        const uint32_t hufLitStreamStart = zstdgpu_OrderedAppendIndex(srt.inoutLitStreamCountPrefixLookback, hufLitStreamCount, threadId, kzstdgpu_TgSizeX_ParseCompressedBlocks);
    #else
        const uint32_t hufLitStreamStart = srt.inoutCounters[0].HUF_Streams;
    #endif

    uint32_t regeneratedSize = 0;
    // `Size_Format` is divided into 2 families :
    //      - For `Raw_Literals_Block` and `RLE_Literals_Block`, it's only necessary to decode `Regenerated_Size`.
    //        There is no `Compressed_Size` field.
    if (0x1 >= literalBlockType)
    {
        //  `Size_Format` uses 1 _or_ 2 bits. Its value is : `Size_Format = (Literals_Section_Header[0]>>2) & 3`
        //      - `Size_Format` == 00 or 10 : `Size_Format` uses 1 bit.
        if (0 == zstdgpu_BitFieldExtractU32(literalBlockSzFmt, 0, 1))
        {
            //  `Regenerated_Size` uses 5 bits (0-31).
            //  `Literals_Section_Header` uses 1 byte.
            //  `Regenerated_Size = Literals_Section_Header[0]>>3`
            regeneratedSize = (zstdgpu_Forward_BitBuffer_Get(buffer, 8 - 4) << 1) | zstdgpu_BitFieldExtractU32(literalBlockSzFmt, 1, 1);
        }
        // - `Size_Format` == 01 : `Size_Format` uses 2 bits.
        else if (0x1 == literalBlockSzFmt)
        {
            //  `Regenerated_Size` uses 12 bits (0-4095).
            //  `Literals_Section_Header` uses 2 bytes.
            //  `Regenerated_Size = (Literals_Section_Header[0]>>4) + (Literals_Section_Header[1]<<4)`
            regeneratedSize = zstdgpu_Forward_BitBuffer_Get(buffer, 16 - 4);
        }
        // - `Size_Format` == 11 : `Size_Format` uses 2 bits.
        else
        {
            //  `Regenerated_Size` uses 20 bits (0-1048575).
            //  `Literals_Section_Header` uses 3 bytes.
            //  `Regenerated_Size = (Literals_Section_Header[0]>>4) + (Literals_Section_Header[1]<<4) + (Literals_Section_Header[2]<<12)`
            regeneratedSize = zstdgpu_Forward_BitBuffer_Get(buffer, 24 - 4);
        }

        if (literalBlockType == 0)
        {
            outBlockData.literal.offs = zstdgpu_Forward_BitBuffer_GetByteOffset(buffer);
            outBlockData.literal.size = zstdgpu_EncodeRawLitTypeIntoLitSize((0 != entropyOnly) ? 0u : regeneratedSize);
            zstdgpu_Forward_BitBuffer_Skip(buffer, regeneratedSize);
        }
        else
        {
            outBlockData.literal.offs = zstdgpu_Forward_BitBuffer_Get(buffer, 8);
            outBlockData.literal.size = zstdgpu_EncodeRleLitTypeIntoLitSize((0 != entropyOnly) ? 0u : regeneratedSize);
        }

        const uint32_t rawStreamCountPerWave = WaveActiveCountBits((literalBlockType == 0) && (0 == entropyOnly));
        const uint32_t rleStreamCountPerWave = WaveActiveCountBits((literalBlockType == 1) && (0 == entropyOnly));
        if (WaveIsFirstLane())
        {
            InterlockedAdd(srt.inoutCounters[0].RAW_Streams, rawStreamCountPerWave);
            InterlockedAdd(srt.inoutCounters[0].RLE_Streams, rleStreamCountPerWave);
        }
    }
    // ...
    //      - For `Compressed_Block` and `Treeless_Literals_Block`, it's required to decode both `Compressed_Size`
    //        and `Regenerated_Size` (the decompressed size). It's also necessary to decode the number of streams (1 or 4).
    else
    {
        //  `Size_Format` always uses 2 bits.
        //  - `Size_Format` == 00 : A single stream.
        //  - `Size_Format` == 01 : 4 streams.
        //  - `Size_Format` == 10 : 4 streams.
        //  - `Size_Format` == 11 : 4 streams.
        const uint32_t streamCount = (0x0 == literalBlockSzFmt) ? 1 : 4;

        uint32_t compressedSize = 0;

        //  - `Size_Format` == 00 : A single stream. Both `Regenerated_Size` and `Compressed_Size` use 10 bits (0-1023).
        //  - `Size_Format` == 01 : 4 streams. Both `Regenerated_Size` and `Compressed_Size` use 10 bits (0-1023).
        //      `Literals_Section_Header` uses 3 bytes.
        if (0x1 >= literalBlockSzFmt)
        {
            zstdgpu_Forward_BitBuffer_Refill(buffer, 10 + 10);
            regeneratedSize = zstdgpu_Forward_BitBuffer_GetNoRefill(buffer, 10);
            compressedSize = zstdgpu_Forward_BitBuffer_GetNoRefill(buffer, 10);
        }
        //  - `Size_Format` == 10 : 4 streams. Both `Regenerated_Size` and `Compressed_Size` use 14 bits (6-16383).
        //      `Literals_Section_Header` uses 4 bytes.
        else if (0x2 == literalBlockSzFmt)
        {
            zstdgpu_Forward_BitBuffer_Refill(buffer, 14 + 14);
            regeneratedSize = zstdgpu_Forward_BitBuffer_GetNoRefill(buffer, 14);
            compressedSize = zstdgpu_Forward_BitBuffer_GetNoRefill(buffer, 14);
        }
        // - `Size_Format` == 11 : 4 streams. Both `Regenerated_Size` and `Compressed_Size` use 18 bits (6-262143).
        //      `Literals_Section_Header` uses 5 bytes.
        else
        {
            // CONSIDER: [32; 64] - bit buffer reads
            regeneratedSize = zstdgpu_Forward_BitBuffer_Get(buffer, 18);
            compressedSize = zstdgpu_Forward_BitBuffer_Get(buffer, 18);
        }

        if (kzstdgpu_MaxCount_LiteralBytes < regeneratedSize)
        {
            ZSTDGPU_BREAK(); // Corruption
        }

        const uint32_t emittedStreamCount = (0 != entropyOnly) ? 0u : streamCount;
        const uint32_t emittedRegenSize   = (0 != entropyOnly) ? 0u : regeneratedSize;

        const uint32_t streamCountPerWave = WaveActiveSum(emittedStreamCount);
        const uint32_t regeneratedSizePerWave = WaveActiveSum(emittedRegenSize);

        uint32_t regeneratedOffsetPerWave = 0;
        if (WaveIsFirstLane())
        {
            InterlockedAdd(srt.inoutCounters[0].HUF_Streams, streamCountPerWave);
            InterlockedAdd(srt.inoutCounters[0].HUF_Streams_DecodedBytes, regeneratedSizePerWave, regeneratedOffsetPerWave);
        }
        const uint32_t regeneratedOffset = WaveReadLaneFirst(regeneratedOffsetPerWave) + WavePrefixSum(emittedRegenSize);

        outBlockData.literal.offs = regeneratedOffset;
        outBlockData.literal.size = zstdgpu_EncodeCmpLitTypeIntoLitSize(emittedRegenSize);
        outBlockData.litStreamIndex = hufLitStreamStart;

        //  Note: `Compressed_Size` includes the size of the Huffman Tree description when it is present.
        //  Note 2: `Compressed_Size` can never be `==0`.
        //      Even in single-stream scenario, assuming an empty content, it must be `>=1`, since it contains at least the final end bit flag.
        //      In 4-streams scenario, a valid `Compressed_Size` is necessarily `>= 10` (6 bytes for the jump table, + 4x1 bytes for the 4 streams).
        if (0x0 == literalBlockSzFmt)
        {
            if (1 > compressedSize)
            {
                ZSTDGPU_BREAK();
            }
        }
        else
        {
            if (10 > compressedSize)
            {
                ZSTDGPU_BREAK();
            }
        }

        //  `Huffman_Tree_Description`
        //      This section is only present when `Literals_Block_Type` type is `Compressed_Literals_Block` (`2`).
        //      The tree describes the weights of all literals symbols that can be present in the literals block, at least 2 and up to 256.
        //      The size of `Huffman_Tree_Description` is determined during decoding process, it must be used to determine where streams begin.
        //          `Total_Streams_Size = Compressed_Size - Huffman_Tree_Description_Size`.
        if (0x2 == literalBlockType)
        {
            //  `Huffman Tree header`
            //      This is a single byte value (0-255), which describes how the series of weights is encoded.
            const uint32_t headerByte = zstdgpu_Forward_BitBuffer_Get(buffer, 8);
            // - if `headerByte` < 128 : the series of weights is compressed using FSE
            //      The length of the FSE-compressed series is equal to `headerByte` (0-127).
            if (128 > headerByte)
            {
                const uint32_t fseProbOffs = zstdgpu_Forward_BitBuffer_GetByteOffset(buffer);

                #define ALLOCATE_FSE_TABLE_INDEX(name)                                      \
                    const uint32_t fseWaveTableCount##name = WaveActiveCountBits(true);     \
                    uint32_t fseWaveTableStart##name = 0;                                   \
                    if (WaveIsFirstLane())                                                  \
                    {                                                                       \
                        InterlockedAdd(                                                     \
                            srt.inoutCounters[0].Fse##name,                                 \
                            fseWaveTableCount##name,                                        \
                            fseWaveTableStart##name                                         \
                        );                                                                  \
                    }                                                                       \
                    fseTableIndex##name = zstdgpu_ComputeFseIndex##name(                    \
                        WaveReadLaneFirst(fseWaveTableStart##name) + WavePrefixCountBits(true),\
                        srt.compressedBlockCount                                            \
                    );                                                                      \
                    zstdgpu_ParseFseHeader(buffer, srt.inoutFseInfos, srt.inoutFseProbs, fseTableIndex##name, kzstdgpu_FseProbMaxAccuracy_##name, srt.compressedBlockCount)

                ALLOCATE_FSE_TABLE_INDEX(HufW);

                fseTableIndexHufW -= zstdgpu_ComputeFseIndexHufW(0, srt.compressedBlockCount);

                zstdgpu_OffsetAndSize fseCompressedHuffmanWeights;
                fseCompressedHuffmanWeights.offs = zstdgpu_Forward_BitBuffer_GetByteOffset(buffer);
                fseCompressedHuffmanWeights.size = headerByte - (fseCompressedHuffmanWeights.offs - fseProbOffs);
                zstdgpu_Forward_BitBuffer_Skip(buffer, fseCompressedHuffmanWeights.size);

                srt.inoutHufRefs[fseTableIndexHufW] = fseCompressedHuffmanWeights;

                // NOTE(pamartis): We write zero here to initialize `counts` because the actual number
                // of Huffman Weights becomes known after they are decompressed (which happens in another kernel)
                srt.inoutDecompressedHuffmanWeightCount[fseTableIndexHufW] = 0;

                ZSTDGPU_ASSERT(fseCompressedHuffmanWeights.offs - fseProbOffs < headerByte);

                // +1: account for `headerByte`
                compressedSize -= headerByte + 1;
            }
            //  - if `headerByte` >= 128 :
            //      -  the series of weights uses a direct representation, where each `Weight` is encoded directly as a 4 bits field (0-15).
            //      - They are encoded forward, 2 weights to a byte, first weight taking the top four bits and second one taking the bottom four.
            //          * e.g. the following operations could be used to read the weights:
            //              `Weight[0] = (Byte[0] >> 4), Weight[1] = (Byte[0] & 0xf)`, etc.
            //      - The full representation occupies `Ceiling(Number_of_Weights/2)` bytes, meaning it uses only full bytes even if `Number_of_Weights` is odd.
            //      - `Number_of_Weights = headerByte - 127`.
            //          * Note that maximum `Number_of_Weights` is 255-127 = 128, therefore, only up to 128 `Weight` can be encoded using direct representation.
            //          * Since the last non-zero `Weight` is _not_ encoded, this scheme is compatible with alphabet sizes of up to 129 symbols, hence including literal symbol 128.
            //          * If any literal symbol > 128 has a non-zero `Weight`, direct representation is not possible. In such case, it's necessary to use FSE compression.
            else
            {
                const uint32_t uncompressedHuffmanWeightsCountPerWave = WaveActiveCountBits(true);
                uint32_t uncompressedHuffmanWeightsStartPerWave = 0;
                if (WaveIsFirstLane())
                {
                    InterlockedAdd(srt.inoutCounters[0].HUF_WgtStreams, uncompressedHuffmanWeightsCountPerWave, uncompressedHuffmanWeightsStartPerWave);
                }
                fseTableIndexHufW = WaveReadLaneFirst(uncompressedHuffmanWeightsStartPerWave) + WavePrefixCountBits(true);

                const uint32_t huffWeightCnt = headerByte - 127;

                zstdgpu_OffsetAndSize uncompressedHuffmanWeights;
                uncompressedHuffmanWeights.offs = zstdgpu_Forward_BitBuffer_GetByteOffset(buffer);
                uncompressedHuffmanWeights.size = (huffWeightCnt + 1) >> 1;
                zstdgpu_Forward_BitBuffer_Skip(buffer, uncompressedHuffmanWeights.size);

                // NOTE(pamartis): store the reference to the uncompressed weights at the end of the stream
                // to save memory and use `compressedBlockCount` references for both FSE-compressed and
                // uncompressed references
                fseTableIndexHufW = srt.compressedBlockCount - 1 - fseTableIndexHufW;

                srt.inoutHufRefs[fseTableIndexHufW] = uncompressedHuffmanWeights;
                zstdgpu_TypedStoreU8(srt.inoutDecompressedHuffmanWeightCount, fseTableIndexHufW, huffWeightCnt);

                // +1: account for `headerByte`
                compressedSize -= uncompressedHuffmanWeights.size + 1;
            }
        }
        else
        {
            fseTableIndexHufW = kzstdgpu_FseProbTableIndex_Repeat;
        }

        if (0 != entropyOnly)
        {
            /*
             *  Entropy-only: the Huffman table description above has been captured (that is the
             *  whole reason this block is here), but no literal streams are emitted. Step over the
             *  payload in one go to reach the sequences section. `compressedSize` has already had
             *  the tree description subtracted, so it covers the 4-stream jump table too.
             */
            zstdgpu_Forward_BitBuffer_Skip(buffer, compressedSize);
        }
        else if (1 == streamCount)
        {
            srt.inoutLitRefs[hufLitStreamStart].src.offs = zstdgpu_Forward_BitBuffer_GetByteOffset(buffer);
            srt.inoutLitRefs[hufLitStreamStart].src.size = compressedSize;
            srt.inoutLitRefs[hufLitStreamStart].dst.offs = regeneratedOffset;
            srt.inoutLitRefs[hufLitStreamStart].dst.size = regeneratedSize;
            zstdgpu_Forward_BitBuffer_Skip(buffer, compressedSize);
        }
        else
        {
            zstdgpu_Forward_BitBuffer_Refill(buffer, 16 + 16);
            const uint32_t litStream0Size = zstdgpu_Forward_BitBuffer_GetNoRefill(buffer, 16);
            const uint32_t litStream1Size = zstdgpu_Forward_BitBuffer_GetNoRefill(buffer, 16);
            const uint32_t litStream2Size = zstdgpu_Forward_BitBuffer_Get(buffer, 16);

            srt.inoutLitRefs[hufLitStreamStart + 0].src.size = litStream0Size;
            srt.inoutLitRefs[hufLitStreamStart + 1].src.size = litStream1Size;
            srt.inoutLitRefs[hufLitStreamStart + 2].src.size = litStream2Size;

            compressedSize -= 6;

            const uint32_t compressedSize3Streams = litStream0Size
                                                  + litStream1Size
                                                  + litStream2Size;

            ZSTDGPU_ASSERT(compressedSize >= compressedSize3Streams);
            const uint32_t litStream3Size = compressedSize - compressedSize3Streams;
            srt.inoutLitRefs[hufLitStreamStart + 3].src.size = litStream3Size;

            const uint32_t dstSize = (regeneratedSize + 3) / 4;
            uint32_t dstOffs = regeneratedOffset;

            srt.inoutLitRefs[hufLitStreamStart + 0].src.offs = zstdgpu_Forward_BitBuffer_GetByteOffset(buffer);
            srt.inoutLitRefs[hufLitStreamStart + 0].dst.offs = dstOffs;
            srt.inoutLitRefs[hufLitStreamStart + 0].dst.size = dstSize;
            dstOffs += dstSize;
            zstdgpu_Forward_BitBuffer_Skip(buffer, litStream0Size);

            srt.inoutLitRefs[hufLitStreamStart + 1].src.offs = zstdgpu_Forward_BitBuffer_GetByteOffset(buffer);
            srt.inoutLitRefs[hufLitStreamStart + 1].dst.offs = dstOffs;
            srt.inoutLitRefs[hufLitStreamStart + 1].dst.size = dstSize;
            dstOffs += dstSize;
            zstdgpu_Forward_BitBuffer_Skip(buffer, litStream1Size);

            srt.inoutLitRefs[hufLitStreamStart + 2].src.offs = zstdgpu_Forward_BitBuffer_GetByteOffset(buffer);
            srt.inoutLitRefs[hufLitStreamStart + 2].dst.offs = dstOffs;
            srt.inoutLitRefs[hufLitStreamStart + 2].dst.size = dstSize;
            dstOffs += dstSize;
            zstdgpu_Forward_BitBuffer_Skip(buffer, litStream2Size);

            srt.inoutLitRefs[hufLitStreamStart + 3].src.offs = zstdgpu_Forward_BitBuffer_GetByteOffset(buffer);
            srt.inoutLitRefs[hufLitStreamStart + 3].dst.offs = dstOffs;
            srt.inoutLitRefs[hufLitStreamStart + 3].dst.size = regeneratedSize - dstSize * 3;
            zstdgpu_Forward_BitBuffer_Skip(buffer, litStream3Size);
        }
    }
    // NOTE(pamartis): The reason we output decompressed literal size into the buffer storing decompressed
    // block sizes for prefix computations (to know starting position where to write decompresed data):
    //      1. For compresssed blocks without sequences, the size (of content) of decompressed literal
    //         is the size of the decompressed block
    //      2. For compressed blocks with sequences, we need the size of decompressed literal to compute
    //         the size of decompressed block as `blockSize = SUM(mlen[i]) + literalSize`
    //         because literal is fully copied in chunks (of llen bytes per sequence) + via the final copy
    //         of the remaining portion of literals not copied via sequence execution.
    const uint32_t blockIndexInFrame = srt.inGlobalBlockIndexPerCmpBlock[threadId];

    srt.inoutBlockSizePrefix[blockIndexInFrame] = zstdgpu_DecodeLitSize(outBlockData.literal.size);

    // A "HufLit" is a literal block that carries a Huffman Table (literalBlockType == 2, i.e. FullTree).
    // Its hufLitId (compacted, in cmpLit-encounter order) keys the per-HT literal stream range.
    const bool isHufLit = (literalBlockType == 2);

    #ifndef __hlsl_dx_compiler
        const uint32_t hufLitId = srt.inoutCounters[0].HufLit;
    #endif

    const uint32_t hufLitCountPerWave = WaveActiveCountBits(isHufLit);
    if (WaveIsFirstLane())
    {
        InterlockedAdd(srt.inoutCounters[0].HufLit, hufLitCountPerWave);
    }

    #ifdef __hlsl_dx_compiler
        const uint32_t hufLitId = zstdgpu_OrderedAppendIndex(srt.inoutHufLitCompactionLookback, isHufLit, threadId, kzstdgpu_TgSizeX_ParseCompressedBlocks);
    #endif

    //
    // NOTE(pamartis): every thread with a literal block storing Huffman table writes:
    //  - `HufWIdToHufLitId` - a backward mapping from Huffman Weight table index
    //    to this literal block index*
    //
    //  - `HufLitIdToLitStreamId` - a mapping from this literal block* index to the index of the first
    //    stream (compacted in-order)
    //
    //  * (compacted across similar literal blocks with Huffman table)
    //
    ZSTDGPU_BRANCH if (isHufLit)
    {
        srt.inoutHufWIdToHufLitId[fseTableIndexHufW]  = hufLitId;
        srt.inoutHufLitIdToLitStreamId[hufLitId]      = outBlockData.litStreamIndex;
        srt.inoutHufLitIdToHufWId_DBG[hufLitId]       = fseTableIndexHufW;
    }

    // `Sequences_Section_Header`
    // Consists of 2 items:
    //      -`Number_of_Sequences`
    //      - Symbol compression modes
    //
    // `Number_of_Sequences`
    //
    // This is a variable size field using between 1 and 3 bytes. Let's call its first byte `byte0`.
    const uint32_t sequenceByte0 = zstdgpu_Forward_BitBuffer_Get(buffer, 8);

    // - `if (byte0 < 128)` : `Number_of_Sequences = byte0`.Uses 1 byte.
    uint32_t seqCount = 0;
    if (sequenceByte0 < 128)
    {
        seqCount = sequenceByte0;
    }
    // - `if (byte0 < 255)` : `Number_of_Sequences = ((byte0 - 0x80) << 8) + byte1`. Uses 2 bytes. Note that the 2 bytes format fully overlaps the 1 byte format.
    else if (sequenceByte0 < 255)
    {
        seqCount = ((sequenceByte0 - 128) << 8) + zstdgpu_Forward_BitBuffer_Get(buffer, 8);
    }
    // - `if (byte0 == 255)`: `Number_of_Sequences = byte1 + (byte2 << 8) + 0x7F00`. Uses 3 bytes.
    else
    {
        seqCount = zstdgpu_Forward_BitBuffer_Get(buffer, 16) + 0x7F00;
    }

    const bool seqStreamPresent = 0 != seqCount;

    /*
     *  An entropy-only block still takes a sequence-stream SLOT when it has a sequences section,
     *  because that slot is what carries its FSE table ids into the `Repeat_Mode` lookback chain
     *  that in-window blocks resolve against. It contributes zero SEQUENCES, so it consumes no
     *  arena space and decodes nothing.
     */
    const uint32_t emittedSeqCount = (0 != entropyOnly) ? 0u : seqCount;

    const uint32_t waveSeqStreamCount = WaveActiveCountBits(seqStreamPresent);
    const uint32_t waveSeqCount = WaveActiveSum(emittedSeqCount);

    uint32_t fseTableIndexLLen = kzstdgpu_FseProbTableIndex_Unused;
    uint32_t fseTableIndexOffs = kzstdgpu_FseProbTableIndex_Unused;
    uint32_t fseTableIndexMLen = kzstdgpu_FseProbTableIndex_Unused;

    // Which entropy tables this block defines, for a partial decode's resume record: a later block may
    // reuse the last definition of each. Only a block whose literals carry a Huffman tree defines the
    // Huffman table, and only a block with sequences can define FSE tables (any mode but `Repeat_Mode`).
    uint32_t tableDefs = (literalBlockType == 2) ? kzstdgpu_BlockTableDef_Huf : 0u;

    #ifndef __hlsl_dx_compiler
        const uint32_t seqStreamIndex = srt.inoutCounters[0].Seq_Streams;
        const uint32_t seqIndex = srt.inoutCounters[0].Seq_Streams_DecodedItems;
    #endif

    if (WaveIsFirstLane())
    {
        InterlockedAdd(srt.inoutCounters[0].Seq_Streams, waveSeqStreamCount);
        InterlockedAdd(srt.inoutCounters[0].Seq_Streams_DecodedItems, waveSeqCount);
    }

    #ifdef __hlsl_dx_compiler
        const uint32_t seqStreamIndex = zstdgpu_OrderedAppendIndex(srt.inoutBlockSeqCountPrefixLookback, seqStreamPresent, threadId, kzstdgpu_TgSizeX_ParseCompressedBlocks);
        const uint32_t seqIndex = zstdgpu_OrderedAppendIndex(srt.inoutSeqCountPrefixLookback, emittedSeqCount, threadId, kzstdgpu_TgSizeX_ParseCompressedBlocks);
    #endif

    //  `if (Number_of_Sequences == 0)` : there are no sequences.
    //      The sequence section stops immediately,
    //      FSE tables used in `Repeat_Mode` aren't updated.
    //      Block's decompressed content is defined solely by the Literals Section content.
    //
    if (0 != seqCount)
    {
        // Symbol compression modes
        //
        // This is a single byte, defining the compression mode of each symbol type.
        //
        // | Bit number |       7 - 6             |       5 - 4    |         3 - 2        |    1 - 0   |
        // | -----------|-------------------------|----------------|----------------------|------------|
        // | Field name | `Literals_Lengths_Mode` | `Offsets_Mode` | `Match_Lengths_Mode` | `Reserved` |
        //
        // The last field, `Reserved`, must be all - zeroes.
        const uint32_t compressionModes = zstdgpu_Forward_BitBuffer_Get(buffer, 8);

        outBlockData.seqStreamIndex = seqStreamIndex;
        srt.inoutPerSeqStreamSeqStart[outBlockData.seqStreamIndex] = seqIndex;

        if (0 != zstdgpu_BitFieldExtractU32(compressionModes, 0, 2))
        {
            ZSTDGPU_BREAK();
        }

        #define PARSE_FSE_TABLE(startBit, name)                                             \
            const uint32_t mode##name = zstdgpu_BitFieldExtractU32(compressionModes, startBit, 2); \
            if (2 == mode##name)                                                            \
            {                                                                               \
                ALLOCATE_FSE_TABLE_INDEX(name);                                             \
            }                                                                               \
            else if (0 == mode##name)                                                       \
            {                                                                               \
                /** default FSE table is always at index '0' in a chunk of appropriate type*/\
                fseTableIndex##name = zstdgpu_ComputeFseIndex##name(0, srt.compressedBlockCount);\
            }                                                                               \
            else if (1 == mode##name)                                                       \
            {                                                                               \
                fseTableIndex##name = zstdgpu_Forward_BitBuffer_Get(buffer, 8);              \
            }                                                                               \
            else/* if (3 == mode##name)*/                                                   \
            {                                                                               \
                fseTableIndex##name = kzstdgpu_FseProbTableIndex_Repeat;                     \
            }

        PARSE_FSE_TABLE(6, LLen)
        PARSE_FSE_TABLE(4, Offs)
        PARSE_FSE_TABLE(2, MLen)

        tableDefs |= (3u != modeLLen ? kzstdgpu_BlockTableDef_LLen : 0u)
                   | (3u != modeOffs ? kzstdgpu_BlockTableDef_Offs : 0u)
                   | (3u != modeMLen ? kzstdgpu_BlockTableDef_MLen : 0u);

        #undef PARSE_FSE_TABLE
        #undef ALLOCATE_FSE_TABLE_INDEX

        const uint32_t offs = zstdgpu_Forward_BitBuffer_GetByteOffset(buffer);
        srt.inoutSeqStreamToRef[outBlockData.seqStreamIndex].offs = offs;
        srt.inoutSeqStreamToRef[outBlockData.seqStreamIndex].size = buffer.datasz - offs;

        // NOTE(pamartis): given the prefix sum (exclusive) of compressed block counts in each frame (srt.inPerFrameBlockCountCMP)
        // each threadId (compressed block index) does a binary search of its ZSTD frame index
        // when the frame index is found, the minimal index across all sequence streams in a frame is stored
        //
        // Entropy-only streams are EXCLUDED from both. The minimum names the stream that seeds the
        // frame's repeat offsets (from the resume record, or the frame-start constants) and the
        // maximum names the stream whose final offsets are written back. An entropy-only stream sits
        // before the window and decodes nothing, so letting it win either would seed or persist the
        // repeat-offset chain at the wrong end of the frame -- silently, and with plausible output.
        if (0 == entropyOnly)
        {
            const uint32_t frameIndex = zstdgpu_BinarySearch(srt.inPerFrameBlockCountCMP, 0, srt.frameCount, threadId);

            // TODO (pamartis): Add scalarisation loop if needed
            InterlockedMin(srt.inoutPerFrameSeqStreamMinIdx[frameIndex], outBlockData.seqStreamIndex);
            // The maximum is the mirror of the minimum and exists for the same reason: resuming a
            // frame needs the repeat offsets left by its *last* sequence stream, and there is no
            // other way to name that stream without scanning forward past frames that have none.
            InterlockedMax(srt.inoutPerFrameSeqStreamMaxIdx[frameIndex], outBlockData.seqStreamIndex);
        }
    }

    if (0 != seqCount)
    {
        srt.inoutSeqStreamToLLenFseId[outBlockData.seqStreamIndex] = fseTableIndexLLen;
        srt.inoutSeqStreamToOffsFseId[outBlockData.seqStreamIndex] = fseTableIndexOffs;
        srt.inoutSeqStreamToMLenFseId[outBlockData.seqStreamIndex] = fseTableIndexMLen;
        srt.inoutSeqStreamToBlockId[outBlockData.seqStreamIndex]   = blockIndexInFrame;
    }

    srt.inoutCompressedBlocks[threadId] = outBlockData;
    srt.inoutBlockTableDefs[threadId] = tableDefs;
}

// LDS partitioning macro list for FSE Table Initialisation (default shader)
#define ZSTDGPU_INIT_FSE_TABLE_LDS_DEFAULT(base, size)                                                      \
    ZSTDGPU_LDS_SIZE(size)                                                                                  \
    ZSTDGPU_LDS_BASE(base)                                                                                  \
    ZSTDGPU_LDS_REGION(CompactedPositiveFrqPrefixSumAndSymbols  , kzstdgpu_MaxCount_FseProbs)               \
    ZSTDGPU_LDS_REGION(SymbolBitMasks                           , kzstdgpu_MaxCount_FseElemsAllDigitBits)

// LDS partitioning macro list for FSE Table Initialisation (experimental shader)
#define ZSTDGPU_INIT_FSE_TABLE_LDS_EXPERIMENTAL(base, size)                                                 \
    ZSTDGPU_LDS_SIZE(size)                                                                                  \
    ZSTDGPU_LDS_BASE(base)                                                                                  \
    ZSTDGPU_LDS_REGION(CompactedPositiveFrqPrefixSumAndSymbols  , kzstdgpu_MaxCount_FseElems)               \
    ZSTDGPU_LDS_REGION(SymbolShuffleScratch                     , kzstdgpu_MaxCount_FseElems)               \
    ZSTDGPU_LDS_REGION(SymbolBitMasks                           , kzstdgpu_MaxCount_FseElemsOneDigitBits * 2)

// LDS partitioning macro list tail for FSE Table Initialisation (when threadgroup contains multiple waves).
//
// SpreadSymbols hands the spread FSE-table symbols to the rank/nstate transpose through LDS. In a multi-wave
// threadgroup those two phases run on different waves; GroupMemoryBarrierWithGroupSync orders group-shared (LDS)
// memory but NOT cross-wave UAV/device-memory writes, so handing the symbols off through the `inoutFseElems` UAV
// can read stale symbols on GPUs with a weak memory model (observed flakily on NVIDIA Pascal), corrupting the
// per-symbol rank / FSE `nstate`. LDS is coherent across waves under that barrier on every GPU. Multi-wave only;
// single-wave targets keep the direct-to-UAV path.
#define ZSTDGPU_INIT_FSE_TABLE_LDS_MULTI_WAVE()                                                             \
    ZSTDGPU_LDS_REGION(PerWaveDword0                            , kzstdgpu_WaveCountMax_InitFseTable)       \
    ZSTDGPU_LDS_REGION(PerWaveDword1                            , kzstdgpu_WaveCountMax_InitFseTable)       \
    ZSTDGPU_LDS_REGION(PerWaveDword2                            , kzstdgpu_WaveCountMax_InitFseTable)       \
    ZSTDGPU_LDS_REGION(PerGroupDword0                           , 1)                                        \
    ZSTDGPU_LDS_REGION(PerGroupDword1                           , 1)                                        \
    ZSTDGPU_LDS_REGION(PerGroupDword2                           , 1)                                        \
    ZSTDGPU_LDS_REGION(SpreadSymbols                            , kzstdgpu_MaxCount_FseElems)

#ifndef IS_MULTI_WAVE
#define IS_MULTI_WAVE 0
#define IS_MULTI_WAVE_UNDEF 1
#endif

#include "zstdgpu_lds_decl_size.h"
ZSTDGPU_INIT_FSE_TABLE_LDS_DEFAULT(0, InitFseTable_Default)
#if IS_MULTI_WAVE
ZSTDGPU_INIT_FSE_TABLE_LDS_MULTI_WAVE()
#endif
;

ZSTDGPU_INIT_FSE_TABLE_LDS_EXPERIMENTAL(0, InitFseTable_Experimental)
#if IS_MULTI_WAVE
ZSTDGPU_INIT_FSE_TABLE_LDS_MULTI_WAVE()
#endif
;

#include "zstdgpu_lds_decl_undef.h"

static void zstdgpu_ShaderEntry_InitFseTable(ZSTDGPU_PARAM_INOUT(zstdgpu_InitFseTable_SRT) srt, uint32_t groupId, uint32_t i)
{

#ifndef ZSTD_BITCNT_NSTATE_METHOD_REFERENCE
#define ZSTD_BITCNT_NSTATE_METHOD_REFERENCE 0
#define ZSTD_BITCNT_NSTATE_METHOD_REFERENCE_UNDEF 1
#endif

#ifndef ZSTD_BITCNT_NSTATE_METHOD_DEFAULT
#define ZSTD_BITCNT_NSTATE_METHOD_DEFAULT 1
#define ZSTD_BITCNT_NSTATE_METHOD_DEFAULT_UNDEF 1
#endif

#ifndef ZSTD_BITCNT_NSTATE_METHOD_EXPERIMENTAL
#define ZSTD_BITCNT_NSTATE_METHOD_EXPERIMENTAL 2  // doesn't work on XBOX for now
#define ZSTD_BITCNT_NSTATE_METHOD_EXPERIMENTAL_UNDEF 1
#endif

#ifndef ZSTD_BITCNT_NSTATE_METHOD
#define ZSTD_BITCNT_NSTATE_METHOD ZSTD_BITCNT_NSTATE_METHOD_DEFAULT
#define ZSTD_BITCNT_NSTATE_METHOD_UNDEF 1
#endif

    const uint32_t laneCnt = zstdgpu_MinU32(kzstdgpu_TgSizeX_InitFseTable, WaveGetLaneCount());
    // NOTE(pamartis): the above is important because `kzstdgpu_TgSizeX_DecompressLiterals` is fixed,
    // so WaveGetLaneCount() could be > `kzstdgpu_TgSizeX_DecompressLiterals`
    #ifdef __hlsl_dx_compiler
    const uint32_t waveCnt = kzstdgpu_TgSizeX_InitFseTable / laneCnt;
    #else
    const uint32_t waveCnt = 1;
    #endif

    // NOTE(pamartis): Use `WaveReadLaneFirst` to make sure `waveIdx` is wave-uniform
    const uint32_t waveIdx = WaveReadLaneFirst(i / laneCnt);
    //const uint32_t laneIdx = i % laneCnt;

    #include "zstdgpu_lds_decl_base.h"
    #if (ZSTD_BITCNT_NSTATE_METHOD == ZSTD_BITCNT_NSTATE_METHOD_DEFAULT) || (ZSTD_BITCNT_NSTATE_METHOD == ZSTD_BITCNT_NSTATE_METHOD_REFERENCE)
        ZSTDGPU_INIT_FSE_TABLE_LDS_DEFAULT(0, InitFseTable_Default)
    #elif ZSTD_BITCNT_NSTATE_METHOD == ZSTD_BITCNT_NSTATE_METHOD_EXPERIMENTAL
        ZSTDGPU_INIT_FSE_TABLE_LDS_EXPERIMENTAL(0, InitFseTable_Experimental)
    #endif
    #if IS_MULTI_WAVE
        ZSTDGPU_INIT_FSE_TABLE_LDS_MULTI_WAVE()
    #endif
    #include "zstdgpu_lds_decl_undef.h"

    const uint32_t tableIndex    = srt.tableStartIndex + groupId;
    const uint32_t frqDataOffset = zstdgpu_FseProbOffset(kzstdgpu_FseRleTableCount + tableIndex, srt.inCounters[0].Blocks_CMP);
    const uint32_t tblDataOffset = srt.tableDataStart + groupId * srt.tableDataCount;

    const zstdgpu_FseInfo fseInfo = srt.inFseInfos[kzstdgpu_FseRleTableCount + tableIndex];

    const uint32_t accuracyLog2 = (fseInfo.fseProbCountAndAccuracyLog2 >> 8u);

    // clamp the number of symbols/per symbol frequencies (by the spec)
    const uint32_t frqDataCount  = zstdgpu_MinU32(fseInfo.fseProbCountAndAccuracyLog2 & 0xff, kzstdgpu_MaxCount_FseProbs);

    const uint32_t tblDataCount  = 1u << accuracyLog2;

    // make sure `tblDataCount` is never `> kzstdgpu_MaxCount_FseElems`
    //      9 - for Literal Length and Match Length FSEs
    //      8 - for Offsets FSE
    //      6 - for Huffman Weight FSE
    const uint32_t tblAllDataCount = zstdgpu_MinU32(tblDataCount, kzstdgpu_MaxCount_FseElems);

    // NB: compute the number of symbols/per symbol freqeuncies aligned up to threadgroup size.
    //      It's necessary to make sure sure `GroupMemoryBarrierWithGroupSync` are respected by the compiler
    //      and `groupshared` variable that are uniform across threadgroups -- remain uniform
    //      Otherwise, reading such variable (`PerGroupDwordN` for example) produces different results
    //      for different groups
    const uint32_t frqDataCountAligned = zstdgpu_AlignUp(frqDataCount, kzstdgpu_TgSizeX_InitFseTable);

    const uint32_t tblAllDataCountAligned = zstdgpu_AlignUp(tblAllDataCount, kzstdgpu_TgSizeX_InitFseTable);

    // initialize the index in the `table` array where symbols with negative frequencies are stored
    uint32_t negativeFrqSymStart = tblAllDataCount;
    uint32_t positiveFrqSymCount = 0;
    uint32_t positiveFrqSumTotal = 0;
    uint32_t positiveFrqSymIndexCount = 0;

#if IS_MULTI_WAVE
    if (i == 0)
    {
        zstdgpu_LdsStoreU32(GS_PerGroupDword0, negativeFrqSymStart);
        zstdgpu_LdsStoreU32(GS_PerGroupDword1, positiveFrqSymCount);
        zstdgpu_LdsStoreU32(GS_PerGroupDword2, positiveFrqSumTotal);
    }
#endif

    // distribute all symbols/per symbol frequencies to threads as evenly as possible
    //      iterations count per loop: `(frqDataCount + kzstdgpu_TgSizeX_InitFseTable - 1) / kzstdgpu_TgSizeX_InitFseTable`
    //      `frqDataCount % kzstdgpu_TgSizeX_InitFseTable` threads process `(frqDataCount + kzstdgpu_TgSizeX_InitFseTable - 1) / kzstdgpu_TgSizeX_InitFseTable` symbols/per symbol frequencies
    //      `kzstdgpu_TgSizeX_InitFseTable - frqDataCount % kzstdgpu_TgSizeX_InitFseTable` threads process `frqDataCount / kzstdgpu_TgSizeX_InitFseTable` symbols/per symbol frequencies
    ZSTDGPU_FOR_WORK_ITEMS(symbol, frqDataCountAligned, i, kzstdgpu_TgSizeX_InitFseTable)
    {
        int frq = 0;
        if (symbol < frqDataCount)
        {
            frq = srt.inFseProbs[frqDataOffset + symbol];
        }

        const bool isNegativeFrq = frq == -1;
        const bool isPositiveFrq = frq > 0;

        // NOTE: we can cast to `uint32_t` type here because we check for `frq > 0`
        const uint32_t positiveFrq = isPositiveFrq ? uint32_t(frq) : 0;

        // compute "per wave" aggegates of desired quantities:
        //      - the number of `=-1` frequencies
        //      - the number of `> 0` frequencies
        //      - the sum of `> 0` frequencies
        const uint32_t WaveWide_NegativeFrqCnt = WaveActiveCountBits(isNegativeFrq);
        const uint32_t WaveWide_PositiveFrqCnt = WaveActiveCountBits(isPositiveFrq);
        const uint32_t WaveWide_PositiveFrqSum = WaveActiveSum(positiveFrq);

#if IS_MULTI_WAVE
        // NOTE: wait for `PerGroupDwordN` to be updated by either
        //      a. write from initialisation step before the loop
        //      b. write from the previous iteration
        GroupMemoryBarrierWithGroupSync();

        // store "per wave" aggregates of desired quantities to LDS
        if (WaveIsFirstLane())
        {
            zstdgpu_LdsStoreU32(GS_PerWaveDword0 + waveIdx, WaveWide_NegativeFrqCnt);
            zstdgpu_LdsStoreU32(GS_PerWaveDword1 + waveIdx, WaveWide_PositiveFrqCnt);
            zstdgpu_LdsStoreU32(GS_PerWaveDword2 + waveIdx, WaveWide_PositiveFrqSum);
        }

        // load "per group" aggregates from previous iteration of desired quantities from LDS
        uint32_t This_Wave_NegativeFrqSymStart = zstdgpu_LdsLoadU32(GS_PerGroupDword0);
        uint32_t This_Wave_PositiveFrqSymCount = zstdgpu_LdsLoadU32(GS_PerGroupDword1);
        uint32_t This_Wave_PositiveFrqSumStart = zstdgpu_LdsLoadU32(GS_PerGroupDword2);

        // wait for all waves to write "per-wave" data to LDS and read "per-group" data
        GroupMemoryBarrierWithGroupSync();

        // use "per group" aggregates from previous iteration and "per wave" aggregates from current iteration
        // to get "per wave" exclusive prefix
        // NOTE: every wave does a bit of repeating work to compute accumulate per-wave aggregates from prior waves
        for (uint32_t wave = 0; wave < waveIdx; ++wave)
        {
            This_Wave_NegativeFrqSymStart -= zstdgpu_LdsLoadU32(GS_PerWaveDword0 + wave);
            This_Wave_PositiveFrqSymCount += zstdgpu_LdsLoadU32(GS_PerWaveDword1 + wave);
            This_Wave_PositiveFrqSumStart += zstdgpu_LdsLoadU32(GS_PerWaveDword2 + wave);
        }

        const uint32_t Candidate_BlockWide_NegativeFrqSymStart = This_Wave_NegativeFrqSymStart - WaveWide_NegativeFrqCnt;
        const uint32_t Candidate_BlockWide_PositiveFrqSymCount = This_Wave_PositiveFrqSymCount + WaveWide_PositiveFrqCnt;
        const uint32_t Candidate_BlockWide_PositiveFrqSumStart = This_Wave_PositiveFrqSumStart + WaveWide_PositiveFrqSum;

        #if 0
        // NB: the Last Thread updates "per group" aggregates for the next iteration
        if (i == kzstdgpu_TgSizeX_InitFseTable - 1 || symbol == frqDataCount - 1)
        {
            PerGroupDword0 = Candidate_BlockWide_NegativeFrqSymStart;
            PerGroupDword1 = Candidate_BlockWide_PositiveFrqSymCount;
            PerGroupDword2 = Candidate_BlockWide_PositiveFrqSumStart;
        }
        #else
        // NB: the First Lane of each surviving lane updates "per group" aggregates for the next iteration
        //
        // We introduced this implementation to avoid computing proper index of the last active thread
        // after some of threads get disabled in `for` loop exit condition `symbol < frqDataCount`
        //
        // TODO: think whether HLSL can be improved. Surely it's would be simpler if we something like `WaveGetLastLaneIndex`
        //       but we would need to know the index of the last wave
        if (WaveIsFirstLane())
        {
            zstdgpu_LdsAtomicMinU32(GS_PerGroupDword0, Candidate_BlockWide_NegativeFrqSymStart);
            zstdgpu_LdsAtomicMaxU32(GS_PerGroupDword1, Candidate_BlockWide_PositiveFrqSymCount);
            zstdgpu_LdsAtomicMaxU32(GS_PerGroupDword2, Candidate_BlockWide_PositiveFrqSumStart);
        }
        #endif
#else
        // load "per group == per wave" aggregates from previous iteration of desired quantities from the first acitive lane
        // because reading it without
        uint32_t This_Wave_NegativeFrqSymStart = negativeFrqSymStart;
        uint32_t This_Wave_PositiveFrqSymCount = positiveFrqSymCount;
        uint32_t This_Wave_PositiveFrqSumStart = positiveFrqSumTotal;

        negativeFrqSymStart -= WaveWide_NegativeFrqCnt;
        positiveFrqSymCount += WaveWide_PositiveFrqCnt;
        positiveFrqSumTotal += WaveWide_PositiveFrqSum;
#endif

        // get "per-element" exclusive prefix by using by using "per-wave" exclusive prefix
        if (isNegativeFrq) // we don't check for `symbol < frqDataCount` because alignment tail contains` frq == 0`
        {
            const uint32_t negativeFrqSymIndex = This_Wave_NegativeFrqSymStart - WavePrefixCountBits(true) - 1;

            // NB: while there're might be few symbols per loop iteration,
            // we store them directly to the buffer instead of storing them to LDS temporally which would be the right
            // thing to do to help coalesce memory writes at a later point when LDS would be written to the buffer.
            //
            // This is to avoid temporary LDS memory use (up to 512 bytes or, rather, 512 dwords because HLSL doesn't have 8-bit types and we don't want to use atomics)
            // So on Scarlett it increases the occupancy which helps the performance
            // Write each spread symbol to the single medium its reader consumes, chosen at compile time so
            // exactly one store is emitted: DEFAULT multi-wave hands it to the transpose through LDS
            // (GS_SpreadSymbols); every other configuration -- single-wave, or the REFERENCE / EXPERIMENTAL
            // methods -- reads it back from the inoutFseElems UAV.
#if IS_MULTI_WAVE && (ZSTD_BITCNT_NSTATE_METHOD == ZSTD_BITCNT_NSTATE_METHOD_DEFAULT)
            zstdgpu_LdsStoreU32(GS_SpreadSymbols + negativeFrqSymIndex, symbol);
#else
            srt.inoutFseElems[tblDataOffset + negativeFrqSymIndex] = zstdgpu_PackFseElem(symbol, 0, 0);
#endif
        }

        if (isPositiveFrq) // we don't check for `symbol < frqDataCount` because alignment tail contains` frq == 0`
        {
            const uint32_t positiveFrqSymIndex = This_Wave_PositiveFrqSymCount + WavePrefixCountBits(true);
            const uint32_t positiveFrqPrefix = This_Wave_PositiveFrqSumStart + WavePrefixSum(positiveFrq);

            zstdgpu_LdsStoreU32(GS_CompactedPositiveFrqPrefixSumAndSymbols + positiveFrqSymIndex, (symbol << 24) | positiveFrqPrefix);
        }
    }

#if IS_MULTI_WAVE
    // wait for all waves to write "per-wave" data to LDS and read "per-group" data
    GroupMemoryBarrierWithGroupSync();

    negativeFrqSymStart = zstdgpu_LdsLoadU32(GS_PerGroupDword0);
    positiveFrqSymCount = zstdgpu_LdsLoadU32(GS_PerGroupDword1);
    positiveFrqSumTotal = zstdgpu_LdsLoadU32(GS_PerGroupDword2);

    GroupMemoryBarrierWithGroupSync();

    zstdgpu_LdsStoreU32(GS_PerGroupDword1, positiveFrqSymIndexCount);
#endif

    const uint32_t symIndexStep = (tblAllDataCount >> 1) + (tblAllDataCount >> 3) + 3;
    const uint32_t symIndexMask = tblAllDataCount - 1;

    ZSTDGPU_FOR_WORK_ITEMS(workItemId, tblAllDataCountAligned, i, kzstdgpu_TgSizeX_InitFseTable)
    {
        const uint32_t positiveFrqSymIndex = (workItemId * symIndexStep) & symIndexMask;
        const bool isPositiveFrqSymIndex = positiveFrqSymIndex < negativeFrqSymStart;

#if IS_MULTI_WAVE
        // compute per wave aggegates of desired quantities
        uint32_t WaveWide_PositiveFrqSymIndexCnt = WaveActiveCountBits(isPositiveFrqSymIndex);

        // NOTE: wait for `PerGroupDwordN` to be updated by either
        //      a. write from initialisation step before the loop
        //      b. write from the previous iteration
        GroupMemoryBarrierWithGroupSync();

        // store "per wave" aggregates of desired quantities to LDS
        if (WaveIsFirstLane())
        {
            zstdgpu_LdsStoreU32(GS_PerWaveDword1 + waveIdx, WaveWide_PositiveFrqSymIndexCnt);
        }

        // load "per group" aggregates from previous iteration of desired quantities from LDS
        uint32_t This_Wave_PositiveFrqSymIndexStart = zstdgpu_LdsLoadU32(GS_PerGroupDword1);

        // wait for all waves to write "per-wave" data to LDS and read "per-group" data
        GroupMemoryBarrierWithGroupSync();

        // use "per group" aggregates from previous iteration and "per wave" aggregates from current iteration
        // to get "per wave" exclusive prefix
        // NOTE: every wave does a bit of repeating work to compute accumulate per-wave aggregates from prior waves
        for (uint32_t wave = 0; wave < waveIdx; ++wave)
        {
            This_Wave_PositiveFrqSymIndexStart += zstdgpu_LdsLoadU32(GS_PerWaveDword1 + wave);
        }
#else
        // load "per group == per wave" aggregates from previous iteration of desired quantities from Lane 0
        uint32_t This_Wave_PositiveFrqSymIndexStart = positiveFrqSymIndexCount;
#endif
        const uint32_t positiveFrqSymIndexStart = This_Wave_PositiveFrqSymIndexStart + WavePrefixCountBits(isPositiveFrqSymIndex);

        positiveFrqSymIndexCount = This_Wave_PositiveFrqSymIndexStart + WaveActiveCountBits(isPositiveFrqSymIndex && positiveFrqSymIndexStart < positiveFrqSumTotal);

#if IS_MULTI_WAVE
        if (WaveIsFirstLane())
        {
            zstdgpu_LdsAtomicMaxU32(GS_PerGroupDword1, positiveFrqSymIndexCount);
        }
#endif
        if (isPositiveFrqSymIndex && positiveFrqSymIndexStart < positiveFrqSumTotal)
        {
            // NB: we expect high percentage of surviving threads/lanes in this branch, therefore we avoid storing `positiveFrqSymIndex`
            // to LDS temporaly:
            //      LDS[positiveFrqSymIndexStart] = positiveFrqSymIndex;
            // to avoid higher LDS usage
            //
            uint32_t compactedSymIndex = 0;
            uint32_t compactedSymCount = positiveFrqSymCount;
            // NOTE(pamartis): We have found a starting index in the final FSE table -- `positiveFrqSymIndexStart`
            // but we don't know what symbol to assign to it yet, so we do binary search to find the starting position of a symbol
            // that will be assigned to `positiveFrqSymIndexStart` in the final FSE table.
            while (compactedSymCount > 1)
            {
                const uint32_t compactedSymIndexOfs = compactedSymCount >> 1;
                const uint32_t compactedSymIndexNxt = compactedSymIndex + compactedSymIndexOfs;

                const uint32_t compactedSymFrqPrefixSum = zstdgpu_LdsLoadU32(GS_CompactedPositiveFrqPrefixSumAndSymbols + compactedSymIndexNxt) & 0x00ffffff;

                compactedSymIndex = positiveFrqSymIndexStart < compactedSymFrqPrefixSum ? compactedSymIndex : compactedSymIndexNxt;
                compactedSymCount -= compactedSymIndexOfs;
            }
            const uint32_t prefixAndSymbol = zstdgpu_LdsLoadU32(GS_CompactedPositiveFrqPrefixSumAndSymbols + compactedSymIndex);

            const uint32_t symbol = prefixAndSymbol >> 24;
            //const uint32_t prefix = prefixAndSymbol & 0x00ffffff;

            // Single-medium spread write, selected at compile time (see the negative-frequency store above).
#if IS_MULTI_WAVE && (ZSTD_BITCNT_NSTATE_METHOD == ZSTD_BITCNT_NSTATE_METHOD_DEFAULT)
            zstdgpu_LdsStoreU32(GS_SpreadSymbols + positiveFrqSymIndex, symbol);
#else
            srt.inoutFseElems[tblDataOffset + positiveFrqSymIndex] = zstdgpu_PackFseElem(symbol, 0, 0);
#endif
        }
    }

    // Problem: After storing "symbols", we also need to compute, for all sequences with identical "symbols", indices of elements within every sequence.
    //
    // Example:
    //          Given a sequence of symbols:                1 2 3 1 2 2 1 1 4 3 3 1
    //              - after computing indices for "1" :     0 x x 1 x x 2 3 x x x 4
    //              - after computing indices for "2" :     x 0 x x 1 2 x x x x x x
    //
    // Option 1:    For every unique symbol, we can compute a cross-TG prefix sum of counts of symbols per wave, but we need a histogram storage per wave.
    //              NOT IMPLEMENTED.
    //
    // Issue:       We need 256 counters per wave. Because we have to reserve LDS space conservatively for worst-case number of waves
    //              which occurs when WaveSize=4 or 8 lanes, the total number of counters becomes 256 * MaxWaves[kzstdgpu_TgSizeX_InitFseTable / {4,8})]
    //              meaning for TG with 128 threads, we need {8192,4096} counters, for TG with 64 threads we need {4096,2048}
    //
    // Option 2:    REFERENCE. We can simply iterate over all symbols and check what symbol and update counter (per thread)
    //
    // Issue:       It's super slow because only 1 thread does all work in every iteration, and there're too many iterations (tblAllDataCount * (frqDataCount + NUM_THREAD - 1) / kzstdgpu_TgSizeX_InitFseTable)
    //
    // Option 3:    DEFAULT: We transpose binary representation of symbols and store them to LDS as bitmasks. The we compose bitmasks of previous in all ranks to get a global
    //              bitmask storing the locations of symbols in the final FSE table. We count bits in that bitmask to get the prefix sum for each symbol to get its position.
    //
    // Issue:       It's somewhat VALU heavy as of now as farther symbols need to go over a longer chain of bits to get the prefix.
    // Advantage:   Relatively low LDS consumption to store bitmasks and doesn't require a too much group barriers.
    //
    // Option 4:    EXPERIMENTAL. We do per bit radix sort.
    //
    // Issues:      Relatively large LDS consumption. A lot of group barrier.
    //

#if ZSTD_BITCNT_NSTATE_METHOD == ZSTD_BITCNT_NSTATE_METHOD_REFERENCE
    GroupMemoryBarrierWithGroupSync();

    ZSTDGPU_FOR_WORK_ITEMS(symbol, frqDataCountAligned, i, kzstdgpu_TgSizeX_InitFseTable)
    {
        int counter = 0;
        if (symbol < frqDataCount)
        {
            counter = srt.inFseProbs[frqDataOffset + symbol];

            if (counter == -1)
            {
                counter = 1;
            }

            for (uint32_t j = 0; j < tblAllDataCount; ++j)
            {
                if (symbol == zstdgpu_FseElem_Symbol(srt.inoutFseElems[tblDataOffset + j]))
                {
                    uint32_t nstate = counter ++;
                    uint32_t bitcnt = accuracyLog2 - zstdgpu_FindFirstBitHiU32(nstate);

                    nstate <<= bitcnt;
                    nstate  -= tblAllDataCount;

                    srt.inoutFseElems[tblDataOffset + j] = zstdgpu_PackFseElem(symbol, bitcnt, nstate);
                }
            }
        }
    }
#elif ZSTD_BITCNT_NSTATE_METHOD == ZSTD_BITCNT_NSTATE_METHOD_EXPERIMENTAL

    GroupMemoryBarrierWithGroupSync(); // NOTE(pamartis): wait for all wave to finish reading `GS_CompactedPositiveFrqPrefixSumAndSymbols`

    const uint32_t tblAllDataMaskCount = (tblAllDataCount + 31u) >> 5u;
    uint32_t waveOffset = 0;

    #define StoreGroupBitMask(storage, waveId, bitIdx, VGPR)                       \
        uint32_t4 b = WaveActiveBallot((VGPR & (1u << bitIdx)) != 0);                  \
        if (WaveGetLaneCount() <= 16)                                              \
        {                                                                          \
            const uint32_t masksPerUInt = 32 / WaveGetLaneCount();                     \
            const uint32_t uintIdx = (waveId) / masksPerUInt;                          \
            const uint32_t uintOfs = (waveId) % masksPerUInt;                          \
            const uint32_t laneOfs = uintOfs * WaveGetLaneCount();                     \
            InterlockedOr(storage[uintIdx], b.x << laneOfs);                       \
        }                                                                          \
        else if (WaveGetLaneCount() == 32)                                         \
        {                                                                          \
            storage[(waveId)] = b.x;                                               \
        }                                                                          \
        else if (WaveGetLaneCount() == 64)                                         \
        {                                                                          \
            storage[(waveId) * 2 + 0] = b.x;                                       \
            storage[(waveId) * 2 + 1] = b.y;                                       \
        }                                                                          \
        /* for some GPUs with 128-wide waves, store extra masks*/                  \
        else                                                                       \
        {                                                                          \
            storage[(waveId) * 4 + 0] = b.x;                                       \
            storage[(waveId) * 4 + 1] = b.y;                                       \
            storage[(waveId) * 4 + 2] = b.z;                                       \
            storage[(waveId) * 4 + 3] = b.w;                                       \
        }


    #if kzstdgpu_TgSizeX_InitFseTable < kzstdgpu_MaxCount_FseElemsOneDigitBits
        #error This kernel requires at least `kzstdgpu_MaxCount_FseElemsOneDigitBits` threads per threadgroup.
    #endif

    #define COMPUTE_1_0_PREFIX_AND_UPDATE_1_COUNT(storage, activeLaneCntPerWave, laneStart, remainMaskCount)            \
        if (remainMaskCount > 0)                                                                                        \
        {                                                                                                               \
        uint32_t maskCount = min(activeLaneCntPerWave, remainMaskCount);                                                    \
        uint32_t maskStart = laneIdx + laneStart;                                                                           \
        uint32_t oneCount_##idx = 0;                                                                                        \
        if (maskStart < maskCount)                                                                                        \
        {                                                                                                               \
            oneCount_##idx = zstdgpu_CountBitsU32(storage[maskStart]);                                                   \
        }                                                                                                               \
        const uint32_t oneCount_##idx##_Prefix = WavePrefixSum(oneCount_##idx);                                             \
        if (waveIdx == 0)                                                                                               \
        {                                                                                                               \
            storage[kzstdgpu_MaxCount_FseElemsOneDigitBits * 1 + maskStart] = oneCountPerTG + oneCount_##idx##_Prefix;       \
        }\
        oneCountPerTG += WaveReadLaneAt(oneCount_##idx##_Prefix, maskCount - 1) + WaveReadLaneAt(oneCount_##idx, maskCount - 1);  \
        remainMaskCount -= maskCount;   \
        laneStart += maskCount;         \
        }

    #define COMPUTE_SHARED_BIT_PREFIX(storage)                          \
        oneCountPerTG = 0;                                              \
        zeroCountPerTG = 0;                                             \
        if (WaveGetLaneCount() == 4)                                    \
        {                                                               \
            /* iterate 4 times processing 4 `uint32_t` masks at a time*/    \
            uint32_t remainMaskCount = tblAllDataMaskCount;                 \
            uint32_t laneStart = 0;                                         \
            COMPUTE_1_0_PREFIX_AND_UPDATE_1_COUNT(storage, 4, laneStart, remainMaskCount);\
            COMPUTE_1_0_PREFIX_AND_UPDATE_1_COUNT(storage, 4, laneStart, remainMaskCount);\
            COMPUTE_1_0_PREFIX_AND_UPDATE_1_COUNT(storage, 4, laneStart, remainMaskCount);\
            COMPUTE_1_0_PREFIX_AND_UPDATE_1_COUNT(storage, 4, laneStart, remainMaskCount);\
        }                                                               \
        else if (WaveGetLaneCount() == 8)                                    \
        {                                                               \
            uint32_t remainMaskCount = tblAllDataMaskCount;                 \
            uint32_t laneStart = 0;                                         \
            COMPUTE_1_0_PREFIX_AND_UPDATE_1_COUNT(storage, 8, laneStart, remainMaskCount);\
            COMPUTE_1_0_PREFIX_AND_UPDATE_1_COUNT(storage, 8, laneStart, remainMaskCount);\
        }                                                               \
        else if (WaveGetLaneCount() >= 16)                                   \
        {                                                               \
            uint32_t remainMaskCount = tblAllDataMaskCount;                 \
            uint32_t laneStart = 0;                                         \
            COMPUTE_1_0_PREFIX_AND_UPDATE_1_COUNT(storage, kzstdgpu_MaxCount_FseElemsOneDigitBits, laneStart, remainMaskCount);\
        }

    #define SHUFFLE_DATA(dstDataStorage, srcDataStorage, srcSharedBitmask, bitIdx)  \
        ZSTDGPU_FOR_WORK_ITEMS(workItemId, tblAllDataCount, i, kzstdgpu_TgSizeX_InitFseTable)        \
        {                                                                                       \
            const uint32_t symbolAndIndex = srcDataStorage[workItemId];                             \
            const uint32_t bit = (symbolAndIndex >> bitIdx) & 0x1u;                                 \
            const uint32_t uintId = workItemId >> 5u;                                               \
            const uint32_t elemId = workItemId & 31u;                                               \
            const uint32_t uintMask = (1u << elemId) - 1u;                                          \
            const uint32_t oneCount = zstdgpu_CountBitsU32(srcSharedBitmask[kzstdgpu_MaxCount_FseElemsOneDigitBits * 0 + uintId] & uintMask);\
            const uint32_t onePrefix = srcSharedBitmask[kzstdgpu_MaxCount_FseElemsOneDigitBits * 1 + uintId];           \
            const uint32_t oneOffset = onePrefix + oneCount;                                        \
            uint32_t dstIndex = 0;                                                                  \
            if (bit)                                                                                \
            {                                                                                       \
                dstIndex = oneOffset;                                                               \
            }                                                                                       \
            else                                                                                    \
            {                                                                                       \
                dstIndex = oneCountPerTG + workItemId - oneOffset;                                  \
            }                                                                                       \
            dstDataStorage[dstIndex] = symbolAndIndex;                                              \
            /*DEBUG:dstDataStorage[workItemId] = symbolAndIndex | (dstIndex << 20);*/               \
        }

    #define COMPUTE_SHARED_BIT_MASK(dstSharedBitmask, srcDataStorage, bitIdx)                   \
        ZSTDGPU_FOR_WORK_ITEMS(workItemId, tblAllDataCount, i, kzstdgpu_TgSizeX_InitFseTable)  \
        {                                                                                       \
            const uint32_t symbolAndIndex = srcDataStorage[workItemId];                         \
            const uint32_t bit = (symbolAndIndex >> bitIdx) & 0x1u;                             \
            StoreGroupBitMask(dstSharedBitmask, waveIdx + waveOffset, bitIdx, symbolAndIndex);  \
        }

    uint32_t waveOffset = 0;
    ZSTDGPU_FOR_WORK_ITEMS(workItemId, tblAllDataCount, i, kzstdgpu_TgSizeX_InitFseTable)
    {
        const uint32_t symbol = zstdgpu_FseElem_Symbol(srt.inoutFseElems[tblDataOffset + workItemId]);

        const uint32_t symbolAndIndex = symbol | (workItemId << 8);
        GS_CompactedPositiveFrqPrefixSumAndSymbols[workItemId] = symbolAndIndex;
        StoreGroupBitMask(GS_SymbolBitMasks, waveIdx + waveOffset, 0, symbolAndIndex);
        waveOffset += waveCnt;
    }

    GroupMemoryBarrierWithGroupSync();

    uint32_t oneCountPerTG = 0;
    uint32_t zeroCountPerTG = 0;
    COMPUTE_SHARED_BIT_PREFIX(GS_SymbolBitMasks)
    GroupMemoryBarrierWithGroupSync();
    SHUFFLE_DATA(GS_SymbolShuffleScratch, GS_CompactedPositiveFrqPrefixSumAndSymbols, GS_SymbolBitMasks, 0)
    GroupMemoryBarrierWithGroupSync(); // NOTE(pamartis): Finish reading destination positions from GS_SymbolBitMasks and writing GS_SymbolShuffleScratch

    #define SHUFFLE_STAGE(dstDataStorage, srcDataStorage, srcdstSharedBitmasks, bitIdx) \
        COMPUTE_SHARED_BIT_MASK(srcdstSharedBitmasks, srcDataStorage, bitIdx)           \
        GroupMemoryBarrierWithGroupSync();                                              \
        COMPUTE_SHARED_BIT_PREFIX(srcdstSharedBitmasks)                                 \
        GroupMemoryBarrierWithGroupSync();                                              \
        SHUFFLE_DATA(dstDataStorage, srcDataStorage, srcdstSharedBitmasks, bitIdx)      \
        GroupMemoryBarrierWithGroupSync();

    SHUFFLE_STAGE(GS_CompactedPositiveFrqPrefixSumAndSymbols, GS_SymbolShuffleScratch, GS_SymbolBitMasks, 1)
    SHUFFLE_STAGE(GS_SymbolShuffleScratch, GS_CompactedPositiveFrqPrefixSumAndSymbols, GS_SymbolBitMasks, 2)
    SHUFFLE_STAGE(GS_CompactedPositiveFrqPrefixSumAndSymbols, GS_SymbolShuffleScratch, GS_SymbolBitMasks, 3)
    SHUFFLE_STAGE(GS_SymbolShuffleScratch, GS_CompactedPositiveFrqPrefixSumAndSymbols, GS_SymbolBitMasks, 4)
    SHUFFLE_STAGE(GS_CompactedPositiveFrqPrefixSumAndSymbols, GS_SymbolShuffleScratch, GS_SymbolBitMasks, 5)
    SHUFFLE_STAGE(GS_SymbolShuffleScratch, GS_CompactedPositiveFrqPrefixSumAndSymbols, GS_SymbolBitMasks, 6)
    SHUFFLE_STAGE(GS_CompactedPositiveFrqPrefixSumAndSymbols, GS_SymbolShuffleScratch, GS_SymbolBitMasks, 7)

    #undef SHUFFLE_STAGE
    #undef COMPUTE_SHARED_BIT_MASK
    #undef SHUFFLE_DATA
    #undef COMPUTE_SHARED_BIT_PREFIX
    #undef COMPUTE_1_0_PREFIX_AND_UPDATE_1_COUNT
    #undef StoreGroupBitMask

    ZSTDGPU_FOR_WORK_ITEMS(workItemId, tblAllDataCount, i, kzstdgpu_TgSizeX_InitFseTable)
    {
        const uint32_t thisSymbol = GS_CompactedPositiveFrqPrefixSumAndSymbols[workItemId] & 0xffu;

        // NOTE(pamartis): store first workItemId for every symbol
        if (workItemId == 0)
        {
            GS_SymbolShuffleScratch[thisSymbol] = 0;
        }
        else
        {
            const uint32_t prevSymbol = GS_CompactedPositiveFrqPrefixSumAndSymbols[workItemId - 1] & 0xffu;
            if (prevSymbol != thisSymbol)
            {
                GS_SymbolShuffleScratch[thisSymbol] = workItemId;
            }
        }
    }
    GroupMemoryBarrierWithGroupSync();

    ZSTDGPU_FOR_WORK_ITEMS(workItemId, tblAllDataCount, i, kzstdgpu_TgSizeX_InitFseTable)
    {
        const uint32_t symbolAndIndex = GS_CompactedPositiveFrqPrefixSumAndSymbols[workItemId];
        const uint32_t symbol = symbolAndIndex & 0xffu;
        GS_CompactedPositiveFrqPrefixSumAndSymbols[workItemId] = symbolAndIndex | ((workItemId - GS_SymbolShuffleScratch[symbol]) << 20u);
    }
    GroupMemoryBarrierWithGroupSync();

    ZSTDGPU_FOR_WORK_ITEMS(workItemId, tblAllDataCount, i, kzstdgpu_TgSizeX_InitFseTable)
    {
        const uint32_t symbolAndIndex = GS_CompactedPositiveFrqPrefixSumAndSymbols[workItemId];
        ZstdTest[tblDataOffset + workItemId] = symbolAndIndex;
    }

    ZSTDGPU_FOR_WORK_ITEMS(workItemId, tblAllDataCount, i, kzstdgpu_TgSizeX_InitFseTable)
    {
        const uint32_t symbolAndIndex = GS_CompactedPositiveFrqPrefixSumAndSymbols[workItemId];
        const uint32_t oldIndex = (symbolAndIndex >> 8u) & 0x3ffu;
        GS_SymbolShuffleScratch[oldIndex] = symbolAndIndex;
    }
    GroupMemoryBarrierWithGroupSync();

    ZSTDGPU_FOR_WORK_ITEMS(workItemId, tblAllDataCount, i, kzstdgpu_TgSizeX_InitFseTable)
    {
        const uint32_t symbolAndIndex = GS_SymbolShuffleScratch[workItemId];
        const uint32_t symbol = symbolAndIndex & 0xffu;
        const uint32_t prefix = (symbolAndIndex >> 20u) & 0x3ffu;

        int prob = srt.inFseProbs[frqDataOffset + symbol];
        if (prob < 0)
            prob = 1;

        uint32_t nstate = prefix + (uint32_t)prob;
        uint32_t bitcnt = accuracyLog2 - zstdgpu_FindFirstBitHiU32(nstate);

        nstate <<= bitcnt;
        nstate  -= tblAllDataCount;

        srt.inoutFseElems[tblDataOffset + workItemId] = zstdgpu_PackFseElem(symbol, bitcnt, nstate);
    }

#elif ZSTD_BITCNT_NSTATE_METHOD == ZSTD_BITCNT_NSTATE_METHOD_DEFAULT

    // NOTE(pamartis): When the number of lanes in the wave <= 16, we need to initialize GS_SymbolBitMasks to zero
    // because we use InterlockedOr on each 32-bit GS_SymbolBitMasks[i] to store wave masks (see StoreGroupBitMask)...
    if (WaveGetLaneCount() <= 16)
    {
        ZSTDGPU_FOR_WORK_ITEMS(workItemId, kzstdgpu_MaxCount_FseElemsAllDigitBits, i, kzstdgpu_TgSizeX_InitFseTable)
        {
            zstdgpu_LdsStoreU32(GS_SymbolBitMasks + workItemId, 0);
        }
    }
    GroupMemoryBarrierWithGroupSync();

    // NOTE(pamartis): Transpose N=`tblAllDataCount` symbols (store only bits with index 0, then with index 1 and so on.)
    // and store the transposed representation in LDS (as eight `tblAllDataCount`-wide masks)
    uint32_t waveOfs = waveIdx;
    ZSTDGPU_FOR_WORK_ITEMS(workItemId, tblAllDataCount, i, kzstdgpu_TgSizeX_InitFseTable)
    {
#if IS_MULTI_WAVE
        // Multi-wave: read the symbol from the LDS handoff, not a cross-wave UAV read (see
        // ZSTDGPU_INIT_FSE_TABLE_LDS_MULTI_WAVE).
        const uint32_t symbol = zstdgpu_LdsLoadU32(GS_SpreadSymbols + workItemId);
#else
        const uint32_t symbol = zstdgpu_FseElem_Symbol(srt.inoutFseElems[tblDataOffset + workItemId]);
#endif

        zstdgpu_GroupBallotLdsStore(laneCnt, symbol, GS_SymbolBitMasks, kzstdgpu_MaxCount_FseElemsOneDigitBits, waveOfs, 0);
        zstdgpu_GroupBallotLdsStore(laneCnt, symbol, GS_SymbolBitMasks, kzstdgpu_MaxCount_FseElemsOneDigitBits, waveOfs, 1);
        zstdgpu_GroupBallotLdsStore(laneCnt, symbol, GS_SymbolBitMasks, kzstdgpu_MaxCount_FseElemsOneDigitBits, waveOfs, 2);
        zstdgpu_GroupBallotLdsStore(laneCnt, symbol, GS_SymbolBitMasks, kzstdgpu_MaxCount_FseElemsOneDigitBits, waveOfs, 3);
        zstdgpu_GroupBallotLdsStore(laneCnt, symbol, GS_SymbolBitMasks, kzstdgpu_MaxCount_FseElemsOneDigitBits, waveOfs, 4);
        zstdgpu_GroupBallotLdsStore(laneCnt, symbol, GS_SymbolBitMasks, kzstdgpu_MaxCount_FseElemsOneDigitBits, waveOfs, 5);
        zstdgpu_GroupBallotLdsStore(laneCnt, symbol, GS_SymbolBitMasks, kzstdgpu_MaxCount_FseElemsOneDigitBits, waveOfs, 6);
        zstdgpu_GroupBallotLdsStore(laneCnt, symbol, GS_SymbolBitMasks, kzstdgpu_MaxCount_FseElemsOneDigitBits, waveOfs, 7);

        waveOfs += waveCnt;
    }
    GroupMemoryBarrierWithGroupSync();

    ZSTDGPU_FOR_WORK_ITEMS(workItemId, tblAllDataCount, i, kzstdgpu_TgSizeX_InitFseTable)
    {
        const uint32_t uintIdx = workItemId >> 5;
        const uint32_t uintOfs = workItemId & 0x1fu;

#if IS_MULTI_WAVE
        // Multi-wave: read the symbol from the LDS handoff (see the transpose loop above).
        const uint32_t symbol = zstdgpu_LdsLoadU32(GS_SpreadSymbols + workItemId);
#else
        const uint32_t symbol = zstdgpu_FseElem_Symbol(srt.inoutFseElems[tblDataOffset + workItemId]);
#endif

        #define FetchBitsAndAccumulateMask(mask, bits, storage, bitIdx, uintId) \
            bits = zstdgpu_LdsLoadU32(storage + kzstdgpu_MaxCount_FseElemsOneDigitBits * bitIdx + uintId);\
            /*mask &= (symbol & (1u << bitIdx)) != 0 ? bits : ~bits*/           \
            mask &= (((symbol >> bitIdx) & 0x1u) + ~0u) ^ bits;

        uint32_t prefix = 0;
        for (uint32_t uintId = 0; uintId < uintIdx; ++uintId)
        {
            uint32_t mask = ~0u;

            uint32_t bits = 0;
            FetchBitsAndAccumulateMask(mask, bits, GS_SymbolBitMasks, 0, uintId);
            FetchBitsAndAccumulateMask(mask, bits, GS_SymbolBitMasks, 1, uintId);
            FetchBitsAndAccumulateMask(mask, bits, GS_SymbolBitMasks, 2, uintId);
            FetchBitsAndAccumulateMask(mask, bits, GS_SymbolBitMasks, 3, uintId);
            FetchBitsAndAccumulateMask(mask, bits, GS_SymbolBitMasks, 4, uintId);
            FetchBitsAndAccumulateMask(mask, bits, GS_SymbolBitMasks, 5, uintId);
            FetchBitsAndAccumulateMask(mask, bits, GS_SymbolBitMasks, 6, uintId);
            FetchBitsAndAccumulateMask(mask, bits, GS_SymbolBitMasks, 7, uintId);
            prefix += zstdgpu_CountBitsU32(mask);
        }
        uint32_t mask = (1u << uintOfs) - 1u;
        uint32_t bits = 0;
        FetchBitsAndAccumulateMask(mask, bits, GS_SymbolBitMasks, 0, uintIdx);
        FetchBitsAndAccumulateMask(mask, bits, GS_SymbolBitMasks, 1, uintIdx);
        FetchBitsAndAccumulateMask(mask, bits, GS_SymbolBitMasks, 2, uintIdx);
        FetchBitsAndAccumulateMask(mask, bits, GS_SymbolBitMasks, 3, uintIdx);
        FetchBitsAndAccumulateMask(mask, bits, GS_SymbolBitMasks, 4, uintIdx);
        FetchBitsAndAccumulateMask(mask, bits, GS_SymbolBitMasks, 5, uintIdx);
        FetchBitsAndAccumulateMask(mask, bits, GS_SymbolBitMasks, 6, uintIdx);
        FetchBitsAndAccumulateMask(mask, bits, GS_SymbolBitMasks, 7, uintIdx);
        #undef FetchBitsAndAccumulateMask
        prefix += zstdgpu_CountBitsU32(mask);

        int prob = srt.inFseProbs[frqDataOffset + symbol];
        if (prob < 0)
            prob = 1;

        uint32_t nstate = prefix + (uint32_t)prob;
        uint32_t bitcnt = accuracyLog2 - zstdgpu_FindFirstBitHiU32(nstate);

        nstate <<= bitcnt;
        nstate  -= tblAllDataCount;

        srt.inoutFseElems[tblDataOffset + workItemId] = zstdgpu_PackFseElem(symbol, bitcnt, nstate);
    }

#endif

#ifdef IS_MULTI_WAVE_UNDEF
#undef IS_MULTI_WAVE_UNDEF
#undef IS_MULTI_WAVE
#endif

#ifdef ZSTD_BITCNT_NSTATE_METHOD_UNDEF
#undef ZSTD_BITCNT_NSTATE_METHOD_UNDEF
#undef ZSTD_BITCNT_NSTATE_METHOD
#endif

#ifdef ZSTD_BITCNT_NSTATE_METHOD_REFERENCE_UNDEF
#undef ZSTD_BITCNT_NSTATE_METHOD_REFERENCE_UNDEF
#undef ZSTD_BITCNT_NSTATE_METHOD_REFERENCE
#endif

#ifdef ZSTD_BITCNT_NSTATE_METHOD_EXPERIMENTAL_UNDEF
#undef ZSTD_BITCNT_NSTATE_METHOD_EXPERIMENTAL
#undef ZSTD_BITCNT_NSTATE_METHOD_EXPERIMENTAL
#endif

#ifdef ZSTD_BITCNT_NSTATE_METHOD_DEFAULT_UNDEF
#undef ZSTD_BITCNT_NSTATE_METHOD_DEFAULT_UNDEF
#undef ZSTD_BITCNT_NSTATE_METHOD_DEFAULT
#endif
}

static void zstdgpu_ShaderEntry_DecompressHuffmanWeights(ZSTDGPU_PARAM_INOUT(zstdgpu_DecompressHuffmanWeights_SRT) srt, uint32_t threadId)
{
    const uint32_t cmpBlockCnt = srt.inCounters[0].Blocks_CMP;
    // NOTE(pamartis): We check the number of FSE tables for Huffman Weights, which gives us the number of FSE-compressed Huffman Weight streams
    if (threadId >= srt.inCounters[0].FseHufW)
        return;

    zstdgpu_Backward_BitBuffer_V0 buffer;
    zstdgpu_Backward_BitBuffer_V0_InitWithSegment(buffer, srt.inCompressedData, srt.inHufRefs[threadId]);

    const uint32_t initialBitcnt = srt.inFseInfos[zstdgpu_ComputeFseIndexHufW(threadId, cmpBlockCnt)].fseProbCountAndAccuracyLog2 >> 8;

    uint32_t state0 = zstdgpu_Backward_BitBuffer_V0_Get(buffer, initialBitcnt);
    uint32_t state1 = zstdgpu_Backward_BitBuffer_V0_Get(buffer, initialBitcnt);

    uint32_t fseTableOffset = zstdgpu_ComputeFseDataStartHufW(threadId, cmpBlockCnt);
    const uint32_t hufTableByteOffset = threadId * kzstdgpu_HuffmanWeightBytesPerTable;

    // Weights are stored two per byte (see `kzstdgpu_HuffmanWeightBytesPerTable`): an even weight waits in
    // `hufWeightPending` for its odd partner. A corrupt stream that decodes more weights than a table holds
    // stops being stored rather than spilling into the next table.
    uint32_t hufWeightIndex = 0;
    uint32_t hufWeightPending = 0;
    #define ZSTDGPU_STORE_HUF_WEIGHT(weight)                                                                            \
    {                                                                                                                   \
        const uint32_t w_ = (weight) & 0xfu;                                                                            \
        if (0u == (hufWeightIndex & 1u))                                                                                \
            hufWeightPending = w_;                                                                                      \
        else if (hufWeightIndex < kzstdgpu_MaxCount_HuffmanWeights)                                                     \
            zstdgpu_TypedStoreU8(srt.inoutDecompressedHuffmanWeights, hufTableByteOffset + (hufWeightIndex >> 1u), hufWeightPending | (w_ << 4u)); \
        hufWeightIndex++;                                                                                               \
    }
    // TODO IMPROVEMENT TEST 2: don't store decompresed Huffman weights immediately, one byte at a time per VMEM instruction,
    //                          but consider accumulating bytes into a single 32-bit value and store that,
    //                          furthermore, consider storing 32-bit values into LDS first(threadgroup needs TG_Size * 256 bytes of LDS)
    //                          to benefit from memory-coalescing on stores (read Huffman weights in 256-byte chunk from LDS and store to memory)
    //                          which seems acceptable given that TG_Size aims to be as minimal as possible,
    //                              TG_Size = (16-32 threads, 1 wave, potentially some lanes inactive on HW with large wave sizes)
    //                          to not introduce extra extra execution latency due to highly divergent work (decompressing FSE-compressed Huffman weights)
    //                          being executed, so a single lane can keep the entire group alive for a very long period of time
    //                          Q: do we want LDS consumption? if our workload on Async in low-pri mode, the user might prefer to not use LDS at all
    while (1)
    {
        uint32_t offsetState0 = fseTableOffset + state0;
        uint32_t offsetState1 = fseTableOffset + state1;

        const uint32_t fseElem0 = srt.inFseElems[offsetState0];
        // peek
        ZSTDGPU_STORE_HUF_WEIGHT(zstdgpu_FseElem_Symbol(fseElem0));

        // update
        uint32_t bits0 = zstdgpu_FseElem_Bitcnt(fseElem0);
        uint32_t nextstate0 = zstdgpu_FseElem_NState(fseElem0);
        if (zstdgpu_Backward_BitBuffer_V0_CanRefill(buffer, bits0))
        {
            state0 = nextstate0 + zstdgpu_Backward_BitBuffer_V0_Get(buffer, bits0);
        }
        else
        {
            ZSTDGPU_STORE_HUF_WEIGHT(zstdgpu_FseElem_Symbol(srt.inFseElems[offsetState1]));
            break;
        }

        offsetState0 = fseTableOffset + state0;

        const uint32_t fseElem1 = srt.inFseElems[offsetState1];
        // peek
        ZSTDGPU_STORE_HUF_WEIGHT(zstdgpu_FseElem_Symbol(fseElem1));

        // update
        uint32_t bits1 = zstdgpu_FseElem_Bitcnt(fseElem1);
        uint32_t nextstate1 = zstdgpu_FseElem_NState(fseElem1);
        if (zstdgpu_Backward_BitBuffer_V0_CanRefill(buffer, bits1))
        {
            state1 = nextstate1 + zstdgpu_Backward_BitBuffer_V0_Get(buffer, bits1);
        }
        else
        {
            ZSTDGPU_STORE_HUF_WEIGHT(zstdgpu_FseElem_Symbol(srt.inFseElems[offsetState0]));
            break;
        }
#if 0
        offsetState1 = fseTableOffset + state1;

        const uint32_t fseElem0 = srt.inFseElems[offsetState0];
        // peek
        ZSTDGPU_STORE_HUF_WEIGHT(zstdgpu_FseElem_Symbol(fseElem0));

        // update
        bits0 = zstdgpu_FseElem_Bitcnt(fseElem0);
        nextstate0 = zstdgpu_FseElem_NState(fseElem0);
        if (zstdgpu_Backward_BitBuffer_V0_CanRefill(buffer, bits0))
        {
            state0 = nextstate0 + zstdgpu_Backward_BitBuffer_V0Get(buffer, bits0);
        }
        else
        {
            ZSTDGPU_STORE_HUF_WEIGHT(zstdgpu_FseElem_Symbol(srt.inFseElems[offsetState1]));
            break;
        }

        offsetState0 = fseTableOffset + state0;

        const uint32_t fseElem1 = srt.inFseElems[offsetState1];
        // peek
        ZSTDGPU_STORE_HUF_WEIGHT(zstdgpu_FseElem_Symbol(fseElem1));

        // update
        bits1 = zstdgpu_FseElem_Bitcnt(fseElem1);
        nextstate1 = zstdgpu_FseElem_NState(fseElem1);
        if (zstdgpu_Backward_BitBuffer_V0_CanRefill(buffer, bits1))
        {
            state1 = nextstate1 + zstdgpu_Backward_BitBuffer_V0Get(buffer, bits1);
        }
        else
        {
            ZSTDGPU_STORE_HUF_WEIGHT(zstdgpu_FseElem_Symbol(srt.inFseElems[offsetState0]));
            break;
        }
#endif
    }
    #undef ZSTDGPU_STORE_HUF_WEIGHT
    if ((hufWeightIndex & 1u) && hufWeightIndex < kzstdgpu_MaxCount_HuffmanWeights)
        zstdgpu_TypedStoreU8(srt.inoutDecompressedHuffmanWeights, hufTableByteOffset + (hufWeightIndex >> 1u), hufWeightPending);
    zstdgpu_TypedStoreU8(srt.inoutDecompressedHuffmanWeightCount, threadId, hufWeightIndex);
}

static void zstdgpu_ShaderEntry_DecodeHuffmanWeights(ZSTDGPU_PARAM_INOUT(zstdgpu_DecodeHuffmanWeights_SRT) srt, uint32_t threadId)
{
    const uint32_t huffmanWeightsTableCount = srt.inCounters[0].HUF_WgtStreams;
    if (threadId >= huffmanWeightsTableCount)
        return;

    // Uncompressed Huffman weight tables are stored at the end of inHufRefs[0..srt.inCounters[0].Blocks_CMP) buffer
    const uint32_t hufTableIndex = srt.inCounters[0].Blocks_CMP - 1 - threadId;

    zstdgpu_Forward_BitBuffer bitBuffer;
    zstdgpu_Forward_BitBuffer_InitWithSegment(bitBuffer, srt.inCompressedData, srt.inHufRefs[hufTableIndex], srt.compressedBufferSizeInBytes);

    const uint32_t hufTableByteOffset = hufTableIndex * kzstdgpu_HuffmanWeightBytesPerTable;
    const uint32_t hufTableWeightCount = srt.inoutDecompressedHuffmanWeightCount[hufTableIndex];

    // The stream carries weight 2j in the high nibble and 2j+1 in the low one; storage is the other way
    // round (see `kzstdgpu_HuffmanWeightBytesPerTable`), so each byte is nibble-swapped.
    for (uint32_t j = 0; j < (hufTableWeightCount >> 1u); ++j)
    {
        const uint32_t elem10 = zstdgpu_Forward_BitBuffer_Get(bitBuffer, 8);
        zstdgpu_TypedStoreU8(srt.inoutDecompressedHuffmanWeights, hufTableByteOffset + j, (elem10 >> 4u) | ((elem10 & 0xfu) << 4u));
    }
    if (hufTableWeightCount & 1u)
    {
        const uint32_t huffmanWeight = zstdgpu_Forward_BitBuffer_Get(bitBuffer, 8) >> 4u;
        zstdgpu_TypedStoreU8(srt.inoutDecompressedHuffmanWeights, hufTableByteOffset + (hufTableWeightCount >> 1u), huffmanWeight);
    }
}

// LDS partitioning macro lists for Huffman Table pre-initialisation (sub-regions within PreInit).
#define ZSTDGPU_PRE_INIT_HUFFMAN_TABLE_LDS(base, size)                                  \
    ZSTDGPU_LDS_SIZE(size)                                                              \
    ZSTDGPU_LDS_BASE(base)                                                              \
    ZSTDGPU_LDS_REGION(Bits            , kzstdgpu_MaxCount_HuffmanWeights)              \
    ZSTDGPU_LDS_REGION(BitsMask        , kzstdgpu_MaxCount_HuffmanWeightsAllDigitBits)  \
    ZSTDGPU_LDS_REGION(RankCount       , kzstdgpu_MaxCount_HuffmanWeightRanks)          \
    ZSTDGPU_LDS_REGION(RankCountPrefix , kzstdgpu_MaxCount_HuffmanWeightRanks)          \
    ZSTDGPU_LDS_REGION(WeightSum       , 1)                                             \
    ZSTDGPU_LDS_REGION(BitsMax         , 1)


#include "zstdgpu_lds_decl_size.h"
ZSTDGPU_PRE_INIT_HUFFMAN_TABLE_LDS(0, PreInitHuffmanTable);
#include "zstdgpu_lds_decl_undef.h"

static void zstdgpu_PreInitHuffmanTableToLds(ZSTDGPU_RO_TYPED_BUFFER(uint32_t, uint8_t) HuffmanWeights,
                                             ZSTDGPU_RO_TYPED_BUFFER(uint32_t, uint8_t) HuffmanWeightCount,
                                             uint32_t tableId,
                                             uint32_t threadId,
                                             uint32_t threadCnt,
                                             ZSTDGPU_PARAM_INOUT(uint32_t) outBitsMax,
                                             ZSTDGPU_PARAM_INOUT(uint32_t) outCodeTableSize,
                                             /**
                                              * NOTE(pamartis): Since HLSL doesn't allow us to declare 'groupshared' memory region within function
                                              * or pass such region as a parameter, we resort to passing an integer 'GS_Region' (and later) variable(s) controlling the start
                                              * of region of LDS memory allocated externally.
                                              *
                                              * HLSL also doesn't give us any means of enforcing 'GS_Region' to be a compile-time constant.
                                              */
                                             ZSTDGPU_PARAM_LDS_INOUT(uint32_t) GS_Region,
                                             ZSTDGPU_PARAM_LDS_INOUT(uint32_t) GS_RankIndex,
                                             ZSTDGPU_PARAM_LDS_INOUT(uint32_t) GS_CodeAndSymbol)
{
    const uint32_t weightCntMinusOne = HuffmanWeightCount[tableId];

    #include "zstdgpu_lds_decl_base.h"
    ZSTDGPU_PRE_INIT_HUFFMAN_TABLE_LDS(GS_Region, PreInitHuffmanTable)
    #include "zstdgpu_lds_decl_undef.h"

    ZSTDGPU_FOR_WORK_ITEMS(i, 1, threadId, threadCnt)
    {
        zstdgpu_LdsStoreU32(GS_WeightSum, 0);
        zstdgpu_LdsStoreU32(GS_BitsMax, 0);
    }

    ZSTDGPU_FOR_WORK_ITEMS(i, kzstdgpu_MaxCount_HuffmanWeightRanks, threadId, threadCnt)
    {
        zstdgpu_LdsStoreU32(GS_RankCount + i, 0);
        zstdgpu_LdsStoreU32(GS_RankIndex + i, 0);
        zstdgpu_LdsStoreU32(GS_RankCountPrefix + i, 0);
    }

    #ifdef __hlsl_dx_compiler
    // NOTE(pamartis): When the number of lanes in the wave <= 16, we need to initialize GS_BitsMask to zero
    // because we use InterlockedOr on each 32-bit GS_BitsMask[i] to store wave masks (see StoreGroupBitMask)...
    if (WaveGetLaneCount() <= 16)
        #else
        // always in non-HLSL case
        #endif
    {
        ZSTDGPU_FOR_WORK_ITEMS(i, kzstdgpu_MaxCount_HuffmanWeightsAllDigitBits, threadId, threadCnt)
        {
            zstdgpu_LdsStoreU32(GS_BitsMask + i, 0);
        }
    }
    GroupMemoryBarrierWithGroupSync();

    ZSTDGPU_FOR_WORK_ITEMS(i, weightCntMinusOne, threadId, threadCnt)
    {
        const uint32_t weight = ((HuffmanWeights[tableId * kzstdgpu_HuffmanWeightBytesPerTable + (i >> 1u)] >> ((i & 1u) * 4u)) & 0xfu);

        // weights are in range [0;16], so the maximim accumulated value is 0x8000
        const uint32_t weightSumPerWave = WaveActiveSum(weight > 0u ? (1u << (weight - 1u)) : 0u);

        if (WaveIsFirstLane())
        {
            zstdgpu_LdsAtomicAddU32(GS_WeightSum, weightSumPerWave);
        }
    }
    GroupMemoryBarrierWithGroupSync();

    // because the maximal accumulated value is 0x8000 and there're only 255 weights possible (because the last weight isn't stored)
    // the maximum value of `GS_WeightSum` is 0x8000 * 255 = 0x7f8000, which means the largest possible highest bit index is 22, and
    // the largest possible `maxBitsUniform` is `23`

    const uint32_t weightSumUniform = zstdgpu_LdsLoadU32(GS_WeightSum);

    const uint32_t maxBitsUniform = zstdgpu_FindFirstBitHiU32(weightSumUniform) + 1u;
    const uint32_t leftoverBitsUniform = (1u << maxBitsUniform) - weightSumUniform;
    const uint32_t lastWeightUniform = zstdgpu_FindFirstBitHiU32(leftoverBitsUniform) + 1u;

    const uint32_t laneCnt = zstdgpu_MinU32(threadCnt, WaveGetLaneCount());
    // NOTE(pamartis): the above is important because `threadCnt` is fixed,
    // so WaveGetLaneCount() could be > `threadCnt`
    #ifdef __hlsl_dx_compiler
    const uint32_t waveCnt = threadCnt / laneCnt;
    #else
    const uint32_t waveCnt = 1;
    #endif

    // NOTE(pamartis): Use `WaveReadLaneFirst` to make sure `waveIdx` is wave-uniform
    const uint32_t waveIdx = WaveReadLaneFirst(threadId / laneCnt);

    uint32_t waveOfs = waveIdx;
    const uint32_t weightCnt = weightCntMinusOne + 1;
    ZSTDGPU_FOR_WORK_ITEMS(weightId, weightCnt, threadId, threadCnt)
    {
        // TODO(pamartis): consider if we can avoid re-loading weights from memory (it's only 256 bytes worst case)
        const uint32_t weight = ((HuffmanWeights[tableId * kzstdgpu_HuffmanWeightBytesPerTable + (weightId >> 1u)] >> ((weightId & 1u) * 4u)) & 0xfu);

        uint32_t bits = 0u;
        if (weightId < weightCntMinusOne)
        {
            bits = weight > 0u ? (maxBitsUniform + 1u - weight) : 0u;
        }
        else
        {
            bits = maxBitsUniform + 1u - lastWeightUniform;
        }

        zstdgpu_LdsStoreU32(GS_Bits + weightId, bits);

        zstdgpu_GroupBallotLdsStore(laneCnt, bits, GS_BitsMask, kzstdgpu_MaxCount_HuffmanWeightsOneDigitBits, waveOfs, 0);
        zstdgpu_GroupBallotLdsStore(laneCnt, bits, GS_BitsMask, kzstdgpu_MaxCount_HuffmanWeightsOneDigitBits, waveOfs, 1);
        zstdgpu_GroupBallotLdsStore(laneCnt, bits, GS_BitsMask, kzstdgpu_MaxCount_HuffmanWeightsOneDigitBits, waveOfs, 2);
        zstdgpu_GroupBallotLdsStore(laneCnt, bits, GS_BitsMask, kzstdgpu_MaxCount_HuffmanWeightsOneDigitBits, waveOfs, 3);
        zstdgpu_GroupBallotLdsStore(laneCnt, bits, GS_BitsMask, kzstdgpu_MaxCount_HuffmanWeightsOneDigitBits, waveOfs, 4);

        const uint32_t bitsMaxPerWave = WaveActiveMax(bits);

        if (WaveIsFirstLane())
        {
            zstdgpu_LdsAtomicMaxU32(GS_BitsMax, bitsMaxPerWave);
        }
        zstdgpu_LdsAtomicAddU32(GS_RankCount + bits, 1);

        waveOfs += waveCnt;
    }
    GroupMemoryBarrierWithGroupSync();

    outBitsMax = zstdgpu_LdsLoadU32(GS_BitsMax);

    // NOTE(pamartis): initialize RankIndex which is used to determine the starting number of bits
    #ifndef __hlsl_dx_compiler
    uint32_t prevRankIndex = 0;
    uint32_t prevRankCountPrefix = 0;
    #endif
    ZSTDGPU_FOR_WORK_ITEMS(workItemId, outBitsMax + 1u, threadId, threadCnt)
    {
        const uint32_t rankCountId = outBitsMax - workItemId;
        const uint32_t rankCount= zstdgpu_LdsLoadU32(GS_RankCount + rankCountId);
        #ifdef __hlsl_dx_compiler
        uint32_t rankIndexInWave = WavePrefixSum(rankCount << workItemId);
        uint32_t rankCountPrefixInWave = WavePrefixSum(rankCount);

        zstdgpu_LdsAtomicAddU32(GS_RankIndex + workItemId, rankIndexInWave);
        zstdgpu_LdsAtomicAddU32(GS_RankCountPrefix + workItemId, rankCountPrefixInWave);

        // NOTE(pamartis): In case if the number of lanes is smaller than `bitsMax + 1`, every wave needs to update local prefix sums of other waves
        if (laneCnt < outBitsMax + 1)
        {
            const uint32_t lastLaneIndex = WaveActiveCountBits(true) - 1;
            const uint32_t rankIndexWaveSum = WaveReadLaneAt(rankIndexInWave + (rankCount << workItemId), lastLaneIndex);
            const uint32_t rankCountPrefixWaveSum = WaveReadLaneAt(rankCountPrefixInWave + rankCount, lastLaneIndex);

            for (uint32_t workItemNxt = workItemId + laneCnt; workItemNxt < outBitsMax + 1; workItemNxt += laneCnt)
            {
                zstdgpu_LdsAtomicAddU32(GS_RankIndex + workItemNxt, rankIndexWaveSum);
                zstdgpu_LdsAtomicAddU32(GS_RankCountPrefix + workItemNxt, rankCountPrefixWaveSum);
            }
        }

        #else
        zstdgpu_LdsStoreU32(GS_RankIndex + workItemId, prevRankIndex);
        prevRankIndex += rankCount << workItemId;

        zstdgpu_LdsStoreU32(GS_RankCountPrefix + workItemId, prevRankCountPrefix);
        prevRankCountPrefix += rankCount;
        #endif
    }

    GroupMemoryBarrierWithGroupSync();

    ZSTDGPU_FOR_WORK_ITEMS(weightId, weightCnt, threadId, threadCnt)
    {
        const uint32_t uintIdx = weightId >> 5;
        const uint32_t uintOfs = weightId & 0x1fu;

        const uint32_t bits = zstdgpu_LdsLoadU32(GS_Bits + weightId);

        #define FetchBitsAndAccumulateMask(mask, bits, storage, bitIdx, uintId)     \
        const uint32_t bit##bitIdx = zstdgpu_LdsLoadU32(storage + (kzstdgpu_MaxCount_HuffmanWeightsOneDigitBits * bitIdx) + uintId);    \
            mask &= (((bits >> bitIdx) & 0x1u) + ~0u) ^ bit##bitIdx;

        uint32_t prefix = 0;
        for (uint32_t uintId = 0; uintId < uintIdx; ++uintId)
        {
            uint32_t mask = ~0u;

            FetchBitsAndAccumulateMask(mask, bits, GS_BitsMask, 0, uintId);
            FetchBitsAndAccumulateMask(mask, bits, GS_BitsMask, 1, uintId);
            FetchBitsAndAccumulateMask(mask, bits, GS_BitsMask, 2, uintId);
            FetchBitsAndAccumulateMask(mask, bits, GS_BitsMask, 3, uintId);
            FetchBitsAndAccumulateMask(mask, bits, GS_BitsMask, 4, uintId);
            prefix += zstdgpu_CountBitsU32(mask);
        }
        uint32_t mask = (1u << uintOfs) - 1u;
        FetchBitsAndAccumulateMask(mask, bits, GS_BitsMask, 0, uintIdx);
        FetchBitsAndAccumulateMask(mask, bits, GS_BitsMask, 1, uintIdx);
        FetchBitsAndAccumulateMask(mask, bits, GS_BitsMask, 2, uintIdx);
        FetchBitsAndAccumulateMask(mask, bits, GS_BitsMask, 3, uintIdx);
        FetchBitsAndAccumulateMask(mask, bits, GS_BitsMask, 4, uintIdx);
        #undef FetchBitsAndAccumulateMask
        prefix += zstdgpu_CountBitsU32(mask);

        const uint32_t bitsInv = outBitsMax - bits;
        const uint32_t code = zstdgpu_LdsLoadU32(GS_RankIndex + bitsInv) + (prefix << bitsInv);
        const uint32_t codePos = zstdgpu_LdsLoadU32(GS_RankCountPrefix + bitsInv) + prefix;

        ZSTDGPU_ASSERT(codePos < kzstdgpu_MaxCount_HuffmanWeights);

        const uint32_t weightIdAndCodePacked = (weightId << 24) | (code & 0x00ffffffu);

        zstdgpu_LdsStoreU32(GS_CodeAndSymbol + codePos, weightIdAndCodePacked);

    }
    outCodeTableSize = zstdgpu_LdsLoadU32(GS_RankCountPrefix + outBitsMax);
}

// Huffman-decompressed literals are written with DWORD-coalesced stores: head and tail
// bytes are handled individually and the dword-aligned interior is written as packed
// 32-bit stores of 4 symbols each. This recovers store bandwidth on GPU-bound
// (occupancy-limited) parts without any extra LDS. The decode order -- and therefore the
// byte value written at every output offset -- is identical to a plain per-byte store, so
// the output is bit-for-bit correct. Requires the LiteralDwords SRT view (a u32 raw alias
// of the DecompressedLiterals buffer).

static inline void zstdgpu_DecompressHuffmanCompressedLiterals(ZSTDGPU_RO_RAW_BUFFER(uint32_t) CompressedData,
                                                               ZSTDGPU_RO_BUFFER(zstdgpu_LitStreamInfo) LitRefs,
                                                               ZSTDGPU_RW_TYPED_BUFFER(uint32_t, uint8_t) DecompressedLiterals,
                                                               ZSTDGPU_RW_BUFFER(uint32_t) DecompressedLiteralsAsDwords,
                                                               ZSTDGPU_PARAM_LDS_IN(uint32_t) GS_HuffmanTable,
                                                               uint32_t groupId,
                                                               uint32_t threadId,
                                                               uint32_t htGroupStart,
                                                               uint32_t htLiteralStart,
                                                               uint32_t htLiteralCount,
                                                               uint32_t streamsPerGroup,
                                                               uint32_t bitsMax,
                                                               uint32_t tgSize);


static void zstdgpu_ConvertThreadgroupIdToDecompressLiteralsInputs(ZSTDGPU_RO_BUFFER(uint32_t) LitGroupEndPerHuffmanTable,
                                                                   ZSTDGPU_RO_BUFFER(uint32_t) HufWIdToHufLitId,
                                                                   ZSTDGPU_RO_BUFFER(uint32_t) HufLitIdToLitStreamId,
                                                                   uint32_t hufLitCount,
                                                                   uint32_t hufLitStreamCountTotal,
                                                                   uint32_t htCount,
                                                                   uint32_t groupId,
                                                                   ZSTDGPU_PARAM_INOUT(uint32_t) htIndex,
                                                                   ZSTDGPU_PARAM_INOUT(uint32_t) htGroupStart,
                                                                   ZSTDGPU_PARAM_INOUT(uint32_t) hufLitStreamStart,
                                                                   ZSTDGPU_PARAM_INOUT(uint32_t) hufLitStreamCount)
{
    htIndex = 0;
    {
        uint32_t rangeBase = 0;

        // NOTE(pamartis): This number is the number of compressedBlocks
        uint32_t rangeSize = htCount;

        // NOTE(pamartis): Binary search for the right Huffman Table Slot (the actual index is different) */
        while (rangeSize > 1)
        {
            const uint32_t rangeTest = rangeSize >> 1;
            const uint32_t rangeNext = rangeBase + rangeTest;

            uint32_t rangeLoad = 0;
            if (rangeNext > 0)
                rangeLoad = rangeNext - 1;

            const uint32_t groupIdStart = LitGroupEndPerHuffmanTable[rangeLoad];

            rangeBase = groupId < groupIdStart ? rangeBase : rangeNext;
            rangeSize -= rangeTest;
        }

        htIndex = rangeBase;
    }

    htGroupStart = 0;
    ZSTDGPU_BRANCH if (htIndex > 0)
    {
        htGroupStart = LitGroupEndPerHuffmanTable[htIndex - 1];
    }

    const uint32_t hufLitId = HufWIdToHufLitId[htIndex];

    uint32_t hufLitStreamEnd = hufLitStreamCountTotal;
    ZSTDGPU_BRANCH if (hufLitId + 1u < hufLitCount)
    {
        hufLitStreamEnd = HufLitIdToLitStreamId[hufLitId + 1u];
    }

    hufLitStreamStart = HufLitIdToLitStreamId[hufLitId];
    hufLitStreamCount = hufLitStreamEnd - hufLitStreamStart;
}

// LDS partitioning macro lists for combined Huffman Table Initialisation + Literal Decompression
#define ZSTDGPU_INIT_HUFFMAN_TABLE_AND_DECOMPRESS_LITERALS_LDS(base, size)          \
    ZSTDGPU_LDS_SIZE(size)                                                          \
    ZSTDGPU_LDS_BASE(base)                                                          \
    ZSTDGPU_LDS_REGION(CodeAndSymbol   , kzstdgpu_MaxCount_HuffmanWeights)          \
    ZSTDGPU_LDS_REGION(PreInit         , kzstdgpu_PreInitHuffmanTable_LdsSize)      \
    ZSTDGPU_LDS_REGION(RankIndex       , kzstdgpu_MaxCount_HuffmanWeightRanks)      \
    ZSTDGPU_LDS_REGION(HuffmanTable    , 1u << (kzstdgpu_MaxCount_HuffmanWeightBits - 1u))

#include "zstdgpu_lds_decl_size.h"
ZSTDGPU_INIT_HUFFMAN_TABLE_AND_DECOMPRESS_LITERALS_LDS(0, InitHuffmanTableAndDecompressLiterals);
#include "zstdgpu_lds_decl_undef.h"

static void zstdgpu_ShaderEntry_InitHuffmanTable_And_DecompressLiterals(ZSTDGPU_PARAM_INOUT(zstdgpu_InitHuffmanTableAndDecompressLiterals_SRT) srt, uint32_t groupId, uint32_t threadId, uint32_t tgSize)
{
    uint32_t htIndex = 0;
    uint32_t htGroupStart = 0;
    uint32_t htLiteralStart = 0;
    uint32_t htLiteralCount= 0;

    zstdgpu_ConvertThreadgroupIdToDecompressLiteralsInputs(
        srt.inLitGroupEndPerHuffmanTable,
        srt.inHufWIdToHufLitId,
        srt.inHufLitIdToLitStreamId,
        srt.inCounters[0].HufLit,
        srt.inCounters[0].HUF_Streams,
        srt.inCounters[0].Blocks_CMP, // The number of Huffman table slots is the same as the number of Compressed blocks
        groupId,
        htIndex,
        htGroupStart,
        htLiteralStart,
        htLiteralCount
    );

    //
    // The start of the Huffman Table initialisation
    //
    #include "zstdgpu_lds_decl_base.h"
    ZSTDGPU_INIT_HUFFMAN_TABLE_AND_DECOMPRESS_LITERALS_LDS(0, InitHuffmanTableAndDecompressLiterals);
    #include "zstdgpu_lds_decl_undef.h"

    uint32_t bitsMax = 0;
    uint32_t codeTableSize = 0;
    zstdgpu_PreInitHuffmanTableToLds(
        srt.inDecompressedHuffmanWeights,
        srt.inDecompressedHuffmanWeightCount,
        htIndex,
        threadId,
        tgSize,
        bitsMax,
        codeTableSize,
        GS_PreInit,
        GS_RankIndex,
        GS_CodeAndSymbol
    );

    GroupMemoryBarrierWithGroupSync();

    const uint32_t stateCnt = zstdgpu_LdsLoadU32(GS_RankIndex + bitsMax);
    const uint32_t statePairCnt = stateCnt >> 1u;

    // Expand Huffman Table
    ZSTDGPU_FOR_WORK_ITEMS(statePairId, statePairCnt, threadId, tgSize)
    {
        const uint32_t stateId0 = statePairId << 1u;
        const uint32_t stateId1 = stateId0 + 1u;

        const uint32_t symbolIndex0 = zstdgpu_BinarySearchLds(GS_CodeAndSymbol, 0, codeTableSize, stateId0, 0x00ffffffu);
        const uint32_t symbolIndex1 = zstdgpu_BinarySearchLds(GS_CodeAndSymbol, 0, codeTableSize, stateId1, 0x00ffffffu);

        const uint32_t bitcntIndex0 = zstdgpu_BinarySearchLds(GS_RankIndex, 0, bitsMax + 1, stateId0, 0xffffffffu);
        const uint32_t bitcntIndex1 = zstdgpu_BinarySearchLds(GS_RankIndex, 0, bitsMax + 1, stateId1, 0xffffffffu);

        const uint32_t symbol0 = zstdgpu_LdsLoadU32(GS_CodeAndSymbol + symbolIndex0) >> 24;
        const uint32_t symbol1 = zstdgpu_LdsLoadU32(GS_CodeAndSymbol + symbolIndex1) >> 24;

        const uint32_t bitcnt0 = bitsMax - bitcntIndex0;
        const uint32_t bitcnt1 = bitsMax - bitcntIndex1;

        const uint32_t symbolAndBitcnt0 = (symbol0 << 8) | bitcnt0;
        const uint32_t symbolAndBitcnt1 = (symbol1 << 8) | bitcnt1;

        zstdgpu_LdsStoreU32(GS_HuffmanTable + statePairId, (symbolAndBitcnt1 << 16) | symbolAndBitcnt0);
    }
    GroupMemoryBarrierWithGroupSync();

    zstdgpu_DecompressHuffmanCompressedLiterals(
        srt.inCompressedData,
        srt.inLitRefs,
        srt.inoutDecompressedLiterals,
        srt.inoutDecompressedLiterals_Dwords,
        GS_HuffmanTable,
        groupId,
        threadId,
        htGroupStart,
        htLiteralStart,
        htLiteralCount,
        srt.streamsPerGroup,
        bitsMax,
        tgSize
    );
}

static inline void zstdgpu_SampleHuffmanSymbolAndBitcnt(ZSTDGPU_PARAM_INOUT(uint32_t) symbol,
                                                        ZSTDGPU_PARAM_INOUT(uint32_t) bitcnt,
                                                        ZSTDGPU_PARAM_IN(uint32_t) state,
                                                        ZSTDGPU_PARAM_LDS_IN(uint32_t) GS_HuffmanTable)
{
    const uint32_t statePairId = state >> 1;
    const uint32_t stateIdInPair = state & 0x1u;
    const uint32_t symbolAndBitcnt = zstdgpu_LdsLoadU32(GS_HuffmanTable + statePairId) >> (stateIdInPair << 4u);
    symbol = (symbolAndBitcnt >> 8) & 0xffu;
    bitcnt = symbolAndBitcnt & 0xffu;
}

void zstdgpu_DecompressHuffmanCompressedLiterals(ZSTDGPU_RO_RAW_BUFFER(uint32_t) CompressedData,
                                                 ZSTDGPU_RO_BUFFER(zstdgpu_LitStreamInfo) LitRefs,
                                                 ZSTDGPU_RW_TYPED_BUFFER(uint32_t, uint8_t) DecompressedLiterals,
                                                 ZSTDGPU_RW_BUFFER(uint32_t) DecompressedLiteralsAsDwords,
                                                 ZSTDGPU_PARAM_LDS_IN(uint32_t) GS_HuffmanTable,
                                                 uint32_t groupId,
                                                 uint32_t threadId,
                                                 uint32_t htGroupStart,
                                                 uint32_t htLiteralStart,
                                                 uint32_t htLiteralCount,
                                                 uint32_t streamsPerGroup,
                                                 uint32_t bitsMax,
                                                 uint32_t tgSize)
{
    #ifndef __hlsl_dx_compiler
    // threadId and tgSize drive ZSTDGPU_FOR_WORK_ITEMS on the GPU; the CPU expansion is
    // single-threaded and ignores them, so silence the unused-parameter warnings there only.
    ZSTDGPU_UNUSED(threadId);
    ZSTDGPU_UNUSED(tgSize);
    #endif
    //
    // The start of decompression of Huffman-compressed literals
    //
    const uint32_t thisGroupLiteralStart = (groupId - htGroupStart) * streamsPerGroup;
    const uint32_t thisGroupLiteralRemain = zstdgpu_MinU32(htLiteralCount - thisGroupLiteralStart, streamsPerGroup);
    ZSTDGPU_FOR_WORK_ITEMS(literalIndex, thisGroupLiteralRemain, threadId, tgSize)
    {
        const uint32_t literalStreamId = htLiteralStart + thisGroupLiteralStart + literalIndex;

        zstdgpu_LitStreamInfo compressedLiteral = LitRefs[literalStreamId];
        const uint32_t byteAlignedEnd  = compressedLiteral.dst.offs + compressedLiteral.dst.size;
        const uint32_t dwordAlignedEnd = zstdgpu_MaxU32(compressedLiteral.dst.offs, byteAlignedEnd & ~3u);
        const uint32_t dwordAlignedBeg = zstdgpu_MinU32((compressedLiteral.dst.offs + 3u) & ~3u, dwordAlignedEnd);

        zstdgpu_HuffmanStream stream;
        zstdgpu_HuffmanStream_InitWithSegment(stream, CompressedData, compressedLiteral.src, bitsMax);

        uint32_t symbol = 0;
        uint32_t bitcnt = 0;
        uint32_t state = 0;

        // Head bytes (up to 3) before the first dword-aligned output address.
        // See @last_peek / lane-fetch-accumulation notes in zstdgpu_HuffmanStream: a fetch loads 64 bits
        // and each decode consumes <= 11, so at most one zstdgpu_HuffmanStream_ConditionalFetch is needed
        // per 4 zstdgpu_HuffmanStream_GetFromFetched.
        uint32_t byteCursor = compressedLiteral.dst.offs;
        ZSTDGPU_LOOP while (byteCursor < dwordAlignedBeg)
        {
            state = zstdgpu_HuffmanStream_GetFromFetched(stream);
            zstdgpu_SampleHuffmanSymbolAndBitcnt(symbol, bitcnt, state, GS_HuffmanTable);
            zstdgpu_TypedStoreU8(DecompressedLiterals, byteCursor ++, symbol);
            zstdgpu_HuffmanStream_Consume(stream, bitcnt);
            zstdgpu_HuffmanStream_ConditionalFetch(stream);
        }

        // Interior: whole dwords (4 decoded symbols each) written as coalesced 32-bit stores
        uint32_t dwordIdx = dwordAlignedBeg >> 2;
        const uint32_t dwordIdxEnd = dwordAlignedEnd >> 2;
        ZSTDGPU_LOOP for (; dwordIdx < dwordIdxEnd; ++dwordIdx)
        {
            uint32_t dword = 0;

            state = zstdgpu_HuffmanStream_GetFromFetched(stream);
            zstdgpu_SampleHuffmanSymbolAndBitcnt(symbol, bitcnt, state, GS_HuffmanTable);
            dword |= symbol;
            zstdgpu_HuffmanStream_Consume(stream, bitcnt);

            state = zstdgpu_HuffmanStream_GetFromFetched(stream);
            zstdgpu_SampleHuffmanSymbolAndBitcnt(symbol, bitcnt, state, GS_HuffmanTable);
            dword |= symbol << 8;
            zstdgpu_HuffmanStream_Consume(stream, bitcnt);

            state = zstdgpu_HuffmanStream_GetFromFetched(stream);
            zstdgpu_SampleHuffmanSymbolAndBitcnt(symbol, bitcnt, state, GS_HuffmanTable);
            dword |= symbol << 16;
            zstdgpu_HuffmanStream_Consume(stream, bitcnt);

            state = zstdgpu_HuffmanStream_GetFromFetched(stream);
            zstdgpu_HuffmanStream_ConditionalFetch(stream); // place to maximize instructions overlapping the fetch
            zstdgpu_SampleHuffmanSymbolAndBitcnt(symbol, bitcnt, state, GS_HuffmanTable);
            dword |= symbol << 24;
            zstdgpu_HuffmanStream_Consume(stream, bitcnt);

            DecompressedLiteralsAsDwords[dwordIdx] = dword;
        }

        // Tail bytes (up to 3) after the last dword-aligned output address
        byteCursor = dwordAlignedEnd;
        ZSTDGPU_LOOP while (byteCursor < byteAlignedEnd)
        {
            state = zstdgpu_HuffmanStream_GetFromFetched(stream);
            zstdgpu_SampleHuffmanSymbolAndBitcnt(symbol, bitcnt, state, GS_HuffmanTable);
            zstdgpu_TypedStoreU8(DecompressedLiterals, byteCursor ++, symbol);
            zstdgpu_HuffmanStream_Consume(stream, bitcnt);
            zstdgpu_HuffmanStream_ConditionalFetch(stream);
        }
    }
}

static void zstdgpu_SequenceOffsets_Init(ZSTDGPU_PARAM_INOUT(uint32_t) offset1,
                                         ZSTDGPU_PARAM_INOUT(uint32_t) offset2,
                                         ZSTDGPU_PARAM_INOUT(uint32_t) offset3)
{
    // NOTE (pamartis): the meaning of "1, 2, 3" here is:
    //  - we initialize offset1 to "final" (resulting offset after executing all sequences) offset1 from previous block
    //  - we initialize offset2 to "final" (resulting offset after executing all sequences) offset2 from previous block
    //  - we initialize offset3 to "final" (resulting offset after executing all sequences) offset3 from previous block
    //
    // but we apply special encoding, so they could be either replaced by "non-repeat" offsets or used multiple times
    // with "-1 byte" operation (when llen == 0 and "repeat" offset is 3), see `zstdgpu_UpdatePreviousAndRecomputeIncoming`
    offset1 = zstdgpu_EncodeSeqRepeatOffset(1);
    offset2 = zstdgpu_EncodeSeqRepeatOffset(2);
    offset3 = zstdgpu_EncodeSeqRepeatOffset(3);
}

/**
 *  A stream's FSE table index, or RLE table 0 when `Repeat_Mode` found no earlier definition. Only a stream that
 *  decodes no sequences can be left that way legitimately: a partial decode re-parses a block for one table it
 *  defines, and its other tables may repeat a definition the request does not include. Corrupt input can too.
 *  Either way the sentinel must not index `FseInfos`, and a single-element table is always safe to build.
 */
static inline uint32_t zstdgpu_ResolvedFseIdxOrRle(uint32_t fseIdx)
{
    return fseIdx < kzstdgpu_FseProbTableIndex_Repeat ? fseIdx : 0u;
}

static zstdgpu_SeqStreamInfo zstdgpu_LoadSeqStreamInfo(ZSTDGPU_PARAM_INOUT(zstdgpu_DecompressSequences_SRT) srt, uint32_t seqStreamIdx)
{
    zstdgpu_SeqStreamInfo info;
    info.src     = srt.inSeqStreamToRef[seqStreamIdx];
    info.fseLLen = zstdgpu_ResolvedFseIdxOrRle(srt.inSeqStreamToLLenFseId[seqStreamIdx]);
    info.fseOffs = zstdgpu_ResolvedFseIdxOrRle(srt.inSeqStreamToOffsFseId[seqStreamIdx]);
    info.fseMLen = zstdgpu_ResolvedFseIdxOrRle(srt.inSeqStreamToMLenFseId[seqStreamIdx]);
    info.blockId = srt.inSeqStreamToBlockId[seqStreamIdx];
    return info;
}

static zstdgpu_OffsetAndSize zstdgpu_GetSequenceStartAndCount(ZSTDGPU_PARAM_INOUT(zstdgpu_DecompressSequences_SRT) srt, uint32_t seqStreamIdx, uint32_t seqStreamCnt)
{
    zstdgpu_OffsetAndSize ref;
    ref.offs = srt.inPerSeqStreamSeqStart[seqStreamIdx];

    ZSTDGPU_BRANCH if (seqStreamIdx + 1u == seqStreamCnt)
    {
        ref.size = srt.inCounters[0].Seq_Streams_DecodedItems;
    }
    else
    {
        ref.size = srt.inPerSeqStreamSeqStart[seqStreamIdx + 1u];
    }
    ref.size -= ref.offs;
    return ref;
}

static void zstdgpu_ReadSeqBitsAndDecompress(ZSTDGPU_PARAM_INOUT(zstdgpu_Backward_BitBuffer_V0) bitBuffer,
                                             ZSTDGPU_PARAM_IN(uint32_t) symbolLLen,
                                             ZSTDGPU_PARAM_IN(uint32_t) symbolOffs,
                                             ZSTDGPU_PARAM_IN(uint32_t) symbolMLen,
                                             ZSTDGPU_PARAM_INOUT(uint32_t) outLLen,
                                             ZSTDGPU_PARAM_INOUT(uint32_t) outOffs,
                                             ZSTDGPU_PARAM_INOUT(uint32_t) outMLen,
                                             bool skipOffsRefill)
{
    // Extra bits are low 5 bits, rest are baseline.
    // It could be better/simpler to not bitpack (use uint32_t2), but the LLVM-SROA pass in DXC might split that up; a single load is desired.
    static const uint32_t SEQ_LITERAL_LENGTH_EXTRA_BITS_AND_BASELINES[36] =
    {
            0 << 5 |  0,     1 << 5 |  0,     2 << 5 |  0,     3 << 5 |  0,     4 << 5 |  0,     5 << 5 |  0,     6 << 5 |  0,     7 << 5 |  0,
            8 << 5 |  0,     9 << 5 |  0,    10 << 5 |  0,    11 << 5 |  0,    12 << 5 |  0,    13 << 5 |  0,    14 << 5 |  0,    15 << 5 |  0,
           16 << 5 |  1,    18 << 5 |  1,    20 << 5 |  1,    22 << 5 |  1,    24 << 5 |  2,    28 << 5 |  2,    32 << 5 |  3,    40 << 5 |  3,
           48 << 5 |  4,    64 << 5 |  6,   128 << 5 |  7,   256 << 5 |  8,   512 << 5 |  9,  1024 << 5 | 10,  2048 << 5 | 11,  4096 << 5 | 12,
         8192 << 5 | 13, 16384 << 5 | 14, 32768 << 5 | 15, 65536 << 5 | 16
    };

    static const uint32_t SEQ_MATCH_LENGTH_EXTRA_BITS_AND_BASELINES[53] =
    {
            3 << 5 |  0,     4 << 5 |  0,     5 << 5 |  0,     6 << 5 |  0,     7 << 5 |  0,     8 << 5 |  0,     9 << 5 |  0,    10 << 5 |  0,
           11 << 5 |  0,    12 << 5 |  0,    13 << 5 |  0,    14 << 5 |  0,    15 << 5 |  0,    16 << 5 |  0,    17 << 5 |  0,    18 << 5 |  0,
           19 << 5 |  0,    20 << 5 |  0,    21 << 5 |  0,    22 << 5 |  0,    23 << 5 |  0,    24 << 5 |  0,    25 << 5 |  0,    26 << 5 |  0,
           27 << 5 |  0,    28 << 5 |  0,    29 << 5 |  0,    30 << 5 |  0,    31 << 5 |  0,    32 << 5 |  0,    33 << 5 |  0,    34 << 5 |  0,
           35 << 5 |  1,    37 << 5 |  1,    39 << 5 |  1,    41 << 5 |  1,    43 << 5 |  2,    47 << 5 |  2,    51 << 5 |  3,    59 << 5 |  3,
           67 << 5 |  4,    83 << 5 |  4,    99 << 5 |  5,   131 << 5 |  7,   259 << 5 |  8,   515 << 5 |  9,  1027 << 5 | 10,  2051 << 5 | 11,
         4099 << 5 | 12,  8195 << 5 | 13, 16387 << 5 | 14, 32771 << 5 | 15, 65539 << 5 | 16
    };

    ZSTDGPU_ASSERT(symbolLLen < 36);
    ZSTDGPU_ASSERT(symbolMLen < 53);
    ZSTDGPU_ASSERT(symbolOffs <= (kzstdgpu_SeqOffset_Encoded_BitBase - 1));
    const uint32_t symbolOffs_Clamped = zstdgpu_MinU32(symbolOffs, kzstdgpu_SeqOffset_Encoded_BitBase - 1);

    const uint32_t llenInfo = SEQ_LITERAL_LENGTH_EXTRA_BITS_AND_BASELINES[symbolLLen];
    const uint32_t mlenInfo = SEQ_MATCH_LENGTH_EXTRA_BITS_AND_BASELINES[symbolMLen];
    const uint32_t bitcntLLen = llenInfo & 31;
    const uint32_t bitcntOffs = symbolOffs_Clamped;
    const uint32_t bitcntMLen = mlenInfo & 31;

    uint32_t bitsOffs;
    if (skipOffsRefill)
    {
        bitsOffs = zstdgpu_Backward_BitBuffer_V0_GetNoRefill(bitBuffer, bitcntOffs);
    }
    else
    {
        bitsOffs = zstdgpu_Backward_BitBuffer_V0_Get(bitBuffer, bitcntOffs);
    }

    // MLen and LLen value extra bits are each <= 16 and can be read in a single packed Get()
    // Offs can need up to 28 extra bits, so it must remain a separate read.
    const uint32_t bitsMLenLLen = zstdgpu_Backward_BitBuffer_V0_Get(bitBuffer, bitcntMLen + bitcntLLen);
    const uint32_t bitsLLen = bitsMLenLLen & ((1u << bitcntLLen) - 1u);
    const uint32_t bitsMLen = bitsMLenLLen >> bitcntLLen;

    outOffs = (1u << symbolOffs_Clamped) + bitsOffs;
    outMLen = (mlenInfo >> 5) + bitsMLen;
    outLLen = (llenInfo >> 5) + bitsLLen;
}

static void zstdgpu_ReadExtraBitsAndUpdateState(ZSTDGPU_PARAM_INOUT(zstdgpu_Backward_BitBuffer_V0) bitBuffer,
                                                uint32_t fseElemLLen,
                                                uint32_t fseElemOffs,
                                                uint32_t fseElemMLen,
                                                ZSTDGPU_PARAM_INOUT(uint32_t) stateLLen,
                                                ZSTDGPU_PARAM_INOUT(uint32_t) stateOffs,
                                                ZSTDGPU_PARAM_INOUT(uint32_t) stateMLen)
{
    const uint32_t restbitcntLLen = zstdgpu_FseElem_Bitcnt(fseElemLLen);
    const uint32_t restbitcntMLen = zstdgpu_FseElem_Bitcnt(fseElemMLen);
    const uint32_t restbitcntOffs = zstdgpu_FseElem_Bitcnt(fseElemOffs);

    #if 0
        // NOTE(pamartis): this version of extra bits reading is left for debugging purpose in case if restbitcnt are wrong somehow
        const uint32_t restLLen = zstdgpu_Backward_BitBuffer_V0_Get(bitBuffer, restbitcntLLen);
        const uint32_t restMLen = zstdgpu_Backward_BitBuffer_V0_Get(bitBuffer, restbitcntMLen);
        const uint32_t restOffs = zstdgpu_Backward_BitBuffer_V0_Get(bitBuffer, restbitcntOffs);
    #else
        // NOTE(pamartis): bit counts stored in FSE tables are equal to accuracy_log in worst case
        // so it's 9 for LLen/MLen and 8 for offset, so we are not extracting more than 26 bits at once
        uint32_t packedBits = zstdgpu_Backward_BitBuffer_V0_Get(bitBuffer, restbitcntLLen + restbitcntMLen + restbitcntOffs);

        const uint32_t restOffs = packedBits & ((1u << restbitcntOffs) - 1u);
        packedBits >>= restbitcntOffs;

        const uint32_t restMLen = packedBits & ((1u << restbitcntMLen) - 1u);
        packedBits >>= restbitcntMLen;

        const uint32_t restLLen = packedBits;
    #endif

    stateLLen = zstdgpu_FseElem_NState(fseElemLLen) + restLLen;
    stateMLen = zstdgpu_FseElem_NState(fseElemMLen) + restMLen;
    stateOffs = zstdgpu_FseElem_NState(fseElemOffs) + restOffs;
}

/**
 *  A sequence stream with no sequences belongs to an "entropy only" block -- one that sits before
 *  the decoded window and was parsed solely so the entropy tables it defines are available to
 *  in-window blocks that reuse them. Its slot exists only to carry those FSE table ids into the
 *  `Repeat_Mode` lookback chain; its sequence bitstream must not be touched, and it produces no
 *  output bytes.
 *
 *  Writing the freshly initialised offsets is not a formality. They are the encoded "repeat 1/2/3"
 *  triple, which `zstdgpu_DecodeSeqRepeatOffsetsAndApplyPreviousOffsets` resolves to exactly the
 *  predecessor's offsets -- i.e. the pass-through the repeat-offset chain needs in order to survive
 *  an empty stream. Leaving the slot unwritten would instead feed stale values into every following
 *  stream in the frame.
 *
 *  Returns 1 when the stream was empty and has been fully handled by this call.
 */
static uint32_t zstdgpu_DecompressSequences_HandleEmptyStream(ZSTDGPU_PARAM_INOUT(zstdgpu_DecompressSequences_SRT) srt,
                                                              uint32_t seqStreamIdx,
                                                              uint32_t seqStreamCnt)
{
    const zstdgpu_OffsetAndSize seqRange = zstdgpu_GetSequenceStartAndCount(srt, seqStreamIdx, seqStreamCnt);
    if (0 != seqRange.size)
        return 0u;

    uint32_t passThrough1, passThrough2, passThrough3;
    zstdgpu_SequenceOffsets_Init(passThrough1, passThrough2, passThrough3);

    srt.inoutPerSeqStreamFinalOffset1[seqStreamIdx] = passThrough1;
    srt.inoutPerSeqStreamFinalOffset2[seqStreamIdx] = passThrough2;
    srt.inoutPerSeqStreamFinalOffset3[seqStreamIdx] = passThrough3;

    return 1u;
}

static void zstdgpu_ShaderEntry_DecompressSequences_MultiStream(ZSTDGPU_PARAM_INOUT(zstdgpu_DecompressSequences_SRT) srt, uint32_t groupId, uint32_t threadId, uint32_t streamsPerGroup)
{
    const uint32_t seqStreamIdx = groupId * streamsPerGroup + threadId;
    const uint32_t seqStreamCnt = srt.inCounters[0].Seq_Streams;
    const uint32_t cmpBlockCnt = srt.inCounters[0].Blocks_CMP;

    if (seqStreamIdx >= seqStreamCnt)
        return;

    if (0 != zstdgpu_DecompressSequences_HandleEmptyStream(srt, seqStreamIdx, seqStreamCnt))
        return;

    const zstdgpu_SeqStreamInfo seqRef = zstdgpu_LoadSeqStreamInfo(srt, seqStreamIdx);

    #ifdef ZSTDGPU_BACKWARD_BITBUF
    #   error `ZSTDGPU_BACKWARD_BITBUF` must not be defined.
    #endif

    zstdgpu_Backward_BitBuffer_V0 bitBuffer;
    #define ZSTDGPU_BACKWARD_BITBUF(method) zstdgpu_Backward_BitBuffer_V0_##method

    //zstdgpu_Backward_CmpBitBuffer bitBuffer;
    ZSTDGPU_BACKWARD_BITBUF(InitWithSegment)(bitBuffer, srt.inCompressedData, seqRef.src);

    // NOTE: the final block size will be computed as SUM(literalSize, totalMLen)
    const uint32_t literalSize = srt.inoutBlockSizePrefix[seqRef.blockId];
    uint32_t totalSize = 0;
    uint32_t totalMLen = 0;

    uint32_t offset1, offset2, offset3;
    zstdgpu_SequenceOffsets_Init(offset1, offset2, offset3);

    const uint32_t startLLen = zstdgpu_ComputeFseDataStartFromFseIndexLLen(seqRef.fseLLen, cmpBlockCnt);
    const uint32_t startOffs = zstdgpu_ComputeFseDataStartFromFseIndexOffs(seqRef.fseOffs, cmpBlockCnt);
    const uint32_t startMLen = zstdgpu_ComputeFseDataStartFromFseIndexMLen(seqRef.fseMLen, cmpBlockCnt);

    const zstdgpu_OffsetAndSize dst = zstdgpu_GetSequenceStartAndCount(srt, seqStreamIdx, seqStreamCnt);
    const uint32_t outputStart = dst.offs;
    const uint32_t outputEnd = outputStart + dst.size;

    {
        const uint32_t initBitcntLLen = srt.inFseInfos[seqRef.fseLLen].fseProbCountAndAccuracyLog2 >> 8;
        const uint32_t initBitcntOffs = srt.inFseInfos[seqRef.fseOffs].fseProbCountAndAccuracyLog2 >> 8;
        const uint32_t initBitcntMLen = srt.inFseInfos[seqRef.fseMLen].fseProbCountAndAccuracyLog2 >> 8;

        ZSTDGPU_BACKWARD_BITBUF(Refill)(bitBuffer, initBitcntLLen + initBitcntOffs + initBitcntMLen);

        uint32_t stateLLen = ZSTDGPU_BACKWARD_BITBUF(GetNoRefill)(bitBuffer, initBitcntLLen);
        uint32_t stateOffs = ZSTDGPU_BACKWARD_BITBUF(GetNoRefill)(bitBuffer, initBitcntOffs);
        uint32_t stateMLen = ZSTDGPU_BACKWARD_BITBUF(GetNoRefill)(bitBuffer, initBitcntMLen);

        // Preload the first sequence's FSE elements and prepare the bit buffer for the initial reads.
        uint32_t fseElemLLen = srt.inFseElems[stateLLen + startLLen];
        uint32_t fseElemOffs = srt.inFseElems[stateOffs + startOffs];
        uint32_t fseElemMLen = srt.inFseElems[stateMLen + startMLen];

        if (!bitBuffer.hadlastrefill)
        {
            ZSTDGPU_BACKWARD_BITBUF(Refill)(bitBuffer, 32u);
        }

        // Loop over all sequences (except the final one) while prefetching the subsequent one.
        uint32_t i = outputStart;
        for (; i + 1u < outputEnd; ++i)
        {
            uint32_t llen = 0, offs = 0, mlen = 0;
            zstdgpu_ReadSeqBitsAndDecompress(
                bitBuffer,
                zstdgpu_FseElem_Symbol(fseElemLLen),
                zstdgpu_FseElem_Symbol(fseElemOffs),
                zstdgpu_FseElem_Symbol(fseElemMLen),
                llen, offs, mlen, true
            );
            offs = zstdgpu_UpdatePreviousAndRecomputeIncoming(offset1, offset2, offset3, offs, llen);

            // TODO: output totalSize per iteration to automatically compute prefix
            totalSize += llen + mlen;
            totalMLen += mlen;

            // There is always a next sequence here: advance the states and prefetch the next symbol's
            // FSE elements and bit-buffer refill to overlap with the scattered sequence stores below.
            zstdgpu_ReadExtraBitsAndUpdateState(bitBuffer, fseElemLLen, fseElemOffs, fseElemMLen, stateLLen, stateOffs, stateMLen);
            fseElemLLen = srt.inFseElems[stateLLen + startLLen];
            fseElemOffs = srt.inFseElems[stateOffs + startOffs];
            fseElemMLen = srt.inFseElems[stateMLen + startMLen];

            if (!bitBuffer.hadlastrefill)
            {
                ZSTDGPU_BACKWARD_BITBUF(Refill)(bitBuffer, 32u);
            }

            srt.inoutDecompressedLiterals_Seqs[zstdgpu_SeqRecordDword0(srt.ArenaTopDwords, i)] = zstdgpu_SeqPackDword0(llen, mlen);
            srt.inoutDecompressedLiterals_Seqs[zstdgpu_SeqRecordDword1(srt.ArenaTopDwords, i)] = zstdgpu_SeqPackDword1(mlen, offs);
        }

        // Now handle the final (or only) sequence in the current block.
        if (i < outputEnd)
        {
            uint32_t llen = 0, offs = 0, mlen = 0;
            zstdgpu_ReadSeqBitsAndDecompress(
                bitBuffer,
                zstdgpu_FseElem_Symbol(fseElemLLen),
                zstdgpu_FseElem_Symbol(fseElemOffs),
                zstdgpu_FseElem_Symbol(fseElemMLen),
                llen, offs, mlen, true
            );
            offs = zstdgpu_UpdatePreviousAndRecomputeIncoming(offset1, offset2, offset3, offs, llen);

            totalSize += llen + mlen;
            totalMLen += mlen;

            srt.inoutDecompressedLiterals_Seqs[zstdgpu_SeqRecordDword0(srt.ArenaTopDwords, i)] = zstdgpu_SeqPackDword0(llen, mlen);
            srt.inoutDecompressedLiterals_Seqs[zstdgpu_SeqRecordDword1(srt.ArenaTopDwords, i)] = zstdgpu_SeqPackDword1(mlen, offs);
        }
    }

    // NOTE(pamartis): update block size adding `totalMLen` bytes on top
    srt.inoutBlockSizePrefix[seqRef.blockId] = totalMLen + literalSize;

    srt.inoutPerSeqStreamFinalOffset1[seqStreamIdx] = offset1;
    srt.inoutPerSeqStreamFinalOffset2[seqStreamIdx] = offset2;
    srt.inoutPerSeqStreamFinalOffset3[seqStreamIdx] = offset3;

    #undef ZSTDGPU_BACKWARD_BITBUF
    //ZSTDGPU_ASSERT(bitBuffer.hadlastrefill && bitBuffer.bitcnt == 0);
}

// LDS partitioning macro lists for sequence decompression with in-LDS FSE caching
#ifndef kzstdgpu_DecompressSequences_SingleStream_NoLdsFseCache
#define kzstdgpu_DecompressSequences_SingleStream_NoLdsFseCache 1
#define kzstdgpu_DecompressSequences_SingleStream_NoLdsFseCache_UNDEF 1
#endif

#if !kzstdgpu_DecompressSequences_SingleStream_NoLdsFseCache
#define ZSTDGPU_DECOMPRESS_SEQUENCES_SINGLE_STREAM_LDS_FSE_CACHE_LDS(base, size) \
    ZSTDGPU_LDS_SIZE(size)                                              \
    ZSTDGPU_LDS_BASE(base)                                              \
    ZSTDGPU_LDS_REGION(FsePackedLLen   , kzstdgpu_FseElemMaxCount_LLen) \
    ZSTDGPU_LDS_REGION(FsePackedMLen   , kzstdgpu_FseElemMaxCount_MLen) \
    ZSTDGPU_LDS_REGION(FsePackedOffs   , kzstdgpu_FseElemMaxCount_Offs)

#include "zstdgpu_lds_decl_size.h"
ZSTDGPU_DECOMPRESS_SEQUENCES_SINGLE_STREAM_LDS_FSE_CACHE_LDS(0, DecompressSequences_SingleStream_LdsFseCache);
#include "zstdgpu_lds_decl_undef.h"
#endif

static void zstdgpu_ShaderEntry_DecompressSequences_SingleStream(ZSTDGPU_PARAM_INOUT(zstdgpu_DecompressSequences_SRT) srt, uint32_t groupId, uint32_t threadId, uint32_t tgSize)
{
#if kzstdgpu_DecompressSequences_SingleStream_NoLdsFseCache
    ZSTDGPU_UNUSED(threadId);
    ZSTDGPU_UNUSED(tgSize);
#endif

    const uint32_t seqStreamIdx = groupId;
    const uint32_t seqStreamCnt = srt.inCounters[0].Seq_Streams;
    const uint32_t cmpBlockCnt = srt.inCounters[0].Blocks_CMP;

    if (seqStreamIdx >= seqStreamCnt)
        return;

    if (0 != zstdgpu_DecompressSequences_HandleEmptyStream(srt, seqStreamIdx, seqStreamCnt))
        return;

    const zstdgpu_SeqStreamInfo seqRef = zstdgpu_LoadSeqStreamInfo(srt, seqStreamIdx);

     // NOTE: the final block size will be computed as SUM(literalSize, totalMLen)
    const uint32_t literalSize = srt.inoutBlockSizePrefix[seqRef.blockId];
    // uint32_t totalSize = 0;
    uint32_t totalMLen = 0;

    uint32_t offset1, offset2, offset3;
    zstdgpu_SequenceOffsets_Init(offset1, offset2, offset3);

    const uint32_t startLLen = zstdgpu_ComputeFseDataStartFromFseIndexLLen(seqRef.fseLLen, cmpBlockCnt);
    const uint32_t startOffs = zstdgpu_ComputeFseDataStartFromFseIndexOffs(seqRef.fseOffs, cmpBlockCnt);
    const uint32_t startMLen = zstdgpu_ComputeFseDataStartFromFseIndexMLen(seqRef.fseMLen, cmpBlockCnt);

    const zstdgpu_OffsetAndSize dst = zstdgpu_GetSequenceStartAndCount(srt, seqStreamIdx, seqStreamCnt);

#if !kzstdgpu_DecompressSequences_SingleStream_NoLdsFseCache
    #include "zstdgpu_lds_decl_base.h"
    ZSTDGPU_DECOMPRESS_SEQUENCES_SINGLE_STREAM_LDS_FSE_CACHE_LDS(0, DecompressSequences_SingleStream_LdsFseCache);
    #include "zstdgpu_lds_decl_undef.h"

    #define ZSTDGPU_PRELOAD_FSE_INTO_LDS(name)                                                                  \
    {                                                                                                           \
        const uint32_t fseAccuracyLog2 = srt.inFseInfos[seqRef.fse##name].fseProbCountAndAccuracyLog2 >> 8;     \
        const uint32_t fseElemCount = 1u << fseAccuracyLog2;                                                    \
        ZSTDGPU_FOR_WORK_ITEMS(i, fseElemCount, threadId, tgSize)                                               \
        {                                                                                                       \
            zstdgpu_LdsStoreU32(GS_FsePacked##name + i, srt.inFseElems[start##name + i]);                       \
        }                                                                                                       \
    }

    ZSTDGPU_PRELOAD_FSE_INTO_LDS(LLen)
    ZSTDGPU_PRELOAD_FSE_INTO_LDS(Offs)
    ZSTDGPU_PRELOAD_FSE_INTO_LDS(MLen)
    #undef ZSTDGPU_PRELOAD_FSE_INTO_LDS

    #if !defined(__XBOX_SCARLETT)
    GroupMemoryBarrierWithGroupSync();
    #endif
#endif

    // The rest of the shader should be scalar. Ideally the compiler should emit mostly scalar instructions,
    // but this may help it, or deactivate unnecessary lanes for instructions with no scalar counterpart (LDS loads).
    if (threadId != 0)
    {
        return;
    }

        #ifdef ZSTDGPU_BACKWARD_BITBUF
        #   error `ZSTDGPU_BACKWARD_BITBUF` must not be defined.
        #endif

    zstdgpu_Backward_BitBuffer_V0 bitBuffer;
    #define ZSTDGPU_BACKWARD_BITBUF(method) zstdgpu_Backward_BitBuffer_V0_##method
    ZSTDGPU_BACKWARD_BITBUF(InitWithSegment)(bitBuffer, srt.inCompressedData, seqRef.src);

    const uint32_t initBitcntLLen = srt.inFseInfos[seqRef.fseLLen].fseProbCountAndAccuracyLog2 >> 8;
    const uint32_t initBitcntOffs = srt.inFseInfos[seqRef.fseOffs].fseProbCountAndAccuracyLog2 >> 8;
    const uint32_t initBitcntMLen = srt.inFseInfos[seqRef.fseMLen].fseProbCountAndAccuracyLog2 >> 8;

    ZSTDGPU_BACKWARD_BITBUF(Refill)(bitBuffer, initBitcntLLen + initBitcntOffs + initBitcntMLen);

    uint32_t stateLLen = ZSTDGPU_BACKWARD_BITBUF(GetNoRefill)(bitBuffer, initBitcntLLen);
    uint32_t stateOffs = ZSTDGPU_BACKWARD_BITBUF(GetNoRefill)(bitBuffer, initBitcntOffs);
    uint32_t stateMLen = ZSTDGPU_BACKWARD_BITBUF(GetNoRefill)(bitBuffer, initBitcntMLen);

        uint32_t i         = dst.offs;
    const uint32_t outputEnd = dst.offs + dst.size;

    // NOTE: The single-stream decoder runs the entire FSE recurrence on one thread,
    // prefetching the next FSE elements before storing the current ones to overlap load latency.
    #if !kzstdgpu_DecompressSequences_SingleStream_NoLdsFseCache
    #   define ZSTDGPU_SS_FSE_LLEN(s) zstdgpu_LdsLoadU32(GS_FsePackedLLen + (s))
    #   define ZSTDGPU_SS_FSE_OFFS(s) zstdgpu_LdsLoadU32(GS_FsePackedOffs + (s))
    #   define ZSTDGPU_SS_FSE_MLEN(s) zstdgpu_LdsLoadU32(GS_FsePackedMLen + (s))
    #else
    #   define ZSTDGPU_SS_FSE_LLEN(s) srt.inFseElems[startLLen + (s)]
    #   define ZSTDGPU_SS_FSE_OFFS(s) srt.inFseElems[startOffs + (s)]
    #   define ZSTDGPU_SS_FSE_MLEN(s) srt.inFseElems[startMLen + (s)]
    #endif

    uint32_t packedFseElemLLen = ZSTDGPU_SS_FSE_LLEN(stateLLen);
    uint32_t packedFseElemOffs = ZSTDGPU_SS_FSE_OFFS(stateOffs);
    uint32_t packedFseElemMLen = ZSTDGPU_SS_FSE_MLEN(stateMLen);

    for (;;)
    {
        uint32_t llen = 0, offs = 0, mlen = 0;
        zstdgpu_ReadSeqBitsAndDecompress(bitBuffer,
            zstdgpu_FseElem_Symbol(packedFseElemLLen),
            zstdgpu_FseElem_Symbol(packedFseElemOffs),
            zstdgpu_FseElem_Symbol(packedFseElemMLen),
            llen, offs, mlen, false);
        offs = zstdgpu_UpdatePreviousAndRecomputeIncoming(offset1, offset2, offset3, offs, llen);

        /*totalSize += llen + mlen;*/
        totalMLen += mlen;

        const bool isLastSeq = (i + 1u == outputEnd);

        // Advance the states and prefetch the next symbol's FSE elements ahead of the stores below.
        if (!isLastSeq)
        {
            zstdgpu_ReadExtraBitsAndUpdateState(bitBuffer, packedFseElemLLen, packedFseElemOffs, packedFseElemMLen, stateLLen, stateOffs, stateMLen);
            packedFseElemLLen = ZSTDGPU_SS_FSE_LLEN(stateLLen);
            packedFseElemOffs = ZSTDGPU_SS_FSE_OFFS(stateOffs);
            packedFseElemMLen = ZSTDGPU_SS_FSE_MLEN(stateMLen);
        }

        srt.inoutDecompressedLiterals_Seqs[zstdgpu_SeqRecordDword0(srt.ArenaTopDwords, i)] = zstdgpu_SeqPackDword0(llen, mlen);
        srt.inoutDecompressedLiterals_Seqs[zstdgpu_SeqRecordDword1(srt.ArenaTopDwords, i)] = zstdgpu_SeqPackDword1(mlen, offs);

        if (isLastSeq)
        {
            break;
        }
        ++i;
    }
    #undef ZSTDGPU_SS_FSE_LLEN
    #undef ZSTDGPU_SS_FSE_OFFS
    #undef ZSTDGPU_SS_FSE_MLEN
    ZSTDGPU_ASSERT(bitBuffer.hadlastrefill && bitBuffer.bitcnt == 0);
    #undef ZSTDGPU_BACKWARD_BITBUF

    // NOTE(pamartis): update block size adding `totalMLen` bytes on top
    srt.inoutBlockSizePrefix[seqRef.blockId] = totalMLen + literalSize;
    srt.inoutPerSeqStreamFinalOffset1[seqStreamIdx] = offset1;
    srt.inoutPerSeqStreamFinalOffset2[seqStreamIdx] = offset2;
    srt.inoutPerSeqStreamFinalOffset3[seqStreamIdx] = offset3;
}

#ifdef kzstdgpu_DecompressSequences_SingleStream_NoLdsFseCache_UNDEF
#undef kzstdgpu_DecompressSequences_SingleStream_NoLdsFseCache_UNDEF
#undef kzstdgpu_DecompressSequences_SingleStream_NoLdsFseCache
#endif

// LDS partitioning macro lists for sequence decompression with in-LDS output caching
// Cache stores kzstdgpu_DecompressSequences_LdsStoreCache_DwCount triplets (llen, mlen, offs) per stream, laid out as 3 SoA regions.
// Bank conflicts are avoided via index swizzling
// With the FSE arena, the caches double as the FSE table build's LDS before decoding starts. The arena
// adds no LDS of its own: at 12 KB per group, a single extra dword drops NVIDIA Ada from 7 to 6 resident groups.
#define ZSTDGPU_DECOMPRESS_SEQUENCES_LDS_OUT_CACHE_LDS(base, size)      \
    ZSTDGPU_LDS_SIZE(size)                                              \
    ZSTDGPU_LDS_BASE(base)                                              \
    ZSTDGPU_LDS_REGION(LLenCache, kzstdgpu_DecompressSequences_StreamsPerTG * kzstdgpu_DecompressSequences_LdsStoreCache_DwCount) \
    ZSTDGPU_LDS_REGION(MLenCache, kzstdgpu_DecompressSequences_StreamsPerTG * kzstdgpu_DecompressSequences_LdsStoreCache_DwCount) \
    ZSTDGPU_LDS_REGION(OffsCache, kzstdgpu_DecompressSequences_StreamsPerTG * kzstdgpu_DecompressSequences_LdsStoreCache_DwCount)

#ifndef kzstdgpu_DecompressSequences_LdsStoreCache_DwCount
#define kzstdgpu_DecompressSequences_LdsStoreCache_DwCount 64
#define kzstdgpu_DecompressSequences_LdsStoreCache_DwCount_UNDEF 1
#endif

#ifndef kzstdgpu_DecompressSequences_StreamsPerTG
#define kzstdgpu_DecompressSequences_StreamsPerTG (kzstdgpu_TgSizeX_DecompressSequences / kzstdgpu_DecompressSequences_ThreadsPerStream)
#define kzstdgpu_DecompressSequences_StreamsPerTG_UNDEF 1
#endif

#ifndef kzstdgpu_DecompressSequences_ThreadsPerStream
#define kzstdgpu_DecompressSequences_ThreadsPerStream 4
#define kzstdgpu_DecompressSequences_ThreadsPerStream_UNDEF 1
#endif

// Whether the kernel builds its LL/OF/ML decode tables in the FSE arena (1, the default) or reads the
// tables [Init FSE Tables] persisted in FseElems (0).
#ifndef kzstdgpu_DecompressSequences_FseArena
#define kzstdgpu_DecompressSequences_FseArena 1
#define kzstdgpu_DecompressSequences_FseArena_UNDEF 1
#endif

#include "zstdgpu_lds_decl_size.h"
ZSTDGPU_DECOMPRESS_SEQUENCES_LDS_OUT_CACHE_LDS(0, DecompressSequences_MultiStream_LdsOutCache);
#include "zstdgpu_lds_decl_undef.h"

#if kzstdgpu_DecompressSequences_FseArena
// Before decoding starts, the store caches hold the group's table build: the FSE index and owner of each
// build item, the group's arena slot (padded to keep the scratch bank-aligned), then the LDS scratch of each
// wave that builds tables.
static const uint32_t kzstdgpu_FseArena_BuildLdsDwCount = 3u * kzstdgpu_DecompressSequences_StreamsPerTG * kzstdgpu_DecompressSequences_LdsStoreCache_DwCount;
static const uint32_t kzstdgpu_FseArena_BuildSlotDwCount = 32u;
// A wave's scratch holds the symbol at each table position, the positive-count symbols, and each symbol's next state.
static const uint32_t kzstdgpu_FseArena_BuildScratchDwCount = kzstdgpu_MaxCount_FseElems + 2u * kzstdgpu_MaxCount_FseProbs;

static uint32_t zstdgpu_FseArena_LoadFseIdx(ZSTDGPU_PARAM_INOUT(zstdgpu_DecompressSequences_SRT) srt, uint32_t seqStreamIdx, uint32_t tableType)
{
    if (tableType == 0)
        return zstdgpu_ResolvedFseIdxOrRle(srt.inSeqStreamToLLenFseId[seqStreamIdx]);
    else if (tableType == 1)
        return zstdgpu_ResolvedFseIdxOrRle(srt.inSeqStreamToOffsFseId[seqStreamIdx]);
    return zstdgpu_ResolvedFseIdxOrRle(srt.inSeqStreamToMLenFseId[seqStreamIdx]);
}

static uint32_t zstdgpu_FseArena_TableOffset(uint32_t tableType)
{
    return tableType == 0 ? kzstdgpu_FseArena_StreamOffsetLLen
                          : (tableType == 1 ? kzstdgpu_FseArena_StreamOffsetOffs : kzstdgpu_FseArena_StreamOffsetMLen);
}

// Narrows `match`, a mask of the wave's first 32 lanes, to the lanes whose `value` agrees with this lane's in bit `bit`.
static uint32_t zstdgpu_FseArena_WaveMatchBit(uint32_t match, uint32_t value, uint32_t bit)
{
    const bool isSet = 0u != ((value >> bit) & 1u);
    return match & (WaveActiveBallot(isSet).x ^ (isSet ? 0u : ~0u));
}

// Builds one LL/OF/ML decode table into the arena at `dst` from its normalized distribution in FseProbs
// with the canonical zstd construction, bit-identical to zstdgpu_ShaderEntry_InitFseTable. The calling
// wave builds the table cooperatively in `scratch`, `kzstdgpu_FseArena_BuildScratchDwCount` dwords of LDS
// it owns, and stores each run of consecutive table elements with one coalesced store.
static void zstdgpu_FseArena_BuildTable(ZSTDGPU_PARAM_INOUT(zstdgpu_DecompressSequences_SRT) srt,
                                        uint32_t fseIdx,
                                        uint32_t dst,
                                        zstdgpu_lds_uintptr_t scratch,
                                        uint32_t laneIdx,
                                        uint32_t laneCnt)
{
    if (fseIdx < kzstdgpu_FseRleTableCount)
    {
        // RLE table: a single element whose symbol is the table index.
        if (0 == laneIdx)
            srt.inoutFseArena[dst] = zstdgpu_PackFseElem(fseIdx, 0, 0);
        return;
    }

    const zstdgpu_lds_uintptr_t spread     = scratch;
    const zstdgpu_lds_uintptr_t positive   = scratch + kzstdgpu_MaxCount_FseElems;
    const zstdgpu_lds_uintptr_t symbolNext = positive + kzstdgpu_MaxCount_FseProbs;

    const uint32_t info         = srt.inFseInfos[fseIdx].fseProbCountAndAccuracyLog2;
    const uint32_t accuracyLog2 = info >> 8u;
    const uint32_t frqCount     = zstdgpu_MinU32(info & 0xffu, kzstdgpu_MaxCount_FseProbs);
    const uint32_t frqOffset    = zstdgpu_FseProbOffset(fseIdx, srt.inCounters[0].Blocks_CMP);
    const uint32_t tblCount     = zstdgpu_MinU32(1u << accuracyLog2, kzstdgpu_MaxCount_FseElems);
    const uint32_t step         = (tblCount >> 1) + (tblCount >> 3) + 3;
    const uint32_t mask         = tblCount - 1;

    // Phase 0: lay low-probability (-1) symbols at the table top in symbol order, list the positive-count
    // symbols with the first spread index of each (`symbol << 24 | index`), and seed each symbol's next
    // state with its count.
    uint32_t lowCount = 0;
    uint32_t positiveCount = 0;
    uint32_t spreadCount = 0;
    for (uint32_t symbolBase = 0; symbolBase < frqCount; symbolBase += laneCnt)
    {
        const uint32_t symbol = symbolBase + laneIdx;
        const int32_t prob = symbol < frqCount ? (int32_t)srt.inFseProbs[frqOffset + symbol] : 0;
        const bool isLow = prob == -1;
        const bool isPositive = prob > 0;
        const uint32_t count = isPositive ? zstdgpu_MinU32((uint32_t)prob, tblCount) : 0u;
        const uint32_t lowIdx = lowCount + WavePrefixCountBits(isLow);
        const uint32_t positiveIdx = positiveCount + WavePrefixCountBits(isPositive);
        const uint32_t spreadIdx = spreadCount + WavePrefixSum(count);
        if (isLow && lowIdx < tblCount)
            zstdgpu_LdsStoreU32(spread + (tblCount - 1u - lowIdx), symbol);
        if (isPositive)
            zstdgpu_LdsStoreU32(positive + positiveIdx, (symbol << 24) | spreadIdx);
        if (symbol < frqCount)
            zstdgpu_LdsStoreU32(symbolNext + symbol, isLow ? 1u : ((uint32_t)prob & 0xffffu));
        lowCount += WaveActiveCountBits(isLow);
        positiveCount += WaveActiveCountBits(isPositive);
        spreadCount += WaveActiveSum(count);
    }

    // Phase 1: spread the positive-count symbols over the positions below the low-probability ones with
    // the zstd step walk. Walk step `r` lands on `(r * step) & mask`, and the steps landing below the
    // low-probability symbols take consecutive spread indices, so each lane finds its symbol by search.
    const uint32_t positionCount = tblCount - zstdgpu_MinU32(lowCount, tblCount);
    const uint32_t spreadEnd = zstdgpu_MinU32(spreadCount, positionCount);
    uint32_t spreadBase = 0;
    for (uint32_t stepBase = 0; stepBase < tblCount; stepBase += laneCnt)
    {
        const uint32_t stepIdx = stepBase + laneIdx;
        const uint32_t pos = (stepIdx * step) & mask;
        const bool isSpread = stepIdx < tblCount && pos < positionCount;
        const uint32_t spreadIdx = spreadBase + WavePrefixCountBits(isSpread);
        spreadBase += WaveActiveCountBits(isSpread);
        if (isSpread && spreadIdx < spreadEnd)
        {
            // The last positive-count symbol whose first spread index is not above `spreadIdx`.
            uint32_t first = 0;
            uint32_t count = positiveCount;
            while (count > 1u)
            {
                const uint32_t half = count >> 1;
                const uint32_t mid = first + half;
                first = (zstdgpu_LdsLoadU32(positive + mid) & 0x00ffffffu) <= spreadIdx ? mid : first;
                count -= half;
            }
            zstdgpu_LdsStoreU32(spread + pos, zstdgpu_LdsLoadU32(positive + first) >> 24);
        }
    }

    // Phase 2: a position's next state is its symbol's count plus the number of earlier positions holding
    // the symbol. Lanes count the earlier positions within their run of (up to 32) positions by matching
    // the 6 symbol bits across the wave, and the last lane of each symbol advances its next state.
    const uint32_t runCnt = zstdgpu_MinU32(laneCnt, 32u);
    for (uint32_t posBase = 0; posBase < tblCount; posBase += runCnt)
    {
        const uint32_t pos = posBase + laneIdx;
        const bool inTable = laneIdx < runCnt && pos < tblCount;
        const uint32_t symbol = inTable ? (zstdgpu_LdsLoadU32(spread + pos) & 63u) : 0u;
        uint32_t match = WaveActiveBallot(inTable).x;
        match = zstdgpu_FseArena_WaveMatchBit(match, symbol, 0u);
        match = zstdgpu_FseArena_WaveMatchBit(match, symbol, 1u);
        match = zstdgpu_FseArena_WaveMatchBit(match, symbol, 2u);
        match = zstdgpu_FseArena_WaveMatchBit(match, symbol, 3u);
        match = zstdgpu_FseArena_WaveMatchBit(match, symbol, 4u);
        match = zstdgpu_FseArena_WaveMatchBit(match, symbol, 5u);
        if (inTable)
        {
            const uint32_t rank = zstdgpu_CountBitsU32(match & ((1u << laneIdx) - 1u));
            const uint32_t next = zstdgpu_LdsLoadU32(symbolNext + symbol);
            const uint32_t nstate = next + rank;
            const uint32_t bitcnt = accuracyLog2 - zstdgpu_FindFirstBitHiU32(nstate);
            srt.inoutFseArena[dst + pos] = zstdgpu_PackFseElem(symbol, bitcnt, (nstate << bitcnt) - tblCount);
            if (0u == (match >> laneIdx >> 1u))
                zstdgpu_LdsStoreU32(symbolNext + symbol, next + zstdgpu_CountBitsU32(match));
        }
    }
}
#endif

ZSTDGPU_WARN_PUSH_MSVC()
ZSTDGPU_WARN_STOP_MSVC(6262) /**< CPU reference path emulates shader LDS with an intentionally large local array. */
static void zstdgpu_ShaderEntry_DecompressSequences_MultiStream_LdsOutCache(ZSTDGPU_PARAM_INOUT(zstdgpu_DecompressSequences_SRT) srt,
                                                                uint32_t groupId,
                                                                uint32_t threadId,
                                                                uint32_t tgSize,
                                                                uint32_t streamsPerGroup,
                                                                uint32_t cacheDwordsPerStream)
{
    const uint32_t seqStreamCnt = srt.inCounters[0].Seq_Streams;
    const uint32_t seqStreamBeg = groupId * streamsPerGroup;

    // Groups past the last sequence stream have no work (see zstdgpu_EmitDispatch). The condition is uniform
    // across the group, so the whole group returns before any wave operation or barrier.
    if (seqStreamBeg >= seqStreamCnt)
        return;

    const uint32_t seqStreamCntInGroup = zstdgpu_MinU32(seqStreamCnt - seqStreamBeg, streamsPerGroup);

    // NOTE(pamartis): distribute the group's streams equally across the TG's waves (wave-size agnostic).
    // Each wave owns `streamsPerWave` consecutive streams
    const uint32_t laneCnt = zstdgpu_MinU32(WaveGetLaneCount(), tgSize);
    const uint32_t waveCnt = tgSize / laneCnt;
    const uint32_t waveIdx = WaveReadLaneFirst(threadId / laneCnt);
    const uint32_t laneIdx = WaveGetLaneIndex();
    const uint32_t streamsPerWave = streamsPerGroup / waveCnt;
    const uint32_t waveStreamBase = waveIdx * streamsPerWave;
    const uint32_t waveStreamEnd = zstdgpu_MinU32(waveStreamBase + streamsPerWave, seqStreamCntInGroup);
    const uint32_t laneStreamIdxInGroup = waveStreamBase + laneIdx;
    const bool seqStreamActive = laneStreamIdxInGroup < waveStreamEnd;

    const uint32_t seqStreamIdxInGroup = zstdgpu_MinU32(laneStreamIdxInGroup, seqStreamCntInGroup - 1u);
    const uint32_t seqStreamIdx = seqStreamBeg + seqStreamIdxInGroup;

    #include "zstdgpu_lds_decl_base.h"
    ZSTDGPU_DECOMPRESS_SEQUENCES_LDS_OUT_CACHE_LDS(0, DecompressSequences_MultiStream_LdsOutCache);
    #include "zstdgpu_lds_decl_undef.h"

#if kzstdgpu_DecompressSequences_FseArena
    // Build items are type-major, one per stream and table type. Until decoding starts, the store caches
    // hold the FSE index and owner of each build item, the group's arena slot, and the scratch of each
    // building wave.
    const uint32_t buildItemCount = streamsPerGroup * 3u;
    const zstdgpu_lds_uintptr_t buildFseIdx = GS_LLenCache;
    const zstdgpu_lds_uintptr_t buildOwner = GS_LLenCache + buildItemCount;
    const zstdgpu_lds_uintptr_t buildSlot = GS_LLenCache + buildItemCount * 2u;
    const zstdgpu_lds_uintptr_t buildScratch = buildSlot + kzstdgpu_FseArena_BuildSlotDwCount;

    // Acquire an arena slot for the group's tables; a slot is owned by at most one group at a time.
    // A failed claim returns the dword's ownership snapshot, so the next attempt jumps straight to a
    // slot that was free in that snapshot, or skips the whole dword when all of its slots were taken.
    const uint32_t arenaSlotCount = srt.fseArenaStreamCount / streamsPerGroup;
    if (threadId == 0)
    {
        uint32_t slot = groupId % arenaSlotCount;
        for (;;)
        {
            const uint32_t slotBit = 1u << (slot & 31u);
            uint32_t prevBits = 0;
            InterlockedOr(srt.inoutFseArena[slot >> 5u], slotBit, prevBits);
            if (0 == (prevBits & slotBit))
                break;
            const uint32_t dwordSlotBeg = slot & ~31u;
            const uint32_t dwordSlotCnt = zstdgpu_MinU32(arenaSlotCount - dwordSlotBeg, 32u);
            const uint32_t dwordSlotMask = dwordSlotCnt == 32u ? 0xffffffffu : ((1u << dwordSlotCnt) - 1u);
            const uint32_t freeBits = ~prevBits & dwordSlotMask;
            if (0 != freeBits)
                slot = dwordSlotBeg + zstdgpu_FindFirstBitLoU32(freeBits);
            else
                slot = (dwordSlotBeg + 32u >= arenaSlotCount) ? 0u : dwordSlotBeg + 32u;
        }
        zstdgpu_LdsStoreU32(buildSlot, slot);
    }

    ZSTDGPU_FOR_WORK_ITEMS(buildId, buildItemCount, threadId, tgSize)
    {
        const uint32_t tableType = buildId / streamsPerGroup;
        const uint32_t buildStream = buildId - tableType * streamsPerGroup;
        const uint32_t fseIdx = buildStream < seqStreamCntInGroup ? zstdgpu_FseArena_LoadFseIdx(srt, seqStreamBeg + buildStream, tableType) : ~0u;
        zstdgpu_LdsStoreU32(buildFseIdx + buildId, fseIdx);
    }
    GroupMemoryBarrierWithGroupSync();

    // A table is built once, by its owner: the first stream of the group that uses it. The other streams
    // share the owner's copy.
    ZSTDGPU_FOR_WORK_ITEMS(buildId, buildItemCount, threadId, tgSize)
    {
        const uint32_t typeBeg = (buildId / streamsPerGroup) * streamsPerGroup;
        const uint32_t fseIdx = zstdgpu_LdsLoadU32(buildFseIdx + buildId);
        uint32_t owner = typeBeg;
        while (owner < buildId && zstdgpu_LdsLoadU32(buildFseIdx + owner) != fseIdx)
            ++owner;
        zstdgpu_LdsStoreU32(buildOwner + buildId, owner - typeBeg);
    }
    GroupMemoryBarrierWithGroupSync();

    // The slot stays wave-uniform until the group releases it after decoding.
    const uint32_t arenaSlot = WaveReadLaneFirst(zstdgpu_LdsLoadU32(buildSlot));
    const uint32_t arenaSlotBase = zstdgpu_FseArena_HeaderDwCount(srt.fseArenaStreamCount) + arenaSlot * streamsPerGroup * kzstdgpu_FseArena_StreamDwCount;

    // The distinct tables are dealt round-robin, in build item order, to as many waves as the caches hold
    // scratch for; each wave builds its tables one at a time, cooperatively.
    const uint32_t buildWaveCnt = zstdgpu_MinU32(waveCnt, (kzstdgpu_FseArena_BuildLdsDwCount - buildItemCount * 2u - kzstdgpu_FseArena_BuildSlotDwCount) / kzstdgpu_FseArena_BuildScratchDwCount);
    ZSTDGPU_ASSERT(buildWaveCnt > 0);
    if (waveIdx < buildWaveCnt)
    {
        const zstdgpu_lds_uintptr_t scratch = buildScratch + waveIdx * kzstdgpu_FseArena_BuildScratchDwCount;
        const uint32_t itemsPerBallot = zstdgpu_MinU32(laneCnt, 32u);
        uint32_t tableIdx = 0;
        for (uint32_t buildBase = 0; buildBase < buildItemCount; buildBase += itemsPerBallot)
        {
            const uint32_t buildId = buildBase + laneIdx;
            const uint32_t buildStream = buildId % streamsPerGroup;
            const bool isOwner = laneIdx < itemsPerBallot && buildId < buildItemCount && buildStream < seqStreamCntInGroup
                              && zstdgpu_LdsLoadU32(buildOwner + buildId) == buildStream;
            uint32_t owners = WaveActiveBallot(isOwner).x;
            while (0u != owners)
            {
                const uint32_t ownerId = buildBase + zstdgpu_FindFirstBitLoU32(owners);
                owners &= owners - 1u;
                if (tableIdx % buildWaveCnt == waveIdx)
                {
                    const uint32_t ownerType = ownerId / streamsPerGroup;
                    const uint32_t ownerStream = ownerId - ownerType * streamsPerGroup;
                    zstdgpu_FseArena_BuildTable(srt,
                                                zstdgpu_LdsLoadU32(buildFseIdx + ownerId),
                                                arenaSlotBase + ownerStream * kzstdgpu_FseArena_StreamDwCount + zstdgpu_FseArena_TableOffset(ownerType),
                                                scratch,
                                                laneIdx,
                                                laneCnt);
                }
                ++tableIdx;
            }
        }
    }
    AllMemoryBarrierWithGroupSync();

    // Element `e` of the table a stream decodes with lives at `start + e`. Decoding overwrites the build
    // items, so every thread reads its stream's owners before any thread starts decoding.
    const uint32_t startLLen = arenaSlotBase + kzstdgpu_FseArena_StreamOffsetLLen
                             + zstdgpu_LdsLoadU32(buildOwner + seqStreamIdxInGroup) * kzstdgpu_FseArena_StreamDwCount;
    const uint32_t startOffs = arenaSlotBase + kzstdgpu_FseArena_StreamOffsetOffs
                             + zstdgpu_LdsLoadU32(buildOwner + streamsPerGroup + seqStreamIdxInGroup) * kzstdgpu_FseArena_StreamDwCount;
    const uint32_t startMLen = arenaSlotBase + kzstdgpu_FseArena_StreamOffsetMLen
                             + zstdgpu_LdsLoadU32(buildOwner + streamsPerGroup * 2u + seqStreamIdxInGroup) * kzstdgpu_FseArena_StreamDwCount;
    GroupMemoryBarrierWithGroupSync();
#endif

    // The stream's inputs are loaded after the table build so they do not stay live across it.
    const zstdgpu_OffsetAndSize seqRefDst = zstdgpu_GetSequenceStartAndCount(srt, seqStreamIdx, seqStreamCnt);

    const zstdgpu_SeqStreamInfo seqRef = zstdgpu_LoadSeqStreamInfo(srt, seqStreamIdx);

    uint32_t offset1, offset2, offset3;
    zstdgpu_SequenceOffsets_Init(offset1, offset2, offset3);

    const uint32_t kStoreCacheBankCount = 32;
    const uint32_t kStoreCacheBankMask = kStoreCacheBankCount - 1u;

    #ifdef ZSTDGPU_BACKWARD_BITBUF
    #   error `ZSTDGPU_BACKWARD_BITBUF` must not be defined.
    #endif

    zstdgpu_Backward_BitBuffer_V0 bitBuffer;
    #define ZSTDGPU_BACKWARD_BITBUF(method) zstdgpu_Backward_BitBuffer_V0_##method

    //zstdgpu_Backward_CmpBitBuffer bitBuffer;
    ZSTDGPU_BACKWARD_BITBUF(InitWithSegment)(bitBuffer, srt.inCompressedData, seqRef.src);

    // NOTE: the final block size will be computed as SUM(literalSize, totalMLen)
    const uint32_t literalSize = srt.inoutBlockSizePrefix[seqRef.blockId];
    uint32_t totalMLen = 0;

#if kzstdgpu_DecompressSequences_FseArena
    // Valid states are below the table size; masking keeps the reads of corrupt streams inside the group's slot.
    #define ZSTDGPU_FSE_TABLE_INDEX(start, state) ((start) + ((state) & (kzstdgpu_MaxCount_FseElems - 1u)))
    #define ZSTDGPU_FSE_TABLE_ELEM(index) srt.inoutFseArena[index]
#else
    const uint32_t cmpBlockCnt = srt.inCounters[0].Blocks_CMP;
    const uint32_t startLLen = zstdgpu_ComputeFseDataStartFromFseIndexLLen(seqRef.fseLLen, cmpBlockCnt);
    const uint32_t startOffs = zstdgpu_ComputeFseDataStartFromFseIndexOffs(seqRef.fseOffs, cmpBlockCnt);
    const uint32_t startMLen = zstdgpu_ComputeFseDataStartFromFseIndexMLen(seqRef.fseMLen, cmpBlockCnt);
    #define ZSTDGPU_FSE_TABLE_INDEX(start, state) ((start) + (state))
    #define ZSTDGPU_FSE_TABLE_ELEM(index) srt.inFseElems[index]
#endif

    {
        const uint32_t initBitcntLLen = srt.inFseInfos[seqRef.fseLLen].fseProbCountAndAccuracyLog2 >> 8;
        const uint32_t initBitcntOffs = srt.inFseInfos[seqRef.fseOffs].fseProbCountAndAccuracyLog2 >> 8;
        const uint32_t initBitcntMLen = srt.inFseInfos[seqRef.fseMLen].fseProbCountAndAccuracyLog2 >> 8;

        ZSTDGPU_BACKWARD_BITBUF(Refill)(bitBuffer, initBitcntLLen + initBitcntOffs + initBitcntMLen);

        uint32_t stateLLen = ZSTDGPU_BACKWARD_BITBUF(GetNoRefill)(bitBuffer, initBitcntLLen);
        uint32_t stateOffs = ZSTDGPU_BACKWARD_BITBUF(GetNoRefill)(bitBuffer, initBitcntOffs);
        uint32_t stateMLen = ZSTDGPU_BACKWARD_BITBUF(GetNoRefill)(bitBuffer, initBitcntMLen);

        const uint32_t storeCacheThreadOffset = seqStreamIdxInGroup * cacheDwordsPerStream;

        uint32_t seqIdx = seqRefDst.offs;

        // WARN(pamartis): The condition here is important even if size and offset are correct to make sure no work is done by
        // threads that get replicated data
        const uint32_t seqIdxEnd = seqRefDst.offs + (seqStreamActive ? seqRefDst.size : 0);

        do
        {
            const uint32_t seqIdxBatchBeg = seqIdx;
            const uint32_t seqIdxBatchEnd = zstdgpu_MinU32(seqIdx + cacheDwordsPerStream, seqIdxEnd);

            // Decode phase: each active thread decodes up to cacheDwordsPerStream sequences into its LDS cache
            for (; seqIdx < seqIdxBatchEnd; )
            {
                stateLLen = ZSTDGPU_FSE_TABLE_INDEX(startLLen, stateLLen);
                stateOffs = ZSTDGPU_FSE_TABLE_INDEX(startOffs, stateOffs);
                stateMLen = ZSTDGPU_FSE_TABLE_INDEX(startMLen, stateMLen);

                const uint32_t fseElemLLen = ZSTDGPU_FSE_TABLE_ELEM(stateLLen);
                const uint32_t fseElemOffs = ZSTDGPU_FSE_TABLE_ELEM(stateOffs);
                const uint32_t fseElemMLen = ZSTDGPU_FSE_TABLE_ELEM(stateMLen);

                uint32_t llen = 0, offs = 0, mlen = 0;
                zstdgpu_ReadSeqBitsAndDecompress(
                    bitBuffer,
                    zstdgpu_FseElem_Symbol(fseElemLLen),
                    zstdgpu_FseElem_Symbol(fseElemOffs),
                    zstdgpu_FseElem_Symbol(fseElemMLen),
                    llen, offs, mlen, false
                );
                offs = zstdgpu_UpdatePreviousAndRecomputeIncoming(offset1, offset2, offset3, offs, llen);

                totalMLen += mlen;

                const uint32_t seqIdxInBatch = seqIdx - seqIdxBatchBeg;

                //
                const uint32_t seqIdxInCache = (seqIdxInBatch & ~kStoreCacheBankMask) + ((seqIdxInBatch + seqStreamIdxInGroup) & kStoreCacheBankMask);
                zstdgpu_LdsStoreU32(GS_LLenCache + storeCacheThreadOffset + seqIdxInCache, llen);
                zstdgpu_LdsStoreU32(GS_MLenCache + storeCacheThreadOffset + seqIdxInCache, mlen);
                zstdgpu_LdsStoreU32(GS_OffsCache + storeCacheThreadOffset + seqIdxInCache, offs);

                if (++seqIdx < seqIdxEnd)
                {
                    zstdgpu_ReadExtraBitsAndUpdateState(bitBuffer, fseElemLLen, fseElemOffs, fseElemMLen, stateLLen, stateOffs, stateMLen);
                }
            }

            // Cooperative flush phase: all threads flush each stream's LDS cache to UAV memory
            uint32_t i = waveStreamBase;

            ZSTDGPU_LOOP for (; i < waveStreamEnd; ++i)
            {
                const uint32_t seqCntInBatch = WaveReadLaneAt(seqIdxBatchEnd - seqIdxBatchBeg, i - waveStreamBase);
                const uint32_t dstSeqIdx = WaveReadLaneAt(seqIdxBatchBeg, i - waveStreamBase);

                ZSTDGPU_FOR_WORK_ITEMS(seqIdxToStore, seqCntInBatch, WaveGetLaneIndex(), laneCnt)
                {
                    // Inverse swizzle to read back correct data
                    const uint32_t seqIdxInCache = (seqIdxToStore & ~kStoreCacheBankMask) + ((seqIdxToStore + i) & kStoreCacheBankMask);
                    const uint32_t srcOffset = ZSTDGPU_INTENDED_MUL32(i * cacheDwordsPerStream) + seqIdxInCache;

                    const uint32_t llen = zstdgpu_LdsLoadU32(GS_LLenCache + srcOffset);
                    const uint32_t mlen = zstdgpu_LdsLoadU32(GS_MLenCache + srcOffset);
                    const uint32_t offs = zstdgpu_LdsLoadU32(GS_OffsCache + srcOffset);

                    srt.inoutDecompressedLiterals_Seqs[zstdgpu_SeqRecordDword0(srt.ArenaTopDwords, dstSeqIdx + seqIdxToStore)] = zstdgpu_SeqPackDword0(llen, mlen);
                    srt.inoutDecompressedLiterals_Seqs[zstdgpu_SeqRecordDword1(srt.ArenaTopDwords, dstSeqIdx + seqIdxToStore)] = zstdgpu_SeqPackDword1(mlen, offs);
                }
            }
        }
        while (WaveActiveAnyTrue(seqIdx < seqIdxEnd));
    }

    if (seqStreamActive)
    {
        // NOTE(pamartis): update block size adding `totalMLen` bytes on top
        srt.inoutBlockSizePrefix[seqRef.blockId] = totalMLen + literalSize;

        srt.inoutPerSeqStreamFinalOffset1[seqStreamIdx] = offset1;
        srt.inoutPerSeqStreamFinalOffset2[seqStreamIdx] = offset2;
        srt.inoutPerSeqStreamFinalOffset3[seqStreamIdx] = offset3;
    }

#if kzstdgpu_DecompressSequences_FseArena
    // Release the slot once every thread is done reading the group's tables.
    AllMemoryBarrierWithGroupSync();
    if (threadId == 0)
        InterlockedAnd(srt.inoutFseArena[arenaSlot >> 5u], ~(1u << (arenaSlot & 31u)));
#endif

    #undef ZSTDGPU_FSE_TABLE_ELEM
    #undef ZSTDGPU_FSE_TABLE_INDEX
    #undef ZSTDGPU_BACKWARD_BITBUF
    //ZSTDGPU_ASSERT(bitBuffer.hadlastrefill && bitBuffer.bitcnt == 0);
}
ZSTDGPU_WARN_POP_MSVC()

#ifdef kzstdgpu_DecompressSequences_LdsStoreCache_DwCount_UNDEF
#undef kzstdgpu_DecompressSequences_LdsStoreCache_DwCount_UNDEF
#undef kzstdgpu_DecompressSequences_LdsStoreCache_DwCount
#endif

#ifdef kzstdgpu_DecompressSequences_StreamsPerTG_UNDEF
#undef kzstdgpu_DecompressSequences_StreamsPerTG_UNDEF
#undef kzstdgpu_DecompressSequences_StreamsPerTG
#endif

#ifdef kzstdgpu_DecompressSequences_ThreadsPerStream_UNDEF
#undef kzstdgpu_DecompressSequences_ThreadsPerStream_UNDEF
#undef kzstdgpu_DecompressSequences_ThreadsPerStream
#endif

#ifdef kzstdgpu_DecompressSequences_FseArena_UNDEF
#undef kzstdgpu_DecompressSequences_FseArena_UNDEF
#undef kzstdgpu_DecompressSequences_FseArena
#endif

static void zstdgpu_ShaderEntry_FinaliseSequenceOffsets(ZSTDGPU_PARAM_INOUT(zstdgpu_FinaliseSequenceOffsets_SRT) srt, uint32_t threadId)
{
    const uint32_t seqIdx = threadId;
    const uint32_t seqCnt = srt.inCounters[0].Seq_Streams_DecodedItems;
    const uint32_t frameCnt = srt.inCounters[0].Frames;
    if (seqIdx >= seqCnt)
        return;

    const uint32_t offsDword = zstdgpu_SeqRecordDword1(srt.ArenaTopDwords, seqIdx);
    uint32_t packed = srt.inoutDecompressedLiterals_Seqs[offsDword];
    uint32_t offset = zstdgpu_SeqUnpackOffs(packed);

    // NOTE(pamartis): during "Sequence Decoding" we encode offsets so that they are either:
    //      - actual relative offsets (offset "N" means "-N" bytes relative to the current position in the output stream) with extra "+3" encoding.
    //      - "repeat" offsets relative to previous block's last sequence (not relative to previous sequence as original) minus some number of bytes
    //        accumulated due to "-1" bytes encoding when literal length is zero
    // so here we check if they are actually "repeat" offsets relative to previous block's last sequence
    if (zstdgpu_DecodeSeqRepeatOffsetEncoded(offset) > 0)
    {
        const uint32_t seqStreamCnt = srt.inCounters[0].Seq_Streams;
        const uint32_t seqStreamIdx = zstdgpu_BinarySearch(srt.inPerSeqStreamSeqStart, 0, seqStreamCnt, seqIdx);
        const uint32_t blockIdx     = srt.inSeqStreamToBlockId[seqStreamIdx];
        const uint32_t frameIdx     = zstdgpu_BinarySearch(srt.inPerFrameBlockCountAll, 0, frameCnt, blockIdx);
        const uint32_t seqStreamIdxFirstInFrame = srt.inPerFrameSeqStreamMinIdx[frameIdx];

        // NOTE(pamartis): initialise offsets to "default" values with offset
        uint32_t offset1 = 1u + 3u;
        uint32_t offset2 = 4u + 3u;
        uint32_t offset3 = 8u + 3u;
        ZSTDGPU_BRANCH if (seqStreamIdxFirstInFrame != seqStreamIdx)
        {
            const uint32_t prevSeqStreamIdx = seqStreamIdx - 1u;
            offset1 = srt.inPerSeqStreamFinalOffset1[prevSeqStreamIdx];
            offset2 = srt.inPerSeqStreamFinalOffset2[prevSeqStreamIdx];
            offset3 = srt.inPerSeqStreamFinalOffset3[prevSeqStreamIdx];
        }
        else
        {
            // Resuming mid-frame: the frame's starting offsets are those the previous request ended with,
            // not zstd's defaults. Zero means "frame not started", so the defaults still apply.
            const uint32_t resume1 = srt.inoutFrameResumeState[zstdgpu_FrameResumeOffset1(frameIdx)];
            ZSTDGPU_BRANCH if (0u != resume1)
            {
                offset1 = resume1;
                offset2 = srt.inoutFrameResumeState[zstdgpu_FrameResumeOffset2(frameIdx)];
                offset3 = srt.inoutFrameResumeState[zstdgpu_FrameResumeOffset3(frameIdx)];
            }
        }
        offset = zstdgpu_DecodeSeqRepeatOffsetAndApplyPreviousOffsets(offset, offset1, offset2, offset3);
    }
    offset -= 3u;
    // Masked write-back: the top two bits of this dword carry the match length, so plain
    // whole-dword arithmetic here would silently corrupt it.
    srt.inoutDecompressedLiterals_Seqs[offsDword] = zstdgpu_SeqReplaceOffs(packed, offset);
}

/**
 *  Writes a partial decode's resume record for the request's last frame (one thread).
 *
 *  The window was chosen from lower bounds before any block was decoded, so it can run past the limit.
 *  Now the real sizes are known: the next request resumes at the first block that starts at or past the
 *  limit. The block before it, which crosses the limit, has been written whole, so the next request starts
 *  at that block's end -- possibly ahead of where the caller planned, which is harmless because the caller
 *  sizes every request as if that extra output had not been written.
 *
 *  The record also carries the repeat offsets on entry to the next block and the last block of each entropy
 *  table type before it, whose tables the next block may reuse.
 *
 *  A window that ends short of the limit before the frame ends ran out of block slots, or stopped where its
 *  largest possible output would take the request past `kzstdgpu_MaxRequestUncompressedByteSize`; the frame
 *  then reports `kzstdgpu_FrameStatus_BlockCountExceeded` and the record is cleared, rather than resuming from
 *  a position the caller did not plan for.
 */
static void zstdgpu_ShaderEntry_WriteFrameResume(ZSTDGPU_PARAM_INOUT(zstdgpu_WriteFrameResume_SRT) srt, uint32_t threadId)
{
    if (0 != threadId || 0 == srt.frameCount)
        return;

    const uint32_t frameIdx = srt.frameCount - 1u;
    const uint32_t isResumed = (0 != (srt.partialFlags & kzstdgpu_PartialDecodeFlag_ResumeFirstFrame) && 0u == frameIdx) ? 1u : 0u;

    // A resumed frame whose record is not valid for this request was already finished, or the request that wrote
    // the record did not complete; nothing of it was decoded.
    if (0 != isResumed && (0 == srt.resumeTag || srt.resumeTag != srt.inoutPartialDecodeState[kzstdgpu_ResumeRecord_Valid]))
    {
        srt.inoutPartialDecodeState[kzstdgpu_ResumeRecord_Valid] = 0u;
        return;
    }

    // A frame the frame parser rejected (not a zstd frame, an unsupported header, or the request-size limit) has
    // no position to resume from. A count check never gets here: it skips this pass along with the rest of stage 2.
    const uint32_t callerFrameIdx = srt.frameBase + frameIdx;
    if (kzstdgpu_FrameStatus_Success != srt.inoutFrameStatus[callerFrameIdx])
    {
        srt.inoutPartialDecodeState[kzstdgpu_ResumeRecord_Valid] = 0u;
        return;
    }

    const uint32_t blockCount = srt.inCounters[0].Blocks_RAW
                              + srt.inCounters[0].Blocks_RLE
                              + srt.inCounters[0].Blocks_CMP;

    const uint32_t windowStart      = srt.inoutPartialDecodeState[kzstdgpu_PartialDecode_WindowStart];
    const uint32_t entropyOnlyCount = srt.inoutPartialDecodeState[kzstdgpu_PartialDecode_EntropyOnlyCount];

    // The frame's blocks are `[firstBlockIdx, blockCount)`: its re-parsed table-defining blocks first, then
    // its window in ordinal order.
    const uint32_t firstBlockIdx  = srt.inPerFrameBlockCountAll[frameIdx];
    const uint32_t windowBlockIdx = firstBlockIdx + entropyOnlyCount;
    const uint32_t prefixBase     = (firstBlockIdx > 0u) ? srt.inBlockSizePrefix[firstBlockIdx - 1u] : 0u;
    const uint32_t cursorStart    = srt.inoutFrameResumeState[zstdgpu_FrameResumeOutputCursor(frameIdx)];
    const uint32_t limit          = srt.lastFrameLimit;

    uint32_t nextBlockIdx = blockCount;
    uint32_t nextCursor = cursorStart + ((blockCount > firstBlockIdx) ? srt.inBlockSizePrefix[blockCount - 1u] - prefixBase : 0u);
    for (uint32_t blockIdx = windowBlockIdx; blockIdx < blockCount; ++blockIdx)
    {
        const uint32_t blockStart = cursorStart + ((blockIdx > 0u) ? srt.inBlockSizePrefix[blockIdx - 1u] : 0u) - prefixBase;
        if (blockStart >= limit)
        {
            nextBlockIdx = blockIdx;
            nextCursor = blockStart;
            break;
        }
    }

    // No block starts at or past the limit. If the window took the frame's last block, the frame is complete --
    // even when its blocks produce fewer bytes than its header declares, which a whole-frame decode accepts too.
    // Otherwise the window stopped short: exactly at the limit (resume after it), or before it because the
    // request ran out of block slots or reached the request-size limit.
    const uint32_t frameSize = srt.inUnCompressedFramesRefs[callerFrameIdx].size;
    if (nextBlockIdx == blockCount)
    {
        const uint32_t frameComplete = (0 != srt.inoutPartialDecodeState[kzstdgpu_PartialDecode_WindowReachesEnd] || nextCursor >= frameSize) ? 1u : 0u;
        if (0 == frameComplete && nextCursor < limit && kzstdgpu_FrameStatus_Success == srt.inoutFrameStatus[callerFrameIdx])
        {
            srt.inoutFrameStatus[callerFrameIdx] = kzstdgpu_FrameStatus_BlockCountExceeded;
        }
        if (0 != frameComplete || nextCursor < limit)
        {
            srt.inoutPartialDecodeState[kzstdgpu_ResumeRecord_Valid] = 0u;
            return;
        }
    }

    // Repeat offsets on entry to the next block: those left by the last sequence stream before it, or the
    // ones this request started from when no block before it had sequences.
    uint32_t offset1 = srt.inoutFrameResumeState[zstdgpu_FrameResumeOffset1(frameIdx)];
    uint32_t offset2 = srt.inoutFrameResumeState[zstdgpu_FrameResumeOffset2(frameIdx)];
    uint32_t offset3 = srt.inoutFrameResumeState[zstdgpu_FrameResumeOffset3(frameIdx)];
    const uint32_t seqStreamMin = srt.inPerFrameSeqStreamMinIdx[frameIdx];
    ZSTDGPU_BRANCH if (~0u != seqStreamMin)
    {
        const uint32_t seqStreamMax = srt.inPerFrameSeqStreamMaxIdx[frameIdx];
        for (uint32_t s = seqStreamMax + 1u; s > seqStreamMin; --s)
        {
            if (srt.inSeqStreamToBlockId[s - 1u] < nextBlockIdx)
            {
                offset1 = srt.inPerSeqStreamFinalOffset1[s - 1u];
                offset2 = srt.inPerSeqStreamFinalOffset2[s - 1u];
                offset3 = srt.inPerSeqStreamFinalOffset3[s - 1u];
                break;
            }
        }
    }

    // The last block of each table type before the next block, carried forward when the window held none.
    uint32_t defHuf  = (0 != isResumed) ? srt.inoutPartialDecodeState[kzstdgpu_ResumeRecord_DefHuf]  : ~0u;
    uint32_t defLLen = (0 != isResumed) ? srt.inoutPartialDecodeState[kzstdgpu_ResumeRecord_DefLLen] : ~0u;
    uint32_t defOffs = (0 != isResumed) ? srt.inoutPartialDecodeState[kzstdgpu_ResumeRecord_DefOffs] : ~0u;
    uint32_t defMLen = (0 != isResumed) ? srt.inoutPartialDecodeState[kzstdgpu_ResumeRecord_DefMLen] : ~0u;
    const uint32_t cmpBlockEnd = srt.inCounters[0].Blocks_CMP;
    for (uint32_t cmpBlockIdx = srt.inPerFrameBlockCountCMP[frameIdx] + entropyOnlyCount; cmpBlockIdx < cmpBlockEnd; ++cmpBlockIdx)
    {
        const uint32_t blockIdx = srt.inGlobalBlockIndexPerCmpBlock[cmpBlockIdx];
        if (blockIdx >= nextBlockIdx)
            break;
        const uint32_t ordinal = windowStart + (blockIdx - windowBlockIdx);
        const uint32_t defs = srt.inBlockTableDefs[cmpBlockIdx];
        defHuf  = (0 != (defs & kzstdgpu_BlockTableDef_Huf))  ? ordinal : defHuf;
        defLLen = (0 != (defs & kzstdgpu_BlockTableDef_LLen)) ? ordinal : defLLen;
        defOffs = (0 != (defs & kzstdgpu_BlockTableDef_Offs)) ? ordinal : defOffs;
        defMLen = (0 != (defs & kzstdgpu_BlockTableDef_MLen)) ? ordinal : defMLen;
    }

    srt.inoutPartialDecodeState[kzstdgpu_ResumeRecord_Valid]       = srt.resumeTagNext;
    srt.inoutPartialDecodeState[kzstdgpu_ResumeRecord_NextOrdinal] = windowStart + (nextBlockIdx - windowBlockIdx);
    srt.inoutPartialDecodeState[kzstdgpu_ResumeRecord_Offset1]     = offset1;
    srt.inoutPartialDecodeState[kzstdgpu_ResumeRecord_Offset2]     = offset2;
    srt.inoutPartialDecodeState[kzstdgpu_ResumeRecord_Offset3]     = offset3;
    srt.inoutPartialDecodeState[kzstdgpu_ResumeRecord_Cursor]      = nextCursor;
    srt.inoutPartialDecodeState[kzstdgpu_ResumeRecord_DefHuf]      = defHuf;
    srt.inoutPartialDecodeState[kzstdgpu_ResumeRecord_DefLLen]     = defLLen;
    srt.inoutPartialDecodeState[kzstdgpu_ResumeRecord_DefOffs]     = defOffs;
    srt.inoutPartialDecodeState[kzstdgpu_ResumeRecord_DefMLen]     = defMLen;
}

struct zstdgpu_Sequence
{
    uint32_t mlen;
    uint32_t llen;
    uint32_t offs;
};

static zstdgpu_Sequence zstdgpu_LoadSequence(ZSTDGPU_PARAM_INOUT(zstdgpu_ExecuteSequences_SRT) srt, uint32_t seqIdx)
{
    zstdgpu_Sequence seq;
    const uint32_t d0 = srt.inDecompressedLiterals_Seqs[zstdgpu_SeqRecordDword0(srt.ArenaTopDwords, seqIdx)];
    const uint32_t d1 = srt.inDecompressedLiterals_Seqs[zstdgpu_SeqRecordDword1(srt.ArenaTopDwords, seqIdx)];
    seq.mlen = zstdgpu_SeqUnpackMLen(d0, d1);
    seq.llen = zstdgpu_SeqUnpackLLen(d0);
    seq.offs = zstdgpu_SeqUnpackOffs(d1);
    return seq;
}

static void zstdgpu_MemSet(ZSTDGPU_RW_TYPED_BUFFER(uint32_t, uint8_t) dstData,
                           ZSTDGPU_PARAM_INOUT(uint32_t) dstOfs,
                           uint32_t srcSym,
                           uint32_t srcCnt,
                           uint32_t dstEnd //< NOTE(pamartis): this one is passed for safety clamp, could be ignored
                           )
{
    uint32_t dstI = dstOfs + WaveGetLaneIndex();

    dstOfs += srcCnt;
    dstEnd = zstdgpu_MinU32(dstEnd, dstOfs);

    ZSTDGPU_LOOP for (; dstI < dstEnd; dstI += WaveGetLaneCount())
    {
        zstdgpu_TypedStoreU8(dstData, dstI, srcSym);
    }
}

static void zstdgpu_MemCpy_DstSrc(ZSTDGPU_RW_TYPED_BUFFER(uint32_t, uint8_t) dstData,
                                  ZSTDGPU_PARAM_INOUT(uint32_t) dstOfs,
                                  ZSTDGPU_RO_TYPED_BUFFER(uint32_t, uint8_t) srcData,
                                  ZSTDGPU_PARAM_INOUT(uint32_t) srcOfs,
                                  uint32_t srcCnt,
                                  uint32_t dstEnd //< NOTE(pamartis): this one is passed for safety clamp, could be ignored
                                  )
{
    uint32_t dstI = dstOfs + WaveGetLaneIndex();
    uint32_t srcI = srcOfs + WaveGetLaneIndex();

    dstOfs += srcCnt;
    srcOfs += srcCnt;
    dstEnd = zstdgpu_MinU32(dstEnd, dstOfs);

    ZSTDGPU_LOOP for (; dstI < dstEnd; dstI += WaveGetLaneCount(), srcI += WaveGetLaneCount())
    {
        zstdgpu_TypedStoreU8(dstData, dstI, srcData[srcI]);
    }
}

static void zstdgpu_MatchCopy(ZSTDGPU_RW_TYPED_BUFFER(uint32_t, uint8_t) dstData,
                              ZSTDGPU_PARAM_INOUT(uint32_t) dstOfs,
                              zstdgpu_Sequence seq,
                              uint32_t dstEnd  //< NOTE(pamartis): this one is passed for safety clamp, could be ignored
                              )
{
    const uint32_t laneCount = WaveGetLaneCount();
    const uint32_t laneId = WaveGetLaneIndex();

    // When either path could handle the match copy, prefer this one since there is no modulo.
    ZSTDGPU_BRANCH if (seq.offs >= zstdgpu_MinU32(laneCount, seq.mlen))
    {
        uint32_t dstI = dstOfs + laneId;
        dstOfs += seq.mlen;
        dstEnd = zstdgpu_MinU32(dstEnd, dstOfs); //< NOTE(pamartis): could skip min

        ZSTDGPU_LOOP for (; dstI < dstEnd; dstI += laneCount)
        {
            zstdgpu_TypedStoreU8(dstData, dstI, dstData[dstI - seq.offs]);
        }
    }
    else // 'seq.offs < seq.mlen && seq.offs < laneCount':
    {
        uint32_t srcSym = 0;
        ZSTDGPU_BRANCH if (laneId < seq.offs)
        {
            srcSym = dstData[dstOfs + laneId - seq.offs];
        }

        const uint32_t copyLen = zstdgpu_MinU32(dstEnd - dstOfs, seq.mlen); //< NOTE(pamartis): could skip min

        // NOTE(jweinste): It is undefined what is returned upon reading from an inactive lane via WaveReadLaneAt()
        // (most current drivers seem to yield 0 for this case).
        // Hence, we must place the loop exit/break carefully.
        //
        // Consider this example:
        //      "ABC", offs=3, mlen=9 // initial data
        //      "ABCABCABCABC"        // expected output
        //
        //      Say WaveSize = 4:
        //          Store 0: stores ABCA = swizzle(ABC, {0,1,2,0}).
        //          Store 1: stores BCAB = swizzle(ABC, {1,2,0,1}).
        //          Store 2: only lane 0 can be active for the store, but the element it wants (C) is in lane 2.
        for (uint32_t copyId = laneId; /* mid-break in the loop */; copyId += laneCount)
        {
            //< NOTE(pamartis): We could replace 'mod' operation by Lemire'19 approach and precomputing up to 128 constants..
            const uint32_t swizzled = WaveReadLaneAt(srcSym, copyId % seq.offs);
            // Deactivate lanes only after doing WaveReadLaneAt.
            if (copyId >= copyLen)
            {
                break;
            }
            zstdgpu_TypedStoreU8(dstData, dstOfs + copyId, swizzled);
        }
        dstOfs += copyLen;
    }
}

static void zstdgpu_ExecuteSequence_FusedCopy(ZSTDGPU_RW_TYPED_BUFFER(uint32_t, uint8_t) dstData,
                                              ZSTDGPU_PARAM_INOUT(uint32_t) dstOfs,
                                              ZSTDGPU_RO_TYPED_BUFFER(uint32_t, uint8_t) litBuf,
                                              ZSTDGPU_PARAM_INOUT(uint32_t) litOfs,
                                              zstdgpu_Sequence seq,
                                              uint32_t dstEnd)
{
    const uint32_t laneId = WaveGetLaneIndex();
    const uint32_t laneCount = WaveGetLaneCount();
    const uint32_t total = seq.llen + seq.mlen;

    // Fast path: fused literal and match copy when the sequence fits within the wave.
    ZSTDGPU_BRANCH if (seq.offs >= total && total <= laneCount && dstOfs + total <= dstEnd)
    {
        ZSTDGPU_BRANCH if (laneId < total)
        {
            // Load both literal and match values unconditionally, then select based on laneId to keep control flow wave-uniform.
            // Hot path is bound by dependent-store latency rather than loads.
            const uint32_t litVal   = litBuf[litOfs + laneId];
            const uint32_t matchVal = dstData[dstOfs + laneId - seq.offs];
            const uint32_t value    = (laneId < seq.llen) ? litVal : matchVal;
            zstdgpu_TypedStoreU8(dstData, dstOfs + laneId, value);
        }
        dstOfs += total;
        litOfs += seq.llen;
    }
    else
    {
        // Fall back to separate literal and match copies when the fused copy conditions are not met.
        zstdgpu_MemCpy_DstSrc(dstData, dstOfs, litBuf, litOfs, seq.llen, dstEnd);
        zstdgpu_MatchCopy(dstData, dstOfs, seq, dstEnd);
    }
}

static void zstdgpu_ExecuteSequencePair_FusedCopy(ZSTDGPU_RW_TYPED_BUFFER(uint32_t, uint8_t) dstData,
                                                  ZSTDGPU_PARAM_INOUT(uint32_t) dstOfs,
                                                  ZSTDGPU_RO_TYPED_BUFFER(uint32_t, uint8_t) litBuf,
                                                  ZSTDGPU_PARAM_INOUT(uint32_t) litOfs,
                                                  zstdgpu_Sequence seq0,
                                                  zstdgpu_Sequence seq1,
                                                  uint32_t dstEnd)
{
    const uint32_t laneId = WaveGetLaneIndex();
    const uint32_t laneCount = WaveGetLaneCount();
    const uint32_t total0 = seq0.llen + seq0.mlen;
    const uint32_t total1 = seq1.llen + seq1.mlen;
    const uint32_t combined = total0 + total1;

    // NOTE: This function is a specialized version of zstdgpu_ExecuteSequence_FusedCopy that works on a pair of sequences

    // Fast path: attempt to coalesce the two sequences into a single wave-cooperative store.
    ZSTDGPU_BRANCH if (combined <= laneCount
                       && seq0.offs >= total0
                       && seq1.offs >= combined
                       && dstOfs + combined <= dstEnd)
    {
        ZSTDGPU_BRANCH if (laneId < combined)
        {
            const bool     inSeq0 = laneId < total0;
            const uint32_t local  = inSeq0 ? laneId : (laneId - total0);
            const uint32_t llenL  = inSeq0 ? seq0.llen : seq1.llen;
            const uint32_t litIdx   = inSeq0 ? (litOfs + laneId) : (litOfs + seq0.llen + local);
            const uint32_t off      = inSeq0 ? seq0.offs : seq1.offs;
            const uint32_t litVal   = litBuf[litIdx];
            const uint32_t matchVal = dstData[dstOfs + laneId - off];
            const uint32_t value    = (local < llenL) ? litVal : matchVal;
            zstdgpu_TypedStoreU8(dstData, dstOfs + laneId, value);
        }
        dstOfs += combined;
        litOfs += seq0.llen + seq1.llen;
    }
    // Second tier: attempt to coalesce the two sequences into a single wave-cooperative store when the combined span is up to twice the lane count.
    else if (combined <= (laneCount << 1u)
             && seq0.offs >= total0
             && seq1.offs >= combined
             && dstOfs + combined <= dstEnd)
    {
        ZSTDGPU_LOOP for (uint32_t b = laneId; b < combined; b += laneCount)
        {
            const bool     inSeq0 = b < total0;
            const uint32_t local  = inSeq0 ? b : (b - total0);
            const uint32_t llenL  = inSeq0 ? seq0.llen : seq1.llen;
            const uint32_t litIdx = inSeq0 ? (litOfs + b) : (litOfs + seq0.llen + local);
            const uint32_t off    = inSeq0 ? seq0.offs : seq1.offs;
            const uint32_t litVal   = litBuf[litIdx];
            const uint32_t matchVal = dstData[dstOfs + b - off];
            const uint32_t value    = (local < llenL) ? litVal : matchVal;
            zstdgpu_TypedStoreU8(dstData, dstOfs + b, value);
        }
        dstOfs += combined;
        litOfs += seq0.llen + seq1.llen;
    }
    else
    {
        // Fallback to separate fused copies for each sequence. This path is taken when the combined
        // sequence cannot be safely coalesced into a single wave-cooperative store.
        zstdgpu_ExecuteSequence_FusedCopy(dstData, dstOfs, litBuf, litOfs, seq0, dstEnd);
        zstdgpu_ExecuteSequence_FusedCopy(dstData, dstOfs, litBuf, litOfs, seq1, dstEnd);
    }
}

/**
 *  NOTE(pamartis): This function exists solely to allow calling the same code and passing different 'litBuf'
 *                  from different condition:
 *
 *      if (conditionA)
 *      {
 *          function( bufferA );
 *      }
 *      else if (conditionB)
 *      {
 *          function( bufferB );
 *      }
 *
 *  because HLSL doesn't allow to create temporal reference to global resource and produces:
 *      'error G96E47425: local resource not guaranteed to map to unique global resource'
 *      as of (dxcompiler.dll: 1.9 - 1.8.2505.32 (b106a961d); dxil.dll: 1.9(1.8.2505.32))
 *
 *  when trying to write the code like this:
 *
 *      if (conditionA || conditionB)
 *      {
 *          function( WaveReadLaneFirst(conditionA) != 0 ? bufferA : bufferB );
 *      }
 */
static void zstdgpu_ExecuteSequences_Lit(ZSTDGPU_PARAM_INOUT(zstdgpu_ExecuteSequences_SRT) srt,
                                         ZSTDGPU_RO_TYPED_BUFFER(uint32_t, uint8_t) litBuf,
                                         uint32_t litOfs,
                                         uint32_t litEnd,
                                         uint32_t dstOfs,
                                         uint32_t dstEnd,
                                         uint32_t seqIdx,
                                         uint32_t seqEnd)
{
    ZSTDGPU_BRANCH if (seqIdx < seqEnd)
    {
        // NOTE(pamartis): these are still uniform variables HLSL has no way of enforcing....
        // One wave runs a frame's sequences serially, so per-sequence uniform loads would expose their latency on every
        // cache line. Instead each lane loads one record of a wave-wide batch (one coalesced load), the loop broadcasts them,
        // and the next batch is loaded while the current one executes. Clamped indices keep loads in range without branches.
        const uint32_t laneCnt = WaveGetLaneCount();
        const uint32_t laneIdx = WaveGetLaneIndex();
        const uint32_t lastSeqIdx = seqEnd - 1u;

        uint32_t d0 = srt.inDecompressedLiterals_Seqs[zstdgpu_SeqRecordDword0(srt.ArenaTopDwords, zstdgpu_MinU32(seqIdx + laneIdx, lastSeqIdx))];
        uint32_t d1 = srt.inDecompressedLiterals_Seqs[zstdgpu_SeqRecordDword1(srt.ArenaTopDwords, zstdgpu_MinU32(seqIdx + laneIdx, lastSeqIdx))];

        ZSTDGPU_LOOP for (; seqIdx < seqEnd; seqIdx += laneCnt)
        {
            const uint32_t nextIdx = zstdgpu_MinU32(seqIdx + laneCnt + laneIdx, lastSeqIdx);
            const uint32_t n0 = srt.inDecompressedLiterals_Seqs[zstdgpu_SeqRecordDword0(srt.ArenaTopDwords, nextIdx)];
            const uint32_t n1 = srt.inDecompressedLiterals_Seqs[zstdgpu_SeqRecordDword1(srt.ArenaTopDwords, nextIdx)];

            const uint32_t batchCnt = zstdgpu_MinU32(seqEnd - seqIdx, laneCnt);
            uint32_t k = 0;

            // NOTE: Process 2 sequences at a time to optimize execution.  Execution is not VGPR limited.
            // Sequence k's match copy and k+1's literal copy are independent: different source buffers, non-overlapping destinations.
            ZSTDGPU_LOOP for (; k + 1u < batchCnt; k += 2u)
            {
                const uint32_t a0 = WaveReadLaneAt(d0, k);
                const uint32_t a1 = WaveReadLaneAt(d1, k);
                const uint32_t b0 = WaveReadLaneAt(d0, k + 1u);
                const uint32_t b1 = WaveReadLaneAt(d1, k + 1u);
                zstdgpu_Sequence seq0, seq1;
                seq0.llen = zstdgpu_SeqUnpackLLen(a0);
                seq0.mlen = zstdgpu_SeqUnpackMLen(a0, a1);
                seq0.offs = zstdgpu_SeqUnpackOffs(a1);
                seq1.llen = zstdgpu_SeqUnpackLLen(b0);
                seq1.mlen = zstdgpu_SeqUnpackMLen(b0, b1);
                seq1.offs = zstdgpu_SeqUnpackOffs(b1);
                zstdgpu_ExecuteSequencePair_FusedCopy(srt.inoutUnCompressedFramesData, dstOfs, litBuf, litOfs, seq0, seq1, dstEnd);
            }

            // Tail: only the final batch can hold an odd count, since the wave width is even.
            ZSTDGPU_BRANCH if (k < batchCnt)
            {
                const uint32_t a0 = WaveReadLaneAt(d0, k);
                const uint32_t a1 = WaveReadLaneAt(d1, k);
                zstdgpu_Sequence seq;
                seq.llen = zstdgpu_SeqUnpackLLen(a0);
                seq.mlen = zstdgpu_SeqUnpackMLen(a0, a1);
                seq.offs = zstdgpu_SeqUnpackOffs(a1);
                zstdgpu_ExecuteSequence_FusedCopy(srt.inoutUnCompressedFramesData, dstOfs, litBuf, litOfs, seq, dstEnd);
            }

            d0 = n0;
            d1 = n1;
        }
    }

    // NOTE(pamartis): copy remaining literals. If there's no sequences, we copy the entire literal block.
    ZSTDGPU_ASSERT(litEnd - litOfs == dstEnd - dstOfs);
    zstdgpu_MemCpy_DstSrc(srt.inoutUnCompressedFramesData, dstOfs, litBuf, litOfs, litEnd - litOfs, dstEnd);
}

static void zstdgpu_ShaderEntry_ExecuteSequences(ZSTDGPU_PARAM_INOUT(zstdgpu_ExecuteSequences_SRT) srt, uint32_t groupId)
{
    const uint32_t seqStreamCnt = srt.inCounters[0].Seq_Streams;

    const uint32_t frameCnt = srt.inCounters[0].Frames;

    // NOTE: ExecuteSequences is dispatched with one threadgroup per frame so groupId is a unique frame index in [0, frameCount).
    const uint32_t frameIdx = groupId;

    if (frameIdx >= frameCnt)
        return;

    const uint32_t cmpBlockBeg = srt.inPerFrameBlockCountCMP[frameIdx];
    const uint32_t cmpBlockEnd = (frameIdx + 1u < frameCnt)
                               ? srt.inPerFrameBlockCountCMP[frameIdx + 1u]
                               : srt.inCounters[0].Blocks_CMP;

    for (uint32_t cmpBlockIdx = cmpBlockBeg; cmpBlockIdx < cmpBlockEnd; ++cmpBlockIdx)
    {
        const uint32_t blockIdx = srt.inGlobalBlockIndexPerCmpBlock[cmpBlockIdx];

        uint32_t blockOfs = 0;
        // NOTE(pamartis): Without `ZSTDGPU_BRANCH`, there's out-of-bounds `ZstdInBlockSizePrefix` access detected by validation layer when
        // DXC used: "Version: dxcompiler.dll: 1.6 - 1.6.2112.16 (e8295973c); dxil.dll: 1.6(101.6.2112.13)"
        ZSTDGPU_BRANCH if (blockIdx > 0)
        {
            blockOfs = srt.inBlockSizePrefix[blockIdx - 1];
        }

        const uint32_t blockSize = srt.inBlockSizePrefix[blockIdx] - blockOfs;
        const uint32_t blockByteBeg = srt.inBlockDestOffs[blockIdx];
        const uint32_t blockByteEnd = blockByteBeg + blockSize;

        // `~0` marks a block past a partial decode's limit; every later block of the frame is past it too.
        // The value is the same for the whole group, so the group leaves the loop together.
        if (~0u == blockByteBeg)
            break;

#if 0
        for (uint32_t blockByteIdx = blockByteBeg + i; blockByteIdx < blockByteEnd; blockByteIdx += maxCopySize)
        {
            srt.inoutUnCompressedFramesData[blockByteIdx] = cmpBlockIdx & 255;
        }

#else
        const zstdgpu_OffsetAndSize literal = srt.inCompressedBlocks[cmpBlockIdx].literal;

        const uint32_t seqStreamIdx = srt.inCompressedBlocks[cmpBlockIdx].seqStreamIndex;

        uint32_t seqOfs = 0;
        uint32_t seqEnd = 0;
        // NOTE(pamartis): BRANCH is used to make sure validation layer doesn't complain about accessing `inPerSeqStreamSeqStart`
        ZSTDGPU_BRANCH if (seqStreamIdx != ~0u)
        {
            // NOTE(pamartis): Because `PerSeqStreamSeqStart` contains a prefix, we load the element corresponding to the current stream
            // to get sequence offset and then load either the offset of the next stream or the total number of sequences.
            // and take the difference to calculate the actual number of sequences.
            seqOfs = srt.inPerSeqStreamSeqStart[seqStreamIdx];

            ZSTDGPU_BRANCH if (seqStreamIdx + 1u == seqStreamCnt)
            {
                seqEnd = srt.inCounters[0].Seq_Streams_DecodedItems;
            }
            else
            {
                seqEnd = srt.inPerSeqStreamSeqStart[seqStreamIdx + 1u];
            }
        }

        const uint32_t litType = WaveReadLaneFirst(zstdgpu_DecodeLitType(literal.size));
        const uint32_t litSize = zstdgpu_DecodeLitSize(literal.size);
        const uint32_t litOffs = literal.offs;

        if (zstdgpu_IsLitTypeCmp(litType))
        {
            zstdgpu_ExecuteSequences_Lit(srt, srt.inDecompressedLiterals, litOffs, litOffs + litSize, blockByteBeg, blockByteEnd, seqOfs, seqEnd);
        }
        else if (zstdgpu_IsLitTypeRaw(litType))
        {
            zstdgpu_ExecuteSequences_Lit(srt, srt.inCompressedData, litOffs, litOffs + litSize, blockByteBeg, blockByteEnd, seqOfs, seqEnd);
        }
        else if (zstdgpu_IsLitTypeRle(litType))
        {
            // NOTE(pamartis): RLE literals contain actual symbol instead of offset, so we set the offsets to zero.
            const uint32_t symbol = litOffs;
            uint32_t blockByteCur = blockByteBeg;
            uint32_t litCur = 0;

            // NOTE(pamartis): LOOP is used to make sure validation layer doesn't complain about accessing `inDecompressedSequence*`
            ZSTDGPU_LOOP for (uint32_t seqIdx = seqOfs; seqIdx < seqEnd; ++seqIdx)
            {
                // NOTE(pamartis): these are still uniform variables HLSL has no way of enforcing....
                zstdgpu_Sequence seq = zstdgpu_LoadSequence(srt, seqIdx);

                zstdgpu_MemSet(srt.inoutUnCompressedFramesData, blockByteCur, symbol, seq.llen, blockByteEnd);
                litCur += seq.llen;
                zstdgpu_MatchCopy(srt.inoutUnCompressedFramesData, blockByteCur, seq, blockByteEnd);
            }

            // NOTE(pamartis): copy remaining literals. If above condtion `seqStreamIdx == ~0u` is true,
            // it means meaning there's no sequences, we copy the entire literal block.
            ZSTDGPU_ASSERT(litSize - litCur == blockByteEnd - blockByteCur);

            zstdgpu_MemSet(srt.inoutUnCompressedFramesData, blockByteCur, symbol, litSize - litCur, blockByteEnd);
        }
#endif

    }
}

#ifdef _MSC_VER
    __pragma(warning(pop))
#endif

#endif // ZSTDGPU_SHADERS_H
