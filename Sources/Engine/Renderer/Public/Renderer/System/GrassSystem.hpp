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

namespace BetterThanNothing
{
	struct GlobalUniformData;
	struct RenderFrameSnapshot;

	// Frame-ready CPU grass state produced by GrassSystem.
	struct GrassFrameData
	{
		bool  enabled = false;
		float windStrength = 0.0f;
		float windSpeed = 0.0f;
		float fadeDistance = 0.0f;
	};

	// Per-frame grass system scheduled by the Renderer after TransformSystem,
	// CameraSystem and LightSystem, and before RenderSystem.
	//
	// Collects per-frame grass simulation parameters (wind strength/speed, fade
	// distance) and enable state for RenderSystem and global shader uniforms.
	class GrassSystem
	{
	public:
		const GrassFrameData& Update(const RenderFrameSnapshot& snapshot);

		[[nodiscard]] const GrassFrameData& GetFrameData() const noexcept { return m_frameData; }

		void ApplyToGlobalUniforms(GlobalUniformData& uniforms) const noexcept;

	private:
		GrassFrameData m_frameData{};
	};
}
