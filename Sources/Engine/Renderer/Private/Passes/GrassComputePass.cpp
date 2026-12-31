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

#include "GrassComputePass.hpp"

#include <Data/Graphics/GrassGpuData.hpp>
#include <RenderingDevice/DrawStream.hpp>
#include <RenderingDevice/RenderingDevice.hpp>
#include <ResourceManager/ResourceManager.hpp>
#include <ResourceManager/ResourceManager_Types.hpp>

#include <array>

namespace BetterThanNothing
{
	void GrassComputePass::Execute(RenderPassContext& ctx)
	{
		if (!ctx.grassIndirectEnabled || ctx.grassTotalCandidateBlades == 0u || !ctx.grassComputeDescriptorSet.IsValid() || !ctx.grassIndirectBuffer.IsValid())
			return;

		const PipelineResourceCache* simPipe = ctx.resourceManager->GetPipelineData("Grass::Simulate");
		const PipelineResourceCache* cullPipe = ctx.resourceManager->GetPipelineData("Grass::Cull");
		if (!simPipe || !cullPipe)
			return;

		RenderingDevice* device = ctx.renderingDevice;

		// Reset indirect command header fields individually (non-overlapping ranges avoid WAW hazards) on GPU (GpuOnly buffer).
		device->FillBuffer(ctx.grassIndirectBuffer, offsetof(DrawIndexedIndirectCommand, indexCount), sizeof(uint32_t), ctx.grassBladeIndexCount);
		device->FillBuffer(ctx.grassIndirectBuffer, offsetof(DrawIndexedIndirectCommand, instanceCount), sizeof(uint32_t), 0u);
		device->FillBuffer(ctx.grassIndirectBuffer, offsetof(DrawIndexedIndirectCommand, firstIndex), sizeof(uint32_t), ctx.grassBladeFirstIndex);
		device->FillBuffer(ctx.grassIndirectBuffer, offsetof(DrawIndexedIndirectCommand, vertexOffset), sizeof(uint32_t), static_cast<uint32_t>(ctx.grassBladeVertexOffset));
		device->FillBuffer(ctx.grassIndirectBuffer, offsetof(DrawIndexedIndirectCommand, firstInstance), sizeof(uint32_t), 0u);
		if (ctx.grassStatsBuffer.IsValid())
			device->FillBuffer(ctx.grassStatsBuffer, 0, sizeof(GrassCullStats), 0u);

		// Ensure Hi-Z pyramid is readable before sampling in grass_cull.comp.
		if (ctx.hiZPyramid.IsValid())
			device->TransitionTexture(ctx.hiZPyramid, ImageLayout::ShaderReadOnly);

		device->TransferToComputeBarrier();
		// H1: Ensure previous frame's compute writes to the ping-pong sim buffer are visible before simulating.
		device->ComputeBarrier();

		const uint32_t groupCount = (ctx.grassTotalCandidateBlades + 127u) / 128u;
		const std::array<Handle, 1> sets = {ctx.grassComputeDescriptorSet};

		// 1. Physics simulation (persistent Bézier state, wind alignment, sphere collisions).
		device->BindComputePipeline(simPipe->pipeline);
		device->BindComputeDescriptorSets("Grass::Compute", 0, sets);
		device->Dispatch(groupCount, 1u, 1u);

		device->ComputeBarrier();

		// 2. Per-blade culling (density, LOD, orientation, frustum, distance-dither, Hi-Z).
		device->BindComputePipeline(cullPipe->pipeline);
		device->BindComputeDescriptorSets("Grass::Compute", 0, sets);
		device->Dispatch(groupCount, 1u, 1u);

		device->ComputeToIndirectBarrier();
	}
}
