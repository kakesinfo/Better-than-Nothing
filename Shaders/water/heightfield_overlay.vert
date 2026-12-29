#version 450

// Debug overlay for the camera-centered interactive heightfield prototype.
// The grid is static; only the height SSBO and the snapped origin change.

layout(set = 0, binding = 0) uniform HeightfieldUniform {
    mat4 viewProj;
    vec4 grid;  // originX, originZ, cellSize, verticesPerSide
    vec4 water; // waterLevel, elapsedTime, enabled, pointerActive
} heightfield;

layout(std430, set = 0, binding = 1) readonly buffer HeightfieldHeights {
    float heights[];
};

layout(location = 0) in vec2 inGrid;
layout(location = 0) out vec3 outWorldPos;
layout(location = 1) out vec2 outGrid;
layout(location = 2) out float outHeight;

void main()
{
    int x = int(inGrid.x + 0.5);
    int z = int(inGrid.y + 0.5);
    int verticesPerSide = int(heightfield.grid.w + 0.5);
    int heightIndex = z * verticesPerSide + x;
    float height = 0.0;
    if (x >= 0 && z >= 0 && x < verticesPerSide && z < verticesPerSide
        && heightIndex >= 0 && heightIndex < heights.length()) {
        height = heights[heightIndex];
    }
    vec3 worldPos = vec3(
        heightfield.grid.x + inGrid.x * heightfield.grid.z,
        heightfield.water.x + height,
        heightfield.grid.y + inGrid.y * heightfield.grid.z);

    outWorldPos = worldPos;
    outGrid = inGrid;
    outHeight = height;
    gl_Position = heightfield.viewProj * vec4(worldPos, 1.0);
}
