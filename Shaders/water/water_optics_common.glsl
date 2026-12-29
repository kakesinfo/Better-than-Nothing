#ifndef WATER_OPTICS_COMMON_GLSL
#define WATER_OPTICS_COMMON_GLSL

const float WATER_IOR = 1.333;

// Flat-interface air-to-water refraction for the caustic entry point. Wave-
// normal refraction and along-ray depth integration remain separate model work.
vec2 WaterCausticEntryXZ(vec2 worldXZ, float waterDepth, vec3 sunL) {
    vec3 down = refract(-sunL, vec3(0.0, 1.0, 0.0), 1.0 / WATER_IOR);
    return worldXZ - down.xz * (waterDepth / max(-down.y, 1e-4));
}

// Shared optical constants, helpers, and preset tables for every water
// evaluator. The preset tables are moved verbatim: this include does not
// convert or redefine their units.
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
        vec3(0.58, 0.22, 0.14),
        vec3(0.34816452, 0.05720980, 0.01540465),
        vec3(0.34831257, 0.05951312, 0.02221918),
        vec3(0.38669247, 0.11012199, 0.08614435),
        vec3(0.57931021, 0.42118128, 0.53279578),
        vec3(1.04003143, 1.06107048, 1.48565491),
        vec3(0.30, 0.75, 1.60)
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

#endif
