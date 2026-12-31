#version 450
#extension GL_GOOGLE_include_directive : require

#include "../common/wind_common.glsl"

// Multi-Layer Terrain PBR G-Buffer Fragment Shader
// Blends 8 PBR texture packs (Color + NormalGL + Roughness):
//   Layer 0: Ground049A (Dry Sand / Riverbed / Shore)
//   Layer 1: Grass002   (Lush Meadow Grass)
//   Layer 2: Ground071  (Forest Dirt / Twigs)
//   Layer 3: Ground086  (Mossy Rock / Hillsides)
//   Layer 4: Ground108  (Rocky Gravel / Steep Cliffs)
//   Layer 5: Grass001   (Grass variant)
//   Layer 6: Grass003   (Grass variant)
//   Layer 7: Grass004   (Grass variant)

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

layout(set = 1, binding = 0)  uniform sampler2D sandAlbedo;
layout(set = 1, binding = 1)  uniform sampler2D sandNormal;
layout(set = 1, binding = 2)  uniform sampler2D sandRoughness;

layout(set = 1, binding = 3)  uniform sampler2D grassAlbedo;
layout(set = 1, binding = 4)  uniform sampler2D grassNormal;
layout(set = 1, binding = 5)  uniform sampler2D grassRoughness;

layout(set = 1, binding = 6)  uniform sampler2D dirtAlbedo;
layout(set = 1, binding = 7)  uniform sampler2D dirtNormal;
layout(set = 1, binding = 8)  uniform sampler2D dirtRoughness;

layout(set = 1, binding = 9)  uniform sampler2D mossyRockAlbedo;
layout(set = 1, binding = 10) uniform sampler2D mossyRockNormal;
layout(set = 1, binding = 11) uniform sampler2D mossyRockRoughness;

layout(set = 1, binding = 12) uniform sampler2D gravelAlbedo;
layout(set = 1, binding = 13) uniform sampler2D gravelNormal;
layout(set = 1, binding = 14) uniform sampler2D gravelRoughness;

layout(set = 1, binding = 15) uniform sampler2D grass001Albedo;
layout(set = 1, binding = 16) uniform sampler2D grass001Normal;
layout(set = 1, binding = 17) uniform sampler2D grass001Roughness;

layout(set = 1, binding = 18) uniform sampler2D grass003Albedo;
layout(set = 1, binding = 19) uniform sampler2D grass003Normal;
layout(set = 1, binding = 20) uniform sampler2D grass003Roughness;

layout(set = 1, binding = 21) uniform sampler2D grass004Albedo;
layout(set = 1, binding = 22) uniform sampler2D grass004Normal;
layout(set = 1, binding = 23) uniform sampler2D grass004Roughness;

layout(location = 0) in vec3 inWorldPos;
layout(location = 1) in vec3 inColor; // (wSand, wGrass, wDirt); wRock = max(0, 1 - r - g - b); wGrass is split between four variants
layout(location = 2) in vec2 inTexCoord;
layout(location = 3) in vec3 inWorldNormal;
layout(location = 4) in vec4 inCurrClipPos;
layout(location = 5) in vec4 inPrevClipPos;
layout(location = 6) flat in uint inDebugCulled;

layout(location = 0) out vec4 outAlbedo;
layout(location = 1) out vec2 outNormal;
layout(location = 2) out vec4 outMaterial;
layout(location = 3) out vec2 outMotion;
layout(location = 4) out vec4 outEmissive;

vec2 OctWrap(vec2 v) {
    vec2 w = 1.0 - abs(v.yx);
    if (v.x < 0.0) w.x = -w.x;
    if (v.y < 0.0) w.y = -w.y;
    return w;
}

vec2 EncodeOctahedral(vec3 n) {
    n /= (abs(n.x) + abs(n.y) + abs(n.z) + 1e-8);
    if (n.z < 0.0)
        n.xy = OctWrap(n.xy);
    return n.xy;
}

float Hash21(vec2 p) {
    p = fract(p * vec2(123.34, 456.21));
    p += dot(p, p + 45.32);
    return fract(p.x * p.y);
}

float ValueNoise(vec2 p) {
    vec2 i = floor(p);
    vec2 f = fract(p);
    f = f * f * (3.0 - 2.0 * f);
    float a = Hash21(i);
    float b = Hash21(i + vec2(1.0, 0.0));
    float c = Hash21(i + vec2(0.0, 1.0));
    float d = Hash21(i + vec2(1.0, 1.0));
    return mix(mix(a, b, f.x), mix(c, d, f.x), f.y);
}

// Sharp near detail; only blends rotated far UV at distance to eliminate tiling without blurring grass blades
// BC7_SRGB: hardware already decodes sRGB→linear, no manual pow() needed
vec3 SampleTerrainAlbedo(sampler2D tex, vec2 uv, vec2 farUV, float farBlend) {
    vec3 cNear = texture(tex, uv).rgb;
    if (farBlend <= 0.005)
        return cNear;
    vec3 cFar = texture(tex, farUV).rgb;
    return mix(cNear, cFar, farBlend);
}

vec3 SampleTerrainNormalTS(sampler2D tex, vec2 uv, float strength) {
    vec3 n = texture(tex, uv).xyz * 2.0 - 1.0;
    n.xy *= strength;
    n.z = max(n.z, 0.1);
    return normalize(n);
}

float SampleTerrainRoughness(sampler2D tex, vec2 uv, float minR, float maxR) {
    float r = texture(tex, uv).r;
    return mix(minR, maxR, r);
}

vec3 ApplyTangentNormal(vec3 N, vec3 pos, vec2 uv, vec3 mapN) {
    vec3 dp1 = dFdx(pos);
    vec3 dp2 = dFdy(pos);
    vec2 duv1 = dFdx(uv);
    vec2 duv2 = dFdy(uv);

    float det = duv1.x * duv2.y - duv1.y * duv2.x;
    if (abs(det) < 1e-8)
        return N;

    float invDet = 1.0 / det;
    vec3 T = (dp1 * duv2.y - dp2 * duv1.y) * invDet;
    vec3 B = -((-dp1 * duv2.x + dp2 * duv1.x) * invDet);

    T = T - N * dot(N, T);
    float tLen = length(T);
    B = B - N * dot(N, B);
    float bLen = length(B);
    if (tLen < 1e-6 || bLen < 1e-6)
        return N;

    T /= tLen;
    B /= bLen;
    return normalize(T * mapN.x + B * mapN.y + N * mapN.z);
}

void main() {
    vec3 geomN = normalize(inWorldNormal);
    float slope = clamp(1.0 - geomN.y, 0.0, 1.0);
    float distToCam = length(globalUniforms.cameraPosition - inWorldPos);

    // Keep grass blades & sand grains 100% crisp up close; only blend rotated far UV beyond 28m
    const mat2 rot = mat2(0.80, -0.60, 0.60, 0.80);
    vec2 uv = inTexCoord;
    vec2 farUV = (rot * inTexCoord) * 0.35 + vec2(3.17, 1.91);
    float farBlend = smoothstep(26.0, 85.0, distToCam) * 0.55;
    float normalDistFade = 1.0 - smoothstep(35.0, 110.0, distToCam) * 0.65;

    float wSand = clamp(inColor.r, 0.0, 1.0);
    float wGrass = clamp(inColor.g, 0.0, 1.0);
    float wDirt = clamp(inColor.b, 0.0, 1.0);
    float wRockTotal = max(0.0, 1.0 - wSand - wGrass - wDirt);

    float rockSplitNoise = ValueNoise(inWorldPos.xz * 0.08 + vec2(7.3, 19.1));
    float gravelRatio = smoothstep(0.20, 0.46, slope + (rockSplitNoise - 0.5) * 0.22);
    float wMossyRock = wRockTotal * (1.0 - gravelRatio);
    float wGravel = wRockTotal * gravelRatio;

    float microBreakup = (ValueNoise(inWorldPos.xz * 0.35) - 0.5) * 0.14;
    wSand = max(wSand + microBreakup * wSand, 0.0);
    wGrass = max(wGrass - microBreakup * wGrass, 0.0);
    wDirt = max(wDirt + microBreakup * 0.5 * wDirt, 0.0);

    float totalW = max(wSand + wGrass + wDirt + wMossyRock + wGravel, 1e-5);
    wSand /= totalW;
    wGrass /= totalW;
    wDirt /= totalW;
    wMossyRock /= totalW;
    wGravel /= totalW;

    // The vertex format stores one base grass weight. Split it procedurally between
    // Grass002 (layer 1) and the three additional grass layers (5, 6 and 7).
    float grassVariant002 = 0.25 + ValueNoise(inWorldPos.xz * 0.11 + vec2(2.7, 9.2));
    float grassVariant001 = 0.25 + ValueNoise(inWorldPos.xz * 0.11 + vec2(13.1, 4.6));
    float grassVariant003 = 0.25 + ValueNoise(inWorldPos.xz * 0.11 + vec2(7.4, 17.8));
    float grassVariant004 = 0.25 + ValueNoise(inWorldPos.xz * 0.11 + vec2(19.3, 1.5));
    float grassVariantSum = max(grassVariant002 + grassVariant001 + grassVariant003 + grassVariant004, 1e-5);
    float wGrass002 = wGrass * grassVariant002 / grassVariantSum;
    float wGrass001 = wGrass * grassVariant001 / grassVariantSum;
    float wGrass003 = wGrass * grassVariant003 / grassVariantSum;
    float wGrass004 = wGrass * grassVariant004 / grassVariantSum;

    vec3 albedo = vec3(0.0);
    vec3 normalTS = vec3(0.0, 0.0, 0.001);
    float roughness = 0.0;

    if (wSand > 0.005) {
        albedo += wSand * SampleTerrainAlbedo(sandAlbedo, uv * 0.75, farUV * 0.75, farBlend);
        normalTS += wSand * SampleTerrainNormalTS(sandNormal, uv * 0.75, 0.45 * normalDistFade);
        roughness += wSand * SampleTerrainRoughness(sandRoughness, uv * 0.75, 0.85, 0.96);
    }
    if (wGrass002 > 0.005) {
        albedo += wGrass002 * SampleTerrainAlbedo(grassAlbedo, uv, farUV, farBlend);
        normalTS += wGrass002 * SampleTerrainNormalTS(grassNormal, uv, 0.50 * normalDistFade);
        roughness += wGrass002 * SampleTerrainRoughness(grassRoughness, uv, 0.88, 0.98);
    }
    if (wGrass001 > 0.005) {
        albedo += wGrass001 * SampleTerrainAlbedo(grass001Albedo, uv, farUV, farBlend);
        normalTS += wGrass001 * SampleTerrainNormalTS(grass001Normal, uv, 0.50 * normalDistFade);
        roughness += wGrass001 * SampleTerrainRoughness(grass001Roughness, uv, 0.88, 0.98);
    }
    if (wGrass003 > 0.005) {
        albedo += wGrass003 * SampleTerrainAlbedo(grass003Albedo, uv, farUV, farBlend);
        normalTS += wGrass003 * SampleTerrainNormalTS(grass003Normal, uv, 0.50 * normalDistFade);
        roughness += wGrass003 * SampleTerrainRoughness(grass003Roughness, uv, 0.88, 0.98);
    }
    if (wGrass004 > 0.005) {
        albedo += wGrass004 * SampleTerrainAlbedo(grass004Albedo, uv, farUV, farBlend);
        normalTS += wGrass004 * SampleTerrainNormalTS(grass004Normal, uv, 0.50 * normalDistFade);
        roughness += wGrass004 * SampleTerrainRoughness(grass004Roughness, uv, 0.88, 0.98);
    }
    if (wDirt > 0.005) {
        albedo += wDirt * SampleTerrainAlbedo(dirtAlbedo, uv * 0.85, farUV * 0.85, farBlend);
        normalTS += wDirt * SampleTerrainNormalTS(dirtNormal, uv * 0.85, 0.50 * normalDistFade);
        roughness += wDirt * SampleTerrainRoughness(dirtRoughness, uv * 0.85, 0.88, 0.98);
    }
    if (wMossyRock > 0.005) {
        albedo += wMossyRock * SampleTerrainAlbedo(mossyRockAlbedo, uv * 0.55, farUV * 0.65, farBlend);
        normalTS += wMossyRock * SampleTerrainNormalTS(mossyRockNormal, uv * 0.55, 0.70 * normalDistFade);
        roughness += wMossyRock * SampleTerrainRoughness(mossyRockRoughness, uv * 0.55, 0.78, 0.94);
    }
    if (wGravel > 0.005) {
        albedo += wGravel * SampleTerrainAlbedo(gravelAlbedo, uv * 0.70, farUV * 0.70, farBlend);
        normalTS += wGravel * SampleTerrainNormalTS(gravelNormal, uv * 0.70, 0.65 * normalDistFade);
        roughness += wGravel * SampleTerrainRoughness(gravelRoughness, uv * 0.70, 0.82, 0.96);
    }

    // Gentle large-scale meadow/soil color variation so open plains feel natural
    float macroVar = ValueNoise(inWorldPos.xz * 0.03);
    albedo *= mix(0.90, 1.12, macroVar);

    // View-dependent far-field grass appearance (issue #57, C2):
    // Boulanger et al. (2009) LOD 2 multi-slice parallax + Shah et al. (2005)
    // view-dependent luminance/chroma modulation synchronized with wind waves.
    float farGrassStart = max(globalUniforms.grassFadeDistance * 0.60, 15.0);
    float farGrassMask = smoothstep(farGrassStart, farGrassStart * 1.45, distToCam) * smoothstep(0.05, 0.45, wGrass) * clamp(globalUniforms.grassFarParallaxStrength, 0.0, 1.5);
    if (farGrassMask > 0.005)
    {
        vec3 Vdir = normalize(globalUniforms.cameraPosition - inWorldPos);
        float NdotV = clamp(dot(geomN, Vdir), 0.0, 1.0);
        // 3 height slices along the horizontal view ray give subtle canopy parallax.
        vec2 parallaxDir = Vdir.xz * (1.0 - NdotV) * 0.12;
        vec2 windDir = WindSafeDirXZ(globalUniforms.windDirectionAndSpeed.xyz);
        float wTime = globalUniforms.windGustParams.w * max(globalUniforms.windDirectionAndSpeed.w, 0.0) * 0.25;
        float gustWave = sin(dot(inWorldPos.xz, vec2(0.09, 0.06)) + wTime * 1.65) * 0.5 + 0.5;
        vec3 sliceAccum = vec3(0.0);
        for (int s = 0; s < 3; ++s)
        {
            float sliceH = float(s + 1) / 3.0;
            vec2 sliceUV = inWorldPos.xz * 0.28 - parallaxDir * sliceH + windDir * (gustWave * 0.06 * sliceH * globalUniforms.grassWindStrength);
            float clump = ValueNoise(sliceUV);
            vec3 sliceTint = mix(vec3(0.030, 0.062, 0.014), vec3(0.110, 0.165, 0.038), sliceH);
            sliceAccum += sliceTint * mix(0.65, 1.25, clump) * (0.45 + 0.55 * sliceH);
        }
        vec3 farGrassColor = sliceAccum / 3.0;
        // Grazing angles expose sunlit blade tips (brighter/warmer); top-down sees darker roots.
        float tipSheen = mix(0.78, 1.22, (1.0 - NdotV) * (0.65 + 0.35 * gustWave));
        vec3 btfBlended = mix(albedo, farGrassColor * tipSheen, 0.38);
        albedo = mix(albedo, btfBlended, clamp(farGrassMask, 0.0, 1.0));
    }

    // Wet-sand states near the waterline: dry (1.0), damp (0.70) and soaked
    // (0.40) albedo. Restrict the effect to the normalized sand layer so grass,
    // dirt and rock keep their original appearance. A small noise offset keeps
    // the capillary boundary from reading as a perfectly straight contour.
    float heightAboveWater = inWorldPos.y - globalUniforms.waterLevel;
    heightAboveWater += (ValueNoise(inWorldPos.xz * 1.7) - 0.5) * 0.05;
    float sandWetMask = smoothstep(0.05, 0.65, wSand);
    float dampState = 1.0 - smoothstep(0.02, 0.32, heightAboveWater);
    float soakedState = 1.0 - smoothstep(-0.18, 0.02, heightAboveWater);
    vec3 dryAlbedo = albedo;
    vec3 wetAlbedo = mix(dryAlbedo, dryAlbedo * 0.70, dampState);
    wetAlbedo = mix(wetAlbedo, dryAlbedo * 0.40, soakedState);
    // Apply the layer mask once. Including it in both state edges applied the
    // wet darkening twice on partial-sand pixels.
    albedo = mix(dryAlbedo, wetAlbedo, sandWetMask);
    float wetRoughness = clamp(dampState * 0.35 + soakedState * 0.55, 0.0, 0.75) * sandWetMask;
    roughness = mix(clamp(roughness, 0.78, 0.99), 0.68, wetRoughness);

    vec3 N = ApplyTangentNormal(geomN, inWorldPos, uv, normalize(normalTS));

    vec2 currNDC = inCurrClipPos.xy / inCurrClipPos.w;
    vec2 prevNDC = inPrevClipPos.xy / inPrevClipPos.w;
    vec2 currUV = currNDC * 0.5 + 0.5;
    vec2 prevUV = prevNDC * 0.5 + 0.5;

    outAlbedo = vec4(clamp(albedo, 0.0, 1.0), 1.0);
    outNormal = EncodeOctahedral(N);
    outMaterial = vec4(0.0, roughness, 1.0, 1.0);
    outMotion = currUV - prevUV;
    outEmissive = vec4(0.0);

    if (inDebugCulled != 0u)
    {
        outAlbedo = vec4(1.0, 0.15, 0.5, 1.0);
        outEmissive = vec4(0.8, 0.1, 0.4, 1.0);
    }
}
