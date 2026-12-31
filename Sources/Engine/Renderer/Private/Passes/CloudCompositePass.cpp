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

#include "CloudCompositePass.hpp"

#include <Renderer/RenderSettings.hpp>
#include <RenderingDevice/RenderingDevice.hpp>
#include <ResourceManager/ResourceManager.hpp>
#include <ResourceManager/ResourceManager_Types.hpp>
#include <array>

namespace BetterThanNothing
{
	void CloudCompositePass::Execute(RenderPassContext& ctx)
	{
		if (!ctx.hdrColor.IsValid() || !ctx.cloudCompositeDescriptorSet.IsValid())
			return;

		const auto& settings = RenderSettings::Get();
		const bool	cloudDebugView = settings.debugView == EDebugViewMode::CloudDensity ||
									 settings.debugView == EDebugViewMode::CloudStepCount ||
									 settings.debugView == EDebugViewMode::CloudWeatherMap ||
									 settings.debugView == EDebugViewMode::CloudTileCostHeatmap;
		if (!settings.enableClouds || (settings.debugView != EDebugViewMode::Final && !cloudDebugView) || settings.cloudCoverage <= 0.01f)
			return;

		RenderingDevice* renderingDevice = ctx.renderingDevice;

		renderingDevice->ComputeBarrier();
		if (ctx.cloudHistoryWrite.IsValid())
			renderingDevice->TransitionTexture(ctx.cloudHistoryWrite, ImageLayout::ShaderReadOnly);
		if (ctx.cloudHistoryDepthWrite.IsValid())
			renderingDevice->TransitionTexture(ctx.cloudHistoryDepthWrite, ImageLayout::ShaderReadOnly);
		if (ctx.depthTarget.IsValid())
			renderingDevice->TransitionTexture(ctx.depthTarget, ImageLayout::ShaderReadOnly);
		if (ctx.apFroxelWrite.IsValid())
			renderingDevice->TransitionTexture(ctx.apFroxelWrite, ImageLayout::ShaderReadOnly);
		if (ctx.cloudShadowMap.IsValid())
			renderingDevice->TransitionTexture(ctx.cloudShadowMap, ImageLayout::ShaderReadOnly);
		renderingDevice->TransitionTexture(ctx.hdrColor, ImageLayout::General);
		if (ctx.gbufferMotion.IsValid())
			renderingDevice->TransitionTexture(ctx.gbufferMotion, ImageLayout::General);

		const PipelineResourceCache* pipeline = ctx.resourceManager->GetPipelineData("Clouds::Composite");
		if (!pipeline)
			return;

		renderingDevice->BindComputePipeline(pipeline->pipeline);
		const std::array<Handle, 2> sets = {ctx.globalDescriptorSet, ctx.cloudCompositeDescriptorSet};
		renderingDevice->BindComputeDescriptorSets("Clouds::Composite", 0, sets, ctx.GetGlobalDynamicOffsets());

		const uint32_t groupX = (ctx.viewportWidth + 7u) / 8u;
		const uint32_t groupY = (ctx.viewportHeight + 7u) / 8u;
		if (groupX > 0u && groupY > 0u)
		{
			renderingDevice->Dispatch(groupX, groupY, 1u);
			renderingDevice->ComputeBarrier();
		}
	}
}
