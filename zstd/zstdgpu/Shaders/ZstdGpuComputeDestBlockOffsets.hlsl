/**
 * ZstdGpuComputeDestBlockOffsets.hlsl
 *
 * Computes the absolute destination offset of every uncompressed block.
 *
 * Copyright (c) Microsoft. All rights reserved.
 * This code is licensed under the MIT License (MIT).
 * THIS CODE IS PROVIDED *AS IS* WITHOUT WARRANTY OF
 * ANY KIND, EITHER EXPRESS OR IMPLIED, INCLUDING ANY
 * IMPLIED WARRANTIES OF FITNESS FOR A PARTICULAR
 * PURPOSE, MERCHANTABILITY, OR NON-INFRINGEMENT.
 *
 * Advanced Technology Group (ATG)
 * Author(s):   Pavel Martishevsky (pamartis@microsoft.com)
 */

#include "../zstdgpu_shaders.h"


#include "../srt_headers/ZstdGpuSrt_ComputeDestBlockOffsets.h"

[RootSignature(ZSTDGPU_SRT_RS_ComputeDestBlockOffsets)]
[numthreads(kzstdgpu_TgSizeX_ComputeDestBlockOffset, 1, 1)]
void main(uint2 groupId : SV_GroupId, uint threadId : SV_GroupThreadId)
{
    zstdgpu_ComputeDestBlockOffsets_SRT srt;

    zstdgpu_Srt_Fill(srt);

    const uint32_t blockIdx = zstdgpu_ConvertTo32BitGroupId(groupId, srt.tgOffset) * kzstdgpu_TgSizeX_ComputeDestBlockOffset + threadId;
    if (blockIdx >= srt.workItemCount)
    {
        return;
    }

    const uint32_t frameIdx = zstdgpu_BinarySearch(srt.inPerFrameBlockCountAll, 0, srt.frameCount, blockIdx);
    const uint32_t firstFrameBlockIdx = srt.inPerFrameBlockCountAll[frameIdx];

    uint32_t firstFrameBlockOffset = 0;
    ZSTDGPU_BRANCH if (firstFrameBlockIdx > 0)
    {
        firstFrameBlockOffset = srt.inBlockSizePrefix[firstFrameBlockIdx - 1];
    }

    uint32_t blockOffset = 0;
    ZSTDGPU_BRANCH if (blockIdx > 0)
    {
        blockOffset = srt.inBlockSizePrefix[blockIdx - 1];
    }

    // 64-bit: the offsets are at most 2^30 apart, but a resumed frame's cursor can be anywhere in a 4 GiB frame.
    const uint64_t frameRelativeStart = (uint64_t)srt.inoutFrameResumeState[zstdgpu_FrameResumeOutputCursor(frameIdx)]
                                      + (uint64_t)(blockOffset - firstFrameBlockOffset);

    // A partial decode's last frame writes only up to its limit: the block that crosses the limit is written
    // whole, and the blocks after it -- decoded because the window had to be chosen from lower bounds before
    // their sizes were known -- are not written at all. `~0` tells the writers to skip a block.
    //
    // The request-size check charges the last frame up to the end of the block that crosses the limit, so the
    // offsets of the blocks that are written are exact. A later block's offset may have saturated (see
    // `zstdgpu_GlobalExclusivePrefixSum`), which can only make it smaller than its real offset, but not smaller
    // than the end of that charged part: it is still at or past the limit. The frame's declared size also limits
    // the window, so a frame that decodes to more than it declares never writes past its own output.
    if (frameIdx == srt.partialFrameIndex)
    {
        const uint32_t frameSize = srt.inUnCompressedFramesRefs[srt.frameBase + frameIdx].size;
        if (frameRelativeStart >= (uint64_t)zstdgpu_MinU32(srt.lastFrameLimit, frameSize))
        {
            srt.inoutBlockDestOffs[blockIdx] = ~0u;
            return;
        }
    }

    srt.inoutBlockDestOffs[blockIdx] = srt.inUnCompressedFramesRefs[srt.frameBase + frameIdx].offs + (uint32_t)frameRelativeStart;
}
