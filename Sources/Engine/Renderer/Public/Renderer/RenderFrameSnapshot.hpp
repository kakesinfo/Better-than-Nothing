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

#include <Common/RenderSettings.hpp>
#include <Common/ResourceId.hpp>
#include <Math/Matrix4.hpp>
#include <Math/Vector3.hpp>
#include <Scene/SceneObject_Components.hpp>

#include <cstdint>
#include <optional>
#include <vector>

namespace BetterThanNothing
{
	class Scene;

	enum class RenderableFlags : uint8_t
	{
		None = 0,
		GrassChunk = 1 << 0,
		WaterChunk = 1 << 1,
		TerrainChunk = 1 << 2,
	};

	[[nodiscard]] inline RenderableFlags operator|(const RenderableFlags a, const RenderableFlags b) noexcept
	{
		return static_cast<RenderableFlags>(static_cast<uint8_t>(a) | static_cast<uint8_t>(b));
	}

	inline RenderableFlags& operator|=(RenderableFlags& a, const RenderableFlags b) noexcept
	{
		a = a | b;
		return a;
	}

	[[nodiscard]] inline bool HasRenderableFlag(const RenderableFlags flags, const RenderableFlags bit) noexcept
	{
		return (static_cast<uint8_t>(flags) & static_cast<uint8_t>(bit)) != 0u;
	}

	struct CameraSnapshot
	{
		bool	valid = false;
		float	fov = 55.0f;
		float	nearPlane = 0.1f;
		float	farPlane = 1000.0f;
		float	exposure = 1.0f;
		Matrix4 viewMatrix = Matrix4::Identity;
		Vector3 worldPosition = Vector3::Zero;

		[[nodiscard]] Matrix4 GetProjectionMatrix(const float aspectRatio) const
		{
			return Matrix4::Perspective(fov, aspectRatio, nearPlane, farPlane);
		}
	};

	struct DirectionalLightSnapshot
	{
		Vector3 direction = Vector3(0.0f, -1.0f, 0.0f);
		Vector3 color = Vector3::One;
		float	illuminanceLux = 0.0f;
	};

	struct PointLightSnapshot
	{
		uint32_t entityId = 0;
		Vector3	 position = Vector3::Zero;
		Vector3	 color = Vector3::One;
		float	 luminousPowerLm = 0.0f;
		float	 radius = 25.0f;
	};

	struct SpotLightSnapshot
	{
		uint32_t entityId = 0;
		Vector3	 position = Vector3::Zero;
		Vector3	 direction = Vector3(0.0f, -1.0f, 0.0f);
		Vector3	 color = Vector3::One;
		float	 luminousPowerLm = 0.0f;
		float	 radius = 25.0f;
		float	 cosInnerCone = 1.0f;
		float	 cosOuterCone = 0.70710678f;
	};

	struct RenderableSnapshot
	{
		ResourceId		meshId = InvalidResourceId;
		ResourceId		materialId = InvalidResourceId;
		ResourceId		textureId = InvalidResourceId;
		Matrix4			worldMatrix = Matrix4::Identity;
		Matrix4			prevWorldMatrix = Matrix4::Identity;
		RenderableFlags flags = RenderableFlags::None;
	};

	struct RenderFrameSnapshot
	{
		uint64_t							frameNumber = 0;
		float								deltaTime = 1.0f / 60.0f;
		RenderSettingsData					settings{};
		CameraSnapshot						camera{};
		DirectionalLightSnapshot			directionalLight{};
		std::vector<PointLightSnapshot>		pointLights;
		std::vector<SpotLightSnapshot>		spotLights;
		std::vector<RenderableSnapshot>		renderables;
		std::optional<WaterSystemComponent> waterSystem;

		void Clear() noexcept
		{
			camera = {};
			directionalLight = {};
			pointLights.clear();
			spotLights.clear();
			renderables.clear();
			waterSystem.reset();
		}
	};

	void ExtractRenderFrameSnapshot(
		const Scene&			  scene,
		const RenderSettingsData& settings,
		float					  deltaTime,
		uint64_t				  frameNumber,
		RenderFrameSnapshot&	  out);
}
