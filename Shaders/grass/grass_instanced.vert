#version 450

// GPU-Instanced Quadratic Bézier Grass Blade Vertex Shader (issue #57: B3, C1, D1)
// Reuses grass_gbuffer.frag directly.
//   - Reads per-instance GrassVisibleBlade from SSBO via gl_InstanceIndex
//   - Evaluates De Casteljau quadratic Bézier curve (eq. 21)
//   - Applies analytic triangle-tip shape + C1 sub-pixel width correction (eq. 24)
//   - Applies 3D V-fold cross-section displacement along normal (eq. 23)
//   - Outputs exact previous-frame clip position for ghost-free TAA motion vectors

layout(set = 0, binding = 0) uniform GlobalUniformBuffer {
    mat4 proj;
    mat4 view;
    mat4 viewProj;
    mat4 invViewProj;
    mat4 unjitteredViewProj;
    mat4 prevUnjitteredViewProj;

    vec3 lightDirection;
    float sunAngularRadius;

    vec3 lightColor;
    float sunIlluminanceLux;

    vec3 cameraPosition;
    float cameraExposure;

    uint pointLightsCount;
    uint frameIndex;
    uint screenWidth;
    uint screenHeight;

    uint debugView;
    uint toneMapMode;
    uint flags;
    float taaBlendFactor;

    float skyLuminanceNits;
    float atmosphereAltitudeKm;
    float atmosphereMieAnisotropy;
    float atmosphereMultiScatteringFactor;

    float atmosphereDensityScale;
    float aoRadius;
    float aoPower;
    float irradianceIntensity;

    float time;
    float waterLevel;
    float waterWaveScale;
    float waterFoamIntensity;

    float grassWindStrength;
    float grassWindSpeed;
    float grassFadeDistance;
    float deltaTime;
} globalUniforms;

layout(set = 0, binding = 1) uniform WaterClipBuffer {
    vec4 plane;
    vec4 params;
} waterClip;
out float gl_ClipDistance[1];

struct GrassVisibleBlade {
    vec4 v0AndWidth;
    vec4 v1AndHeight;
    vec4 v2AndAngle;
    vec4 prevV2AndColor;
};

layout(std430, set = 1, binding = 0) readonly buffer VisibleBladeBuffer {
    GrassVisibleBlade visibleBlades[];
} visibleBuf;

layout(location = 0) in vec3 inPosition;
layout(location = 1) in vec3 inColor;
layout(location = 2) in vec2 inTexCoord; // u across blade [0, 0.5, 1], v along height [0..1]
layout(location = 3) in vec3 inNormal;

layout(location = 0) out vec3 outWorldPos;
layout(location = 1) out vec3 outColor;
layout(location = 2) out vec2 outTexCoord;
layout(location = 3) out vec3 outWorldNormal;
layout(location = 4) out vec4 outCurrClipPos;
layout(location = 5) out vec4 outPrevClipPos;
layout(location = 6) flat out uint outDebugCulled;

vec3 UnpackBladeColor(float packedF)
{
    uint packed = floatBitsToUint(packedF);
    float r = float((packed >> 16u) & 0xFFu) / 255.0;
    float g = float((packed >> 8u) & 0xFFu) / 255.0;
    float b = float(packed & 0xFFu) / 255.0;
    return vec3(r, g, b);
}

void EvalBladeVertex(vec3 v0, vec3 v1, vec3 v2, float width, float angle, float u, float v, out vec3 outPos, out vec3 outNorm)
{
    // Eq. 21: De Casteljau quadratic Bézier evaluation.
    vec3 a = mix(v0, v1, v);
    vec3 b = mix(v1, v2, v);
    vec3 c = mix(a, b, v);

    vec3 t0 = normalize(b - a + vec3(0.0, 1e-4, 0.0));
    vec3 t1 = vec3(cos(angle), 0.0, sin(angle));
    vec3 n = normalize(cross(t0, t1) + vec3(0.0, 1e-4, 0.0));

    vec3 c0 = c - width * t1;
    vec3 c1 = c + width * t1;

    // Analytic triangle-tip shape (tau = 0.35).
    const float tau = 0.35;
    float tShape = 0.5 + (u - 0.5) * (1.0 - max(v - tau, 0.0) / (1.0 - tau));

    // Eq. 24: sub-pixel width correction (forces quad shape when projected width < 3 px).
    vec4 clip0 = globalUniforms.viewProj * vec4(c0, 1.0);
    vec4 clip1 = globalUniforms.viewProj * vec4(c1, 1.0);
    float wp = 3.0;
    if (clip0.w > 0.0 && clip1.w > 0.0)
    {
        vec2 s0 = (clip0.xy / clip0.w) * 0.5 + 0.5;
        vec2 s1 = (clip1.xy / clip1.w) * 0.5 + 0.5;
        vec2 screenDim = vec2(max(float(globalUniforms.screenWidth), 1.0), max(float(globalUniforms.screenHeight), 1.0));
        wp = length((s1 - s0) * screenDim);
    }
    const float wMin = 1.0;
    const float wSpan = 2.0;
    float phi = 1.0 - clamp((wp - wMin) / wSpan, 0.0, 1.0);
    float tFinal = mix(tShape, u, phi);

    // Eq. 23: 3D V-fold cross-section displacement along blade normal.
    vec3 vFold = width * n * (0.5 - abs(u - 0.5) * (1.0 - v)) * 0.65;

    outPos = mix(c0, c1, tFinal) + vFold;
    outNorm = normalize(n + t1 * (u - 0.5) * 0.45);
}

void main()
{
    GrassVisibleBlade blade = visibleBuf.visibleBlades[gl_InstanceIndex];
    vec3 v0 = blade.v0AndWidth.xyz;
    vec3 v1 = blade.v1AndHeight.xyz;
    vec3 v2 = blade.v2AndAngle.xyz;
    vec3 prevV2 = blade.prevV2AndColor.xyz;
    float width = blade.v0AndWidth.w;
    float height = blade.v1AndHeight.w;
    float angle = blade.v2AndAngle.w;

    float u = clamp(inTexCoord.x, 0.0, 1.0);
    float v = clamp(inTexCoord.y, 0.0, 1.0);

    vec3 currPos, currNorm;
    EvalBladeVertex(v0, v1, v2, width, angle, u, v, currPos, currNorm);

    // L9: Reconstruct previous v1 along the actual blade/terrain up axis so TAA motion vectors stay accurate on slopes.
    vec3 bladeUp = normalize(v1 - v0 + vec3(0.0, 1e-4, 0.0));
    vec3 prevDelta = prevV2 - v0;
    float prevProj = length(prevDelta - bladeUp * dot(prevDelta, bladeUp));
    vec3 prevV1 = v0 + bladeUp * height * max(1.0 - prevProj / max(height, 1e-3), 0.05 * max(prevProj / max(height, 1e-3), 1.0));
    vec3 prevPos, prevNorm;
    EvalBladeVertex(v0, prevV1, prevV2, width, angle, u, v, prevPos, prevNorm);

    gl_Position = globalUniforms.viewProj * vec4(currPos, 1.0);
    gl_ClipDistance[0] = waterClip.params.x > 0.5 ? dot(waterClip.plane, vec4(currPos, 1.0)) : 1.0;

    outWorldPos = currPos;
    outColor = UnpackBladeColor(blade.prevV2AndColor.w);
    outTexCoord = vec2(u, v);
    outWorldNormal = currNorm;
    outCurrClipPos = globalUniforms.unjitteredViewProj * vec4(currPos, 1.0);
    outPrevClipPos = globalUniforms.prevUnjitteredViewProj * vec4(prevPos, 1.0);
    outDebugCulled = ((globalUniforms.flags & (1u << 12)) != 0u) ? 1u : 0u;
}
