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

#include <cstdint>
#include <memory>
#include <vector>
#include <vma/vk_mem_alloc.h>
#include <vulkan/vulkan.h>

namespace BetterThanNothing
{
	namespace RenderingApi
	{
		class Allocator;
	}

	struct StagingBufferChunk
	{
		uint32_t sliceIndex = 0;
		uint64_t srcOffset = 0;
		uint64_t dstOffset = 0;
		uint64_t size = 0;
		bool	 submitAfter = false;
	};

	class StagingBuffer
	{
	public:
		/// @param allocator The allocator to use to create/destroy the staging buffer.
		/// @param sizeBytes The fixed staging buffer slice size in bytes.
		explicit StagingBuffer(RenderingApi::Allocator* allocator, uint64_t sizeBytes);
		~StagingBuffer();

		StagingBuffer(const StagingBuffer&) = delete;
		StagingBuffer& operator=(const StagingBuffer&) = delete;
		StagingBuffer(StagingBuffer&& other) = delete;
		StagingBuffer& operator=(StagingBuffer&& other) = delete;

		[[nodiscard]] static std::unique_ptr<StagingBuffer> Create(RenderingApi::Allocator* allocator, uint64_t sizeBytes);

		[[nodiscard]] static uint64_t AlignOffset(uint64_t offset, uint64_t alignment);
		[[nodiscard]] static std::vector<StagingBufferChunk> PlanChunkedUpload(
			uint64_t totalSize,
			uint64_t sliceCapacity,
			uint32_t sliceCount,
			uint32_t initialSliceIndex,
			uint64_t initialSliceOffset,
			uint64_t alignment = 4
		);

		uint64_t			   Stage(const void* data, uint64_t dataSize, uint64_t alignment = 4);
		[[nodiscard]] bool	   CanFit(uint64_t dataSize, uint64_t alignment = 4) const;
		[[nodiscard]] uint64_t GetAvailableSpace(uint64_t alignment = 4) const;
		[[nodiscard]] uint64_t GetSize() const { return m_size; }
		[[nodiscard]] uint64_t GetOffset() const { return m_offset; }
		[[nodiscard]] VkBuffer GetBuffer() const;
		void				   Flush() const;
		void				   Reset();

	private:
		void AllocateBuffer(uint64_t sizeBytes);

		RenderingApi::Allocator* m_allocator;
		VkBuffer				 m_buffer = VK_NULL_HANDLE;
		VmaAllocation			 m_bufferAlloc = VK_NULL_HANDLE;
		VmaAllocationInfo		 m_bufferAllocInfo = {};
		uint64_t				 m_size = 0;
		uint64_t				 m_offset = 0;
	};
}
