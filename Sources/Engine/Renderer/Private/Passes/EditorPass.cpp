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

#include "EditorPass.hpp"

#include <Editor/Editor.hpp>
#include <RenderingApi/Resources/Sampler.hpp>
#include <RenderingApi/Resources/Texture.hpp>
#include <RenderingDevice/RenderPassDescription.hpp>
#include <RenderingDevice/RenderingDevice.hpp>
#include <imgui.h>
#include <imgui_impl_vulkan.h>

namespace BetterThanNothing
{
	void EditorPass::Execute(RenderPassContext& ctx)
	{
#ifndef NDEBUG
		if (!ctx.editor)
			return;

		RenderingDevice* renderingDevice = ctx.renderingDevice;

		// --- Issue #60 C2: register the offscreen viewport texture with ImGui ---
		// When the viewport path is active, the scene was rendered to an
		// offscreen target by PostProcessPass. Register its image view with
		// the ImGui Vulkan backend so the Viewport panel can display it.
		if (ctx.editorViewportActive && ctx.editorViewportTarget.IsValid() && ctx.linearClampSampler.IsValid())
		{
			RenderingApi::Texture* viewportTexture = renderingDevice->GetTexture(ctx.editorViewportTarget);
			RenderingApi::Sampler* viewportSampler = renderingDevice->GetSampler(ctx.linearClampSampler);

			if (viewportTexture && viewportTexture->defaultView != VK_NULL_HANDLE && viewportSampler && viewportSampler->value != VK_NULL_HANDLE)
			{
				const VkDescriptorSet descriptorSet = ImGui_ImplVulkan_AddTexture(
					viewportSampler->value,
					viewportTexture->defaultView,
					VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL
				);
				ctx.editor->SetViewportTexture(
					static_cast<ImTextureID>(reinterpret_cast<uintptr_t>(descriptorSet)),
					ctx.editorViewportWidth,
					ctx.editorViewportHeight
				);
			}
		}
		else
		{
			ctx.editor->SetViewportTexture(ImTextureID_Invalid, 0, 0);
		}

		ctx.editor->RenderPanels(ctx.scene);

		// --- Render the dockspace UI to the swapchain ---
		// When the viewport path is active, the swapchain was NOT written by
		// PostProcessPass (the scene went to the offscreen target instead).
		// Use LoadOp::Clear to avoid sampling undefined swapchain content.
		// Otherwise keep LoadOp::Load (release-style direct rendering path
		// where the scene is already on the swapchain).
		ColorAttachmentDesc colorAttachment{};
		colorAttachment.useSwapChainImage = true;
		colorAttachment.swapChainImageIndex = ctx.swapChainImageIndex;
		colorAttachment.loadOp = ctx.editorViewportActive ? LoadOp::Clear : LoadOp::Load;
		colorAttachment.storeOp = StoreOp::Store;
		colorAttachment.clearColor = {0.055f, 0.071f, 0.098f, 1.0f}; // #0E1219 — theme BgBase

		RenderPassDescriptor passDesc{};
		passDesc.colorAttachments = {colorAttachment};
		passDesc.width = ctx.viewportWidth;
		passDesc.height = ctx.viewportHeight;

		renderingDevice->BeginRenderPass(passDesc);
		ctx.editor->RenderDrawData();
		renderingDevice->EndRenderPass();
#else
		(void)ctx;
#endif
	}
}
