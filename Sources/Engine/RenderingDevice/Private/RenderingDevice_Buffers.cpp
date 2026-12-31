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

#include "RenderingDevice/RenderingDevice.hpp"
#include "RenderingDevice_Internals.hpp"

#include "RenderingApi/Resources/Buffer.hpp"
#include "RenderingDevice/BufferDescription.hpp"
#include "RenderingDevice/Handle.hpp"
#include "StagingBuffer.hpp"

#include <Common/Logger.hpp>
#include <Common/RenderSettings.hpp>
#include <RenderingApi.hpp>
#include <chrono>
#include <cmath>
#include <cstring>
#include <limits>

namespace BetterThanNothing
{
	static VmaMemoryUsage Internal_RetrieveMemoryUsage(const BufferMemoryUsage& memoryUsage)
	{
		switch (memoryUsage)
		{
			case BufferMemoryUsage::Auto:
				return VMA_MEMORY_USAGE_AUTO;
			case BufferMemoryUsage::CpuCopy:
				return VMA_MEMORY_USAGE_CPU_COPY;
			case BufferMemoryUsage::CpuOnly:
				return VMA_MEMORY_USAGE_CPU_ONLY;
			case BufferMemoryUsage::GpuOnly:
				return VMA_MEMORY_USAGE_GPU_ONLY;
			case BufferMemoryUsage::CpuToGpu:
				return VMA_MEMORY_USAGE_CPU_TO_GPU;
			case BufferMemoryUsage::GpuToCpu:
				return VMA_MEMORY_USAGE_GPU_TO_CPU;
			case BufferMemoryUsage::None:
			default:
				throw std::runtime_error("Invalid memory usage");
		}
	}

	static bool Internal_CreateBuffer(const BufferDescription& desc, RenderingApi::Buffer* buffer, const RenderingApi::Allocator* allocator)
	{
		VkBufferCreateInfo bufferInfo = {VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
		bufferInfo.size = desc.size;
		bufferInfo.usage = static_cast<VkBufferUsageFlags>(desc.bufferUsage);

		VmaAllocationCreateInfo allocInfo = {};
		allocInfo.usage = Internal_RetrieveMemoryUsage(desc.memoryUsage);

		if (desc.allocationFlags & BufferAllocationFlags::Mapped)
			allocInfo.flags |= VMA_ALLOCATION_CREATE_MAPPED_BIT;
		if (desc.allocationFlags & BufferAllocationFlags::Dedicated)
			allocInfo.flags |= VMA_ALLOCATION_CREATE_DEDICATED_MEMORY_BIT;
		if (desc.allocationFlags & BufferAllocationFlags::HostAccessSequentialWrite)
			allocInfo.flags |= VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT;
		if (desc.allocationFlags & BufferAllocationFlags::HostAccessRandom)
			allocInfo.flags |= VMA_ALLOCATION_CREATE_HOST_ACCESS_RANDOM_BIT;

		if (allocator->CreateBuffer(&bufferInfo, &allocInfo, &buffer->value, &buffer->allocation, &buffer->allocInfo) != VK_SUCCESS)
			return false;

		buffer->size = desc.size;

		return true;
	}

	Handle RenderingDevice::CreateBuffer(const BufferDescription& desc)
	{
		const Handle handle = m_self->buffers.Allocate();

		if (!Internal_CreateBuffer(desc, m_self->buffers.Get(handle), m_self->allocator.get()))
		{
			m_self->buffers.Destroy(handle);
			throw std::runtime_error("Failed to create Vulkan buffer!");
		}

		return handle;
	}

	Handle RenderingDevice::CreateUniformBuffer(const size_t size)
	{
		BufferDescription desc{};
		desc.size = size;
		desc.bufferUsage = BufferUsageFlags::Uniform;
		desc.memoryUsage = BufferMemoryUsage::Auto;
		desc.allocationFlags = BufferAllocationFlags::HostAccessSequentialWrite | BufferAllocationFlags::Mapped;

		return CreateBuffer(desc);
	}

	Handle RenderingDevice::CreateStorageBuffer(const size_t size)
	{
		BufferDescription desc{};
		desc.size = size;
		desc.bufferUsage = BufferUsageFlags::Storage;
		desc.memoryUsage = BufferMemoryUsage::Auto;
		desc.allocationFlags = BufferAllocationFlags::HostAccessSequentialWrite | BufferAllocationFlags::Mapped;

		return CreateBuffer(desc);
	}

	Handle RenderingDevice::CreateDeviceStorageBuffer(const size_t size)
	{
		BufferDescription desc{};
		desc.size = size;
		desc.bufferUsage = BufferUsageFlags::Storage | BufferUsageFlags::TransferDst;
		desc.memoryUsage = BufferMemoryUsage::GpuOnly;

		return CreateBuffer(desc);
	}

	Handle RenderingDevice::CreateIndirectBuffer(const size_t size)
	{
		BufferDescription desc{};
		desc.size = size;
		desc.bufferUsage = BufferUsageFlags::Indirect | BufferUsageFlags::Storage | BufferUsageFlags::TransferDst;
		desc.memoryUsage = BufferMemoryUsage::GpuOnly;

		return CreateBuffer(desc);
	}

	Handle RenderingDevice::CreateReadbackBuffer(const size_t size)
	{
		BufferDescription desc{};
		desc.size = size;
		desc.bufferUsage = BufferUsageFlags::Storage | BufferUsageFlags::TransferDst;
		desc.memoryUsage = BufferMemoryUsage::Auto;
		desc.allocationFlags = BufferAllocationFlags::HostAccessRandom | BufferAllocationFlags::Mapped;

		return CreateBuffer(desc);
	}

	Handle RenderingDevice::CreateEmptyVertexBuffer(const size_t size)
	{
		BufferDescription desc{};
		desc.size = size;
		desc.bufferUsage = BufferUsageFlags::TransferDst | BufferUsageFlags::Vertex;
		if (m_self->device->IsRayQuerySupported())
			desc.bufferUsage = desc.bufferUsage | BufferUsageFlags::ShaderDeviceAddress | BufferUsageFlags::AccelerationStructureBuildInputReadOnly;
		desc.memoryUsage = BufferMemoryUsage::GpuOnly;

		return CreateBuffer(desc);
	}

	Handle RenderingDevice::CreateEmptyIndexBuffer(const size_t size)
	{
		BufferDescription desc{};
		desc.size = size;
		desc.bufferUsage = BufferUsageFlags::TransferDst | BufferUsageFlags::Index;
		if (m_self->device->IsRayQuerySupported())
			desc.bufferUsage = desc.bufferUsage | BufferUsageFlags::ShaderDeviceAddress | BufferUsageFlags::AccelerationStructureBuildInputReadOnly;
		desc.memoryUsage = BufferMemoryUsage::GpuOnly;

		return CreateBuffer(desc);
	}

	Handle RenderingDevice::CreateVertexBuffer(const void* data, const size_t size)
	{
		const Handle handle = CreateEmptyVertexBuffer(size);

		if (!StageDataToBuffer(handle, data, size, 0))
		{
			DestroyBuffer(handle);
			throw std::runtime_error("Failed to copy data to vertex buffer!");
		}

		return handle;
	}

	Handle RenderingDevice::CreateIndexBuffer(const void* data, const size_t size)
	{
		const Handle handle = CreateEmptyIndexBuffer(size);

		if (!StageDataToBuffer(handle, data, size, 0))
		{
			DestroyBuffer(handle);
			throw std::runtime_error("Failed to copy data to index buffer!");
		}

		return handle;
	}

	GeometryBufferAllocation RenderingDevice::AllocateGeometryBuffers(
		const void*		vertexData,
		const uint32_t	vertexCount,
		const uint32_t	vertexStride,
		const uint32_t* indexData,
		const uint32_t	indexCount)
	{
		if (vertexData == nullptr || vertexCount == 0u || vertexStride == 0u || indexData == nullptr || indexCount == 0u)
			throw std::invalid_argument("AllocateGeometryBuffers requires non-empty vertex and index data");
		if ((vertexStride % 4u) != 0u)
			throw std::invalid_argument("AllocateGeometryBuffers requires vertexStride to be a multiple of 4 bytes");

		const auto				 startTime = std::chrono::steady_clock::now();
		GeometryBufferAllocation out{};

		if (m_self->enableUberGeometryBuffers)
		{
			std::lock_guard lock(m_self->uberGeometryMutex);

			UberVertexPool* vertexPool = nullptr;
			for (UberVertexPool& pool : m_self->uberVertexPools)
			{
				if (pool.stride == vertexStride)
				{
					vertexPool = &pool;
					break;
				}
			}
			if (!vertexPool)
			{
				const uint32_t defaultVerts = static_cast<uint32_t>(std::max<uint64_t>(1u, RenderingDeviceInternals::kDefaultUberVertexChunkBytes / vertexStride));
				m_self->uberVertexPools.push_back(UberVertexPool{
					.stride = vertexStride,
					.allocator = UberBufferAllocator(vertexStride, defaultVerts, static_cast<uint32_t>(std::numeric_limits<int32_t>::max())),
					.chunks = {},
				});
				vertexPool = &m_self->uberVertexPools.back();
			}

			UberBufferAllocator::Allocation vAlloc{};
			bool							hasVAlloc = false;
			bool							createdVbChunk = false;
			UberBufferAllocator::Allocation iAlloc{};
			bool							hasIAlloc = false;
			bool							createdIbChunk = false;

			auto rollbackAll = [&]() noexcept {
				if (createdIbChunk)
				{
					DestroyBuffer(m_self->uberIndexChunks.back());
					m_self->uberIndexChunks.pop_back();
					createdIbChunk = false;
				}
				if (hasIAlloc)
				{
					m_self->uberIndexAllocator.RollbackAllocation(iAlloc);
					hasIAlloc = false;
				}
				if (createdVbChunk)
				{
					DestroyBuffer(vertexPool->chunks.back());
					vertexPool->chunks.pop_back();
					createdVbChunk = false;
				}
				if (hasVAlloc)
				{
					vertexPool->allocator.RollbackAllocation(vAlloc);
					hasVAlloc = false;
				}
			};

			try
			{
				vAlloc = vertexPool->allocator.Allocate(vertexCount);
				hasVAlloc = true;
				if (vAlloc.createdNewChunk)
				{
					const Handle newVb = CreateEmptyVertexBuffer(vAlloc.newChunkByteSize);
					try
					{
						vertexPool->chunks.push_back(newVb);
					}
					catch (...)
					{
						DestroyBuffer(newVb);
						throw;
					}
					createdVbChunk = true;
				}

				iAlloc = m_self->uberIndexAllocator.Allocate(indexCount);
				hasIAlloc = true;
				if (iAlloc.createdNewChunk)
				{
					const Handle newIb = CreateEmptyIndexBuffer(iAlloc.newChunkByteSize);
					try
					{
						m_self->uberIndexChunks.push_back(newIb);
					}
					catch (...)
					{
						DestroyBuffer(newIb);
						throw;
					}
					createdIbChunk = true;
				}

				const Handle vbHandle = vertexPool->chunks[vAlloc.chunkIndex];
				const Handle ibHandle = m_self->uberIndexChunks[iAlloc.chunkIndex];

				if (!StageDataToBuffer(vbHandle, vertexData, vAlloc.byteSize, vAlloc.byteOffset) ||
					!StageDataToBuffer(ibHandle, indexData, iAlloc.byteSize, iAlloc.byteOffset))
					throw std::runtime_error("Failed to stage mesh geometry into uber buffers!");

				out.vertexBuffer = vbHandle;
				out.vertexCount = vAlloc.elementCount;
				out.vertexOffset = static_cast<int32_t>(vAlloc.elementOffset);
				out.vertexByteOffset = vAlloc.byteOffset;
				out.indexBuffer = ibHandle;
				out.indexCount = iAlloc.elementCount;
				out.firstIndex = iAlloc.elementOffset;
				out.indexByteOffset = iAlloc.byteOffset;
				out.usesUberBuffer = true;
			}
			catch (...)
			{
				rollbackAll();
				throw;
			}

			const auto endTime = std::chrono::steady_clock::now();
			m_self->meshBufferCreateMs += std::chrono::duration<double, std::milli>(endTime - startTime).count();
			return out;
		}

		const size_t vertexBufferSize = static_cast<size_t>(vertexCount) * vertexStride;
		const size_t indexBufferSize = static_cast<size_t>(indexCount) * sizeof(uint32_t);
		out.vertexBuffer = CreateVertexBuffer(vertexData, vertexBufferSize);
		try
		{
			out.indexBuffer = CreateIndexBuffer(indexData, indexBufferSize);
		}
		catch (...)
		{
			DestroyBuffer(out.vertexBuffer);
			throw;
		}
		out.vertexCount = vertexCount;
		out.vertexOffset = 0;
		out.vertexByteOffset = 0u;
		out.indexCount = indexCount;
		out.firstIndex = 0u;
		out.indexByteOffset = 0u;
		out.usesUberBuffer = false;

		const auto		endTime = std::chrono::steady_clock::now();
		std::lock_guard lock(m_self->uberGeometryMutex);
		++m_self->standaloneMeshCount;
		m_self->meshBufferCreateMs += std::chrono::duration<double, std::milli>(endTime - startTime).count();
		return out;
	}

	void RenderingDevice::DestroyGeometryBuffers(const GeometryBufferAllocation& allocation)
	{
		if (allocation.usesUberBuffer)
			return;
		if (allocation.vertexBuffer.IsValid() && m_self->buffers.Has(allocation.vertexBuffer))
			DestroyBuffer(allocation.vertexBuffer);
		if (allocation.indexBuffer.IsValid() && m_self->buffers.Has(allocation.indexBuffer))
			DestroyBuffer(allocation.indexBuffer);
	}

	void RenderingDevice::ResetUberGeometryBuffers()
	{
		std::lock_guard lock(m_self->uberGeometryMutex);
		for (UberVertexPool& pool : m_self->uberVertexPools)
		{
			for (const Handle& vb : pool.chunks)
			{
				if (vb.IsValid() && m_self->buffers.Has(vb))
					DestroyBuffer(vb);
			}
			pool.chunks.clear();
			pool.allocator.Reset();
		}
		m_self->uberVertexPools.clear();

		for (const Handle& ib : m_self->uberIndexChunks)
		{
			if (ib.IsValid() && m_self->buffers.Has(ib))
				DestroyBuffer(ib);
		}
		m_self->uberIndexChunks.clear();
		m_self->uberIndexAllocator.Reset();
		m_self->standaloneMeshCount = 0u;
		m_self->meshBufferCreateMs = 0.0;
	}

	UberGeometryStats RenderingDevice::GetUberGeometryStats() const
	{
		std::lock_guard	  lock(m_self->uberGeometryMutex);
		UberGeometryStats stats{};
		for (const UberVertexPool& pool : m_self->uberVertexPools)
		{
			const UberBufferAllocator::Stats s = pool.allocator.GetStats();
			stats.vertex.chunkCount += s.chunkCount;
			stats.vertex.allocationCount += s.allocationCount;
			stats.vertex.usedElements += s.usedElements;
			stats.vertex.capacityElements += s.capacityElements;
			stats.vertex.usedBytes += s.usedBytes;
			stats.vertex.capacityBytes += s.capacityBytes;
		}
		stats.index = m_self->uberIndexAllocator.GetStats();
		stats.standaloneMeshCount = m_self->standaloneMeshCount;
		stats.totalBufferCreateMs = m_self->meshBufferCreateMs;
		return stats;
	}

	bool RenderingDevice::StageDataToBuffer(const Handle& dstBufferHandle, const void* data, const size_t size, const uint64_t dstBaseOffset)
	{
		if (data == nullptr || size == 0 || !m_self->buffers.Has(dstBufferHandle))
			return false;

		const RenderingApi::Buffer* dstBuf = m_self->buffers.Get(dstBufferHandle);
		if (dstBaseOffset > dstBuf->size || size > dstBuf->size - dstBaseOffset)
			return false;

		const VkBuffer dstBuffer = dstBuf->value;
		const auto*	   srcBytes = static_cast<const uint8_t*>(data);

		constexpr uint64_t kAlignment = 4;
		uint64_t		   srcCopied = 0;
		uint64_t		   remaining = size;

		while (remaining > 0)
		{
			UploadSlice& activeSlice = m_self->uploadSlices[m_self->activeUploadSlice];
			if (activeSlice.recording && activeSlice.stagingBuffer->GetAvailableSpace(kAlignment) == 0)
				Internal_SubmitActiveUploadSlice();

			Internal_BeginActiveUploadSlice();

			UploadSlice&   slice = m_self->uploadSlices[m_self->activeUploadSlice];
			const uint64_t chunkSize = std::min(remaining, slice.stagingBuffer->GetAvailableSpace(kAlignment));
			const uint64_t srcOffset = slice.stagingBuffer->Stage(srcBytes + srcCopied, chunkSize, kAlignment);

			slice.commandBuffer->CopyBuffer(slice.stagingBuffer->GetBuffer(), dstBuffer, chunkSize, srcOffset, dstBaseOffset + srcCopied);

			srcCopied += chunkSize;
			remaining -= chunkSize;

			if (remaining > 0)
				Internal_SubmitActiveUploadSlice();
		}

		if (m_self->uploadBatchDepth == 0)
			Internal_FlushUploadBuffer();

		return true;
	}

	bool RenderingDevice::CopyDataToBuffer(const Handle& dstBufferHandle, const void* data, const size_t size)
	{
		if (data == nullptr || size == 0 || !m_self->buffers.Has(dstBufferHandle))
			return false;

		const RenderingApi::Buffer* buffer = m_self->buffers.Get(dstBufferHandle);
		if (buffer->allocInfo.pMappedData == nullptr || size > buffer->size)
			return false;

		std::memcpy(buffer->allocInfo.pMappedData, data, size);

		return true;
	}

	bool RenderingDevice::FlushBuffer(const Handle& bufferHandle, const size_t offset, const size_t size)
	{
		if (!m_self->buffers.Has(bufferHandle))
			return false;

		const RenderingApi::Buffer* buffer = m_self->buffers.Get(bufferHandle);
		if (buffer->allocInfo.pMappedData == nullptr || size == 0 || offset > buffer->size || size > buffer->size - offset)
			return false;

		// VMA does not guarantee host-coherent memory for mapped sequential-write
		// allocations. Flush explicitly so the GPU cannot observe stale contents.
		return m_self->allocator->FlushAllocation(buffer->allocation, offset, size) == VK_SUCCESS;
	}

	bool RenderingDevice::InvalidateBuffer(const Handle& bufferHandle, const size_t offset, const size_t size)
	{
		if (!m_self->buffers.Has(bufferHandle))
			return false;

		const RenderingApi::Buffer* buffer = m_self->buffers.Get(bufferHandle);
		if (buffer->allocInfo.pMappedData == nullptr || size == 0 || offset > buffer->size || size > buffer->size - offset)
			return false;

		// Ensure GPU writes to mapped readback buffers are visible to the CPU.
		return m_self->allocator->InvalidateAllocation(buffer->allocation, offset, size) == VK_SUCCESS;
	}

	void RenderingDevice::DestroyBuffer(const Handle& handle)
	{
		if (!m_self->buffers.Has(handle))
			throw std::runtime_error("Invalid buffer handle!");

		const RenderingApi::Buffer* buffer = m_self->buffers.Get(handle);
		const VkBuffer				vkBuffer = buffer->value;
		const VmaAllocation			allocation = buffer->allocation;
		m_self->buffers.Destroy(handle);

		RenderingApi::Allocator* allocator = m_self->allocator.get();
		Internal_EnqueueDeletion([allocator, vkBuffer, allocation]() {
			allocator->DestroyBuffer(vkBuffer, allocation);
		});
	}

	RenderingApi::Buffer* RenderingDevice::GetBuffer(const Handle& handle)
	{
		if (!m_self->buffers.Has(handle))
			throw std::runtime_error("Invalid buffer handle!");
		return m_self->buffers.Get(handle);
	}

	void* RenderingDevice::GetBufferData(const Handle& handle)
	{
		if (!m_self->buffers.Has(handle))
			throw std::runtime_error("Invalid buffer handle!");

		return m_self->buffers.Get(handle)->allocInfo.pMappedData;
	}
}
