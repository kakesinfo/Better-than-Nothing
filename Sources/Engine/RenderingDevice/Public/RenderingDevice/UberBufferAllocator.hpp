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

#include <algorithm>
#include <cassert>
#include <cstdint>
#include <limits>
#include <stdexcept>
#include <vector>

namespace BetterThanNothing
{
	// Deterministic, GPU-agnostic chunked bump allocator for uber vertex/index buffers.
	// Uses strict first-fit search over chunks in creation order so identical allocation
	// sequences always produce identical (chunkIndex, elementOffset, byteOffset) results.
	class UberBufferAllocator
	{
	public:
		struct Allocation
		{
			uint32_t chunkIndex = 0u;
			uint32_t elementOffset = 0u;
			uint32_t elementCount = 0u;
			uint64_t byteOffset = 0u;
			uint64_t byteSize = 0u;
			bool	 createdNewChunk = false;
			uint64_t newChunkByteSize = 0u;
		};

		struct Stats
		{
			uint32_t chunkCount = 0u;
			uint32_t allocationCount = 0u;
			uint64_t usedElements = 0u;
			uint64_t capacityElements = 0u;
			uint64_t usedBytes = 0u;
			uint64_t capacityBytes = 0u;
		};

		UberBufferAllocator(
			const uint64_t elementStride,
			const uint32_t defaultChunkElements,
			const uint32_t maxElementOffset = std::numeric_limits<uint32_t>::max())
			: m_elementStride(elementStride),
			  m_defaultChunkElements(std::max<uint32_t>(1u, defaultChunkElements)),
			  m_maxElementOffset(maxElementOffset)
		{
			if (m_elementStride == 0u)
				throw std::invalid_argument("UberBufferAllocator elementStride must be > 0");
		}

		[[nodiscard]] Allocation Allocate(const uint32_t elementCount)
		{
			if (elementCount == 0u)
				throw std::invalid_argument("UberBufferAllocator cannot allocate 0 elements");

			const uint64_t maxOffset = static_cast<uint64_t>(m_maxElementOffset);
			if (static_cast<uint64_t>(elementCount) > maxOffset)
				throw std::overflow_error("UberBufferAllocator allocation exceeds maxElementOffset");

			for (uint32_t i = 0u; i < static_cast<uint32_t>(m_chunks.size()); ++i)
			{
				Chunk& chunk = m_chunks[i];
				if (chunk.capacityElements - chunk.usedElements >= static_cast<uint64_t>(elementCount) &&
					chunk.usedElements + static_cast<uint64_t>(elementCount) <= maxOffset)
				{
					const uint32_t offset = static_cast<uint32_t>(chunk.usedElements);
					chunk.usedElements += elementCount;
					++m_allocationCount;
					return Allocation{
						.chunkIndex = i,
						.elementOffset = offset,
						.elementCount = elementCount,
						.byteOffset = static_cast<uint64_t>(offset) * m_elementStride,
						.byteSize = static_cast<uint64_t>(elementCount) * m_elementStride,
						.createdNewChunk = false,
						.newChunkByteSize = 0u,
					};
				}
			}

			const uint32_t chunkCap = std::max(m_defaultChunkElements, elementCount);
			const uint32_t chunkIndex = static_cast<uint32_t>(m_chunks.size());
			m_chunks.push_back(Chunk{
				.capacityElements = chunkCap,
				.usedElements = elementCount,
			});
			++m_allocationCount;

			return Allocation{
				.chunkIndex = chunkIndex,
				.elementOffset = 0u,
				.elementCount = elementCount,
				.byteOffset = 0u,
				.byteSize = static_cast<uint64_t>(elementCount) * m_elementStride,
				.createdNewChunk = true,
				.newChunkByteSize = static_cast<uint64_t>(chunkCap) * m_elementStride,
			};
		}

		// Rolls back the most recently appended chunk (e.g., if GPU buffer creation failed).
		// Must only be called immediately after Allocate() returned createdNewChunk == true.
		void RollbackLastChunk() noexcept
		{
			if (m_chunks.empty())
				return;
			m_chunks.pop_back();
			if (m_allocationCount > 0u)
				--m_allocationCount;
		}

		void RollbackAllocation(const Allocation& alloc) noexcept
		{
			if (alloc.chunkIndex >= m_chunks.size())
				return;
			if (alloc.createdNewChunk && alloc.chunkIndex + 1u == m_chunks.size())
			{
				RollbackLastChunk();
				return;
			}
			Chunk& chunk = m_chunks[alloc.chunkIndex];
			const bool isLifoTail = (chunk.usedElements == static_cast<uint64_t>(alloc.elementOffset) + alloc.elementCount);
			assert(isLifoTail && "UberBufferAllocator::RollbackAllocation requires LIFO order within a chunk");
			if (isLifoTail)
			{
				chunk.usedElements = alloc.elementOffset;
				if (m_allocationCount > 0u)
					--m_allocationCount;
			}
		}

		void Reset() noexcept
		{
			m_chunks.clear();
			m_allocationCount = 0u;
		}

		[[nodiscard]] Stats GetStats() const noexcept
		{
			Stats stats{};
			stats.chunkCount = static_cast<uint32_t>(m_chunks.size());
			stats.allocationCount = m_allocationCount;
			for (const Chunk& chunk : m_chunks)
			{
				stats.usedElements += chunk.usedElements;
				stats.capacityElements += chunk.capacityElements;
			}
			stats.usedBytes = stats.usedElements * m_elementStride;
			stats.capacityBytes = stats.capacityElements * m_elementStride;
			return stats;
		}

	private:
		struct Chunk
		{
			uint64_t capacityElements = 0u;
			uint64_t usedElements = 0u;
		};

		uint64_t		   m_elementStride = 1u;
		uint32_t		   m_defaultChunkElements = 1u;
		uint32_t		   m_maxElementOffset = std::numeric_limits<uint32_t>::max();
		uint32_t		   m_allocationCount = 0u;
		std::vector<Chunk> m_chunks;
	};
}
