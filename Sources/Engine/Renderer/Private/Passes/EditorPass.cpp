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
#include <RenderingDevice/RenderPassDescription.hpp>
#include <RenderingDevice/RenderingDevice.hpp>

namespace BetterThanNothing
{
	void EditorPass::Execute(RenderPassContext& ctx)
	{
#ifndef NDEBUG
		if (!ctx.editor)
			return;

		RenderingDevice* renderingDevice = ctx.renderingDevice;

		// --- Issue #60 C2: register the offscreen viewport texture ---
		// The Editor handles ImGui_ImplVulkan_AddTexture/RemoveTexture
		// internally, including descriptor set caching and deferred
		// destruction. We just forward the raw engine handles.
		if (ctx.editorViewportActive && ctx.editorViewportTarget.IsValid() && ctx.linearClampSampler.IsValid())
		{
			ctx.editor->RegisterViewportTexture(ctx.editorViewportTarget, ctx.linearClampSampler, ctx.editorViewportWidth, ctx.editorViewportHeight);
		}
		else
		{
			ctx.editor->RegisterViewportTexture(Handle{}, Handle{}, 0, 0);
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
