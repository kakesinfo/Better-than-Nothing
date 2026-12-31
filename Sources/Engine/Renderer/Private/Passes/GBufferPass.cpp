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

#include "GBufferPass.hpp"

#include <RenderingDevice/RenderPassDescription.hpp>
#include <RenderingDevice/RenderingDevice.hpp>
#include <ResourceManager/ResourceManager.hpp>
#include <ResourceManager/ResourceManager_Types.hpp>

#include <array>

namespace BetterThanNothing
{
	void GBufferPass::Execute(RenderPassContext& ctx)
	{
		if (!ctx.opaqueStream || !ctx.gbufferAlbedo.IsValid())
			return;

		RenderingDevice* renderingDevice = ctx.renderingDevice;

		ColorAttachmentDesc albedoAttachment{};
		albedoAttachment.target = ctx.gbufferAlbedo;
		albedoAttachment.loadOp = LoadOp::Clear;
		albedoAttachment.storeOp = StoreOp::Store;
		albedoAttachment.clearColor = {0.0f, 0.0f, 0.0f, 1.0f};

		ColorAttachmentDesc normalAttachment{};
		normalAttachment.target = ctx.gbufferNormal;
		normalAttachment.loadOp = LoadOp::Clear;
		normalAttachment.storeOp = StoreOp::Store;
		normalAttachment.clearColor = {0.0f, 0.0f, 0.0f, 0.0f};

		ColorAttachmentDesc materialAttachment{};
		materialAttachment.target = ctx.gbufferMaterial;
		materialAttachment.loadOp = LoadOp::Clear;
		materialAttachment.storeOp = StoreOp::Store;
		materialAttachment.clearColor = {0.0f, 0.0f, 0.0f, 1.0f};

		ColorAttachmentDesc motionAttachment{};
		motionAttachment.target = ctx.gbufferMotion;
		motionAttachment.loadOp = LoadOp::Clear;
		motionAttachment.storeOp = StoreOp::Store;
		motionAttachment.clearColor = {0.0f, 0.0f, 0.0f, 0.0f};

		ColorAttachmentDesc emissiveAttachment{};
		emissiveAttachment.target = ctx.gbufferEmissive;
		emissiveAttachment.loadOp = LoadOp::Clear;
		emissiveAttachment.storeOp = StoreOp::Store;
		emissiveAttachment.clearColor = {0.0f, 0.0f, 0.0f, 0.0f};

		DepthAttachmentDesc depthAttachment{};
		depthAttachment.target = ctx.depthTarget;
		depthAttachment.loadOp = LoadOp::Clear;
		depthAttachment.storeOp = StoreOp::Store;
		depthAttachment.clearDepth = 1.0f;
		depthAttachment.clearStencil = 0;

		RenderPassDescriptor passDesc{};
		passDesc.colorAttachments = {albedoAttachment, normalAttachment, materialAttachment, motionAttachment, emissiveAttachment};
		passDesc.depthAttachment = depthAttachment;
		passDesc.width = ctx.viewportWidth;
		passDesc.height = ctx.viewportHeight;

		const DrawStreamView drawView = ctx.opaqueStream->Build();

		renderingDevice->BeginRenderPass(passDesc);
		renderingDevice->ExecuteDrawStream(drawView);

		if (ctx.grassIndirectEnabled && ctx.grassIndirectBuffer.IsValid() && ctx.grassBladeVertexBuffer.IsValid() &&
			ctx.grassBladeIndexBuffer.IsValid() && ctx.grassRenderDescriptorSet.IsValid() && ctx.globalDescriptorSet.IsValid())
		{
			const PipelineResourceCache* grassInstPipe = ctx.resourceManager ? ctx.resourceManager->GetPipelineData("GBuffer::GrassInstanced") : nullptr;
			if (grassInstPipe)
			{
				const std::array<Handle, 2> sets = {ctx.globalDescriptorSet, ctx.grassRenderDescriptorSet};
				renderingDevice->DrawMeshIndexedIndirect(
					grassInstPipe->pipeline,
					"GBuffer::GrassInstanced",
					sets,
					ctx.grassBladeVertexBuffer,
					ctx.grassBladeIndexBuffer,
					ctx.grassIndirectBuffer,
					0u,
					1u,
					sizeof(DrawIndexedIndirectCommand),
					ctx.GetGlobalDynamicOffsets());
			}
		}

		renderingDevice->EndRenderPass();
	}
}
