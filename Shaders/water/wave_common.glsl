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

// Generated once from the integer hash described below with seed 37. The values are
// constants so evaluators do not repeat four integer hashes per wave/pixel.
// Hash: x = uint(n) + 0x9e3779b9; two xorshift/multiply rounds with
// 0x45d9f3b; output = (x & 0x00ffffff) / 16777215.
const WaterWave WATER_WAVES[WATER_WAVE_COUNT] = WaterWave[WATER_WAVE_COUNT](
    WaterWave(vec2(0.284197415, 0.958765785), 0.050847020, 12.433668334, 4.251296181),
    WaterWave(vec2(0.691499504, 0.722376935), 0.049754073, 10.879099223, 0.859122170),
    WaterWave(vec2(0.886518614, -0.462692930), 0.026528689, 9.181515395, 0.718638209),
    WaterWave(vec2(0.746847773, 0.664995040), 0.026767104, 7.096084046, 0.764055428),
    WaterWave(vec2(0.724973219, 0.688777055), 0.020263888, 6.269530647, 1.325172975),
    WaterWave(vec2(0.454665065, 0.890662494), 0.024277472, 5.641027526, 3.222945509),
    WaterWave(vec2(0.797869108, 0.602830728), 0.015851586, 5.015014007, 1.627424134),
    WaterWave(vec2(0.977780756, -0.209630133), 0.018060378, 4.247945815, 2.496158027),
    WaterWave(vec2(0.342270266, 0.939601546), 0.013432475, 3.569504984, 4.975150149),
    WaterWave(vec2(0.412621875, 0.910902403), 0.009820504, 2.867656155, 3.965289266),
    WaterWave(vec2(0.985802326, 0.167910016), 0.007605215, 2.737049586, 4.555662555),
    WaterWave(vec2(0.032293662, 0.999478424), 0.006415219, 2.318461974, 0.685298468)
);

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
    float iribarren = 0.08 / sqrt(max(steepness, 0.01));
    float breaking = smoothstep(0.35, 0.70, steepness) * (1.0 - smoothstep(0.60, 2.40, max(depth, 0.0)));
    float plunging = smoothstep(0.50, 1.50, iribarren);
    return clamp(breaking * mix(0.65, 1.0, plunging), 0.0, 1.0);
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

float WaterWavePhase(WaterWave wave, vec2 xz, float t, float depth) {
    float k = 2.0 * WATER_PI / wave.wavelength;
    float c = WavePhaseSpeed(k, depth);
    vec2 warpedXZ = xz + WaterDomainWarp(xz, t);
    float phaseModulation = 0.18 * sin(t * 0.041 + wave.phase * 1.3)
                          + 0.09 * sin(t * 0.067 + wave.phase * 2.1);
    return k * (dot(wave.direction, warpedXZ) - c * t) + wave.phase + phaseModulation;
}

void EvaluateWaterWaves(
    vec2 xz,
    float t,
    float ampScale,
    float depth,
    float viewDist,
    int lod,
    out vec3 disp,
    out vec3 tangent,
    out vec3 bitangent)
{
    disp = vec3(0.0);
    tangent = vec3(1.0, 0.0, 0.0);
    bitangent = vec3(0.0, 0.0, 1.0);

    for (int i = 0; i < WATER_WAVE_COUNT; ++i) {
        bool macro = IsMacroWaterWave(i);
        if ((lod == WATER_LOD_MACRO && !macro) || (lod == WATER_LOD_MICRO && macro))
            continue;

        WaterWave wave = GetWaterWave(i);
        float lodFade = WaterMicroWaveFade(i, viewDist);
        float steepness = WaterSteepness(wave, xz, t, ampScale, depth, lodFade);
        float k = 2.0 * WATER_PI / wave.wavelength;
        float f = WaterWavePhase(wave, xz, t, depth);
        float a = steepness / k;
        float sinF = sin(f);
        float cosF = cos(f);
        vec2 dir = wave.direction;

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

vec3 GerstnerNormal(vec2 xz, float t, float ampScale, float depth, float viewDist, int lod) {
    vec3 disp;
    vec3 tangent;
    vec3 bitangent;
    EvaluateWaterWaves(xz, t, ampScale, depth, viewDist, lod, disp, tangent, bitangent);
    return WaterNormalFromDerivatives(tangent, bitangent);
}

float GerstnerHeight(vec2 xz, float t, float ampScale, float depth, float viewDist, int lod) {
    float h = 0.0;
    for (int i = 0; i < WATER_WAVE_COUNT; ++i) {
        bool macro = IsMacroWaterWave(i);
        if ((lod == WATER_LOD_MACRO && !macro) || (lod == WATER_LOD_MICRO && macro))
            continue;
        WaterWave wave = GetWaterWave(i);
        float lodFade = WaterMicroWaveFade(i, viewDist);
        float steepness = WaterSteepness(wave, xz, t, ampScale, depth, lodFade);
        float k = 2.0 * WATER_PI / wave.wavelength;
        float f = WaterWavePhase(wave, xz, t, depth);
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
    out float macroPhase,
    out float microPhase)
{
    vec2 disp = vec2(0.0);
    macroPhase = 0.0;
    microPhase = 0.0;
    for (int i = 0; i < WATER_WAVE_COUNT; ++i) {
        WaterWave wave = GetWaterWave(i);
        float lodFade = WaterMicroWaveFade(i, viewDist);
        float steepness = WaterSteepness(wave, xz, t, ampScale, depth, lodFade);
        float k = 2.0 * WATER_PI / wave.wavelength;
        float f = WaterWavePhase(wave, xz, t, depth);
        disp += wave.direction * ((steepness / k) * cos(f));
        if (IsMacroWaterWave(i))
            macroPhase += f;
        else
            microPhase += f;
    }
    return disp;
}

#endif
