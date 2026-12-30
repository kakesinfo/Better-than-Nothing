#ifndef ATMOSPHERE_COMMON_GLSL
#define ATMOSPHERE_COMMON_GLSL

// Shared atmosphere constants and pure helpers for Hillaire (EGSR 2020) /
// Bruneton & Neyret (EGSR 2008) sky rendering. Included by all atmosphere
// compute shaders via GL_GOOGLE_include_directive:
//
//     #include "Shaders/sky/atmosphere_common.glsl"
//
// This file intentionally contains only constants and pure functions.
// It must NOT reference descriptor bindings, samplers, images or uniform
// blocks: LUT sampling and descriptor declarations stay in the calling
// shader, and sampled values are passed into these helpers as parameters.

const float PI = 3.14159265359;

// Planet geometry (kilometers).
const float GROUND_RADIUS_KM = 6360.0;
const float ATMOSPHERE_RADIUS_KM = 6460.0;

// Rayleigh scattering coefficient (1/km) and density scale height (km).
const vec3 RAYLEIGH_SCATTERING = vec3(5.802e-3, 13.558e-3, 33.1e-3);
const float RAYLEIGH_SCALE_HEIGHT = 8.0;

// Mie scattering/absorption coefficients (1/km) and density scale height (km).
const vec3 MIE_SCATTERING = vec3(3.996e-3);
const vec3 MIE_ABSORPTION = vec3(4.40e-3);
const float MIE_SCALE_HEIGHT = 1.2;

// Ozone absorption coefficient (1/km). Ozone density peaks at 25 km altitude
// with a triangular falloff over +/-15 km (see SampleMedium).
const vec3 OZONE_ABSORPTION = vec3(0.650e-3, 1.881e-3, 0.085e-3);

float SafeSqrt(float x) {
    return sqrt(max(x, 0.0));
}

// Distance from radius r along a direction with zenith cosine mu to the top
// of the atmosphere.
float DistanceToTopAtmosphereBoundary(float r, float mu) {
    float discriminant = r * r * (mu * mu - 1.0) + ATMOSPHERE_RADIUS_KM * ATMOSPHERE_RADIUS_KM;
    return max(0.0, -r * mu + SafeSqrt(discriminant));
}

// Ray/sphere intersection. Returns the nearest positive t, or -1.0 on miss.
float RayIntersectSphere(vec3 ro, vec3 rd, float radius) {
    float b = dot(ro, rd);
    float c = dot(ro, ro) - radius * radius;
    if (c > 0.0 && b > 0.0)
        return -1.0;
    float discr = b * b - c;
    if (discr < 0.0)
        return -1.0;
    if (discr > b * b)
        return (-b + sqrt(discr));
    return -b - sqrt(discr);
}

// Hillaire non-linear Sky-View LUT parameterization.
// Maps a world-space direction to the [0,1]^2 UV used by skyview_lut.comp.
vec2 DirectionToSkyViewUV(vec3 dir) {
    float azimuth = atan(dir.z, dir.x);
    float u = azimuth / (2.0 * PI) + 0.5;
    float elevation = asin(clamp(dir.y, -1.0, 1.0));
    float v = 0.5 + 0.5 * sign(elevation) * sqrt(abs(elevation) / (PI * 0.5));
    return vec2(u, clamp(v, 0.001, 0.999));
}

// Bruneton/Hillaire non-linear transmittance LUT parameterization.
// Maps (r, mu) to the [0,1]^2 UV used by transmittance_lut.comp.
vec2 TransmittanceUV(float r, float mu) {
    float H = SafeSqrt(ATMOSPHERE_RADIUS_KM * ATMOSPHERE_RADIUS_KM - GROUND_RADIUS_KM * GROUND_RADIUS_KM);
    float rho = SafeSqrt(r * r - GROUND_RADIUS_KM * GROUND_RADIUS_KM);
    float d = DistanceToTopAtmosphereBoundary(r, mu);
    float d_min = ATMOSPHERE_RADIUS_KM - r;
    float d_max = rho + H;
    float x_mu = (d - d_min) / max(d_max - d_min, 1e-6);
    float x_r = rho / H;
    return clamp(vec2(x_mu, x_r), vec2(0.0), vec2(1.0));
}

float RayleighPhase(float cosTheta) {
    return (3.0 / (16.0 * PI)) * (1.0 + cosTheta * cosTheta);
}

// Cornette-Shanks phase function (Hillaire 2020).
float MiePhase(float cosTheta, float g) {
    float g2 = g * g;
    float num = 3.0 * (1.0 - g2) * (1.0 + cosTheta * cosTheta);
    float denom = 8.0 * PI * (2.0 + g2) * pow(max(1.0 + g2 - 2.0 * g * cosTheta, 1e-4), 1.5);
    return num / denom;
}

// Samples the atmosphere medium at the given altitude (km above ground).
// Outputs the Rayleigh and Mie scattering coefficients separately (they need
// distinct phase weights) plus the total extinction.
void SampleMedium(float altitudeKm, float densityScale,
                  out vec3 rayleighScat, out vec3 mieScat, out vec3 extinction) {
    float h = max(altitudeKm, 0.0);
    float rayleighDensity = exp(-h / RAYLEIGH_SCALE_HEIGHT) * densityScale;
    float mieDensity = exp(-h / MIE_SCALE_HEIGHT) * densityScale;
    float ozoneDensity = max(0.0, 1.0 - abs(h - 25.0) / 15.0) * densityScale;

    rayleighScat = RAYLEIGH_SCATTERING * rayleighDensity;
    mieScat = MIE_SCATTERING * mieDensity;
    vec3 mieExt = (MIE_SCATTERING + MIE_ABSORPTION) * mieDensity;
    vec3 ozoneExt = OZONE_ABSORPTION * ozoneDensity;

    extinction = rayleighScat + mieExt + ozoneExt;
}

// Directional modulation of the isotropic multiple-scattering term (issue #43).
// Restores the Earth-shadow cue and twilight forward/back asymmetry that the
// isotropic Hillaire MS LUT misses (Bruneton 2008 fig. 6/7): the Earth's
// shadow inside the atmosphere, correct twilight brightness distribution, and
// brighter multiple scattering near the sun/horizon.
// NOTE: artistic approximation, not derived from the radiative transfer
// equation — the coefficients are empirical and not energy-renormalized.
float DirectionalMSModulation(float cosViewSun, vec3 sunTrans, float viewZenith) {
    // Forward-scattering peak around the sun, dimmer anti-solar.
    float fwd = max(cosViewSun, 0.0);
    float back = max(-cosViewSun, 0.0);
    float fwd2 = fwd * fwd;
    float back2 = back * back;
    float forwardLobe = 1.0 + 0.6 * fwd2 * fwd2 - 0.45 * back2;

    // Earth-shadow: second-order scattering needs two sun-lit segments.
    // Smoothstep keeps the factor at 1.0 in full daylight (sunLum >= 0.5) and
    // only attenuates at twilight, unlike a plain sunLum^2 which darkened the
    // MS term even at noon.
    float sunLum = dot(sunTrans, vec3(0.2126, 0.7152, 0.0722));
    float shadowFactor = mix(0.35, 1.0, smoothstep(0.05, 0.5, sunLum));

    // Horizon path-length enhancement for grazing views.
    float horizonBoost = 1.0 + 0.35 * (1.0 - viewZenith) * (1.0 - viewZenith);

    return forwardLobe * shadowFactor * horizonBoost;
}

// Reconstructs a unit world-space view ray directly from projection and view
// matrices without inverting viewProj or projecting to the far plane.
// Avoids catastrophic float32 cancellation at high altitudes / large camera
// coordinates (where invViewProj * vec4(ndc, 1, 1) subtracts ~camPos/near and
// divides by 1/far, causing multi-pixel vertical jitter when TAA varies proj).
// Works for jittered projections (proj[2][0] = -jitterX, proj[2][1] = -jitterY)
// and orthogonal reflected views (water planar reflection).
vec3 ReconstructWorldRayDir(vec2 uv, mat4 proj, mat4 view) {
    vec2 ndc = uv * 2.0 - 1.0;
    vec3 viewRay = vec3(
        (ndc.x + proj[2][0]) / proj[0][0],
        (ndc.y + proj[2][1]) / proj[1][1],
        -1.0
    );
    return normalize(transpose(mat3(view)) * viewRay);
}

#endif // ATMOSPHERE_COMMON_GLSL
