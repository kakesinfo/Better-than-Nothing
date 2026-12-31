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
		ctx.waterFoamWritten = false;
		if (!ctx.renderingDevice)
			return;
		RenderingDevice* renderingDevice = ctx.renderingDevice;

		// Newly created Vulkan textures start in Undefined layout with undefined
		// contents. Clear both foam targets once before any surface shader can
		// sample current, even when the first frame skips the foam write pass.
		if (ctx.waterFoamTargetsNeedClear && ctx.waterFoamCurrent.IsValid() && ctx.waterFoamHistory.IsValid()
			&& ctx.viewportWidth > 0u && ctx.viewportHeight > 0u)
		{
			const std::array<Handle, 2> targets = {ctx.waterFoamCurrent, ctx.waterFoamHistory};
			std::array<ColorAttachmentDesc, 2> clearAttachments{};
			for (std::size_t i = 0; i < targets.size(); ++i)
			{
				clearAttachments[i].target = targets[i];
				clearAttachments[i].loadOp = LoadOp::Clear;
				clearAttachments[i].storeOp = StoreOp::Store;
				clearAttachments[i].clearColor = {0.0f, 0.0f, 0.0f, 0.0f};
			}
			RenderPassDescriptor clearDesc{};
			clearDesc.colorAttachments = {clearAttachments[0], clearAttachments[1]};
			clearDesc.width = ctx.viewportWidth;
			clearDesc.height = ctx.viewportHeight;
			renderingDevice->BeginRenderPass(clearDesc);
			renderingDevice->EndRenderPass();
			for (const Handle& target : targets)
				renderingDevice->TransitionTexture(target, ImageLayout::ShaderReadOnly);
			ctx.waterFoamTargetsNeedClear = false;
		}

		const float coverage = std::clamp(ctx.waterCameraCoverage, 0.0f, 1.0f);
		const bool haveTargets = ctx.hdrColor.IsValid() && ctx.depthTarget.IsValid() &&
			ctx.waterSceneColorCopy.IsValid() && ctx.waterDepthCopy.IsValid();
		const bool needAbove = coverage < 1.0f && haveTargets && ctx.waterDescriptorSet.IsValid() &&
			ShouldExecute(ctx.waterStream, ctx.hdrColor, ctx.waterSceneColorCopy, ctx.waterDepthCopy);

		const auto& settings = RenderSettings::Get();
		const bool debugAllowsBelow = settings.debugView == EDebugViewMode::Final || settings.debugView == EDebugViewMode::CloudTransmittance;
		const PipelineResourceCache* compositePipe = ctx.resourceManager
			? ctx.resourceManager->GetPipelineData("Water::UnderwaterComposite")
			: nullptr;
		const bool needBelow = coverage > 0.0f && haveTargets && debugAllowsBelow && compositePipe &&
			ctx.globalDescriptorSet.IsValid() && ctx.waterDescriptorSet.IsValid() &&
			ctx.waterUnderwaterColor.IsValid() && ctx.waterUnderwaterDepth.IsValid() &&
			ctx.waterUnderwaterCompositeDescriptorSet.IsValid() &&
			ShouldExecute(ctx.waterUnderwaterStream, ctx.waterUnderwaterColor, ctx.waterSceneColorCopy, ctx.waterDepthCopy);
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
			// Resolve the nearest valid water fragment without blending. Background
			// discards write no depth, so they cannot hide valid triangles behind them.
			ColorAttachmentDesc belowColor{};
			belowColor.target = ctx.waterUnderwaterColor;
			belowColor.loadOp = LoadOp::Clear;
			belowColor.storeOp = StoreOp::Store;
			belowColor.clearColor = {0.0f, 0.0f, 0.0f, 0.0f};
			DepthAttachmentDesc belowDepth{};
			belowDepth.target = ctx.waterUnderwaterDepth;
			belowDepth.loadOp = LoadOp::Clear;
			belowDepth.storeOp = StoreOp::DontCare;
			belowDepth.clearDepth = 1.0f;
			RenderPassDescriptor belowDesc{};
			belowDesc.colorAttachments = {belowColor};
			belowDesc.depthAttachment = belowDepth;
			belowDesc.width = ctx.viewportWidth;
			belowDesc.height = ctx.viewportHeight;

			renderingDevice->BeginRenderPass(belowDesc);
			renderingDevice->ExecuteDrawStream(ctx.waterUnderwaterStream->Build());
			renderingDevice->EndRenderPass();
			renderingDevice->TransitionTexture(ctx.waterUnderwaterColor, ImageLayout::ShaderReadOnly);

			// Complete the below image over B and crossfade it with the current
			// above image D exactly once: result = c*U + (1-c)*D.
			ColorAttachmentDesc compositeColor{};
			compositeColor.target = ctx.hdrColor;
			compositeColor.loadOp = LoadOp::Load;
			compositeColor.storeOp = StoreOp::Store;
			RenderPassDescriptor compositeDesc{};
			compositeDesc.colorAttachments = {compositeColor};
			compositeDesc.width = ctx.viewportWidth;
			compositeDesc.height = ctx.viewportHeight;

			const std::array<Handle, 2> compositeSets = {ctx.globalDescriptorSet, ctx.waterUnderwaterCompositeDescriptorSet};
			renderingDevice->BeginRenderPass(compositeDesc);
			renderingDevice->DrawFullscreenTriangle(compositePipe->pipeline, "Water::UnderwaterComposite", compositeSets, ctx.GetGlobalDynamicOffsets());
			renderingDevice->EndRenderPass();
		}

		if (ctx.waterFoamWritten)
			renderingDevice->CopyTexture(ctx.waterFoamCurrent, ctx.waterFoamHistory);
	}

}
