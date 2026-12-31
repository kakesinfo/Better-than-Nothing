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

#include <Data/Graphics/GrassGpuData.hpp>
#include <Data/Graphics/MeshData.hpp>
#include <Math/Vector4.hpp>
#include <cstdint>
#include <vector>

namespace BetterThanNothing
{
	struct GlobalUniformData;
	struct RenderFrameSnapshot;

	// Frame-ready CPU grass state produced by GrassSystem (issue #57).
	struct GrassFrameData
	{
		bool	 enabled = false;
		bool	 enableGpuGrass = true;
		float	 windStrength = 0.0f;
		float	 windSpeed = 0.0f;
		float	 fadeDistance = 0.0f;
		float	 translucency = 0.65f;
		float	 shadowMaskStrength = 0.70f;
		float	 farParallaxStrength = 0.75f;
		float	 densityScale = 1.0f;
		bool	 enableOrientationCull = true;
		float	 orientationCullThreshold = 0.90f;
		bool	 enableDistanceCull = true;
		bool	 enableOcclusionCull = true;
		bool	 enableSimulation = true;
		bool	 enableCollisions = true;
		float	 collisionDecayRate = 0.35f;
		int32_t	 tileOriginX = 0;
		int32_t	 tileOriginZ = 0;
		uint32_t activeColliderCount = 0u;
		std::vector<Vector4> colliders; // xyz = world center, w = radius (up to MAX_GRASS_COLLIDERS)
	};

	// Per-frame grass system scheduled by the Renderer after TransformSystem,
	// CameraSystem and LightSystem, and before RenderSystem.
	//
	// Collects per-frame grass simulation parameters (wind, fade, shading,
	// culling, colliders, toroidal tile origin) and provides pure CPU
	// builders for the pregenerated patch and blade template mesh.
	class GrassSystem
	{
	public:
		const GrassFrameData& Update(const RenderFrameSnapshot& snapshot);

		[[nodiscard]] const GrassFrameData& GetFrameData() const noexcept { return m_frameData; }

		void ApplyToGlobalUniforms(GlobalUniformData& uniforms) const noexcept;

		// Morton Z-order curve encoding for spatially coherent blade indices (issue #57, B1).
		[[nodiscard]] static uint32_t EncodeMorton2D(uint16_t x, uint16_t y) noexcept;

		// Pregenerates a single reusable patch of grass blades sorted in Morton order (Fan et al. §3.1, B3).
		[[nodiscard]] static std::vector<GrassPatchBlade> GeneratePregeneratedPatch(
			uint32_t bladeCount = GRASS_PATCH_BLADE_COUNT,
			uint32_t seed = 1337u);

		// Generates the 7-vertex / 5-triangle quadratic Bézier blade template with a central spine (u in {0, 0.5, 1}).
		[[nodiscard]] static MeshData GenerateBladeTemplateMesh();

		// Fan et al. §5.1 per-tile blade-count LOD: L(z) = (1 - 7*(z - zNear) / (8*zFar)) * C.
		[[nodiscard]] static uint32_t ComputeTileBladeCountLOD(
			float	 distance,
			float	 nearDist,
			float	 farDist,
			uint32_t maxBlades) noexcept;

		// Boulanger et al. (2009) analytical cylindrical shadow mask visibility factor (A2).
		[[nodiscard]] static float ComputeCylindricalShadowMask(
			float normalizedHeight,
			float lightElevation,
			float strength) noexcept;

	private:
		GrassFrameData m_frameData{};
	};
}
