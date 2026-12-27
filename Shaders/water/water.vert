#version 450

// Animated Gerstner-Wave Water Surface Vertex Shader
// Features:
// - 2 large Gerstner waves for vertex displacement (short waves moved to per-pixel normals)
// - Shoreline attenuation from vertex-color depth hint
// - Flow map direction from vertex color.yz (baked from terrain slope)
// - Wave crest factor output
//
// FFT ocean spectra are intentionally out of scope at the current lake scale:
// 256 m terrain, four 16-28 m basins, fixed 2.6-11.5 m wave trains, and no
// ocean-scale grid/LOD or spectrum resources. Revisit only if those are added.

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

layout(push_constant) uniform PushConstants {
    mat4 model;
    mat4 prevModel;
} push;

layout(location = 0) in vec3 inPosition;
layout(location = 1) in vec3 inColor; // x = local static water depth, yz = flow direction * speed
layout(location = 2) in vec2 inTexCoord;
layout(location = 3) in vec3 inNormal;

layout(location = 0) out vec3 outWorldPos;
layout(location = 1) out vec3 outWaveNormal;
layout(location = 2) out vec2 outWorldXZ;
layout(location = 3) out float outWaveCrest;
layout(location = 4) out float outDepthHint;
layout(location = 5) out vec2 outFlowDir;
layout(location = 6) out vec3 outPrevWorldPos;

const float PI = 3.14159265359;

// Finite-depth dispersion and shoaling shared by all water evaluators.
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

// Evaluates a single Gerstner wave and accumulates displacement + tangent/bitangent derivatives
void AddGerstnerWave(vec4 wave, vec2 xz, float t, float ampScale, float depth, inout vec3 disp, inout vec3 tangent, inout vec3 bitangent) {
    vec2 dir = normalize(wave.xy);
    float steepness = LimitedWaveSteepness(wave.z * ampScale, depth, ampScale);
    float wavelength = wave.w;
    float k = 2.0 * PI / wavelength;
    float c = WavePhaseSpeed(k, depth);
    float f = k * (dot(dir, xz) - c * t);
    float a = steepness / k;

    float cosF = cos(f);
    float sinF = sin(f);

    disp.x += dir.x * (a * cosF);
    disp.y += a * sinF;
    disp.z += dir.y * (a * cosF);

    tangent += vec3(
        -dir.x * dir.x * (steepness * sinF),
        dir.x * (steepness * cosF),
        -dir.x * dir.y * (steepness * sinF)
    );
    bitangent += vec3(
        -dir.x * dir.y * (steepness * sinF),
        dir.y * (steepness * cosF),
        -dir.y * dir.y * (steepness * sinF)
    );
}

// Computes only the normal perturbation of a Gerstner wave (for per-pixel short waves)
vec3 GetGerstnerWaveNormal(vec4 wave, vec2 xz, float t, float ampScale, float depth) {
    vec2 dir = normalize(wave.xy);
    float steepness = LimitedWaveSteepness(wave.z * ampScale, depth, ampScale);
    float wavelength = wave.w;
    float k = 2.0 * PI / wavelength;
    float c = WavePhaseSpeed(k, depth);
    float f = k * (dot(dir, xz) - c * t);

    float cosF = cos(f);
    float sinF = sin(f);

    vec3 tangent = vec3(
        -dir.x * dir.x * (steepness * sinF),
        dir.x * (steepness * cosF),
        -dir.x * dir.y * (steepness * sinF)
    );
    vec3 bitangent = vec3(
        -dir.x * dir.y * (steepness * sinF),
        dir.y * (steepness * cosF),
        -dir.y * dir.y * (steepness * sinF)
    );
    return vec3(tangent.x + bitangent.x, tangent.y + bitangent.y, tangent.z + bitangent.z);
}

void main() {
    vec4 baseWorld = push.model * vec4(inPosition, 1.0);
    float depthHint = max(inColor.x, 0.0);

    // Flow direction baked from terrain slope (color.yz = flowDir * flowSpeed)
    vec2 flowDir = inColor.yz * globalUniforms.waterFlowStrength;

    // Shoal in shallow water, then fade at the exact shoreline so displaced
    // vertices never clip through dry ground.
    float shoreAtten = WaveShoalingScale(depthHint, globalUniforms.waterWaveScale);
    float t = globalUniforms.time;

    vec3 disp = vec3(0.0);
    vec3 tangent = vec3(1.0, 0.0, 0.0);
    vec3 bitangent = vec3(0.0, 0.0, 1.0);

    // 2 large swells for vertex displacement (short waves are per-pixel in the fragment shader)
    // (dir.x, dir.y, steepness, wavelength in meters)
    AddGerstnerWave(vec4( 0.85,  0.52, 0.085, 11.5), baseWorld.xz, t, shoreAtten, depthHint, disp, tangent, bitangent);
    AddGerstnerWave(vec4(-0.40,  0.91, 0.065,  7.2), baseWorld.xz, t, shoreAtten, depthHint, disp, tangent, bitangent);

    // Previous-frame surface position for foam-history reprojection. It uses
    // the previous model matrix and wave time, not just the current position.
    vec4 prevBaseWorld = push.prevModel * vec4(inPosition, 1.0);
    vec3 prevDisp = vec3(0.0);
    vec3 prevTangent = vec3(1.0, 0.0, 0.0);
    vec3 prevBitangent = vec3(0.0, 0.0, 1.0);
    float prevT = t - globalUniforms.deltaTime;
    AddGerstnerWave(vec4( 0.85,  0.52, 0.085, 11.5), prevBaseWorld.xz, prevT, shoreAtten, depthHint, prevDisp, prevTangent, prevBitangent);
    AddGerstnerWave(vec4(-0.40,  0.91, 0.065,  7.2), prevBaseWorld.xz, prevT, shoreAtten, depthHint, prevDisp, prevTangent, prevBitangent);
    vec3 prevWorldPos = prevBaseWorld.xyz + prevDisp;

    vec3 worldPos = baseWorld.xyz + disp;
    vec3 waveNormal = normalize(cross(bitangent, tangent));
    if (waveNormal.y < 0.0)
        waveNormal = -waveNormal;

    gl_Position = globalUniforms.viewProj * vec4(worldPos, 1.0);

    outWorldPos = worldPos;
    outWaveNormal = waveNormal;
    outWorldXZ = worldPos.xz;
    outWaveCrest = clamp(disp.y * 4.5, 0.0, 1.0);
    outDepthHint = depthHint;
    outFlowDir = flowDir;
    outPrevWorldPos = prevWorldPos;
}
