#ifndef WATER_BODY_COMMON_GLSL
#define WATER_BODY_COMMON_GLSL

// Matches Data/Graphics/WaterViewData.hpp (192 bytes). The first two vec4s
// remain the original clip plane, so older vertex-only consumers keep working.
struct WaterBodyGpu {
    vec4 ellipse; // centerX, centerZ, inverse radiusX, inverse radiusZ
    vec4 params;  // waterLevel, depth fallback, blend margin, outer radius
};

layout(set = 0, binding = 1) uniform WaterClipBuffer {
    vec4 plane;
    vec4 params;
    vec4 camera; // coverage, bodyIndex + 1, static depth, surface Y
    uint bodyCount;
    float submersionBlendWidth;
    vec2 padding;
    WaterBodyGpu bodies[4];
} waterClip;

float WaterQuinticSmoothstep(float t) {
    float c = clamp(t, 0.0, 1.0);
    return c * c * c * (c * (c * 6.0 - 15.0) + 10.0);
}

float WaterBodyFootprint(int index, vec2 xz) {
    WaterBodyGpu body = waterClip.bodies[index];
    vec2 delta = (xz - body.ellipse.xy) * body.ellipse.zw;
    float normDist = length(delta);
    float outerRadius = max(body.params.w, 1.001);
    return WaterQuinticSmoothstep(1.0 - clamp((normDist - 1.0) / (outerRadius - 1.0), 0.0, 1.0));
}

// Coverage is the product of the authored ellipse footprint and actual water
// depth. terrainHeight is the bed height, not the wave-displaced surface Y.
// The selected local level is returned through waterLevel. With no authored
// bodies this preserves the previous infinite-plane fallback.
float WaterCoverageAt(vec2 xz, float terrainHeight, float fallbackLevel, out float waterLevel) {
    waterLevel = fallbackLevel;
    if (waterClip.bodyCount == 0u) {
        float depth = max(fallbackLevel - terrainHeight, 0.0);
        return smoothstep(0.0, 0.15, depth);
    }

    float best = 0.0;
    for (int i = 0; i < 4; ++i) {
        if (i >= int(waterClip.bodyCount))
            break;
        WaterBodyGpu body = waterClip.bodies[i];
        float footprint = WaterBodyFootprint(i, xz);
        float depth = max(body.params.x - terrainHeight, 0.0);
        float coverage = footprint * smoothstep(0.0, 0.15, depth);
        if (coverage > best) {
            best = coverage;
            waterLevel = body.params.x;
        }
    }
    return best;
}

#endif
