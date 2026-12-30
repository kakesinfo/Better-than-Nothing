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

#include "StagingBuffer.hpp"

#include "RenderingApi/Core/Allocator.hpp"
#include <algorithm>
#include <cstring>
#include <stdexcept>

namespace BetterThanNothing
{
	StagingBuffer::StagingBuffer(RenderingApi::Allocator* allocator, const uint64_t sizeBytes) : m_allocator(allocator)
	{
		AllocateBuffer(sizeBytes);
	}

	StagingBuffer::~StagingBuffer()
	{
		if (m_allocator && m_buffer != VK_NULL_HANDLE)
			m_allocator->DestroyBuffer(m_buffer, m_bufferAlloc);
	}

	void StagingBuffer::AllocateBuffer(const uint64_t sizeBytes)
	{
		if (sizeBytes == 0)
			throw std::runtime_error("Staging buffer size must be greater than zero");

		if (m_allocator && m_buffer != VK_NULL_HANDLE)
		{
			m_allocator->DestroyBuffer(m_buffer, m_bufferAlloc);
			m_buffer = VK_NULL_HANDLE;
			m_bufferAlloc = VK_NULL_HANDLE;
			m_bufferAllocInfo = {};
		}

		m_size = sizeBytes;

		VkBufferCreateInfo bufferInfo = {VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
		bufferInfo.size = m_size;
		bufferInfo.usage = VK_BUFFER_USAGE_TRANSFER_SRC_BIT;

		VmaAllocationCreateInfo allocInfo = {};
		allocInfo.usage = VMA_MEMORY_USAGE_AUTO;
		allocInfo.flags = VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT | VMA_ALLOCATION_CREATE_MAPPED_BIT;

		if (m_allocator->CreateBuffer(&bufferInfo, &allocInfo, &m_buffer, &m_bufferAlloc, &m_bufferAllocInfo) != VK_SUCCESS)
			throw std::runtime_error("Failed to create staging buffer");

		if (!m_bufferAllocInfo.pMappedData)
			throw std::runtime_error("Failed to map staging buffer");
	}

	std::unique_ptr<StagingBuffer> StagingBuffer::Create(RenderingApi::Allocator* allocator, const uint64_t sizeBytes)
	{
		return std::make_unique<StagingBuffer>(allocator, sizeBytes);
	}

	uint64_t StagingBuffer::AlignOffset(const uint64_t offset, const uint64_t alignment)
	{
		const uint64_t alignMask = alignment > 1 ? (alignment - 1) : 0;
		return (offset + alignMask) & ~alignMask;
	}

	std::vector<StagingBufferChunk> StagingBuffer::PlanChunkedUpload(
		const uint64_t totalSize,
		const uint64_t sliceCapacity,
		const uint32_t sliceCount,
		const uint32_t initialSliceIndex,
		const uint64_t initialSliceOffset,
		const uint64_t alignment
	)
	{
		std::vector<StagingBufferChunk> chunks;
		if (totalSize == 0 || sliceCapacity == 0 || sliceCount == 0)
			return chunks;

		uint32_t sliceIndex = initialSliceIndex % sliceCount;
		uint64_t sliceOffset = initialSliceOffset;
		uint64_t dstOffset = 0;
		uint64_t remaining = totalSize;

		while (remaining > 0)
		{
			uint64_t alignedOffset = AlignOffset(sliceOffset, alignment);
			if (alignedOffset >= sliceCapacity)
			{
				sliceIndex = (sliceIndex + 1) % sliceCount;
				sliceOffset = 0;
				alignedOffset = 0;
			}

			const uint64_t available = sliceCapacity - alignedOffset;
			const uint64_t chunkSize = std::min(remaining, available);

			StagingBufferChunk chunk{};
			chunk.sliceIndex = sliceIndex;
			chunk.srcOffset = alignedOffset;
			chunk.dstOffset = dstOffset;
			chunk.size = chunkSize;

			dstOffset += chunkSize;
			remaining -= chunkSize;
			sliceOffset = alignedOffset + chunkSize;

			if (remaining > 0)
			{
				chunk.submitAfter = true;
				sliceIndex = (sliceIndex + 1) % sliceCount;
				sliceOffset = 0;
			}

			chunks.push_back(chunk);
		}

		return chunks;
	}

	bool StagingBuffer::CanFit(const uint64_t dataSize, const uint64_t alignment) const
	{
		return dataSize <= GetAvailableSpace(alignment);
	}

	uint64_t StagingBuffer::GetAvailableSpace(const uint64_t alignment) const
	{
		const uint64_t alignedOffset = AlignOffset(m_offset, alignment);
		return alignedOffset <= m_size ? (m_size - alignedOffset) : 0;
	}

	uint64_t StagingBuffer::Stage(const void* data, const uint64_t dataSize, const uint64_t alignment)
	{
		const uint64_t alignedOffset = AlignOffset(m_offset, alignment);

		if (alignedOffset > m_size || dataSize > m_size - alignedOffset)
			throw std::runtime_error("Staging buffer slice capacity exceeded");

		auto* destination = static_cast<uint8_t*>(m_bufferAllocInfo.pMappedData) + alignedOffset;

		std::memcpy(destination, data, dataSize);

		m_offset = alignedOffset + dataSize;

		return alignedOffset;
	}

	VkBuffer StagingBuffer::GetBuffer() const
	{
		return m_buffer;
	}

	void StagingBuffer::Flush() const
	{
		if (m_offset == 0)
			return;

		if (m_allocator->FlushAllocation(m_bufferAlloc, 0, m_offset) != VK_SUCCESS)
			throw std::runtime_error("Failed to flush staging buffer allocation");
	}

	void StagingBuffer::Reset()
	{
		m_offset = 0;
	}
}
