#ifndef CLOUD_COMMON_GLSL
#define CLOUD_COMMON_GLSL

// Shared volumetric cloud sampling code (issue #51, issue #73).
// Included by Shaders/clouds/*.comp, deferred_lighting.comp, main.frag, and
// water*.frag so rendered clouds, froxel AP modulation, and shadows stay in
// sync.
//
// NOTE: This file uses PI from atmosphere_common.glsl. Include atmosphere_common
// BEFORE cloud_common, or define PI yourself prior to inclusion.

#ifndef PI
#define PI 3.14159265359
#endif

const float CLOUD_ALTITUDE_SPEED_RATIO = 6.0; // upper-troposphere speed ratio vs surface wind (m/s)
const float CLOUD_COVERAGE_MAP_BIAS = 1.6;   // coverage map influence strength
const float CLOUD_WORLEY_PERTURB = 0.25;     // Worley threshold perturbation
const float CLOUD_COVERAGE_RAMP = 0.36;      // smoothstep ramp width
const float CLOUD_SIGMA_SCALE = 0.0028;      // density -> extinction scale
const float CLOUD_POWDER_SCALE = 900.0;      // Beer-Powder darkening scale
const float CLOUD_POWDER_STRENGTH = 0.65;    // Beer-Powder darkening amount
const float CLOUD_AMBIENT_BOTTOM = 0.40;     // ambient at cloud base
const float CLOUD_AMBIENT_TOP = 1.15;        // ambient at cloud top
const int CLOUD_MS_OCTAVES = 3;              // Wrenninge multi-scattering octaves
const int CLOUD_SHADOW_TAP_COUNT = 5;        // Nubis 5-sample sun-aligned cone
const float CLOUD_CIRRUS_ALTITUDE_M = 8000.0;

// Nubis remap helper (clamped).
float CloudRemap(float val, float origMin, float origMax, float newMin, float newMax) {
    float t = clamp((val - origMin) / max(origMax - origMin, 1e-6), 0.0, 1.0);
    return mix(newMin, newMax, t);
}

// Interleaved Gradient Noise + Golden Ratio temporal animation.
float CloudInterleavedGradientNoise(ivec2 pixel, uint frameIdx) {
    vec2 p = vec2(pixel) + float(frameIdx & 63u) * vec2(5.588238, 3.852941);
    return fract(52.9829189 * fract(dot(p, vec2(0.06711056, 0.00583715))));
}

// Phase 2 jitter: IGN combined with golden-ratio sequence over 16 frames.
float CloudTemporalJitter(ivec2 pixel, uint frameIdx) {
    float ign = CloudInterleavedGradientNoise(pixel, frameIdx);
    float halton = fract(float(frameIdx & 15u) * 0.61803398875);
    return fract(ign + halton);
}

// Wind advection offset (meters) using unified global wind direction & speed (m/s).
vec3 CloudWindOffset(float windTime, vec2 windDirXZ, float effectiveSpeedMs) {
    return vec3(windDirXZ.x, 0.0, windDirXZ.y) * (windTime * effectiveSpeedMs);
}

// Wind skew offset over altitude (Nubis Density Model).
vec3 CloudWindSkewOffset(float hFrac, float windSkew, vec2 windDirXZ) {
    return vec3(windDirXZ.x, 0.0, windDirXZ.y) * (hFrac * windSkew * 500.0);
}

// 2D coverage / weather map sampling.
vec4 SampleCloudCoverageMap(sampler2D coverageTex, vec2 worldXZ, float windTime, vec2 windDirXZ, float effectiveSpeedMs, float mapScale) {
    vec2 windXZ = windDirXZ * (windTime * effectiveSpeedMs);
    vec2 uv = (worldXZ + windXZ) * mapScale;
    return textureLod(coverageTex, uv, 0.0);
}

// Dual-UVW 3D Perlin-Worley noise sample with explicit mip LOD.
vec4 SampleCloudNoise3DLod(sampler3D noiseTex, vec3 worldPosM, float noiseScale, vec3 windOffset, float lod) {
    vec3 p = (worldPosM + windOffset) * noiseScale;

    vec4 n0 = textureLod(noiseTex, p, lod);

    const float kRotCos = 0.7986; // cos(37 deg)
    const float kRotSin = 0.6018; // sin(37 deg)
    vec3 p1 = vec3(
        p.x * kRotCos - p.z * kRotSin,
        p.y * 1.37 + 0.31,
        p.x * kRotSin + p.z * kRotCos
    ) * 2.17 + vec3(0.37, 0.11, 0.73);
    vec4 n1 = textureLod(noiseTex, p1, lod);

    return mix(n0, n1, 0.35);
}

vec4 SampleCloudNoise3D(sampler3D noiseTex, vec3 worldPosM, float noiseScale, vec3 windOffset) {
    return SampleCloudNoise3DLod(noiseTex, worldPosM, noiseScale, windOffset, 0.0);
}

// Lightweight single-fetch 3D noise sample with explicit LOD.
float SampleCloudNoise3DBaseLod(sampler3D noiseTex, vec3 worldPosM, float noiseScale, vec3 windOffset, float lod) {
    vec3 p = (worldPosM + windOffset) * noiseScale;
    return textureLod(noiseTex, p, lod).r;
}

float SampleCloudNoise3DBase(sampler3D noiseTex, vec3 worldPosM, float noiseScale, vec3 windOffset) {
    return SampleCloudNoise3DBaseLod(noiseTex, worldPosM, noiseScale, windOffset, 0.0);
}

// ---------------------------------------------------------------------------
// Height profile (Nubis slides 28-32): stratus / stratocumulus / cumulus
// driven by coverage-map cloudTypeBias via remap().
// ---------------------------------------------------------------------------

float CloudHeightFraction(vec3 worldPosM, float layerBottomM, float layerTopM) {
    return clamp((worldPosM.y - layerBottomM) / max(layerTopM - layerBottomM, 1.0), 0.0, 1.0);
}

float CloudHeightProfile(float hFrac, float cloudTypeBias) {
    float stratus = CloudRemap(hFrac, 0.0, 0.08, 0.0, 1.0) * CloudRemap(hFrac, 0.20, 0.32, 1.0, 0.0);
    float stratocumulus = CloudRemap(hFrac, 0.0, 0.14, 0.0, 1.0) * CloudRemap(hFrac, 0.52, 0.75, 1.0, 0.0);
    float cumulus = CloudRemap(hFrac, 0.0, 0.12, 0.0, 1.0) * CloudRemap(hFrac, 0.78, 0.98, 1.0, 0.0);

    float t = clamp(cloudTypeBias, 0.0, 1.0);
    float wStratus = clamp(1.0 - t * 2.0, 0.0, 1.0);
    float wStratocu = clamp(1.0 - abs(t - 0.5) * 2.0, 0.0, 1.0);
    float wCumulus = clamp(t * 2.0 - 1.0, 0.0, 1.0);
    float sum = max(wStratus + wStratocu + wCumulus, 1e-4);
    return (stratus * wStratus + stratocumulus * wStratocu + cumulus * wCumulus) / sum;
}

// Apply anvil shape inflation near layer top (Nubis Density Model).
float CloudApplyAnvil(float localCoverage, float hFrac, float anvilBias) {
    if (anvilBias <= 0.001)
        return localCoverage;
    float expVal = CloudRemap(hFrac, 0.7, 0.8, 1.0, mix(1.0, 0.5, clamp(anvilBias, 0.0, 1.0)));
    return clamp(pow(max(localCoverage, 1e-4), expVal), 0.0, 0.99);
}

// ---------------------------------------------------------------------------
// Cheap low-frequency density evaluation (Phase 0 adaptive coarse march &
// cloud shadow map). Single 3D base fetch, no dual-UVW, no detail erosion.
// ---------------------------------------------------------------------------

float SampleCloudDensityCheap(
    sampler3D noiseTex,
    sampler2D coverageTex,
    vec3 worldPosM,
    vec3 windOffset,
    float windTime,
    vec2 windDirXZ,
    float effectiveSpeedMs,
    float globalCoverage,
    float cloudDensity,
    float layerBottomM,
    float layerTopM,
    float mapScale,
    float coverageContrast,
    float noiseScale,
    float windSkew,
    float anvilBias,
    float lod,
    out float outHeightFrac,
    out vec4 outCoverageMap
) {
    float hFrac = CloudHeightFraction(worldPosM, layerBottomM, layerTopM);
    outHeightFrac = hFrac;
    outCoverageMap = vec4(0.0);
    if (worldPosM.y <= layerBottomM || worldPosM.y >= layerTopM)
        return 0.0;

    vec3 skewedPos = worldPosM + CloudWindSkewOffset(hFrac, windSkew, windDirXZ);
    vec4 coverageMap = SampleCloudCoverageMap(coverageTex, skewedPos.xz, windTime, windDirXZ, effectiveSpeedMs, mapScale);
    outCoverageMap = coverageMap;

    float heightProfile = CloudHeightProfile(hFrac, coverageMap.g);
    if (heightProfile <= 0.001)
        return 0.0;

    float localCoverage = clamp(globalCoverage + (coverageMap.r - 0.5) * CLOUD_COVERAGE_MAP_BIAS * coverageContrast, 0.0, 0.98);
    localCoverage = CloudApplyAnvil(localCoverage, hFrac, anvilBias);
    if (localCoverage <= 0.01)
        return 0.0;

    float coverageThreshold = 1.0 - localCoverage;
    float baseShape = SampleCloudNoise3DBaseLod(noiseTex, skewedPos, noiseScale, windOffset, lod);
    float baseCloud = smoothstep(coverageThreshold,
                                 min(coverageThreshold + CLOUD_COVERAGE_RAMP, 0.99),
                                 baseShape) * heightProfile;
    return baseCloud * max(cloudDensity, 0.0) * CLOUD_SIGMA_SCALE;
}

// Full volumetric density with wind skew, anvil shapes, and Worley detail erosion.
float SampleCloudDensity(
    sampler3D noiseTex,
    sampler2D coverageTex,
    vec3 worldPosM,
    vec3 windOffset,
    float windTime,
    vec2 windDirXZ,
    float effectiveSpeedMs,
    float globalCoverage,
    float cloudDensity,
    float layerBottomM,
    float layerTopM,
    float mapScale,
    float coverageContrast,
    float noiseScale,
    float detailStrength,
    float windSkew,
    float anvilBias,
    out float outHeightFrac,
    out vec4 outCoverageMap
) {
    float hFrac = CloudHeightFraction(worldPosM, layerBottomM, layerTopM);
    outHeightFrac = hFrac;
    outCoverageMap = vec4(0.0);
    if (worldPosM.y <= layerBottomM || worldPosM.y >= layerTopM)
        return 0.0;

    vec3 skewedPos = worldPosM + CloudWindSkewOffset(hFrac, windSkew, windDirXZ);
    vec4 coverageMap = SampleCloudCoverageMap(coverageTex, skewedPos.xz, windTime, windDirXZ, effectiveSpeedMs, mapScale);
    outCoverageMap = coverageMap;
    float heightProfile = CloudHeightProfile(hFrac, coverageMap.g);
    if (heightProfile <= 0.001)
        return 0.0;

    float localCoverage = clamp(globalCoverage + (coverageMap.r - 0.5) * CLOUD_COVERAGE_MAP_BIAS * coverageContrast, 0.0, 0.98);
    localCoverage = CloudApplyAnvil(localCoverage, hFrac, anvilBias);
    if (localCoverage <= 0.01)
        return 0.0;

    float coverageThreshold = 1.0 - localCoverage;

    vec4 noise = SampleCloudNoise3D(noiseTex, skewedPos, noiseScale, windOffset);
    float baseShape = noise.r;

    float worleyPerturb = (noise.g - 0.5) * CLOUD_WORLEY_PERTURB;
    float baseCloud = smoothstep(coverageThreshold + worleyPerturb,
                                 min(coverageThreshold + CLOUD_COVERAGE_RAMP + worleyPerturb, 0.99),
                                 baseShape) * heightProfile;
    if (baseCloud <= 0.002)
        return 0.0;

    float erosionBias = mix(0.6, 1.4, coverageMap.b);
    float detailNoise = noise.b * 0.65 + noise.a * 0.35;
    float eroded = clamp(baseCloud - (1.0 - detailNoise) * detailStrength * erosionBias * (1.0 - baseCloud * 0.6), 0.0, 1.0);

    return eroded * max(cloudDensity, 0.0) * CLOUD_SIGMA_SCALE;
}

// Lightweight density for sun self-shadow cone taps with explicit LOD.
float SampleCloudDensityShadowTap(
    sampler3D noiseTex,
    vec3 worldPosM,
    vec3 windOffset,
    float noiseScale,
    float coverageThreshold,
    float cloudDensity,
    float layerBottomM,
    float layerTopM,
    float heightProfile,
    float lod
) {
    if (worldPosM.y <= layerBottomM || worldPosM.y >= layerTopM)
        return 0.0;

    float baseShape = SampleCloudNoise3DBaseLod(noiseTex, worldPosM, noiseScale, windOffset, lod);
    float baseCloud = smoothstep(coverageThreshold,
                                 min(coverageThreshold + CLOUD_COVERAGE_RAMP, 0.99),
                                 baseShape) * heightProfile;
    return baseCloud * max(cloudDensity, 0.0) * CLOUD_SIGMA_SCALE;
}

// Reduced density for ground shadow fallback (deferred_lighting.comp).
float SampleCloudShadowDensity(
    sampler3D noiseTex,
    sampler2D coverageTex,
    vec3 worldPosM,
    vec3 windOffset,
    float windTime,
    vec2 windDirXZ,
    float effectiveSpeedMs,
    float globalCoverage,
    float mapScale,
    float coverageContrast,
    float noiseScale
) {
    vec4 coverageMap = SampleCloudCoverageMap(coverageTex, worldPosM.xz, windTime, windDirXZ, effectiveSpeedMs, mapScale);
    float localCoverage = clamp(globalCoverage + (coverageMap.r - 0.5) * CLOUD_COVERAGE_MAP_BIAS * coverageContrast, 0.0, 0.98);
    if (localCoverage <= 0.01)
        return 0.0;

    float coverageThreshold = 1.0 - localCoverage;
    vec4 noise = SampleCloudNoise3D(noiseTex, worldPosM, noiseScale, windOffset);
    float worleyPerturb = (noise.g - 0.5) * CLOUD_WORLEY_PERTURB;
    return smoothstep(coverageThreshold + worleyPerturb,
                      min(coverageThreshold + CLOUD_COVERAGE_RAMP + worleyPerturb, 0.99),
                      noise.r);
}

// Phase 3: sample the raymarched orthographic cloud shadow map (R16F).
float SampleCloudShadowMap(
    sampler2D shadowMap,
    mat4 shadowViewProj,
    vec3 worldPos,
    float shadowStrength,
    uint flags
) {
    if ((flags & (1u << 14)) == 0u || (flags & (1u << 6)) == 0u || shadowStrength <= 0.001)
        return 1.0;

    vec4 clip = shadowViewProj * vec4(worldPos, 1.0);
    if (abs(clip.w) < 1e-6)
        return 1.0;
    vec2 uv = clip.xy / clip.w * 0.5 + 0.5;
    if (uv.x < 0.0 || uv.x > 1.0 || uv.y < 0.0 || uv.y > 1.0)
        return 1.0;

    float borderX = smoothstep(0.0, 0.04, uv.x) * smoothstep(1.0, 0.96, uv.x);
    float borderY = smoothstep(0.0, 0.04, uv.y) * smoothstep(1.0, 0.96, uv.y);
    float borderFade = borderX * borderY;

    float trans = textureLod(shadowMap, uv, 1.0).r;
    return mix(1.0, trans, clamp(shadowStrength, 0.0, 1.0) * borderFade);
}

// ---------------------------------------------------------------------------
// Phase functions
// ---------------------------------------------------------------------------

float CloudHenyeyGreenstein(float cosTheta, float g) {
    float g2 = g * g;
    float denom = max(1.0 + g2 - 2.0 * g * cosTheta, 1e-4);
    return (1.0 - g2) / (4.0 * PI * denom * sqrt(denom));
}

// Legacy mix dual-lobe HG (kept for compatibility).
float CloudDualLobePhase(float cosTheta, float g0, float g1, float blend) {
    return mix(CloudHenyeyGreenstein(cosTheta, g0), CloudHenyeyGreenstein(cosTheta, g1), clamp(blend, 0.0, 1.0));
}

// Nubis max() dual-lobe HG with artist silver-lining controls.
float CloudNubisDualLobePhase(float cosTheta, float g0, float silverIntensity, float silverSpread) {
    float baseLobe = CloudHenyeyGreenstein(cosTheta, g0);
    float silverG = clamp(0.99 - clamp(silverSpread, 0.01, 0.98), -0.95, 0.98);
    float silverLobe = silverIntensity * CloudHenyeyGreenstein(cosTheta, silverG);
    return max(baseLobe, silverLobe);
}

// Nubis in-scatter probability (darkens cloud edges & bases naturally).
float CloudInScatterProbability(float loddedDensity, float hFrac) {
    float depthProb = 0.05 + pow(clamp(loddedDensity, 0.0, 1.0), CloudRemap(hFrac, 0.3, 0.85, 0.5, 2.0));
    float verticalProb = pow(CloudRemap(hFrac, 0.07, 0.14, 0.1, 1.0), 0.8);
    return depthProb * verticalProb;
}

// ---------------------------------------------------------------------------
// Phase 0: Nubis sun-aligned light cone sampling (5 taps + 1 far tap)
// with decreasing noise LOD to smooth penumbras.
// ---------------------------------------------------------------------------

float SampleCloudSunShadowOpticalDepth(
    sampler3D noiseTex,
    vec3 posWorld,
    vec3 sunDir,
    vec3 windOffset,
    float noiseScale,
    float coverageThreshold,
    float cloudDensity,
    float layerBottomM,
    float layerTopM,
    float heightProfile,
    float nearM,
    float farM
) {
    // Build orthonormal basis around sunDir.
    vec3 upRef = abs(sunDir.y) < 0.95 ? vec3(0.0, 1.0, 0.0) : vec3(1.0, 0.0, 0.0);
    vec3 tangent = normalize(cross(upRef, sunDir));
    vec3 bitangent = cross(sunDir, tangent);

    // Golden-angle cone offsets (normalized disk radius).
    const vec2 kConeOffsets[5] = vec2[5](
        vec2(0.0, 0.0),
        vec2(0.73, 0.18),
        vec2(-0.29, 0.78),
        vec2(-0.68, -0.42),
        vec2(0.41, -0.74)
    );

    float opticalDepth = 0.0;
    float prevDist = 0.0;
    const float safeNear = max(nearM, 1.0);
    const float safeFar = max(farM, safeNear + 10.0);
    const float ratio = safeFar / safeNear;

    for (int i = 0; i < CLOUD_SHADOW_TAP_COUNT; ++i) {
        const float frac = float(i) / float(CLOUD_SHADOW_TAP_COUNT - 1);
        const float dist = safeNear * pow(ratio, frac);
        const float coneRadius = dist * 0.22;
        const vec3 offset = (tangent * kConeOffsets[i].x + bitangent * kConeOffsets[i].y) * coneRadius;
        const float lod = float(i) * 0.5;
        opticalDepth += SampleCloudDensityShadowTap(
            noiseTex, posWorld + sunDir * dist + offset, windOffset, noiseScale,
            coverageThreshold, cloudDensity, layerBottomM, layerTopM, heightProfile, lod
        ) * (dist - prevDist);
        prevDist = dist;
    }

    // One far coarse tap for distant self-shadowing (penumbra tail).
    const float farTapDist = safeFar * 1.85;
    opticalDepth += SampleCloudDensityShadowTap(
        noiseTex, posWorld + sunDir * farTapDist, windOffset, noiseScale,
        coverageThreshold, cloudDensity, layerBottomM, layerTopM, heightProfile, 2.5
    ) * (farTapDist - prevDist) * 0.65;

    return opticalDepth;
}

// ---------------------------------------------------------------------------
// Sun light transmittance through the cloud volume (Wrenninge MS octaves +
// Beer-Powder + Nubis in-scatter probability).
// ---------------------------------------------------------------------------

float CloudSunLightEnergy(
    float shadowOpticalDepth,
    float sigmaT,
    float hFrac,
    float cosTheta,
    float octavePhases[CLOUD_MS_OCTAVES],
    float a,
    float b
) {
    const float safeA = min(a, b);
    float energy = 0.0;
    float phaseFreeSum = 0.0;
    float weight = 1.0;
    float extinctionScale = 1.0;
    const float powderMix = clamp(-cosTheta * 0.5 + 0.5, 0.0, 1.0);
    const float normalizedDensity = clamp(sigmaT / max(CLOUD_SIGMA_SCALE, 1e-6), 0.0, 1.0);
    const float inScatterProb = CloudInScatterProbability(normalizedDensity, hFrac);

    for (int i = 0; i < CLOUD_MS_OCTAVES; ++i) {
        const float beer = exp(-shadowOpticalDepth * extinctionScale);
        const float powder = 1.0 - CLOUD_POWDER_STRENGTH * exp(-sigmaT * CLOUD_POWDER_SCALE * 2.0 * extinctionScale);
        const float term = beer * mix(1.0, powder, powderMix) * mix(1.0, 0.65 + 0.85 * inScatterProb, 0.55);
        energy += weight * octavePhases[i] * term;
        phaseFreeSum += weight * term;
        weight *= safeA;
        extinctionScale *= b;
    }

    const float clampedSum = min(phaseFreeSum, 1.35);
    return phaseFreeSum > 1e-6 ? energy * (clampedSum / phaseFreeSum) : 0.0;
}

// Sky-lit ambient with occlusion (issue #51, item 3).
vec3 CloudAmbientLighting(
    vec3 zenithSkyNits,
    float hFrac,
    float sigmaT,
    float depthFromTopM,
    float ambientIntensity,
    float occlusionStrength
) {
    float heightFactor = mix(CLOUD_AMBIENT_BOTTOM, CLOUD_AMBIENT_TOP, hFrac);
    float occlusion = exp(-sigmaT * depthFromTopM * occlusionStrength);
    return zenithSkyNits * heightFactor * mix(1.0, occlusion, 0.85) * ambientIntensity;
}

#endif // CLOUD_COMMON_GLSL