#version 450

// Terrain Hardware Tessellation — Vertex Shader (issue #75)
// Passes world-space control points to the tessellation control stage.

layout(push_constant) uniform PushConstants {
    mat4 model;
    mat4 prevModel;
} push;

layout(location = 0) in vec3 inPosition;
layout(location = 1) in vec3 inColor;
layout(location = 2) in vec2 inTexCoord;
layout(location = 3) in vec3 inNormal;

layout(location = 0) out vec3 outWorldPos;
layout(location = 1) out vec3 outColor;
layout(location = 2) out vec2 outTexCoord;
layout(location = 3) out vec3 outWorldNormal;
layout(location = 4) out vec3 outPrevWorldPos;

void main() {
    vec4 worldPos = push.model * vec4(inPosition, 1.0);
    vec4 prevWorldPos = push.prevModel * vec4(inPosition, 1.0);

    outWorldPos = worldPos.xyz;
    outPrevWorldPos = prevWorldPos.xyz;
    outColor = inColor;
    outTexCoord = inTexCoord;
    outWorldNormal = normalize(mat3(transpose(inverse(push.model))) * inNormal);
    gl_Position = worldPos;
}
