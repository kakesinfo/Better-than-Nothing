#version 450

// Water Hardware Tessellation — Vertex Shader (issue #75)
// Passes undisplaced world-space water patch control points to the TCS.

layout(push_constant) uniform PushConstants {
    mat4 model;
    mat4 prevModel;
} push;

layout(location = 0) in vec3 inPosition;
layout(location = 1) in vec3 inColor; // x = local static water depth, yz = flow direction * speed
layout(location = 2) in vec2 inTexCoord;
layout(location = 3) in vec3 inNormal;

layout(location = 0) out vec3 outBaseWorld;
layout(location = 1) out vec3 outPrevBaseWorld;
layout(location = 2) out vec3 outColor;

void main() {
    vec4 baseWorld = push.model * vec4(inPosition, 1.0);
    vec4 prevBaseWorld = push.prevModel * vec4(inPosition, 1.0);

    outBaseWorld = baseWorld.xyz;
    outPrevBaseWorld = prevBaseWorld.xyz;
    outColor = inColor;
    gl_Position = baseWorld;
}
