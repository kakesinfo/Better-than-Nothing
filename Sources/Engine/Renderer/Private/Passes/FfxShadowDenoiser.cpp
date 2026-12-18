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

#include "FfxShadowDenoiser.hpp"

#include <RenderingDevice/RenderingDevice.hpp>
#include <ResourceManager/ResourceManager.hpp>
#include <ResourceManager/ResourceManager_Types.hpp>
#include <array>

namespace BetterThanNothing
{
	namespace
	{
		constexpr const char* kPreparePipeline = "FfxShadows::Prepare";
		constexpr const char* kTilePipeline = "FfxShadows::TileClassification";
		constexpr const char* kFilterPipeline = "FfxShadows::Filter";

		Matrix4 MakeVulkanToFfxClipSpace()
		{
			// AMD evaluates NDC as (2 * uv - 1) * (1, -1), while this
			// renderer's Vulkan projection already flips Y. Right-multiplying
			// by this diagonal converts AMD's input back to the engine's NDC.
			return Matrix4(
				1.0f, 0.0f, 0.0f, 0.0f,
				0.0f, -1.0f, 0.0f, 0.0f,
				0.0f, 0.0f, 1.0f, 0.0f,
				0.0f, 0.0f, 0.0f, 1.0f);
		}

		bool HasValidResources(const RenderPassContext& ctx, const FfxShadowDenoiserResources& resources)
		{
			if (!ctx.renderingDevice || !ctx.resourceManager || !resources.input.IsValid() || !resources.output.IsValid() ||
				!resources.tileMaskBuffer.IsValid() || !resources.tileMetaBuffer.IsValid() ||
				!resources.prepareDescriptorSet.IsValid() || !ctx.depthTarget.IsValid() ||
				!ctx.prevDepthTarget.IsValid() || !ctx.gbufferNormal.IsValid() || !ctx.gbufferMotion.IsValid())
				return false;

			for (uint32_t i = 0; i < 2; ++i)
			{
				if (!resources.scratch[i].IsValid() || !resources.moments[i].IsValid() || !resources.classifyDescriptorSets[i].IsValid())
					return false;
			}
			for (const Handle& set : resources.filterDescriptorSets)
			{
				if (!set.IsValid())
					return false;
			}
			return ctx.viewportWidth > 0 && ctx.viewportHeight > 0;
		}
	}

	std::pair<uint32_t, uint32_t> FfxShadowDenoiser::ComputePrepareDispatchGroups(const uint32_t width, const uint32_t height)
	{
		// Each 8x4 workgroup prepares a 4x4 array of 8x4 tiles, as in the
		// official AMD dispatch. This avoids 16x redundant workgroup launches.
		return {(width + 31u) / 32u, (height + 15u) / 16u};
	}

	std::pair<uint32_t, uint32_t> FfxShadowDenoiser::ComputeFilterDispatchGroups(const uint32_t width, const uint32_t height)
	{
		return {(width + 7u) / 8u, (height + 7u) / 8u};
	}

	void FfxShadowDenoiser::CopyInputToOutput(RenderPassContext& ctx, const FfxShadowDenoiserResources& resources)
	{
		if (!HasValidResources(ctx, resources))
			return;

		RenderingDevice* device = ctx.renderingDevice;
		device->TransitionTexture(resources.input, ImageLayout::ShaderReadOnly);
		device->TransitionTexture(resources.output, ImageLayout::General);
		// This dispatch shares the prepare descriptor set, whose shader declares
		// every storage image even though the copy branch only writes the output.
		for (uint32_t i = 0; i < 2; ++i)
		{
			device->TransitionTexture(resources.scratch[i], ImageLayout::General);
			device->TransitionTexture(resources.moments[i], ImageLayout::General);
		}

		const PipelineResourceCache* pipeline = ctx.resourceManager->GetPipelineData(kPreparePipeline);
		device->BindComputePipeline(pipeline->pipeline);
		const std::array<Handle, 1> sets = {resources.prepareDescriptorSet};
		device->BindComputeDescriptorSets(kPreparePipeline, 0, sets);

		FfxShadowsPreparePushConstants pc{};
		pc.bufferDimensions[0] = ctx.viewportWidth;
		pc.bufferDimensions[1] = ctx.viewportHeight;
		pc.frameIndex = ctx.temporalFrameIndex;
		pc.copyInputToOutput = 1u;
		device->PushComputeConstants(kPreparePipeline, &pc, sizeof(pc));

		const auto [groupX, groupY] = ComputePrepareDispatchGroups(ctx.viewportWidth, ctx.viewportHeight);
		device->Dispatch(groupX, groupY, 1);
		device->ComputeBarrier();
		device->TransitionTexture(resources.output, ImageLayout::ShaderReadOnly);
	}

	void FfxShadowDenoiser::Execute(
		RenderPassContext& ctx,
		const FfxShadowDenoiserResources& resources,
		const bool stochasticInput,
		const bool resetHistory)
	{
		if (!HasValidResources(ctx, resources))
			return;

		RenderingDevice* device = ctx.renderingDevice;
		const uint32_t parity = ctx.temporalFrameIndex & 1u;
		const bool reset = resetHistory || ctx.resetShadowHistory || ctx.temporalFrameIndex == 0u;
		const Matrix4 clipConversion = MakeVulkanToFfxClipSpace();

		device->TransitionTexture(resources.input, ImageLayout::ShaderReadOnly);
		device->TransitionTexture(ctx.depthTarget, ImageLayout::ShaderReadOnly);
		device->TransitionTexture(ctx.prevDepthTarget, ImageLayout::ShaderReadOnly);
		device->TransitionTexture(ctx.gbufferNormal, ImageLayout::ShaderReadOnly);
		device->TransitionTexture(ctx.gbufferMotion, ImageLayout::ShaderReadOnly);
		// The prepare descriptor set declares the output binding even when the
		// copy branch is disabled, so it must be transitioned before that dispatch.
		device->TransitionTexture(resources.output, ImageLayout::General);
		for (uint32_t i = 0; i < 2; ++i)
		{
			device->TransitionTexture(resources.scratch[i], ImageLayout::General);
			device->TransitionTexture(resources.moments[i], ImageLayout::General);
		}

		// 1. Pack the input into AMD's 8x4 lit-pixel bitmasks. On reset this
		// also clears both scratch images and both temporal-moments images.
		{
			const PipelineResourceCache* pipeline = ctx.resourceManager->GetPipelineData(kPreparePipeline);
			device->BindComputePipeline(pipeline->pipeline);
			const std::array<Handle, 1> sets = {resources.prepareDescriptorSet};
			device->BindComputeDescriptorSets(kPreparePipeline, 0, sets);

			FfxShadowsPreparePushConstants pc{};
			pc.bufferDimensions[0] = ctx.viewportWidth;
			pc.bufferDimensions[1] = ctx.viewportHeight;
			pc.frameIndex = ctx.temporalFrameIndex;
			pc.stochasticInput = stochasticInput ? 1u : 0u;
			pc.resetHistory = reset ? 1u : 0u;
			device->PushComputeConstants(kPreparePipeline, &pc, sizeof(pc));

			const auto [groupX, groupY] = ComputePrepareDispatchGroups(ctx.viewportWidth, ctx.viewportHeight);
			device->Dispatch(groupX, groupY, 1);
			device->ComputeBarrier();
		}

		// 2. Official AMD tile classification, neighborhood clamping and
		// temporal reprojection. scratch1 is AMD's history input and scratch0
		// is the reprojection result consumed by filter pass 0.
		device->TransitionTexture(resources.scratch[1], ImageLayout::ShaderReadOnly);
		device->TransitionTexture(resources.scratch[0], ImageLayout::General);
		device->TransitionTexture(resources.moments[parity], ImageLayout::ShaderReadOnly);
		device->TransitionTexture(resources.moments[1u - parity], ImageLayout::General);
		{
			const PipelineResourceCache* pipeline = ctx.resourceManager->GetPipelineData(kTilePipeline);
			device->BindComputePipeline(pipeline->pipeline);
			const std::array<Handle, 1> sets = {resources.classifyDescriptorSets[parity]};
			device->BindComputeDescriptorSets(kTilePipeline, 0, sets);

			FfxShadowsTilePushConstants pc{};
			pc.eye[0] = ctx.cameraPosition.GetX();
			pc.eye[1] = ctx.cameraPosition.GetY();
			pc.eye[2] = ctx.cameraPosition.GetZ();
			pc.firstFrame = reset ? 1 : 0;
			pc.bufferDimensions[0] = static_cast<int32_t>(ctx.viewportWidth);
			pc.bufferDimensions[1] = static_cast<int32_t>(ctx.viewportHeight);
			pc.invBufferDimensions[0] = 1.0f / static_cast<float>(ctx.viewportWidth);
			pc.invBufferDimensions[1] = 1.0f / static_cast<float>(ctx.viewportHeight);
			pc.projectionInverse = ctx.inverseProjection * clipConversion;
			pc.reprojectionMatrix = ctx.projection * ctx.previousView * ctx.inverseViewProj * clipConversion;
			pc.viewProjectionInverse = ctx.inverseViewProj * clipConversion;
			device->PushComputeConstants(kTilePipeline, &pc, sizeof(pc));

			const auto [groupX, groupY] = ComputeFilterDispatchGroups(ctx.viewportWidth, ctx.viewportHeight);
			device->Dispatch(groupX, groupY, 1);
			device->ComputeBarrier();
		}

		// 3. Official AMD spatial filters with step sizes 1, 2 and 4.
		const std::array<Handle, 3> filterInputs = {resources.scratch[0], resources.scratch[1], resources.scratch[0]};
		const std::array<Handle, 3> filterOutputs = {resources.scratch[1], resources.scratch[0], resources.output};
		const PipelineResourceCache* filterPipeline = ctx.resourceManager->GetPipelineData(kFilterPipeline);
		device->BindComputePipeline(filterPipeline->pipeline);

		for (uint32_t passIndex = 0; passIndex < 3; ++passIndex)
		{
			device->TransitionTexture(filterInputs[passIndex], ImageLayout::ShaderReadOnly);
			device->TransitionTexture(filterOutputs[passIndex], ImageLayout::General);
			const std::array<Handle, 1> sets = {resources.filterDescriptorSets[passIndex]};
			device->BindComputeDescriptorSets(kFilterPipeline, 0, sets);

			FfxShadowsFilterPushConstants pc{};
			pc.projectionInverse = ctx.inverseProjection * clipConversion;
			pc.invBufferDimensions[0] = 1.0f / static_cast<float>(ctx.viewportWidth);
			pc.invBufferDimensions[1] = 1.0f / static_cast<float>(ctx.viewportHeight);
			pc.bufferDimensions[0] = static_cast<int32_t>(ctx.viewportWidth);
			pc.bufferDimensions[1] = static_cast<int32_t>(ctx.viewportHeight);
			pc.passIndex = passIndex;
			device->PushComputeConstants(kFilterPipeline, &pc, sizeof(pc));

			const auto [groupX, groupY] = ComputeFilterDispatchGroups(ctx.viewportWidth, ctx.viewportHeight);
			device->Dispatch(groupX, groupY, 1);
			device->ComputeBarrier();
		}

		device->TransitionTexture(resources.output, ImageLayout::ShaderReadOnly);
	}
}
