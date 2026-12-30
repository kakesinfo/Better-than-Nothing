#version 450

// Terrain Hardware Tessellation — Control Shader (issue #75)
// Computes crack-free outer edge tessellation levels strictly from the
// commutative world-space edge midpoint and the active view's camera position.

layout(vertices = 3) out;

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
} globalUniforms;

layout(location = 0) in vec3 inWorldPos[];
layout(location = 1) in vec3 inColor[];
layout(location = 2) in vec2 inTexCoord[];
layout(location = 3) in vec3 inWorldNormal[];
layout(location = 4) in vec3 inPrevWorldPos[];

layout(location = 0) out vec3 outWorldPos[];
layout(location = 1) out vec3 outColor[];
layout(location = 2) out vec2 outTexCoord[];
layout(location = 3) out vec3 outWorldNormal[];
layout(location = 4) out vec3 outPrevWorldPos[];

const uint FLAG_TESSELLATION_ENABLED = 1u << 18;

float ComputeEdgeTessLevel(vec3 pA, vec3 pB) {
    if ((globalUniforms.flags & FLAG_TESSELLATION_ENABLED) == 0u)
        return 1.0;

    float maxFactor = max(globalUniforms.tessMaxFactor, 1.0);
    if (maxFactor <= 1.0)
        return 1.0;

    float minD = max(globalUniforms.tessMinDistance, 0.0);
    float maxD = max(globalUniforms.tessMaxDistance, minD + 1.0);

    vec3 midpoint = 0.5 * (pA + pB);
    float dist = length(midpoint - globalUniforms.cameraPosition);
    float t = clamp((dist - minD) / (maxD - minD), 0.0, 1.0);
    float falloff = 1.0 - smoothstep(0.0, 1.0, t);
    falloff = falloff * falloff;
    return mix(1.0, maxFactor, falloff);
}

void main() {
    outWorldPos[gl_InvocationID] = inWorldPos[gl_InvocationID];
    outColor[gl_InvocationID] = inColor[gl_InvocationID];
    outTexCoord[gl_InvocationID] = inTexCoord[gl_InvocationID];
    outWorldNormal[gl_InvocationID] = inWorldNormal[gl_InvocationID];
    outPrevWorldPos[gl_InvocationID] = inPrevWorldPos[gl_InvocationID];

    if (gl_InvocationID == 0) {
        vec3 p0 = inWorldPos[0];
        vec3 p1 = inWorldPos[1];
        vec3 p2 = inWorldPos[2];

        float e0 = ComputeEdgeTessLevel(p1, p2);
        float e1 = ComputeEdgeTessLevel(p2, p0);
        float e2 = ComputeEdgeTessLevel(p0, p1);

        gl_TessLevelOuter[0] = e0;
        gl_TessLevelOuter[1] = e1;
        gl_TessLevelOuter[2] = e2;
        gl_TessLevelInner[0] = (e0 + e1 + e2) / 3.0;
    }
}
