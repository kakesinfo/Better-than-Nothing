#version 460
#extension GL_GOOGLE_include_directive : require
#extension GL_EXT_ray_query : require

// Forward Transparent PBR Pass with Irradiance Lighting (Split-Sum IBL) & Fixed Vulkan Jacobian Normal Mapping

struct LightData {
    vec3 position;
    float radius;
    vec3 color;
    float luminousPowerLm;
    vec3 direction;      // spot emission axis (world space)
    float cosInnerCone;
    float cosOuterCone;
    uint type;           // 0 = point, 1 = spot (matches ELightType / LightData.hpp)
};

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

    float cloudLayerBottomM;
    float cloudLayerTopM;
    float cloudCoverageMapScale;
    float cloudCoverageContrast;
    float cloudNoiseScale;
    float cloudAmbientIntensity;
    float cloudAmbientOcclusion;
    float cloudDetailStrength;

    float cloudPhaseG0;
    float cloudPhaseG1;
    float cloudPhaseBlend;
    float cloudMultiScatterA;
    float cloudMultiScatterB;
    float cloudMultiScatterC;
    float cloudShadowTapNearM;
    float cloudShadowTapFarM;

    uint hiZDebugMip;
    uint _gpuCullPad0;
    uint _gpuCullPad1;
    uint _gpuCullPad2;

    float cloudSilverIntensity;
    float cloudSilverSpread;
    float cloudWindSkew;
    float cloudAnvilBias;
    float cloudCirrusCoverage;
    float cloudCirrusScale;
    float cloudLightShaftIntensity;
    float cloudTemporalBlend;
    uint cloudMaxSteps;
    uint cloudQualityPreset;
    float cloudShadowMapWorldSizeM;
    float apFroxelMaxDistM;
    mat4 cloudShadowViewProj;
} globalUniforms;

#include "Shaders/sky/atmosphere_common.glsl"
#include "Shaders/sky/cloud_common.glsl"
#include "Shaders/water/water_body_common.glsl"
#include "Shaders/water/water_optics_common.glsl"

layout(location = 0) in vec3 fragPosition;
layout(location = 1) in vec3 fragColor;
layout(location = 2) in vec2 fragTexCoord;
layout(location = 3) in vec3 fragNormal;

layout(location = 0) out vec4 outColor;

layout(set = 1, binding = 0) uniform sampler2D texSampler;
layout(set = 1, binding = 1) uniform sampler2D normalSampler;
layout(set = 1, binding = 2) uniform sampler2D metallicRoughnessSampler;
layout(set = 1, binding = 3) uniform sampler2D aoSampler;
layout(set = 1, binding = 4) uniform MaterialUniformBuffer {
    vec4 baseColorFactor;
    float metallicFactor;
    float roughnessFactor;
    float alphaCutoff;
    float _pad;
    vec3 emissiveFactor;
    float _pad2;
} material;

layout(std430, set = 2, binding = 0) readonly buffer PointLightBuffer {
    LightData lights[];
} pointLights;

// Per-tile light lists built by the light cull compute pass (same protocol as the
// deferred lighting pass: high bit of a count word = tile overflowed its cap).
layout(std430, set = 2, binding = 1) readonly buffer TileLightCountBuffer {
    uint counts[];
} tileLightCounts;

layout(std430, set = 2, binding = 2) readonly buffer TileLightIndexBuffer {
    uint indices[];
} tileLightIndices;

layout(set = 2, binding = 3) uniform accelerationStructureEXT topLevelAS;

layout(set = 3, binding = 0) uniform sampler2D transmittanceLUT;
layout(set = 3, binding = 1) uniform sampler2D irradianceLUT;
layout(set = 3, binding = 2) uniform sampler2D prefilteredEnvLUT;
layout(set = 3, binding = 3) uniform sampler2D brdfLUT;
layout(set = 3, binding = 4) uniform sampler2D cloudShadowMap;

// Exact screen-space Jacobian TBN for Vulkan
vec3 PerturbNormal(vec3 N, vec3 pos, vec2 uv) {
    vec3 mapN = texture(normalSampler, uv).xyz * 2.0 - 1.0;
    if (abs(mapN.x) < 0.01 && abs(mapN.y) < 0.01)
        return N;

    vec3 dp1 = dFdx(pos);
    vec3 dp2 = dFdy(pos);
    vec2 duv1 = dFdx(uv);
    vec2 duv2 = dFdy(uv);

    float det = duv1.x * duv2.y - duv1.y * duv2.x;
    if (abs(det) < 1e-8)
        return N;

    float invDet = 1.0 / det;
    vec3 T = (dp1 * duv2.y - dp2 * duv1.y) * invDet;
    vec3 B = -((-dp1 * duv2.x + dp2 * duv1.x) * invDet);

    T = T - N * dot(N, T);
    float tLen = length(T);
    B = B - N * dot(N, B);
    float bLen = length(B);
    if (tLen < 1e-6 || bLen < 1e-6)
        return N;

    return normalize((T / tLen) * mapN.x + (B / bLen) * mapN.y + N * mapN.z);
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

vec3 FresnelSchlick(float cosTheta, vec3 F0) {
    return F0 + (1.0 - F0) * pow(clamp(1.0 - cosTheta, 0.0, 1.0), 5.0);
}

vec3 FresnelSchlickRoughness(float cosTheta, vec3 F0, float roughness) {
    return F0 + (max(vec3(1.0 - roughness), F0) - F0) * pow(clamp(1.0 - cosTheta, 0.0, 1.0), 5.0);
}

vec3 EvaluatePBR(vec3 N, vec3 V, vec3 L, vec3 illuminanceLux, vec3 albedo, float metallic, float roughness, vec3 F0, vec3 energyCompensation) {
    float NdotL = max(dot(N, L), 0.0);
    if (NdotL <= 0.0)
        return vec3(0.0);

    vec3 H = normalize(V + L);
    float NDF = DistributionGGX(N, H, roughness);
    float G = GeometrySmith(N, V, L, roughness);
    vec3 F = FresnelSchlick(max(dot(H, V), 0.0), F0);

    vec3 kD = (vec3(1.0) - F) * (1.0 - metallic);
    float NdotV = max(dot(N, V), 0.001);
    vec3 specular = ((NDF * G * F) / max(4.0 * NdotV * NdotL, 1e-5)) * energyCompensation;
    return (kD * albedo / PI + specular) * illuminanceLux * NdotL;
}

float ComputeSmoothDistanceAttenuation(float distSq, float radius) {
    float invDistSq = 1.0 / max(distSq, 0.0001);
    float invRadiusSq = 1.0 / max(radius * radius, 1e-4);
    float factor = distSq * invRadiusSq;
    float smoothFactor = clamp(1.0 - factor * factor, 0.0, 1.0);
    return invDistSq * smoothFactor * smoothFactor;
}

// Per-light ray-traced shadow visibility (opt-in, flag bit 11).
// Casts a single shadow ray from the shading point toward the light position
// against the scene TLAS. tMax is the distance to the light: any occluder
// between the surface and the light zeroes the contribution. Returns 1.0
// (fully visible) when the feature is disabled or the ray reaches the light.
float TraceLightVisibility(vec3 worldPos, vec3 N, vec3 lightPos, float dist) {
    if ((globalUniforms.flags & (1u << 11)) == 0u)
        return 1.0;

    vec3 L = (lightPos - worldPos) / dist;
    float NdotL = dot(N, L);
    if (NdotL <= 0.0)
        return 0.0;

    // Normal-offset bias against self-intersection (same heuristic as the
    // sun RT shadow pass, scaled by the light distance).
    float camDist = length(worldPos - globalUniforms.cameraPosition);
    float bias = max(0.005, camDist * 0.0008) * (1.0 + (1.0 - NdotL) * 2.0);
    vec3 rayOrigin = worldPos + N * bias;

    rayQueryEXT rayQuery;
    rayQueryInitializeEXT(
        rayQuery,
        topLevelAS,
        gl_RayFlagsTerminateOnFirstHitEXT | gl_RayFlagsOpaqueEXT,
        0xFFu,
        rayOrigin,
        0.001,
        L,
        dist
    );

    while (rayQueryProceedEXT(rayQuery)) {}

    return (rayQueryGetIntersectionTypeEXT(rayQuery, true) == gl_RayQueryCommittedIntersectionNoneEXT) ? 1.0 : 0.0;
}

vec3 EvaluatePointLightContribution(uint lightIndex, vec3 worldPos, vec3 N, vec3 V, vec3 albedo, float metallic, float roughness, vec3 F0, vec3 energyCompensation) {
    LightData light = pointLights.lights[lightIndex];
    vec3 toLight = light.position - worldPos;
    float distSq = dot(toLight, toLight);
    if (distSq >= light.radius * light.radius)
        return vec3(0.0);

    float dist = sqrt(max(distSq, 1e-8));
    vec3 L = toLight / dist;
    // Spot cone attenuation (same convention as the deferred pass).
    float coneAttenuation = 1.0;
    if (light.type == 1u)
    {
        const float cosAngle = dot(-L, light.direction);
        coneAttenuation = smoothstep(light.cosOuterCone, light.cosInnerCone, cosAngle);
        if (coneAttenuation <= 0.0)
            return vec3(0.0);
    }
    float luminousIntensityCd = light.luminousPowerLm / (4.0 * PI);
    float illuminanceLux = luminousIntensityCd * ComputeSmoothDistanceAttenuation(distSq, light.radius) * coneAttenuation;
    illuminanceLux *= TraceLightVisibility(worldPos, N, light.position, dist);
    return EvaluatePBR(N, V, L, light.color * illuminanceLux, albedo, metallic, roughness, F0, energyCompensation);
}

vec3 WaterDownwellingTransmittance(vec3 worldPos, float coverage, float localWaterLevel) {
    float depth = max(localWaterLevel - worldPos.y, 0.0);
    // One vertical downwelling path; dry fragments and local per-body levels
    // match the deferred path instead of using only the global water plane.
    vec3 transmittance = exp(-depth * WaterAbsorptionCoeff());
    return mix(vec3(1.0), transmittance, clamp(coverage, 0.0, 1.0));
}

void main() {
    vec4 textureColor = texture(texSampler, fragTexCoord);
    // BC7_SRGB: hardware already decodes sRGB→linear, no manual pow() needed
    vec3 albedo = textureColor.rgb * material.baseColorFactor.rgb * fragColor;
    float alpha = textureColor.a * material.baseColorFactor.a;

    vec4 mrSample = texture(metallicRoughnessSampler, fragTexCoord);
    float metallic = clamp(mrSample.b * material.metallicFactor, 0.0, 1.0);
    float roughness = clamp(mrSample.g * material.roughnessFactor, 0.04, 1.0);

    // glTF occlusionTexture: R channel = AO (linear data, white fallback = 1.0)
    float ao = texture(aoSampler, fragTexCoord).r;

    vec3 geomNorm = normalize(fragNormal);
    if (!gl_FrontFacing)
        geomNorm = -geomNorm;
    vec3 N = PerturbNormal(geomNorm, fragPosition, fragTexCoord);
    vec3 V = normalize(globalUniforms.cameraPosition - fragPosition);
    float NdotV = max(dot(N, V), 0.001);
    vec3 F0 = mix(vec3(0.04), albedo, metallic);

    vec2 envBRDF = textureLod(brdfLUT, vec2(NdotV, roughness), 0.0).rg;
    vec3 energyCompensation = 1.0 + F0 * (1.0 / max(envBRDF.x + envBRDF.y, 1e-4) - 1.0);

    float camAltKm = max(globalUniforms.atmosphereAltitudeKm + max(globalUniforms.cameraPosition.y * 0.001, 0.0), 0.005);
    float camR = min(GROUND_RADIUS_KM + camAltKm, ATMOSPHERE_RADIUS_KM - 0.05);

    float localWaterLevel;
    float fragmentWaterCoverage = WaterCoverageAt(fragPosition.xz, fragPosition.y, globalUniforms.waterLevel, localWaterLevel);
    vec3 downwellingTransmittance = WaterDownwellingTransmittance(fragPosition, fragmentWaterCoverage, localWaterLevel);
    vec3 LoNits = vec3(0.0);
    vec3 sunDir = normalize(-globalUniforms.lightDirection);
    float sunHorizonFade = smoothstep(-0.04, 0.02, sunDir.y);
    vec3 sunTrans = textureLod(transmittanceLUT, TransmittanceUV(camR, sunDir.y), 0.0).rgb * sunHorizonFade;
    float cloudShadow = SampleCloudShadowMap(cloudShadowMap, globalUniforms.cloudShadowViewProj, fragPosition, globalUniforms.cloudShadowStrength, globalUniforms.flags);
    LoNits += EvaluatePBR(N, V, sunDir, globalUniforms.lightColor * globalUniforms.sunIlluminanceLux * sunTrans * cloudShadow, albedo, metallic, roughness, F0, energyCompensation) * downwellingTransmittance;

    // Point lights: per-tile culled lists when light tiling is enabled (same
    // overflow fallback as the deferred pass: full list, no dropped lights),
    // otherwise the full brute-force loop.
    if ((globalUniforms.flags & (1u << 8)) != 0u && globalUniforms.tileCountX > 0u)
    {
        const uvec2 tile = uvec2(gl_FragCoord.xy) / max(globalUniforms.tileSizePx, 1u);
        const uint tileIndex = tile.y * globalUniforms.tileCountX + tile.x;
        const uint rawCount = tileLightCounts.counts[tileIndex];
        if ((rawCount & 0x80000000u) != 0u)
        {
            for (uint i = 0u; i < globalUniforms.pointLightsCount; ++i)
                LoNits += EvaluatePointLightContribution(i, fragPosition, N, V, albedo, metallic, roughness, F0, energyCompensation);
        }
        else
        {
            const uint lightCount = min(rawCount, globalUniforms.maxLightsPerTile);
            for (uint k = 0u; k < lightCount; ++k)
            {
                const uint lightIndex = tileLightIndices.indices[tileIndex * globalUniforms.maxLightsPerTile + k];
                LoNits += EvaluatePointLightContribution(lightIndex, fragPosition, N, V, albedo, metallic, roughness, F0, energyCompensation);
            }
        }
    }
    else
    {
        for (uint i = 0u; i < globalUniforms.pointLightsCount; ++i)
            LoNits += EvaluatePointLightContribution(i, fragPosition, N, V, albedo, metallic, roughness, F0, energyCompensation);
    }

    // Irradiance Lighting (Split-Sum IBL)
    vec3 F_ibl = FresnelSchlickRoughness(NdotV, F0, roughness);
    vec3 kD_ibl = (1.0 - F_ibl) * (1.0 - metallic);
    vec3 irradianceLux = textureLod(irradianceLUT, DirectionToEquirectUV(N), 0.0).rgb * globalUniforms.irradianceIntensity;
    vec3 diffuseIndirect = kD_ibl * (albedo / PI) * irradianceLux * ao;
    vec3 prefilteredNits = SamplePrefilteredEnv(reflect(-V, N), roughness) * globalUniforms.irradianceIntensity;
    float roughGrazingAtten = mix(1.0 - roughness * roughness, 1.0, metallic);
    vec3 specularIndirect = prefilteredNits * (F0 * envBRDF.x + envBRDF.y * roughGrazingAtten) * energyCompensation * ao;

    vec3 emissiveNits = material.emissiveFactor * globalUniforms.emissiveIntensity;
    vec3 indirectNits = (diffuseIndirect + specularIndirect) * downwellingTransmittance;
    vec3 hdrNits = indirectNits + LoNits + emissiveNits;
    if (globalUniforms.waterUnderwaterFogDensity > 0.001
        && waterClip.camera.x > 0.001
        && fragmentWaterCoverage > 0.001) {
        float viewLen = length(fragPosition - globalUniforms.cameraPosition);
        float fogCoverage = clamp(waterClip.camera.x * fragmentWaterCoverage, 0.0, 1.0);
        vec3 fogCoeff = WaterAbsorptionCoeff() * globalUniforms.waterUnderwaterFogDensity * fogCoverage;
        vec3 fogTrans = exp(-viewLen * fogCoeff);
        vec3 zenithIrradianceLux = textureLod(irradianceLUT, DirectionToEquirectUV(vec3(0.0, 1.0, 0.0)), 0.0).rgb * globalUniforms.irradianceIntensity;
        vec3 sunIlluminanceLux = globalUniforms.lightColor * globalUniforms.sunIlluminanceLux * sunTrans;
        vec3 fogColor = WaterUnderwaterScatterColor(
            zenithIrradianceLux, sunIlluminanceLux, sunDir.y,
            max(localWaterLevel - globalUniforms.cameraPosition.y, 0.0));
        hdrNits = hdrNits * fogTrans + fogColor * (1.0 - fogTrans);
    }
    vec3 preExposedHdr = clamp(hdrNits * globalUniforms.cameraExposure, vec3(0.0), vec3(65000.0));
    outColor = vec4(preExposedHdr, alpha);
}
