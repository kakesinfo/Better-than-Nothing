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

#include "HiZPass.hpp"

#include <RenderingDevice/RenderingDevice.hpp>
#include <ResourceManager/ResourceManager.hpp>
#include <ResourceManager/ResourceManager_Types.hpp>

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>

namespace BetterThanNothing
{
	uint32_t HiZPass::ComputeMipLevels(const uint32_t width, const uint32_t height) noexcept
	{
		const uint32_t maxDim = std::max(width, height);
		if (maxDim == 0u)
			return 1u;
		return static_cast<uint32_t>(std::bit_width(maxDim));
	}

	bool HiZPass::IsCameraCut(const Vector3& prevPos, const Vector3& currPos, const Matrix4& prevView, const Matrix4& currView) noexcept
	{
		if (Vector3::Distance2(prevPos, currPos) > 100.0f)
			return true;

		// Compare view-space forward axis (row 2 of the view matrix in right-handed space).
		const Vector4 prevRow = prevView.GetRow(2);
		const Vector4 currRow = currView.GetRow(2);
		const Vector3 prevFwd(prevRow.GetX(), prevRow.GetY(), prevRow.GetZ());
		const Vector3 currFwd(currRow.GetX(), currRow.GetY(), currRow.GetZ());
		return Vector3::Dot(prevFwd, currFwd) < 0.5f;
	}

	void HiZPass::Execute(RenderPassContext& ctx)
	{
		if (!ctx.hiZPyramid.IsValid() || !ctx.depthTarget.IsValid() || !ctx.hiZCopyDescriptorSet.IsValid() || ctx.freezeCulling)
			return;

		const PipelineResourceCache* copyPipe = ctx.resourceManager->GetPipelineData("HiZ::Copy");
		const PipelineResourceCache* downsamplePipe = ctx.resourceManager->GetPipelineData("HiZ::Downsample");
		if (!copyPipe || !downsamplePipe)
			return;

		RenderingDevice* device = ctx.renderingDevice;

		device->TransitionTexture(ctx.depthTarget, ImageLayout::ShaderReadOnly);
		device->TransitionTexture(ctx.hiZPyramid, ImageLayout::General);

		// Mip 0: copy full-resolution depth into R32F pyramid.
		{
			const HiZCopyPushConstants push{ctx.hiZWidth, ctx.hiZHeight};
			const std::array<Handle, 1> sets = {ctx.hiZCopyDescriptorSet};
			device->BindComputePipeline(copyPipe->pipeline);
			device->BindComputeDescriptorSets("HiZ::Copy", 0, sets);
			device->PushComputeConstants("HiZ::Copy", &push, sizeof(push));
			device->Dispatch((ctx.hiZWidth + 7u) / 8u, (ctx.hiZHeight + 7u) / 8u, 1u);
			device->ComputeBarrier();
		}

		// Mips 1..N-1: conservative MAX downsample.
		uint32_t srcW = ctx.hiZWidth;
		uint32_t srcH = ctx.hiZHeight;
		device->BindComputePipeline(downsamplePipe->pipeline);
		for (uint32_t mip = 1u; mip < ctx.hiZMipLevels; ++mip)
		{
			if (mip - 1u >= ctx.hiZDownsampleDescriptorSetCount)
				break;

			const uint32_t dstW = std::max(1u, srcW / 2u);
			const uint32_t dstH = std::max(1u, srcH / 2u);
			const HiZDownsamplePushConstants push{srcW, srcH, dstW, dstH};
			const std::array<Handle, 1> sets = {ctx.hiZDownsampleDescriptorSets[mip - 1u]};

			device->BindComputeDescriptorSets("HiZ::Downsample", 0, sets);
			device->PushComputeConstants("HiZ::Downsample", &push, sizeof(push));
			device->Dispatch((dstW + 7u) / 8u, (dstH + 7u) / 8u, 1u);
			device->ComputeBarrier();

			srcW = dstW;
			srcH = dstH;
		}

		device->TransitionTexture(ctx.hiZPyramid, ImageLayout::ShaderReadOnly);
	}
}
