#ifndef WATER_FLOW_COMMON_GLSL
#define WATER_FLOW_COMMON_GLSL

// Valve-style bounded flow advection. Two half-phase-offset layers prevent
// indefinite stretching; a low-frequency phase offset reduces synchronized
// pulsing. The parent shader provides Hash21/ValueNoise before including this
// file, keeping one implementation for surface shading and foam history.

struct WaterFlowSample {
    vec2 uv0;
    vec2 uv1;
    float blend;
    float speed;
    float normalStrength;
};

WaterFlowSample GetWaterFlowSample(vec2 baseUV, vec2 velocity, float t, float phaseDuration, vec2 fallbackDir) {
    WaterFlowSample result;
    float speed = length(velocity);
    vec2 dir = speed > 0.00001 ? velocity / speed : fallbackDir;
    float duration = max(phaseDuration, 0.25);
    float phaseNoise = ValueNoise(baseUV * 0.17 + vec2(13.7, 7.1));
    float phase0 = fract(t / duration + phaseNoise);
    float phase1 = fract(phase0 + 0.5);

    result.uv0 = baseUV - dir * speed * phase0 * duration;
    result.uv1 = baseUV - dir * speed * phase1 * duration;
    result.blend = abs(phase0 * 2.0 - 1.0);
    result.speed = speed;
    result.normalStrength = 0.85 + 0.35 * smoothstep(0.10, 1.50, speed);
    return result;
}

vec3 BlendWaterFlowNormals(vec3 n0, vec3 n1, float blend) {
    // Blend slopes, not Y components: multiplying normal Y collapsed the
    // surface toward horizontal in an earlier implementation.
    return normalize(vec3(mix(n0.x, n1.x, blend), 1.0, mix(n0.z, n1.z, blend)));
}

float SampleWaterFlowNoise(vec2 baseUV, vec2 velocity, float t, float phaseDuration, vec2 fallbackDir) {
    WaterFlowSample flow = GetWaterFlowSample(baseUV, velocity, t, phaseDuration, fallbackDir);
    float n0 = ValueNoise(flow.uv0);
    float n1 = ValueNoise(flow.uv1);
    return mix(n0, n1, flow.blend);
}

float SampleWaterProceduralFoam(vec2 worldXZ, vec2 flowDir, float t, float windSpeed, vec2 windDirXZ) {
    float wind = max(windSpeed, 0.0);
    vec2 crossDir = vec2(-windDirXZ.y, windDirXZ.x);
    vec2 velocity0 = flowDir * 1.2 + (windDirXZ * 0.70 - crossDir * 0.44) * wind;
    vec2 velocity1 = flowDir * 1.8 + (windDirXZ * -1.00 + crossDir * 0.80) * wind;
    vec2 velocity2 = flowDir * 0.35 + (windDirXZ * 1.60 + crossDir * 1.20) * wind;

    float foam = SampleWaterFlowNoise(worldXZ * 2.3, velocity0, t, 3.7, windDirXZ) * 0.55
               + SampleWaterFlowNoise(worldXZ * 5.1 + vec2(7.3, 2.9), velocity1, t, 2.9, windDirXZ) * 0.30
               + SampleWaterFlowNoise(worldXZ * 11.0 + vec2(3.1, 8.7), velocity2, t, 4.3, windDirXZ) * 0.15;
    return foam;
}

float SampleWaterPhotographicFoam(
    sampler2D photographicTex,
    vec2 worldXZ,
    vec2 flowDir,
    float t,
    float viewDist,
    float windSpeed,
    vec2 windDirXZ)
{
    float detailFade = 1.0 - smoothstep(12.0, 45.0, viewDist);
    if (detailFade <= 0.001)
        return 1.0;

    float wind = max(windSpeed, 0.0);
    vec2 crossDir = vec2(-windDirXZ.y, windDirXZ.x);
    WaterFlowSample flow0 = GetWaterFlowSample(
        worldXZ * 0.55,
        flowDir * 0.15 + (windDirXZ * 0.030 - crossDir * 0.022) * wind,
        t,
        3.9,
        windDirXZ);
    WaterFlowSample flow1 = GetWaterFlowSample(
        worldXZ * 1.37 + vec2(0.37, 0.61),
        flowDir * -0.09 + (windDirXZ * 0.022 + crossDir * 0.026) * wind,
        t,
        4.7,
        windDirXZ);

    float a0 = textureLod(photographicTex, flow0.uv0, 0.0).r;
    float a1 = textureLod(photographicTex, flow0.uv1, 0.0).r;
    float b0 = textureLod(photographicTex, flow1.uv0, 0.0).r;
    float b1 = textureLod(photographicTex, flow1.uv1, 0.0).r;
    float photo0 = mix(a0, a1, flow0.blend);
    float photo1 = mix(b0, b1, flow1.blend);
    float photo = mix(photo0, photo1, 0.35);

    // Center the multiplier around 1 so detail does not simply erase coverage.
    return mix(1.0, 0.55 + 0.90 * photo, 0.65 * detailFade);
}

float SampleWaterFoamDetail(
    sampler2D photographicTex,
    vec2 worldXZ,
    vec2 flowDir,
    float t,
    float viewDist,
    float windSpeed,
    vec2 windDirXZ)
{
    float procedural = SampleWaterProceduralFoam(worldXZ, flowDir, t, windSpeed, windDirXZ);
    return procedural * SampleWaterPhotographicFoam(photographicTex, worldXZ, flowDir, t, viewDist, windSpeed, windDirXZ);
}

#endif
