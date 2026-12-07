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
 * Contains definitions of various macros, constants, structures and helper functions
 */

#pragma once

#ifndef ZSTDGPU_STRUCTS_H
#define ZSTDGPU_STRUCTS_H

#include "zstdgpu_shared_structs.h"

#ifndef ZSTDGPU_UNUSED
#   ifdef __hlsl_dx_compiler
#       define ZSTDGPU_UNUSED(x) (void)0
#   else
#       define ZSTDGPU_UNUSED(x) (void)(sizeof(x)) /** we prefer sizeof to avoid side effects */
#   endif
#endif

#include "zstdgpu_assert.h"

#ifndef ZSTDGPU_PRAGMA_GNUC
#   if defined(__clang__) || defined(__GNUC__)  || defined(__hlsl_dx_compiler)
#       define ZSTDGPU_PRAGMA_GNUC(x) _Pragma(#x)
#   else
#       define ZSTDGPU_PRAGMA_GNUC(x)
#   endif
#endif /* ZSTDGPU_PRAGMA_GNUC */

#ifndef ZSTDGPU_PRAGMA_MSVC
#   if defined(_MSC_VER)
#       define ZSTDGPU_PRAGMA_MSVC(x) __pragma(x)
#   else
#define ZSTDGPU_PRAGMA_MSVC(x)
#   endif
#endif /* ZSTDGPU_PRAGMA_MSVC */

#ifndef ZSTDGPU_WARN_PUSH_DXC
#   ifdef __hlsl_dx_compiler
#      define ZSTDGPU_WARN_PUSH_DXC()  ZSTDGPU_PRAGMA_GNUC(dxc diagnostic push)
#      define ZSTDGPU_WARN_STOP_DXC(w) ZSTDGPU_PRAGMA_GNUC(dxc diagnostic ignored #w)
#      define ZSTDGPU_WARN_POP_DXC()   ZSTDGPU_PRAGMA_GNUC(dxc diagnostic pop)
#   else
#      define ZSTDGPU_WARN_PUSH_DXC()
#      define ZSTDGPU_WARN_STOP_DXC(w)
#      define ZSTDGPU_WARN_POP_DXC()
#   endif
#endif /* ZSTDGPU_WARN_PUSH_DXC */

#ifndef ZSTDGPU_WARN_DISABLE_DXC
#   define ZSTDGPU_WARN_DISABLE_DXC(w, statement) ZSTDGPU_WARN_PUSH_DXC() ZSTDGPU_WARN_STOP_DXC(w) statement ZSTDGPU_WARN_POP_DXC()
#endif /* ZSTDGPU_WARN_DISABLE_DXC */

#ifndef ZSTDGPU_WARN_PUSH_MSVC
#   ifdef _MSC_VER
#      define ZSTDGPU_WARN_PUSH_MSVC()  ZSTDGPU_PRAGMA_MSVC(warning(push))
#      define ZSTDGPU_WARN_STOP_MSVC(w) ZSTDGPU_PRAGMA_MSVC(warning(disable : w))
#      define ZSTDGPU_WARN_POP_MSVC()   ZSTDGPU_PRAGMA_MSVC(warning(pop))
#   else
#      define ZSTDGPU_WARN_PUSH_MSVC()
#      define ZSTDGPU_WARN_STOP_MSVC(w)
#      define ZSTDGPU_WARN_POP_MSVC()
#   endif
#endif /* ZSTDGPU_WARN_PUSH_MSVC */

#ifndef ZSTDGPU_WARN_DISABLE_MSVC
#   define ZSTDGPU_WARN_DISABLE_MSVC(w, statement) ZSTDGPU_WARN_PUSH_MSVC() ZSTDGPU_WARN_STOP_MSVC(w) statement ZSTDGPU_WARN_POP_MSVC()
#endif /* ZSTDGPU_WARN_DISABLE_MSVC */

#ifndef ZSTDGPU_GLC
#   ifdef __hlsl_dx_compiler
#       define ZSTDGPU_GLC ZSTDGPU_WARN_DISABLE_DXC(-Wignored-attributes, globallycoherent)
#   else
#       define ZSTDGPU_GLC
#   endif
#endif /* ZSTDGPU_GLC */

#ifndef ZSTDGPU_ENUM
#   ifdef _MSC_VER
#       define ZSTDGPU_ENUM(e)          ZSTDGPU_WARN_DISABLE_MSVC(26812, zstdgpu_##e)
#       define ZSTDGPU_ENUM_CONST(ec)   ZSTDGPU_WARN_DISABLE_MSVC(26812, kzstdgpu_##ec)
#   else
#       define ZSTDGPU_ENUM(e)          zstdgpu_##e
#       define ZSTDGPU_ENUM_CONST(ec)   kzstdgpu_##ec
#   endif
#endif /* ZSTDGPU_ENUM */

#ifndef ZSTDGPU_INTENDED_SHIFT
#   ifdef _MSC_VER
#       define ZSTDGPU_INTENDED_SHIFT(e) ZSTDGPU_WARN_DISABLE_MSVC(26450, (e))
#   else
#       define ZSTDGPU_INTENDED_SHIFT(e) (e)
#   endif
#endif /* ZSTDGPU_INTENDED_SHIFT */

#ifndef ZSTDGPU_INTENDED_MUL32
#   ifdef _MSC_VER
#       define ZSTDGPU_INTENDED_MUL32(e) ZSTDGPU_WARN_DISABLE_MSVC(26451, (e))
#   else
#       define ZSTDGPU_INTENDED_MUL32(e) (e)
#   endif
#endif /* ZSTDGPU_INTENDED_MUL32 */

#ifndef ZSTDGPU_RO_BUFFER
#   ifdef __hlsl_dx_compiler
#       define ZSTDGPU_RO_BUFFER(type) StructuredBuffer<type>
#   else
#       define ZSTDGPU_RO_BUFFER(type) const type *
#   endif
#endif

#ifndef ZSTDGPU_RW_BUFFER
#   ifdef __hlsl_dx_compiler
#       define ZSTDGPU_RW_BUFFER(type) RWStructuredBuffer<type>
#   else
#       define ZSTDGPU_RW_BUFFER(type) type *
#   endif
#endif

#ifndef ZSTDGPU_RW_BUFFER_GLC
#   ifdef __hlsl_dx_compiler
#       define ZSTDGPU_RW_BUFFER_GLC(type) ZSTDGPU_GLC RWStructuredBuffer<type>
#   else
#       define ZSTDGPU_RW_BUFFER_GLC(type) type *
#   endif
#endif

#ifndef ZSTDGPU_RO_TYPED_BUFFER
#   ifdef __hlsl_dx_compiler
#       define ZSTDGPU_RO_TYPED_BUFFER(ShaderType, StorageType) Buffer<ShaderType>
#   else
#       define ZSTDGPU_RO_TYPED_BUFFER(ShaderType, StorageType) const StorageType *
#   endif
#endif

#ifndef ZSTDGPU_RW_TYPED_BUFFER
#   ifdef __hlsl_dx_compiler
#       define ZSTDGPU_RW_TYPED_BUFFER(ShaderType, StorageType) RWBuffer<ShaderType>
#   else
#       define ZSTDGPU_RW_TYPED_BUFFER(ShaderType, StorageType) StorageType *
#   endif
#endif

#ifndef ZSTDGPU_RW_TYPED_BUFFER_GLC
#   ifdef __hlsl_dx_compiler
#       define ZSTDGPU_RW_TYPED_BUFFER_GLC(ShaderType, StorageType) ZSTDGPU_GLC RWBuffer<ShaderType>
#   else
#       define ZSTDGPU_RW_TYPED_BUFFER_GLC(ShaderType, StorageType) StorageType *
#   endif
#endif

#ifndef ZSTDGPU_RO_BYTE_BUFFER
#   ifdef __hlsl_dx_compiler
#       define ZSTDGPU_RO_RAW_BUFFER(type) ByteAddressBuffer /* no type, it's opaquue in HLSL side */
#   else
#       define ZSTDGPU_RO_RAW_BUFFER(type) const type *
#   endif
#endif

#ifndef ZSTDGPU_PARAM_IN
#   ifdef __hlsl_dx_compiler
#       define ZSTDGPU_PARAM_IN(type) in type
#   else
#       define ZSTDGPU_PARAM_IN(type) const type &
#   endif
#endif

#ifndef ZSTDGPU_PARAM_INOUT
#   ifdef __hlsl_dx_compiler
#       define ZSTDGPU_PARAM_INOUT(type) inout type
#   else
#       define ZSTDGPU_PARAM_INOUT(type) type &
#   endif
#endif

// Opaque LDS address types: offset on HLSL, pointer on C++.
// Using these instead of raw uint32_t / uint32_t* prevents accidental type
// mismatches when storing intermediate LDS addresses in local variables.
#ifdef __hlsl_dx_compiler
    typedef uint32_t        zstdgpu_lds_uintptr_t;
    typedef uint32_t        zstdgpu_lds_const_uintptr_t;
#else
    typedef uint32_t *      zstdgpu_lds_uintptr_t;
    typedef const uint32_t* zstdgpu_lds_const_uintptr_t;
#endif

#ifndef ZSTDGPU_PARAM_LDS_IN
#   define ZSTDGPU_PARAM_LDS_IN(type) zstdgpu_lds_const_uintptr_t
#endif

#ifndef ZSTDGPU_PARAM_LDS_INOUT
#   define ZSTDGPU_PARAM_LDS_INOUT(type) zstdgpu_lds_uintptr_t
#endif

#ifndef ZSTDGPU_BRANCH
#   ifdef __hlsl_dx_compiler
#      define ZSTDGPU_BRANCH [branch]
#   else
#      define ZSTDGPU_BRANCH
#   endif
#endif

#ifndef ZSTDGPU_FLATTEN
#   ifdef __hlsl_dx_compiler
#      define ZSTDGPU_FLATTEN [flatten]
#   else
#      define ZSTDGPU_FLATTEN
#   endif
#endif

#ifndef ZSTDGPU_LOOP
#   ifdef __hlsl_dx_compiler
#      define ZSTDGPU_LOOP [loop]
#   else
#      define ZSTDGPU_LOOP
#   endif
#endif

static const uint32_t kzstdgpu_MaxCount_ThreadGroupsPerDimensionLog2 = 15;

static const uint32_t kzstdgpu_MaxCount_BlockSizeBits   = 17u;

static const uint32_t kzstdgpu_MaxCount_LiteralBytes    = 1u << kzstdgpu_MaxCount_BlockSizeBits;

static const uint32_t kzstdgpu_MaxCount_HuffmanWeights              = 256;
// Decoded Huffman weights are stored two per byte: a weight never exceeds 12, so it fits in 4 bits. Weight `i`
// of a table is the low nibble of byte `i / 2` when `i` is even and the high nibble when it is odd.
static const uint32_t kzstdgpu_HuffmanWeightBytesPerTable           = kzstdgpu_MaxCount_HuffmanWeights / 2;
#if 1 // ASSUME_11BIT_HUFFMAN_CODES
static const uint32_t kzstdgpu_MaxCount_HuffmanWeightBits           = 11;
#else
static const uint32_t kzstdgpu_MaxCount_HuffmanWeightBits           = 16;
#endif

static const uint32_t kzstdgpu_MaxCount_HuffmanWeightRanks          = kzstdgpu_MaxCount_HuffmanWeightBits + 1;
static const uint32_t kzstdgpu_MaxCount_HuffmanWeightsOneDigitBits  = kzstdgpu_MaxCount_HuffmanWeights / 32;
static const uint32_t kzstdgpu_MaxCount_HuffmanWeightsAllDigitBits  = kzstdgpu_MaxCount_HuffmanWeightsOneDigitBits * 5;

// The largest FSE-probability count of any table type: the size of the
// CompactedPositiveFrqPrefixSumAndSymbols LDS region and of the FSE-arena build
// scratch, and the clamp readers apply to a table's count. The FSE-probability
// buffer itself is laid out with per-type strides (`zstdgpu_FseProbStride`), each
// at most this value, and the FSE-header parser stops a table at its type's stride.
//
// The largest legal zstd FSE alphabet is ML with maxSymbolValue 52 => 53 entries
// (LL 36, OF 32, Huffman-weights <=13), so 64 accepts every legal table.
static const uint32_t kzstdgpu_MaxCount_FseProbs = 64;

static const uint32_t kzstdgpu_MaxCount_FseElems = 512;
static const uint32_t kzstdgpu_MaxCount_FseElemsOneDigitBits = kzstdgpu_MaxCount_FseElems / 32;
static const uint32_t kzstdgpu_MaxCount_FseElemsAllDigitBits = kzstdgpu_MaxCount_FseElemsOneDigitBits * 8;

static const uint32_t kzstdgpu_MinCount_Blocks = 1;
static const uint32_t kzstdgpu_MinCount_UncompressedLitBytes = 16;
static const uint32_t kzstdgpu_MinCount_UncompressedSeqElems = 4;

/**
 *  The zstd minimum match length. Every sequence emits at least this many output bytes, which is
 *  what makes `sequenceCount <= decompressedBytes / kzstdgpu_MinMatchLength` a provable bound
 *  rather than an estimate. See `zstdgpu_OutputSizeToSequenceCount`.
 */
static const uint32_t kzstdgpu_MinMatchLength = 3;

/**
 *  Layout of one decoded sequence record inside the merged literal/sequence arena.
 *
 *  Sequences are stored as interleaved records (AoS) rather than as three parallel arrays (SoA),
 *  and they grow *downwards* from the top of the arena while literals grow upwards from its base.
 *  Both ends are pure functions of indices fixed before either dispatch starts (literal offsets and
 *  the global sequence index both come from prefix sums), so there is no shared allocation cursor
 *  and therefore no ordering dependency between the deliberately-overlapping literal and sequence
 *  dispatches. Safety reduces to the whole-batch bound
 *
 *      litBytes + kzstdgpu_ArenaGuardBytes + sequenceCount * 8  <=  arenaBytes
 *
 *  Growing sequences downwards (rather than literals downwards) is what keeps this cheap: it needs
 *  only the arena top, a constant known at sizing time, whereas the mirror image would need the
 *  total literal size, which is not known when the addresses are computed.
 *
 *  A record is two dwords. The three fields fit in exactly 64 bits, with nothing to spare:
 *
 *      llen  0..131071      17 bits   RFC 8878 maximum literals length
 *      mlen  3..131074      17 bits   biased by -3; the minimum match is 3, so 0..131071
 *      offs  0..0x3fffffff  30 bits   see below -- this is the *encoded* offset, not the resolved one
 *
 *  The offset field is 30 bits rather than the 29 a resolved offset needs (`windowSize <= 2^29 - 1`)
 *  because records first hold the intermediate *encoded* repeat-offset form produced by
 *  `zstdgpu_EncodeSeqRepeatOffset`: bit 29 marks "encoded", bits [28:27] carry the repeat type, and
 *  bits [26:0] are deliberately all ones. `[Finalise Sequence Offsets]` later rewrites the field in
 *  place with the resolved value.
 *
 *  `llen` and `mlen` together need 34 bits, so they cannot share one dword; `mlen` is split. `offs`
 *  is kept wholly within dword 1's low 30 bits so that the in-place offset rewrite stays a
 *  single-dword masked read-modify-write.
 *
 *      dword 0 : [16:0] llen, [31:17] biased mlen bits [14:0]
 *      dword 1 : [29:0] offs, [31:30] biased mlen bits [16:15]
 */
static const uint32_t kzstdgpu_SeqRecordDwordCount = 2;
static const uint32_t kzstdgpu_SeqRecordDword_0    = 0;
static const uint32_t kzstdgpu_SeqRecordDword_1    = 1;

/**
 *  Bias applied to the match length before packing. Every sequence matches at least
 *  `kzstdgpu_MinMatchLength` bytes, so subtracting it brings the 18-bit raw range 3..131074 into the
 *  17 bits actually available. Bias on pack and unbias on unpack, never anywhere else -- consumers
 *  that accumulate match lengths (block-size accounting) must see the true value.
 */
#define kzstdgpu_SeqMLenBias kzstdgpu_MinMatchLength

#define kzstdgpu_SeqMaskLLen 0x0001ffffu
#define kzstdgpu_SeqMaskOffs 0x3fffffffu

/** Pack the two record dwords. `mlen` is the true (unbiased) match length. */
#define zstdgpu_SeqPackDword0(llen, mlen)                                                    \
    (((llen) & kzstdgpu_SeqMaskLLen)                                                         \
     | ((((mlen) - kzstdgpu_SeqMLenBias) & 0x7fffu) << 17u))

#define zstdgpu_SeqPackDword1(mlen, offs)                                                    \
    (((offs) & kzstdgpu_SeqMaskOffs)                                                         \
     | (((((mlen) - kzstdgpu_SeqMLenBias) >> 15u) & 0x3u) << 30u))

/** Unpack. `zstdgpu_SeqUnpackMLen` returns the true (unbiased) match length. */
#define zstdgpu_SeqUnpackLLen(d0)      ((d0) & kzstdgpu_SeqMaskLLen)
#define zstdgpu_SeqUnpackMLen(d0, d1)  (((((d0) >> 17u) & 0x7fffu) | ((((d1) >> 30u) & 0x3u) << 15u)) + kzstdgpu_SeqMLenBias)
#define zstdgpu_SeqUnpackOffs(d1)      ((d1) & kzstdgpu_SeqMaskOffs)

/**
 *  Replace the offset within an already-packed dword 1, preserving the match-length bits that share
 *  it. `[Finalise Sequence Offsets]` resolves offsets by read-modify-writing this field, and plain
 *  whole-dword arithmetic there would silently corrupt `mlen`'s high bits.
 */
#define zstdgpu_SeqReplaceOffs(d1, offs)                                                     \
    (((d1) & ~kzstdgpu_SeqMaskOffs) | ((offs) & kzstdgpu_SeqMaskOffs))

/**
 *  Slack between the top of the literal region and the lowest sequence record.
 *
 *  The wide literal store path writes whole dwords and so overshoots the exact literal byte count.
 *  With separate buffers that overshoot was harmless; in a merged arena it would land on sequence
 *  records, so the arena must always be sized with this guard band included.
 */
static const uint32_t kzstdgpu_ArenaGuardBytes = 64;

/**
 *  Arena bytes needed to hold `litByteCount` literal bytes and `seqElemCount` sequence records.
 *
 *  This is THE definition of arena occupancy. It is used in three places that must agree exactly:
 *  host-side sizing (`zstdgpu_ResourceInfo_Stage_2_InitSize`), the derived arena top
 *  (`zstdgpu_ArenaTopDwords`), and the GPU-side overflow check in `ZstdGpuUpdateDispatchArgs.hlsl`.
 *  Hand-rolling the expression in any one of them is a silent-corruption risk, so all three call
 *  this instead.
 *
 *  The dword alignment of the literal region matters because the same memory is also addressed
 *  through a dword view.
 *
 *  Computed in 64 bits and saturated to UINT32_MAX: exact counts (caller-supplied, or read back
 *  from the GPU) are not bounded by the decompressed size, and a wrapped value would size the
 *  arena far too small on the host and hide the overflow from the GPU-side check. A saturated size
 *  is rejected by the heap ceiling once rounded up to the heap alignment.
 */
static inline uint32_t zstdgpu_ArenaBytesForCounts(uint32_t litByteCount, uint32_t seqElemCount)
{
    const uint64_t litBytes = ((uint64_t)litByteCount + (uint64_t)(sizeof(uint32_t) - 1u)) & ~(uint64_t)(sizeof(uint32_t) - 1u);
    const uint64_t seqBytes = (uint64_t)seqElemCount * (uint64_t)kzstdgpu_SeqRecordDwordCount * (uint64_t)sizeof(uint32_t);
    const uint64_t bytes    = litBytes + (uint64_t)kzstdgpu_ArenaGuardBytes + seqBytes;
    return (bytes > (uint64_t)0xffffffffu) ? 0xffffffffu : (uint32_t)bytes;
}

/**
 *  Dword index of sequence `seqIdx`'s record, measured down from the arena top `arenaTopDwords`.
 *
 *  Both the GPU arena and the CPU reference store use this accessor, each passing its own top. A
 *  run of sequences is therefore still contiguous (record `i` sits directly above record `i + 1`),
 *  which is what lets the validator compare a whole sequence stream with a single `memcmp`.
 */
#define zstdgpu_SeqRecordBase(arenaTopDwords, seqIdx) ((arenaTopDwords) - ((seqIdx) + 1u) * kzstdgpu_SeqRecordDwordCount)

#define zstdgpu_SeqRecordDword0(arenaTopDwords, seqIdx) (zstdgpu_SeqRecordBase(arenaTopDwords, seqIdx) + kzstdgpu_SeqRecordDword_0)
#define zstdgpu_SeqRecordDword1(arenaTopDwords, seqIdx) (zstdgpu_SeqRecordBase(arenaTopDwords, seqIdx) + kzstdgpu_SeqRecordDword_1)

/**
 *  Ceiling on a single stage's scratch allocation. A request above this is reported as an invalid
 *  argument at sizing time -- where the cause is still known -- instead of failing later inside
 *  ID3D12Device::CreateHeap with an uninformative E_INVALIDARG.
 *
 *  The comparison against this is INCLUSIVE, deliberately. `zstdgpu_DecompressedSizeToArenaByteCount`
 *  saturates to 0xffffffff, and a saturated arena rounded up to the 64 KiB heap alignment lands on
 *  exactly this value -- so an exclusive test would let saturation through on the strength of the
 *  other stage buffers happening to push the total over, rather than on the check itself. A stage
 *  genuinely needing the full 4 GiB is already at the documented limit, so rejecting equality costs
 *  nothing real and makes saturation unconditionally rejectable.
 */
static const uint64_t kzstdgpu_MaxScratchHeapByteCount = 4ull * 1024ull * 1024ull * 1024ull;

/**
 *  Arena bytes that provably suffice for ANY content decompressing to `size` bytes.
 *
 *  Per block `litRegen + 3 * nseq <= S`, so over the whole batch `lit + 3 * nseq <= size`. With a
 *  record of `R` bytes, multiplying by `R/3` gives `(R/3) * lit + R * nseq <= (R/3) * size`, and
 *  since `lit >= 0` and `R/3 >= 1` that implies
 *
 *      lit + R * nseq  <=  (R / 3) * size
 *
 *  which is exactly the arena occupancy less the guard band and the literal region's dword
 *  rounding. Those add at most `kzstdgpu_ArenaGuardBytes + 3`, so one extra dword covers them.
 *
 *  This is the whole point of merging literals and sequences into one allocation: sizing the two
 *  regions separately has to assume `lit = size` AND `nseq = size / 3` simultaneously, which the
 *  inequality forbids, and costs `1 + R/3` instead of `R/3`.
 *
 *  `R` is derived from `kzstdgpu_SeqRecordDwordCount` rather than hard-coded, so narrowing the
 *  record cannot leave this bound stale. At the current 8-byte record the factor is 8/3 = 2.67x.
 *
 *  Computed in 64 bits and saturated: `(R/3) * size` overflows a uint32 well below the 4 GiB
 *  decompressed limit, and a wrapped value would produce an arena far too small rather than a
 *  rejected request. The caller's `kzstdgpu_MaxScratchHeapByteCount` check then reports it as an
 *  unsatisfiable requirement.
 */
static inline uint32_t zstdgpu_DecompressedSizeToArenaByteCount(uint32_t size)
{
    const uint64_t recordBytes = (uint64_t)kzstdgpu_SeqRecordDwordCount * (uint64_t)sizeof(uint32_t);

    // Ceiling division: the bound must never round down. The result is then aligned up to a dword
    // because the arena is also addressed through a dword (structured) view, whose size must be a
    // whole number of elements.
    const uint64_t bound = (recordBytes * (uint64_t)size + (uint64_t)(kzstdgpu_MinMatchLength - 1u))
                             / (uint64_t)kzstdgpu_MinMatchLength;

    const uint64_t bytes = ((bound + (uint64_t)(sizeof(uint32_t) - 1u)) & ~(uint64_t)(sizeof(uint32_t) - 1u))
                         + (uint64_t)kzstdgpu_ArenaGuardBytes
                         + (uint64_t)sizeof(uint32_t);

    return (bytes > (uint64_t)0xffffffffu) ? 0xffffffffu : (uint32_t)bytes;
}

// Maximum FSE accuracy logs, as in the zstd format specification and the reference decoder. The Huffman
// weight table's is 6 (some early drafts of the specification said 7).
static const uint32_t kzstdgpu_FseProbMaxAccuracy_HufW = 6;
static const uint32_t kzstdgpu_FseProbMaxAccuracy_LLen = 9;
static const uint32_t kzstdgpu_FseProbMaxAccuracy_Offs = 8;
static const uint32_t kzstdgpu_FseProbMaxAccuracy_MLen = 9;

static const uint32_t kzstdgpu_FseElemMaxCount_HufW = 1u << kzstdgpu_FseProbMaxAccuracy_HufW;
static const uint32_t kzstdgpu_FseElemMaxCount_LLen = 1u << kzstdgpu_FseProbMaxAccuracy_LLen;
static const uint32_t kzstdgpu_FseElemMaxCount_Offs = 1u << kzstdgpu_FseProbMaxAccuracy_Offs;
static const uint32_t kzstdgpu_FseElemMaxCount_MLen = 1u << kzstdgpu_FseProbMaxAccuracy_MLen;

static const uint32_t kzstdgpu_FseDefaultProbCount_LLen = 36;
static const uint32_t kzstdgpu_FseDefaultProbCount_Offs = 29;
static const uint32_t kzstdgpu_FseDefaultProbCount_MLen = 53;

static const uint32_t kzstdgpu_FseDefaultProbAccuracy_LLen = 6;
static const uint32_t kzstdgpu_FseDefaultProbAccuracy_Offs = 5;
static const uint32_t kzstdgpu_FseDefaultProbAccuracy_MLen = 6;

// 256 dense RLE entries at the beginning of FSE element buffers (positions 0-255).
// RLE table with symbol S uses fseTableIndex = S. Real tables start at index 256.
static const uint32_t kzstdgpu_FseRleTableCount = 256;

// FSE sequence decode-table arena. Instead of reading the LL/OF/ML decode tables of every compressed
// block from FseElems, a [Decompress Sequences] group rebuilds the tables of the streams it decodes
// from FseProbs into an arena slot it owns while it runs. Groups acquire a slot from an ownership
// bitmap on entry and release it on exit, so the arena only has to cover the groups resident on the
// GPU at once. Groups that find no free slot wait for one, which bounds concurrency but not correctness.

// A slot holds the LL, OF and ML tables of each of its streams, `StreamDwCount` dwords per stream:
// stream `i` of a slot owns dwords `[i * StreamDwCount, (i + 1) * StreamDwCount)`, with each table
// at its `StreamOffset<Type>`.
static const uint32_t kzstdgpu_FseArena_StreamOffsetLLen = 0;
static const uint32_t kzstdgpu_FseArena_StreamOffsetOffs = kzstdgpu_FseElemMaxCount_LLen;
static const uint32_t kzstdgpu_FseArena_StreamOffsetMLen = kzstdgpu_FseElemMaxCount_LLen + kzstdgpu_FseElemMaxCount_Offs;
static const uint32_t kzstdgpu_FseArena_StreamDwCount    = kzstdgpu_FseElemMaxCount_LLen + kzstdgpu_FseElemMaxCount_Offs + kzstdgpu_FseElemMaxCount_MLen;
// Stream counts are multiples of 64, so the arena splits into whole slots for any power-of-two streams-per-group
// up to 64 (the arena-backed kernel decodes 32 streams per group).
static const uint32_t kzstdgpu_FseArena_StreamAlign      = 64;
// Smallest arena capacity: 384 groups of 32 streams, 8 per multiprocessor of a 48-SM GPU.
static const uint32_t kzstdgpu_FseArena_MinStreamCapacity = 12288;

// The header is the slot ownership bitmap: one bit per slot, and a slot holds at least one stream.
// It is padded to 32 dwords so that every table starts on a 128-byte boundary.
static inline uint32_t zstdgpu_FseArena_HeaderDwCount(uint32_t streamCount)
{
    return (((streamCount + 31u) / 32u) + 31u) & ~31u;
}

static inline uint32_t zstdgpu_FseArena_StreamCount(uint32_t cmpBlockCount, uint32_t streamCapacity)
{
    const uint32_t aligned = (cmpBlockCount + kzstdgpu_FseArena_StreamAlign - 1u) & ~(kzstdgpu_FseArena_StreamAlign - 1u);
    return aligned < streamCapacity ? aligned : streamCapacity;
}

static const uint32_t kzstdgpu_FrameStatusFlag_ReservedBitSet = 1u << 0u;
static const uint32_t kzstdgpu_FrameStatusFlag_ChecksumBitSet = 1u << 1u;
static const uint32_t kzstdgpu_FrameStatusFlag_DictionaryUsed = 1u << 2u;
static const uint32_t kzstdgpu_FrameStatusFlag_ContentSizeAbsent = 1u << 3u;

// FSE element packing: symbol(8) | bitcnt(8) | nstate(16) -> uint32_t
static inline uint32_t zstdgpu_PackFseElem(uint32_t symbol, uint32_t bitcnt, uint32_t nstate)
{
    return (nstate << 16) | (bitcnt << 8) | symbol;
}

static inline uint32_t zstdgpu_FseElem_Symbol(uint32_t packed) { return packed & 0xffu; }
static inline uint32_t zstdgpu_FseElem_Bitcnt(uint32_t packed) { return (packed >> 8) & 0xffu; }
static inline uint32_t zstdgpu_FseElem_NState(uint32_t packed) { return packed >> 16; }

// We define some special indices to classify FSE table indices referred by compressed blocks:
//  "Unused" - special index showing the compressed block doesn't use FSE table
//  "Repeat" - special index showing the compressed block uses FSE table from previous block that uses some
static const uint32_t kzstdgpu_FseProbTableIndex_Unused = 0x3fffffff;
static const uint32_t kzstdgpu_FseProbTableIndex_Repeat = kzstdgpu_FseProbTableIndex_Unused - 1;

typedef struct zstdgpu_Counters
{
    uint32_t FseHufW;
    uint32_t FseLLen;
    uint32_t FseOffs;
    uint32_t FseMLen;
    uint32_t DecompressLiteralsGroups;

    uint32_t HUF_WgtStreams;
    uint32_t Seq_Streams_DecodedItems;
    uint32_t HUF_Streams_DecodedBytes;
    uint32_t Seq_Streams;
    uint32_t HUF_Streams;
    uint32_t HufLit;
    uint32_t RAW_Streams;
    uint32_t RLE_Streams;
    uint32_t Blocks_RAW;
    uint32_t Blocks_RLE;
    uint32_t Blocks_CMP;
    uint32_t BlocksBytes_RAW;
    uint32_t BlocksBytes_RLE;
    uint32_t Frames;
    uint32_t Frames_UncompressedByteSize;
    // Running sum of clamped accepted-frame sizes; only meaningful until it passes
    // kzstdgpu_MaxRequestUncompressedByteSize (it may wrap afterwards).
    uint32_t Frames_AcceptedUncompressedByteSize;
    // Sticky flag (non-zero): the accepted frames exceed kzstdgpu_MaxRequestUncompressedByteSize.
    uint32_t Frames_RequestTooLarge;
} zstdgpu_Counters;

static const uint32_t kzstdgpu_DispatchSlot_FseHufW                      = 0;
static const uint32_t kzstdgpu_DispatchSlot_FseLLen                      = 1;
static const uint32_t kzstdgpu_DispatchSlot_FseOffs                      = 2;
static const uint32_t kzstdgpu_DispatchSlot_FseMLen                      = 3;
static const uint32_t kzstdgpu_DispatchSlot_DecompressHuffmanWeights     = 4;
static const uint32_t kzstdgpu_DispatchSlot_DecodeHuffmanWeights         = 5;
static const uint32_t kzstdgpu_DispatchSlot_HUF_WgtStreams               = 6;
static const uint32_t kzstdgpu_DispatchSlot_DecompressLiterals           = 7;
static const uint32_t kzstdgpu_DispatchSlot_DecompressSequences          = 8;
static const uint32_t kzstdgpu_DispatchSlot_FinaliseSequenceOffsets      = 9;
static const uint32_t kzstdgpu_DispatchSlot_PrefixSequenceOffsets        = 10;
static const uint32_t kzstdgpu_DispatchSlot_ComputePrefixSum             = 11;
static const uint32_t kzstdgpu_DispatchSlot_PrefixBlockSizesAll          = 12;
static const uint32_t kzstdgpu_DispatchSlot_PrefixBlockSizesRAW          = 13;
static const uint32_t kzstdgpu_DispatchSlot_PrefixBlockSizesRLE          = 14;
static const uint32_t kzstdgpu_DispatchSlot_MemcpyRAW                    = 15;
static const uint32_t kzstdgpu_DispatchSlot_MemsetRLE                    = 16;
static const uint32_t kzstdgpu_DispatchSlot_ParseCompressedBlocks        = 17;
static const uint32_t kzstdgpu_DispatchSlot_Memset_RawBlockLookback      = 18;
static const uint32_t kzstdgpu_DispatchSlot_Memset_RleBlockLookback      = 19;
static const uint32_t kzstdgpu_DispatchSlot_Memset_CmpBlockLookback      = 20;
static const uint32_t kzstdgpu_DispatchSlot_Memset_AllBlockLookback      = 21;
static const uint32_t kzstdgpu_DispatchSlot_PropagateFseIndex            = 22;
static const uint32_t kzstdgpu_DispatchSlot_Memset_CmpBlockCount         = 23;
static const uint32_t kzstdgpu_DispatchSlot_Count                        = 24;

#if defined(_GAMING_XBOX) || defined(__XBOX_SCARLETT) || defined(__XBOX_ONE)
static const uint32_t kzstdgpu_DispatchSlot_CmdsPerSlot                  = 1;
#else
static const uint32_t kzstdgpu_DispatchSlot_CmdsPerSlot                  = 2;
#endif

static const uint32_t kzstdgpu_DispatchSlot_CmdStrideInUInt32            = 5;  // tgOffset, workItemCount, X, Y, Z
static const uint32_t kzstdgpu_DispatchSlot_StrideInUInt32               = kzstdgpu_DispatchSlot_CmdsPerSlot * kzstdgpu_DispatchSlot_CmdStrideInUInt32;  // 10 (PC), 5 (Xbox)

// NOTE(pamartis):
//      We use macro here to make sure we can use them to compile-out
//      `groupshared` variables in HLSL which doesn't give other options.
//
#if defined(_GAMING_XBOX_SCARLETT) || defined(__XBOX_SCARLETT)
#    define kzstdgpu_WaveSize_Min 32
#elif defined(_GAMING_XBOX_XBOXONE) || defined(__XBOX_ONE)
#    define kzstdgpu_WaveSize_Min 64
#else
#    define kzstdgpu_WaveSize_Min 4
#endif

// NOTE(pamartis): for initialization, we aim one-wave threadgroups. On PC we choose 32 lanes.
#if defined(_GAMING_XBOX) || defined(__XBOX_SCARLETT) || defined(__XBOX_ONE)
static const uint32_t kzstdgpu_TgSizeX_InitCounters = 64;
#else
static const uint32_t kzstdgpu_TgSizeX_InitCounters = 32;
#endif

#if defined(_GAMING_XBOX) || defined(__XBOX_SCARLETT) || defined(__XBOX_ONE)
static const uint32_t kzstdgpu_TgSizeX_PrefixSum = 64;
#else
static const uint32_t kzstdgpu_TgSizeX_PrefixSum = 32;
#endif

static const uint32_t kzstdgpu_TgSizeX_ParseCompressedBlocks = 32;

// NOTE(pamartis): Propagation works at wave-level through `WaveReadLaneAt` wave intrinsic,
// however, we limit the size of threadgroup to be 32 because it's the maximal safe number of lanes
// `WaveReadLaneAt` works reliably.
#if defined(_GAMING_XBOX) || defined(__XBOX_SCARLETT) || defined(__XBOX_ONE)
static const uint32_t kzstdgpu_TgSizeX_PropagateFseIndex = 32;
#else
static const uint32_t kzstdgpu_TgSizeX_PropagateFseIndex = 32;
#endif

static const uint32_t kzstdgpu_TgSizeX_Memset = 64;

// NOTE(pamartis): The rationale behind the below choice of TG sizes is the following
//      On Xbox, we aim widest available wave size to help with cross-lane operations
//      and rely on single wave per TG, so we don't waste time on cross-wave synchronisation
//
//      On PC, we choose TG size to be of the maximal possible wave size supported by D3D12
//      and not smaller because we want to avoid "disabled" lanes at the start of TG.
//      This might limit the occupancy on AMD hardware to 80% if wave size chosen by the driver
//      is going to be 64. That is due to 16 threadgroup per CU limit which will translate
//      to 32 waves (two 64-wide wave per TG) per CU instead of 40 waves per CU.
//
#if defined(_GAMING_XBOX_SCARLETT) || defined(__XBOX_SCARLETT)
#   define kzstdgpu_TgSizeX_InitFseTable 64
#elif defined(_GAMING_XBOX_XBOXONE) || defined(__XBOX_ONE)
#   define kzstdgpu_TgSizeX_InitFseTable 64
#else
#   define kzstdgpu_TgSizeX_InitFseTable 128
#endif

#if defined(_GAMING_XBOX) || defined(__XBOX_SCARLETT) || defined(__XBOX_ONE)
static const uint32_t kzstdgpu_TgSizeX_PrefixSum_LiteralCount = 64;
#else
static const uint32_t kzstdgpu_TgSizeX_PrefixSum_LiteralCount = 32;
#endif

#if defined(_GAMING_XBOX) || defined(__XBOX_SCARLETT) || defined(__XBOX_ONE)
static const uint32_t kzstdgpu_TgSizeX_PrefixSequenceOffsets = 64;
#else
static const uint32_t kzstdgpu_TgSizeX_PrefixSequenceOffsets = 32;
#endif


#if defined(_GAMING_XBOX_SCARLETT) || defined(__XBOX_SCARLETT)
static const uint32_t kzstdgpu_TgSizeX_DecompressHuffmanWeights = 1;
#else
static const uint32_t kzstdgpu_TgSizeX_DecompressHuffmanWeights = 8;
#endif

static const uint32_t kzstdgpu_TgSizeX_DecodeHuffmanWeights = 32;

static const uint32_t kzstdgpu_TgSizeX_DecompressSequences = 128;

// The fused kernel uses the full threadgroup for Huffman table construction.
// Literal-stream grouping is controlled independently below.
#if defined(_GAMING_XBOX_XBOXONE) || defined(__XBOX_ONE)
static const uint32_t kzstdgpu_TgSizeX_DecompressLiterals = 64;
#else
static const uint32_t kzstdgpu_TgSizeX_DecompressLiterals = 32;
#endif

// The fused kernel runs the full threadgroup for Huffman-table construction. The number of
// literal streams each group then decodes ("streams per group") is passed to the shader as a
// runtime root constant, so a single compiled kernel serves every GPU. AMD PC parts decode
// fewer streams per group (more independently schedulable groups); every other target uses
// the full threadgroup width. Consoles target the single known AMD architecture already
// handled by the default width.
#if defined(_GAMING_XBOX) || defined(_GAMING_XBOX_SCARLETT) || defined(_GAMING_XBOX_XBOXONE) \
    || defined(__XBOX_SCARLETT) || defined(__XBOX_ONE)
static const uint32_t kzstdgpu_StreamsPerGroup_DecompressLiterals_AMD = kzstdgpu_TgSizeX_DecompressLiterals;
#else
static const uint32_t kzstdgpu_StreamsPerGroup_DecompressLiterals_AMD = 16;
#endif
static const uint32_t kzstdgpu_StreamsPerGroup_DecompressLiterals     = kzstdgpu_TgSizeX_DecompressLiterals;

#if defined(_GAMING_XBOX) || defined(__XBOX_SCARLETT) || defined(__XBOX_ONE)
static const uint32_t kzstdgpu_TgSizeX_FinaliseSequenceOffsets = 64;
#else
static const uint32_t kzstdgpu_TgSizeX_FinaliseSequenceOffsets = 256;
#endif

#if defined(_GAMING_XBOX) || defined(__XBOX_SCARLETT) || defined(__XBOX_ONE)
static const uint32_t kzstdgpu_TgSizeX_MemsetMemcpy = 64;
#else
static const uint32_t kzstdgpu_TgSizeX_MemsetMemcpy = 32;
#endif

#if defined(_GAMING_XBOX) || defined(__XBOX_SCARLETT) || defined(__XBOX_ONE)
static const uint32_t kzstdgpu_TgSizeX_ComputeDestBlockOffset = 64;
#else
static const uint32_t kzstdgpu_TgSizeX_ComputeDestBlockOffset = 128;
#endif

static const uint32_t kzstdgpu_TgSizeX_WriteFrameResume = 64;

#define ZSTDGPU_TG_COUNT(elemCount, tgSize) (((elemCount) + (tgSize) - 1) / (tgSize))
static inline uint32_t zstdgpu_AlignUp(uint32_t offset, uint32_t alignment)
{
    ZSTDGPU_ASSERT(0 == (alignment & (alignment - 1)));
    const uint32_t alignmentBits = alignment - 1;
    return (offset + alignmentBits) & ~alignmentBits;
}

static inline uint64_t zstdgpu_AlignUp64(uint64_t offset, uint64_t alignment)
{
    ZSTDGPU_ASSERT(0 == (alignment & (alignment - 1)));
    const uint64_t alignmentBits = alignment - 1;
    return (offset + alignmentBits) & ~alignmentBits;
}

#ifdef __hlsl_dx_compiler
#   define ZSTDGPU_FOR_WORK_ITEMS(workItemId, workItemCount, groupThreadId, groupThreadCount)   \
        for (ZSTDGPU_WARN_DISABLE_DXC(-Wfor-redefinition, uint32_t workItemId = groupThreadId); workItemId < workItemCount; workItemId += groupThreadCount)
#else
#   define ZSTDGPU_FOR_WORK_ITEMS(workItemId, workItemCount, groupThreadId, groupThreadCount)   \
        for (uint32_t workItemId = 0; workItemId < workItemCount; workItemId += 1u)
#endif

#ifndef __hlsl_dx_compiler
typedef struct uint32_t4
{
    uint32_t x, y, z, w;
} uint32_t4;
static inline void GroupMemoryBarrierWithGroupSync(void) { }
static inline void DeviceMemoryBarrierWithGroupSync(void) { }
static inline void AllMemoryBarrierWithGroupSync(void) { }
static inline bool WaveIsFirstLane(void) { return true; }
static inline uint32_t WaveActiveCountBits(bool bit) { return bit ? 1 : 0; }
static inline uint32_t WavePrefixCountBits(bool bit) { (void)bit; return 0; }
static inline uint32_t WaveGetLaneCount(void) { return 1; }
static inline uint32_t WaveGetLaneIndex(void) { return 0; }
static inline uint32_t4 WaveActiveBallot(bool b) { uint32_t4 mask = {}; mask.x = b ? 1 : 0; return mask; }
static inline bool WaveActiveAnyTrue(bool bit) { return bit; }
static inline bool WaveActiveAllTrue(bool bit) { return bit; }
template <typename T> static inline T WaveReadLaneFirst(T x) { return x; }
template <typename T> static inline T WaveReadLaneAt(T x, uint32_t index) { (void)index; return x; }
template <typename T> static inline T WaveActiveSum(T x) { return x; }
template <typename T> static inline T WaveActiveMax(T x) { return x; }
template <typename T> static inline T WaveActiveMin(T x) { return x; }
template <typename T> static inline T WaveActiveBitOr(T x) { return x; }
template <typename T> static inline T WaveActiveBitAnd(T x) { return x; }
template <typename T> static inline T WaveActiveBitXor(T x) { return x; }
template <typename T> static inline T WavePrefixSum(T x) { (void)x; return 0; }
static inline void InterlockedAdd(uint32_t & dst, uint32_t x) { dst += x; }
static inline void InterlockedOr (uint32_t & dst, uint32_t x) { dst |= x; }
static inline void InterlockedOr (uint32_t & dst, uint32_t x, uint32_t & ret) { ret = dst; dst |= x; }
static inline void InterlockedAnd(uint32_t & dst, uint32_t x) { dst &= x; }
static inline void InterlockedMin(uint32_t & dst, uint32_t x) { dst = dst < x ? dst : x; }
static inline void InterlockedMax(uint32_t & dst, uint32_t x) { dst = dst > x ? dst : x; }
static inline void InterlockedAdd(uint32_t & dst, uint32_t x, uint32_t & ret) { ret = dst; dst += x; }
static inline void InterlockedCompareStore(uint32_t & dst, uint32_t compare, uint32_t x) { if (dst == compare) dst = x; }
#endif

static inline uint32_t zstdgpu_ByteOffsetLoadU32(ZSTDGPU_RO_RAW_BUFFER(uint32_t) buffer, uint32_t offset)
{
#ifdef __hlsl_dx_compiler
    return buffer.Load(offset);
#else
    return *reinterpret_cast<const uint32_t*>(reinterpret_cast<const char*>(buffer) + offset);
#endif
}

static inline uint64_t zstdgpu_ByteOffsetLoadU64(ZSTDGPU_RO_RAW_BUFFER(uint32_t) buffer, uint32_t offset)
{
#ifdef __hlsl_dx_compiler
    uint2 v = buffer.Load2(offset);
    return v.x | (uint64_t(v.y) << 32);
#else
    const uint32_t* p32 = reinterpret_cast<const uint32_t*>(reinterpret_cast<const char*>(buffer) + offset);
    return p32[0] | (uint64_t(p32[1]) << 32);
#endif
}

static inline uint32_t zstdgpu_BitFieldExtractU32(uint32_t x, uint32_t start, uint32_t count)
{
    const uint32_t mask = ~(~0u << count);
    const uint32_t bcnt = (x >> start) & mask;
    return bcnt;
}

static inline uint32_t zstdgpu_LoBitFieldMaskU32(uint32_t width)
{
    ZSTDGPU_ASSERT(width <= 31u);
#if 1
    return (1u << width) - 1u;
#else
    return ~(~0u << width);
#endif
}

static inline uint64_t zstdgpu_LoBitFieldMaskU64(uint32_t width)
{
    ZSTDGPU_ASSERT(width <= 63u);
#if 0
    return (1ull << width) - 1ull;
#else
    return ~(~0ull << width);
#endif
}

static inline uint64_t zstdgpu_LoBitFieldWideMaskU64(uint32_t width)
{
    ZSTDGPU_ASSERT(width <= 64u);
#if 0
    return (1ull << width) - 1ull;
#else
    const uint32_t bit = width >> 6u;
    return ~((~0ull << bit) << (width - bit));
#endif
}

static inline uint32_t zstdgpu_HiBitFieldMaskU32(uint32_t width)
{
    ZSTDGPU_ASSERT(width <= 31u);
    /**NOTE(pamartis): disable the warning because the overflow here is intended behaviour */
    return ZSTDGPU_INTENDED_SHIFT(~0u << 1u) << (31u - width);
}

static inline uint64_t zstdgpu_HiBitFieldMaskU64(uint32_t width)
{
    ZSTDGPU_ASSERT(width <= 63u);
    return (~0ull << 1u) << (63u - width);
}

static inline uint32_t zstdgpu_FindFirstBitHiU32(uint32_t v)
{
#ifdef __hlsl_dx_compiler
    return firstbithigh(v);
#else
    unsigned long index = 0;
    uint32_t found = _BitScanReverse(&index, v);
    ZSTDGPU_ASSERT(0 != found);
    return (uint32_t)index;
#endif
}

static inline uint32_t zstdgpu_FindFirstBitLoU32(uint32_t v)
{
#ifdef __hlsl_dx_compiler
    return firstbitlow(v);
#else
    unsigned long index = 0;
    uint32_t found = _BitScanForward(&index, v);
    ZSTDGPU_ASSERT(0 != found);
    return (uint32_t)index;
#endif
}

// The input to this function must not be 0.
static inline uint32_t zstdgpu_FindFirstBitHiU32_Nonzero(uint32_t v)
{
#ifdef __hlsl_dx_compiler
    // HLSL's firstbithigh is like _BitScanReverse and returns -1 for an input of 0.
    // However, the FirstbitHi DXIL instruction is like a count-leading-zeros, but it returns -1
    // (instead of 32) for an input of 0. DXC expands firstbithigh into four DXIL instructions
    // (FirstbitHi, sub, icmp, select). So the following formulation actually saves a DXIL instruction,
    // and should be good on at least AMD RDNA3 ({v,s}_{ctz,clz}_i32_b32 match DXIL FirstBit{Lo,Hi} semantics),
    // especially since its current shader compiler doesn't seem to emit the SALU version of clz_i32_u32.
    // This method does not yield the same answer for an input of 0.
    //
    // ISA for HLSL firstbithigh:
    //          v_clz_i32_u32   v0, s10
    //          v_sub_nc_u32    v1, 31, v0
    //          v_cmp_ne_i32    vcc_lo, -1, v0
    //          v_cndmask_b32   v0, -1, v1, vcc_lo  // final result in v0
    //
    // ISA for the following:
    //          s_brev_b32    s13, s10
    //          s_ctz_i32_b32 s13, s13
    //          s_sub_u32     s13, 31, s13          // final result in s13
    return 31 - firstbitlow(reversebits(v));
#else
    unsigned long index = 0;
    uint32_t found = _BitScanReverse(&index, v);
    ZSTDGPU_ASSERT(0 != found);
    return found ? (uint32_t)index : 32u; // found should be true, but do this to match GPU behavior
#endif
}

static inline uint32_t zstdgpu_FindFirstBitHiU64(uint64_t x)
{
#if defined(__hlsl_dx_compiler)
    return firstbithigh(x);
#elif defined(_M_X64)
    unsigned long index = 0;
    uint32_t found = _BitScanReverse64(&index, x);
    ZSTDGPU_ASSERT(0 != found);
    return (uint32_t)index;
#else
    for (uint32_t i = 63u; ; --i)
    {
        if (0 != (x & (1ull << i)) || i == 0)
        {
            return i;
        }
    }
#endif
}

static inline uint32_t zstdgpu_CountBitsU32(uint32_t v)
{
#ifdef __hlsl_dx_compiler
    return countbits(v);
#else
    return __popcnt(v);
#endif
}

static inline uint32_t zstdgpu_MinU32(uint32_t a, uint32_t b)
{
#ifdef __hlsl_dx_compiler
    return min(a, b);
#else
    return a < b ? a : b;
#endif
}

static inline uint32_t zstdgpu_MaxU32(uint32_t a, uint32_t b)
{
#ifdef __hlsl_dx_compiler
    return max(a, b);
#else
    return a > b ? a : b;
#endif
}

static inline uint32_t zstdgpu_MaxI32(int32_t a, int32_t b)
{
#ifdef __hlsl_dx_compiler
    return max(a, b);
#else
    return a > b ? a : b;
#endif
}

// The largest value a 30-bit lookback entry holds; the top 2 bits mark whether the entry is a sum or a prefix.
static const uint32_t kzstdgpu_Lookback30BitMaxValue = 0x3fffffffu;

static inline uint32_t zstdgpu_Encode30BitLookbackSelf(uint32_t x)
{
    ZSTDGPU_ASSERT(x <= ~0xc0000000u);
    return (x & ~0xc0000000u) | 0x40000000u;
}

static inline uint32_t zstdgpu_Encode30BitLookbackFull(uint32_t x)
{
    ZSTDGPU_ASSERT(x <= ~0xc0000000u);
    return (x & ~0xc0000000u) | 0x80000000u;
}

static inline uint32_t zstdgpu_Decode30BitLookbackValue(uint32_t x)
{
    return x & ~0xc0000000u;
}

static inline uint32_t zstdgpu_Decode30BitLookbackFlags(uint32_t x)
{
    return x & 0xc0000000u;
}

static inline uint32_t zstdgpu_Check30BitLookbackFull(uint32_t flags)
{
    return flags == 0x80000000u ? 1u : 0u;
}

static inline uint32_t zstdgpu_Encode31BitLookbackFull(uint32_t x)
{
    ZSTDGPU_ASSERT(x <= ~0x80000000u);
    return (x & ~0x80000000u) | 0x80000000u;
}

static inline uint32_t zstdgpu_Decode31BitLookbackValue(uint32_t x)
{
    return x & ~0x80000000u;
}

static inline uint32_t zstdgpu_Decode31BitLookbackFlags(uint32_t x)
{
    return x & 0x80000000u;
}

/**
 * NOTE(pamartis): The 2-bit literal type (Raw/Rle/Cmp) is packed into the top 2 bits of the literal
 * `size` field because it is within `kzstdgpu_MaxCount_LiteralBytes` (128 KiB) range, so the
 * top 2 bits are always available.
 */
static inline uint32_t zstdgpu_EncodeRawLitTypeIntoLitSize(uint32_t x)
{
    ZSTDGPU_ASSERT(x <= ~0xc0000000u);
    return (x & ~0xc0000000u) | 0x40000000u;
}

static inline uint32_t zstdgpu_EncodeRleLitTypeIntoLitSize(uint32_t x)
{
    ZSTDGPU_ASSERT(x <= ~0xc0000000u);
    return (x & ~0xc0000000u) | 0x80000000u;
}

static inline uint32_t zstdgpu_EncodeCmpLitTypeIntoLitSize(uint32_t x)
{
    ZSTDGPU_ASSERT(x <= ~0xc0000000u);
    return (x & ~0xc0000000u) | 0xc0000000u;
}

/**
 *  An "entropy-only" compressed block sits BEFORE the decoded window (`blockOrdinal < blockStart`).
 *  It is parsed solely so that the entropy tables it defines exist for the in-window blocks that
 *  reuse them via `Treeless_Literals_Block` or FSE `Repeat_Mode`; it emits no literals, no
 *  sequences, and no output bytes.
 *
 *  The flag rides in the top bit of the block-reference `size` field, which is free because a zstd
 *  block header carries `Block_Size` in 21 bits and the payload can never exceed
 *  `kzstdgpu_MaxCount_LiteralBytes` (128 KiB). Same trick, and same justification, as the literal
 *  type packing above.
 */
static inline uint32_t zstdgpu_EncodeEntropyOnlyIntoBlockSize(uint32_t x, uint32_t entropyOnly)
{
    ZSTDGPU_ASSERT(x <= ~0x80000000u);
    return (x & ~0x80000000u) | (0 != entropyOnly ? 0x80000000u : 0u);
}

static inline uint32_t zstdgpu_DecodeBlockIsEntropyOnly(uint32_t x)
{
    return (0 != (x & 0x80000000u)) ? 1u : 0u;
}

static inline uint32_t zstdgpu_DecodeBlockSize(uint32_t x)
{
    return x & ~0x80000000u;
}

static inline uint32_t zstdgpu_DecodeLitType(uint32_t x)
{
    const uint32_t type = x & 0xc0000000u;
    ZSTDGPU_ASSERT(type != 0);
    return type;
}

static inline uint32_t zstdgpu_DecodeLitSize(uint32_t x)
{
    const uint32_t size = x & ~0xc0000000u;
    ZSTDGPU_ASSERT((x & 0xc0000000u) != 0);
    return size;
}

static inline uint32_t zstdgpu_IsLitTypeRaw(uint32_t x)
{
    return x == 0x40000000u ? 1u : 0u;
}

static inline uint32_t zstdgpu_IsLitTypeRle(uint32_t x)
{
    return x == 0x80000000u ? 1u : 0u;
}

static inline uint32_t zstdgpu_IsLitTypeCmp(uint32_t x)
{
    return x == 0xc0000000u ? 1u : 0u;
}

static inline uint32_t zstdgpu_EncodeSeqRepeatOffset(uint32_t x)
{
    ZSTDGPU_ASSERT(x >= 1 && x <= 3);
    // NOTE(pamartis):
    //      - we set bit 29 to mark this uint32_t as "encoded"
    //      - we set bits [28:27] to the "repeated offset"
    //      - we set all other bits to 1 to support an unknown number of "1 byte" subtractions
    return (x << 27u) | 0x27ffffffu;
}


static const uint32_t kzstdgpu_SeqOffset_RepType_BitBase = 27u;
static const uint32_t kzstdgpu_SeqOffset_RepType_BitMask = 3u << kzstdgpu_SeqOffset_RepType_BitBase;

static const uint32_t kzstdgpu_SeqOffset_Encoded_BitBase = 29u;
static const uint32_t kzstdgpu_SeqOffset_Encoded_BitMask = 1u << kzstdgpu_SeqOffset_Encoded_BitBase;

static const uint32_t kzstdgpu_SeqOffset_Lookback_BitBase = 30u;
static const uint32_t kzstdgpu_SeqOffset_Lookback_BitMask = 3u << kzstdgpu_SeqOffset_Lookback_BitBase;


static inline uint32_t zstdgpu_DecodeSeqRepeatOffsetEncoded(uint32_t x)
{
    return x & kzstdgpu_SeqOffset_Encoded_BitMask;
}

static inline uint32_t zstdgpu_DecodeSeqRepeatOffset(uint32_t x)
{
    ZSTDGPU_ASSERT_MSG(zstdgpu_DecodeSeqRepeatOffsetEncoded(x) > 0, "offset(0x%08x) is NOT REPEAT-encoded while the function expects so.", x);
    return (x & kzstdgpu_SeqOffset_RepType_BitMask) >> kzstdgpu_SeqOffset_RepType_BitBase;
}

static inline uint32_t zstdgpu_DecodeSeqRepeatOffsetSubtractedBytes(uint32_t x)
{
    ZSTDGPU_ASSERT_MSG(zstdgpu_DecodeSeqRepeatOffsetEncoded(x) > 0, "offset(0x%08x) is NOT REPEAT-encoded while the function expects so.", x);
    return ~(x | 0xf8000000u);
}

static inline uint32_t zstdgpu_DecodeSeqRepeatOffsetAndApplyPreviousOffsets(uint32_t offset, uint32_t prevOffs1, uint32_t prevOffs2, uint32_t prevOffs3)
{
    const uint32_t idx = zstdgpu_DecodeSeqRepeatOffset(offset);
    const uint32_t cnt = zstdgpu_DecodeSeqRepeatOffsetSubtractedBytes(offset);
    offset = (idx == 3u) ? prevOffs3 : ((idx == 2u) ? prevOffs2 : prevOffs1);
    return offset - cnt;
}

static inline uint32_t zstdgpu_SubtractByteFromSeqOffset(uint32_t x)
{
    // NOTE(pamartis): Because the offset can be either "encoded" or normal, we have to check underflows differently
    uint32_t bit = zstdgpu_DecodeSeqRepeatOffsetEncoded(x);
    ZSTDGPU_ASSERT((0 == bit && x >= 4 && x < kzstdgpu_SeqOffset_Encoded_BitMask) || (0 != bit && zstdgpu_DecodeSeqRepeatOffsetSubtractedBytes(x) < ((1u << kzstdgpu_SeqOffset_RepType_BitBase) - 1)));

    // case 1: if we have an actual offset (bit 29 is 0) -- we subtract a byte
    // case 2: if the offset is "repeat offset" (bit 29 is 1, bits 28 and 27 encode previous "repeat offset")
    //         which depending on previous block. We keep subtracting bytes
    return x - 1;
}

static uint32_t zstdgpu_UpdatePreviousAndRecomputeIncoming(ZSTDGPU_PARAM_INOUT(uint32_t) offset1,
                                                           ZSTDGPU_PARAM_INOUT(uint32_t) offset2,
                                                           ZSTDGPU_PARAM_INOUT(uint32_t) offset3,
                                                           uint32_t offset,
                                                           uint32_t llen)
{
    ZSTDGPU_ASSERT_MSG(offset < 0x20000000, "Incoming 'offset'(0x%08x) overflow into 'repeat' offset bit", offset);

    // NOTE: use predicated computation for repcode resolution to avoid divergent branches since
    // repcode offsets are common and can cause divergence across active lanes.

    const bool     isRep     = offset <= 3u;
    const uint32_t offsetAdj = offset + ((isRep && llen == 0u) ? 1u : 0u);
    const uint32_t repOffset = (offsetAdj < 3u) ? (offsetAdj < 2u ? offset1 : offset2)
                                                : (offsetAdj < 4u ? offset3 : zstdgpu_SubtractByteFromSeqOffset(offset1));
    const uint32_t encodedOffset = isRep ? repOffset : offset;

    offset3 = offsetAdj >= 3u ? offset2 : offset3;
    offset2 = offsetAdj >= 2u ? offset1 : offset2;
    offset1 = encodedOffset;
    return encodedOffset;
}

static inline void zstdgpu_DecodeSeqRepeatOffsetsAndApplyPreviousOffsets(ZSTDGPU_PARAM_INOUT(uint32_t) offset1,
                                                                         ZSTDGPU_PARAM_INOUT(uint32_t) offset2,
                                                                         ZSTDGPU_PARAM_INOUT(uint32_t) offset3,
                                                                         uint32_t nonZeroPrevOffset1,
                                                                         uint32_t nonZeroPrevOffset2,
                                                                         uint32_t nonZeroPrevOffset3)
{
    /* We propagate only if destination is an "encoded" offset or "invalid" (zero)*/
    ZSTDGPU_BRANCH if (zstdgpu_DecodeSeqRepeatOffsetEncoded(offset1) > 0)
        offset1 = zstdgpu_DecodeSeqRepeatOffsetAndApplyPreviousOffsets(offset1, nonZeroPrevOffset1, nonZeroPrevOffset2, nonZeroPrevOffset3);
    else if (offset1 == 0)
        offset1 = nonZeroPrevOffset1;

    ZSTDGPU_BRANCH if (zstdgpu_DecodeSeqRepeatOffsetEncoded(offset2) > 0)
        offset2 = zstdgpu_DecodeSeqRepeatOffsetAndApplyPreviousOffsets(offset2, nonZeroPrevOffset1, nonZeroPrevOffset2, nonZeroPrevOffset3);
    else if (offset2 == 0)
        offset2 = nonZeroPrevOffset2;

    ZSTDGPU_BRANCH if (zstdgpu_DecodeSeqRepeatOffsetEncoded(offset3) > 0)
        offset3 = zstdgpu_DecodeSeqRepeatOffsetAndApplyPreviousOffsets(offset3, nonZeroPrevOffset1, nonZeroPrevOffset2, nonZeroPrevOffset3);
    else if (offset3 == 0)
        offset3 = nonZeroPrevOffset3;
}

static inline void zstdgpu_Init_OffsetAndSize(ZSTDGPU_PARAM_INOUT(zstdgpu_OffsetAndSize) outOffsetAndSize)
{
    outOffsetAndSize.offs = 0;
    outOffsetAndSize.size = 0;
}

#ifndef ZSTDGPU_BITBUF_DEFINE_STANDARD_METHODS
#   define ZSTDGPU_BITBUF_DEFINE_STANDARD_METHODS(name)                                                                 \
        static inline uint32_t zstdgpu_##name##_Get(ZSTDGPU_PARAM_INOUT(zstdgpu_##name) inoutBitBuffer, uint32_t bitcnt)\
        {                                                                                                               \
            zstdgpu_##name##_Refill(inoutBitBuffer, bitcnt);                                                            \
            const uint32_t bits = zstdgpu_##name##_Top(inoutBitBuffer, bitcnt);                                         \
            zstdgpu_##name##_Pop(inoutBitBuffer, bitcnt);                                                               \
            return bits;                                                                                                \
        }                                                                                                               \
        static inline uint32_t zstdgpu_##name##_GetNoRefill(ZSTDGPU_PARAM_INOUT(zstdgpu_##name) inoutBitBuffer, uint32_t bitcnt)\
        {                                                                                                               \
            const uint32_t bits = zstdgpu_##name##_Top(inoutBitBuffer, bitcnt);                                         \
            zstdgpu_##name##_Pop(inoutBitBuffer, bitcnt);                                                               \
            return bits;                                                                                                \
        }
#else
#   error `ZSTDGPU_BITBUF_DEFINE_STANDARD_METHODS` must not be defined.
#endif

typedef struct zstdgpu_Forward_BitBuffer
{
    ZSTDGPU_RO_BUFFER(uint32_t) buffer;

    uint64_t bitbuf;    // VGPRs storing valid bits that are not consumed yet
    uint32_t offset;    // VGPR storing the offset in dwords to the start of the next dword fetch
    uint32_t bitcnt;    // VGPR storing the number of valid bits in `bitbuf`
    uint32_t datasz;    // VGPR as it store any memory block size varying per lane
    uint32_t bytesz;    // must be SGPR and must store the entire compressed buffer
} zstdgpu_Forward_BitBuffer;

static inline void zstdgpu_Forward_BitBuffer_Init(ZSTDGPU_PARAM_INOUT(zstdgpu_Forward_BitBuffer) outBuffer, ZSTDGPU_RO_BUFFER(uint32_t) buffer, uint32_t datasz, uint32_t bytesz)
{
    ZSTDGPU_ASSERT(0 == (bytesz & 3));

    outBuffer.buffer = buffer;
    outBuffer.bitbuf = 0;
    outBuffer.offset = 0;
    outBuffer.bitcnt = 0;
    outBuffer.datasz = datasz;
    outBuffer.bytesz = bytesz;
}

static inline void zstdgpu_Forward_BitBuffer_Refill(ZSTDGPU_PARAM_INOUT(zstdgpu_Forward_BitBuffer) inoutBuffer, uint32_t bitcnt)
{
    ZSTDGPU_ASSERT(bitcnt <= 32);

    if (inoutBuffer.bitcnt < bitcnt)
    {
        ZSTDGPU_ASSERT_MSG(inoutBuffer.offset < (inoutBuffer.bytesz >> 2), "Refill: fetch dword %u from %u-byte (%u-dwords) buffer", inoutBuffer.offset, inoutBuffer.bytesz, inoutBuffer.bytesz >> 2);

        inoutBuffer.bitbuf |= (uint64_t)inoutBuffer.buffer[inoutBuffer.offset] << inoutBuffer.bitcnt;
#if 0
        // TODO:    We currently rely on the fact that bits outside the bounds ("invalid") are never used.
        //          so they are present in "bitbuf" because we fetch the last dword and treat all bits as they are "valid"
        //          However, to improve validation we need to mask out "invalid" bits at the tail and register the current
        //          number of bits to make sure "refill" can be checked to.
        if (inoutBuffer.offset == (inoutBuffer.datasz - 1u) >> 2)
        {
            ZSTDGPU_BREAK();
        }
#endif

        inoutBuffer.bitcnt += 32;
        inoutBuffer.offset += 1;
    }
}

static inline uint32_t zstdgpu_Forward_BitBuffer_Top(ZSTDGPU_PARAM_IN(zstdgpu_Forward_BitBuffer) inBuffer, uint32_t bitcnt)
{
    // potentially two v_and_b32 on AMD because "bitcnt" is folded into a literal mask
    ZSTDGPU_ASSERT(inBuffer.bitcnt >= bitcnt);
    return (uint32_t)(inBuffer.bitbuf & ~(~0ull << bitcnt));
}

static inline void zstdgpu_Forward_BitBuffer_Pop(ZSTDGPU_PARAM_INOUT(zstdgpu_Forward_BitBuffer) inoutBuffer, uint32_t bitcnt)
{
    ZSTDGPU_ASSERT(inoutBuffer.bitcnt >= bitcnt);

    // potentially v_lshrrev_b64 + v_sub_nc_b32 on AMD
    inoutBuffer.bitbuf >>= bitcnt;
    inoutBuffer.bitcnt  -= bitcnt;
}

ZSTDGPU_BITBUF_DEFINE_STANDARD_METHODS(Forward_BitBuffer)

static inline uint32_t zstdgpu_Forward_BitBuffer_GetByteOffset(ZSTDGPU_PARAM_IN(zstdgpu_Forward_BitBuffer) inBuffer)
{
    ZSTDGPU_ASSERT(0 == (inBuffer.bitcnt & 7));
    return (inBuffer.offset << 2) - (inBuffer.bitcnt >> 3);
}

static inline void zstdgpu_Forward_BitBuffer_Skip(ZSTDGPU_PARAM_INOUT(zstdgpu_Forward_BitBuffer) inoutBuffer, uint32_t bytecnt)
{
    ZSTDGPU_ASSERT(0 == (inoutBuffer.bitcnt & 7));
    ZSTDGPU_ASSERT(inoutBuffer.datasz >= zstdgpu_Forward_BitBuffer_GetByteOffset(inoutBuffer) + bytecnt);

#if 1
    const uint32_t leftcnt = inoutBuffer.bitcnt >> 3;
    const uint32_t skipcnt = zstdgpu_MinU32(leftcnt, bytecnt);
    zstdgpu_Forward_BitBuffer_Pop(inoutBuffer, skipcnt << 3u);
    ZSTDGPU_BRANCH if (bytecnt > skipcnt)
    {
        bytecnt -= skipcnt;

        inoutBuffer.offset += bytecnt >> 2;
        inoutBuffer.bitcnt = 0;

        const uint32_t reqbits = (bytecnt & 3u) << 3u;

        ZSTDGPU_BRANCH if (reqbits > 0)
        {
            ZSTDGPU_ASSERT_MSG(inoutBuffer.offset < (inoutBuffer.bytesz >> 2), "Skip: fetch dword %u from %u-byte (%u-dwords) buffer", inoutBuffer.offset, inoutBuffer.bytesz, inoutBuffer.bytesz >> 2);

            inoutBuffer.bitbuf = (uint64_t)inoutBuffer.buffer[inoutBuffer.offset] >> reqbits;
            inoutBuffer.offset += 1;
            inoutBuffer.bitcnt = 32 - reqbits;
        }
    }
#else
    zstdgpu_Forward_BitBuffer_Refill(inoutBuffer, (bytecnt & 3) * 8);
    zstdgpu_Forward_BitBuffer_Pop(inoutBuffer, (bytecnt & 3) * 8);
    bytecnt &= ~3;

    while (bytecnt > 0)
    {
        zstdgpu_Forward_BitBuffer_Refill(inoutBuffer, 32);
        zstdgpu_Forward_BitBuffer_Pop(inoutBuffer, 32);
        bytecnt -= 4;
    }
#endif
}

static inline void zstdgpu_Forward_BitBuffer_InitWithSegment(ZSTDGPU_PARAM_INOUT(zstdgpu_Forward_BitBuffer) outBuffer, ZSTDGPU_RO_BUFFER(uint32_t) buffer, ZSTDGPU_PARAM_IN(zstdgpu_OffsetAndSize) segment, uint32_t bytesz)
{
    // init as normal buffer but set `dstdatasz == offset + srcdatasz` because we're going to skip `offset` bytes
    zstdgpu_Forward_BitBuffer_Init(outBuffer, buffer, segment.offs + segment.size, bytesz);
    zstdgpu_Forward_BitBuffer_Skip(outBuffer, segment.offs);
}

static inline void zstdgpu_Forward_BitBuffer_ByteAlign(ZSTDGPU_PARAM_INOUT(zstdgpu_Forward_BitBuffer) inoutBuffer)
{
    zstdgpu_Forward_BitBuffer_Pop(inoutBuffer, inoutBuffer.bitcnt & 7);
}

//#define ZSTDGPU_USE_REVERSED_BIT_BUFFER_BITBUF 1

typedef struct zstdgpu_Backward_BitBuffer_V0
{
    ZSTDGPU_RO_RAW_BUFFER(uint32_t) buffer;

    uint64_t bitbuf;    // VGPRs storing valid bits that are not consumed yet
    uint32_t bitcnt;    // VGPR storing the number of valid bits in `bitbuf`
    uint32_t bitcntLast;
    uint32_t lastByteOffset;    // offset of last load (pre-decrement before next load)
    uint32_t baseByteOffset;
    bool     hadlastrefill;
} zstdgpu_Backward_BitBuffer_V0;

typedef struct zstdgpu_Backward_BitBuffer
{
    ZSTDGPU_RO_RAW_BUFFER(uint32_t) buffer;

    uint64_t    bitbuf;
    uint32_t    offset;
    uint32_t    bitpos;
} zstdgpu_Backward_BitBuffer;

typedef struct zstdgpu_Backward_CmpBitBuffer
{
    zstdgpu_Backward_BitBuffer_V0   bbref;
    zstdgpu_Backward_BitBuffer      bbtst;
} zstdgpu_Backward_CmpBitBuffer;

#ifndef __hlsl_dx_compiler

static inline uint32_t reversebits(uint32_t x)
{
    x = ((x >> 1) & 0x55555555) | ((x & 0x55555555) << 1);
    x = ((x >> 2) & 0x33333333) | ((x & 0x33333333) << 2);
    x = ((x >> 4) & 0x0F0F0F0F) | ((x & 0x0F0F0F0F) << 4);
    x = ((x >> 8) & 0x00FF00FF) | ((x & 0x00FF00FF) << 8);
    x = ( x >> 16             ) | ( x               << 16);
    return x;
}

#endif

static inline void zstdgpu_Backward_BitBuffer_V0_InitWithSegment(ZSTDGPU_PARAM_INOUT(zstdgpu_Backward_BitBuffer_V0) outBuffer, ZSTDGPU_RO_RAW_BUFFER(uint32_t) buffer, ZSTDGPU_PARAM_IN(zstdgpu_OffsetAndSize) segment)
{
    const uint32_t datasz = segment.offs + segment.size;

    const uint32_t baseByteOffset = segment.offs & -4;
    const uint32_t lastByteOffset = (datasz - 1u) & -4;

    // Firstly, we assume that all the bytes read from the last dword are valid and drop only highest bits
    uint32_t bitcnt = (datasz & 3u) << 3u; // Possible: 0, 8, 16, 24
    uint32_t bitmsk = ~0u >> (32u - bitcnt);
    uint32_t bitbuf = zstdgpu_ByteOffsetLoadU32(buffer, lastByteOffset) & bitmsk;

    // Secondly, we search for the highest set bit to see how many bits are valid
    bitcnt = zstdgpu_FindFirstBitHiU32_Nonzero(bitbuf);
#ifdef ZSTDGPU_USE_REVERSED_BIT_BUFFER_BITBUF
    bitbuf <<= 32u - bitcnt;
    bitbuf = reversebits(bitbuf);
#else
    //bitmsk = ~0u >> (32u - bitcnt);
    bitmsk = (1u << bitcnt) - 1u;
    bitbuf &= bitmsk;

    const uint32_t bitcntLast = (segment.offs & 0x3u) << 3u;
    {
        const uint32_t lobitcnt = baseByteOffset == lastByteOffset ? bitcntLast : 0;
        bitcnt  -= lobitcnt;
        bitbuf >>= lobitcnt;
    }
#endif

    outBuffer.buffer = buffer;
    outBuffer.bitbuf = (uint64_t)bitbuf;
    outBuffer.bitcnt = bitcnt;
    outBuffer.bitcntLast = bitcntLast;
    outBuffer.lastByteOffset = lastByteOffset;
    outBuffer.baseByteOffset = baseByteOffset;
    outBuffer.hadlastrefill = baseByteOffset == lastByteOffset;
    //outBuffer.bytesz = bytesz;
}

static inline bool zstdgpu_Backward_BitBuffer_V0_CanRefill(ZSTDGPU_PARAM_IN(zstdgpu_Backward_BitBuffer_V0) inBuffer, uint32_t bitcnt)
{
    ZSTDGPU_ASSERT(bitcnt <= 32);
    if (inBuffer.bitcnt >= bitcnt)
    {
        return true;
    }
    else
    {
        return !inBuffer.hadlastrefill;
    }
}

// FIXME/TODO(pamartis): This refill variant generate too many instruction on GPU, need improvement
static inline void zstdgpu_Backward_BitBuffer_V0_Refill(ZSTDGPU_PARAM_INOUT(zstdgpu_Backward_BitBuffer_V0) inoutBuffer, uint32_t bitcnt)
{
    ZSTDGPU_ASSERT(bitcnt <= 32);

    if (inoutBuffer.bitcnt < bitcnt)
    {
        ZSTDGPU_ASSERT(inoutBuffer.hadlastrefill == false);

        ZSTDGPU_ASSERT(inoutBuffer.lastByteOffset >= 4);
        inoutBuffer.lastByteOffset -= 4;
        const uint32_t nextByteOffset = inoutBuffer.lastByteOffset;
        ZSTDGPU_ASSERT(nextByteOffset >= inoutBuffer.baseByteOffset);

        // how many bits we need to remove
        const uint32_t lobitcnt = nextByteOffset > inoutBuffer.baseByteOffset ? 0u : inoutBuffer.bitcntLast;
        const uint32_t hibitcnt = 32u - lobitcnt;

        const uint32_t loadValue = zstdgpu_ByteOffsetLoadU32(inoutBuffer.buffer, nextByteOffset);
        #ifdef ZSTDGPU_USE_REVERSED_BIT_BUFFER_BITBUF
            inoutBuffer.bitbuf |= (uint64_t)reversebits(loadValue) << inoutBuffer.bitcnt;
        #else
            inoutBuffer.bitbuf = (inoutBuffer.bitbuf << hibitcnt) | (loadValue >> lobitcnt);
        #endif

        inoutBuffer.bitcnt += hibitcnt;
        inoutBuffer.hadlastrefill = !(nextByteOffset > inoutBuffer.baseByteOffset);
    }
}

static inline uint32_t zstdgpu_Backward_BitBuffer_V0_Top(ZSTDGPU_PARAM_IN(zstdgpu_Backward_BitBuffer_V0) inBuffer, uint32_t bitcnt)
{
    ZSTDGPU_ASSERT(inBuffer.bitcnt >= bitcnt);
#ifdef ZSTDGPU_USE_REVERSED_BIT_BUFFER_BITBUF
    // EXPERIMENT: store "bitbuf" reversed (by employing "v_bfrev_b32" on AMD)
    // potentially two v_and_b32 on AMD because "bitcnt" is folded into a literal mask
    return (uint32_t)(inBuffer.bitbuf & ~(~0ull << bitcnt));
#else
    // potentially v_lshrrev_b64 + v_sub_nc_b32 on AMD
    return (uint32_t)(inBuffer.bitbuf >> (inBuffer.bitcnt - bitcnt));
#endif
}

static inline void zstdgpu_Backward_BitBuffer_V0_Pop(ZSTDGPU_PARAM_INOUT(zstdgpu_Backward_BitBuffer_V0) inoutBuffer, uint32_t bitcnt)
{
    ZSTDGPU_ASSERT(inoutBuffer.bitcnt >= bitcnt);
#ifdef ZSTDGPU_USE_REVERSED_BIT_BUFFER_BITBUF
    // EXPERIMENT: store "bitbuf" reversed (by employing "v_bfrev_b32" on AMD)
    // potentially v_lshrrev_b64 + v_sub_nc_b32 on AMD
    inoutBuffer.bitbuf >>= bitcnt;
    inoutBuffer.bitcnt  -= bitcnt;
#else
    // potentially v_sub_nc_b32 + v_lshrrev_b64 + two v_and_b32 on AMD because there's no v_bfm_b64 for mask
    inoutBuffer.bitbuf &= ~(~0ull << (inoutBuffer.bitcnt - bitcnt));
    inoutBuffer.bitcnt  -= bitcnt;
#endif
}

ZSTDGPU_BITBUF_DEFINE_STANDARD_METHODS(Backward_BitBuffer_V0)

static inline void zstdgpu_Backward_BitBuffer_V0_Refill_Huffman(ZSTDGPU_PARAM_INOUT(zstdgpu_Backward_BitBuffer_V0) inoutBuffer, uint32_t bitcnt, uint32_t extrabits)
{
    if (inoutBuffer.hadlastrefill == false)
    {
        zstdgpu_Backward_BitBuffer_V0_Refill(inoutBuffer, bitcnt);
    }

    if (inoutBuffer.bitcnt < bitcnt)
    {
        inoutBuffer.bitcnt += extrabits;    // simply increment counter because upper bits are zeros
    }
}

static inline uint32_t zstdgpu_Backward_BitBuffer_V0_Get_Huffman(ZSTDGPU_PARAM_INOUT(zstdgpu_Backward_BitBuffer_V0) inoutBuffer, uint32_t bitcnt, uint32_t extrabits)
{
    if (inoutBuffer.hadlastrefill == false)
    {
        zstdgpu_Backward_BitBuffer_V0_Refill(inoutBuffer, bitcnt);
    }

    if (inoutBuffer.bitcnt < bitcnt)
    {
        inoutBuffer.bitcnt += extrabits;    // simply increment counter because upper bits are zeros
        inoutBuffer.bitbuf <<= extrabits;
    }

    uint32_t result = zstdgpu_Backward_BitBuffer_V0_Top(inoutBuffer, bitcnt);
    zstdgpu_Backward_BitBuffer_V0_Pop(inoutBuffer, bitcnt);
    return result;
}

// NOTE(jweinste): Backwards bitstream that loads aligned 64-bit elements (instead of 32-bit elements) per-lane needing refill.
// Since table-based Huffman decoding can "peek" more bits than it consumes per literal,
// this does require some more ALU for "spare" bit juggling.
struct zstdgpu_HuffmanStream
{
    ZSTDGPU_RO_RAW_BUFFER(uint32_t) buffer;
    uint32_t finalByteOffset;
    uint32_t lastByteOffset;

    uint32_t dataSpare;
    uint32_t numBitsSpare; // always strictly < maxBitsPerCode

    // Available bits are stored against the high-end of the U64.
    // This initially felt natural since the bitstream is read from MSB to LSB.
    // Example: if there is one 5-bit code left (numBits0 = 5) with value 0b11111, then data0 = 0xF800'0000'0000'0000 (not 0x1F).
    //
    // @last_peek: On the (potentially more than just the) last call to GetFromFetched(), there might be < maxBitsPerCode available
    // (only the actual number of bits for the last code), but every U64 that at contains at least one useful byte would already have
    // been loaded. When that last U64 is read (which may be in InitWithSegment()), we set numBits0 to UINT_MAX so the next
    // (and any subsequent reasonable amount) of GetFromFetched() do not enter the branch.
    uint64_t data0;
    uint32_t numBits0;

    uint32_t maxBitsPerCode;
    uint32_t _32MinusMaxBitsPerCode;

    uint64_t data1; // destination of fetches
    bool needsFetchSoon; // "soon" roughly means every 4 literals
};

// After zstdgpu_HuffmanStream_InitWithSegment or this function is called, it is safe to do 4 calls to
// a zstdgpu_HuffmanStream_GetFromFetched+zstdgpu_HuffmanStream_Consume pair,
// since each of those can consume up to 11 bits, and each fetch loads 64 bits.
static inline void zstdgpu_HuffmanStream_ConditionalFetch(ZSTDGPU_PARAM_INOUT(zstdgpu_HuffmanStream) stream)
{
    if (stream.needsFetchSoon & (stream.finalByteOffset < stream.lastByteOffset))
    {
        const uint32_t loadByteOffset = stream.lastByteOffset - sizeof(uint64_t);
        stream.lastByteOffset = loadByteOffset;
        stream.data1 = zstdgpu_ByteOffsetLoadU64(stream.buffer, loadByteOffset);
    }
    stream.needsFetchSoon = false;
}

static inline void zstdgpu_HuffmanStream_InitWithSegment(ZSTDGPU_PARAM_INOUT(zstdgpu_HuffmanStream) stream, ZSTDGPU_RO_RAW_BUFFER(uint32_t) buffer, ZSTDGPU_PARAM_IN(zstdgpu_OffsetAndSize) segment, ZSTDGPU_PARAM_IN(uint32_t) maxBitsPerCode)
{
    // NOTE(jweinste): doing a single DWORD load here may reduce codesize/ALU here in the once-called InitWithSegment(),
    // but we don't since we must setup 8-byte alignment for subsequent fetches.

    const uint32_t lastByteIdx = (segment.offs + segment.size) - 1; // Byte index containing the flag.
    const uint32_t finalByteOffsetForU64 = segment.offs & -8;
    const uint32_t lastByteOffsetForU64 = lastByteIdx & -8;
    uint64_t data64 = zstdgpu_ByteOffsetLoadU64(buffer, lastByteOffsetForU64);

    // How many extra bytes we read.
    const uint32_t oobByteCount = 7 - (lastByteIdx & 7);
    // Shift left by [0:56] to put the byte with the flag on top.
    const uint32_t oobBitCount = oobByteCount * 8;
    data64 <<= oobBitCount;
    // Count number of leading zero bits above the flag (result in [0:7]).
    // There is no 64-bit version of v_clz_i32_u32 and uint32_t(data64 >> 32) is free since U64 is a pair of VGPRs.
    // Add one (reverse-subtract by 32, not 31) to also shift out the flag itself.
    const uint32_t nonDataBitCount = 32 - zstdgpu_FindFirstBitHiU32_Nonzero(uint32_t(data64 >> 32));
    data64 <<= nonDataBitCount;
    const uint32_t keptBitCount = 64 - (oobBitCount + nonDataBitCount); // could be 0

    stream.buffer          = buffer;
    stream.finalByteOffset = finalByteOffsetForU64;
    stream.lastByteOffset  = lastByteOffsetForU64;

    stream.dataSpare    = 0;
    stream.numBitsSpare = 0;

    stream.data0    = data64;
    stream.numBits0 = (finalByteOffsetForU64 == lastByteOffsetForU64) ? uint32_t(-1) : keptBitCount; // see @last_peek comment

    stream.maxBitsPerCode         = maxBitsPerCode;
    stream._32MinusMaxBitsPerCode = 32 - maxBitsPerCode;

    ZSTDGPU_ASSERT(1 <= maxBitsPerCode && maxBitsPerCode <= 11);

    stream.data1          = 0;
    stream.needsFetchSoon = true;
    zstdgpu_HuffmanStream_ConditionalFetch(stream);
}

static inline uint32_t zstdgpu_HuffmanStream_GetFromFetched(ZSTDGPU_PARAM_INOUT(zstdgpu_HuffmanStream) stream)
{
    // NOTE(jweinste): a ZSTDGPU_BRANCH attribute may make the current RDNA3 compiler
    // put the `s_waitcnt vmcnt(0)` immediately after the load in zstdgpu_HuffmanStream_ConditionalFetch.
    // It is desired for the in-flight load to overlap other instructions.
    // The branch may already be flattened without ZSTDGPU_FLATTEN, but add it for good measure.
    ZSTDGPU_FLATTEN if (stream.numBits0 < stream.maxBitsPerCode)
    {
        ZSTDGPU_ASSERT(!stream.needsFetchSoon);
        ZSTDGPU_ASSERT(stream.numBitsSpare == 0);
        ZSTDGPU_ASSERT(((stream.finalByteOffset | stream.lastByteOffset) & 7) == 0);
        ZSTDGPU_ASSERT(stream.finalByteOffset <= stream.lastByteOffset);

        stream.dataSpare      = uint32_t(stream.data0 >> 32);
        stream.numBitsSpare   = stream.numBits0;
        stream.data0          = stream.data1;
        // Ideally this compare+select is done once at the top of a multi-literal-decode loop:
        stream.numBits0       = (stream.finalByteOffset == stream.lastByteOffset) ? uint32_t(-1) : 64; // see @last_peek comment
        stream.needsFetchSoon = true;
    }

    const uint32_t k = stream._32MinusMaxBitsPerCode;
    const uint32_t data0_hiShift = k + stream.numBitsSpare;
    const uint32_t data0_hi = uint32_t(stream.data0 >> 32); // High U32 extract is free. U64 shift slower than U32. maxBitsPerCode <= 11.
    ZSTDGPU_ASSERT(data0_hiShift < 32u);
    return (stream.dataSpare >> k) | (data0_hi >> data0_hiShift);
}

static inline void zstdgpu_HuffmanStream_Consume(ZSTDGPU_PARAM_INOUT(zstdgpu_HuffmanStream) stream, ZSTDGPU_PARAM_IN(int) actualBitCount)
{
    ZSTDGPU_ASSERT(stream.maxBitsPerCode >= uint32_t(actualBitCount));

    int ns = stream.numBitsSpare;
    uint32_t data0Consumed = zstdgpu_MaxI32(0, actualBitCount - ns);
    stream.numBitsSpare    = zstdgpu_MaxI32(0, ns - actualBitCount);
    stream.dataSpare <<= actualBitCount;

    stream.numBits0 -= data0Consumed;
    stream.data0 <<= data0Consumed;
}

static inline void zstdgpu_Backward_BitBuffer_Init(ZSTDGPU_PARAM_INOUT(zstdgpu_Backward_BitBuffer) outBitBuffer, ZSTDGPU_RO_RAW_BUFFER(uint32_t) buffer, ZSTDGPU_PARAM_IN(zstdgpu_OffsetAndSize) segment)
{
    const uint32_t endbyte = segment.offs + segment.size - 1u;

    outBitBuffer.buffer = buffer;
    outBitBuffer.offset = endbyte & -4;
    outBitBuffer.bitbuf = zstdgpu_ByteOffsetLoadU32(buffer, outBitBuffer.offset);
    outBitBuffer.bitpos = 56u - ((endbyte & 3u) << 3u);
}

static inline bool zstdgpu_Backward_BitBuffer_CanRefill(ZSTDGPU_PARAM_IN(zstdgpu_Backward_BitBuffer) inBuffer, uint32_t bitcnt)
{
    ZSTDGPU_UNUSED(inBuffer);
    ZSTDGPU_UNUSED(bitcnt);
    ZSTDGPU_BREAK(); // TODO
    return true;
}

static inline void zstdgpu_Backward_BitBuffer_Refill(ZSTDGPU_PARAM_INOUT(zstdgpu_Backward_BitBuffer) inoutBuffer, uint32_t bitcnt)
{
    ZSTDGPU_UNUSED(bitcnt);

    // Refill is going to advance `offset` by 2 elements in case of 64 bits, but we don't handle it.
    ZSTDGPU_ASSERT(inoutBuffer.bitpos <= 63);

    // advance the offset by the number of full uints consumed in `bitbuf`
    // which is determined by the number of consumed bits in `bitpos`
    inoutBuffer.offset -= (inoutBuffer.bitpos >> 5u) * 4;

    // we mask `bitpos` so that it's either `32` or `0` to determine how many bits should be replaced
    // by newer bits loaded into lower 32-bits, then we load lower bits unconditionally,
    // so if `offset` was advanced above -- it's new bits, or it's just the same bits that are already loaded.
    //
    // NOTE (pamartis): on GPU, since bitbuf is usually 2 VGPRs, lower VGPR is alway "reloaded" but higher VGPR is either
    // stays the same of becomes lower VGPR (because of exactly 32-bit shift).
    //
    // TODO (pamartis): Because of the above, try storing bitbuf as 2 VGPRs as 2 explicit uint32_t values,
    // so "left shift" and "or" are avoided.
    inoutBuffer.bitbuf = (inoutBuffer.bitbuf << (inoutBuffer.bitpos & ~31u)) | zstdgpu_ByteOffsetLoadU32(inoutBuffer.buffer, inoutBuffer.offset);

    // we update `bitpos` so that it contains <= `31` bit
    inoutBuffer.bitpos &= 31u;
}

static inline uint32_t zstdgpu_Backward_BitBuffer_Top(ZSTDGPU_PARAM_IN(zstdgpu_Backward_BitBuffer) inBitBuffer, uint32_t bitcnt)
{
    ZSTDGPU_ASSERT(inBitBuffer.bitpos + bitcnt <= 64u);
    ZSTDGPU_ASSERT(bitcnt <= 64u - 31u);

    // shift consumed bits away
    const uint64_t remaining = inBitBuffer.bitbuf << inBitBuffer.bitpos;

    // return remaining >> (64u - bitcnt);
    // NOTE(pamartis): we replaced the above expression with the below expression to make sure `bitcnt == 0` works
    return (uint32_t)((remaining >> 1u) >> (63u - bitcnt));
}

static inline void zstdgpu_Backward_BitBuffer_Pop(ZSTDGPU_PARAM_INOUT(zstdgpu_Backward_BitBuffer) inoutBuffer, uint32_t bitcnt)
{
    inoutBuffer.bitpos += bitcnt;
}

static inline void zstdgpu_Backward_BitBuffer_InitWithSegment(ZSTDGPU_PARAM_INOUT(zstdgpu_Backward_BitBuffer) outBitBuffer, ZSTDGPU_RO_RAW_BUFFER(uint32_t) buffer, ZSTDGPU_PARAM_IN(zstdgpu_OffsetAndSize) segment)
{
    zstdgpu_Backward_BitBuffer_Init(outBitBuffer, buffer, segment);

    zstdgpu_Backward_BitBuffer_Refill(outBitBuffer, 32u);

    const uint64_t bitmask = zstdgpu_LoBitFieldWideMaskU64(64u - outBitBuffer.bitpos);
    outBitBuffer.bitbuf &= bitmask;
    const uint32_t highbit = zstdgpu_FindFirstBitHiU64(outBitBuffer.bitbuf);
    outBitBuffer.bitpos = 64u - highbit;
}

ZSTDGPU_BITBUF_DEFINE_STANDARD_METHODS(Backward_BitBuffer)

/*
 * Below is the implementation of the backward bit buffer that compares two implementation for correctness
 */
#ifndef ZSTDGPU_BACKWARD_BITBUF_REF
#   define ZSTDGPU_BACKWARD_BITBUF_REF(method) zstdgpu_Backward_BitBuffer_V0_##method
#else
#   error `ZSTDGPU_BACKWARD_BITBUF_REF` must not be defined.
#endif

#ifndef ZSTDGPU_BACKWARD_BITBUF_TST
#   define ZSTDGPU_BACKWARD_BITBUF_TST(method) zstdgpu_Backward_BitBuffer_##method
#else
#   error `ZSTDGPU_BACKWARD_BITBUF_TST` must not be defined.
#endif

static inline void zstdgpu_Backward_CmpBitBuffer_InitWithSegment(ZSTDGPU_PARAM_INOUT(zstdgpu_Backward_CmpBitBuffer) outBuffer, ZSTDGPU_RO_RAW_BUFFER(uint32_t) buffer, ZSTDGPU_PARAM_IN(zstdgpu_OffsetAndSize) segment)
{
    ZSTDGPU_BACKWARD_BITBUF_REF(InitWithSegment)(outBuffer.bbref, buffer, segment);
    ZSTDGPU_BACKWARD_BITBUF_TST(InitWithSegment)(outBuffer.bbtst, buffer, segment);
}

static inline bool zstdgpu_Backward_CmpBitBuffer_CanRefill(ZSTDGPU_PARAM_IN(zstdgpu_Backward_CmpBitBuffer) inBuffer, uint32_t bitcnt)
{
    const bool resultRef = ZSTDGPU_BACKWARD_BITBUF_REF(CanRefill)(inBuffer.bbref, bitcnt);
    const bool resultTst = ZSTDGPU_BACKWARD_BITBUF_TST(CanRefill)(inBuffer.bbtst, bitcnt);
    ZSTDGPU_ASSERT(resultRef == resultTst);
    return resultRef;
}

static inline void zstdgpu_Backward_CmpBitBuffer_Refill(ZSTDGPU_PARAM_INOUT(zstdgpu_Backward_CmpBitBuffer) inoutBuffer, uint32_t bitcnt)
{
    ZSTDGPU_BACKWARD_BITBUF_REF(Refill)(inoutBuffer.bbref, bitcnt);
    ZSTDGPU_BACKWARD_BITBUF_TST(Refill)(inoutBuffer.bbtst, bitcnt);
}

static inline uint32_t zstdgpu_Backward_CmpBitBuffer_Top(ZSTDGPU_PARAM_IN(zstdgpu_Backward_CmpBitBuffer) inBuffer, uint32_t bitcnt)
{
    const uint32_t resultRef = ZSTDGPU_BACKWARD_BITBUF_REF(Top)(inBuffer.bbref, bitcnt);
    const uint32_t resultTst = ZSTDGPU_BACKWARD_BITBUF_TST(Top)(inBuffer.bbtst, bitcnt);
    ZSTDGPU_ASSERT(resultRef == resultTst);
    return resultRef;
}

static inline void zstdgpu_Backward_CmpBitBuffer_Pop(ZSTDGPU_PARAM_INOUT(zstdgpu_Backward_CmpBitBuffer) inoutBuffer, uint32_t bitcnt)
{
    ZSTDGPU_BACKWARD_BITBUF_REF(Pop)(inoutBuffer.bbref, bitcnt);
    ZSTDGPU_BACKWARD_BITBUF_TST(Pop)(inoutBuffer.bbtst, bitcnt);
}

ZSTDGPU_BITBUF_DEFINE_STANDARD_METHODS(Backward_CmpBitBuffer)

#undef ZSTDGPU_BACKWARD_BITBUF_REF
#undef ZSTDGPU_BACKWARD_BITBUF_TST

#undef ZSTDGPU_BITBUF_DEFINE_STANDARD_METHODS

typedef struct zstdgpu_FseInfo
{
    uint32_t fseProbCountAndAccuracyLog2;   //<  [7:0] - `The number of probabilities` (== 256 is considered a corruption according to the reference parser).
                                            //< [15:8] - `accuracyLog2` defining the size of FSE table as `1 << accuracyLog2`
} zstdgpu_FseInfo;

static zstdgpu_FseInfo zstdgpu_CreateFseInfo(uint32_t symbolCount, uint32_t accuracyLog2)
{
    zstdgpu_FseInfo info;
    info.fseProbCountAndAccuracyLog2 = symbolCount | (accuracyLog2 << 8);
    return info;
}

static uint32_t zstdgpu_ComputeFseIndexHufW(uint32_t indexHufW, uint32_t /* cmpBlockCount */)
{
    return kzstdgpu_FseRleTableCount + indexHufW;
}

static uint32_t zstdgpu_ComputeFseIndexLLen(uint32_t indexLLen, uint32_t cmpBlockCount)
{
    return kzstdgpu_FseRleTableCount + cmpBlockCount + indexLLen;
}

static uint32_t zstdgpu_ComputeFseIndexOffs(uint32_t indexOffs, uint32_t cmpBlockCount)
{
    return kzstdgpu_FseRleTableCount + (2 * cmpBlockCount + 1) + indexOffs;
}

static uint32_t zstdgpu_ComputeFseIndexMLen(uint32_t indexMLen, uint32_t cmpBlockCount)
{
    return kzstdgpu_FseRleTableCount + (3 * cmpBlockCount + 2) + indexMLen;
}

/*
 *  Per-table strides of the FSE probability buffer. Each is the largest symbol count a table of that type
 *  can legally carry, rounded up: Huffman weights <= 13, LL 36, OF 32 (offset codes up to 31) and ML 53.
 *  The header parser stops a table at its stride, so a corrupt one cannot spill into the next table.
 *  Sizing every table to `kzstdgpu_MaxCount_FseProbs` instead cost 512 bytes per compressed block.
 */
static const uint32_t kzstdgpu_FseProbStride_HufW = 16;
static const uint32_t kzstdgpu_FseProbStride_LLen = 40;
static const uint32_t kzstdgpu_FseProbStride_Offs = 40;
static const uint32_t kzstdgpu_FseProbStride_MLen = 56;

// Total probability entries for a batch: one table of each type per compressed block, plus the default LL, OF
// and ML tables (Huffman weights have no default).
static uint32_t zstdgpu_FseProbCount(uint32_t cmpBlockCount)
{
    return cmpBlockCount * kzstdgpu_FseProbStride_HufW
         + (cmpBlockCount + 1u) * (kzstdgpu_FseProbStride_LLen + kzstdgpu_FseProbStride_Offs + kzstdgpu_FseProbStride_MLen);
}

// Offset of a table's probabilities. `fseIndex` is a non-RLE table index from `zstdgpu_ComputeFseIndex*`; the
// probability tables follow the same type-major order.
static uint32_t zstdgpu_FseProbOffset(uint32_t fseIndex, uint32_t cmpBlockCount)
{
    const uint32_t j = fseIndex - kzstdgpu_FseRleTableCount;
    if (j < cmpBlockCount)
        return j * kzstdgpu_FseProbStride_HufW;

    uint32_t base = cmpBlockCount * kzstdgpu_FseProbStride_HufW;
    if (j < 2u * cmpBlockCount + 1u)
        return base + (j - cmpBlockCount) * kzstdgpu_FseProbStride_LLen;

    base += (cmpBlockCount + 1u) * kzstdgpu_FseProbStride_LLen;
    if (j < 3u * cmpBlockCount + 2u)
        return base + (j - (2u * cmpBlockCount + 1u)) * kzstdgpu_FseProbStride_Offs;

    base += (cmpBlockCount + 1u) * kzstdgpu_FseProbStride_Offs;
    return base + (j - (3u * cmpBlockCount + 2u)) * kzstdgpu_FseProbStride_MLen;
}

// The symbol capacity of a table's probabilities, i.e. its stride.
static inline uint32_t zstdgpu_FseProbStride(uint32_t fseIndex, uint32_t cmpBlockCount)
{
    const uint32_t j = fseIndex - kzstdgpu_FseRleTableCount;
    return j < cmpBlockCount               ? kzstdgpu_FseProbStride_HufW
         : j < 2u * cmpBlockCount + 1u     ? kzstdgpu_FseProbStride_LLen
         : j < 3u * cmpBlockCount + 2u     ? kzstdgpu_FseProbStride_Offs
                                           : kzstdgpu_FseProbStride_MLen;
}

static uint32_t zstdgpu_ComputeFseDataStartHufW(uint32_t indexHufW, uint32_t /* cmpBlockCount */)
{
    return kzstdgpu_FseRleTableCount + indexHufW * kzstdgpu_FseElemMaxCount_HufW;
}

static uint32_t zstdgpu_ComputeFseDataStartLLen(uint32_t indexLLen, uint32_t cmpBlockCount)
{
    return kzstdgpu_FseRleTableCount + cmpBlockCount * kzstdgpu_FseElemMaxCount_HufW + indexLLen * kzstdgpu_FseElemMaxCount_LLen;
}

static uint32_t zstdgpu_ComputeFseDataStartOffs(uint32_t indexOffs, uint32_t cmpBlockCount)
{
    return (kzstdgpu_FseRleTableCount + kzstdgpu_FseElemMaxCount_LLen) + cmpBlockCount * (kzstdgpu_FseElemMaxCount_HufW + kzstdgpu_FseElemMaxCount_LLen) + indexOffs * kzstdgpu_FseElemMaxCount_Offs;
}

static uint32_t zstdgpu_ComputeFseDataStartMLen(uint32_t indexMLen, uint32_t cmpBlockCount)
{
    return (kzstdgpu_FseRleTableCount + kzstdgpu_FseElemMaxCount_LLen + kzstdgpu_FseElemMaxCount_Offs) + cmpBlockCount * (kzstdgpu_FseElemMaxCount_HufW + kzstdgpu_FseElemMaxCount_LLen + kzstdgpu_FseElemMaxCount_Offs) + indexMLen * kzstdgpu_FseElemMaxCount_MLen;
}

static uint32_t zstdgpu_ComputeFseDataStartFromFseIndexLLen(uint32_t fseIndex, uint32_t cmpBlockCount)
{
    return (fseIndex < kzstdgpu_FseRleTableCount) ? fseIndex
                                                  : zstdgpu_ComputeFseDataStartLLen(fseIndex - zstdgpu_ComputeFseIndexLLen(0, cmpBlockCount), cmpBlockCount);
}

static uint32_t zstdgpu_ComputeFseDataStartFromFseIndexOffs(uint32_t fseIndex, uint32_t cmpBlockCount)
{
    return (fseIndex < kzstdgpu_FseRleTableCount) ? fseIndex
                                                  : zstdgpu_ComputeFseDataStartOffs(fseIndex - zstdgpu_ComputeFseIndexOffs(0, cmpBlockCount), cmpBlockCount);
}

static uint32_t zstdgpu_ComputeFseDataStartFromFseIndexMLen(uint32_t fseIndex, uint32_t cmpBlockCount)
{
    return (fseIndex < kzstdgpu_FseRleTableCount) ? fseIndex
                                                  : zstdgpu_ComputeFseDataStartMLen(fseIndex - zstdgpu_ComputeFseIndexMLen(0, cmpBlockCount), cmpBlockCount);
}

typedef struct zstdgpu_CompressedBlockData
{
    zstdgpu_OffsetAndSize literal;   //< The offset and the size of the uncompressed literal
                                    //< RAW/RLE literal -- the offset in the source compressed data stream
                                    //< CMP literal -- the offset in the uncompressed data stream

    uint32_t litStreamIndex;  //< CONSIDER REMOVING: The starting index of Huffman compressed literal streams in `compressedLiteralRefs`
    uint32_t seqStreamIndex;
} zstdgpu_CompressedBlockData;

static inline void zstdgpu_Init_CompressedBlockData(ZSTDGPU_PARAM_INOUT(zstdgpu_CompressedBlockData) outBlockData)
{
    zstdgpu_Init_OffsetAndSize(outBlockData.literal);

    outBlockData.litStreamIndex = ~0u;
    outBlockData.seqStreamIndex = ~0u;
}

/**
 *  Per-frame decode start state: four consecutive dwords per frame in a plain `uint32_t` buffer, zeroed by the
 *  memset pass at the start of stage 2. A partial decode's resumed frame (frame 0) is then seeded from the
 *  resume record (`kzstdgpu_ResumeRecord_Offset1..Cursor`, in the same order).
 *
 *  All-zero means "the frame starts at its beginning", which is unambiguous because a valid `offset1` is at
 *  least `1 + 3` in the biased encoding and therefore never zero.
 *
 *  `offset1/2/3` are stored in the same biased-by-3 encoding that `PerSeqStreamFinalOffset*` uses,
 *  so they move between the two without conversion.
 */
#define kzstdgpu_FrameResumeDwordCount      4u

#define zstdgpu_FrameResumeOffset1(frameIdx)        ((frameIdx) * kzstdgpu_FrameResumeDwordCount + 0u)
#define zstdgpu_FrameResumeOffset2(frameIdx)        ((frameIdx) * kzstdgpu_FrameResumeDwordCount + 1u)
#define zstdgpu_FrameResumeOffset3(frameIdx)        ((frameIdx) * kzstdgpu_FrameResumeDwordCount + 2u)
#define zstdgpu_FrameResumeOutputCursor(frameIdx)   ((frameIdx) * kzstdgpu_FrameResumeDwordCount + 3u)

/**
 *  `kzstdgpu_BlockWindowSkipFrame` as a frame's first block ordinal means "decode nothing from this frame" -- a
 *  partial decode's resumed frame that the previous request already finished. It is NOT the same as a start past
 *  the last block, which would still re-parse table-defining blocks.
 */
#define kzstdgpu_BlockWindowSkipFrame       0xffffffffu

/**
 *  Whether `blockOrdinal` lies in the window `[blockStart, blockStart + blockLimit)`, with a
 *  `blockLimit` of 0 meaning "to the end of the frame". The end is never formed as
 *  `blockStart + blockLimit`, which wraps in 32 bits for a large limit and would make the window
 *  empty. The skip sentinel is handled by the caller.
 */
static inline uint32_t zstdgpu_BlockWindowContains(uint32_t blockOrdinal, uint32_t blockStart, uint32_t blockLimit)
{
    return (blockOrdinal >= blockStart && (0u == blockLimit || blockOrdinal - blockStart < blockLimit)) ? 1u : 0u;
}

/**
 *  Partial decode: a request may stop part-way through its LAST frame and resume it in its FIRST frame on the
 *  next request (see `zstdgpu_SetupPartialDecode`). What carries between the two is one resume record, held by
 *  the caller between requests and laid out as below. Block positions are frame-relative ORDINALS, so the
 *  record stays valid wherever the frame's bytes sit in the next request's input buffer.
 *
 *   - `Valid`: the frame is incomplete and the next request resumes it. Holds the tag the next request expects
 *     (`resumeTag`), or 0; a record whose tag does not match is treated as invalid.
 *   - `NextOrdinal`: the first block the next request decodes.
 *   - `Offset1..3`, `Cursor`: repeat offsets on entry to that block (biased by 3, as `PerSeqStreamFinalOffset*`)
 *     and its output offset within the frame. They are consecutive and in the order of the per-frame resume
 *     state (`zstdgpu_FrameResume*`), so a single copy seeds the resumed frame.
 *   - `Def*`: ordinals of the last blocks before `NextOrdinal` that defined the Huffman table and the LL, OF
 *     and ML FSE tables (`~0` for none). A resumed block may reuse those tables (`Treeless_Literals_Block`,
 *     `Repeat_Mode`), so the next request re-parses just these blocks for their tables.
 */
#define kzstdgpu_ResumeRecordDwordCount     16u
#define kzstdgpu_ResumeRecord_Valid         0u
#define kzstdgpu_ResumeRecord_NextOrdinal   1u
#define kzstdgpu_ResumeRecord_Offset1       2u
#define kzstdgpu_ResumeRecord_Offset2       3u
#define kzstdgpu_ResumeRecord_Offset3       4u
#define kzstdgpu_ResumeRecord_Cursor        5u
#define kzstdgpu_ResumeRecord_DefHuf        6u
#define kzstdgpu_ResumeRecord_DefLLen       7u
#define kzstdgpu_ResumeRecord_DefOffs       8u
#define kzstdgpu_ResumeRecord_DefMLen       9u

/**
 *  The library's internal partial-decode state: a copy of the caller's record (copied in before stage 0 and
 *  back out after stage 2, so no shader binds caller memory), followed by the last frame's block window as
 *  chosen in stage 0 and reproduced in stage 1.
 */
#define kzstdgpu_PartialDecodeStateDwordCount   32u
#define kzstdgpu_PartialDecode_WindowStart      16u     // first block ordinal of the last frame's window
#define kzstdgpu_PartialDecode_WindowCount      17u     // block ordinals in the window (may be 0)
#define kzstdgpu_PartialDecode_EntropyOnlyCount 18u     // table-defining blocks re-parsed ahead of the window
#define kzstdgpu_PartialDecode_WindowReachesEnd 19u     // the window took the frame's last block

// `partialFlags` root constant of the frame parser.
#define kzstdgpu_PartialDecodeFlag_ResumeFirstFrame 1u  // frame 0 resumes from the record
#define kzstdgpu_PartialDecodeFlag_LastFramePartial 2u  // the last frame stops at `lastFrameLimit`
#define kzstdgpu_PartialDecodeFlag_PlanLastFrame    4u  // this dispatch chooses the last frame's window
#define kzstdgpu_PartialDecodeFlag_KeepResumedStatus 8u // frame status spans the batch: a resumed frame keeps an earlier failure

// Which entropy tables a compressed block defines rather than reuses (`BlockTableDefs`).
#define kzstdgpu_BlockTableDef_Huf  1u
#define kzstdgpu_BlockTableDef_LLen 2u
#define kzstdgpu_BlockTableDef_Offs 4u
#define kzstdgpu_BlockTableDef_MLen 8u

typedef struct zstdgpu_LitStreamInfo
{
    zstdgpu_OffsetAndSize src;       //< offset and size of the compressed literal stream in the source compressed data
    zstdgpu_OffsetAndSize dst;       //< offset and size of the decompressed literal stream in the transient uncompressed literal buffer
} zstdgpu_LitStreamInfo;

typedef struct zstdgpu_SeqStreamInfo
{
    zstdgpu_OffsetAndSize    src;        //< The offset and size of compressed sequence in the source(original, compressed) blob (in bytes)

    // TODO: consider storing each of offsets in a separate stream, so the index propagation can be done per stream in parallel,
    // but this would require "compaction" to be done in "Parse" phase.
    // also need to remove indices from `zstdgpu_CompressedBlockData`
    uint32_t                fseLLen;    //< The index of FSE table to decode LLen
    uint32_t                fseOffs;    //< The index of FSE table to decode Offs
    uint32_t                fseMLen;    //< The index of FSE table to decode MLen
    uint32_t                blockId;    //< The index of parent compressed block
} zstdgpu_SeqStreamInfo;

static inline uint32_t zstdgpu_GetLookbackBlockCount(uint32_t elemCount)
{
    return ZSTDGPU_TG_COUNT(elemCount, kzstdgpu_WaveSize_Min);
}

static inline uint32_t zstdgpu_InitResources_GetDispatchSizeX(uint32_t initResourceStage)
{
    uint32_t maxThreads = 1; // Counter init is single-threaded (struct assignment)

    if (initResourceStage == 1)
    {
        // should be sufficient for default LLen Prob table
        if (maxThreads < kzstdgpu_FseDefaultProbCount_LLen)
            maxThreads = kzstdgpu_FseDefaultProbCount_LLen;

        // should be sufficient for default Offs Prob table
        if (maxThreads < kzstdgpu_FseDefaultProbCount_Offs)
            maxThreads = kzstdgpu_FseDefaultProbCount_Offs;

        // should be sufficient for default MLen Prob table
        if (maxThreads < kzstdgpu_FseDefaultProbCount_MLen)
            maxThreads = kzstdgpu_FseDefaultProbCount_MLen;

        // should be sufficient for RLE FSE table entries
        if (maxThreads < kzstdgpu_FseRleTableCount)
            maxThreads = kzstdgpu_FseRleTableCount;
    }
    return (maxThreads + kzstdgpu_TgSizeX_InitCounters - 1) / kzstdgpu_TgSizeX_InitCounters;
}

#include "srt_headers/zstdgpu_srt_structs.h"

#endif // #define ZSTDGPU_STRUCTS_H
