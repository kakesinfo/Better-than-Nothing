#version 450
#extension GL_GOOGLE_include_directive : require

// Procedural 3D Grass Blade Vertex Shader
// - Travelling multi-frequency wind field + gust waves
// - Length-preserving quadratic blade bending (h^2)
// - Smooth distance scale fade (zero far overdraw or sub-pixel shimmer)
// - Analytical previous-frame wind position for ghost-free TAA motion vectors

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

layout(set = 0, binding = 1) uniform WaterClipBuffer {
    vec4 plane;
    vec4 params;
} waterClip;
out float gl_ClipDistance[1];

layout(push_constant) uniform PushConstants {
    mat4 model;
    mat4 prevModel;
} push;

layout(location = 0) in vec3 inPosition;
layout(location = 1) in vec3 inColor;    // r = hue variation, g = stiffness, b = random phase
layout(location = 2) in vec2 inTexCoord; // x = across blade [0..1], y = normalized blade height h [0..1]
layout(location = 3) in vec3 inNormal;

layout(location = 0) out vec3 outWorldPos;
layout(location = 1) out vec3 outColor;
layout(location = 2) out vec2 outTexCoord;
layout(location = 3) out vec3 outWorldNormal;
layout(location = 4) out vec4 outCurrClipPos;
layout(location = 5) out vec4 outPrevClipPos;
layout(location = 6) flat out uint outDebugCulled;

vec3 EvaluateWindOffset(vec2 worldXZ, float h, float stiffness, float phase, float windT, vec3 bladeNormal) {
    float bend = h * h;
    float strength = max(globalUniforms.windMultipliersAndFlags.x, 0.0) * mix(0.65, 1.25, 1.0 - stiffness);
    float overrideActive = globalUniforms.windMultipliersAndFlags.w;

    vec3 windMs = EvaluateWind(
        worldXZ,
        windT,
        globalUniforms.windDirectionAndSpeed,
        globalUniforms.windGustParams,
        globalUniforms.windTurbulenceParams,
        overrideActive);
    float localSpeed = length(windMs.xz);
    if (localSpeed <= 1e-4)
        return vec3(0.0);

    vec2 localDir = windMs.xz / localSpeed;
    vec3 windDir3 = vec3(localDir.x, 0.0, localDir.y);

    // Jahrmann & Wimmer (2017) eq. 7-8: directional alignment x straightness factor
    // with a realistic floor so strong gusts bend blades visibly.
    float fd = 1.0 - abs(dot(windDir3, normalize(bladeNormal + vec3(0.0, 0.001, 0.0))));
    float fr = mix(0.45, 1.0, clamp(bladeNormal.y, 0.0, 1.0));
    float alignment = mix(0.35, 1.0, clamp(mix(0.25, 1.0, fd) * mix(0.22, 1.0, fr), 0.0, 1.0));

    float normSpeed = localSpeed / 4.5;
    float rawMag = (normSpeed * 0.28 + normSpeed * normSpeed * 0.14) * strength * alignment;
    vec2 rawHoriz;
    if (overrideActive > 0.5)
    {
        rawHoriz = localDir * rawMag;
    }
    else
    {
        vec2 crossDir = vec2(-localDir.y, localDir.x);
        float wave1 = sin(dot(worldXZ, localDir) * 0.35 - windT * 2.8 + phase * 6.28318);
        float wave2 = cos(dot(worldXZ, crossDir) * 0.42 + dot(worldXZ, localDir) * 0.18 - windT * 3.9 + phase * 3.14159);
        float flutter = sin(windT * 8.5 + phase * 18.8495) * smoothstep(2.0, 12.0, localSpeed);
        rawHoriz = (localDir * (0.90 + 0.55 * wave1 + 0.25 * flutter) + crossDir * (0.35 * wave2 + 0.18 * flutter)) * rawMag;
    }

    // Softly saturate displacement so blades never stretch past ~0.85 * h even at Beaufort 12.
    float rawLen = length(rawHoriz);
    float maxDisp = max(0.85 * h, 1e-4);
    float satLen = maxDisp * tanh((rawLen * bend) / maxDisp);
    vec2 horiz = rawLen > 1e-5 ? (rawHoriz / rawLen) * satLen : vec2(0.0);

    // Slight vertical drop when bent to preserve blade arc length
    float vert = -min(length(horiz) * 0.42, 0.35 * h);
    return vec3(horiz.x, vert, horiz.y);
}

void main() {
    vec4 baseWorld = push.model * vec4(inPosition, 1.0);
    vec4 prevBaseWorld = push.prevModel * vec4(inPosition, 1.0);

    float h = clamp(inTexCoord.y, 0.0, 1.0);
    float stiffness = clamp(inColor.g, 0.0, 1.0);
    float phase = inColor.b;

    // Smoothly sink/shrink distant blades into the terrain beyond fadeStart..fadeEnd
    float fadeEnd = max(globalUniforms.grassFadeDistance, 15.0);
    float fadeStart = fadeEnd * 0.72;
    float distToCam = length(globalUniforms.cameraPosition - baseWorld.xyz);
    float distScale = 1.0 - smoothstep(fadeStart, fadeEnd, distToCam);

    // Tilt normal slightly with wind bend for dynamic sunlit meadow waves
    vec3 baseNormal = normalize(mat3(transpose(inverse(push.model))) * inNormal);
    vec3 currWind = EvaluateWindOffset(baseWorld.xz, h, stiffness, phase, globalUniforms.windGustParams.w, baseNormal);
    vec3 prevWind = EvaluateWindOffset(prevBaseWorld.xz, h, stiffness, phase, globalUniforms.windTurbulenceParams.w, baseNormal);

    // Collapse blade height toward root when fading out at distance
    float verticalCollapse = (1.0 - distScale) * h * 0.55;
    vec3 currWorldPos = baseWorld.xyz + currWind * distScale - vec3(0.0, verticalCollapse, 0.0);
    vec3 prevWorldPos = prevBaseWorld.xyz + prevWind * distScale - vec3(0.0, verticalCollapse, 0.0);

    // Sub-pixel width correction (Jahrmann & Wimmer §6.3, eq. 24): gently widen distant
    // tapered blade sides toward a full quad to prevent sub-pixel shimmer/aliasing.
    float pxWidthApprox = (0.045 * max(float(globalUniforms.screenHeight), 1.0)) / max(distToCam, 0.5);
    float widthPhi = 1.0 - clamp((pxWidthApprox - 1.0) / 2.0, 0.0, 1.0);
    vec3 toCam = normalize(globalUniforms.cameraPosition - currWorldPos + vec3(1e-4, 0.0, 0.0));
    vec3 sideDir = normalize(cross(vec3(0.0, 1.0, 0.0), toCam) + vec3(1e-4, 0.0, 0.0));
    float sideSign = (inTexCoord.x - 0.5) * 2.0;
    float widen = widthPhi * h * 0.025 * distScale;
    currWorldPos += sideDir * sideSign * widen;
    prevWorldPos += sideDir * sideSign * widen;

    vec3 windTiltedNormal = normalize(baseNormal + vec3(currWind.x * 0.85, 0.0, currWind.z * 0.85));

    gl_Position = globalUniforms.viewProj * vec4(currWorldPos, 1.0);
    gl_ClipDistance[0] = waterClip.params.x > 0.5 ? dot(waterClip.plane, vec4(currWorldPos, 1.0)) : 1.0;

    outWorldPos = currWorldPos;
    outColor = inColor;
    outTexCoord = inTexCoord;
    outWorldNormal = windTiltedNormal;
    outCurrClipPos = globalUniforms.unjitteredViewProj * vec4(currWorldPos, 1.0);
    outPrevClipPos = globalUniforms.prevUnjitteredViewProj * vec4(prevWorldPos, 1.0);
    outDebugCulled = ((globalUniforms.flags & (1u << 12)) != 0u) ? 1u : 0u;
}
