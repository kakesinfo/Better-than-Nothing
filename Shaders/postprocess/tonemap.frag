#version 450
#extension GL_GOOGLE_include_directive : require

const float PI = 3.14159265359;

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

#include "Shaders/water/water_body_common.glsl"

layout(set = 1, binding = 0) uniform sampler2D resolvedHdrTex;
layout(set = 1, binding = 1) uniform sampler2D bloomTex;
layout(set = 1, binding = 2) uniform sampler2D sceneDepthTex;

layout(location = 0) in vec2 inUV;
layout(location = 0) out vec4 outColor;

// --- AgX (Troy Sobotka / Benjamin Wrensch minimal analytic approximation with punchy look) ---
vec3 AgXDefaultContrastApprox(vec3 x) {
    vec3 x2 = x * x;
    vec3 x4 = x2 * x2;
    return + 15.5     * x4 * x2
           - 40.14    * x4 * x
           + 31.96    * x4
           - 6.868    * x2 * x
           + 0.4298   * x2
           + 0.1191   * x
           - 0.00232;
}

vec3 ToneMapAgX(vec3 val) {
    const mat3 agxMat = mat3(
        0.842479062253094, 0.0423282422610123, 0.0423756549057051,
        0.0784335999999992, 0.878468636469772, 0.0784336,
        0.0792237451477643, 0.0791661274605434, 0.879142973793104
    );
    const mat3 agxMatInv = mat3(
        1.19687900512017, -0.0528968517574562, -0.0529716355144438,
        -0.0980208811401368, 1.15190312990417, -0.0980434501171241,
        -0.0990297440797205, -0.0989611768448433, 1.15107367264116
    );

    const float minEv = -12.47393;
    const float maxEv = 4.026069;

    val = agxMat * max(val, vec3(0.0));
    val = clamp(log2(max(val, vec3(1e-6))), minEv, maxEv);
    val = (val - minEv) / (maxEv - minEv);
    val = AgXDefaultContrastApprox(val);

    // Subtle punchy look
    vec3 lumaWeights = vec3(0.2126, 0.7152, 0.0722);
    float luma = dot(val, lumaWeights);
    val = pow(max(val, vec3(0.0)), vec3(1.15));
    val = vec3(luma) + 1.1 * (val - vec3(luma));

    val = agxMatInv * val;
    return clamp(val, 0.0, 1.0);
}

// --- ACES Filmic (Stephen Hill RRT + ODT fit) ---
vec3 ToneMapACES(vec3 color) {
    const mat3 acesInput = mat3(
        0.59719, 0.07600, 0.02840,
        0.35458, 0.90834, 0.13383,
        0.04823, 0.01566, 0.83777
    );
    const mat3 acesOutput = mat3(
         1.60475, -0.10208, -0.00327,
        -0.53108,  1.10813, -0.07276,
        -0.07367, -0.00605,  1.07602
    );

    vec3 v = acesInput * max(color, vec3(0.0));
    vec3 a = v * (v + 0.0245786) - 0.000090537;
    vec3 b = v * (0.983729 * v + 0.4329510) + 0.238081;
    return clamp(acesOutput * (a / b), 0.0, 1.0);
}

// --- Reinhard ---
vec3 ToneMapReinhard(vec3 color) {
    vec3 c = max(color, vec3(0.0));
    return c / (c + vec3(1.0));
}

vec3 LinearToSRGB(vec3 c) {
    c = clamp(c, 0.0, 1.0);
    vec3 low = c * 12.92;
    vec3 high = 1.055 * pow(c, vec3(1.0 / 2.4)) - 0.055;
    return mix(low, high, step(vec3(0.0031308), c));
}

// 9-tap blur used for the underwater forward-scattering blur.
vec3 UnderwaterBlur(vec2 uv, float radiusPx) {
    vec2 texel = radiusPx / vec2(globalUniforms.screenWidth, globalUniforms.screenHeight);
    vec3 c = textureLod(resolvedHdrTex, uv, 0.0).rgb * 0.20;
    c += textureLod(resolvedHdrTex, uv + vec2( texel.x, 0.0), 0.0).rgb * 0.12;
    c += textureLod(resolvedHdrTex, uv + vec2(-texel.x, 0.0), 0.0).rgb * 0.12;
    c += textureLod(resolvedHdrTex, uv + vec2(0.0,  texel.y), 0.0).rgb * 0.12;
    c += textureLod(resolvedHdrTex, uv + vec2(0.0, -texel.y), 0.0).rgb * 0.12;
    c += textureLod(resolvedHdrTex, uv + vec2( texel.x,  texel.y), 0.0).rgb * 0.08;
    c += textureLod(resolvedHdrTex, uv + vec2(-texel.x,  texel.y), 0.0).rgb * 0.08;
    c += textureLod(resolvedHdrTex, uv + vec2( texel.x, -texel.y), 0.0).rgb * 0.08;
    c += textureLod(resolvedHdrTex, uv + vec2(-texel.x, -texel.y), 0.0).rgb * 0.08;
    return c;
}

// Match the scatter tint used by the deferred fog and water shaders. See
// water.frag for the measured Jerlov preset provenance and slider stops.
vec3 WaterPresetValue(vec3 v0, vec3 v1, vec3 v2, vec3 v3, vec3 v4, vec3 v5, vec3 v6) {
    float preset = clamp(globalUniforms.waterMurkiness, 0.0, 1.0) * 6.0;
    if (preset < 1.0) return mix(v0, v1, preset);
    if (preset < 2.0) return mix(v1, v2, preset - 1.0);
    if (preset < 3.0) return mix(v2, v3, preset - 2.0);
    if (preset < 4.0) return mix(v3, v4, preset - 3.0);
    if (preset < 5.0) return mix(v4, v5, preset - 4.0);
    return mix(v5, v6, clamp(preset - 5.0, 0.0, 1.0));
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

// Normalized Henyey-Greenstein phase function: integrating over the sphere
// yields 1. Positive g is forward scattering, as measured for water particles.
float HenyeyGreensteinPhase(float cosTheta, float g) {
    g = clamp(g, -0.95, 0.95);
    float g2 = g * g;
    float denom = max(1.0 + g2 - 2.0 * g * clamp(cosTheta, -1.0, 1.0), 1e-4);
    return (1.0 - g2) / (4.0 * PI * pow(denom, 1.5));
}

float UnderwaterVeilPhase(float cosTheta, float g) {
    float normalizedHG = 4.0 * PI * HenyeyGreensteinPhase(cosTheta, g);
    // A full-screen veil cannot integrate the strongly peaked single-scattering
    // lobe directly. Keep 1% direct HG and approximate the remaining multiple
    // scattering as isotropic; this preserves the veil away from the sun while
    // adding a stable forward-scatter glow toward it.
    return mix(1.0, normalizedHG, 0.01);
}

void main() {
    vec3 hdr = texture(resolvedHdrTex, inUV).rgb;

    if (globalUniforms.debugView != 0u) {
        // Bypass exposure & tonemapping for raw G-Buffer/RT/AO/Irradiance/Fog debug inspection
        bool needsGamma = (globalUniforms.debugView == 1u || globalUniforms.debugView == 8u || globalUniforms.debugView == 11u);
        vec3 outRgb = needsGamma ? LinearToSRGB(hdr) : clamp(hdr, 0.0, 1.0);
        outColor = vec4(outRgb, 1.0);
        return;
    }

    // HDR buffer is already physically pre-exposed by cameraExposure (1 / (1.2 * 2^EV100)).

    // Underwater image formation (Jaffe-McGlamery model, MDPI J. Imaging
    // 2026 review): forward scattering blurs scene detail with distance (I_F),
    // and a phase-weighted scattering veil lifts blacks/reduces contrast (I_B).
    // Absorption and ambient fog are applied per fragment by the deferred and
    // water shaders; this is the only HG-weighted veil, so the lobe is not
    // counted twice.
    float cameraCoverage = clamp(waterClip.camera.x, 0.0, 1.0);
    if (cameraCoverage > 0.001 && globalUniforms.waterUnderwaterFogDensity > 0.001) {
        float depth = texture(sceneDepthTex, inUV).r;
        vec3 worldPos = globalUniforms.cameraPosition;
        vec3 viewDir;
        float viewDist = 60.0;
        if (depth < 0.99999) {
            vec4 wp = globalUniforms.invViewProj * vec4(inUV * 2.0 - 1.0, depth, 1.0);
            float safeW = abs(wp.w) > 1e-6 ? wp.w : 1e-6;
            worldPos = wp.xyz / safeW;
            vec3 toWorld = worldPos - globalUniforms.cameraPosition;
            viewDist = length(toWorld);
            viewDir = toWorld / max(viewDist, 1e-6);
        } else {
            vec4 farPos = globalUniforms.invViewProj * vec4(inUV * 2.0 - 1.0, 1.0, 1.0);
            float safeW = abs(farPos.w) > 1e-6 ? farPos.w : 1e-6;
            vec3 toFar = farPos.xyz / safeW - globalUniforms.cameraPosition;
            viewDir = toFar / max(length(toFar), 1e-6);
        }
        // Full-screen scattering is gated by the camera, not by the fragment's
        // water coverage: above-water objects seen through Snell's window must
        // still be blurred/veiled. Per-fragment absorption stays in the
        // deferred and water shaders, and dry cameras have zero coverage.
        float coverage = cameraCoverage;
        if (coverage > 0.001) {
            float turbidity = globalUniforms.waterUnderwaterFogDensity;
            // Forward-scatter blur: radius grows with distance, turbidity and
            // continuous camera/fragment coverage during partial submersion.
            float blurPx = clamp(viewDist * turbidity * 0.6 * coverage, 0.0, 5.0);
            if (blurPx > 0.05)
                hdr = UnderwaterBlur(inUV, blurPx);

            // Petzold's measured water phase functions fit g in roughly 0.82-0.94.
            float densityTurbidity = smoothstep(0.02, 0.35, turbidity);
            float opticalTurbidity = clamp(max(clamp(globalUniforms.waterMurkiness, 0.0, 1.0), densityTurbidity), 0.0, 1.0);
            float g = mix(0.94, 0.82, opticalTurbidity);
            vec3 sunDir = normalize(-globalUniforms.lightDirection);
            float phaseWeight = UnderwaterVeilPhase(dot(sunDir, viewDir), g);

            float veil = clamp(turbidity * 0.8 * phaseWeight * coverage, 0.0, 0.55);
            float luma = dot(hdr, vec3(0.2126, 0.7152, 0.0722));
            vec3 scatterTint = WaterScatterAlbedo();
            scatterTint /= max(max(scatterTint.r, scatterTint.g), max(scatterTint.b, 1e-4));
            vec3 veilColor = vec3(luma) * mix(vec3(1.0), scatterTint, 0.65) + scatterTint * 0.008;
            hdr = mix(hdr, veilColor, veil);
        }
    }

    // Add bloom after the underwater blur, which resamples the source HDR
    // target and would otherwise overwrite the bloom contribution.
    if ((globalUniforms.flags & (1u << 9)) != 0u)
        hdr += textureLod(bloomTex, inUV, 0.0).rgb * globalUniforms.bloomIntensity;

    vec3 mapped;
    if (globalUniforms.toneMapMode == 0u)
        mapped = ToneMapAgX(hdr);
    else if (globalUniforms.toneMapMode == 1u)
        mapped = ToneMapACES(hdr);
    else
        mapped = ToneMapReinhard(hdr);

    outColor = vec4(LinearToSRGB(mapped), 1.0);
}
