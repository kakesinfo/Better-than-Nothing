#version 450

// LDR x-ray debug overlay, composited after tonemapping and before Editor UI.
// Blue = depression, green = crest, bright lines = simulation cells.

layout(set = 0, binding = 0) uniform HeightfieldUniform {
    mat4 viewProj;
    vec4 grid;
    vec4 water;
} heightfield;

layout(location = 0) in vec3 inWorldPos;
layout(location = 1) in vec2 inGrid;
layout(location = 2) in float inHeight;
layout(location = 0) out vec4 outColor;

void main()
{
    if (heightfield.water.z < 0.5)
        discard;

    float height = clamp(inHeight * 1.5, -1.0, 1.0);
    vec3 baseColor = vec3(0.05, 0.35, 0.55);
    vec3 color = height < 0.0
        ? mix(baseColor, vec3(0.10, 0.20, 1.00), -height)
        : mix(baseColor, vec3(0.20, 1.00, 0.55), height);

    vec2 footprint = fwidth(inGrid);
    vec2 width = max(footprint, vec2(1e-4));
    vec2 gridDistance = abs(fract(inGrid - 0.5) - 0.5) / width;
    float gridLine = 1.0 - min(min(gridDistance.x, gridDistance.y), 1.0);
    // Fade cell lines before their footprint crosses Nyquist; otherwise a
    // grazing view turns the debug grid into opaque moire.
    float gridFade = 1.0 - smoothstep(0.25, 0.5, max(footprint.x, footprint.y));
    gridLine *= gridFade;
    float pointerGlow = heightfield.water.w * 0.08;
    float alpha = clamp(0.14 + abs(height) * 0.24 + gridLine * 0.24 + pointerGlow, 0.0, 0.72);
    outColor = vec4(min(color + gridLine * 0.12, vec3(1.0)), alpha);
}
