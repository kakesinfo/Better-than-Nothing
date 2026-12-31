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

#include "WaterRefractionPass.hpp"

#include <RenderingDevice/RenderPassDescription.hpp>
#include <RenderingDevice/RenderingDevice.hpp>

namespace BetterThanNothing
{
	void WaterRefractionPass::Execute(RenderPassContext& ctx)
	{
		if (!ShouldExecuteWaterOffscreenView(ctx.waterRefractionEnabled, ctx.waterStream, ctx.waterRefractionStream) ||
			!ctx.waterRefractionTargets.IsValid() ||
			!ctx.waterRefractionGlobalDescriptorSet.IsValid() || !ctx.waterRefractionDeferredDescriptorSet.IsValid())
		{
			return;
		}

		RenderingDevice* renderingDevice = ctx.renderingDevice;

		// Deferred lighting leaves background pixels untouched. Clear them to
		// black explicitly: no above-water sky may leak into this target.
		ColorAttachmentDesc clearAttachment{};
		clearAttachment.target = ctx.waterRefractionTargets.color;
		clearAttachment.loadOp = LoadOp::Clear;
		clearAttachment.storeOp = StoreOp::Store;
		clearAttachment.clearColor = {0.0f, 0.0f, 0.0f, 1.0f};
		RenderPassDescriptor clearDesc{};
		clearDesc.colorAttachments = {clearAttachment};
		clearDesc.width = ctx.waterRefractionTargets.width;
		clearDesc.height = ctx.waterRefractionTargets.height;
		renderingDevice->BeginRenderPass(clearDesc);
		renderingDevice->EndRenderPass();

		RenderPassContext refraction = ctx;
		refraction.viewportWidth = ctx.waterRefractionTargets.width;
		refraction.viewportHeight = ctx.waterRefractionTargets.height;
		refraction.useMsaa = false;
		refraction.colorTarget = {};
		refraction.hdrColor = ctx.waterRefractionTargets.color;
		refraction.depthTarget = ctx.waterRefractionTargets.depth;
		refraction.gbufferAlbedo = ctx.waterRefractionTargets.gbufferAlbedo;
		refraction.gbufferNormal = ctx.waterRefractionTargets.gbufferNormal;
		refraction.gbufferMaterial = ctx.waterRefractionTargets.gbufferMaterial;
		refraction.gbufferMotion = ctx.waterRefractionTargets.gbufferMotion;
		refraction.gbufferEmissive = ctx.waterRefractionTargets.gbufferEmissive;
		refraction.prevDepthTarget = {};
		refraction.prevNormalTarget = {};
		// Defensive (review nit): no sky/cloud pass runs in the refraction
		// context today, but invalidate the inherited cloud/froxel handles so
		// a future pass added here cannot touch the main view's targets.
		refraction.cloudRaymarchDescriptorSet = {};
		refraction.cloudReprojectDescriptorSet = {};
		refraction.cloudCompositeDescriptorSet = {};
		refraction.apFroxelDescriptorSet = {};
		refraction.cloudShadowMapDescriptorSet = {};
		refraction.globalDescriptorSet = ctx.waterRefractionGlobalDescriptorSet;
		refraction.deferredLightingDescriptorSet = ctx.waterRefractionDeferredDescriptorSet;
		refraction.opaqueStream = ctx.waterRefractionStream;
		refraction.transparentStream = ctx.waterRefractionTransparentStream;
		refraction.waterStream = nullptr;
		refraction.waterReflectionStream = nullptr;
		refraction.waterRefractionStream = nullptr;
		refraction.waterRefractionTransparentStream = nullptr;
		refraction.waterReflectionEnabled = false;
		refraction.waterRefractionEnabled = false;
		refraction.grassIndirectEnabled = false; // Grass only grows above water; planar reflection keeps GPU grass enabled.
		refraction.resetShadowHistory = true;
		refraction.skipAtmosphereLutUpdates = true;
		refraction.lightTilingEnabled = false; // brute-force lights; tile lists are main-view only
		refraction.lightTileCountX = (refraction.viewportWidth + 15u) / 16u;
		refraction.lightTileCountY = (refraction.viewportHeight + 15u) / 16u;

		m_gbufferPass.Execute(refraction);
		m_deferredPass.Execute(refraction);
		m_transparentPass.Execute(refraction);

		// Main deferred lighting rebuilds the shared tile-light lists next.
		renderingDevice->ComputeBarrier();
		renderingDevice->TransitionTexture(ctx.waterRefractionTargets.color, ImageLayout::ShaderReadOnly);
		renderingDevice->TransitionTexture(ctx.waterRefractionTargets.depth, ImageLayout::ShaderReadOnly);
	}
}
