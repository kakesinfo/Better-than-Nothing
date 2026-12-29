#ifndef CLOUD_COMMON_GLSL
#define CLOUD_COMMON_GLSL

// Shared volumetric cloud sampling code (issue #51).
// Included by both sky_render.comp (cloud raymarch) and deferred_lighting.comp
// (cloud shadow transmittance) so rendered clouds and their ground shadows
// always match — the two implementations can no longer drift apart.
//
// Requires the caller to declare:
//   - layout(set = 0, binding = 0) uniform GlobalUniformBuffer { ... } globalUniforms;
//     (with at least: time, cloudCoverage, cloudDensity, cloudSpeed,
//      cloudShadowStrength, cloudLayerBottomM, cloudLayerTopM,
//      cloudCoverageMapScale, cloudCoverageContrast, cloudNoiseScale,
//      cloudAmbientIntensity, cloudAmbientOcclusion, cloudDetailStrength,
//      cameraPosition, lightDirection)
//   - layout(set = N, binding = M) uniform sampler2D cloudCoverageTex;
//   - layout(set = N, binding = K) uniform sampler3D cloudNoise3DTex;
//
// This file intentionally contains only constants and pure functions.
// Sampler declarations stay in the calling shader (descriptor set indices
// differ between passes); sampled values are passed as parameters or sampled
// via the thin wrappers below that take the sampler as an argument.

// ---------------------------------------------------------------------------
// Cloud layer geometry (meters). Default values match the previous hardcoded
// shell; weather presets can now drive them dynamically via uniforms.
// ---------------------------------------------------------------------------

const float CLOUD_DEFAULT_BOTTOM_M = 1350.0;
const float CLOUD_DEFAULT_TOP_M = 3450.0;

// Wind advection direction (normalized XZ) — shared by all cloud sampling.
const vec2 CLOUD_WIND_DIR = vec2(0.82, 0.57);

// ---------------------------------------------------------------------------
// Hash / noise helpers (kept for coverage-map fallback & dithering).
// ---------------------------------------------------------------------------

float CloudHash31(vec3 p) {
    p = fract(p * 0.1031);
    p += dot(p, p.yzx + 33.33);
    return fract((p.x + p.y) * p.z);
}

// Interleaved Gradient Noise + Golden Ratio temporal animation (converges
// smoothly with TAA). Shared so sky and shadow passes use the same jitter.
float CloudInterleavedGradientNoise(ivec2 pixel, uint frameIdx) {
    vec2 p = vec2(pixel) + float(frameIdx & 63u) * vec2(5.588238, 3.852941);
    return fract(52.9829189 * fract(dot(p, vec2(0.06711056, 0.00583715))));
}

// ---------------------------------------------------------------------------
// Wind advection offset (meters). Shared between sky render and ground shadow
// so clouds and their shadows move together.
// ---------------------------------------------------------------------------

vec3 CloudWindOffset(float time, float cloudSpeed) {
    return vec3(CLOUD_WIND_DIR.x, 0.0, CLOUD_WIND_DIR.y) * (time * cloudSpeed * 28.0);
}

// ---------------------------------------------------------------------------
// Coverage map sampling.
// The 2D coverage texture (RGBA8, tileable) is sampled in world XZ, advected
// by wind. R = coverage FBM, G = cloud-type/height bias, B = erosion bias.
// Returns the local coverage value in [0,1] modulating the global threshold.
// ---------------------------------------------------------------------------

vec4 SampleCloudCoverageMap(sampler2D coverageTex, vec2 worldXZ, float time, float cloudSpeed, float mapScale) {
    vec2 windXZ = CLOUD_WIND_DIR * (time * cloudSpeed * 28.0);
    vec2 uv = (worldXZ + windXZ) * mapScale;
    return textureLod(coverageTex, uv, 0.0);
}

// Computes the local coverage threshold for a world XZ position.
// Combines the global cloudCoverage uniform with the coverage map:
//   - High map R values lower the threshold (more cloud)
//   - cloudCoverageContrast sharpens/softens the map influence
// Returns threshold in [0, 1] — lower means denser clouds.
float CloudCoverageThreshold(sampler2D coverageTex, vec2 worldXZ, float time, float cloudSpeed,
                             float globalCoverage, float mapScale, float contrast) {
    vec4 map = SampleCloudCoverageMap(coverageTex, worldXZ, time, cloudSpeed, mapScale);
    // Map R in [0,1] biases the global coverage: map=1 -> fully overcast locally,
    // map=0 -> clear locally. Contrast > 1 sharpens the transition.
    float localCoverage = clamp(globalCoverage + (map.r - 0.5) * 1.6 * contrast, 0.0, 0.98);
    return 1.0 - localCoverage;
}

// ---------------------------------------------------------------------------
// 3D noise sampling from the baked Perlin-Worley volume.
// The texture is tileable (Repeat wrap) with hardware trilinear filtering.
// Two scrolling UVW sets at different rates hide the tiling repetition.
// ---------------------------------------------------------------------------

// Samples the baked 3D noise volume at a world position (meters).
// Returns vec4: R=Perlin FBM, G=Worley low, B=Worley high, A=Worley billow.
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

// ---------------------------------------------------------------------------
// Cloud density evaluation — shared between sky raymarch and (in reduced
// form) ground shadow casting.
// ---------------------------------------------------------------------------

// Height fraction within the cloud layer [0,1]. Returns 0 outside the layer.
float CloudHeightFraction(vec3 worldPosM, float layerBottomM, float layerTopM) {
    return clamp((worldPosM.y - layerBottomM) / max(layerTopM - layerBottomM, 1.0), 0.0, 1.0);
}

// Cumulus height profile: flat bottom, billowy top.
// cloudTypeBias (from coverage map G) shifts the profile: high bias -> taller
// cumulus towers, low bias -> flatter stratus.
float CloudHeightProfile(float hFrac, float cloudTypeBias) {
    float bottom = smoothstep(0.0, 0.18, hFrac);
    float top = smoothstep(1.0, mix(0.45, 0.72, cloudTypeBias), hFrac);
    return bottom * top;
}

// Full volumetric density at a world position. Used by the sky raymarch.
// Returns extinction coefficient sigma_t (1/m) and outputs the height fraction.
//   noiseTex      — baked 3D Perlin-Worley volume (sampler3D, Repeat wrap)
//   coverageTex   — 2D coverage/weather map (sampler2D, Repeat wrap)
//   worldPosM     — sample position in meters (camera-relative recommended)
//   windOffset    — shared wind advection offset (from CloudWindOffset)
//   outHeightFrac — normalized height within the layer [0,1]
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
    out float outHeightFrac
) {
    float hFrac = CloudHeightFraction(worldPosM, layerBottomM, layerTopM);
    outHeightFrac = hFrac;
    if (worldPosM.y <= layerBottomM || worldPosM.y >= layerTopM)
        return 0.0;

    // Coverage map: local cloud type bias + coverage threshold
    vec4 coverageMap = SampleCloudCoverageMap(coverageTex, worldPosM.xz, time, cloudSpeed, mapScale);
    float cloudTypeBias = coverageMap.g;
    float heightProfile = CloudHeightProfile(hFrac, cloudTypeBias);
    if (heightProfile <= 0.001)
        return 0.0;

    // Local coverage threshold from the map + global uniform
    float localCoverage = clamp(globalCoverage + (coverageMap.r - 0.5) * 1.6 * coverageContrast, 0.0, 0.98);
    float coverageThreshold = 1.0 - localCoverage;

    // Base shape from the baked 3D noise volume (R = Perlin FBM)
    vec4 noise = SampleCloudNoise3D(noiseTex, worldPosM, noiseScale, windOffset);
    float baseShape = noise.r;

    // Remap base shape through the coverage threshold.
    // The Worley channels (G) perturb the threshold for billowy edges.
    float worleyPerturb = (noise.g - 0.5) * 0.25;
    float baseCloud = smoothstep(coverageThreshold + worleyPerturb,
                                 min(coverageThreshold + 0.36 + worleyPerturb, 0.99),
                                 baseShape) * heightProfile;
    if (baseCloud <= 0.002)
        return 0.0;

    // Erode edges with high-frequency Worley detail (B channel + A billow).
    // The coverage map B channel biases erosion strength per-region.
    float erosionBias = mix(0.6, 1.4, coverageMap.b);
    float detailNoise = noise.b * 0.65 + noise.a * 0.35;
    float eroded = clamp(baseCloud - (1.0 - detailNoise) * detailStrength * erosionBias * (1.0 - baseCloud * 0.6), 0.0, 1.0);

    return eroded * max(cloudDensity, 0.0) * 0.0028;
}

// ---------------------------------------------------------------------------
// Reduced density for ground shadow casting (deferred_lighting.comp).
// Samples only the coverage map + base Perlin channel — no detail erosion,
// no height profile (the shadow ray already targets the layer base).
// Matches the sky raymarch's large-scale coverage exactly.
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
    float localCoverage = clamp(globalCoverage + (coverageMap.r - 0.5) * 1.6 * coverageContrast, 0.0, 0.98);
    float coverageThreshold = 1.0 - localCoverage;

    vec4 noise = SampleCloudNoise3D(noiseTex, worldPosM, noiseScale, windOffset);
    float worleyPerturb = (noise.g - 0.5) * 0.25;
    return smoothstep(coverageThreshold + worleyPerturb,
                      min(coverageThreshold + 0.36 + worleyPerturb, 0.99),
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

// Dual-lobe HG: bright silver linings (forward peak) + soft back-scattering.
float CloudDualLobePhase(float cosTheta) {
    return mix(CloudHenyeyGreenstein(cosTheta, -0.25), CloudHenyeyGreenstein(cosTheta, 0.72), 0.72);
}

// ---------------------------------------------------------------------------
// Sun light transmittance through the cloud volume.
// 3-octave multi-scattering approximation (Nubis-style) replaces the single
// Beer-Powder pair: each octave represents a scattering order with decreasing
// weight, approximating the diffuse multiple-scattering field inside the cloud.
// ---------------------------------------------------------------------------

float CloudSunLightEnergy(float shadowOpticalDepth, float sigmaT, float cosTheta) {
    // 3-octave Beer multi-scattering approximation
    float beer = exp(-shadowOpticalDepth)
               + 0.50 * exp(-shadowOpticalDepth * 0.5)
               + 0.25 * exp(-shadowOpticalDepth * 0.25);
    // Beer-Powder: darkens the underside / edges looking toward the sun
    float powder = 1.0 - 0.65 * exp(-sigmaT * 900.0 * 2.0);
    float powderMix = clamp(-cosTheta * 0.5 + 0.5, 0.0, 1.0);
    return clamp(beer * mix(1.0, powder, powderMix), 0.0, 1.35);
}

// ---------------------------------------------------------------------------
// Sky-lit ambient with occlusion (issue #51, item 3).
// Replaces the constant zenith/horizon mix with:
//   - Zenith sky irradiance sampled once per ray from the skyview LUT
//   - Height-fraction gradient (brighter at cloud top, darker at base)
//   - Cheap occlusion term: exp(-density * depthFromTop) toward zenith —
//     deep inside the cloud, less sky reaches the sample point.
// ---------------------------------------------------------------------------

vec3 CloudAmbientLighting(
    vec3 zenithSkyNits,
    float hFrac,
    float sigmaT,
    float depthFromTopM,
    float ambientIntensity,
    float occlusionStrength
) {
    // Height gradient: cloud top sees full sky, base sees ~40%
    float heightFactor = mix(0.40, 1.15, hFrac);
    // Occlusion: exponential falloff with optical depth toward the cloud top
    float occlusion = exp(-sigmaT * depthFromTopM * occlusionStrength);
    return zenithSkyNits * heightFactor * mix(1.0, occlusion, 0.85) * ambientIntensity;
}

#endif // CLOUD_COMMON_GLSL
