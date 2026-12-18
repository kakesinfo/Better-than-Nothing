#ifndef BTN_FFX_DENOISER_SHADOWS_CALLBACKS_GLSL_H
#define BTN_FFX_DENOISER_SHADOWS_CALLBACKS_GLSL_H

// Adapter between the official AMD FidelityFX Shadow Denoiser algorithm and
// Better than Nothing's Vulkan resources. The algorithm headers themselves are
// unmodified copies from AMD FidelityFX SDK 1.1.4 (see ThirdParty/fidelityfx).

#include "ThirdParty/fidelityfx/gpu/ffx_core.h"

#if defined(FFX_DENOISER_TILE_CLASSIFICATION)
layout(push_constant) uniform FfxShadowsTileConstants
{
    vec3 eye;
    int firstFrame;
    ivec2 bufferDimensions;
    vec2 invBufferDimensions;
    vec2 motionVectorScale;
    vec2 normalsUnpackMulAdd;
    mat4 projectionInverse;
    mat4 reprojectionMatrix;
    mat4 viewProjectionInverse;
} ffxConstants;
#elif defined(FFX_DENOISER_FILTER)
layout(push_constant) uniform FfxShadowsFilterConstants
{
    mat4 projectionInverse;
    vec2 invBufferDimensions;
    vec2 normalsUnpackMulAdd;
    ivec2 bufferDimensions;
    float depthSimilaritySigma;
    uint passIndex;
} ffxConstants;
#endif

FfxInt32x2 BufferDimensions()
{
    return ffxConstants.bufferDimensions;
}

FfxFloat32x2 InvBufferDimensions()
{
    return ffxConstants.invBufferDimensions;
}

#if defined(FFX_DENOISER_TILE_CLASSIFICATION)
layout(set = 0, binding = 0) uniform sampler2D ffxDepth;
layout(set = 0, binding = 1) uniform sampler2D ffxVelocity;
layout(set = 0, binding = 2) uniform sampler2D ffxNormal;
layout(set = 0, binding = 3) uniform sampler2D ffxHistory;
layout(set = 0, binding = 4) uniform sampler2D ffxPreviousDepth;
layout(set = 0, binding = 5) uniform sampler2D ffxPreviousMoments;
layout(std430, set = 0, binding = 6) readonly buffer FfxTileMaskBuffer
{
    uint data[];
} ffxTileMask;
layout(std430, set = 0, binding = 7) writeonly buffer FfxTileMetaBuffer
{
    uint data[];
} ffxTileMeta;
layout(set = 0, binding = 8, rg16f) writeonly uniform image2D ffxReprojectionResults;
layout(set = 0, binding = 9, rgba16f) writeonly uniform image2D ffxCurrentMoments;

FfxFloat32Mat4 ProjectionInverse() { return ffxConstants.projectionInverse; }
FfxFloat32Mat4 ReprojectionMatrix() { return ffxConstants.reprojectionMatrix; }
FfxFloat32Mat4 ViewProjectionInverse() { return ffxConstants.viewProjectionInverse; }
FfxFloat32x3 Eye() { return ffxConstants.eye; }
FfxInt32 IsFirstFrame() { return ffxConstants.firstFrame; }

FfxFloat32x2 LoadVelocity(FfxInt32x2 p)
{
    // The GBuffer stores currUV - prevUV. AMD expects prevUV - currUV.
    return texelFetch(ffxVelocity, p, 0).rg * ffxConstants.motionVectorScale;
}

FfxFloat32 LoadPreviousDepth(FfxInt32x2 p)
{
    return texelFetch(ffxPreviousDepth, p, 0).x;
}

FfxFloat32 LoadHistory(FfxFloat32x2 uv)
{
    return textureLod(ffxHistory, uv, 0.0).x;
}

FfxFloat32x3 LoadPreviousMomentsBuffer(FfxInt32x2 p)
{
    return texelFetch(ffxPreviousMoments, p, 0).xyz;
}

FfxUInt32 LoadRaytracedShadowMask(FfxUInt32 index)
{
    return ffxTileMask.data[index];
}

void StoreMetadata(FfxUInt32 index, FfxUInt32 value)
{
    ffxTileMeta.data[index] = value;
}

void StoreReprojectionResults(FfxUInt32x2 p, FfxFloat32x2 value)
{
    imageStore(ffxReprojectionResults, ivec2(p), FfxFloat32x4(value, 0.0, 0.0));
}

void StoreMoments(FfxUInt32x2 p, FfxFloat32x3 value)
{
    imageStore(ffxCurrentMoments, ivec2(p), FfxFloat32x4(value, 0.0));
}
#elif defined(FFX_DENOISER_FILTER)
layout(set = 0, binding = 0) uniform sampler2D ffxDepth;
layout(set = 0, binding = 1) uniform sampler2D ffxNormal;
layout(set = 0, binding = 2) uniform sampler2D ffxFilterInput;
layout(std430, set = 0, binding = 3) readonly buffer FfxTileMetaBuffer
{
    uint data[];
} ffxTileMeta;
layout(set = 0, binding = 4, rg16f) writeonly uniform image2D ffxFilterOutput;

FfxFloat32Mat4 ProjectionInverse() { return ffxConstants.projectionInverse; }
FfxFloat32 DepthSimilaritySigma() { return ffxConstants.depthSimilaritySigma; }

FfxFloat16x2 LoadFilterInput(FfxUInt32x2 p)
{
    return FfxFloat16x2(texelFetch(ffxFilterInput, ivec2(p), 0).xy);
}

FfxUInt32 LoadTileMetaData(FfxUInt32 index)
{
    return ffxTileMeta.data[index];
}

void StoreHistory(FfxUInt32x2 p, FfxFloat32x2 value)
{
    imageStore(ffxFilterOutput, ivec2(p), FfxFloat32x4(value, 0.0, 0.0));
}

void StoreFilterOutput(FfxUInt32x2 p, FfxFloat32 value)
{
    imageStore(ffxFilterOutput, ivec2(p), FfxFloat32x4(value, 0.0, 0.0, 0.0));
}
#endif

FfxFloat32 LoadDepth(FfxInt32x2 p)
{
    return texelFetch(ffxDepth, p, 0).x;
}

FfxFloat32x3 LoadNormals(FfxUInt32x2 p)
{
    // The GBuffer stores world-space normals in octahedral RG16F format.
    const FfxFloat32x2 encoded = texelFetch(ffxNormal, ivec2(p), 0).rg;
    FfxFloat32x3 normal = FfxFloat32x3(encoded, 1.0 - abs(encoded.x) - abs(encoded.y));
    if (normal.z < 0.0)
    {
        const FfxFloat32x2 signs = FfxFloat32x2(
            normal.x >= 0.0 ? 1.0 : -1.0,
            normal.y >= 0.0 ? 1.0 : -1.0);
        normal.xy = (1.0 - abs(normal.yx)) * signs;
    }
    return normalize(normal);
}

FfxBoolean IsShadowReciever(FfxUInt32x2 p)
{
    const FfxFloat32 depth = LoadDepth(FfxInt32x2(p));
    return (depth > 0.0) && (depth < 1.0);
}

#endif
