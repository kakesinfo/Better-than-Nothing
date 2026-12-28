#version 450

// Persistent foam state pass (issue #45). Obstacle/rapids foam and wind-aligned
// streaks are combined with the previous frame's reprojected state. Shoreline
// foam stays stateless in the main shader so animation cannot smear it into a
// solid ring. WaterPass copies this target to history after shading.
// Crest/wave foam remains intentionally removed.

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
layout(set = 1, binding = 10) uniform sampler2D foamHistoryTex;
layout(set = 1, binding = 12) uniform sampler2D photographicFoamTex;

layout(location = 0) in vec3 inWorldPos;
layout(location = 1) in vec3 inWaveNormal;
layout(location = 2) in vec2 inWorldXZ;
layout(location = 3) in float inWaveCrest;
layout(location = 4) in float inDepthHint;
layout(location = 5) in vec2 inFlowDir;
layout(location = 6) in vec3 inPrevWorldPos;

layout(location = 0) out float outFoam;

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

vec3 ReconstructWorldPos(vec2 uv, float depth) {
    vec4 clipPos = vec4(uv * 2.0 - 1.0, depth, 1.0);
    vec4 worldPos = globalUniforms.invViewProj * clipPos;
    return worldPos.xyz / worldPos.w;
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
    return mix(1.0, 0.55 + 0.90 * photo, 0.65 * detailFade);
}

void main() {
    if (globalUniforms.debugView != 0u && globalUniforms.debugView != 11u)
        discard;
    if (globalUniforms.cameraPosition.y < globalUniforms.waterLevel)
        discard;

    vec2 screenUV = gl_FragCoord.xy / vec2(globalUniforms.screenWidth, globalUniforms.screenHeight);
    float sceneDepth = textureLod(depthTex, screenUV, 0.0).r;
    float waterDepth = inDepthHint;
    if (sceneDepth < 0.99999) {
        vec3 sceneWorldPos = ReconstructWorldPos(screenUV, sceneDepth);
        waterDepth = max(inWorldPos.y - sceneWorldPos.y, 0.0);
    }
    if (waterDepth <= 0.001)
        discard;

    float viewDist = length(globalUniforms.cameraPosition - inWorldPos);
    float t = globalUniforms.time;
    vec2 flowDir = inFlowDir;

    float foamTex = ValueNoise(inWorldXZ * 2.3 + vec2(t * 0.35, -t * 0.22) + flowDir * t * 1.2) * 0.55
                  + ValueNoise(inWorldXZ * 5.1 - vec2(t * 0.50,  t * 0.40) + flowDir * t * 1.8) * 0.30
                  + ValueNoise(inWorldXZ * 11.0 + vec2(t * 0.80,  t * 0.60)) * 0.15;
    foamTex *= SamplePhotographicFoam(inWorldXZ, flowDir, t, viewDist);

    // Baked world-space depth gates the persistent foam sources. Shoreline
    // foam is computed statelessly in water.frag and is intentionally not
    // accumulated here, preventing animated shore contours from smearing.
    float foamDepth = max(inDepthHint, 0.0);

    // Same conservative obstacle test as water.frag: incomplete/sky
    // neighborhoods are rejected, and perspective curvature is normalized
    // by the local world-space footprint before it can create foam.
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
            vec3 viewDir = (globalUniforms.cameraPosition - inWorldPos) / max(viewDist, 1e-5);
            float nDotV = abs(dot(normalize(inWaveNormal), viewDir));
            float angleFade = smoothstep(0.18, 0.45, nDotV);
            obstacleMask = smoothstep(0.80, 2.50, discontinuity) * 0.35 * angleFade
                         * (1.0 - smoothstep(10.0, 25.0, viewDist));
        }
    }

    // Static terrain slope is only a proxy for flow. Default lake flow stays
    // below the rapid threshold; higher Flow Strength opts into shallow rapids.
    float flowSpeed = length(flowDir);
    float rapidsDepthFade = 1.0 - smoothstep(0.30, 1.10, foamDepth);
    float rapidsMask = smoothstep(1.10, 1.90, flowSpeed) * rapidsDepthFade * 0.45;
    float windStreaks = WindStreakFoam(inWorldXZ, t, globalUniforms.waterWindSpeed);
    // Shoreline foam is deliberately not written to history. water.frag adds
    // it statelessly every frame; only these sources persist temporally.
    float persistentMask = clamp(obstacleMask + rapidsMask + windStreaks, 0.0, 1.0);
    float foamErode = smoothstep(0.20, 0.80, foamTex);
    float newFoam = clamp(persistentMask * 1.4 - (1.0 - foamErode) * 1.5, 0.0, 1.0);

    // Reproject the previous surface position, with a small flow-advection
    // offset. Reject off-screen history and large reprojection jumps: the
    // latter are camera cuts/disocclusions, not foam advection.
    float previousFoam = 0.0;
    if ((globalUniforms.flags & (1u << 10)) != 0u && globalUniforms.waterFoamPersistence > 0.001) {
        vec3 previousPos = inPrevWorldPos - vec3(inFlowDir.x, 0.0, inFlowDir.y) * globalUniforms.deltaTime * 0.35;
        vec4 previousClip = globalUniforms.prevUnjitteredViewProj * vec4(previousPos, 1.0);
        if (previousClip.w > 0.0) {
            vec2 previousUV = previousClip.xy / previousClip.w * 0.5 + 0.5;
            if (all(greaterThanEqual(previousUV, vec2(0.0))) && all(lessThanEqual(previousUV, vec2(1.0)))) {
                vec2 reprojectionDelta = abs(previousUV - screenUV);
                float reprojectionConfidence = 1.0 - smoothstep(0.03, 0.15, max(reprojectionDelta.x, reprojectionDelta.y));
                previousFoam = textureLod(foamHistoryTex, previousUV, 0.0).r * reprojectionConfidence;
            }
        }
    }

    float decay = exp(-max(globalUniforms.deltaTime, 0.0) / max(globalUniforms.waterFoamLifetime, 0.05));
    float persistentFoam = previousFoam * decay;
    // Scale new and accumulated foam together. Previously intensity only
    // affected new foam, so setting it to zero left old screen-space ghosts.
    outFoam = clamp(max(newFoam, persistentFoam) * globalUniforms.waterFoamIntensity, 0.0, 1.0);
}
