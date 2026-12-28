#version 450
#extension GL_GOOGLE_include_directive : require

// Underwater water-surface pass (the shared displaced water mesh).
// Rendered only when the camera is below the water level. Interpolated base XZ
// and depth hints provide local coverage; the depth copy is used only for
// occlusion. The surface is shaded as seen from below:
// - Snell's window (within the critical angle): the above-water scene is
//   refracted through the surface, sampled from the scene color copy (which
//   already contains the sky and the above-water geometry) and attenuated by
//   Beer-Lambert absorption over the underwater path.
// - Total internal reflection (past ~48.6 deg for IOR 1.333): the surface
//   mirrors the submerged depths, heavily tinted toward the water murk.
// Pixels looking down at the submerged scene are discarded: that geometry is
// rendered by the deferred pass, which applies the underwater fog.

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
} globalUniforms;

layout(set = 1, binding = 0) uniform sampler2D depthTex;
layout(set = 1, binding = 1) uniform sampler2D sceneColorTex;
layout(set = 1, binding = 2) uniform sampler2D transmittanceLUT;
layout(set = 1, binding = 3) uniform sampler2D irradianceLUT;
layout(set = 1, binding = 4) uniform sampler2D prefilteredEnvLUT;
layout(set = 1, binding = 5) uniform sampler2D brdfLUT;

layout(location = 0) in vec3 inWorldPos;
layout(location = 1) in vec3 inWaveNormal;
layout(location = 2) in vec2 inWorldXZ;
layout(location = 3) in float inWaveCrest;
layout(location = 4) in float inDepthHint;
layout(location = 5) in vec2 inFlowDir;
layout(location = 6) in vec3 inPrevWorldPos;
layout(location = 7) in vec2 inBaseWorldXZ;
layout(location = 0) out vec4 outColor;

const float PI = 3.14159265359;
const float GROUND_RADIUS_KM = 6360.0;
const float ATMOSPHERE_RADIUS_KM = 6460.0;
const float WATER_IOR = 1.333;
const float WATER_F0 = 0.02;

#include "wave_common.glsl"
#include "water_body_common.glsl"

float SafeSqrt(float x) {
    return sqrt(max(x, 0.0));
}

float DistanceToTopAtmosphereBoundary(float r, float mu) {
    float discriminant = r * r * (mu * mu - 1.0) + ATMOSPHERE_RADIUS_KM * ATMOSPHERE_RADIUS_KM;
    return max(0.0, -r * mu + SafeSqrt(discriminant));
}

vec2 TransmittanceUV(float r, float mu) {
    float H = SafeSqrt(ATMOSPHERE_RADIUS_KM * ATMOSPHERE_RADIUS_KM - GROUND_RADIUS_KM * GROUND_RADIUS_KM);
    float rho = SafeSqrt(r * r - GROUND_RADIUS_KM * GROUND_RADIUS_KM);
    float d = DistanceToTopAtmosphereBoundary(r, mu);
    float d_min = ATMOSPHERE_RADIUS_KM - r;
    float d_max = rho + H;
    return clamp(vec2((d - d_min) / max(d_max - d_min, 1e-6), rho / H), vec2(0.0), vec2(1.0));
}

vec2 DirectionToEquirectUV(vec3 dir) {
    float azimuth = atan(dir.z, dir.x);
    float u = azimuth / (2.0 * PI) + 0.5;
    float elevation = asin(clamp(dir.y, -1.0, 1.0));
    float v = elevation / PI + 0.5;
    return vec2(u, clamp(v, 0.015, 0.985));
}

vec3 SamplePrefilteredEnv(vec3 dir, float roughness) {
    const float numBands = 5.0;
    vec2 baseUV = DirectionToEquirectUV(dir);
    float scaled = clamp(roughness, 0.0, 1.0) * (numBands - 1.0);
    float band0 = floor(scaled);
    float band1 = min(band0 + 1.0, numBands - 1.0);
    float frac = scaled - band0;
    float localV = clamp(baseUV.y, 0.02, 0.98);
    vec3 c0 = textureLod(prefilteredEnvLUT, vec2(baseUV.x, (band0 + localV) / numBands), 0.0).rgb;
    vec3 c1 = textureLod(prefilteredEnvLUT, vec2(baseUV.x, (band1 + localV) / numBands), 0.0).rgb;
    return mix(c0, c1, frac);
}

vec3 ReconstructWorldPos(vec2 uv, float depth) {
    vec4 clipPos = vec4(uv * 2.0 - 1.0, depth, 1.0);
    vec4 worldPos = globalUniforms.invViewProj * clipPos;
    return worldPos.xyz / worldPos.w;
}

// Projects a world point to a finite, bounded UV for derivative evaluation.
// The return value separately reports whether that UV is valid for color reads.
bool WorldToScreenUV(vec3 worldPos, out vec2 uv) {
    vec4 clipPos = globalUniforms.viewProj * vec4(worldPos, 1.0);
    float safeW = abs(clipPos.w) > 1e-5 ? clipPos.w : (clipPos.w < 0.0 ? -1e-5 : 1e-5);
    vec2 rawUV = clipPos.xy / safeW * 0.5 + 0.5;
    uv = clamp(rawUV, vec2(0.0), vec2(1.0));
    return clipPos.w > 1e-5 && all(greaterThanEqual(rawUV, vec2(0.0))) && all(lessThanEqual(rawUV, vec2(1.0)));
}

// Filter screen-space color by its actual UV footprint. Wave refraction can
// magnify a single scene texel into large blocks; derivative-sized taps reduce
// that aliasing without blurring calm pixels or the whole frame indiscriminately.
vec3 SampleSceneColorFiltered(vec2 uv, vec2 uvDx, vec2 uvDy) {
    vec2 screenSize = vec2(globalUniforms.screenWidth, globalUniforms.screenHeight);
    float footprintPx = max(length(uvDx * screenSize), length(uvDy * screenSize));
    float radiusPx = clamp(footprintPx * 0.65, 0.75, 10.0);
    vec2 texel = radiusPx / screenSize;
    vec3 c = textureLod(sceneColorTex, uv, 0.0).rgb * 0.20;
    c += textureLod(sceneColorTex, uv + vec2( texel.x, 0.0), 0.0).rgb * 0.12;
    c += textureLod(sceneColorTex, uv + vec2(-texel.x, 0.0), 0.0).rgb * 0.12;
    c += textureLod(sceneColorTex, uv + vec2(0.0,  texel.y), 0.0).rgb * 0.12;
    c += textureLod(sceneColorTex, uv + vec2(0.0, -texel.y), 0.0).rgb * 0.12;
    c += textureLod(sceneColorTex, uv + vec2( texel.x,  texel.y), 0.0).rgb * 0.08;
    c += textureLod(sceneColorTex, uv + vec2(-texel.x,  texel.y), 0.0).rgb * 0.08;
    c += textureLod(sceneColorTex, uv + vec2( texel.x, -texel.y), 0.0).rgb * 0.08;
    c += textureLod(sceneColorTex, uv + vec2(-texel.x, -texel.y), 0.0).rgb * 0.08;
    return c;
}

// Robust lattice hash (Hoskins style) — see water.frag for why the old one
// tiled every 10 cells.
float Hash21(vec2 p) {
    vec3 p3 = fract(vec3(p.xyx) * 0.1031);
    p3 += dot(p3, p3.yzx + 33.33);
    return fract((p3.x + p3.y) * p3.z);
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

// Detail normal from filtered value-noise gradients (same family as water.frag)
float DetailHeight(vec2 p) {
    float h = 0.0;
    h += ValueNoise(p * 1.00) * 0.50;
    h += ValueNoise(p * 2.13 + vec2(5.2, 1.3)) * 0.25;
    h += ValueNoise(p * 4.31 + vec2(9.7, 3.8)) * 0.15;
    h += ValueNoise(p * 8.77 + vec2(2.1, 11.4)) * 0.10;
    return h;
}

vec3 SampleDetailNormal(vec2 uv, float strength) {
    const float eps = 0.06;
    float hC = DetailHeight(uv);
    float hX = DetailHeight(uv + vec2(eps, 0.0));
    float hZ = DetailHeight(uv + vec2(0.0, eps));
    return normalize(vec3((hC - hX) / eps * strength, 1.0, (hC - hZ) / eps * strength));
}

// Exact unpolarized dielectric Fresnel (see water.frag). From below,
// n1 = water, n2 = air; returns 1.0 past the critical angle (TIR), so the
// window -> mirror transition needs no manual smoothstep.
float FresnelDielectric(float cosI, float n1, float n2) {
    cosI = clamp(cosI, 0.0, 1.0);
    float eta = n1 / n2;
    float sinT2 = eta * eta * max(1.0 - cosI * cosI, 0.0);
    if (sinT2 >= 1.0)
        return 1.0;
    float cosT = sqrt(max(1.0 - sinT2, 0.0));
    float rs = (n1 * cosI - n2 * cosT) / max(n1 * cosI + n2 * cosT, 1e-6);
    float rp = (n1 * cosT - n2 * cosI) / max(n1 * cosT + n2 * cosI, 1e-6);
    return clamp(0.5 * (rs * rs + rp * rp), 0.0, 1.0);
}

// Same measured optical presets as water.frag: clear lake, Jerlov I/IA/IB/
// II/III, humic lake at six equal waterMurkiness intervals. Jerlov values
// are linear-sRGB sigma_t and single-scattering-albedo fits (D65, 0.5-5 m)
// from Solonenko & Mobley (2015) spectral IOPs (jerlov 1.22.0 export).
vec3 WaterPresetValue(vec3 v0, vec3 v1, vec3 v2, vec3 v3, vec3 v4, vec3 v5, vec3 v6) {
    float preset = clamp(globalUniforms.waterMurkiness, 0.0, 1.0) * 6.0;
    if (preset < 1.0) return mix(v0, v1, preset);
    if (preset < 2.0) return mix(v1, v2, preset - 1.0);
    if (preset < 3.0) return mix(v2, v3, preset - 2.0);
    if (preset < 4.0) return mix(v3, v4, preset - 3.0);
    if (preset < 5.0) return mix(v4, v5, preset - 4.0);
    return mix(v5, v6, clamp(preset - 5.0, 0.0, 1.0));
}

vec3 WaterAbsorptionCoeff() {
    return WaterPresetValue(
        vec3(0.58, 0.22, 0.14),
        vec3(0.34816452, 0.05720980, 0.01540465),
        vec3(0.34831257, 0.05951312, 0.02221918),
        vec3(0.38669247, 0.11012199, 0.08614435),
        vec3(0.57931021, 0.42118128, 0.53279578),
        vec3(1.04003143, 1.06107048, 1.48565491),
        vec3(0.30, 0.75, 1.60)
    );
}

vec3 WaterScatterAlbedo() {
    return WaterPresetValue(
        vec3(0.04, 0.18, 0.17),
        vec3(0.00087495, 0.03031969, 0.25873884),
        vec3(0.00422925, 0.06050365, 0.29374373),
        vec3(0.10223881, 0.49189048, 0.80009996),
        vec3(0.40031016, 0.86737271, 0.96636376),
        vec3(0.66760350, 0.94486123, 0.97756868),
        vec3(0.10, 0.08, 0.04)
    );
}

void main() {
    // Only uniform discards happen before derivative evaluation.
    float cameraCoverage = clamp(waterClip.camera.x, 0.0, 1.0);
    if (cameraCoverage <= 0.0)
        discard;
    if (globalUniforms.debugView != 0u && globalUniforms.debugView != 11u)
        discard;

    vec2 screenUV = gl_FragCoord.xy / vec2(globalUniforms.screenWidth, globalUniforms.screenHeight);
    vec3 camPos = globalUniforms.cameraPosition;
    vec3 toSurface = inWorldPos - camPos;
    float dist = length(toSurface);
    vec3 rayDir = toSurface / max(dist, 0.0001);

    // The mesh supplies local bed/depth in the same base-XZ parameterization.
    float bedHeight = globalUniforms.waterLevel - max(inDepthHint, 0.0);
    float waterY;
    float hitCoverage = WaterCoverageAt(inBaseWorldXZ, bedHeight, globalUniforms.waterLevel, waterY);
    float waveDepth = max(waterY - bedHeight, 0.05);
    float t = globalUniforms.time;
    float ampScale = WaveShoalingScale(waveDepth, globalUniforms.waterWaveScale);

    vec3 N = GerstnerNormal(inBaseWorldXZ, t, ampScale, waveDepth, dist, WATER_LOD_ALL);
    float detailFade = 1.0 - smoothstep(10.0, 60.0, dist);
    vec3 detailN = SampleDetailNormal(inWorldXZ * 2.5 + vec2(t * 0.09, t * 0.06), 0.10 * detailFade * globalUniforms.waterDetailNormalStrength);
    N = normalize(vec3(N.x + detailN.x, max(N.y, 0.35), N.z + detailN.z));

    // Compute all projected UV derivatives before any fragment-varying return.
    // Shoreline, occlusion and looking-down pixels can therefore not invalidate
    // dFdx/dFdy for neighboring pixels in the same 2x2 quad.
    float cosI = clamp(dot(rayDir, N), 0.0, 1.0);
    float sinT2 = max(1.0 - cosI * cosI, 0.0) * WATER_IOR * WATER_IOR;
    vec3 refrDir = refract(rayDir, -N, WATER_IOR);
    bool validRefrDir = sinT2 < 1.0 && dot(refrDir, refrDir) > 1e-8;
    vec3 tangentDir = rayDir - N * dot(rayDir, N);
    float tangentLength = length(tangentDir);
    if (sinT2 >= 1.0 || dot(refrDir, refrDir) < 1e-8) {
        // GLSL refract() returns zero on TIR. The tangent is its critical-angle
        // limiting direction; N is a finite degenerate-ray fallback. Projection
        // UVs are bounded separately, keeping derivative footprints finite.
        refrDir = tangentLength > 0.0001 ? tangentDir / tangentLength : N;
    }
    vec2 refrUV;
    bool refrProjected = WorldToScreenUV(inWorldPos + refrDir * 40.0, refrUV);
    bool hasRefrUV = validRefrDir && refrProjected;
    vec2 refrUVDx = dFdx(refrUV);
    vec2 refrUVDy = dFdy(refrUV);
    vec3 reflDir = reflect(rayDir, N);
    vec2 reflUV;
    bool hasReflUV = WorldToScreenUV(inWorldPos + reflDir * 10.0, reflUV);
    vec2 reflUVDx = dFdx(reflUV);
    vec2 reflUVDy = dFdy(reflUV);

    // Background fragments write neither color nor depth. In particular, an
    // early-out triangle must not occlude a valid water fragment behind it.
    // The fullscreen composite supplies the background where nothing was written.
    if (dist <= 0.0001 || rayDir.y <= 0.001 || hitCoverage <= 0.001)
        discard;

    // Depth is used only for occlusion, never as a terrain-height field.
    float occlusion = 1.0;
    float sceneDepth = textureLod(depthTex, screenUV, 0.0).r;
    if (sceneDepth < 0.99999) {
        vec3 scenePos = ReconstructWorldPos(screenUV, sceneDepth);
        float sceneDist = dot(scenePos - camPos, rayDir);
        occlusion = smoothstep(dist - 0.3, dist + 0.3, sceneDist);
    }
    float belowAlpha = clamp(hitCoverage * occlusion, 0.0, 1.0);
    if (belowAlpha <= 0.001)
        discard;

    float fresnel = FresnelDielectric(cosI, WATER_IOR, 1.0);

    // Atmospheric sun transmittance (for the murk/scatter tint)
    float camAltKm = max(globalUniforms.atmosphereAltitudeKm + max(camPos.y * 0.001, 0.0), 0.005);
    float camR = min(GROUND_RADIUS_KM + camAltKm, ATMOSPHERE_RADIUS_KM - 0.05);
    vec3 sunDir = normalize(-globalUniforms.lightDirection);
    float sunHorizonFade = smoothstep(-0.04, 0.02, sunDir.y);
    vec3 sunTrans = textureLod(transmittanceLUT, TransmittanceUV(camR, sunDir.y), 0.0).rgb * sunHorizonFade;
    vec3 sunIlluminanceLux = globalUniforms.lightColor * globalUniforms.sunIlluminanceLux * sunTrans;
    vec3 skyIrradianceLux = textureLod(irradianceLUT, DirectionToEquirectUV(vec3(0.0, 1.0, 0.0)), 0.0).rgb * globalUniforms.irradianceIntensity;

    vec3 scatterAlbedo = WaterScatterAlbedo();
    vec3 murkColor = scatterAlbedo * skyIrradianceLux * 0.09
                   + scatterAlbedo * sunIlluminanceLux * max(sunDir.y, 0.0) * 0.0125;
    vec3 absorptionCoeff = WaterAbsorptionCoeff() * globalUniforms.waterUnderwaterFogDensity;
    vec3 pathTransmittance = exp(-dist * absorptionCoeff);
    float invExposure = 1.0 / max(globalUniforms.cameraExposure, 1e-8);

    // --- Snell's window: refracted above-water scene -----------------------
    vec3 windowColor = murkColor;
    if (sinT2 < 1.0) {
        if (hasRefrUV) {
            windowColor = SampleSceneColorFiltered(refrUV, refrUVDx, refrUVDy) * invExposure;
        } else {
            windowColor = SamplePrefilteredEnv(refrDir, 0.06) * globalUniforms.irradianceIntensity;
        }
        windowColor = windowColor * pathTransmittance + murkColor * (1.0 - pathTransmittance);
    }

    // --- Total internal reflection: mirror of the submerged depths ---------
    vec3 tirColor = murkColor;
    if (hasReflUV) {
        vec3 depthsColor = SampleSceneColorFiltered(reflUV, reflUVDx, reflUVDy) * invExposure;
        tirColor = mix(murkColor, depthsColor, 0.35);
    }
    tirColor *= 0.85 + 0.30 * clamp(dot(N, normalize(vec3(sunDir.x, 0.6, sunDir.z))), 0.0, 1.0);

    vec3 colorNits = mix(windowColor, tirColor, fresnel);
    vec3 H = normalize(rayDir + sunDir);
    float NdotH = max(dot(N, H), 0.0);
    float glint = pow(NdotH, 400.0) * (1.0 - fresnel);
    colorNits += sunIlluminanceLux * glint * 0.02;
    vec3 underwaterHdr = clamp(colorNits * globalUniforms.cameraExposure, vec3(0.0), vec3(65000.0));

    // Blend-less depth-tested target: the nearest valid fragment wins regardless
    // of triangle submission order. The composite pass forms
    // U = d*underwater + (1-d)*B and applies camera coverage once over D.
    outColor = vec4(underwaterHdr, belowAlpha);
}
