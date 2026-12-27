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

#include "WaterPass.hpp"

#include <Common/RenderSettings.hpp>
#include <RenderingDevice/RenderPassDescription.hpp>
#include <RenderingDevice/RenderingDevice.hpp>
#include <ResourceManager/ResourceManager.hpp>
#include <ResourceManager/ResourceManager_Types.hpp>
#include <array>

namespace BetterThanNothing
{
	bool WaterPass::ShouldExecute(const DrawStream* waterStream, const Handle& hdrColor, const Handle& waterSceneColorCopy, const Handle& waterDepthCopy) noexcept
	{
		return waterStream != nullptr && !waterStream->Empty() && hdrColor.IsValid() && waterSceneColorCopy.IsValid() && waterDepthCopy.IsValid();
	}

	void WaterPass::Execute(RenderPassContext& ctx)
	{
		RenderingDevice* renderingDevice = ctx.renderingDevice;

		// When the camera is submerged, the surface is shaded by a dedicated
		// full-screen pass (Snell's window / total internal reflection) instead
		// of the above-water mesh stream. This path does not depend on the mesh
		// stream: the water plane covers the whole view from below.
		const bool cameraUnderwater = ctx.cameraPosition.GetY() < RenderSettings::Get().waterLevel;
		if (cameraUnderwater)
		{
			if (!ctx.hdrColor.IsValid() || !ctx.waterSceneColorCopy.IsValid() || !ctx.waterDepthCopy.IsValid())
				return;

			const PipelineResourceCache* pipeline = ctx.resourceManager->GetPipelineData("Water::Underwater");
			if (pipeline == nullptr || !ctx.waterDescriptorSet.IsValid())
				return;

			renderingDevice->CopyTexture(ctx.hdrColor, ctx.waterSceneColorCopy);
			renderingDevice->CopyTexture(ctx.depthTarget, ctx.waterDepthCopy);
			renderingDevice->TransitionTexture(ctx.waterSceneColorCopy, ImageLayout::ShaderReadOnly);
			renderingDevice->TransitionTexture(ctx.waterDepthCopy, ImageLayout::ShaderReadOnly);

			ColorAttachmentDesc colorAttachment{};
			colorAttachment.target = ctx.hdrColor;
			colorAttachment.loadOp = LoadOp::Load;
			colorAttachment.storeOp = StoreOp::Store;

			RenderPassDescriptor passDesc{};
			passDesc.colorAttachments = {colorAttachment};
			passDesc.width = ctx.viewportWidth;
			passDesc.height = ctx.viewportHeight;

			const std::array<Handle, 2> sets = {ctx.globalDescriptorSet, ctx.waterDescriptorSet};

			renderingDevice->BeginRenderPass(passDesc);
			renderingDevice->DrawFullscreenTriangle(pipeline->pipeline, "Water::Underwater", sets);
			renderingDevice->EndRenderPass();
			return;
		}

		if (!ShouldExecute(ctx.waterStream, ctx.hdrColor, ctx.waterSceneColorCopy, ctx.waterDepthCopy))
			return;

		// These bindings remain in the water descriptor set even when the
		// corresponding feature is disabled. Keep their layouts valid for
		// sampling; the shader's zero strength preserves the fallback path.
		if (ctx.waterReflectionTargets.IsValid())
			renderingDevice->TransitionTexture(ctx.waterReflectionTargets.color, ImageLayout::ShaderReadOnly);
		if (ctx.waterRefractionTargets.IsValid())
		{
			renderingDevice->TransitionTexture(ctx.waterRefractionTargets.color, ImageLayout::ShaderReadOnly);
			renderingDevice->TransitionTexture(ctx.waterRefractionTargets.depth, ImageLayout::ShaderReadOnly);
		}

		renderingDevice->CopyTexture(ctx.hdrColor, ctx.waterSceneColorCopy);
		renderingDevice->CopyTexture(ctx.depthTarget, ctx.waterDepthCopy);
		renderingDevice->TransitionTexture(ctx.waterSceneColorCopy, ImageLayout::ShaderReadOnly);
		renderingDevice->TransitionTexture(ctx.waterDepthCopy, ImageLayout::ShaderReadOnly);

		// Update persistent foam before the main water shader samples it. The
		// current target is cleared, then written with explicit new+history
		// blending in water_foam.frag (no fixed-function blend required).
		if (ctx.waterFoamStream && !ctx.waterFoamStream->Empty() && ctx.waterFoamCurrent.IsValid() && ctx.waterFoamHistory.IsValid())
		{
			renderingDevice->TransitionTexture(ctx.waterFoamHistory, ImageLayout::ShaderReadOnly);

			ColorAttachmentDesc foamColor{};
			foamColor.target = ctx.waterFoamCurrent;
			foamColor.loadOp = LoadOp::Clear;
			foamColor.storeOp = StoreOp::Store;
			foamColor.clearColor = {0.0f, 0.0f, 0.0f, 0.0f};
			DepthAttachmentDesc foamDepth{};
			foamDepth.target = ctx.depthTarget;
			foamDepth.loadOp = LoadOp::Load;
			foamDepth.storeOp = StoreOp::Store;
			RenderPassDescriptor foamDesc{};
			foamDesc.colorAttachments = {foamColor};
			foamDesc.depthAttachment = foamDepth;
			foamDesc.width = ctx.viewportWidth;
			foamDesc.height = ctx.viewportHeight;

			renderingDevice->BeginRenderPass(foamDesc);
			renderingDevice->ExecuteDrawStream(ctx.waterFoamStream->Build());
			renderingDevice->EndRenderPass();
			renderingDevice->TransitionTexture(ctx.waterFoamCurrent, ImageLayout::ShaderReadOnly);
			ctx.waterFoamWritten = true;
		}

		ColorAttachmentDesc colorAttachment{};
		colorAttachment.target = ctx.hdrColor;
		colorAttachment.loadOp = LoadOp::Load;
		colorAttachment.storeOp = StoreOp::Store;

		DepthAttachmentDesc depthAttachment{};
		depthAttachment.target = ctx.depthTarget;
		depthAttachment.loadOp = LoadOp::Load;
		depthAttachment.storeOp = StoreOp::Store;

		RenderPassDescriptor passDesc{};
		passDesc.colorAttachments = {colorAttachment};
		passDesc.depthAttachment = depthAttachment;
		passDesc.width = ctx.viewportWidth;
		passDesc.height = ctx.viewportHeight;

		const DrawStreamView drawView = ctx.waterStream->Build();

		renderingDevice->BeginRenderPass(passDesc);
		renderingDevice->ExecuteDrawStream(drawView);
		renderingDevice->EndRenderPass();

		if (ctx.waterFoamWritten)
			renderingDevice->CopyTexture(ctx.waterFoamCurrent, ctx.waterFoamHistory);
	}
}
