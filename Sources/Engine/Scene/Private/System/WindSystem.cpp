/*
 *	Better than Nothing
 *	Copyright (C) 2026 kakesinfo
 *
 *	This program is free software: you can redistribute it and/or modify
 *	it under the terms of the GNU General Public License as published by
 *	the Free Software Foundation, either version 3 of the License, or
 *	(at your option) any later version.
 *
 *	This program is distributed in the hope that it will be useful,
 *	but WITHOUT ANY WARRANTY; without even the implied warranty of
 *	MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 *	GNU General Public License for more details.
 *
 *	You should have received a copy of the GNU General Public License
 *	along with this program.  If not, see <https://www.gnu.org/licenses/>.
 */

#include <Scene/Scene.hpp>
#include <Scene/System/WindSystem.hpp>
#include <algorithm>
#include <cmath>
#include <mutex>

namespace BetterThanNothing
{
	namespace
	{
		constexpr float kPi = 3.14159265359f;
		constexpr float kTwoPi = 6.28318530718f;
		constexpr float kDegToRad = kPi / 180.0f;

		// Thread-safe mutex-protected CPU-readable export (F1: replaces torn 2-buffer atomic index).
		std::mutex		  s_publishedMutex;
		WindStateSnapshot s_publishedState{};

		[[nodiscard]] inline float Fract(const float x) noexcept
		{
			return x - std::floor(x);
		}

		[[nodiscard]] inline float Lerp(const float a, const float b, const float t) noexcept
		{
			return a + (b - a) * t;
		}

		[[nodiscard]] inline float Smoothstep(const float edge0, const float edge1, const float x) noexcept
		{
			const float t = std::clamp((x - edge0) / (edge1 - edge0), 0.0f, 1.0f);
			return t * t * (3.0f - 2.0f * t);
		}

		// Matches Shaders/common/wind_common.glsl WindHash22 / WindPerlin2D.
		struct Vec2f
		{
			float x = 0.0f;
			float y = 0.0f;
		};

		[[nodiscard]] Vec2f WindHash22(const Vec2f p) noexcept
		{
			float		dotX = p.x * 127.1f + p.y * 311.7f;
			float		dotY = p.x * 269.5f + p.y * 183.3f;
			float		hx = Fract(std::sin(dotX) * 43758.5453123f) * 2.0f - 1.0f;
			float		hy = Fract(std::sin(dotY) * 43758.5453123f) * 2.0f - 1.0f;
			const float len = std::sqrt(hx * hx + hy * hy);
			if (len > 1e-6f)
			{
				hx /= len;
				hy /= len;
			}
			else
			{
				hx = 1.0f;
				hy = 0.0f;
			}
			return {hx, hy};
		}

		[[nodiscard]] float WindPerlin2D(const Vec2f p) noexcept
		{
			const Vec2f i{std::floor(p.x), std::floor(p.y)};
			const Vec2f f{p.x - i.x, p.y - i.y};
			const Vec2f u{
				f.x * f.x * f.x * (f.x * (f.x * 6.0f - 15.0f) + 10.0f),
				f.y * f.y * f.y * (f.y * (f.y * 6.0f - 15.0f) + 10.0f),
			};

			const Vec2f g00 = WindHash22({i.x, i.y});
			const Vec2f g10 = WindHash22({i.x + 1.0f, i.y});
			const Vec2f g01 = WindHash22({i.x, i.y + 1.0f});
			const Vec2f g11 = WindHash22({i.x + 1.0f, i.y + 1.0f});

			const float n00 = g00.x * f.x + g00.y * f.y;
			const float n10 = g10.x * (f.x - 1.0f) + g10.y * f.y;
			const float n01 = g01.x * f.x + g01.y * (f.y - 1.0f);
			const float n11 = g11.x * (f.x - 1.0f) + g11.y * (f.y - 1.0f);

			return Lerp(Lerp(n00, n10, u.x), Lerp(n01, n11, u.x), u.y);
		}

		// Multi-octave scalar stream potential with Kolmogorov-style falloff.
		[[nodiscard]] float WindPotential2D(const Vec2f p, const float t) noexcept
		{
			float psi = 0.0f;
			float amp = 1.0f;
			float freq = 1.0f;
			float px = p.x;
			float py = p.y;
			for (int i = 0; i < 3; ++i)
			{
				const float fi = static_cast<float>(i);
				const Vec2f offset{t * (0.37f + 0.19f * fi), -t * (0.29f - 0.13f * fi)};
				psi += amp * WindPerlin2D({px * freq + offset.x, py * freq + offset.y});
				// Mild rotation between octaves to break axis alignment.
				const float nx = 0.8f * px - 0.6f * py;
				const float ny = 0.6f * px + 0.8f * py;
				px = nx;
				py = ny;
				freq *= 2.03f;
				amp *= 0.56f;
			}
			return psi;
		}

		[[nodiscard]] Vec2f EvaluateWindCurl2D(const float worldX, const float worldZ, const float windTime, const float spatialScale, const float timeScale, const float amplitude) noexcept
		{
			if (amplitude <= 1e-6f || spatialScale <= 1e-6f)
				return {0.0f, 0.0f};

			const float		pX = worldX * spatialScale;
			const float		pZ = worldZ * spatialScale;
			const float		t = windTime * timeScale;
			constexpr float kEps = 0.02f;

			const float dPsiDz = (WindPotential2D({pX, pZ + kEps}, t) - WindPotential2D({pX, pZ - kEps}, t)) / (2.0f * kEps);
			const float dPsiDx = (WindPotential2D({pX + kEps, pZ}, t) - WindPotential2D({pX - kEps, pZ}, t)) / (2.0f * kEps);

			// Divergence-free curl: v = (dPsi/dz, -dPsi/dx)
			return {dPsiDz * amplitude, -dPsiDx * amplitude};
		}

		[[nodiscard]] Vec2f SafeDirXZ(const Vector3& dir) noexcept
		{
			const float lenSq = dir.GetX() * dir.GetX() + dir.GetZ() * dir.GetZ();
			if (lenSq > 1e-8f)
			{
				const float invLen = 1.0f / std::sqrt(lenSq);
				return {dir.GetX() * invLen, dir.GetZ() * invLen};
			}
			return {1.0f, 0.0f};
		}

		[[nodiscard]] float EvaluateWindGustFactor(const float worldX, const float worldZ, const Vec2f windDirXZ, const float windTime, const float gustStrength, const float gustFrequency) noexcept
		{
			if (gustStrength <= 1e-6f || gustFrequency <= 1e-6f)
				return 1.0f;

			const Vec2f crossDir{-windDirXZ.y, windDirXZ.x};
			const float along = worldX * windDirXZ.x + worldZ * windDirXZ.y;
			const float across = worldX * crossDir.x + worldZ * crossDir.y;
			const float phase = windTime * kTwoPi * gustFrequency;

			const float primary = std::sin(along * 0.055f - phase * 0.85f) * 0.5f + 0.5f;
			const float secondary = std::sin((along * 0.029f + across * 0.041f) - phase * 0.53f + 1.3f) * 0.5f + 0.5f;
			const float envelope = Smoothstep(0.15f, 0.95f, primary * 0.65f + secondary * 0.35f);
			return std::max(0.0f, 1.0f + std::clamp(gustStrength, 0.0f, 2.0f) * (envelope - 0.35f));
		}
	}

	int SpeedToBeaufort(const float speedMs) noexcept
	{
		const float s = std::max(0.0f, speedMs);
		int			result = 0;
		for (const auto& entry : kBeaufortScale)
		{
			if (s >= entry.minSpeedMs)
				result = entry.level;
		}
		return result;
	}

	float BeaufortToSpeed(const int beaufort) noexcept
	{
		const int idx = std::clamp(beaufort, 0, static_cast<int>(kBeaufortScale.size()) - 1);
		return kBeaufortScale[static_cast<size_t>(idx)].representativeSpeedMs;
	}

	const char* GetBeaufortName(const int beaufort) noexcept
	{
		const int idx = std::clamp(beaufort, 0, static_cast<int>(kBeaufortScale.size()) - 1);
		return kBeaufortScale[static_cast<size_t>(idx)].name;
	}

	const char* GetBeaufortEffect(const int beaufort) noexcept
	{
		const int idx = std::clamp(beaufort, 0, static_cast<int>(kBeaufortScale.size()) - 1);
		return kBeaufortScale[static_cast<size_t>(idx)].effect;
	}

	void WindSystem::EvaluateComponent(WindComponent& wind, const float deltaTime) noexcept
	{
		if (wind.hasPrevState)
		{
			wind.prevWindTime = wind.windTime;
			wind.prevEffectiveDirection = wind.effectiveDirection;
			wind.prevEffectiveSpeed = wind.effectiveSpeed;
			wind.prevEffectiveAltitudeDirection = wind.effectiveAltitudeDirection;
			wind.prevEffectiveAltitudeSpeed = wind.effectiveAltitudeSpeed;
			wind.prevCloudWindOffset = wind.cloudWindOffset;
		}

		if (!wind.paused && deltaTime > 0.0f)
			wind.windTime += deltaTime;

		if (wind.overrideEnabled)
		{
			const float mag = wind.overrideVector.Magnitude();
			wind.effectiveSpeed = mag;
			wind.effectiveDirection = mag > 1e-5f ? (wind.overrideVector * (1.0f / mag)) : Vector3(1.0f, 0.0f, 0.0f);
			wind.effectiveAltitudeDirection = wind.effectiveDirection;
			wind.effectiveAltitudeSpeed = wind.effectiveSpeed;
			wind.currentGustFactor = 0.0f;
			wind.cpuTurbulenceSample = Vector3::Zero;
		}
		else
		{
			const float driftRad = (wind.directionDriftAmplitudeDeg * kDegToRad) * std::sin(wind.windTime * kTwoPi * std::max(wind.directionDriftFrequency, 0.0f));
			const float azimRad = wind.azimuthDegrees * kDegToRad + driftRad;
			const float elevRad = std::clamp(wind.elevationDegrees, -45.0f, 45.0f) * kDegToRad;
			const float cosElev = std::cos(elevRad);

			wind.effectiveDirection = Vector3(cosElev * std::cos(azimRad), std::sin(elevRad), cosElev * std::sin(azimRad));

			const float gustPhase = wind.windTime * kTwoPi * std::max(wind.gustFrequency, 0.0f);
			const float rawGust = 0.6f * (0.5f + 0.5f * std::sin(gustPhase * 0.85f)) + 0.4f * (0.5f + 0.5f * std::sin(gustPhase * 1.37f + 1.1f));
			wind.currentGustFactor = Smoothstep(0.15f, 0.95f, rawGust);

			const float base = std::max(0.0f, wind.baseSpeed);
			const float gustStr = std::clamp(wind.gustStrength, 0.0f, 2.0f);
			wind.effectiveSpeed = base * (1.0f + gustStr * 0.5f * wind.currentGustFactor);

			// F8: match SampleWind() by scaling curl-noise turbulence with effectiveSpeed.
			const float turbAmp = std::max(0.0f, wind.turbulenceAmplitude) * wind.effectiveSpeed * 0.35f;
			const Vec2f curl = EvaluateWindCurl2D(0.0f, 0.0f, wind.windTime, wind.turbulenceScale, wind.turbulenceTimeScale, turbAmp);
			wind.cpuTurbulenceSample = Vector3(curl.x, 0.0f, curl.y);

			// Upper-troposphere altitude wind: steady (no surface gusts/drift).
			if (wind.altitudeIndependent)
			{
				const float altAzimRad = wind.altitudeAzimuthDegrees * kDegToRad;
				wind.effectiveAltitudeDirection = Vector3(std::cos(altAzimRad), 0.0f, std::sin(altAzimRad));
				wind.effectiveAltitudeSpeed = std::max(0.0f, wind.altitudeSpeed);
			}
			else
			{
				const float altAzimRad = (wind.azimuthDegrees + wind.altitudeAzimuthOffsetDeg) * kDegToRad;
				wind.effectiveAltitudeDirection = Vector3(std::cos(altAzimRad), 0.0f, std::sin(altAzimRad));
				wind.effectiveAltitudeSpeed = base * std::max(0.0f, wind.altitudeSpeedScale);
			}
		}

		// F3: integrate cloud advection offset incrementally so speed/direction changes never teleport clouds.
		if (!wind.paused && deltaTime > 0.0f)
		{
			const float altCloudSpeed = std::max(0.0f, wind.effectiveAltitudeSpeed) * std::max(0.0f, wind.cloudMultiplier);
			wind.cloudWindOffset = wind.cloudWindOffset + Vector3(wind.effectiveAltitudeDirection.GetX(), 0.0f, wind.effectiveAltitudeDirection.GetZ()) * (altCloudSpeed * deltaTime);
		}

		if (!wind.hasPrevState)
		{
			wind.prevWindTime = wind.windTime;
			wind.prevEffectiveDirection = wind.effectiveDirection;
			wind.prevEffectiveSpeed = wind.effectiveSpeed;
			wind.prevEffectiveAltitudeDirection = wind.effectiveAltitudeDirection;
			wind.prevEffectiveAltitudeSpeed = wind.effectiveAltitudeSpeed;
			wind.prevCloudWindOffset = wind.cloudWindOffset;
			wind.hasPrevState = true;
		}
	}

	WindStateSnapshot WindSystem::ExtractSnapshot(const WindComponent& wind) noexcept
	{
		WindStateSnapshot snap{};
		snap.valid = true;
		snap.direction = wind.effectiveDirection;
		snap.prevDirection = wind.hasPrevState ? wind.prevEffectiveDirection : wind.effectiveDirection;
		snap.speed = wind.effectiveSpeed;
		snap.prevSpeed = wind.hasPrevState ? wind.prevEffectiveSpeed : wind.effectiveSpeed;
		snap.gustStrength = std::clamp(wind.gustStrength, 0.0f, 2.0f);
		snap.gustFrequency = wind.gustFrequency;
		snap.currentGustFactor = wind.currentGustFactor;
		snap.windTime = wind.windTime;
		snap.prevWindTime = wind.hasPrevState ? wind.prevWindTime : wind.windTime;
		snap.turbulenceAmplitude = wind.turbulenceAmplitude;
		snap.turbulenceScale = wind.turbulenceScale;
		snap.turbulenceTimeScale = wind.turbulenceTimeScale;
		snap.grassMultiplier = wind.grassMultiplier;
		snap.cloudMultiplier = wind.cloudMultiplier;
		snap.waterMultiplier = wind.waterMultiplier;
		snap.altitudeDirection = wind.effectiveAltitudeDirection;
		snap.prevAltitudeDirection = wind.hasPrevState ? wind.prevEffectiveAltitudeDirection : wind.effectiveAltitudeDirection;
		snap.altitudeSpeed = wind.effectiveAltitudeSpeed;
		snap.prevAltitudeSpeed = wind.hasPrevState ? wind.prevEffectiveAltitudeSpeed : wind.effectiveAltitudeSpeed;
		snap.cloudWindOffset = wind.cloudWindOffset;
		snap.prevCloudWindOffset = wind.hasPrevState ? wind.prevCloudWindOffset : wind.cloudWindOffset;
		snap.altitudeIndependent = wind.altitudeIndependent;
		snap.overrideEnabled = wind.overrideEnabled;
		snap.cpuTurbulenceSample = wind.cpuTurbulenceSample;
		return snap;
	}

	void WindSystem::PublishState(const WindStateSnapshot& state) noexcept
	{
		std::lock_guard<std::mutex> lock(s_publishedMutex);
		s_publishedState = state;
	}

	WindStateSnapshot WindSystem::GetPublishedState() noexcept
	{
		std::lock_guard<std::mutex> lock(s_publishedMutex);
		return s_publishedState;
	}

	Vector3 WindSystem::SampleWind(const WindStateSnapshot& state, const Vector3& worldPos, const Vector3& objectVelocity) noexcept
	{
		if (state.overrideEnabled)
			return state.direction * state.speed - objectVelocity;

		const float speed = std::max(0.0f, state.speed);
		if (speed <= 1e-6f && state.turbulenceAmplitude <= 1e-6f)
			return objectVelocity * -1.0f;

		const Vec2f dirXZ = SafeDirXZ(state.direction);
		const float gust = EvaluateWindGustFactor(worldPos.GetX(), worldPos.GetZ(), dirXZ, state.windTime, state.gustStrength, state.gustFrequency);
		const float turbAmp = std::max(0.0f, state.turbulenceAmplitude) * speed * 0.35f;
		const Vec2f curl = EvaluateWindCurl2D(worldPos.GetX(), worldPos.GetZ(), state.windTime, state.turbulenceScale, state.turbulenceTimeScale, turbAmp);

		const Vector3 staticAndGust = state.direction * (speed * gust);
		const Vector3 turbulence(curl.x, 0.0f, curl.y);
		return staticAndGust + turbulence - objectVelocity;
	}

	Vector3 WindSystem::SampleAltitudeWind(const WindStateSnapshot& state, const Vector3& objectVelocity) noexcept
	{
		return state.altitudeDirection * std::max(0.0f, state.altitudeSpeed) - objectVelocity;
	}

	void WindSystem::UpdateWind(entt::registry& registry, const float deltaTime)
	{
		const auto view = registry.view<WindComponent>();
		bool	   published = false;
		for (const entt::entity entity : view)
		{
			auto& wind = view.get<WindComponent>(entity);
			EvaluateComponent(wind, deltaTime);
			if (!published)
			{
				PublishState(ExtractSnapshot(wind));
				published = true;
			}
		}
	}

	void WindSystem::Update(Scene& scene, const float deltaTime)
	{
		UpdateWind(scene.GetRegistry(), deltaTime);
	}
}
