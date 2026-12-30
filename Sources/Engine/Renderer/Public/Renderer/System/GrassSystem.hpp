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

#include <cstdint>

namespace BetterThanNothing
{
	class Scene;
	struct GlobalUniformData;
	struct RenderFrameSnapshot;

	// Frame-ready CPU grass state produced by GrassSystem.
	struct GrassFrameData
	{
		bool	 enabled = false;
		uint32_t chunkCount = 0u;
		float	 windStrength = 1.0f;
		float	 windSpeed = 1.0f;
		float	 fadeDistance = 145.0f;
	};

	// Per-frame grass system scheduled by the Renderer after TransformSystem,
	// CameraSystem and LightSystem, and before RenderSystem.
	//
	// Collects per-frame grass simulation parameters (wind strength/speed, fade
	// distance), enable state and active grass chunk count for RenderSystem and
	// global shader uniforms.
	class GrassSystem
	{
	public:
		const GrassFrameData& Update(const RenderFrameSnapshot& snapshot);
		const GrassFrameData& Update(const Scene& scene, const RenderSettingsData& settings);

		[[nodiscard]] const GrassFrameData& GetFrameData() const noexcept { return m_frameData; }

		void ApplyToGlobalUniforms(GlobalUniformData& uniforms) const noexcept;

	private:
		GrassFrameData m_frameData{};
	};
}
