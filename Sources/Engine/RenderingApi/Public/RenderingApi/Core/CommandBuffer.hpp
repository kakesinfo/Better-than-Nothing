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

#pragma once

#include <functional>
#include <memory>
#include <vulkan/vulkan.h>

namespace BetterThanNothing::RenderingApi
{
	class Device;
	class CommandPool;
	class Queue;

	struct CommandBufferCreateInfo
	{
		Device*		 device;
		CommandPool* commandPool;
	};

	class CommandBuffer
	{
	public:
		explicit CommandBuffer(const CommandBufferCreateInfo& createInfo);
		~CommandBuffer();

		CommandBuffer(const CommandBuffer&) = delete;
		CommandBuffer& operator=(const CommandBuffer&) = delete;
		CommandBuffer(CommandBuffer&& other) = delete;
		CommandBuffer& operator=(CommandBuffer&& other) = delete;

		[[nodiscard]] static std::unique_ptr<CommandBuffer> Create(const CommandBufferCreateInfo& createInfo);

		void BeginRecording(VkCommandBufferUsageFlags flags = 0);
		void EndRecording();

		void BeginRendering(const VkRenderingInfo& renderingInfo) const;
		void EndRendering() const;
		void ExecuteRenderPass(const std::function<void(CommandBuffer*)>& callback, const VkRenderingInfo& renderingInfo);

		void Reset();

		void SetViewport(VkExtent2D extent, float minDepth, float maxDepth);
		void SetViewport(float x, float y, VkExtent2D extent, float minDepth, float maxDepth);
		void SetViewport(float x, float y, float width, float height, float minDepth, float maxDepth);

		void SetScissor(VkExtent2D extent);
		void SetScissor(int32_t offsetX, int32_t offsetY, VkExtent2D extent);

		void BindPipeline(VkPipeline pipeline, VkPipelineBindPoint bindPoint);
		void BindVertexBuffers(uint32_t firstBinding, uint32_t bindingCount, const VkBuffer* buffers, const VkDeviceSize* offsets);
		void BindIndexBuffer(VkBuffer buffer, VkDeviceSize offset, VkIndexType indexType);
		void BindDescriptorSets(VkPipelineLayout layout, uint32_t firstSet, uint32_t descriptorSetCount, const VkDescriptorSet* descriptorSets, uint32_t dynamicOffsetCount, const uint32_t* dynamicOffsets);
		void BindDescriptorSets(VkPipelineBindPoint pipelineBindPoint, VkPipelineLayout layout, uint32_t firstSet, uint32_t descriptorSetCount, const VkDescriptorSet* descriptorSets, uint32_t dynamicOffsetCount, const uint32_t* dynamicOffsets);

		void Draw(uint32_t vertexCount, uint32_t instanceCount, uint32_t firstVertex, uint32_t firstInstance);
		void DrawIndexed(uint32_t indexCount, uint32_t instanceCount, uint32_t firstIndex, int32_t vertexOffset, uint32_t firstInstance);
		void DrawIndexedIndirect(VkBuffer buffer, VkDeviceSize offset, uint32_t drawCount, uint32_t stride) const;
		void DrawIndexedIndirectCount(VkBuffer buffer, VkDeviceSize offset, VkBuffer countBuffer, VkDeviceSize countBufferOffset, uint32_t maxDrawCount, uint32_t stride) const;
		void FillBuffer(VkBuffer dstBuffer, VkDeviceSize dstOffset, VkDeviceSize size, uint32_t data) const;
		void Dispatch(uint32_t groupX, uint32_t groupY, uint32_t groupZ) const;

		void CopyBuffer(VkBuffer srcBuffer, VkBuffer dstBuffer, uint64_t bufferSize, uint64_t srcOffset = 0, uint64_t dstOffset = 0);
		[[nodiscard]] static VkBufferCopy MakeBufferCopyRegion(uint64_t size, uint64_t srcOffset = 0, uint64_t dstOffset = 0);
		void TransitionImageLayout(VkImage image, VkFormat format, VkImageLayout oldLayout, VkImageLayout newLayout, uint32_t mipLevels);
		void TransitionImageLayout2(VkImage image, VkImageAspectFlags aspectMask, uint32_t mipLevels, VkImageLayout oldLayout, VkImageLayout newLayout) const;
		void CopyBufferToImage(VkBuffer buffer, VkImage image, uint32_t width, uint32_t height, uint32_t depth, uint64_t offset);
		void PipelineBarrier(VkPipelineStageFlags srcStageMask, VkPipelineStageFlags dstStageMask, VkDependencyFlags dependencyFlags, uint32_t memoryBarrierCount, const VkMemoryBarrier* memoryBarriers, uint32_t bufferMemoryBarrierCount, const VkBufferMemoryBarrier* bufferMemoryBarriers, uint32_t imageMemoryBarrierCount, const VkImageMemoryBarrier* imageMemoryBarriers) const;
		void PipelineBarrier2(const VkDependencyInfo& dependencyInfo) const;
		void ComputeBarrier() const;
		// Makes compute-shader writes (e.g. the light cull tile lists) visible to
		// subsequent fragment-shader reads (e.g. the forward transparent pass).
		void ComputeToFragmentBarrier() const;
		// Makes compute-shader writes to indirect draw buffers and count buffers
		// visible to subsequent indirect draw commands and vertex shaders.
		void ComputeToIndirectBarrier() const;
		// Makes transfer writes (e.g. vkCmdFillBuffer clearing indirect counts/stats)
		// visible to subsequent compute shaders.
		void TransferToComputeBarrier() const;
		[[nodiscard]] static VkMemoryBarrier2 MakeComputeMemoryBarrier();
		[[nodiscard]] static VkMemoryBarrier2 MakeComputeToIndirectMemoryBarrier();
		void BlitImage(VkImage srcImage, VkImageLayout srcImageLayout, VkImage dstImage, VkImageLayout dstImageLayout, const VkImageBlit* blit, VkFilter filter);
		void CopyImage(VkImage srcImage, VkImageLayout srcImageLayout, VkImage dstImage, VkImageLayout dstImageLayout, const VkImageCopy& region) const;
		[[nodiscard]] static VkImageCopy MakeFullImageCopyRegion(VkImageAspectFlags srcAspect, VkImageAspectFlags dstAspect, uint32_t width, uint32_t height);
		void PushConstants(VkPipelineLayout layout, VkShaderStageFlags stageFlags, uint32_t offset, uint32_t size, const void* values);

		static void SingleTimeCommands(const std::function<void(std::unique_ptr<CommandBuffer>&)>& callback, Device* device, CommandPool* commandPool, Queue* graphicsQueue);

		[[nodiscard]] VkCommandBuffer Handle() const;

	private:
		CommandBufferCreateInfo m_createInfo;
		VkCommandBuffer			m_commandBuffer = VK_NULL_HANDLE;
	};
}
