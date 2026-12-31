#version 450

// Terrain Hardware Tessellation Multi-Draw Indirect — Vertex Shader (issue #102)
// Push-constant-free variant passing world-space identity control points to TCS.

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
    vec4 worldPos = vec4(inPosition, 1.0);

    outWorldPos = worldPos.xyz;
    outPrevWorldPos = worldPos.xyz;
    outColor = inColor;
    outTexCoord = inTexCoord;
    outWorldNormal = normalize(inNormal);
    gl_Position = worldPos;
}
