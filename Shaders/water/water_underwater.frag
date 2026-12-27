#version 450

// Underwater water-surface pass (full-screen).
// Rendered only when the camera is below the water level. Per pixel, the view
// ray is intersected with the (wave-displaced) water plane and the surface is
// shaded as seen from below:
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

layout(location = 0) in vec2 inTexCoord;
layout(location = 0) out vec4 outColor;

const float PI = 3.14159265359;
const float GROUND_RADIUS_KM = 6360.0;
const float ATMOSPHERE_RADIUS_KM = 6460.0;
const float WATER_IOR = 1.333;
const float WATER_F0 = 0.02;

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

// Projects a world point to screen UV. Returns false when behind the camera.
bool WorldToScreenUV(vec3 worldPos, out vec2 uv) {
    vec4 clipPos = globalUniforms.viewProj * vec4(worldPos, 1.0);
    if (clipPos.w <= 1e-5) {
        uv = vec2(0.5);
        return false;
    }
    uv = clamp(clipPos.xy / clipPos.w * 0.5 + 0.5, vec2(0.002), vec2(0.998));
    return true;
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

// ---------------------------------------------------------------------------
// Gerstner waves (same 4 wave trains as the above-water surface)
// ---------------------------------------------------------------------------

float WavePhaseSpeed(float k, float depth) {
    float h = max(depth, 0.05);
    return sqrt((9.81 / k) * tanh(k * h));
}

float WaveShoalingScale(float depth, float waveScale) {
    float h = max(depth, 0.0);
    float shoreFade = smoothstep(0.03, 0.35, h);
    float shoal = 1.0 + 0.85 * (1.0 - smoothstep(0.35, 2.2, h));
    return max(waveScale, 0.0) * shoreFade * shoal;
}

float WaveBreakingFactor(float depth, float ampScale) {
    float steepness = 0.23 * max(ampScale, 0.0);
    float iribarren = 0.08 / sqrt(max(steepness, 0.01));
    float breaking = smoothstep(0.35, 0.70, steepness) * (1.0 - smoothstep(0.60, 2.40, max(depth, 0.0)));
    float plunging = smoothstep(0.50, 1.50, iribarren);
    return clamp(breaking * mix(0.65, 1.0, plunging), 0.0, 1.0);
}

float LimitedWaveSteepness(float baseSteepness, float depth, float ampScale) {
    return baseSteepness * (1.0 - 0.45 * WaveBreakingFactor(depth, ampScale));
}

void AccumulateWaveDerivatives(vec4 wave, vec2 xz, float t, float ampScale, float depth, inout vec3 tangent, inout vec3 bitangent) {
    vec2 dir = normalize(wave.xy);
    float steepness = LimitedWaveSteepness(wave.z * ampScale, depth, ampScale);
    float k = 2.0 * PI / wave.w;
    float c = WavePhaseSpeed(k, depth);
    float f = k * (dot(dir, xz) - c * t);
    float sinF = sin(f);
    float cosF = cos(f);
    tangent += vec3(
        -dir.x * dir.x * (steepness * sinF),
        dir.x * (steepness * cosF),
        -dir.x * dir.y * (steepness * sinF));
    bitangent += vec3(
        -dir.x * dir.y * (steepness * sinF),
        dir.y * (steepness * cosF),
        -dir.y * dir.y * (steepness * sinF));
}

float GerstnerHeight(vec2 xz, float t, float ampScale, float depth) {
    float h = 0.0;
    vec4 waves[4] = vec4[4](
        vec4( 0.85,  0.52, 0.085, 11.5),
        vec4(-0.40,  0.91, 0.065,  7.2),
        vec4( 0.25, -0.96, 0.048,  4.3),
        vec4(-0.92, -0.38, 0.032,  2.6));
    for (int i = 0; i < 4; ++i) {
        vec2 dir = normalize(waves[i].xy);
        float steepness = LimitedWaveSteepness(waves[i].z * ampScale, depth, ampScale);
        float k = 2.0 * PI / waves[i].w;
        float c = WavePhaseSpeed(k, depth);
        float f = k * (dot(dir, xz) - c * t);
        h += (steepness / k) * sin(f);
    }
    return h;
}

vec3 GerstnerNormal(vec2 xz, float t, float ampScale, float depth) {
    vec3 tangent = vec3(1.0, 0.0, 0.0);
    vec3 bitangent = vec3(0.0, 0.0, 1.0);
    AccumulateWaveDerivatives(vec4( 0.85,  0.52, 0.085, 11.5), xz, t, ampScale, depth, tangent, bitangent);
    AccumulateWaveDerivatives(vec4(-0.40,  0.91, 0.065,  7.2), xz, t, ampScale, depth, tangent, bitangent);
    AccumulateWaveDerivatives(vec4( 0.25, -0.96, 0.048,  4.3), xz, t, ampScale, depth, tangent, bitangent);
    AccumulateWaveDerivatives(vec4(-0.92, -0.38, 0.032,  2.6), xz, t, ampScale, depth, tangent, bitangent);
    vec3 n = normalize(cross(bitangent, tangent));
    if (n.y < 0.0)
        n = -n;
    return n;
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
    // Safety: this pass is only meaningful when the camera is submerged.
    if (globalUniforms.cameraPosition.y >= globalUniforms.waterLevel)
        discard;
    if (globalUniforms.debugView != 0u && globalUniforms.debugView != 11u)
        discard;

    vec2 screenUV = gl_FragCoord.xy / vec2(globalUniforms.screenWidth, globalUniforms.screenHeight);
    vec3 camPos = globalUniforms.cameraPosition;
    float waterY = globalUniforms.waterLevel;
    float t = globalUniforms.time;

    // View ray through this pixel
    vec4 worldFar = globalUniforms.invViewProj * vec4(screenUV * 2.0 - 1.0, 1.0, 1.0);
    vec3 rayDir = normalize(worldFar.xyz / worldFar.w - camPos);

    // Looking down: the submerged scene shows directly (fogged in deferred).
    if (rayDir.y <= 0.001)
        discard;

    // Recover the local water column from the submerged depth buffer. A 4 m
    // default is used only where no bottom is visible.
    float sceneDepth = textureLod(depthTex, screenUV, 0.0).r;
    float waveDepth = 4.0;
    if (sceneDepth < 0.99999) {
        vec3 bottomPos = ReconstructWorldPos(screenUV, sceneDepth);
        waveDepth = max(waterY - bottomPos.y, 0.05);
    }

    // Intersect the water plane, then refine once with the wave height at the
    // hit point so the surface boundary moves with the waves. The refinement
    // fades out at grazing angles: dividing by a near-zero rayDir.y made the
    // boundary jitter, which showed as flickering at the water/ground junction.
    float ampScale = WaveShoalingScale(waveDepth, globalUniforms.waterWaveScale);
    float dist = (waterY - camPos.y) / rayDir.y;
    vec3 hitPos = camPos + rayDir * dist;
    float waveH = GerstnerHeight(hitPos.xz, t, ampScale, waveDepth) * smoothstep(0.02, 0.20, rayDir.y);
    dist = (waterY + waveH - camPos.y) / rayDir.y;
    if (dist <= 0.0)
        discard;
    hitPos = camPos + rayDir * dist;

    // Coverage alpha: fade the surface in above the horizon instead of a hard
    // cutoff, so the water/ground junction is a smooth transition.
    float alpha = smoothstep(0.001, 0.08, rayDir.y);

    // Manual depth test: submerged geometry closer than the surface occludes
    // it. Soft transition rather than a hard discard to avoid popping where
    // the bed rises to meet the surface.
    if (sceneDepth < 0.99999) {
        vec3 scenePos = ReconstructWorldPos(screenUV, sceneDepth);
        float sceneDist = dot(scenePos - camPos, rayDir);
        alpha *= smoothstep(dist - 0.3, dist + 0.3, sceneDist);
    }
    if (alpha <= 0.001)
        discard;

    // Surface normal at the hit point: analytic Gerstner (all 4 wave trains)
    // plus scrolling detail normals. Points up (out of the water).
    vec3 N = GerstnerNormal(hitPos.xz, t, ampScale, waveDepth);
    float detailFade = 1.0 - smoothstep(10.0, 60.0, dist);
    vec3 detailN = SampleDetailNormal(hitPos.xz * 2.5 + vec2(t * 0.09, t * 0.06), 0.10 * detailFade * globalUniforms.waterDetailNormalStrength);
    N = normalize(vec3(N.x + detailN.x, max(N.y, 0.35), N.z + detailN.z));

    // Angle of incidence from below and exact Fresnel (water -> air). The
    // exact curve reaches 1 at the critical angle and stays there (TIR), so
    // it drives the window -> mirror blend directly.
    float cosI = clamp(dot(rayDir, N), 0.0, 1.0);
    float sinT2 = max(1.0 - cosI * cosI, 0.0) * WATER_IOR * WATER_IOR;
    float fresnel = FresnelDielectric(cosI, WATER_IOR, 1.0);

    // Atmospheric sun transmittance (for the murk/scatter tint)
    float camAltKm = max(globalUniforms.atmosphereAltitudeKm + max(camPos.y * 0.001, 0.0), 0.005);
    float camR = min(GROUND_RADIUS_KM + camAltKm, ATMOSPHERE_RADIUS_KM - 0.05);
    vec3 sunDir = normalize(-globalUniforms.lightDirection);
    float sunHorizonFade = smoothstep(-0.04, 0.02, sunDir.y);
    vec3 sunTrans = textureLod(transmittanceLUT, TransmittanceUV(camR, sunDir.y), 0.0).rgb * sunHorizonFade;
    vec3 sunIlluminanceLux = globalUniforms.lightColor * globalUniforms.sunIlluminanceLux * sunTrans;
    vec3 skyIrradianceLux = textureLod(irradianceLUT, DirectionToEquirectUV(vec3(0.0, 1.0, 0.0)), 0.0).rgb * globalUniforms.irradianceIntensity;

    // Water scatter color, consistent with the deferred underwater fog and
    // the selected Jerlov/lake optical preset.
    vec3 scatterAlbedo = WaterScatterAlbedo();
    vec3 murkColor = scatterAlbedo * skyIrradianceLux * 0.09
                   + scatterAlbedo * sunIlluminanceLux * max(sunDir.y, 0.0) * 0.0125;

    // Beer-Lambert absorption over the underwater path (camera -> surface),
    // same coefficients and density scale as the deferred underwater fog.
    vec3 absorptionCoeff = WaterAbsorptionCoeff() * globalUniforms.waterUnderwaterFogDensity;
    vec3 pathTransmittance = exp(-dist * absorptionCoeff);

    float invExposure = 1.0 / max(globalUniforms.cameraExposure, 1e-8);

    // --- Snell's window: refracted above-water scene -----------------------
    vec3 windowColor = murkColor;
    if (sinT2 < 1.0) {
        vec3 refrDir = refract(rayDir, -N, WATER_IOR);
        vec2 refrUV;
        if (WorldToScreenUV(hitPos + refrDir * 40.0, refrUV)) {
            // The scene color copy already contains the sky and the
            // above-water geometry (rendered before this pass).
            windowColor = textureLod(sceneColorTex, refrUV, 0.0).rgb * invExposure;
        } else {
            windowColor = SamplePrefilteredEnv(refrDir, 0.06) * globalUniforms.irradianceIntensity;
        }
        windowColor = windowColor * pathTransmittance + murkColor * (1.0 - pathTransmittance);
    }

    // --- Total internal reflection: mirror of the submerged depths ---------
    vec3 reflDir = reflect(rayDir, N);
    vec3 tirColor = murkColor;
    vec2 reflUV;
    if (WorldToScreenUV(hitPos + reflDir * 10.0, reflUV)) {
        vec3 depthsColor = textureLod(sceneColorTex, reflUV, 0.0).rgb * invExposure;
        // The depths are already fogged by the deferred pass; blend toward
        // the murk so the reflection reads as underwater, not as a clear mirror.
        tirColor = mix(murkColor, depthsColor, 0.35);
    }
    // Modulate the murk with the wave normal so TIR never looks like a flat fill.
    tirColor *= 0.85 + 0.30 * clamp(dot(N, normalize(vec3(sunDir.x, 0.6, sunDir.z))), 0.0, 1.0);

    vec3 colorNits = mix(windowColor, tirColor, fresnel);

    // Sun glint on the underside of the surface (visible through the window).
    vec3 H = normalize(rayDir + sunDir);
    float NdotH = max(dot(N, H), 0.0);
    float glint = pow(NdotH, 400.0) * (1.0 - fresnel);
    colorNits += sunIlluminanceLux * glint * 0.02;

    vec3 preExposedHdr = clamp(colorNits * globalUniforms.cameraExposure, vec3(0.0), vec3(65000.0));
    outColor = vec4(preExposedHdr, alpha);
}
