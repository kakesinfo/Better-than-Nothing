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
		const uint64_t	 maxFramesInFlight = renderingDevice->GetMaxFramesInFlight();
		++m_frameCounter;

		// Free retired descriptor sets that are old enough — the GPU has
		// guaranteed finished with them after maxFramesInFlight+1 frames.
		while (!m_retiredSets.empty() && m_frameCounter > m_retiredSets.front().retireFrame + maxFramesInFlight + 1)
		{
			ImGui_ImplVulkan_RemoveTexture(m_retiredSets.front().set);
			m_retiredSets.pop_front();
		}

		// --- Issue #60 C2: register the offscreen viewport texture with ImGui ---
		// Only re-register when the viewport target handle changes (resize),
		// not every frame — AddTexture allocates a descriptor set from the
		// pool on each call and would exhaust it within seconds.
		if (ctx.editorViewportActive && ctx.editorViewportTarget.IsValid() && ctx.linearClampSampler.IsValid())
		{
			if (ctx.editorViewportTarget != m_cachedViewportTarget)
			{
				// Retire the previous descriptor set — it cannot be freed
				// immediately as in-flight command buffers may still reference
				// it. It will be freed after enough frames have elapsed.
				if (m_cachedDescriptorSet != VK_NULL_HANDLE)
				{
					m_retiredSets.push_back({m_cachedDescriptorSet, m_frameCounter});
					m_cachedDescriptorSet = VK_NULL_HANDLE;
				}

				RenderingApi::Texture* viewportTexture = renderingDevice->GetTexture(ctx.editorViewportTarget);
				RenderingApi::Sampler* viewportSampler = renderingDevice->GetSampler(ctx.linearClampSampler);

				if (viewportTexture && viewportTexture->defaultView != VK_NULL_HANDLE && viewportSampler && viewportSampler->value != VK_NULL_HANDLE)
				{
					m_cachedDescriptorSet = ImGui_ImplVulkan_AddTexture(
						viewportSampler->value,
						viewportTexture->defaultView,
						VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL
					);
					m_cachedViewportTarget = ctx.editorViewportTarget;
				}
			}

			if (m_cachedDescriptorSet != VK_NULL_HANDLE)
			{
				ctx.editor->SetViewportTexture(
					static_cast<ImTextureID>(reinterpret_cast<uintptr_t>(m_cachedDescriptorSet)),
					ctx.editorViewportWidth,
					ctx.editorViewportHeight
				);
			}
		}
		else
		{
			if (m_cachedDescriptorSet != VK_NULL_HANDLE)
			{
				m_retiredSets.push_back({m_cachedDescriptorSet, m_frameCounter});
				m_cachedDescriptorSet = VK_NULL_HANDLE;
			}
			m_cachedViewportTarget = {};
			ctx.editor->SetViewportTexture(ImTextureID_Invalid, 0, 0);
		}

		ctx.editor->RenderPanels(ctx.scene);

		// --- Render the dockspace UI to the swapchain ---
		// When the viewport path is active, the swapchain was NOT written by
		// PostProcessPass (the scene went to the offscreen target instead).
		// Use LoadOp::Clear to avoid sampling undefined swapchain content.
		// Otherwise keep LoadOp::Load (release-style direct rendering path
		// where the scene is already on the swapchain).
		// NOTE: Always use the swapchain extent here — ctx.viewportWidth/Height
		// reflect the editor viewport dimensions when active, but this pass
		// renders to the swapchain which has its own extent.
		const auto [swapWidth, swapHeight] = renderingDevice->GetSwapChainExtent();

		ColorAttachmentDesc colorAttachment{};
		colorAttachment.useSwapChainImage = true;
		colorAttachment.swapChainImageIndex = ctx.swapChainImageIndex;
		colorAttachment.loadOp = ctx.editorViewportActive ? LoadOp::Clear : LoadOp::Load;
		colorAttachment.storeOp = StoreOp::Store;
		colorAttachment.clearColor = {0.055f, 0.071f, 0.098f, 1.0f}; // #0E1219 — theme BgBase

		RenderPassDescriptor passDesc{};
		passDesc.colorAttachments = {colorAttachment};
		passDesc.width = swapWidth;
		passDesc.height = swapHeight;

		renderingDevice->BeginRenderPass(passDesc);
		ctx.editor->RenderDrawData();
		renderingDevice->EndRenderPass();
#else
		(void)ctx;
#endif
	}
}
