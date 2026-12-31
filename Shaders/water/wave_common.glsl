#ifndef WATER_WAVE_COMMON_GLSL
#define WATER_WAVE_COMMON_GLSL

// Shared deterministic Gerstner bank for every water evaluator. Keeping the
// parameters and phase equations here prevents the visible surface, underwater
// intersection and caustics from drifting onto different wave trains.
// Unreal Water Waves uses the same approach: a seeded bank, a dominant wind
// direction with angular spread, and wavelength/steepness falloff.

const float WATER_PI = 3.14159265359;
const int WATER_WAVE_COUNT = 12;
const int WATER_LOD_ALL = 0;
const int WATER_LOD_MACRO = 1;
const int WATER_LOD_MICRO = 2;
const float WATER_WAVE_SEED = 37.0;

struct WaterWave {
    vec2 direction;
    float steepness;
    float wavelength;
    float phase;
};

// The same table is included by Data/Graphics/WaterWaveBank.hpp for CPU
// camera coverage, so C++ and GPU evaluators cannot drift to different waves.
#define WATER_WAVE_FIRST(dx, dz, steepness, wavelength, phase) WaterWave(vec2(dx, dz), steepness, wavelength, phase)
#define WATER_WAVE_NEXT(dx, dz, steepness, wavelength, phase) ,WaterWave(vec2(dx, dz), steepness, wavelength, phase)
const WaterWave WATER_WAVES[WATER_WAVE_COUNT] = WaterWave[WATER_WAVE_COUNT](
#include "Sources/Engine/Data/Public/Data/Graphics/WaterWaveTable.inc"
);
#undef WATER_WAVE_FIRST
#undef WATER_WAVE_NEXT

// Normalized steepness-weighted mean direction of WATER_WAVES (matches WaterWaveBank.hpp).
const vec2 WATER_DEFAULT_WIND_DIR = vec2(0.715593406, 0.698517056);

vec2 RotateWaterWaveDir(vec2 waveDir, vec2 windDirXZ) {
    float lenSq = dot(windDirXZ, windDirXZ);
    if (lenSq <= 1e-8)
        return waveDir;
    vec2 w = windDirXZ * inversesqrt(lenSq);
    float cosA = dot(WATER_DEFAULT_WIND_DIR, w);
    float sinA = WATER_DEFAULT_WIND_DIR.x * w.y - WATER_DEFAULT_WIND_DIR.y * w.x;
    return vec2(waveDir.x * cosA - waveDir.y * sinA, waveDir.x * sinA + waveDir.y * cosA);
}

WaterWave GetWaterWave(int index) {
    return WATER_WAVES[index];
}

bool IsMacroWaterWave(int index) {
    // The terrain water mesh has roughly one quad per metre. Waves shorter
    // than 4 m are evaluated per pixel instead of being vertex-displaced.
    return GetWaterWave(index).wavelength >= 4.0;
}

float WaterMicroWaveFade(int index, float viewDist) {
    if (IsMacroWaterWave(index))
        return 1.0;
    float wavelength = GetWaterWave(index).wavelength;
    return 1.0 - smoothstep(10.0 * wavelength, 26.0 * wavelength, max(viewDist, 0.0));
}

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
    float steepness = 0.27 * max(ampScale, 0.0);
    float breaking = smoothstep(0.35, 0.70, steepness) * (1.0 - smoothstep(0.60, 2.40, max(depth, 0.0)));
    // The former Iribarren/plunging term was always zero whenever breaking
    // was nonzero. Keep the effective model explicit without changing output.
    return clamp(breaking * 0.65, 0.0, 1.0);
}

float LimitedWaveSteepness(float baseSteepness, float depth, float ampScale) {
    return baseSteepness * (1.0 - 0.45 * WaveBreakingFactor(depth, ampScale));
}

// Low-frequency, incommensurate modulation breaks the exact repeat of a
// finite Gerstner bank without the swimming caused by high-frequency noise.
// The warp is at most ~0.26 m and all temporal rates are below 0.08 rad/s.
vec2 WaterDomainWarp(vec2 xz, float t) {
    float a = dot(xz, vec2(0.083, 0.061));
    float b = dot(xz, vec2(-0.047, 0.097));
    vec2 warp = vec2(
        sin(a + t * 0.037) + 0.45 * sin(b - t * 0.059),
        cos(b + t * 0.043) + 0.45 * cos(a - t * 0.071));
    return warp * 0.18;
}

float WaterAmplitudeModulation(WaterWave wave, vec2 xz, float t) {
    return 1.0
        + 0.10 * sin(t * 0.031 + wave.phase * 1.7 + dot(xz, vec2(0.019, -0.013)))
        + 0.05 * sin(t * 0.053 + wave.phase * 2.3);
}

float WaterSteepness(WaterWave wave, vec2 xz, float t, float ampScale, float depth, float lodFade) {
    // ampScale still contains WaveShoalingScale, so the exact shoreline fade
    // remains zero even when the bounded modulation is at its maximum.
    float modulation = WaterAmplitudeModulation(wave, xz, t);
    return LimitedWaveSteepness(wave.steepness * ampScale * lodFade * modulation, depth, ampScale);
}

float WaterWavePhaseFromWarpedXZ(WaterWave wave, vec2 warpedXZ, float t, float depth, vec2 windDirXZ) {
    float k = 2.0 * WATER_PI / wave.wavelength;
    // Keep angular frequency independent of local depth so sloped beds cannot
    // accumulate a secular phase gradient k * t * c'(h) * grad(h) over time.
    float omega = sqrt(9.81 * k);
    float phaseModulation = 0.18 * sin(t * 0.041 + wave.phase * 1.3)
                          + 0.09 * sin(t * 0.067 + wave.phase * 2.1);
    vec2 dir = RotateWaterWaveDir(wave.direction, windDirXZ);
    return k * dot(dir, warpedXZ) - omega * t + wave.phase + phaseModulation;
}

float WaterWavePhase(WaterWave wave, vec2 xz, float t, float depth, vec2 windDirXZ) {
    vec2 warpedXZ = xz + WaterDomainWarp(xz, t);
    return WaterWavePhaseFromWarpedXZ(wave, warpedXZ, t, depth, windDirXZ);
}

void EvaluateWaterWaves(
    vec2 xz,
    float t,
    float ampScale,
    float depth,
    float viewDist,
    int lod,
    vec2 windDirXZ,
    out vec3 disp,
    out vec3 tangent,
    out vec3 bitangent)
{
    disp = vec3(0.0);
    tangent = vec3(1.0, 0.0, 0.0);
    bitangent = vec3(0.0, 0.0, 1.0);
    vec2 warpedXZ = xz + WaterDomainWarp(xz, t);

    for (int i = 0; i < WATER_WAVE_COUNT; ++i) {
        bool macro = IsMacroWaterWave(i);
        if ((lod == WATER_LOD_MACRO && !macro) || (lod == WATER_LOD_MICRO && macro))
            continue;

        WaterWave wave = GetWaterWave(i);
        float lodFade = WaterMicroWaveFade(i, viewDist);
        float steepness = WaterSteepness(wave, xz, t, ampScale, depth, lodFade);
        float k = 2.0 * WATER_PI / wave.wavelength;
        float f = WaterWavePhaseFromWarpedXZ(wave, warpedXZ, t, depth, windDirXZ);
        float a = steepness / k;
        float sinF = sin(f);
        float cosF = cos(f);
        vec2 dir = RotateWaterWaveDir(wave.direction, windDirXZ);

        disp.x += dir.x * (a * cosF);
        disp.y += a * sinF;
        disp.z += dir.y * (a * cosF);

        tangent += vec3(
            -dir.x * dir.x * (steepness * sinF),
            dir.x * (steepness * cosF),
            -dir.x * dir.y * (steepness * sinF));
        bitangent += vec3(
            -dir.x * dir.y * (steepness * sinF),
            dir.y * (steepness * cosF),
            -dir.y * dir.y * (steepness * sinF));
    }
}

vec3 WaterNormalFromDerivatives(vec3 tangent, vec3 bitangent) {
    vec3 n = normalize(cross(bitangent, tangent));
    return n.y < 0.0 ? -n : n;
}

vec3 GerstnerNormal(vec2 xz, float t, float ampScale, float depth, float viewDist, int lod, vec2 windDirXZ) {
    vec3 disp;
    vec3 tangent;
    vec3 bitangent;
    EvaluateWaterWaves(xz, t, ampScale, depth, viewDist, lod, windDirXZ, disp, tangent, bitangent);
    return WaterNormalFromDerivatives(tangent, bitangent);
}

float GerstnerHeight(vec2 xz, float t, float ampScale, float depth, float viewDist, int lod, vec2 windDirXZ) {
    float h = 0.0;
    vec2 warpedXZ = xz + WaterDomainWarp(xz, t);
    for (int i = 0; i < WATER_WAVE_COUNT; ++i) {
        bool macro = IsMacroWaterWave(i);
        if ((lod == WATER_LOD_MACRO && !macro) || (lod == WATER_LOD_MICRO && macro))
            continue;
        WaterWave wave = GetWaterWave(i);
        float lodFade = WaterMicroWaveFade(i, viewDist);
        float steepness = WaterSteepness(wave, xz, t, ampScale, depth, lodFade);
        float k = 2.0 * WATER_PI / wave.wavelength;
        float f = WaterWavePhaseFromWarpedXZ(wave, warpedXZ, t, depth, windDirXZ);
        h += (steepness / k) * sin(f);
    }
    return h;
}

vec2 GerstnerOrbital(
    vec2 xz,
    float t,
    float ampScale,
    float depth,
    float viewDist,
    vec2 windDirXZ,
    out float macroPhase,
    out float microPhase)
{
    vec2 disp = vec2(0.0);
    macroPhase = 0.0;
    microPhase = 0.0;
    vec2 warpedXZ = xz + WaterDomainWarp(xz, t);
    for (int i = 0; i < WATER_WAVE_COUNT; ++i) {
        WaterWave wave = GetWaterWave(i);
        float lodFade = WaterMicroWaveFade(i, viewDist);
        float steepness = WaterSteepness(wave, xz, t, ampScale, depth, lodFade);
        float k = 2.0 * WATER_PI / wave.wavelength;
        float f = WaterWavePhaseFromWarpedXZ(wave, warpedXZ, t, depth, windDirXZ);
        vec2 dir = RotateWaterWaveDir(wave.direction, windDirXZ);
        disp += dir * ((steepness / k) * cos(f));
        if (IsMacroWaterWave(i))
            macroPhase += f;
        else
            microPhase += f;
    }
    return disp;
}

#endif
