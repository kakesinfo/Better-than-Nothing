#version 450
#extension GL_GOOGLE_include_directive : require

layout(set = 1, binding = 0) uniform sampler2D sceneColorTex;
layout(set = 1, binding = 1) uniform sampler2D underwaterColorTex;

layout(location = 0) in vec2 inTexCoord;
layout(location = 0) out vec4 outColor;

#include "water_body_common.glsl"

void main() {
    vec4 below = textureLod(underwaterColorTex, inTexCoord, 0.0);
    vec3 background = textureLod(sceneColorTex, inTexCoord, 0.0).rgb;

    // The mesh pass stores the nearest valid underwater color and its local
    // coverage alpha without blending. Complete that image over the shared
    // pre-water background, then apply camera coverage exactly once through
    // standard SRC_ALPHA / ONE_MINUS_SRC_ALPHA blending into the above image.
    float belowAlpha = clamp(below.a, 0.0, 1.0);
    float cameraCoverage = clamp(waterClip.camera.x, 0.0, 1.0);
    vec3 belowImage = mix(background, max(below.rgb, vec3(0.0)), belowAlpha);
    outColor = vec4(belowImage, cameraCoverage);
}
