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

#pragma once

#include <Math/Vector3.hpp>
#include <Scene/SceneObject_Components.hpp>
#include <Scene/System/ISystem.hpp>
#include <algorithm>
#include <array>
#include <entt/entt.hpp>
#include <type_traits>

namespace BetterThanNothing
{
	struct BeaufortLevel
	{
		int			level = 0;
		float		representativeSpeedMs = 0.0f;
		float		minSpeedMs = 0.0f;
		const char* name = "";
		const char* effect = "";
	};

	// Standard Beaufort wind force scale (0-12) for artist authoring (issue #92).
	inline constexpr std::array<BeaufortLevel, 13> kBeaufortScale{{
		{0, 0.0f, 0.0f, "Calm", "Smoke rises vertically"},
		{1, 1.0f, 0.3f, "Light air", "Smoke drifts slightly"},
		{2, 2.2f, 1.6f, "Light breeze", "Leaves rustle"},
		{3, 4.5f, 3.4f, "Gentle breeze", "Leaves & small twigs in constant motion"},
		{4, 6.8f, 5.5f, "Moderate breeze", "Small branches move, dust raised"},
		{5, 9.3f, 8.0f, "Fresh breeze", "Small trees in leaf begin to sway"},
		{6, 12.2f, 10.8f, "Strong breeze", "Large branches in motion"},
		{7, 15.5f, 13.9f, "High wind", "Whole trees in motion"},
		{8, 19.0f, 17.2f, "Gale", "Twigs break off trees"},
		{9, 22.6f, 20.8f, "Strong gale", "Slight structural damage"},
		{10, 26.5f, 24.5f, "Storm", "Trees uprooted, considerable damage"},
		{11, 30.5f, 28.5f, "Violent storm", "Widespread damage"},
		{12, 34.0f, 32.7f, "Hurricane", "Devastation"},
	}};

	[[nodiscard]] int		  SpeedToBeaufort(float speedMs) noexcept;
	[[nodiscard]] float		  BeaufortToSpeed(int beaufort) noexcept;
	[[nodiscard]] const char* GetBeaufortName(int beaufort) noexcept;
	[[nodiscard]] const char* GetBeaufortEffect(int beaufort) noexcept;

	// Trivially copyable CPU-readable export of the scene wind state, suitable for
	// thread-safe mutex-protected publishing to audio, gameplay, cloth, and editor tooling.
	struct WindStateSnapshot
	{
		bool	valid = false;
		Vector3 direction = Vector3(0.8211f, 0.0f, 0.5708f);
		Vector3 prevDirection = Vector3(0.8211f, 0.0f, 0.5708f);
		float	speed = 4.5f;
		float	prevSpeed = 4.5f;
		float	gustStrength = 0.45f;
		float	gustFrequency = 0.35f;
		float	currentGustFactor = 0.0f;
		float	windTime = 0.0f;
		float	prevWindTime = 0.0f;
		float	turbulenceAmplitude = 0.35f;
		float	turbulenceScale = 0.08f;
		float	turbulenceTimeScale = 0.45f;
		float	grassMultiplier = 1.0f;
		float	cloudMultiplier = 1.0f;
		float	waterMultiplier = 1.0f;
		Vector3 altitudeDirection = Vector3(0.5030f, 0.0f, 0.8643f);
		Vector3 prevAltitudeDirection = Vector3(0.5030f, 0.0f, 0.8643f);
		float	altitudeSpeed = 27.0f;
		float	prevAltitudeSpeed = 27.0f;
		Vector3 cloudWindOffset = Vector3::Zero;
		Vector3 prevCloudWindOffset = Vector3::Zero;
		bool	altitudeIndependent = false;
		bool	overrideEnabled = false;
		Vector3 cpuTurbulenceSample = Vector3::Zero;

		[[nodiscard]] Vector3 GetInterpolatedDirection(const float alpha) const noexcept
		{
			const float t = std::clamp(alpha, 0.0f, 1.0f);
			if (t >= 1.0f - 1e-6f || prevDirection == direction)
				return direction;
			if (t <= 1e-6f)
				return prevDirection;
			const Vector3 blended = prevDirection + (direction - prevDirection) * t;
			return blended.SquaredMagnitude() > 1e-8f ? blended.Normalized() : direction;
		}

		[[nodiscard]] float GetInterpolatedSpeed(const float alpha) const noexcept
		{
			const float t = std::clamp(alpha, 0.0f, 1.0f);
			return prevSpeed + (speed - prevSpeed) * t;
		}

		[[nodiscard]] Vector3 GetInterpolatedAltitudeDirection(const float alpha) const noexcept
		{
			const float t = std::clamp(alpha, 0.0f, 1.0f);
			if (t >= 1.0f - 1e-6f || prevAltitudeDirection == altitudeDirection)
				return altitudeDirection;
			if (t <= 1e-6f)
				return prevAltitudeDirection;
			const Vector3 blended = prevAltitudeDirection + (altitudeDirection - prevAltitudeDirection) * t;
			return blended.SquaredMagnitude() > 1e-8f ? blended.Normalized() : altitudeDirection;
		}

		[[nodiscard]] float GetInterpolatedAltitudeSpeed(const float alpha) const noexcept
		{
			const float t = std::clamp(alpha, 0.0f, 1.0f);
			return prevAltitudeSpeed + (altitudeSpeed - prevAltitudeSpeed) * t;
		}

		[[nodiscard]] Vector3 GetInterpolatedCloudWindOffset(const float alpha) const noexcept
		{
			const float t = std::clamp(alpha, 0.0f, 1.0f);
			return prevCloudWindOffset + (cloudWindOffset - prevCloudWindOffset) * t;
		}

		[[nodiscard]] float GetInterpolatedWindTime(const float alpha) const noexcept
		{
			const float t = std::clamp(alpha, 0.0f, 1.0f);
			return prevWindTime + (windTime - prevWindTime) * t;
		}
	};

	static_assert(std::is_trivially_copyable_v<WindStateSnapshot>, "WindStateSnapshot must remain trivially copyable for double-buffered export");

	// Per-frame ECS system that evaluates the scene's WindComponent (time,
	// direction drift, gust envelope, CPU curl-noise turbulence) and publishes
	// a thread-safe mutex-protected WindStateSnapshot for CPU consumers.
	class WindSystem final : public ISystem
	{
	public:
		void						   Update(Scene& scene, float deltaTime) override;
		[[nodiscard]] std::string_view GetName() const override { return "WindSystem"; }

		static void				 EvaluateComponent(WindComponent& wind, float deltaTime) noexcept;
		static void				 UpdateWind(entt::registry& registry, float deltaTime);
		static WindStateSnapshot ExtractSnapshot(const WindComponent& wind) noexcept;

		// Thread-safe mutex-protected CPU-readable export (safe to read from audio/gameplay/editor).
		static void							   PublishState(const WindStateSnapshot& state) noexcept;
		[[nodiscard]] static WindStateSnapshot GetPublishedState() noexcept;

		// God of War 3-tier CPU wind sampling API:
		//   wind = static + spatialGustAndCurlTurbulence(worldPos) - objectVelocity
		// Dynamic 3D volume tier is deferred; when overrideEnabled is true, returns
		// the uniform override vector minus objectVelocity.
		[[nodiscard]] static Vector3 SampleWind(const WindStateSnapshot& state, const Vector3& worldPos, const Vector3& objectVelocity = Vector3::Zero) noexcept;
		[[nodiscard]] static Vector3 SampleAltitudeWind(const WindStateSnapshot& state, const Vector3& objectVelocity = Vector3::Zero) noexcept;
	};
}
