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
#include <array>
#include <cstddef>
#include <cstdint>
#include <utility>

namespace BetterThanNothing
{
	struct FfxShadowsPreparePushConstants
	{
		uint32_t bufferDimensions[2]{};
		uint32_t frameIndex = 0;
		uint32_t stochasticInput = 0;
		uint32_t resetHistory = 0;
		uint32_t copyInputToOutput = 0;
	};

	struct FfxShadowsTilePushConstants
	{
		alignas(16) float eye[3]{};
		int32_t  firstFrame = 1;
		int32_t  bufferDimensions[2]{};
		float	 invBufferDimensions[2]{};
		float	 motionVectorScale[2]{-1.0f, -1.0f};
		float	 normalsUnpackMulAdd[2]{1.0f, 0.0f};
		Matrix4	 projectionInverse = Matrix4::Identity;
		Matrix4	 reprojectionMatrix = Matrix4::Identity;
		Matrix4	 viewProjectionInverse = Matrix4::Identity;
	};

	struct FfxShadowsFilterPushConstants
	{
		Matrix4	 projectionInverse = Matrix4::Identity;
		float	 invBufferDimensions[2]{};
		float	 normalsUnpackMulAdd[2]{1.0f, 0.0f};
		int32_t  bufferDimensions[2]{};
		float	 depthSimilaritySigma = 1.0f;
		uint32_t passIndex = 0;
	};

	static_assert(sizeof(FfxShadowsPreparePushConstants) == 24);
	static_assert(offsetof(FfxShadowsTilePushConstants, projectionInverse) == 48);
	static_assert(offsetof(FfxShadowsTilePushConstants, reprojectionMatrix) == 112);
	static_assert(offsetof(FfxShadowsTilePushConstants, viewProjectionInverse) == 176);
	static_assert(sizeof(FfxShadowsTilePushConstants) == 240);
	static_assert(offsetof(FfxShadowsFilterPushConstants, invBufferDimensions) == 64);
	static_assert(offsetof(FfxShadowsFilterPushConstants, bufferDimensions) == 80);
	static_assert(offsetof(FfxShadowsFilterPushConstants, passIndex) == 92);
	static_assert(sizeof(FfxShadowsFilterPushConstants) == 96);

	class FfxShadowDenoiser final
	{
	public:
		static void Execute(
			RenderPassContext& ctx,
			const FfxShadowDenoiserResources& resources,
			bool stochasticInput,
			bool resetHistory);
		static void CopyInputToOutput(RenderPassContext& ctx, const FfxShadowDenoiserResources& resources);

		[[nodiscard]] static std::pair<uint32_t, uint32_t> ComputePrepareDispatchGroups(uint32_t width, uint32_t height);
		[[nodiscard]] static std::pair<uint32_t, uint32_t> ComputeFilterDispatchGroups(uint32_t width, uint32_t height);
	};
}
