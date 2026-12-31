/*
 *	Better than Nothing
 *	Copyright (C) 2026 kakesinfo
 *
 *	This program is free software: you can redistribute it and/or modify
 *	it under the terms of the GNU General Public License as published by
 * 	the Free Software Foundation, either version 3 of the License, or
 *	(at your option) any later version.
 *
 *	This program is distributed in the hope that it will be useful,
 *	but WITHOUT ANY WARRANTY; without even the implied warranty of
 *	MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 *	GNU General Public License for more details.
 *
 *	You should have received a copy of the GNU General Public License
 * 	along with this program.  If not, see <https://www.gnu.org/licenses/>.
 */

#pragma once

#include <Common/ResourceId.hpp>
#include <Math/Matrix4.hpp>
#include <Math/Quaternion.hpp>
#include <Math/Vector3.hpp>
#include <algorithm>
#include <cmath>
#include <entt/entt.hpp>
#include <functional>
#include <string>
#include <vector>

namespace BetterThanNothing
{
	class SceneObject;

	struct Component
	{};

	struct NameComponent : Component
	{
		std::string name;
	};

	struct HierarchyComponent : Component
	{
		entt::entity parent = entt::null;
		entt::entity firstChild = entt::null;
		entt::entity prevSibling = entt::null;
		entt::entity nextSibling = entt::null;
		uint32_t	 childCount = 0;
	};

	struct TransformComponent : Component
	{
		Vector3	   position = Vector3::Zero;
		Quaternion rotation = Quaternion::Identity;
		Vector3	   scale = Vector3::One;

		Matrix4 localMatrix = Matrix4::Identity;
		Matrix4 worldMatrix = Matrix4::Identity;
		Matrix4 prevWorldMatrix = Matrix4::Identity;
		Matrix4 inverseWorldMatrix = Matrix4::Identity;

		bool	 dirty = true;
		bool	 hasPrevWorldMatrix = false;
		uint32_t teleportGeneration = 0u;

		void ResetInterpolationHistory()
		{
			hasPrevWorldMatrix = false;
			prevWorldMatrix = worldMatrix;
			++teleportGeneration;
		}

		void SetPosition(const Vector3& pos)
		{
			position = pos;
			dirty = true;
		}

		void SetPosition(const float x, const float y, const float z)
		{
			position = Vector3(x, y, z);
			dirty = true;
		}

		void Translate(const Vector3& delta)
		{
			position += delta;
			dirty = true;
		}

		void SetRotation(const Quaternion& rot)
		{
			rotation = rot.Normalized();
			dirty = true;
		}

		void SetEulerDegrees(const Vector3& eulerDegrees)
		{
			rotation = Quaternion::FromEulerDegrees(eulerDegrees).Normalized();
			dirty = true;
		}

		void Rotate(const float angleDegrees, const Vector3& axis)
		{
			rotation = (Quaternion::AngleAxis(angleDegrees, axis) * rotation).Normalized();
			dirty = true;
		}

		void SetScale(const Vector3& s)
		{
			scale = s;
			dirty = true;
		}

		void SetScale(const float uniformScale)
		{
			scale = Vector3(uniformScale);
			dirty = true;
		}

		void SetLocalMatrix(const Matrix4& mat)
		{
			mat.Decompose(position, rotation, scale);
			localMatrix = mat;
			dirty = true;
		}

		void MarkDirty() { dirty = true; }

		[[nodiscard]] Vector3 GetWorldPosition() const { return worldMatrix.GetTranslation(); }
	};

	struct ModelComponent : Component
	{
		ResourceId	modelId = InvalidResourceId;
		std::string path;
		bool		preTransform = false;
	};

	struct MeshComponent : Component
	{
		ResourceId meshId = InvalidResourceId;
		ResourceId materialId = InvalidResourceId;
		ResourceId textureId = InvalidResourceId;
	};

	struct DirectionalLightComponent : Component
	{
		Vector3 direction = Vector3(0.0f, -1.0f, 0.0f);
		Vector3 prevDirection = Vector3(0.0f, -1.0f, 0.0f);
		Vector3 color = Vector3::One;
		float	illuminanceLux = 100000.0f;
		bool	hasPrevState = false;

		void ResetInterpolationHistory()
		{
			hasPrevState = false;
			prevDirection = direction;
		}

		static void BeginSimulationStep(entt::registry& registry)
		{
			const auto view = registry.view<DirectionalLightComponent>();
			for (const entt::entity entity : view)
			{
				auto& light = view.get<DirectionalLightComponent>(entity);
				light.prevDirection = light.direction;
				light.hasPrevState = true;
			}
		}
	};

	struct PointLightComponent : Component
	{
		Vector3 color = Vector3::One;
		float	luminousPowerLm = 150000.0f;
		float	radius = 25.0f;
	};

	// Spot light: like a point light plus a cone. The emission direction is the
	// owning node's world -Z axis (glTF convention), evaluated at upload time so
	// rotating the node rotates the beam. Cone angles are in radians (inner < outer).
	struct SpotLightComponent : Component
	{
		Vector3 color = Vector3::One;
		float	luminousPowerLm = 150000.0f;
		float	radius = 25.0f;
		float	innerConeAngle = 0.0f;
		float	outerConeAngle = 0.7853981634f; // PI/4, glTF default
	};

	struct UpdateComponent : Component
	{
		std::function<void(SceneObject&, float)> onUpdate;
	};

	struct TerrainChunkComponent : Component
	{
		int32_t chunkX = 0;
		int32_t chunkZ = 0;
	};

	struct GrassChunkComponent : Component
	{
		int32_t chunkX = 0;
		int32_t chunkZ = 0;
	};

	// Sphere collider that pushes nearby procedural grass blades aside (issue #57, D2).
	struct GrassColliderComponent : Component
	{
		Vector3 offset = Vector3::Zero;
		float	radius = 1.0f;
	};

	struct WaterChunkComponent : Component
	{
		int32_t chunkX = 0;
		int32_t chunkZ = 0;
	};

	struct WaterBodyDescriptor
	{
		float centerX = 0.0f;
		float centerZ = 0.0f;
		float radiusX = 1.0f;
		float radiusZ = 1.0f;
		float waterLevel = 0.0f;
		float depth = 4.0f;
		float blendMargin = 0.0f;
		float outerRadius = 1.0f;
	};

	// Scene-owned water bodies and terrain samplers. TerrainBuilder populates these
	// once; Renderer evaluates camera coverage without duplicating basin config.
	// sampleWaterDepth matches the rendered water mesh; sampleHeight is the
	// analytic fallback for systems that do not provide rendered depth.
	struct WaterSystemComponent : Component
	{
		std::vector<WaterBodyDescriptor> bodies;
		std::function<float(float, float)> sampleHeight;
		std::function<float(float, float)> sampleWaterDepth;
	};

	// Camera state as a regular ECS component: the camera is an entity in the
	// registry (its TransformComponent holds position/rotation), which makes it
	// visible to the editor and to views. CameraSystem refreshes the cached view
	// state (viewMatrix/worldPosition) once per frame after TransformSystem ran.
	// Projection stays a pure function of the viewport aspect ratio.
	struct CameraComponent : Component
	{
		float fov = 55.0f;
		float nearPlane = 0.1f;
		float farPlane = 1000.0f;

		// Physical exposure (photometric camera model).
		float aperture = 11.0f;
		float shutterSpeed = 1.0f / 125.0f;
		float iso = 100.0f;
		float evCompensation = 0.0f;

		// Cached view state, refreshed by CameraSystem each frame.
		Matrix4	   viewMatrix = Matrix4::Identity;
		Vector3	   worldPosition = Vector3::Zero;
		Quaternion worldRotation = Quaternion::Identity;
		Matrix4	   prevViewMatrix = Matrix4::Identity;
		Vector3	   prevWorldPosition = Vector3::Zero;
		Quaternion prevWorldRotation = Quaternion::Identity;
		bool	   hasPrevState = false;

		void ResetInterpolationHistory()
		{
			hasPrevState = false;
			prevViewMatrix = viewMatrix;
			prevWorldPosition = worldPosition;
			prevWorldRotation = worldRotation;
		}

		void SetExposure(const float exposure)
		{
			const float clamped = std::max(1e-6f, exposure);
			const float baseEv100 = std::log2((aperture * aperture) / shutterSpeed * (100.0f / iso));
			const float targetEv100 = std::log2(1.0f / (1.2f * clamped));
			evCompensation = baseEv100 - targetEv100;
		}

		void SetPhysicalExposure(const float newAperture, const float newShutterSpeed, const float newIso, const float newEvCompensation = 0.0f)
		{
			aperture = std::max(0.7f, newAperture);
			shutterSpeed = std::max(1e-6f, newShutterSpeed);
			iso = std::max(10.0f, newIso);
			evCompensation = newEvCompensation;
		}

		[[nodiscard]] float GetEV100() const
		{
			return std::log2((aperture * aperture) / shutterSpeed * (100.0f / iso)) - evCompensation;
		}

		[[nodiscard]] float GetExposure() const
		{
			return 1.0f / (1.2f * std::exp2(GetEV100()));
		}

		[[nodiscard]] Matrix4 GetProjectionMatrix(const float aspectRatio) const
		{
			return Matrix4::Perspective(fov, aspectRatio, nearPlane, farPlane);
		}
	};

	// Fly-camera controller state, driven by CameraControllerSystem from the
	// legacy input manager. yaw/pitch are kept explicitly (degrees) so the pitch
	// clamping matches the legacy camera behavior.
	struct CameraControllerComponent : Component
	{
		static constexpr float MaxPitchDegrees = 89.0f;

		float moveSpeed = 12.0f;  // units per second
		float rotateSpeed = 0.1f; // degrees per pixel of mouse delta
		float yaw = 0.0f;
		float pitch = 0.0f;

		void SetYawPitch(const float newYaw, const float newPitch)
		{
			yaw = newYaw;
			pitch = std::clamp(newPitch, -MaxPitchDegrees, MaxPitchDegrees);
		}

		// Updates yaw/pitch and synchronizes the transform immediately. Use this
		// overload when initializing or changing the controller outside the system.
		void SetYawPitch(TransformComponent& transform, const float newYaw, const float newPitch)
		{
			SetYawPitch(newYaw, newPitch);
			ApplyRotation(transform);
		}

		[[nodiscard]] Quaternion ComputeRotation() const
		{
			const Quaternion qYaw = Quaternion::AngleAxis(yaw, Vector3::Up);
			const Quaternion qPitch = Quaternion::AngleAxis(pitch, Vector3::Right);
			return (qYaw * qPitch).Normalized();
		}

		void ApplyRotation(TransformComponent& transform) const
		{
			transform.SetRotation(ComputeRotation());
		}
	};

	// Unified scene wind state (issue #92), inspired by God of War (SIGGRAPH 2018)
	// 3-tier model: static global vector + travelling gusts + divergence-free
	// curl-noise turbulence. Authored in m/s (exposed via Beaufort 0-12 in editor).
	struct WindComponent : Component
	{
		// Authored parameters
		float azimuthDegrees = 34.8f; // matches legacy (0.82, 0.57) direction
		float elevationDegrees = 0.0f; // clamped to [-45, 45] deg
		float baseSpeed = 4.5f;		   // m/s (Beaufort 3: Gentle breeze)
		float gustStrength = 0.45f;	   // [0..2] relative to baseSpeed
		float gustFrequency = 0.35f;   // Hz
		float turbulenceAmplitude = 0.35f; // [0..2] curl-noise amplitude relative to speed
		float turbulenceScale = 0.08f;	   // spatial frequency (1/m)
		float turbulenceTimeScale = 0.45f; // temporal animation rate
		float directionDriftAmplitudeDeg = 8.0f; // slow azimuth wander (deg)
		float directionDriftFrequency = 0.07f;	 // Hz
		bool  paused = false;

		// Optional per-system art multipliers
		float grassMultiplier = 1.0f;
		float cloudMultiplier = 1.0f;
		float waterMultiplier = 1.0f;

		// Altitude wind (upper-troposphere clouds).
		// Hybrid by default (Ekman-spiral azimuth offset + speed ratio from surface wind),
		// or fully independent when altitudeIndependent is enabled.
		bool  altitudeIndependent = false;
		float altitudeAzimuthOffsetDeg = 25.0f;
		float altitudeSpeedScale = 6.0f;
		float altitudeAzimuthDegrees = 60.0f;
		float altitudeSpeed = 27.0f;

		// Debug override: replaces simulation with one uniform wind vector
		bool	overrideEnabled = false;
		Vector3 overrideVector = Vector3(5.0f, 0.0f, 0.0f);

		// Evaluated runtime state (refreshed by WindSystem)
		float	windTime = 0.0f;
		float	prevWindTime = 0.0f;
		Vector3 effectiveDirection = Vector3(0.8211f, 0.0f, 0.5708f);
		Vector3 prevEffectiveDirection = Vector3(0.8211f, 0.0f, 0.5708f);
		float	effectiveSpeed = 4.5f;
		float	prevEffectiveSpeed = 4.5f;
		Vector3 effectiveAltitudeDirection = Vector3(0.5030f, 0.0f, 0.8643f);
		Vector3 prevEffectiveAltitudeDirection = Vector3(0.5030f, 0.0f, 0.8643f);
		float	effectiveAltitudeSpeed = 27.0f;
		float	prevEffectiveAltitudeSpeed = 27.0f;
		Vector3 cloudWindOffset = Vector3::Zero;
		Vector3 prevCloudWindOffset = Vector3::Zero;
		float	currentGustFactor = 0.0f;
		Vector3 cpuTurbulenceSample = Vector3::Zero;
		bool	hasPrevState = false;

		void ResetInterpolationHistory()
		{
			hasPrevState = false;
			prevWindTime = windTime;
			prevEffectiveDirection = effectiveDirection;
			prevEffectiveSpeed = effectiveSpeed;
			prevEffectiveAltitudeDirection = effectiveAltitudeDirection;
			prevEffectiveAltitudeSpeed = effectiveAltitudeSpeed;
			prevCloudWindOffset = cloudWindOffset;
		}
	};
}
