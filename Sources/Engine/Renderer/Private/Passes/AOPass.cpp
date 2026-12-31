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

#include "AOPass.hpp"

#include <RenderingDevice/RenderingDevice.hpp>
#include <ResourceManager/ResourceManager.hpp>
#include <ResourceManager/ResourceManager_Types.hpp>
#include <array>

namespace BetterThanNothing
{
	EAOMode AOPass::ResolveEffectiveMode(const EAOMode requested, const bool rayQuerySupported, const bool hasTlas)
	{
		if (requested == EAOMode::Off)
			return EAOMode::Off;
		if (requested == EAOMode::RTAO && rayQuerySupported && hasTlas)
			return EAOMode::RTAO;
		return EAOMode::GTAO;
	}

	std::pair<uint32_t, uint32_t> AOPass::ComputeDispatchGroups(const uint32_t width, const uint32_t height)
	{
		return {(width + 7u) / 8u, (height + 7u) / 8u};
	}

	void AOPass::Execute(RenderPassContext& ctx)
	{
		const auto& settings = RenderSettings::Get();
		if (!ctx.renderingDevice || !ctx.resourceManager || !ctx.aoRaw.IsValid() || !ctx.aoDenoised.IsValid() ||
			!ctx.aoDenoiser.input.IsValid() || !ctx.aoDenoiser.output.IsValid() || !ctx.aoDenoiser.history.IsValid() ||
			!ctx.aoDenoiser.temporalDescriptorSet.IsValid())
		{
			m_lastMode = EAOMode::Off;
			return;
		}
		for (uint32_t i = 0; i < 2; ++i)
		{
			if (!ctx.aoDenoiser.scratch[i].IsValid())
			{
				m_lastMode = EAOMode::Off;
				return;
			}
		}
		for (const Handle& set : ctx.aoDenoiser.filterDescriptorSets)
		{
			if (!set.IsValid())
			{
				m_lastMode = EAOMode::Off;
				return;
			}
		}

		const EAOMode effectiveMode = ResolveEffectiveMode(settings.aoMode, ctx.renderingDevice->IsRayQuerySupported(), ctx.topLevelAS.IsValid());
		if (effectiveMode == EAOMode::Off)
		{
			m_lastMode = EAOMode::Off;
			return;
		}

		const auto [groupX, groupY] = ComputeDispatchGroups(ctx.viewportWidth, ctx.viewportHeight);
		if (groupX == 0 || groupY == 0)
		{
			m_lastMode = EAOMode::Off;
			return;
		}

		RenderingDevice* renderingDevice = ctx.renderingDevice;
		renderingDevice->TransitionTexture(ctx.depthTarget, ImageLayout::ShaderReadOnly);
		renderingDevice->TransitionTexture(ctx.gbufferNormal, ImageLayout::ShaderReadOnly);
		renderingDevice->TransitionTexture(ctx.gbufferMaterial, ImageLayout::ShaderReadOnly);
		renderingDevice->TransitionTexture(ctx.aoRaw, ImageLayout::General);

		AOPushConstants pc{};
		pc.aoRadius = settings.aoRadius;
		pc.aoStrength = settings.aoStrength;
		pc.frameIndex = ctx.temporalFrameIndex;

		if (effectiveMode == EAOMode::RTAO)
		{
			renderingDevice->UpdateDescriptorAccelerationStructure(ctx.rtaoDescriptorSet, 2, ctx.topLevelAS);
			const PipelineResourceCache* pipeline = ctx.resourceManager->GetPipelineData("AO::RTAO");
			renderingDevice->BindComputePipeline(pipeline->pipeline);
			const std::array<Handle, 2> sets = {ctx.globalDescriptorSet, ctx.rtaoDescriptorSet};
			renderingDevice->BindComputeDescriptorSets("AO::RTAO", 0, sets, ctx.GetGlobalDynamicOffsets());
			renderingDevice->PushComputeConstants("AO::RTAO", &pc, sizeof(pc));
		}
		else
		{
			const PipelineResourceCache* pipeline = ctx.resourceManager->GetPipelineData("AO::GTAO");
			renderingDevice->BindComputePipeline(pipeline->pipeline);
			const std::array<Handle, 2> sets = {ctx.globalDescriptorSet, ctx.gtaoDescriptorSet};
			renderingDevice->BindComputeDescriptorSets("AO::GTAO", 0, sets, ctx.GetGlobalDynamicOffsets());
			renderingDevice->PushComputeConstants("AO::GTAO", &pc, sizeof(pc));
		}

		renderingDevice->Dispatch(groupX, groupY, 1);
		renderingDevice->ComputeBarrier();

		// Continuous spatio-temporal denoiser (adapted from
		// origin/test/full-pass AmbientOcclusionPass): raw AO stays continuous
		// instead of being converted to a Bernoulli sample, and the filter
		// propagates mean+variance through RG16F targets.
		const bool resetHistory = (m_lastMode != effectiveMode) || ctx.resetShadowHistory || ctx.temporalFrameIndex == 0u;
		m_lastMode = effectiveMode;

		const PipelineResourceCache* denoisePipeline = ctx.resourceManager->GetPipelineData("AO::Denoise");
		renderingDevice->BindComputePipeline(denoisePipeline->pipeline);

		// Stage 1 (stepSize == 0): 5x5 spatial moments + temporal reprojection
		// with neighborhood clamping, written to scratch[0].
		renderingDevice->TransitionTexture(ctx.aoRaw, ImageLayout::ShaderReadOnly);
		renderingDevice->TransitionTexture(ctx.aoDenoiser.history, ImageLayout::ShaderReadOnly);
		renderingDevice->TransitionTexture(ctx.prevDepthTarget, ImageLayout::ShaderReadOnly);
		renderingDevice->TransitionTexture(ctx.prevNormalTarget, ImageLayout::ShaderReadOnly);
		renderingDevice->TransitionTexture(ctx.gbufferMotion, ImageLayout::ShaderReadOnly);
		renderingDevice->TransitionTexture(ctx.aoDenoiser.scratch[0], ImageLayout::General);
		{
			const std::array<Handle, 2> sets = {ctx.globalDescriptorSet, ctx.aoDenoiser.temporalDescriptorSet};
			renderingDevice->BindComputeDescriptorSets("AO::Denoise", 0, sets, ctx.GetGlobalDynamicOffsets());

			AODenoisePushConstants denoisePc{};
			denoisePc.stepSize = 0;
			denoisePc.historyValid = resetHistory ? 0u : 1u;
			renderingDevice->PushComputeConstants("AO::Denoise", &denoisePc, sizeof(denoisePc));
			renderingDevice->Dispatch(groupX, groupY, 1);
			renderingDevice->ComputeBarrier();
		}

		// Stage 2 (stepSize 1/2/4): variance-guided A-Trous ping-pong between
		// the scratch targets, ending in the final denoised output.
		static constexpr std::array<int32_t, 3> kStepSizes = {1, 2, 4};
		const std::array<Handle, 3>			 srcTargets = {ctx.aoDenoiser.scratch[0], ctx.aoDenoiser.scratch[1], ctx.aoDenoiser.scratch[0]};
		const std::array<Handle, 3>			 dstTargets = {ctx.aoDenoiser.scratch[1], ctx.aoDenoiser.scratch[0], ctx.aoDenoiser.output};

		for (uint32_t passIdx = 0; passIdx < 3; ++passIdx)
		{
			renderingDevice->TransitionTexture(srcTargets[passIdx], ImageLayout::ShaderReadOnly);
			renderingDevice->TransitionTexture(dstTargets[passIdx], ImageLayout::General);

			const std::array<Handle, 2> sets = {ctx.globalDescriptorSet, ctx.aoDenoiser.filterDescriptorSets[passIdx]};
			renderingDevice->BindComputeDescriptorSets("AO::Denoise", 0, sets, ctx.GetGlobalDynamicOffsets());

			AODenoisePushConstants denoisePc{};
			denoisePc.stepSize = kStepSizes[passIdx];
			renderingDevice->PushComputeConstants("AO::Denoise", &denoisePc, sizeof(denoisePc));
			renderingDevice->Dispatch(groupX, groupY, 1);
			renderingDevice->ComputeBarrier();

			// Snapshot the temporal history after the first A-Trous pass for
			// crisp yet low-variance temporal feedback on the next frame.
			if (passIdx == 0)
				renderingDevice->CopyTexture(ctx.aoDenoiser.scratch[1], ctx.aoDenoiser.history);
		}

		renderingDevice->TransitionTexture(ctx.aoDenoiser.output, ImageLayout::ShaderReadOnly);
	}
}
