#ifndef WIND_COMMON_GLSL
#define WIND_COMMON_GLSL

// Shared unified wind field evaluation (issue #92).
// Implements a divergence-free curl-noise turbulence model (Bridson, Hourihan,
// Nordenstam, SIGGRAPH 2007) combined with travelling multi-frequency gusts
// around the scene's global wind direction (God of War, SIGGRAPH 2018 static tier).

#ifndef WIND_TWO_PI
#define WIND_TWO_PI 6.28318530718
#endif

// Safe normalized horizontal wind direction with deterministic fallback.
vec2 WindSafeDirXZ(vec3 dir) {
    float lenSq = dot(dir.xz, dir.xz);
    if (lenSq > 1e-8)
        return dir.xz * inversesqrt(lenSq);
    return vec2(1.0, 0.0);
}

// 2D hash returning a unit gradient vector.
// Matches CPU WindSystem.cpp algorithmically (note: sin-based hash provides
// statistical parity rather than bit-exact CPU/GPU identity).
vec2 WindHash22(vec2 p) {
    vec2 g = fract(sin(vec2(
        dot(p, vec2(127.1, 311.7)),
        dot(p, vec2(269.5, 183.3))
    )) * 43758.5453123) * 2.0 - 1.0;
    float lenSq = dot(g, g);
    return lenSq > 1e-6 ? g * inversesqrt(lenSq) : vec2(1.0, 0.0);
}

// 2D quintic-interpolated gradient (Perlin) noise in [-1, 1].
float WindPerlin2D(vec2 p) {
    vec2 i = floor(p);
    vec2 f = p - i;
    vec2 u = f * f * f * (f * (f * 6.0 - 15.0) + 10.0);

    float n00 = dot(WindHash22(i + vec2(0.0, 0.0)), f - vec2(0.0, 0.0));
    float n10 = dot(WindHash22(i + vec2(1.0, 0.0)), f - vec2(1.0, 0.0));
    float n01 = dot(WindHash22(i + vec2(0.0, 1.0)), f - vec2(0.0, 1.0));
    float n11 = dot(WindHash22(i + vec2(1.0, 1.0)), f - vec2(1.0, 1.0));

    return mix(mix(n00, n10, u.x), mix(n01, n11, u.x), u.y);
}

// Multi-octave scalar stream potential with Kolmogorov-style falloff.
float WindPotential2D(vec2 p, float t) {
    float psi = 0.0;
    float amp = 1.0;
    float freq = 1.0;
    const mat2 rot = mat2(0.8, 0.6, -0.6, 0.8);
    for (int i = 0; i < 3; ++i) {
        float fi = float(i);
        vec2 offset = vec2(t * (0.37 + 0.19 * fi), -t * (0.29 - 0.13 * fi));
        psi += amp * WindPerlin2D(p * freq + offset);
        p = rot * p;
        freq *= 2.03;
        amp *= 0.56;
    }
    return psi;
}

// Divergence-free 2D curl-noise turbulence: v = (dPsi/dz, -dPsi/dx).
// Because the velocity is the curl of a scalar potential, div(v) == 0 everywhere.
vec2 EvaluateWindCurl2D(vec2 worldXZ, float windTime, float spatialScale, float timeScale, float amplitude) {
    if (amplitude <= 1e-6 || spatialScale <= 1e-6)
        return vec2(0.0);

    vec2 p = worldXZ * spatialScale;
    float t = windTime * timeScale;
    const float eps = 0.02;

    float dPsiDz = (WindPotential2D(p + vec2(0.0, eps), t) - WindPotential2D(p - vec2(0.0, eps), t)) / (2.0 * eps);
    float dPsiDx = (WindPotential2D(p + vec2(eps, 0.0), t) - WindPotential2D(p - vec2(eps, 0.0), t)) / (2.0 * eps);

    return vec2(dPsiDz, -dPsiDx) * amplitude;
}

// Travelling multi-frequency gust envelope along the wind direction.
float EvaluateWindGust(vec2 worldXZ, vec2 windDirXZ, float windTime, float gustStrength, float gustFrequency) {
    if (gustStrength <= 1e-6 || gustFrequency <= 1e-6)
        return 1.0;

    vec2 crossDir = vec2(-windDirXZ.y, windDirXZ.x);
    float along = dot(worldXZ, windDirXZ);
    float across = dot(worldXZ, crossDir);
    float phase = windTime * WIND_TWO_PI * gustFrequency;

    float primary = sin(along * 0.055 - phase * 0.85) * 0.5 + 0.5;
    float secondary = sin((along * 0.029 + across * 0.041) - phase * 0.53 + 1.3) * 0.5 + 0.5;
    float envelope = smoothstep(0.15, 0.95, primary * 0.65 + secondary * 0.35);
    return max(0.0, 1.0 + clamp(gustStrength, 0.0, 2.0) * (envelope - 0.35));
}

// Unified world-space wind evaluation (m/s).
//   windDirSpeed: xyz = normalized direction, w = effective speed (m/s)
//   gustParams:   x = gustStrength, y = gustFrequency, z = currentGustFactor, w = windTime
//   turbParams:   x = turbAmplitude, y = turbScale, z = turbTimeScale,
//                 w = prevWindTime (GlobalUniforms) or overrideActive (GrassUniforms)
vec3 EvaluateWind(
    vec2 worldXZ,
    float windTime,
    vec4 windDirSpeed,
    vec4 gustParams,
    vec4 turbParams,
    float overrideActive
) {
    if (overrideActive > 0.5)
        return windDirSpeed.xyz * windDirSpeed.w;

    float speed = max(windDirSpeed.w, 0.0);
    if (speed <= 1e-6 && turbParams.x <= 1e-6)
        return vec3(0.0);

    vec2 dirXZ = WindSafeDirXZ(windDirSpeed.xyz);
    float gust = EvaluateWindGust(worldXZ, dirXZ, windTime, gustParams.x, gustParams.y);
    float turbAmp = max(turbParams.x, 0.0) * speed * 0.35;
    vec2 curl = EvaluateWindCurl2D(worldXZ, windTime, turbParams.y, turbParams.z, turbAmp);

    return windDirSpeed.xyz * (speed * gust) + vec3(curl.x, 0.0, curl.y);
}

#endif
