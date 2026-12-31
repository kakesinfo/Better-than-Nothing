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

#include "DeferredLightingPass.hpp"

#include <Renderer/RenderSettings.hpp>
#include <RenderingDevice/RenderingDevice.hpp>
#include <ResourceManager/ResourceManager.hpp>
#include <ResourceManager/ResourceManager_Types.hpp>
#include <array>

namespace BetterThanNothing
{
	void DeferredLightingPass::Execute(RenderPassContext& ctx)
	{
		if (!ctx.hdrColor.IsValid() || !ctx.deferredLightingDescriptorSet.IsValid())
			return;

		RenderingDevice* renderingDevice = ctx.renderingDevice;

		// Bind the TLAS for opt-in per-light RT shadow rays (binding 17).
		// Always written: VK_NULL_HANDLE when the feature is off or the TLAS is
		// invalid, so validation layers see a written descriptor. The shader
		// gates tracing behind the RTLightShadowsEnabled flag and never
		// dereferences the null binding.
		if (renderingDevice->IsRayQuerySupported())
		{
			const auto& settings = RenderSettings::Get();
			const Handle tlasHandle = (settings.enableRTLightShadows && ctx.topLevelAS.IsValid()) ? ctx.topLevelAS : Handle{};
			renderingDevice->UpdateDescriptorAccelerationStructure(ctx.deferredLightingDescriptorSet, 17, tlasHandle);
		}

		renderingDevice->TransitionTexture(ctx.gbufferAlbedo, ImageLayout::ShaderReadOnly);
		renderingDevice->TransitionTexture(ctx.gbufferNormal, ImageLayout::ShaderReadOnly);
		renderingDevice->TransitionTexture(ctx.gbufferMaterial, ImageLayout::ShaderReadOnly);
		renderingDevice->TransitionTexture(ctx.gbufferMotion, ImageLayout::ShaderReadOnly);
		if (ctx.gbufferEmissive.IsValid())
			renderingDevice->TransitionTexture(ctx.gbufferEmissive, ImageLayout::ShaderReadOnly);
		renderingDevice->TransitionTexture(ctx.depthTarget, ImageLayout::ShaderReadOnly);
		if (ctx.rtShadowDenoiser.output.IsValid())
			renderingDevice->TransitionTexture(ctx.rtShadowDenoiser.output, ImageLayout::ShaderReadOnly);
		if (ctx.sssOutput.IsValid())
			renderingDevice->TransitionTexture(ctx.sssOutput, ImageLayout::ShaderReadOnly);
		if (ctx.aoDenoised.IsValid())
			renderingDevice->TransitionTexture(ctx.aoDenoised, ImageLayout::ShaderReadOnly);
		if (ctx.transmittanceLUT.IsValid())
			renderingDevice->TransitionTexture(ctx.transmittanceLUT, ImageLayout::ShaderReadOnly);
		if (ctx.multiScatteringLUT.IsValid())
			renderingDevice->TransitionTexture(ctx.multiScatteringLUT, ImageLayout::ShaderReadOnly);
		if (ctx.irradianceLUT.IsValid())
			renderingDevice->TransitionTexture(ctx.irradianceLUT, ImageLayout::ShaderReadOnly);
		if (ctx.prefilteredEnvLUT.IsValid())
			renderingDevice->TransitionTexture(ctx.prefilteredEnvLUT, ImageLayout::ShaderReadOnly);
		if (ctx.brdfLUT.IsValid())
			renderingDevice->TransitionTexture(ctx.brdfLUT, ImageLayout::ShaderReadOnly);
		if (ctx.apFroxelWrite.IsValid())
			renderingDevice->TransitionTexture(ctx.apFroxelWrite, ImageLayout::ShaderReadOnly);
		if (ctx.cloudShadowMap.IsValid())
			renderingDevice->TransitionTexture(ctx.cloudShadowMap, ImageLayout::ShaderReadOnly);
		renderingDevice->TransitionTexture(ctx.hdrColor, ImageLayout::General);

		const std::array<Handle, 2> sets = {ctx.globalDescriptorSet, ctx.deferredLightingDescriptorSet};

		// Light tiling: clear the per-tile counts, cull the lights into per-tile
		// lists, then make the lists visible to the lighting dispatch.
		if (ctx.lightTilingEnabled && ctx.tileLightCountBuffer.IsValid() && ctx.lightTileCountX > 0 && ctx.lightTileCountY > 0)
		{
			const PipelineResourceCache* cullPipeline = ctx.resourceManager->GetPipelineData("Deferred::LightCull");
			if (cullPipeline)
			{
				const uint32_t tileCount = ctx.lightTileCountX * ctx.lightTileCountY;
				m_zeroedTileCounts.assign(tileCount, 0u);
				renderingDevice->CopyDataToBuffer(ctx.tileLightCountBuffer, m_zeroedTileCounts.data(), tileCount * sizeof(uint32_t));

				renderingDevice->BindComputePipeline(cullPipeline->pipeline);
				renderingDevice->BindComputeDescriptorSets("DeferredLighting", 0, sets, ctx.GetGlobalDynamicOffsets());
				renderingDevice->Dispatch(ctx.lightTileCountX, ctx.lightTileCountY, 1);
				renderingDevice->ComputeBarrier();
			}
		}

		const PipelineResourceCache* pipeline = ctx.resourceManager->GetPipelineData("Deferred::Lighting");
		renderingDevice->BindComputePipeline(pipeline->pipeline);

		renderingDevice->BindComputeDescriptorSets("DeferredLighting", 0, sets, ctx.GetGlobalDynamicOffsets());

		const uint32_t groupX = (ctx.viewportWidth + 7) / 8;
		const uint32_t groupY = (ctx.viewportHeight + 7) / 8;
		renderingDevice->Dispatch(groupX, groupY, 1);
	}
}
