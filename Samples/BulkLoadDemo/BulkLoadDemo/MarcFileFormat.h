//
// Copyright (c) Microsoft. All rights reserved.
// This code is licensed under the MIT License (MIT).
// THIS CODE IS PROVIDED *AS IS* WITHOUT WARRANTY OF
// ANY KIND, EITHER EXPRESS OR IMPLIED, INCLUDING ANY
// IMPLIED WARRANTIES OF FITNESS FOR A PARTICULAR
// PURPOSE, MERCHANTABILITY, OR NON-INFRINGEMENT.
//

#pragma once

#include "../Core/Math/Common.h"
#include "../Model/ModelLoader.h"

//
// This describes the on-disk format of a .marc file.
//
// Broadly, the file is laid out as follows:
//
// Header
// Textures
// Unstructured GPU Data
// CPU Data
//

namespace marc
{
    using Math::Matrix4;
    using Renderer::MaterialConstantData;

    constexpr uint16_t CURRENT_MARC_FILE_VERSION = 2u;

    //
    // Supported compression formats.  See Region.
    //
    enum class Compression : uint16_t
    {
        None = 0,
        GDeflate = 1,
        Zlib = 2,
        Zstd = 3,
    };

    //
    // A pointer/offset.  On disk, this is an offset relative to the containing
    // region (or the start of the file if this Ptr is stored in the header.)
    // After the data has been loaded, the offsets are fixed up and converted
    // into typed pointers.
    //
    template<typename T>
    union Ptr
    {
        uint32_t Offset;
        T* Ptr;
    };

    //
    // An array - stored as a Ptr, with overloaded array access operators.
    //
    template<typename T>
    struct Array
    {
        Ptr<T> Data;

        T& operator[] (size_t index)
        {
            return Data.Ptr[index];
        }

        T const& operator[] (size_t index) const
        {
            return Data.Ptr[index];
        }
    };

    //
    // A 'Region' describes a part of the file that can be read with a single
    // DirectStorage request.  Each region can choose its own compression
    // format.
    //    
    template<typename T>
    struct Region
    {
        Compression Compression;
        Ptr<T> Data; // (on disk this is compressed, in memory it is uncompressed)
        uint32_t CompressedSize;
        uint32_t UncompressedSize;
    };

    // A Region that's loaded into GPU memory (and therefore cannot have a typed
    // pointer)
    using GpuRegion = Region<void>;

    //
    // The Header is the fixed sized part of the file that contains references
    // to the CPU metadata and the CPU data.
    //
    struct Header
    {
        char Id[4];       // "MARC"
        uint16_t Version; // CURRENT_MARC_FILE_VERSION

        // The format MiniArchive was asked to use. Pieces that got bigger when
        // compressed are stored uncompressed instead (see Region).
        Compression Compression;

        // No request on the GPU queue needed to load this archive writes more
        // than this many bytes. MiniArchive's -maxrequestsize option sets it.
        uint32_t MaxRequestSize;

        Region<struct CpuMetadataHeader> CpuMetadata;
        Region<struct CpuDataHeader> CpuData;

        float BoundingSphere[4];
        float MinPos[3];
        float MaxPos[3];
    };

    //
    // Data that's too large for a single request is split into chunks. Chunk i
    // is compressed on its own, and decompresses to the bytes that start at
    // i * Header::MaxRequestSize. Only the last chunk can be smaller.
    //
    struct ChunkedRegion
    {
        uint32_t UncompressedSize;
        uint32_t NumChunks;
        Array<Region<void>> Chunks;
    };

    //
    // Some rows of one subresource of a texture, loaded with a single
    // DSTORAGE_REQUEST_DESTINATION_TEXTURE_REGION request.
    //
    // The Region box always covers whole blocks of the texture's format (4x4
    // pixels for BC formats), even where that goes past the edge of the mip.
    //
    struct TextureBand
    {
        uint32_t Subresource;
        D3D12_BOX Region;
        GpuRegion Data;
    };

    //
    // Metadata about each texture, provides the information required in order
    // to load each texture.
    //
    // Each region is loaded by a single request, so no region can be larger
    // than the archive's MaxRequestSize. While the rest of a texture is larger
    // than that, it is stored one subresource at a time, as bands of whole
    // block rows. Once the rest fits, it is stored as a single region.
    //
    struct TextureMetadata
    {
        // The name of the file the texture was generated from.
        Ptr<char> Name;
        uint32_t NumBands;
        Array<TextureBand> Bands;

        // The region below holds every subresource from this one to the last.
        uint32_t FirstRemainingSubresource;
        GpuRegion RemainingMips;
    };

    //
    // The CPU metadata stores all the information required to load the rest of
    // the data.  The metadata can be persisted between content loading.
    //
    struct CpuMetadataHeader
    {
        uint32_t NumTextures;
        Array<TextureMetadata> Textures;
        Array<D3D12_RESOURCE_DESC> TextureDescs;

        uint32_t NumMaterials;

        // The unstructured GPU data is read entirely into a D3D12 buffer
        // resource.
        ChunkedRegion UnstructuredGpuData;
    };

    //
    // Information about a material. This is a version of
    // Renderer::MaterialTextureData from MiniEngine's Model/ModelLoader.h that
    // uses indices to textures rather than filenames.
    //
    struct Material
    {
        uint16_t TextureIndex[kNumTextures];
        uint32_t AddressModes;
    };

    //
    // CPU content; as this needs to be fixed up to refer to final GPU locations
    // (ie indices into descriptor heaps) this data must be refreshed each time
    // the content is loaded.
    //
    // The fields in here all correspond to fields in the Model class in
    // Model/Model.h.
    //
    struct CpuDataHeader
    {
        uint32_t NumSceneGraphNodes;
        Array<GraphNode> SceneGraph;

        uint32_t NumMeshes;
        Ptr<uint8_t> Meshes;

        uint32_t MaterialConstantsGpuOffset;
        Array<Material> Materials;

        uint32_t NumAnimations;
        Array<AnimationSet> Animations;

        uint32_t NumAnimationCurves;
        Array<AnimationCurve> AnimationCurves;

        Ptr<uint8_t> KeyFrameData;

        uint32_t NumJoints;
        Array<uint16_t> JointIndices;
        Array<Matrix4> JointIBMs;
    };
} // namespace marc