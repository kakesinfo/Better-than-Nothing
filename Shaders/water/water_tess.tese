#version 450
#extension GL_GOOGLE_include_directive : require

// Water Hardware Tessellation — Evaluation Shader (issue #75)
// Evaluates Gerstner macro waves at each tessellated vertex for smooth
// shoreline & silhouette detail close to the camera.

// Vulkan defaults to VK_TESSELLATION_DOMAIN_ORIGIN_UPPER_LEFT, which flips
// triangle winding relative to OpenGL's lower-left origin. Use cw to match
// the rest of the renderer's VK_FRONT_FACE_COUNTER_CLOCKWISE convention.
layout(triangles, fractional_odd_spacing, cw) in;

layout(set = 0, binding = 0) uniform GlobalUniformBuffer {
    mat4 proj;
    mat4 view;
    mat4 viewProj;
    mat4 invViewProj;
    mat4 unjitteredViewProj;
    mat4 prevUnjitteredViewProj;

    vec3 lightDirection;
    float sunAngularRadius;

    vec3 lightColor;
    float sunIlluminanceLux;

    vec3 cameraPosition;
    float cameraExposure;

    uint pointLightsCount;
    uint frameIndex;
    uint screenWidth;
    uint screenHeight;

    uint debugView;
    uint toneMapMode;
    uint flags;
    float taaBlendFactor;

    float skyLuminanceNits;
    float atmosphereAltitudeKm;
    float atmosphereMieAnisotropy;
    float atmosphereMultiScatteringFactor;

    float atmosphereDensityScale;
    float aoRadius;
    float aoPower;
    float irradianceIntensity;

    float time;
    float waterLevel;
    float waterWaveScale;
    float waterFoamIntensity;

    float grassWindStrength;
    float grassWindSpeed;
    float grassFadeDistance;
    float deltaTime;

    float cloudCoverage;
    float cloudDensity;
    float cloudSpeed;
    float cloudShadowStrength;

    uint tileCountX;
    uint tileCountY;
    uint maxLightsPerTile;
    uint tileSizePx;

    float emissiveIntensity;
    float bloomIntensity;
    float waterCausticsIntensity;
    float waterFlowStrength;

    float waterDetailNormalStrength;
    float waterSSRStrength;
    float waterUnderwaterFogDensity;
    float waterSpecularAAStrength;

    float waterMurkiness;
    float waterWindSpeed;
    float waterFoamPersistence;
    float waterFoamLifetime;

    float cloudLayerBottomM;
    float cloudLayerTopM;
    float cloudCoverageMapScale;
    float cloudCoverageContrast;

    float cloudNoiseScale;
    float cloudAmbientIntensity;
    float cloudAmbientOcclusion;
    float cloudDetailStrength;

    float cloudPhaseG0;
    float cloudPhaseG1;
    float cloudPhaseBlend;
    float cloudMultiScatterA;

    float cloudMultiScatterB;
    float cloudMultiScatterC;
    float cloudShadowTapNearM;
    float cloudShadowTapFarM;

    uint hiZDebugMip;
    uint _gpuCullPad0;
    uint _gpuCullPad1;
    uint _gpuCullPad2;

    float cloudSilverIntensity;
    float cloudSilverSpread;
    float cloudWindSkew;
    float cloudAnvilBias;

    float cloudCirrusCoverage;
    float cloudCirrusScale;
    float cloudLightShaftIntensity;
    float cloudTemporalBlend;

    uint cloudMaxSteps;
    uint cloudQualityPreset;
    float cloudShadowMapWorldSizeM;
    float apFroxelMaxDistM;

    mat4 cloudShadowViewProj;

    float terrainHeightfieldOriginX;
    float terrainHeightfieldOriginZ;
    float terrainHeightfieldExtentX;
    float terrainHeightfieldExtentZ;

    float tessMinDistance;
    float tessMaxDistance;
    float tessMaxFactor;
    float waterTessMaxFactor;

    float grassTranslucency;
    float grassShadowMaskStrength;
    float grassFarParallaxStrength;
    float _grassPad0;

    vec4 windDirectionAndSpeed;
    vec4 windGustParams;
    vec4 windTurbulenceParams;
    vec4 windMultipliersAndFlags;
} globalUniforms;

#include "Shaders/common/wind_common.glsl"

layout(set = 1, binding = 14) uniform sampler2D terrainHeightfield;

layout(location = 0) in vec3 inBaseWorld[];
layout(location = 1) in vec3 inPrevBaseWorld[];
layout(location = 2) in vec3 inColor[];

layout(location = 0) out vec3 outWorldPos;
layout(location = 1) out vec3 outWaveNormal;
layout(location = 2) out vec2 outWorldXZ;
layout(location = 3) out float outWaveCrest;
layout(location = 4) out float outDepthHint;
layout(location = 5) out vec2 outFlowDir;
layout(location = 6) out vec3 outPrevWorldPos;
layout(location = 7) out vec2 outBaseWorldXZ;

#include "wave_common.glsl"

vec2 WorldToHeightfieldUV(vec2 worldXZ) {
    vec2 origin = vec2(globalUniforms.terrainHeightfieldOriginX, globalUniforms.terrainHeightfieldOriginZ);
    vec2 extent = max(vec2(globalUniforms.terrainHeightfieldExtentX, globalUniforms.terrainHeightfieldExtentZ), vec2(1e-3));
    vec2 norm = clamp((worldXZ - origin) / extent, 0.0, 1.0);
    vec2 texSize = vec2(textureSize(terrainHeightfield, 0));
    return (norm * (texSize - 1.0) + 0.5) / texSize;
}

float SampleTerrainHeight(vec2 worldXZ) {
    return textureLod(terrainHeightfield, WorldToHeightfieldUV(worldXZ), 0.0).r;
}

void main() {
    vec3 b = gl_TessCoord;

    vec3 baseWorld = b.x * inBaseWorld[0] + b.y * inBaseWorld[1] + b.z * inBaseWorld[2];
    vec3 prevBaseWorld = b.x * inPrevBaseWorld[0] + b.y * inPrevBaseWorld[1] + b.z * inPrevBaseWorld[2];
    vec3 color = b.x * inColor[0] + b.y * inColor[1] + b.z * inColor[2];

    float depthHint = max(color.x, 0.0);
    vec2 hfSize = vec2(textureSize(terrainHeightfield, 0));
    if (hfSize.x > 1.0 && hfSize.y > 1.0) {
        depthHint = max(globalUniforms.waterLevel - SampleTerrainHeight(baseWorld.xz), 0.0);
    }
    vec2 flowDir = color.yz * globalUniforms.waterFlowStrength;
    float shoreAtten = WaveShoalingScale(depthHint, globalUniforms.waterWaveScale);
    float t = globalUniforms.time;

    vec2 windDirXZ = WindSafeDirXZ(globalUniforms.windDirectionAndSpeed.xyz);
    vec3 disp;
    vec3 tangent;
    vec3 bitangent;
    EvaluateWaterWaves(baseWorld.xz, t, shoreAtten, depthHint, 0.0, WATER_LOD_MACRO, windDirXZ, disp, tangent, bitangent);

    vec3 prevDisp;
    vec3 prevTangent;
    vec3 prevBitangent;
    float prevT = t - globalUniforms.deltaTime;
    EvaluateWaterWaves(prevBaseWorld.xz, prevT, shoreAtten, depthHint, 0.0, WATER_LOD_MACRO, windDirXZ, prevDisp, prevTangent, prevBitangent);

    vec3 worldPos = baseWorld + disp;
    vec3 prevWorldPos = prevBaseWorld + prevDisp;
    vec3 waveNormal = WaterNormalFromDerivatives(tangent, bitangent);

    gl_Position = globalUniforms.viewProj * vec4(worldPos, 1.0);

    outWorldPos = worldPos;
    outWaveNormal = waveNormal;
    outWorldXZ = worldPos.xz;
    outWaveCrest = clamp(disp.y * 4.5, 0.0, 1.0);
    outDepthHint = depthHint;
    outFlowDir = flowDir;
    outPrevWorldPos = prevWorldPos;
    outBaseWorldXZ = baseWorld.xz;
}
