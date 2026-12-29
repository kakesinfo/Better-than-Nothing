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
// evaluator.
// waterMurkiness selects six equal intervals: clear lake (legacy), Jerlov
// I, IA, IB, II, III, then humic lake (legacy) at 0, 1/6, ... 1.
// Jerlov absorption values are linear-sRGB beam-attenuation (sigma_t) fits
// for D65 over 0.5-5 m from Solonenko & Mobley (2015) spectral IOPs.
// Jerlov scatter values below are converted from (c, omega0) to Morel-Prieur
// bulk diffuse reflectance R_d = 0.33 * b_b / (a + b_b) (Rayleigh b_bw/b_w=0.5,
// Petzold particulate b_bp/b_p=0.0183) so all seven presets share consistent
// diffuse-reflectance units instead of mixing reflectance with total omega0.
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
        vec3(0.00014, 0.00508, 0.04904),
        vec3(0.00048, 0.00651, 0.04043),
        vec3(0.00114, 0.01167, 0.05351),
        vec3(0.00443, 0.04018, 0.12894),
        vec3(0.01213, 0.08220, 0.15255),
        vec3(0.10, 0.08, 0.04)
    );
}

// Shared underwater in-scatter color for both the deferred volume fog and the
// underwater water-surface pass so TIR and submerged geometry meet seamlessly.
// Attenuated by camera depth (not the far endpoint depth) so deep basins do
// not black out the entire foreground water column.
vec3 WaterUnderwaterScatterColor(vec3 skyIrradianceLux, vec3 sunIlluminanceLux, float sunY, float cameraDepth) {
    vec3 scatterAlbedo = WaterScatterAlbedo();
    vec3 columnTrans = exp(-max(cameraDepth, 0.0) * 0.5 * WaterAbsorptionCoeff());
    return (scatterAlbedo * skyIrradianceLux * 0.09
          + scatterAlbedo * sunIlluminanceLux * max(sunY, 0.0) * 0.0125) * columnTrans;
}

#endif
