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
// - Animated shoreline + crest foam with flow advection and obstacle detection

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
    float _pad0;
    float _pad1;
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

float Hash21(vec2 p) {
    p = fract(p * vec2(127.1, 311.7));
    p += dot(p, p + 34.5);
    return fract(p.x * p.y);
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

// ---------------------------------------------------------------------------
// Short Gerstner waves evaluated per-pixel (wave detail LOD)
// The 2 shortest wavelengths are computed here instead of in the vertex
// shader, eliminating near-camera aliasing from the fixed 1 quad/m mesh.
// ---------------------------------------------------------------------------

vec3 GetShortWaveNormal(vec2 xz, float t, float ampScale) {
    vec3 n = vec3(0.0, 1.0, 0.0);

    // Wave 3: wavelength 4.3m
    {
        vec2 dir = normalize(vec2(0.25, -0.96));
        float steepness = 0.048 * ampScale;
        float k = 2.0 * PI / 4.3;
        float c = sqrt(9.81 / k);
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
        float steepness = 0.032 * ampScale;
        float k = 2.0 * PI / 2.6;
        float c = sqrt(9.81 / k);
        float f = k * (dot(dir, xz) - c * t);
        float sinF = sin(f);
        float cosF = cos(f);
        n.x += -dir.x * steepness * cosF;
        n.z += -dir.y * steepness * cosF;
        n.y += steepness * sinF * 0.5;
    }
    return normalize(n);
}

// ---------------------------------------------------------------------------
// Screen-space reflections (water-scoped raymarch)
// ---------------------------------------------------------------------------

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

// ---------------------------------------------------------------------------
// BRDF functions
// ---------------------------------------------------------------------------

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

    vec2 screenUV = gl_FragCoord.xy / vec2(globalUniforms.screenWidth, globalUniforms.screenHeight);
    float sceneDepth = textureLod(depthTex, screenUV, 0.0).r;

    vec3 V_vec = globalUniforms.cameraPosition - inWorldPos;
    float viewDist = length(V_vec);
    vec3 V = V_vec / max(viewDist, 1e-5);

    // Underwater camera detection
    bool cameraUnderwater = globalUniforms.cameraPosition.y < globalUniforms.waterLevel;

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

    float shoreAtten = smoothstep(0.05, 1.35, inDepthHint) * max(globalUniforms.waterWaveScale, 0.0);

    // Short Gerstner waves per-pixel (replaces vertex-displaced short waves)
    float shortWaveFade = 1.0 - smoothstep(30.0, 120.0, viewDist);
    vec3 shortWaveN = GetShortWaveNormal(inWorldXZ, globalUniforms.time, shoreAtten * shortWaveFade);

    // Dual-scale scrolling detail normals with flow advection
    float detailFade = 1.0 - smoothstep(20.0, 80.0, viewDist);
    float detailStrength = 0.12 * detailFade * globalUniforms.waterDetailNormalStrength;

    vec2 flowDir = inFlowDir;
    float t = globalUniforms.time;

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

    // Flip normal when viewed from below
    if (cameraUnderwater)
        N = -N;

    float NdotV = max(dot(N, V), 0.001);

    // Physical water Fresnel (IOR = 1.333 => F0 = 0.02)
    float fresnel = WATER_F0 + (1.0 - WATER_F0) * pow(1.0 - NdotV, 5.0);

    // Total internal reflection when viewed from below past the critical angle
    float tirFactor = 0.0;
    if (cameraUnderwater) {
        float cosTheta = dot(-V, N);
        float sinThetaSq = 1.0 - cosTheta * cosTheta;
        float sinCriticalSq = 1.0 / (WATER_IOR * WATER_IOR);
        tirFactor = smoothstep(sinCriticalSq - 0.05, sinCriticalSq + 0.05, sinThetaSq);
        fresnel = mix(fresnel, 1.0, tirFactor);
    }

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

    if (!cameraUnderwater) {
        // Above water: screen-space refraction (clamped to underwater pixels)
        vec2 refractOffset = N.xz * (0.024 * min(waterDepth, 1.5)) / max(viewDist * 0.12, 1.0);
        vec2 refractUV = clamp(screenUV + refractOffset, vec2(0.002), vec2(0.998));
        float refractDepth = textureLod(depthTex, refractUV, 0.0).r;
        if (refractDepth < gl_FragCoord.z) {
            refractUV = screenUV;
        }
        vec3 refractedPreExposed = textureLod(sceneColorTex, refractUV, 0.0).rgb;
        float invExposure = 1.0 / max(globalUniforms.cameraExposure, 1e-8);
        refractedNits = refractedPreExposed * invExposure;

        // Beer-Lambert spectral water absorption
        vec3 absorptionCoeff = vec3(0.58, 0.22, 0.14);
        waterTransmittance = exp(-opticalDepth * absorptionCoeff);
    } else {
        // Underwater: Snell's window. Refract the view ray out through the
        // surface and sample the sky environment along the refracted
        // direction. Past the critical angle refract() returns 0 (total
        // internal reflection) — that case is handled by the reflection
        // term below, so the refracted contribution stays black here.
        vec3 I = -V; // camera -> surface
        vec3 refrDir = refract(I, N, WATER_IOR); // N points down (flipped), against I
        if (dot(refrDir, refrDir) > 0.001) {
            refractedNits = SamplePrefilteredEnv(refrDir, 0.08) * globalUniforms.irradianceIntensity;
        }

        // Underwater absorption over the path from surface to camera
        float underwaterDist = length(globalUniforms.cameraPosition - inWorldPos);
        vec3 absorptionCoeff = vec3(0.58, 0.22, 0.14);
        waterTransmittance = exp(-underwaterDist * absorptionCoeff * globalUniforms.waterUnderwaterFogDensity * 4.0);
    }

    // Volumetric scatter color inside the water body
    vec3 skyIrradianceLux = textureLod(irradianceLUT, DirectionToEquirectUV(vec3(0.0, 1.0, 0.0)), 0.0).rgb * globalUniforms.irradianceIntensity;
    vec3 deepScatterAlbedo = vec3(0.012, 0.068, 0.088);
    vec3 shallowScatterAlbedo = vec3(0.04, 0.18, 0.17);
    vec3 waterBodyAlbedo = mix(shallowScatterAlbedo, deepScatterAlbedo, smoothstep(0.0, 3.2, waterDepth));
    vec3 waterBodyNits = (waterBodyAlbedo / PI) * (skyIrradianceLux + sunIlluminanceLux * max(sunDir.y, 0.0) * 0.35);

    // Backlit subsurface scattering glow through wave crests
    float sssFactor = pow(clamp(dot(V, -sunDir + N * 0.45), 0.0, 1.0), 4.0) * (0.35 + 0.65 * inWaveCrest);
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
    float distanceRoughness = mix(0.045, 0.14, smoothstep(20.0, 140.0, viewDist));
    float varianceRoughness = normalVariance * 0.25 * globalUniforms.waterSpecularAAStrength;
    float waterRoughness = clamp(distanceRoughness + varianceRoughness, 0.035, 0.35);

    // Environment reflection. Underwater (total internal reflection) the
    // surface mirrors the murky depths below, not the sky environment's
    // lower hemisphere, so use the water body scatter color instead.
    vec3 envReflectionNits;
    if (cameraUnderwater) {
        envReflectionNits = waterBodyNits * 1.5;
    } else {
        R.y = max(R.y, 0.02); // Keep reflection above horizon
        envReflectionNits = SamplePrefilteredEnv(R, waterRoughness) * globalUniforms.irradianceIntensity;
    }

    // Screen-space reflections (above water only)
    if (!cameraUnderwater && globalUniforms.waterSSRStrength > 0.001) {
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
        float F_sun = WATER_F0 + (1.0 - WATER_F0) * pow(1.0 - max(dot(H, V), 0.0), 5.0);
        sunSpecNits = ((NDF * G * F_sun) / max(4.0 * NdotV * NdotL, 1e-5)) * sunIlluminanceLux * NdotL;
    }

    vec3 waterSurfaceNits = mix(underwaterNits, envReflectionNits, fresnel) + sunSpecNits;

    // ------------------------------------------------------------------
    // Foam: shoreline + crest + flow-advected + obstacle detection
    // ------------------------------------------------------------------

    // Flow-advected foam pattern (two-phase to prevent stretching)
    float foamNoise1 = ValueNoise(inWorldXZ * 1.4 + vec2(t * 0.4, -t * 0.25) + flowDir * t * 1.5);
    float foamNoise2 = ValueNoise(inWorldXZ * 3.8 - vec2(t * 0.6, t * 0.5) + flowDir * t * 2.2);
    float foamPattern = foamNoise1 * 0.6 + foamNoise2 * 0.4;

    // Shoreline foam (depth-threshold based)
    float shoreWave = sin(waterDepth * 14.0 - t * 2.8 + foamNoise1 * 4.0) * 0.5 + 0.5;
    float shoreFoam = (1.0 - smoothstep(0.04, 0.55, waterDepth)) * smoothstep(0.32, 0.72, foamPattern + shoreWave * 0.28);

    // Crest foam (wave-height based)
    float crestFoam = smoothstep(0.62, 0.95, inWaveCrest * (0.75 + 0.5 * foamPattern)) * 0.45;

    // Obstacle foam: detect depth discontinuities (rocks, pillars) via the
    // world-space Laplacian of reconstructed positions. Works in meters, so
    // the non-linear depth buffer distribution doesn't cause false positives.
    float obstacleFoam = 0.0;
    if (sceneDepth < 0.99999 && waterDepth > 0.05) {
        vec2 texelSize = 1.0 / vec2(globalUniforms.screenWidth, globalUniforms.screenHeight);
        float depthC = textureLod(depthTex, screenUV, 0.0).r;
        float depthL = textureLod(depthTex, screenUV - vec2(texelSize.x * 2.0, 0.0), 0.0).r;
        float depthR = textureLod(depthTex, screenUV + vec2(texelSize.x * 2.0, 0.0), 0.0).r;
        float depthD = textureLod(depthTex, screenUV - vec2(0.0, texelSize.y * 2.0), 0.0).r;
        float depthU = textureLod(depthTex, screenUV + vec2(0.0, texelSize.y * 2.0), 0.0).r;

        // Sky/far-plane neighbors would reconstruct to extreme positions:
        // fall back to the center depth so silhouettes don't trigger foam.
        depthL = depthL >= 0.99999 ? depthC : depthL;
        depthR = depthR >= 0.99999 ? depthC : depthR;
        depthD = depthD >= 0.99999 ? depthC : depthD;
        depthU = depthU >= 0.99999 ? depthC : depthU;

        vec3 posC = ReconstructWorldPos(screenUV, depthC);
        vec3 posL = ReconstructWorldPos(screenUV - vec2(texelSize.x * 2.0, 0.0), depthL);
        vec3 posR = ReconstructWorldPos(screenUV + vec2(texelSize.x * 2.0, 0.0), depthR);
        vec3 posD = ReconstructWorldPos(screenUV - vec2(0.0, texelSize.y * 2.0), depthD);
        vec3 posU = ReconstructWorldPos(screenUV + vec2(0.0, texelSize.y * 2.0), depthU);

        // World-space Laplacian magnitude: small on smooth terrain,
        // large at rocks/shoreline discontinuities.
        float laplacian = length(posL + posR + posD + posU - 4.0 * posC);
        float curvature = smoothstep(0.05, 0.5, laplacian);

        obstacleFoam = curvature * 1.2;
        obstacleFoam *= smoothstep(0.3, 0.7, foamPattern + 0.3);
    }

    // Flow-based foam: rapids form where flow speed is high
    float flowSpeed = length(flowDir);
    float rapidsFoam = smoothstep(0.4, 0.9, flowSpeed) * smoothstep(0.4, 0.7, foamPattern) * 0.6;

    float foam = clamp((shoreFoam + crestFoam + obstacleFoam + rapidsFoam) * globalUniforms.waterFoamIntensity, 0.0, 1.0);

    vec3 foamAlbedo = vec3(0.90, 0.94, 0.96);
    vec3 foamNits = (foamAlbedo / PI) * (skyIrradianceLux + sunIlluminanceLux * max(dot(N, sunDir), 0.0));

    vec3 finalNits = mix(waterSurfaceNits, foamNits, foam);

    // ------------------------------------------------------------------
    // Underwater fog (when camera is below the surface)
    // ------------------------------------------------------------------

    if (cameraUnderwater) {
        float fogDist = length(globalUniforms.cameraPosition - inWorldPos);
        vec3 fogCoeff = vec3(0.58, 0.22, 0.14) * globalUniforms.waterUnderwaterFogDensity;
        vec3 fogTransmittance = exp(-fogDist * fogCoeff);
        vec3 fogColor = waterBodyAlbedo * skyIrradianceLux * 0.15;
        finalNits = finalNits * fogTransmittance + fogColor * (1.0 - fogTransmittance);
    }

    vec3 preExposedHdr = clamp(finalNits * globalUniforms.cameraExposure, vec3(0.0), vec3(65000.0));
    outColor = vec4(preExposedHdr, edgeAlpha);
}
