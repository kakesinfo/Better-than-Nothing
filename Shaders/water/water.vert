#version 450
#extension GL_GOOGLE_include_directive : require
#extension GL_GOOGLE_include_directive : require

// Animated Gerstner-Wave Water Surface Vertex Shader
// Features:
// - Shared 12-wave deterministic Gerstner bank with macro/micro LOD
// - Shoreline attenuation from vertex-color depth hint
// - Flow map direction from vertex color.yz (baked from terrain slope)
// - Wave crest factor output
//
// FFT ocean spectra are intentionally out of scope at the current lake scale:
// 256 m terrain, four 16-28 m basins, a seeded 2.3-12.4 m Gerstner bank, and
// no ocean-scale grid/LOD or spectrum resources. Revisit only if those are added.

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
    float _pad2;
    float _pad3;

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

layout(push_constant) uniform PushConstants {
    mat4 model;
    mat4 prevModel;
} push;

layout(location = 0) in vec3 inPosition;
layout(location = 1) in vec3 inColor; // x = local static water depth, yz = flow direction * speed
layout(location = 2) in vec2 inTexCoord;
layout(location = 3) in vec3 inNormal;

layout(location = 0) out vec3 outWorldPos;
layout(location = 1) out vec3 outWaveNormal;
layout(location = 2) out vec2 outWorldXZ;
layout(location = 3) out float outWaveCrest;
layout(location = 4) out float outDepthHint;
layout(location = 5) out vec2 outFlowDir;
layout(location = 6) out vec3 outPrevWorldPos;
layout(location = 7) out vec2 outBaseWorldXZ;

#include "wave_common.glsl"

void main() {
    vec4 baseWorld = push.model * vec4(inPosition, 1.0);
    float depthHint = max(inColor.x, 0.0);

    // Flow direction baked from terrain slope (color.yz = flowDir * flowSpeed)
    vec2 flowDir = inColor.yz * globalUniforms.waterFlowStrength;

    // Shoal in shallow water, then fade at the exact shoreline so displaced
    // vertices never clip through dry ground.
    float shoreAtten = WaveShoalingScale(depthHint, globalUniforms.waterWaveScale);
    float t = globalUniforms.time;

    // Macro waves are vertex-displaced; micro waves are evaluated per pixel.
    vec2 windDirXZ = WindSafeDirXZ(globalUniforms.windDirectionAndSpeed.xyz);
    vec3 disp;
    vec3 tangent;
    vec3 bitangent;
    EvaluateWaterWaves(baseWorld.xz, t, shoreAtten, depthHint, 0.0, WATER_LOD_MACRO, windDirXZ, disp, tangent, bitangent);

    // Previous-frame surface position for foam-history reprojection. It uses
    // the previous model matrix and wave time, not just the current position.
    vec4 prevBaseWorld = push.prevModel * vec4(inPosition, 1.0);
    vec3 prevDisp;
    vec3 prevTangent;
    vec3 prevBitangent;
    float prevT = t - globalUniforms.deltaTime;
    EvaluateWaterWaves(prevBaseWorld.xz, prevT, shoreAtten, depthHint, 0.0, WATER_LOD_MACRO, windDirXZ, prevDisp, prevTangent, prevBitangent);
    vec3 prevWorldPos = prevBaseWorld.xyz + prevDisp;

    vec3 worldPos = baseWorld.xyz + disp;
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
