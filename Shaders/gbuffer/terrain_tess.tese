#version 450

// Terrain Hardware Tessellation — Evaluation Shader (issue #75)
// Displaces subdivided vertices from the baked R32F heightfield texture and
// recomputes smooth geometric normals via central finite differences.

// Vulkan defaults to VK_TESSELLATION_DOMAIN_ORIGIN_UPPER_LEFT, which flips
// triangle winding relative to OpenGL's lower-left origin. Use cw so emitted
// triangles match VK_FRONT_FACE_COUNTER_CLOCKWISE and are not back-face culled.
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
} globalUniforms;

layout(set = 0, binding = 1) uniform WaterClipBuffer {
    vec4 plane;
    vec4 params;
} waterClip;

layout(set = 1, binding = 24) uniform sampler2D terrainHeightfield;

layout(location = 0) in vec3 inWorldPos[];
layout(location = 1) in vec3 inColor[];
layout(location = 2) in vec2 inTexCoord[];
layout(location = 3) in vec3 inWorldNormal[];
layout(location = 4) in vec3 inPrevWorldPos[];

out gl_PerVertex {
    vec4 gl_Position;
    float gl_ClipDistance[1];
};

layout(location = 0) out vec3 outWorldPos;
layout(location = 1) out vec3 outColor;
layout(location = 2) out vec2 outTexCoord;
layout(location = 3) out vec3 outWorldNormal;
layout(location = 4) out vec4 outCurrClipPos;
layout(location = 5) out vec4 outPrevClipPos;
layout(location = 6) flat out uint outDebugCulled;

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

vec3 ComputeTerrainNormal(vec2 worldXZ) {
    vec2 texSize = max(vec2(textureSize(terrainHeightfield, 0)), vec2(2.0));
    vec2 extent = max(vec2(globalUniforms.terrainHeightfieldExtentX, globalUniforms.terrainHeightfieldExtentZ), vec2(1e-3));
    vec2 stepXZ = extent / (texSize - 1.0);

    float hL = SampleTerrainHeight(worldXZ - vec2(stepXZ.x, 0.0));
    float hR = SampleTerrainHeight(worldXZ + vec2(stepXZ.x, 0.0));
    float hD = SampleTerrainHeight(worldXZ - vec2(0.0, stepXZ.y));
    float hU = SampleTerrainHeight(worldXZ + vec2(0.0, stepXZ.y));

    return normalize(vec3((hL - hR) * stepXZ.y, 2.0 * stepXZ.x * stepXZ.y, (hD - hU) * stepXZ.x));
}

void main() {
    vec3 b = gl_TessCoord;

    vec3 worldPos = b.x * inWorldPos[0] + b.y * inWorldPos[1] + b.z * inWorldPos[2];
    vec3 prevWorldPos = b.x * inPrevWorldPos[0] + b.y * inPrevWorldPos[1] + b.z * inPrevWorldPos[2];
    vec3 color = b.x * inColor[0] + b.y * inColor[1] + b.z * inColor[2];
    vec2 texCoord = b.x * inTexCoord[0] + b.y * inTexCoord[1] + b.z * inTexCoord[2];
    vec3 worldNormal = normalize(b.x * inWorldNormal[0] + b.y * inWorldNormal[1] + b.z * inWorldNormal[2]);

    vec2 hfSize = vec2(textureSize(terrainHeightfield, 0));
    if (hfSize.x > 1.0 && hfSize.y > 1.0) {
        worldPos.y = SampleTerrainHeight(worldPos.xz);
        prevWorldPos.y = SampleTerrainHeight(prevWorldPos.xz);
        worldNormal = ComputeTerrainNormal(worldPos.xz);
    }

    vec4 worldPos4 = vec4(worldPos, 1.0);
    vec4 prevWorldPos4 = vec4(prevWorldPos, 1.0);

    gl_Position = globalUniforms.viewProj * worldPos4;
    gl_ClipDistance[0] = waterClip.params.x > 0.5 ? dot(waterClip.plane, worldPos4) : 1.0;

    outWorldPos = worldPos;
    outColor = color;
    outTexCoord = texCoord;
    outWorldNormal = worldNormal;
    outCurrClipPos = globalUniforms.unjitteredViewProj * worldPos4;
    outPrevClipPos = globalUniforms.prevUnjitteredViewProj * prevWorldPos4;
    outDebugCulled = ((globalUniforms.flags & (1u << 12)) != 0u) ? 1u : 0u;
}
