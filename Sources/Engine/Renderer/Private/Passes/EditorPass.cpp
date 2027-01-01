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
			ctx.editor->PublishViewportCamera(ctx.unjitteredViewProj, ctx.cameraPosition);
		}
		else
		{
			ctx.editor->RegisterViewportTexture(Handle{}, Handle{}, 0, 0);
		}

		// ImGui UI building runs on the Main thread (Editor::BuildUiFrame) so
		// SDL events and ImGui context mutations never race with the render thread.
		// RenderDrawData submits the completed draw lists to the command buffer.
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
