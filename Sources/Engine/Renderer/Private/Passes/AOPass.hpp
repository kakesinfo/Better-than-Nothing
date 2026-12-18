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

#include <Renderer/RenderPass.hpp>
#include <Renderer/RenderSettings.hpp>
#include <cstdint>
#include <utility>

namespace BetterThanNothing
{
	struct AOPushConstants
	{
		float	 aoRadius = 1.5f;
		float	 aoStrength = 1.0f;
		uint32_t frameIndex = 0;
		uint32_t pad = 0;
	};

	// Continuous AO denoiser push constants (matches Shaders/ao/ao_denoise.comp).
	// stepSize == 0 runs the temporal accumulation + spatial moments stage,
	// stepSize 1/2/4 run the variance-guided A-Trous filter strides.
	struct AODenoisePushConstants
	{
		int32_t	 stepSize = 0;
		float	 depthSigma = 0.015f;
		float	 normalSigma = 8.0f;
		float	 variancePhi = 6.0f;
		float	 stabilityBias = 0.05f;
		float	 radianceClipStdK = 2.0f;
		float	 disocclusionThreshold = 0.025f;
		uint32_t historyValid = 0;
	};

	static_assert(sizeof(AOPushConstants) == 16);
	static_assert(sizeof(AODenoisePushConstants) == 32);

	class AOPass final : public IRenderPass
	{
	public:
		[[nodiscard]] std::string_view GetName() const override { return "AOPass"; }
		void						   Execute(RenderPassContext& ctx) override;

		[[nodiscard]] static EAOMode					   ResolveEffectiveMode(EAOMode requested, bool rayQuerySupported, bool hasTlas);
		[[nodiscard]] static std::pair<uint32_t, uint32_t> ComputeDispatchGroups(uint32_t width, uint32_t height);

	private:
		EAOMode m_lastMode = EAOMode::Off;
	};
}
