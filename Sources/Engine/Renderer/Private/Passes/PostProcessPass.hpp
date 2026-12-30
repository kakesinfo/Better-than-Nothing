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

#include "Renderer/RenderPass.hpp"

namespace BetterThanNothing
{
	// Matches the TaaPushConstants block in Shaders/postprocess/taa.comp (std430).
	struct TaaPushConstants
	{
		float jitterOffsetUvX = 0.0f;
		float jitterOffsetUvY = 0.0f;
		float padding[2] = {0.0f, 0.0f};
	};

	static_assert(sizeof(TaaPushConstants) == 16);

	struct RcasPushConstants
	{
		float sharpness = 0.70f;
		float padding[3] = {0.0f, 0.0f, 0.0f};
	};

	static_assert(sizeof(RcasPushConstants) == 16);

	// Matches the BloomPush block in bloom_prefilter.comp / bloom_blur.comp (std430).
	struct BloomPushConstants
	{
		float texelSizeX = 0.0f;
		float texelSizeY = 0.0f;
		float directionX = 0.0f;
		float directionY = 0.0f;
		float threshold = 1.0f;
		float knee = 0.5f;
	};

	static_assert(sizeof(BloomPushConstants) == 24);

	class PostProcessPass final : public IRenderPass
	{
	public:
		[[nodiscard]] std::string_view GetName() const override { return "PostProcess"; }
		void						   Execute(RenderPassContext& ctx) override;
	};
}
