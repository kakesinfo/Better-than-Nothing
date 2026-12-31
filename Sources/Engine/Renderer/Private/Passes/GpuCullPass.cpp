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

#include "GpuCullPass.hpp"

#include <Data/Graphics/GpuCullData.hpp>
#include <RenderingDevice/RenderingDevice.hpp>
#include <ResourceManager/ResourceManager.hpp>
#include <ResourceManager/ResourceManager_Types.hpp>

#include <array>

namespace BetterThanNothing
{
	void GpuCullPass::Execute(RenderPassContext& ctx)
	{
		if (!ctx.gpuCullEnabled || ctx.gpuCullObjectCount == 0u)
			return;

		const PipelineResourceCache* cullPipe = ctx.resourceManager->GetPipelineData("GpuCull::Cull");
		if (!cullPipe)
			return;

		RenderingDevice* device = ctx.renderingDevice;

		// Ensure the Hi-Z pyramid is in ShaderReadOnly before sampling.
		if (ctx.hiZPyramid.IsValid())
			device->TransitionTexture(ctx.hiZPyramid, ImageLayout::ShaderReadOnly);

		const uint32_t groupCount = (ctx.gpuCullObjectCount + 63u) / 64u;

		// Zero all active view count & stats buffers in one transfer stage before dispatching.
		bool anyDispatched = false;
		for (uint32_t view = 0u; view < 3u; ++view)
		{
			const GpuCullViewHandles& v = ctx.gpuCullViews[view];
			if (!v.enabled || !v.descriptorSet.IsValid() || !v.countBuffer.IsValid() || !v.statsBuffer.IsValid())
				continue;

			device->FillBuffer(v.countBuffer, 0, static_cast<uint64_t>(MAX_MDI_BUCKETS) * sizeof(uint32_t), 0u);
			device->FillBuffer(v.statsBuffer, 0, sizeof(GpuCullStats), 0u);
			if (v.instancedIndirectBuffer.IsValid() && ctx.instancedBatchCount > 0u)
				device->FillBuffer(v.instancedIndirectBuffer, 0, static_cast<uint64_t>(ctx.instancedBatchCount) * sizeof(DrawIndexedIndirectCommand), 0u);
			anyDispatched = true;
		}

		if (!anyDispatched)
			return;

		device->TransferToComputeBarrier();
		device->BindComputePipeline(cullPipe->pipeline);

		for (uint32_t view = 0u; view < 3u; ++view)
		{
			const GpuCullViewHandles& v = ctx.gpuCullViews[view];
			if (!v.enabled || !v.descriptorSet.IsValid())
				continue;

			const std::array<Handle, 1> sets = {v.descriptorSet};
			device->BindComputeDescriptorSets("GpuCull", 0, sets);
			device->Dispatch(groupCount, 1u, 1u);
		}

		device->ComputeToIndirectBarrier();
	}
}
