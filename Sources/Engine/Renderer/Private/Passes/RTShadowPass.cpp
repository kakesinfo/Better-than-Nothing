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

#include "RTShadowPass.hpp"

#include "FfxShadowDenoiser.hpp"
#include <Renderer/RenderSettings.hpp>
#include <RenderingDevice/RenderingDevice.hpp>
#include <ResourceManager/ResourceManager.hpp>
#include <ResourceManager/ResourceManager_Types.hpp>
#include <array>

namespace BetterThanNothing
{
	std::pair<uint32_t, uint32_t> RTShadowPass::ComputeDispatchGroups(const uint32_t width, const uint32_t height)
	{
		return {(width + 7u) / 8u, (height + 3u) / 4u};
	}

	void RTShadowPass::Execute(RenderPassContext& ctx)
	{
		const auto& settings = RenderSettings::Get();
		const bool active = settings.enableRTShadows && ctx.renderingDevice && ctx.renderingDevice->IsRayQuerySupported() && ctx.topLevelAS.IsValid();
		auto& resources = ctx.rtShadowDenoiser;
		if (!active || !resources.input.IsValid() || !resources.output.IsValid() || !ctx.rtShadowTraceDescriptorSet.IsValid())
		{
			m_wasActive = false;
			return;
		}

		RenderingDevice* device = ctx.renderingDevice;
		device->UpdateDescriptorAccelerationStructure(ctx.rtShadowTraceDescriptorSet, 2, ctx.topLevelAS);
		device->TransitionTexture(ctx.depthTarget, ImageLayout::ShaderReadOnly);
		device->TransitionTexture(ctx.gbufferNormal, ImageLayout::ShaderReadOnly);
		device->TransitionTexture(resources.input, ImageLayout::General);

		// Hardware ray-query trace. The official AMD denoiser chain consumes
		// this signal in FfxShadowDenoiser::Execute below.
		const PipelineResourceCache* tracePipeline = ctx.resourceManager->GetPipelineData("RTShadow::Trace");
		device->BindComputePipeline(tracePipeline->pipeline);
		const std::array<Handle, 2> sets = {ctx.globalDescriptorSet, ctx.rtShadowTraceDescriptorSet};
		device->BindComputeDescriptorSets("RTShadow::Trace", 0, sets, ctx.GetGlobalDynamicOffsets());

		RTShadowPushConstants pc{};
		pc.sunAngularRadius = settings.sunAngularRadius;
		pc.frameIndex = ctx.temporalFrameIndex;
		pc.enableRTShadows = 1u;
		device->PushComputeConstants("RTShadow::Trace", &pc, sizeof(pc));

		const auto [groupX, groupY] = ComputeDispatchGroups(ctx.viewportWidth, ctx.viewportHeight);
		if (groupX == 0 || groupY == 0)
		{
			m_wasActive = false;
			return;
		}
		device->Dispatch(groupX, groupY, 1);
		device->ComputeBarrier();

		const bool reset = !m_wasActive;
		m_wasActive = true;
		FfxShadowDenoiser::Execute(ctx, resources, false, reset);
	}
}
