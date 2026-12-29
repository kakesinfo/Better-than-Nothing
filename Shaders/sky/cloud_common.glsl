#ifndef CLOUD_COMMON_GLSL
#define CLOUD_COMMON_GLSL

// Shared volumetric cloud sampling code (issue #51).
// Included by Shaders/clouds/cloud_raymarch.comp (cloud raymarch) and
// deferred_lighting.comp (ground cloud shadow transmittance) so rendered
// clouds and their ground shadows always match — the two implementations
// can no longer drift apart.
//
// Requires the caller to declare:
//   - layout(set = 0, binding = 0) uniform GlobalUniformBuffer { ... } globalUniforms;
//   - layout(set = N, binding = M) uniform sampler2D cloudCoverageTex;
//   - layout(set = N, binding = K) uniform sampler3D cloudNoise3DTex;
//
// NOTE: This file uses PI from atmosphere_common.glsl. Include atmosphere_common
// BEFORE cloud_common, or define PI yourself prior to inclusion.

// ---------------------------------------------------------------------------
// Tunable constants (promoted from magic numbers for artist/dev tweaking)
// ---------------------------------------------------------------------------

#ifndef PI
#define PI 3.14159265359
#endif

const float CLOUD_WIND_SPEED_SCALE = 28.0;    // m/s per unit cloudSpeed
const float CLOUD_COVERAGE_MAP_BIAS = 1.6;   // coverage map influence strength
const float CLOUD_WORLEY_PERTURB = 0.25;     // Worley threshold perturbation
const float CLOUD_COVERAGE_RAMP = 0.36;      // smoothstep ramp width
const float CLOUD_SIGMA_SCALE = 0.0028;      // density → extinction scale
const float CLOUD_POWDER_SCALE = 900.0;      // Beer-Powder darkening scale
const float CLOUD_POWDER_STRENGTH = 0.65;    // Beer-Powder darkening amount
const float CLOUD_AMBIENT_BOTTOM = 0.40;     // ambient at cloud base
const float CLOUD_AMBIENT_TOP = 1.15;        // ambient at cloud top
const int CLOUD_MS_OCTAVES = 3;              // Wrenninge multi-scattering octaves
const int CLOUD_SHADOW_TAP_COUNT = 4;        // progressive sun self-shadow taps

// Wind advection direction (normalized XZ) — shared by all cloud sampling.
const vec2 CLOUD_WIND_DIR = vec2(0.82, 0.57);

// ---------------------------------------------------------------------------
// Interleaved Gradient Noise + Golden Ratio temporal animation (converges
// smoothly with TAA). Shared so sky and shadow passes use the same jitter.
// ---------------------------------------------------------------------------

float CloudInterleavedGradientNoise(ivec2 pixel, uint frameIdx) {
    vec2 p = vec2(pixel) + float(frameIdx & 63u) * vec2(5.588238, 3.852941);
    return fract(52.9829189 * fract(dot(p, vec2(0.06711056, 0.00583715))));
}

// ---------------------------------------------------------------------------
// Wind advection offset (meters). Shared between sky render and ground shadow
// so clouds and their shadows move together.
// ---------------------------------------------------------------------------

vec3 CloudWindOffset(float time, float cloudSpeed) {
    return vec3(CLOUD_WIND_DIR.x, 0.0, CLOUD_WIND_DIR.y) * (time * cloudSpeed * CLOUD_WIND_SPEED_SCALE);
}

// ---------------------------------------------------------------------------
// Coverage map sampling.
// The 2D coverage texture (RGBA8, tileable) is sampled in world XZ, advected
// by wind. R = coverage FBM, G = cloud-type/height bias, B = erosion bias.
// ---------------------------------------------------------------------------

vec4 SampleCloudCoverageMap(sampler2D coverageTex, vec2 worldXZ, float time, float cloudSpeed, float mapScale) {
    vec2 windXZ = CLOUD_WIND_DIR * (time * cloudSpeed * CLOUD_WIND_SPEED_SCALE);
    vec2 uv = (worldXZ + windXZ) * mapScale;
    return textureLod(coverageTex, uv, 0.0);
}

// ---------------------------------------------------------------------------
// 3D noise sampling from the baked Perlin-Worley volume.
// The texture is tileable (Repeat wrap) with hardware trilinear filtering.
// Two scrolling UVW sets at different rates hide the tiling repetition.
// NOTE: the secondary UVW set derives from the wind-advected primary
// coordinate, so it advects 2.17× faster at a 37° angle — this shearing is
// intentional (adds realistic cloud evolution) but becomes noticeable at
// very high cloudSpeed values.
// ---------------------------------------------------------------------------

vec4 SampleCloudNoise3D(sampler3D noiseTex, vec3 worldPosM, float noiseScale, vec3 windOffset) {
    vec3 p = (worldPosM + windOffset) * noiseScale;

    // Primary sample
    vec4 n0 = textureLod(noiseTex, p, 0.0);

    // Second sample at different scale + scroll direction to hide tiling.
    // Rotated ~37° around Y and scrolled at a different rate.
    const float kRotCos = 0.7986; // cos(37°)
    const float kRotSin = 0.6018; // sin(37°)
    vec3 p1 = vec3(
        p.x * kRotCos - p.z * kRotSin,
        p.y * 1.37 + 0.31,
        p.x * kRotSin + p.z * kRotCos
    ) * 2.17 + vec3(0.37, 0.11, 0.73);
    vec4 n1 = textureLod(noiseTex, p1, 0.0);

    // Blend: primary dominates low frequencies, second adds detail breakup
    return mix(n0, n1, 0.35);
}

// Lightweight single-fetch 3D noise sample for sun self-shadow taps.
// Skips the dual-UVW breakup (the shadow ray is short, tiling is not
// noticeable at 140-420m) — halves the texture fetch cost per shadow tap.
float SampleCloudNoise3DBase(sampler3D noiseTex, vec3 worldPosM, float noiseScale, vec3 windOffset) {
    vec3 p = (worldPosM + windOffset) * noiseScale;
    return textureLod(noiseTex, p, 0.0).r;
}

// ---------------------------------------------------------------------------
// Cloud density evaluation — shared between sky raymarch and (in reduced
// form) ground shadow casting.
// ---------------------------------------------------------------------------

float CloudHeightFraction(vec3 worldPosM, float layerBottomM, float layerTopM) {
    return clamp((worldPosM.y - layerBottomM) / max(layerTopM - layerBottomM, 1.0), 0.0, 1.0);
}

// Cumulus height profile: flat bottom, billowy top.
float CloudHeightProfile(float hFrac, float cloudTypeBias) {
    float bottom = smoothstep(0.0, 0.18, hFrac);
    float top = smoothstep(1.0, mix(0.45, 0.72, cloudTypeBias), hFrac);
    return bottom * top;
}

// Full volumetric density at a world position. Used by the sky raymarch.
// When the return value is > 0, outCoverageMap contains the coverage map
// sample (valid for reuse by shadow taps — avoids a redundant texture fetch).
float SampleCloudDensity(
    sampler3D noiseTex,
    sampler2D coverageTex,
    vec3 worldPosM,
    vec3 windOffset,
    float time,
    float cloudSpeed,
    float globalCoverage,
    float cloudDensity,
    float layerBottomM,
    float layerTopM,
    float mapScale,
    float coverageContrast,
    float noiseScale,
    float detailStrength,
    out float outHeightFrac,
    out vec4 outCoverageMap
) {
    float hFrac = CloudHeightFraction(worldPosM, layerBottomM, layerTopM);
    outHeightFrac = hFrac;
    outCoverageMap = vec4(0.0);
    if (worldPosM.y <= layerBottomM || worldPosM.y >= layerTopM)
        return 0.0;

    // Coverage map: local cloud type bias + coverage threshold
    vec4 coverageMap = SampleCloudCoverageMap(coverageTex, worldPosM.xz, time, cloudSpeed, mapScale);
    outCoverageMap = coverageMap;
    float cloudTypeBias = coverageMap.g;
    float heightProfile = CloudHeightProfile(hFrac, cloudTypeBias);
    if (heightProfile <= 0.001)
        return 0.0;

    // Local coverage threshold from the map + global uniform.
    // EARLY-OUT: skip the expensive 3D noise fetches in clear-sky regions.
    float localCoverage = clamp(globalCoverage + (coverageMap.r - 0.5) * CLOUD_COVERAGE_MAP_BIAS * coverageContrast, 0.0, 0.98);
    if (localCoverage <= 0.01)
        return 0.0;

    float coverageThreshold = 1.0 - localCoverage;

    // Base shape from the baked 3D noise volume (R = Perlin FBM)
    vec4 noise = SampleCloudNoise3D(noiseTex, worldPosM, noiseScale, windOffset);
    float baseShape = noise.r;

    // Remap base shape through the coverage threshold.
    float worleyPerturb = (noise.g - 0.5) * CLOUD_WORLEY_PERTURB;
    float baseCloud = smoothstep(coverageThreshold + worleyPerturb,
                                 min(coverageThreshold + CLOUD_COVERAGE_RAMP + worleyPerturb, 0.99),
                                 baseShape) * heightProfile;
    if (baseCloud <= 0.002)
        return 0.0;

    // Erode edges with high-frequency Worley detail (B channel + A billow).
    float erosionBias = mix(0.6, 1.4, coverageMap.b);
    float detailNoise = noise.b * 0.65 + noise.a * 0.35;
    float eroded = clamp(baseCloud - (1.0 - detailNoise) * detailStrength * erosionBias * (1.0 - baseCloud * 0.6), 0.0, 1.0);

    return eroded * max(cloudDensity, 0.0) * CLOUD_SIGMA_SCALE;
}

// Lightweight density for sun self-shadow taps inside the raymarch.
// Uses a single 3D fetch (no dual-UVW) and reuses the caller's coverageMap
// sample — the shadow ray is short (140-420m) so coverage variation is
// negligible. Cuts shadow tap cost from 3 fetches to 1 per tap.
float SampleCloudDensityShadowTap(
    sampler3D noiseTex,
    vec3 worldPosM,
    vec3 windOffset,
    float noiseScale,
    float coverageThreshold,
    float cloudDensity,
    float layerBottomM,
    float layerTopM,
    float heightProfile
) {
    if (worldPosM.y <= layerBottomM || worldPosM.y >= layerTopM)
        return 0.0;

    float baseShape = SampleCloudNoise3DBase(noiseTex, worldPosM, noiseScale, windOffset);
    float baseCloud = smoothstep(coverageThreshold,
                                 min(coverageThreshold + CLOUD_COVERAGE_RAMP, 0.99),
                                 baseShape) * heightProfile;
    return baseCloud * max(cloudDensity, 0.0) * CLOUD_SIGMA_SCALE;
}

// ---------------------------------------------------------------------------
// Reduced density for ground shadow casting (deferred_lighting.comp).
// ---------------------------------------------------------------------------

float SampleCloudShadowDensity(
    sampler3D noiseTex,
    sampler2D coverageTex,
    vec3 worldPosM,
    vec3 windOffset,
    float time,
    float cloudSpeed,
    float globalCoverage,
    float mapScale,
    float coverageContrast,
    float noiseScale
) {
    vec4 coverageMap = SampleCloudCoverageMap(coverageTex, worldPosM.xz, time, cloudSpeed, mapScale);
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

// ---------------------------------------------------------------------------
// Phase functions
// ---------------------------------------------------------------------------

float CloudHenyeyGreenstein(float cosTheta, float g) {
    float g2 = g * g;
    float denom = max(1.0 + g2 - 2.0 * g * cosTheta, 1e-4);
    return (1.0 - g2) / (4.0 * PI * denom * sqrt(denom));
}

// Artist-editable dual-lobe HG (issue #52, phase 3): mix(HG(g0), HG(g1), blend).
float CloudDualLobePhase(float cosTheta, float g0, float g1, float blend) {
    return mix(CloudHenyeyGreenstein(cosTheta, g0), CloudHenyeyGreenstein(cosTheta, g1), clamp(blend, 0.0, 1.0));
}

// ---------------------------------------------------------------------------
// Progressive sun self-shadowing (issue #52, phase 3 — Hillaire §5.5.2).
// CLOUD_SHADOW_TAP_COUNT taps at geometrically increasing distances between
// nearM and farM; each tap integrates the density over the segment since the
// previous tap, giving a smooth penumbra instead of 2 fixed taps.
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
    float opticalDepth = 0.0;
    float prevDist = 0.0;
    const float safeNear = max(nearM, 1.0);
    const float ratio = max(farM / safeNear, 1.0001);
    for (int i = 0; i < CLOUD_SHADOW_TAP_COUNT; ++i) {
        const float frac = float(i) / float(CLOUD_SHADOW_TAP_COUNT - 1);
        const float dist = safeNear * pow(ratio, frac);
        opticalDepth += SampleCloudDensityShadowTap(
            noiseTex, posWorld + sunDir * dist, windOffset, noiseScale,
            coverageThreshold, cloudDensity, layerBottomM, layerTopM, heightProfile
        ) * (dist - prevDist);
        prevDist = dist;
    }
    return opticalDepth;
}

// ---------------------------------------------------------------------------
// Sun light transmittance through the cloud volume.
// Wrenninge art-directable multi-scattering octaves (issue #52, phase 3 —
// Hillaire Eq. 19-20): octave i uses scattering weight a^i, extinction scale
// b^i (a is clamped to <= b for energy conservation) and a phase function
// whose anisotropy is scaled by c^i (g -> 0 widens the lobe toward isotropy).
// The per-octave phases are precomputed once per ray by the caller and passed
// in octavePhases — scaling the phase VALUE instead would only attenuate
// amplitude (making c redundant with a), not widen the lobe (review fix).
// Powder term evaluated per octave.
//
// The phase-free octave sum is rescaled to preserve the legacy clamp semantics
// (the sum was clamped at 1.35 before the phase was applied) so default
// parameters reproduce the previous look exactly.
// ---------------------------------------------------------------------------

float CloudSunLightEnergy(
    float shadowOpticalDepth,
    float sigmaT,
    float cosTheta,
    float octavePhases[CLOUD_MS_OCTAVES],
    float a,
    float b
) {
    const float safeA = min(a, b); // energy conservation: scattering decay <= extinction decay
    float energy = 0.0;
    float phaseFreeSum = 0.0;
    float weight = 1.0;
    float extinctionScale = 1.0;
    const float powderMix = clamp(-cosTheta * 0.5 + 0.5, 0.0, 1.0);
    for (int i = 0; i < CLOUD_MS_OCTAVES; ++i) {
        const float beer = exp(-shadowOpticalDepth * extinctionScale);
        const float powder = 1.0 - CLOUD_POWDER_STRENGTH * exp(-sigmaT * CLOUD_POWDER_SCALE * 2.0 * extinctionScale);
        const float term = beer * mix(1.0, powder, powderMix);
        energy += weight * octavePhases[i] * term;
        phaseFreeSum += weight * term;
        weight *= safeA;
        extinctionScale *= b;
    }
    // Legacy clamp: the phase-free sum was clamped at 1.35 before the phase
    // was applied. Rescale so defaults match the previous look exactly.
    const float clampedSum = min(phaseFreeSum, 1.35);
    return phaseFreeSum > 1e-6 ? min(energy * (clampedSum / phaseFreeSum), 8.0) : 0.0;
}

// ---------------------------------------------------------------------------
// Sky-lit ambient with occlusion (issue #51, item 3).
// ---------------------------------------------------------------------------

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
