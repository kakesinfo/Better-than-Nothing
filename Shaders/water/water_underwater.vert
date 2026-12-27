#version 450

// Full-screen triangle for the underwater water-surface pass.
// Rendered only when the camera is below the water level.

layout(location = 0) out vec2 outTexCoord;

void main()
{
    vec2 pos = vec2((gl_VertexIndex << 1) & 2, gl_VertexIndex & 2);
    outTexCoord = pos;
    gl_Position = vec4(pos * 2.0 - 1.0, 0.0, 1.0);
}
