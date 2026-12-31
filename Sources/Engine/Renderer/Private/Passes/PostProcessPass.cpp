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

#include "PostProcessPass.hpp"

#include <Common/RenderSettings.hpp>
#include <RenderingDevice/RenderPassDescription.hpp>
#include <RenderingDevice/RenderingDevice.hpp>
#include <ResourceManager/ResourceManager.hpp>
#include <ResourceManager/ResourceManager_Types.hpp>
#include <algorithm>
#include <array>

namespace BetterThanNothing
{
	void PostProcessPass::Execute(RenderPassContext& ctx)
	{
		if (!ctx.hdrColor.IsValid() || !ctx.taaResolved.IsValid() || !ctx.taaDescriptorSet.IsValid() || !ctx.tonemapDescriptorSet.IsValid() ||
			!ctx.linearClampSampler.IsValid())
			return;

		RenderingDevice* renderingDevice = ctx.renderingDevice;

		renderingDevice->TransitionTexture(ctx.hdrColor, ImageLayout::ShaderReadOnly);
		renderingDevice->TransitionTexture(ctx.gbufferMotion, ImageLayout::ShaderReadOnly);
		renderingDevice->TransitionTexture(ctx.depthTarget, ImageLayout::ShaderReadOnly);
		if (ctx.taaHistoryRead.IsValid())
			renderingDevice->TransitionTexture(ctx.taaHistoryRead, ImageLayout::ShaderReadOnly);
		renderingDevice->TransitionTexture(ctx.taaResolved, ImageLayout::General);

		const PipelineResourceCache* taaPipeline = ctx.resourceManager->GetPipelineData("PostProcess::TAA");
		renderingDevice->BindComputePipeline(taaPipeline->pipeline);

		const std::array<Handle, 2> taaSets = {ctx.globalDescriptorSet, ctx.taaDescriptorSet};
		renderingDevice->BindComputeDescriptorSets("PostProcess::TAA", 0, taaSets, ctx.GetGlobalDynamicOffsets());

		TaaPushConstants taaPush{};
		taaPush.jitterOffsetUvX = ctx.taaJitterOffsetUvX;
		taaPush.jitterOffsetUvY = ctx.taaJitterOffsetUvY;
		renderingDevice->PushComputeConstants("PostProcess::TAA", &taaPush, sizeof(taaPush));

		const uint32_t groupX = (ctx.viewportWidth + 7) / 8;
		const uint32_t groupY = (ctx.viewportHeight + 7) / 8;
		renderingDevice->Dispatch(groupX, groupY, 1);

		renderingDevice->TransitionTexture(ctx.taaResolved, ImageLayout::ShaderReadOnly);

		const auto& settings = RenderSettings::Get();

		// Tonemap descriptors reference bloomA even when the feature is disabled.
		// Transition both targets on every frame so first-use and bloom-off frames
		// never sample a texture still in VK_IMAGE_LAYOUT_UNDEFINED.
		if (ctx.bloomTargetA.IsValid())
			renderingDevice->TransitionTexture(ctx.bloomTargetA, ImageLayout::ShaderReadOnly);
		if (ctx.bloomTargetB.IsValid())
			renderingDevice->TransitionTexture(ctx.bloomTargetB, ImageLayout::ShaderReadOnly);

		// Bloom: prefilter + separable blur at half resolution; the result is
		// added to the HDR image in the tonemap shader (flag-gated).
		if (settings.enableBloom && ctx.bloomTargetA.IsValid() && ctx.bloomTargetB.IsValid() && ctx.bloomPrefilterDescriptorSet.IsValid() &&
			ctx.bloomBlurHDescriptorSet.IsValid() && ctx.bloomBlurVDescriptorSet.IsValid())
		{
			const PipelineResourceCache* prefilterPipeline = ctx.resourceManager->GetPipelineData("PostProcess::BloomPrefilter");
			const PipelineResourceCache* blurPipeline = ctx.resourceManager->GetPipelineData("PostProcess::BloomBlur");
			if (prefilterPipeline && blurPipeline)
			{
				const uint32_t halfW = std::max(1u, ctx.viewportWidth / 2u);
				const uint32_t halfH = std::max(1u, ctx.viewportHeight / 2u);
				const uint32_t groupX = (halfW + 7u) / 8u;
				const uint32_t groupY = (halfH + 7u) / 8u;

				BloomPushConstants push{};
				push.threshold = settings.bloomThreshold;

				// Prefilter: taaResolved -> bloomA (half res).
				renderingDevice->UpdateDescriptorCombinedImage(ctx.bloomPrefilterDescriptorSet, 0, ctx.taaResolved, ctx.linearClampSampler);
				renderingDevice->TransitionTexture(ctx.bloomTargetA, ImageLayout::General);
				renderingDevice->BindComputePipeline(prefilterPipeline->pipeline);
				const std::array<Handle, 1> prefilterSet = {ctx.bloomPrefilterDescriptorSet};
				renderingDevice->BindComputeDescriptorSets("PostProcess::Bloom", 0, prefilterSet);
				push.texelSizeX = 1.0f / static_cast<float>(ctx.viewportWidth);
				push.texelSizeY = 1.0f / static_cast<float>(ctx.viewportHeight);
				renderingDevice->PushComputeConstants("PostProcess::Bloom", &push, sizeof(push));
				renderingDevice->Dispatch(groupX, groupY, 1);
				renderingDevice->ComputeBarrier();

				// Blur H: bloomA -> bloomB.
				renderingDevice->TransitionTexture(ctx.bloomTargetA, ImageLayout::ShaderReadOnly);
				renderingDevice->TransitionTexture(ctx.bloomTargetB, ImageLayout::General);
				renderingDevice->BindComputePipeline(blurPipeline->pipeline);
				const std::array<Handle, 1> blurHSet = {ctx.bloomBlurHDescriptorSet};
				renderingDevice->BindComputeDescriptorSets("PostProcess::Bloom", 0, blurHSet);
				push.texelSizeX = 1.0f / static_cast<float>(halfW);
				push.texelSizeY = 1.0f / static_cast<float>(halfH);
				push.directionX = 1.0f;
				push.directionY = 0.0f;
				renderingDevice->PushComputeConstants("PostProcess::Bloom", &push, sizeof(push));
				renderingDevice->Dispatch(groupX, groupY, 1);
				renderingDevice->ComputeBarrier();

				// Blur V: bloomB -> bloomA.
				renderingDevice->TransitionTexture(ctx.bloomTargetB, ImageLayout::ShaderReadOnly);
				renderingDevice->TransitionTexture(ctx.bloomTargetA, ImageLayout::General);
				const std::array<Handle, 1> blurVSet = {ctx.bloomBlurVDescriptorSet};
				renderingDevice->BindComputeDescriptorSets("PostProcess::Bloom", 0, blurVSet);
				push.directionX = 0.0f;
				push.directionY = 1.0f;
				renderingDevice->PushComputeConstants("PostProcess::Bloom", &push, sizeof(push));
				renderingDevice->Dispatch(groupX, groupY, 1);
				renderingDevice->ComputeBarrier();

				renderingDevice->TransitionTexture(ctx.bloomTargetA, ImageLayout::ShaderReadOnly);
			}
		}

		Handle	   toneMapSource = ctx.taaResolved;
		const bool underwaterScatteringActive = ctx.waterCameraCoverage > 0.001f && settings.waterUnderwaterFogDensity > 0.001f;
		// Skip RCAS while underwater scattering is active so we do not sharpen
		// underwater noise immediately before tonemap applies forward-scatter blur.
		if (!underwaterScatteringActive && settings.fsrEnableSharpening && settings.debugView == EDebugViewMode::Final && ctx.rcasResolved.IsValid() &&
			ctx.rcasDescriptorSet.IsValid())
		{
			renderingDevice->TransitionTexture(ctx.rcasResolved, ImageLayout::General);

			const PipelineResourceCache* rcasPipeline = ctx.resourceManager->GetPipelineData("PostProcess::RCAS");
			renderingDevice->BindComputePipeline(rcasPipeline->pipeline);
			const std::array<Handle, 1> rcasSets = {ctx.rcasDescriptorSet};
			renderingDevice->BindComputeDescriptorSets("PostProcess::RCAS", 0, rcasSets);

			RcasPushConstants push{};
			push.sharpness = settings.fsrSharpness;
			renderingDevice->PushComputeConstants("PostProcess::RCAS", &push, sizeof(push));
			renderingDevice->Dispatch(groupX, groupY, 1);
			renderingDevice->ComputeBarrier();
			renderingDevice->TransitionTexture(ctx.rcasResolved, ImageLayout::ShaderReadOnly);
			toneMapSource = ctx.rcasResolved;
		}

		renderingDevice->UpdateDescriptorCombinedImage(ctx.tonemapDescriptorSet, 0, toneMapSource, ctx.linearClampSampler);

		// Issue #60 C4: when the editor viewport is active, the final tonemapped
		// image goes to the offscreen viewport target instead of the swapchain.
		// EditorPass then composites the dockspace UI (including the viewport
		// image) to the swapchain. Release builds keep the direct path.
		ColorAttachmentDesc outputAttachment{};
		uint32_t			outputWidth = ctx.viewportWidth;
		uint32_t			outputHeight = ctx.viewportHeight;

		if (ctx.editorViewportActive && ctx.editorViewportTarget.IsValid())
		{
			outputAttachment.target = ctx.editorViewportTarget;
			outputAttachment.useSwapChainImage = false;
			outputAttachment.loadOp = LoadOp::DontCare;
			outputAttachment.storeOp = StoreOp::Store;
			outputWidth = ctx.editorViewportWidth;
			outputHeight = ctx.editorViewportHeight;
			// BeginRenderPass transitions the target to ColorAttachment layout.
		}
		else
		{
			outputAttachment.useSwapChainImage = true;
			outputAttachment.swapChainImageIndex = ctx.swapChainImageIndex;
			outputAttachment.loadOp = LoadOp::DontCare;
			outputAttachment.storeOp = StoreOp::Store;
		}

		RenderPassDescriptor passDesc{};
		passDesc.colorAttachments = {outputAttachment};
		passDesc.width = outputWidth;
		passDesc.height = outputHeight;

		const PipelineResourceCache* tonemapPipeline = ctx.resourceManager->GetPipelineData("PostProcess::ToneMap");
		const std::array<Handle, 2>	 tonemapSets = {ctx.globalDescriptorSet, ctx.tonemapDescriptorSet};

		renderingDevice->BeginRenderPass(passDesc);
		renderingDevice->DrawFullscreenTriangle(tonemapPipeline->pipeline, "PostProcess::ToneMap", tonemapSets, ctx.GetGlobalDynamicOffsets());
		renderingDevice->EndRenderPass();

		// Transition the viewport target to shader-read for ImGui sampling
		if (ctx.editorViewportActive && ctx.editorViewportTarget.IsValid())
			renderingDevice->TransitionTexture(ctx.editorViewportTarget, ImageLayout::ShaderReadOnly);
	}
}
