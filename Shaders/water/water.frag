#version 450

// Physically-Based Animated Water Surface Fragment Shader
// Features (issue #45):
// - Gerstner wave normals (2 large waves vertex-displaced, 2 short waves per-pixel for LOD)
// - Flow map advection with two-phase scrolling (rivers, rapids)
// - Dual-scale scrolling procedural detail normal maps
// - Depth-buffer underwater reconstruction + Beer-Lambert spectral absorption
// - Screen-space refraction (clamped to underwater pixels)
// - Water-scoped SSR (raymarch against depth + HDR copies)
// - Physically-based Schlick Fresnel (F0 = 0.02) + Hillaire IBL sky reflections
// - GGX sun specular + variance-based specular anti-aliasing (LEAN-style)
// - Backlit wave-crest subsurface scattering
// - Underwater camera support (total internal reflection, inverted refraction, fog)
// - Stateless shoreline foam + persistent obstacle/rapids/wind foam
//   with photographic detail (crest/wave foam intentionally removed)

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
} globalUniforms;

layout(set = 1, binding = 0) uniform sampler2D depthTex;
layout(set = 1, binding = 1) uniform sampler2D sceneColorTex;
layout(set = 1, binding = 2) uniform sampler2D transmittanceLUT;
layout(set = 1, binding = 3) uniform sampler2D irradianceLUT;
layout(set = 1, binding = 4) uniform sampler2D prefilteredEnvLUT;
layout(set = 1, binding = 5) uniform sampler2D brdfLUT;
layout(set = 1, binding = 6) uniform sampler2D planarReflectionTex;
layout(set = 1, binding = 7) uniform WaterViewBuffer {
    mat4 reflectionViewProj;
    vec4 params; // x = reflection strength, y = refraction strength, zw = offscreen target size
} waterView;
layout(set = 1, binding = 8) uniform sampler2D refractionColorTex;
layout(set = 1, binding = 9) uniform sampler2D refractionDepthTex;
layout(set = 1, binding = 11) uniform sampler2D foamCurrentTex;
layout(set = 1, binding = 12) uniform sampler2D photographicFoamTex;

layout(location = 0) in vec3 inWorldPos;
layout(location = 1) in vec3 inWaveNormal;
layout(location = 2) in vec2 inWorldXZ;
layout(location = 3) in float inWaveCrest;
layout(location = 4) in float inDepthHint;
layout(location = 5) in vec2 inFlowDir;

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

vec2 WorldPosToScreenUV(vec3 worldPos) {
    vec4 clipPos = globalUniforms.viewProj * vec4(worldPos, 1.0);
    vec3 ndc = clipPos.xyz / max(clipPos.w, 1e-6);
    return ndc.xy * 0.5 + 0.5;
}

// Robust integer-lattice hash (Hoskins style, no sin). The previous
// fract(p * vec2(127.1, 311.7)) hash collapsed to fract(0.1*ix)/fract(0.7*iy)
// on integer lattice points, tiling every 10 cells with only ~50 distinct
// values — visible as repeating blob/checkerboard patterns in the foam.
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

float WindStreakFoam(vec2 worldXZ, float t, float windSpeed) {
    vec2 windDir = normalize(vec2(0.85, 0.52));
    vec2 crossDir = vec2(-windDir.y, windDir.x);
    float along = dot(worldXZ, windDir);
    float across = dot(worldXZ, crossDir);
    float streakNoise = ValueNoise(vec2(along * 0.18 - t * windSpeed * 0.35, across * 1.8));
    return smoothstep(0.58, 0.82, streakNoise) * smoothstep(1.5, 6.0, windSpeed) * 0.35;
}

float SamplePhotographicFoam(vec2 worldXZ, vec2 flowDir, float t, float viewDist) {
    float detailFade = 1.0 - smoothstep(12.0, 45.0, viewDist);
    if (detailFade <= 0.001)
        return 1.0;
    vec2 uv0 = worldXZ * 0.55 + flowDir * t * 0.15 + vec2(t * 0.015, -t * 0.011);
    vec2 uv1 = worldXZ * 1.37 - flowDir * t * 0.09 + vec2(0.37, 0.61);
    float a = textureLod(photographicFoamTex, uv0, 0.0).r;
    float b = textureLod(photographicFoamTex, uv1, 0.0).r;
    float photo = mix(a, b, 0.35);
    // Center the multiplier around 1 so detail does not simply erase coverage.
    return mix(1.0, 0.55 + 0.90 * photo, 0.65 * detailFade);
}

// ---------------------------------------------------------------------------
// Procedural detail normal maps (dual-scale scrolling)
// Generated from filtered value noise gradients — tileable, animated.
// ---------------------------------------------------------------------------

float DetailHeight(vec2 p) {
    float h = 0.0;
    h += ValueNoise(p * 1.00 + vec2( 0.0,  0.0)) * 0.50;
    h += ValueNoise(p * 2.13 + vec2( 5.2,  1.3)) * 0.25;
    h += ValueNoise(p * 4.31 + vec2( 9.7,  3.8)) * 0.15;
    h += ValueNoise(p * 8.77 + vec2( 2.1, 11.4)) * 0.10;
    return h;
}

vec3 SampleDetailNormal(vec2 uv, float strength) {
    const float eps = 0.06;
    float hC = DetailHeight(uv);
    float hX = DetailHeight(uv + vec2(eps, 0.0));
    float hZ = DetailHeight(uv + vec2(0.0, eps));
    return normalize(vec3((hC - hX) / eps * strength, 1.0, (hC - hZ) / eps * strength));
}

// Two-phase flow advection: sample two offset phases and blend so advected
// patterns never stretch indefinitely (Far Cry 5 / 80.lv River Editor technique).
vec3 SampleFlowAdvectedNormal(vec2 baseUV, vec2 flowDir, float t, float strength) {
    float flowLen = length(flowDir);
    if (flowLen < 0.001)
        return SampleDetailNormal(baseUV, strength);

    vec2 dir = flowDir / flowLen;
    float speed = flowLen;
    const float phaseDuration = 2.5;
    float phase0 = fract(t / phaseDuration);
    float phase1 = fract(t / phaseDuration + 0.5);
    float blend = abs(phase0 * 2.0 - 1.0);

    vec2 uv0 = baseUV - dir * speed * phase0 * phaseDuration;
    vec2 uv1 = baseUV - dir * speed * phase1 * phaseDuration;

    vec3 n0 = SampleDetailNormal(uv0, strength);
    vec3 n1 = SampleDetailNormal(uv1, strength);
    return normalize(mix(n0, n1, blend));
}

// Finite-depth dispersion, shoaling and steepness-limited breaking. These
// mirror water.vert/water_underwater.frag/deferred_lighting.comp so the
// visible surface and its caustics stay phase-locked.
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

// ---------------------------------------------------------------------------
// Short Gerstner waves evaluated per-pixel (wave detail LOD)
// The 2 shortest wavelengths are computed here instead of in the vertex
// shader, eliminating near-camera aliasing from the fixed 1 quad/m mesh.
// ---------------------------------------------------------------------------

vec3 GetShortWaveNormal(vec2 xz, float t, float ampScale, float depth) {
    vec3 n = vec3(0.0, 1.0, 0.0);

    // Wave 3: wavelength 4.3m
    {
        vec2 dir = normalize(vec2(0.25, -0.96));
        float steepness = LimitedWaveSteepness(0.048 * ampScale, depth, ampScale);
        float k = 2.0 * PI / 4.3;
        float c = WavePhaseSpeed(k, depth);
        float f = k * (dot(dir, xz) - c * t);
        float sinF = sin(f);
        float cosF = cos(f);
        n.x += -dir.x * steepness * cosF;
        n.z += -dir.y * steepness * cosF;
        n.y += steepness * sinF * 0.5;
    }
    // Wave 4: wavelength 2.6m
    {
        vec2 dir = normalize(vec2(-0.92, -0.38));
        float steepness = LimitedWaveSteepness(0.032 * ampScale, depth, ampScale);
        float k = 2.0 * PI / 2.6;
        float c = WavePhaseSpeed(k, depth);
        float f = k * (dot(dir, xz) - c * t);
        float sinF = sin(f);
        float cosF = cos(f);
        n.x += -dir.x * steepness * cosF;
        n.z += -dir.y * steepness * cosF;
        n.y += steepness * sinF * 0.5;
    }
    return normalize(n);
}

// Per-pixel Gerstner wave height (all 4 wave trains). Used for the crest
// factor instead of the vertex-interpolated value: interpolating a thresholded
// crest signal across the 1 quad/m mesh facets makes the foam follow the
// triangle diagonals — visible as a checkerboard/diamond pattern.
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

// Returns vec4(reflectionColor, hitMask). hitMask=0 means no SSR hit (miss).
vec4 SampleSSR(vec3 worldPos, vec3 N, vec3 V, float roughness, float viewDist) {
    if (globalUniforms.waterSSRStrength < 0.001)
        return vec4(0.0);

    vec3 R = reflect(-V, N);
    if (R.y < 0.01)
        return vec4(0.0);

    // Raymarch in screen space against the depth buffer
    vec3 rayPos = worldPos + N * 0.05;
    vec3 rayDir = R;

    const int MAX_STEPS = 24;
    const float STEP_SIZE = 0.25;
    const float MAX_DIST = 12.0;

    float travelled = 0.0;
    for (int i = 0; i < MAX_STEPS; ++i) {
        rayPos += rayDir * STEP_SIZE;
        travelled += STEP_SIZE;
        if (travelled > MAX_DIST)
            break;

        vec2 uv = WorldPosToScreenUV(rayPos);
        if (uv.x < 0.0 || uv.x > 1.0 || uv.y < 0.0 || uv.y > 1.0)
            break;

        float sceneDepth = textureLod(depthTex, uv, 0.0).r;
        if (sceneDepth >= 0.99999)
            continue;

        vec3 scenePos = ReconstructWorldPos(uv, sceneDepth);
        float diff = distance(rayPos, scenePos);

        // Hit: ray went below the scene surface
        if (rayPos.y < scenePos.y + 0.05 && diff < 1.5) {
            vec3 hitColor = textureLod(sceneColorTex, uv, 0.0).rgb;
            float invExposure = 1.0 / max(globalUniforms.cameraExposure, 1e-8);
            hitColor *= invExposure;

            // Fade on distance and edge of screen
            float distFade = 1.0 - smoothstep(MAX_DIST * 0.5, MAX_DIST, travelled);
            vec2 edge = smoothstep(vec2(0.0), vec2(0.15), uv) * smoothstep(vec2(0.0), vec2(0.15), 1.0 - uv);
            float edgeFade = edge.x * edge.y;

            // Roughness blur: lerp toward a wider sample
            float blur = roughness * 4.0;
            vec3 blurred = vec3(0.0);
            blurred += textureLod(sceneColorTex, uv + vec2( blur * 0.005, 0.0), 0.0).rgb;
            blurred += textureLod(sceneColorTex, uv + vec2(-blur * 0.005, 0.0), 0.0).rgb;
            blurred += textureLod(sceneColorTex, uv + vec2(0.0,  blur * 0.005), 0.0).rgb;
            blurred += textureLod(sceneColorTex, uv + vec2(0.0, -blur * 0.005), 0.0).rgb;
            blurred *= 0.25 * invExposure;

            vec3 result = mix(hitColor, blurred, clamp(roughness * 3.0, 0.0, 1.0));
            float hitMask = distFade * edgeFade;
            return vec4(max(result, vec3(0.0)), hitMask);
        }
    }
    return vec4(0.0);
}

// Projective planar reflection from the mirrored half-res target. Returns
// vec4(color, blendMask); a zero mask preserves the environment/SSR fallback.
vec4 SamplePlanarReflection(vec3 worldPos, vec3 N, float roughness) {
    float strength = clamp(waterView.params.x, 0.0, 1.0);
    if (strength <= 0.001)
        return vec4(0.0);

    vec4 clipPos = waterView.reflectionViewProj * vec4(worldPos, 1.0);
    if (clipPos.w <= 0.0)
        return vec4(0.0);

    vec2 uv = clipPos.xy / clipPos.w * 0.5 + 0.5;
    vec2 edge = smoothstep(vec2(0.0), vec2(0.08), uv) * smoothstep(vec2(0.0), vec2(0.08), 1.0 - uv);
    float edgeFade = edge.x * edge.y;
    if (edgeFade <= 0.001)
        return vec4(0.0);

    // Normal-driven distortion is strongest nearby and settles with distance,
    // avoiding a swimming mirror image at the horizon.
    uv += N.xz * (0.028 / max(1.0, clipPos.w * 0.08));
    uv = clamp(uv, vec2(0.001), vec2(0.999));

    vec2 texel = 1.0 / max(waterView.params.zw, vec2(1.0));
    float radius = 0.5 + roughness * 5.0;
    vec2 dx = vec2(texel.x * radius, 0.0);
    vec2 dy = vec2(0.0, texel.y * radius);
    vec3 color = textureLod(planarReflectionTex, uv, 0.0).rgb * 0.40;
    color += textureLod(planarReflectionTex, uv + dx, 0.0).rgb * 0.15;
    color += textureLod(planarReflectionTex, uv - dx, 0.0).rgb * 0.15;
    color += textureLod(planarReflectionTex, uv + dy, 0.0).rgb * 0.15;
    color += textureLod(planarReflectionTex, uv - dy, 0.0).rgb * 0.15;
    color *= 1.0 / max(globalUniforms.cameraExposure, 1e-8);
    return vec4(max(color, vec3(0.0)), edgeFade * strength);
}

// Samples the dedicated submerged-geometry target. Invalid/background taps
// return a zero mask so the existing screen-space refraction remains fallback.
vec4 SampleRefractionTarget(vec3 worldPos, vec2 screenUV, vec3 N, float waterDepth, float viewDist, out float opticalDepth) {
    opticalDepth = 0.0;
    float strength = clamp(waterView.params.y, 0.0, 1.0);
    if (strength <= 0.001)
        return vec4(0.0);

    vec2 offset = N.xz * (0.024 * min(waterDepth, 1.5)) / max(viewDist * 0.12, 1.0);
    vec2 uv = screenUV + offset;
    vec2 edge = smoothstep(vec2(0.0), vec2(0.08), uv) * smoothstep(vec2(0.0), vec2(0.08), 1.0 - uv);
    float edgeFade = edge.x * edge.y;
    if (edgeFade <= 0.001)
        return vec4(0.0);
    uv = clamp(uv, vec2(0.001), vec2(0.999));

    float sceneDepth = textureLod(refractionDepthTex, uv, 0.0).r;
    if (sceneDepth >= 0.99999 || sceneDepth + 1e-5 < gl_FragCoord.z)
        return vec4(0.0);

    vec3 scenePos = ReconstructWorldPos(uv, sceneDepth);
    if (scenePos.y > globalUniforms.waterLevel + 0.05)
        return vec4(0.0);
    opticalDepth = distance(scenePos, worldPos);

    vec2 texel = 1.0 / max(waterView.params.zw, vec2(1.0));
    float radius = 0.75 + min(waterDepth, 2.0);
    vec2 dx = vec2(texel.x * radius, 0.0);
    vec2 dy = vec2(0.0, texel.y * radius);
    vec3 color = textureLod(refractionColorTex, uv, 0.0).rgb * 0.60;
    color += textureLod(refractionColorTex, uv + dx, 0.0).rgb * 0.10;
    color += textureLod(refractionColorTex, uv - dx, 0.0).rgb * 0.10;
    color += textureLod(refractionColorTex, uv + dy, 0.0).rgb * 0.10;
    color += textureLod(refractionColorTex, uv - dy, 0.0).rgb * 0.10;
    color *= 1.0 / max(globalUniforms.cameraExposure, 1e-8);
    return vec4(max(color, vec3(0.0)), edgeFade * strength);
}

// ---------------------------------------------------------------------------
// BRDF functions
// ---------------------------------------------------------------------------

// Exact unpolarized dielectric Fresnel reflectance (average of the s and p
// polarizations). Schlick's approximation reads ~22% low at 53 deg and ~14%
// high at 80 deg for water (IOR 1.333), which over-mirrors the mid-distance;
// the exact curve is cheap enough to evaluate directly. Returns 1 on TIR.
// n1 = incident medium IOR, n2 = transmitted medium IOR.
float FresnelDielectric(float cosI, float n1, float n2) {
    cosI = clamp(cosI, 0.0, 1.0);
    float eta = n1 / n2;
    float sinT2 = eta * eta * max(1.0 - cosI * cosI, 0.0);
    if (sinT2 >= 1.0)
        return 1.0; // total internal reflection
    float cosT = sqrt(max(1.0 - sinT2, 0.0));
    float rs = (n1 * cosI - n2 * cosT) / max(n1 * cosI + n2 * cosT, 1e-6);
    float rp = (n1 * cosT - n2 * cosI) / max(n1 * cosT + n2 * cosI, 1e-6);
    return clamp(0.5 * (rs * rs + rp * rp), 0.0, 1.0);
}

// waterMurkiness selects six equal intervals: clear lake (legacy), Jerlov
// I, IA, IB, II, III, then humic lake (legacy) at 0, 1/6, ... 1.
// Jerlov values are linear-sRGB beam-attenuation (sigma_t) and
// single-scattering-albedo fits for D65 over 0.5-5 m, derived from the
// Solonenko & Mobley (2015) spectral IOPs (jerlov 1.22.0 export).
// Intermediate slider values are blends, not additional measured water types.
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
        vec3(0.58, 0.22, 0.14),             // Clear lake (existing default)
        vec3(0.34816452, 0.05720980, 0.01540465), // Jerlov I
        vec3(0.34831257, 0.05951312, 0.02221918), // Jerlov IA
        vec3(0.38669247, 0.11012199, 0.08614435), // Jerlov IB
        vec3(0.57931021, 0.42118128, 0.53279578), // Jerlov II
        vec3(1.04003143, 1.06107048, 1.48565491), // Jerlov III
        vec3(0.30, 0.75, 1.60)              // Humic lake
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

float DistributionGGX(vec3 N, vec3 H, float roughness) {
    float a = roughness * roughness;
    float a2 = a * a;
    float NdotH = max(dot(N, H), 0.0);
    float denom = (NdotH * NdotH) * (a2 - 1.0) + 1.0;
    return a2 / max(PI * denom * denom, 1e-6);
}

float GeometrySchlickGGX(float NdotV, float roughness) {
    float r = roughness + 1.0;
    float k = (r * r) / 8.0;
    return NdotV / max(NdotV * (1.0 - k) + k, 1e-6);
}

float GeometrySmith(vec3 N, vec3 V, vec3 L, float roughness) {
    return GeometrySchlickGGX(max(dot(N, V), 0.0), roughness) *
           GeometrySchlickGGX(max(dot(N, L), 0.0), roughness);
}

// ---------------------------------------------------------------------------
// Main
// ---------------------------------------------------------------------------

void main() {
    // Bypass water rendering when inspecting G-Buffer / AO / Shadow debug views
    if (globalUniforms.debugView != 0u && globalUniforms.debugView != 11u)
        discard;

    // This mesh pass is above-water only. When the camera is submerged, the
    // surface is rendered by the dedicated full-screen pass
    // (Shaders/water/water_underwater.frag) which handles Snell's window,
    // total internal reflection and refraction of the above-water scene.
    if (globalUniforms.cameraPosition.y < globalUniforms.waterLevel)
        discard;

    vec2 screenUV = gl_FragCoord.xy / vec2(globalUniforms.screenWidth, globalUniforms.screenHeight);
    float sceneDepth = textureLod(depthTex, screenUV, 0.0).r;

    vec3 V_vec = globalUniforms.cameraPosition - inWorldPos;
    float viewDist = length(V_vec);
    vec3 V = V_vec / max(viewDist, 1e-5);

    // Compute true vertical & optical water depth from opaque scene depth buffer
    float waterDepth = inDepthHint;
    float opticalDepth = inDepthHint;
    if (sceneDepth < 0.99999) {
        vec3 sceneWorldPos = ReconstructWorldPos(screenUV, sceneDepth);
        waterDepth = max(inWorldPos.y - sceneWorldPos.y, 0.0);
        opticalDepth = max(length(sceneWorldPos - inWorldPos), 0.0);
    }

    // Soft shoreline fade where water meets sand/rocks
    float edgeAlpha = smoothstep(0.0, 0.16, waterDepth);
    if (edgeAlpha <= 0.001)
        discard;

    // ------------------------------------------------------------------
    // Normal computation: large waves (vertex) + short waves (per-pixel)
    // + dual-scale flow-advected detail normals + micro-ripples
    // ------------------------------------------------------------------

    float shoreAtten = WaveShoalingScale(waterDepth, globalUniforms.waterWaveScale);

    // Short Gerstner waves per-pixel (replaces vertex-displaced short waves)
    float shortWaveFade = 1.0 - smoothstep(30.0, 120.0, viewDist);
    vec3 shortWaveN = GetShortWaveNormal(inWorldXZ, globalUniforms.time, shoreAtten * shortWaveFade, waterDepth);

    // Dual-scale scrolling detail normals with flow advection
    float detailFade = 1.0 - smoothstep(20.0, 80.0, viewDist);
    float detailStrength = 0.12 * detailFade * globalUniforms.waterDetailNormalStrength;

    vec2 flowDir = inFlowDir;
    float t = globalUniforms.time;

    // Per-pixel crest factor from the analytic wave height (smooth, no mesh
    // faceting) — used for crest foam and backlit SSS.
    float crestFactor = clamp(GerstnerHeight(inWorldXZ, t, shoreAtten, waterDepth) * 4.5, 0.0, 1.0);

    // Scale 1: large detail (0.15m features), slow scroll
    vec3 detailN1 = SampleFlowAdvectedNormal(inWorldXZ * 1.8 + vec2(t * 0.08, t * 0.05), flowDir * 0.6, t, detailStrength);
    // Scale 2: small detail (0.04m features), faster scroll, different direction
    vec3 detailN2 = SampleDetailNormal(inWorldXZ * 6.5 + vec2(-t * 0.22, t * 0.16) + flowDir * t * 0.8, detailStrength * 0.7);

    // Legacy micro-ripples as distance fallback
    float rippleFade = 1.0 - smoothstep(25.0, 140.0, viewDist);
    vec3 rippleN = vec3(0.0, 1.0, 0.0);
    if (rippleFade > 0.01) {
        const float eps = 0.08;
        float hC = ValueNoise(inWorldXZ * 0.95 + vec2(t * 0.55, t * 0.35)) * 0.50
                 + ValueNoise(inWorldXZ * 2.15 + vec2(-t * 0.85, t * 0.60)) * 0.30
                 + ValueNoise(inWorldXZ * 4.80 + vec2(t * 1.15, -t * 0.95)) * 0.20;
        float hX = ValueNoise((inWorldXZ + vec2(eps, 0.0)) * 0.95 + vec2(t * 0.55, t * 0.35)) * 0.50
                 + ValueNoise((inWorldXZ + vec2(eps, 0.0)) * 2.15 + vec2(-t * 0.85, t * 0.60)) * 0.30
                 + ValueNoise((inWorldXZ + vec2(eps, 0.0)) * 4.80 + vec2(t * 1.15, -t * 0.95)) * 0.20;
        float hZ = ValueNoise((inWorldXZ + vec2(0.0, eps)) * 0.95 + vec2(t * 0.55, t * 0.35)) * 0.50
                 + ValueNoise((inWorldXZ + vec2(0.0, eps)) * 2.15 + vec2(-t * 0.85, t * 0.60)) * 0.30
                 + ValueNoise((inWorldXZ + vec2(0.0, eps)) * 4.80 + vec2(t * 1.15, -t * 0.95)) * 0.20;
        float strength = 0.14 * rippleFade;
        rippleN = normalize(vec3((hC - hX) / eps * strength, 1.0, (hC - hZ) / eps * strength));
    }

    // Combine all normal layers: sum the XZ slope perturbations from each
    // layer and keep the large-wave Y. (Multiplying the Y components would
    // collapse the normal toward horizontal and produce shading noise.)
    vec3 N = normalize(vec3(
        inWaveNormal.x + shortWaveN.x + detailN1.x + detailN2.x + rippleN.x,
        max(inWaveNormal.y, 0.35),
        inWaveNormal.z + shortWaveN.z + detailN1.z + detailN2.z + rippleN.z
    ));

    float NdotV = max(dot(N, V), 0.001);

    // Exact dielectric Fresnel, air -> water (IOR 1.333)
    float fresnel = FresnelDielectric(NdotV, 1.0, WATER_IOR);

    // Atmospheric sun illuminance at camera altitude
    float camAltKm = max(globalUniforms.atmosphereAltitudeKm + max(globalUniforms.cameraPosition.y * 0.001, 0.0), 0.005);
    float camR = min(GROUND_RADIUS_KM + camAltKm, ATMOSPHERE_RADIUS_KM - 0.05);
    vec3 sunDir = normalize(-globalUniforms.lightDirection);
    float sunHorizonFade = smoothstep(-0.04, 0.02, sunDir.y);
    vec3 sunTrans = textureLod(transmittanceLUT, TransmittanceUV(camR, sunDir.y), 0.0).rgb * sunHorizonFade;
    vec3 sunIlluminanceLux = globalUniforms.lightColor * globalUniforms.sunIlluminanceLux * sunTrans;

    // ------------------------------------------------------------------
    // Refraction / underwater scene color
    // ------------------------------------------------------------------

    vec3 refractedNits = vec3(0.0);
    vec3 waterTransmittance = vec3(1.0);

    {
        // Above water: screen-space refraction (clamped to underwater pixels)
        vec2 refractOffset = N.xz * (0.024 * min(waterDepth, 1.5)) / max(viewDist * 0.12, 1.0);
        vec2 refractUV = clamp(screenUV + refractOffset, vec2(0.002), vec2(0.998));
        float refractDepth = textureLod(depthTex, refractUV, 0.0).r;
        if (refractDepth < gl_FragCoord.z) {
            refractUV = screenUV;
        }
        vec3 refractedPreExposed = textureLod(sceneColorTex, refractUV, 0.0).rgb;
        float invExposure = 1.0 / max(globalUniforms.cameraExposure, 1e-8);
        vec3 screenRefractionNits = refractedPreExposed * invExposure;

        float targetOpticalDepth = opticalDepth;
        vec4 targetRefraction = SampleRefractionTarget(inWorldPos, screenUV, N, waterDepth, viewDist, targetOpticalDepth);
        refractedNits = mix(screenRefractionNits, targetRefraction.rgb, clamp(targetRefraction.a, 0.0, 1.0));
        opticalDepth = mix(opticalDepth, targetOpticalDepth, clamp(targetRefraction.a, 0.0, 1.0));

        // Beer-Lambert spectral water absorption (measured presets, murk-blended)
        vec3 absorptionCoeff = WaterAbsorptionCoeff();
        waterTransmittance = exp(-opticalDepth * absorptionCoeff);
    }

    // Volumetric scatter color inside the water body
    vec3 skyIrradianceLux = textureLod(irradianceLUT, DirectionToEquirectUV(vec3(0.0, 1.0, 0.0)), 0.0).rgb * globalUniforms.irradianceIntensity;
    // Single-scattering albedo follows the selected optical water type.
    // Shallow water receives more downwelling light; deep water is darker.
    vec3 waterBodyAlbedo = WaterScatterAlbedo() * mix(1.0, 0.40, smoothstep(0.0, 3.2, waterDepth));
    vec3 waterBodyNits = (waterBodyAlbedo / PI) * (skyIrradianceLux + sunIlluminanceLux * max(sunDir.y, 0.0) * 0.35);

    // Backlit subsurface scattering glow through wave crests
    float sssFactor = pow(clamp(dot(V, -sunDir + N * 0.45), 0.0, 1.0), 4.0) * (0.35 + 0.65 * crestFactor);
    vec3 sssNits = vec3(0.03, 0.22, 0.18) * (sunIlluminanceLux / PI) * sssFactor * 0.45;

    vec3 underwaterNits = refractedNits * waterTransmittance + waterBodyNits * (1.0 - waterTransmittance) + sssNits;

    // ------------------------------------------------------------------
    // Reflections: SSR + environment
    // ------------------------------------------------------------------

    vec3 R = reflect(-V, N);

    // Variance-based specular anti-aliasing: estimate the normal variance over
    // the pixel footprint from screen-space derivatives and convert it to
    // additional roughness (Toksvig/Curran style, LEAN-mapping inspired).
    // This keeps sun glitter stable at distance instead of aliasing.
    vec3 dNdx = dFdx(N);
    vec3 dNdy = dFdy(N);
    float normalVariance = dot(dNdx, dNdx) + dot(dNdy, dNdy);
    // Base roughness from wind-driven capillary slopes (Cox & Munk: mean
    // square slope = 0.003 + 0.00512 * U, U in m/s). Capillary slopes are
    // sub-pixel and must be carried as roughness, not geometry. The distance
    // ramp on top keeps specular anti-aliasing at range.
    float meanSquareSlope = 0.003 + 0.00512 * max(globalUniforms.waterWindSpeed, 0.0);
    float windRoughness = clamp(sqrt(meanSquareSlope) * 0.8, 0.03, 0.4);
    float distanceRoughness = mix(windRoughness, 0.14, smoothstep(20.0, 140.0, viewDist));
    float varianceRoughness = normalVariance * 0.25 * globalUniforms.waterSpecularAAStrength;
    float waterRoughness = clamp(distanceRoughness + varianceRoughness, 0.035, 0.35);

    // Environment reflection (above water only; the underwater surface is
    // shaded by the dedicated full-screen pass).
    R.y = max(R.y, 0.02); // Keep reflection above horizon
    vec3 envReflectionNits = SamplePrefilteredEnv(R, waterRoughness) * globalUniforms.irradianceIntensity;

    // Planar reflection is the primary still-water reflection. SSR remains a
    // fallback for off-screen geometry and for pixels outside the mirrored view.
    vec4 planarReflection = SamplePlanarReflection(inWorldPos, N, waterRoughness);
    envReflectionNits = mix(envReflectionNits, planarReflection.rgb, clamp(planarReflection.a, 0.0, 1.0));

    // Screen-space reflections
    if (globalUniforms.waterSSRStrength > 0.001) {
        vec4 ssr = SampleSSR(inWorldPos, N, V, waterRoughness, viewDist);
        // Blend SSR over env reflection using the hit mask (standard SSR blend).
        // ssrBlend attenuates by roughness: sharp water gets strong SSR,
        // rough water falls back to env reflection.
        float ssrBlend = clamp((1.0 - waterRoughness * 2.0) * globalUniforms.waterSSRStrength, 0.0, 0.85);
        float blendFactor = ssr.a * ssrBlend;
        envReflectionNits = mix(envReflectionNits, ssr.rgb, blendFactor);
    }

    // Direct GGX sun specular glints
    float NdotL = max(dot(N, sunDir), 0.0);
    vec3 sunSpecNits = vec3(0.0);
    if (NdotL > 0.0) {
        vec3 H = normalize(V + sunDir);
        float NDF = DistributionGGX(N, H, max(waterRoughness, 0.035));
        float G = GeometrySmith(N, V, sunDir, max(waterRoughness, 0.035));
        float F_sun = FresnelDielectric(max(dot(H, V), 0.0), 1.0, WATER_IOR);
        sunSpecNits = ((NDF * G * F_sun) / max(4.0 * NdotV * NdotL, 1e-5)) * sunIlluminanceLux * NdotL;
    }

    vec3 waterSurfaceNits = mix(underwaterNits, envReflectionNits, fresnel) + sunSpecNits;

    // ------------------------------------------------------------------
    // Foam: coverage mask from all sources, eroded by advected fbm noise so
    // edges stay soft and natural instead of binary thresholded blobs.
    // ------------------------------------------------------------------

    // Fbm foam texture, advected by the flow field (two offset scales).
    float foamTex = ValueNoise(inWorldXZ * 2.3 + vec2(t * 0.35, -t * 0.22) + flowDir * t * 1.2) * 0.55
                  + ValueNoise(inWorldXZ * 5.1 - vec2(t * 0.50,  t * 0.40) + flowDir * t * 1.8) * 0.30
                  + ValueNoise(inWorldXZ * 11.0 + vec2(t * 0.80,  t * 0.60)) * 0.15;
    foamTex *= SamplePhotographicFoam(inWorldXZ, flowDir, t, viewDist);

    // Baked world-space depth is used only to gate foam sources. The
    // reconstructed waterDepth remains the shoreline/optical depth: replacing
    // it here made the shoreline disappear at grazing views.
    float foamDepth = max(inDepthHint, 0.0);

    // Shoreline mask with an animated lapping edge (advances/retreats over time).
    // Kept narrow: a wide band reads as a solid white ring around the shore.
    float shoreLap = sin(waterDepth * 14.0 - t * 2.8 + foamTex * 6.0) * 0.5 + 0.5;
    float shoreMask = 1.0 - smoothstep(0.02, 0.28 + shoreLap * 0.22, waterDepth);

    // Obstacle foam is intentionally conservative. A raw world-space
    // Laplacian also responds to perspective on a perfectly flat plane, so
    // reject incomplete neighborhoods, normalize by the local footprint,
    // and limit the effect to shallow, non-grazing, nearby water.
    float obstacleMask = 0.0;
    if (sceneDepth < 0.99999 && foamDepth > 0.05 && foamDepth < 1.25) {
        vec2 texelSize = 1.0 / vec2(globalUniforms.screenWidth, globalUniforms.screenHeight);
        float depthC = textureLod(depthTex, screenUV, 0.0).r;
        float depthL = textureLod(depthTex, screenUV - vec2(texelSize.x * 2.0, 0.0), 0.0).r;
        float depthR = textureLod(depthTex, screenUV + vec2(texelSize.x * 2.0, 0.0), 0.0).r;
        float depthD = textureLod(depthTex, screenUV - vec2(0.0, texelSize.y * 2.0), 0.0).r;
        float depthU = textureLod(depthTex, screenUV + vec2(0.0, texelSize.y * 2.0), 0.0).r;
        bool validNeighbors = depthL < 0.99999 && depthR < 0.99999 && depthD < 0.99999 && depthU < 0.99999;
        if (validNeighbors) {
            vec3 posC = ReconstructWorldPos(screenUV, depthC);
            vec3 posL = ReconstructWorldPos(screenUV - vec2(texelSize.x * 2.0, 0.0), depthL);
            vec3 posR = ReconstructWorldPos(screenUV + vec2(texelSize.x * 2.0, 0.0), depthR);
            vec3 posD = ReconstructWorldPos(screenUV - vec2(0.0, texelSize.y * 2.0), depthD);
            vec3 posU = ReconstructWorldPos(screenUV + vec2(0.0, texelSize.y * 2.0), depthU);
            float laplacian = length(posL + posR + posD + posU - 4.0 * posC);
            float footprint = max(max(length(posR - posL), length(posU - posD)), 0.001);
            float discontinuity = laplacian / footprint;
            float nDotV = abs(dot(normalize(inWaveNormal), V));
            float angleFade = smoothstep(0.18, 0.45, nDotV);
            obstacleMask = smoothstep(0.80, 2.50, discontinuity) * 0.35 * angleFade
                         * (1.0 - smoothstep(10.0, 25.0, viewDist));
        }
    }

    // Rapids are fast, shallow flow — not every sloped basin wall. Baked
    // lake flow is at most 1 at the default Flow Strength, below this
    // threshold; raising the slider deliberately authors stronger rapids.
    // The depth gate keeps those rapids out of the deep basin interior.
    float flowSpeed = length(flowDir);
    float rapidsDepthFade = 1.0 - smoothstep(0.30, 1.10, foamDepth);
    float rapidsMask = smoothstep(1.10, 1.90, flowSpeed) * rapidsDepthFade * 0.45;

    // Combine sources into a coverage mask, then erode with the foam texture:
    // high mask + high noise -> solid foam, edges break up softly. The erosion
    // is deliberately strong so no source forms a solid white outline.
    float windStreaks = WindStreakFoam(inWorldXZ, t, globalUniforms.waterWindSpeed);
    float foamMask = clamp(shoreMask * 0.85 + obstacleMask + rapidsMask + windStreaks, 0.0, 1.0);
    float foamErode = smoothstep(0.20, 0.80, foamTex);
    float foam = clamp(foamMask * 1.4 - (1.0 - foamErode) * 1.5, 0.0, 1.0);
    foam = clamp(foam * globalUniforms.waterFoamIntensity, 0.0, 1.0);

    // The history target contains only obstacle/rapids/wind foam. Shoreline
    // foam is evaluated statelessly above so its animated contour cannot be
    // smeared into a solid ring by temporal accumulation. Max preserves the
    // current shoreline while adding validated persistent foam elsewhere.
    float persistentFoam = textureLod(foamCurrentTex, screenUV, 0.0).r;
    float historyBlend = clamp(globalUniforms.waterFoamPersistence, 0.0, 1.0);
    if ((globalUniforms.flags & (1u << 10)) == 0u)
        historyBlend = 0.0;
    foam = max(foam, persistentFoam * historyBlend);

    // Measured foam reflectance: fresh whitecaps ~40%, up to ~55% breaking,
    // ~18% aged (csarko.sh survey) — not a pure white albedo.
    vec3 foamAlbedo = vec3(0.50, 0.52, 0.54);
    vec3 foamNits = (foamAlbedo / PI) * (skyIrradianceLux + sunIlluminanceLux * max(dot(N, sunDir), 0.0));

    vec3 finalNits = mix(waterSurfaceNits, foamNits, foam);

    vec3 preExposedHdr = clamp(finalNits * globalUniforms.cameraExposure, vec3(0.0), vec3(65000.0));
    outColor = vec4(preExposedHdr, edgeAlpha);
}
