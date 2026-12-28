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

#include <RenderingDevice/RenderPassDescription.hpp>
#include <RenderingDevice/RenderingDevice.hpp>
#include <ResourceManager/ResourceManager.hpp>
#include <ResourceManager/ResourceManager_Types.hpp>
#include <algorithm>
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
		ctx.waterFoamWritten = false;
		const float coverage = std::clamp(ctx.waterCameraCoverage, 0.0f, 1.0f);
		const bool haveTargets = ctx.hdrColor.IsValid() && ctx.waterSceneColorCopy.IsValid() && ctx.waterDepthCopy.IsValid();
		const bool needAbove = coverage < 0.999f && ShouldExecute(ctx.waterStream, ctx.hdrColor, ctx.waterSceneColorCopy, ctx.waterDepthCopy);

		const PipelineResourceCache* underwaterPipeline = nullptr;
		bool needBelow = false;
		if (coverage > 0.001f && haveTargets && ctx.waterDescriptorSet.IsValid())
		{
			underwaterPipeline = ctx.resourceManager->GetPipelineData("Water::Underwater");
			needBelow = underwaterPipeline != nullptr;
		}
		if (!needAbove && !needBelow)
			return;

		if (needAbove)
		{
			// These bindings remain valid when their feature strength is zero.
			if (ctx.waterReflectionTargets.IsValid())
				renderingDevice->TransitionTexture(ctx.waterReflectionTargets.color, ImageLayout::ShaderReadOnly);
			if (ctx.waterRefractionTargets.IsValid())
			{
				renderingDevice->TransitionTexture(ctx.waterRefractionTargets.color, ImageLayout::ShaderReadOnly);
				renderingDevice->TransitionTexture(ctx.waterRefractionTargets.depth, ImageLayout::ShaderReadOnly);
			}
			// The surface shader always samples foamCurrentTex, even when history
			// is disabled during partial submersion. Keep its layout valid when
			// the foam write pass is intentionally skipped.
			if (ctx.waterFoamCurrent.IsValid())
				renderingDevice->TransitionTexture(ctx.waterFoamCurrent, ImageLayout::ShaderReadOnly);
		}

		// Both surface paths sample the same pre-water scene copy. During partial
		// submersion the above mesh is drawn first and the underwater surface is
		// composited over it with the complementary coverage.
		renderingDevice->CopyTexture(ctx.hdrColor, ctx.waterSceneColorCopy);
		renderingDevice->CopyTexture(ctx.depthTarget, ctx.waterDepthCopy);
		renderingDevice->TransitionTexture(ctx.waterSceneColorCopy, ImageLayout::ShaderReadOnly);
		renderingDevice->TransitionTexture(ctx.waterDepthCopy, ImageLayout::ShaderReadOnly);

		// Persistent foam is updated only in the fully above-water state. This
		// prevents half-submerged frames from contaminating temporal history.
		if (needAbove && coverage <= 0.001f && ctx.waterFoamStream && !ctx.waterFoamStream->Empty()
			&& ctx.waterFoamCurrent.IsValid() && ctx.waterFoamHistory.IsValid())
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

		if (needAbove)
		{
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

			renderingDevice->BeginRenderPass(passDesc);
			renderingDevice->ExecuteDrawStream(ctx.waterStream->Build());
			renderingDevice->EndRenderPass();
		}

		if (needBelow)
		{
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
			renderingDevice->DrawFullscreenTriangle(underwaterPipeline->pipeline, "Water::Underwater", sets);
			renderingDevice->EndRenderPass();
		}

		if (ctx.waterFoamWritten)
			renderingDevice->CopyTexture(ctx.waterFoamCurrent, ctx.waterFoamHistory);
	}

}
