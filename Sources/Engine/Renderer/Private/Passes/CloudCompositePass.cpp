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
		if (!ctx.hdrColor.IsValid() || !ctx.cloudTarget.IsValid() || !ctx.cloudCompositeDescriptorSet.IsValid())
			return;

		// Offscreen water contexts carry no cloud target and skip entirely;
		// the shader also early-outs when the VolumetricCloudsEnabled flag is
		// cleared (water reflection/refraction strip it). The CPU gate mirrors
		// the shader early-out conditions (debug view, coverage) so we don't pay
		// full-screen dispatches that would only early-out per pixel.
		const auto& settings = RenderSettings::Get();
		if (!settings.enableClouds || settings.debugView != EDebugViewMode::Final || settings.cloudCoverage <= 0.01f)
			return;

		RenderingDevice* renderingDevice = ctx.renderingDevice;

		// DeferredLightingPass dispatches without a trailing barrier. The hdrColor
		// transition below also emits a GENERAL->GENERAL barrier with compute
		// read/write masks, but keep this explicit full compute barrier as defense
		// against future layout-tracking changes (intentional redundancy).
		renderingDevice->ComputeBarrier();
		renderingDevice->TransitionTexture(ctx.cloudTarget, ImageLayout::ShaderReadOnly);
		renderingDevice->TransitionTexture(ctx.hdrColor, ImageLayout::General);

		const PipelineResourceCache* pipeline = ctx.resourceManager->GetPipelineData("Clouds::Composite");
		if (!pipeline)
			return;

		renderingDevice->BindComputePipeline(pipeline->pipeline);
		const std::array<Handle, 2> sets = {ctx.globalDescriptorSet, ctx.cloudCompositeDescriptorSet};
		renderingDevice->BindComputeDescriptorSets("Clouds::Composite", 0, sets);

		const uint32_t groupX = (ctx.viewportWidth + 7u) / 8u;
		const uint32_t groupY = (ctx.viewportHeight + 7u) / 8u;
		if (groupX > 0u && groupY > 0u)
		{
			renderingDevice->Dispatch(groupX, groupY, 1u);
			renderingDevice->ComputeBarrier();
		}
	}
}
