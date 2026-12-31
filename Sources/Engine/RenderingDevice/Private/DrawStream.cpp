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

#include "RenderingDevice/DrawStream.hpp"
#include <Common/JobSystem.hpp>
#include <algorithm>
#include <bit>

namespace BetterThanNothing
{
	bool DrawPacketSortKey::operator<(const DrawPacketSortKey& other) const
	{
		if (key != other.key)
			return key < other.key;
		return packetId < other.packetId;
	}

	void DrawStream::Reset(const std::uint32_t newSize)
	{
		m_packets.clear();
		if (newSize > m_packets.capacity())
			m_packets.reserve(newSize);

		m_sortKeys.clear();
		if (newSize > m_sortKeys.capacity())
			m_sortKeys.reserve(newSize);

		m_mdiBuckets.clear();
		ClearIndirectBuffers();
	}

	void DrawStream::SetMdiBuckets(std::vector<MultiDrawIndirectBucket> buckets)
	{
		m_mdiBuckets = std::move(buckets);
	}

	void DrawStream::SetMdiBuckets(const std::span<const MultiDrawIndirectBucket> buckets)
	{
		m_mdiBuckets.assign(buckets.begin(), buckets.end());
	}

	void DrawStream::SetIndirectBuffers(const Handle perObjectIndirectBuffer, const Handle compactedIndirectBuffer, const Handle countBuffer, const Handle instancedIndirectBuffer)
	{
		m_indirectBuffer = perObjectIndirectBuffer;
		m_compactedIndirectBuffer = compactedIndirectBuffer;
		m_countBuffer = countBuffer;
		m_instancedIndirectBuffer = instancedIndirectBuffer;
	}

	void DrawStream::ClearIndirectBuffers()
	{
		m_indirectBuffer = {};
		m_compactedIndirectBuffer = {};
		m_countBuffer = {};
		m_instancedIndirectBuffer = {};
	}

	void DrawStream::Draw(const DrawPacket& drawPacket)
	{
		const auto packetIndex = static_cast<uint32_t>(m_packets.size());
		m_packets.push_back(drawPacket);

		const float	   clampedDist = drawPacket.distanceToCamera > 0.0f ? drawPacket.distanceToCamera : 0.0f;
		const uint64_t quantizedDist = static_cast<uint64_t>(std::bit_cast<uint32_t>(clampedDist) >> 16) & 0xFFFFu;
		const uint64_t meshId = static_cast<uint64_t>(drawPacket.vertexBuffer.GetId()) & 0xFFFFu;
		const uint64_t materialSetId = (drawPacket.descriptorSetCount > 1 ? static_cast<uint64_t>(drawPacket.descriptorSets[1].GetId()) : 0u) & 0xFFFFu;
		const uint64_t pipelineId = static_cast<uint64_t>(drawPacket.pipeline.GetId()) & 0xFFFFu;

		DrawPacketSortKey sortKey{};
		sortKey.packetId = packetIndex;
		if (drawPacket.sortBackToFront)
		{
			const uint64_t invertedDist = 0xFFFFu - quantizedDist;
			sortKey.key = (invertedDist << 48) | (pipelineId << 32) | (materialSetId << 16) | meshId;
		}
		else
		{
			sortKey.key = (pipelineId << 48) | (materialSetId << 32) | (meshId << 16) | quantizedDist;
		}

		m_sortKeys.push_back(sortKey);
	}

	DrawStreamView DrawStream::Build(JobSystem* jobSystem)
	{
		const size_t	 count = m_sortKeys.size();
		JobSystem* const activeJs = jobSystem ? jobSystem : m_jobSystem;

		if (activeJs && activeJs->GetWorkerCount() > 0 && count >= kParallelSortThreshold)
		{
			constexpr size_t minChunkSize = 256u;
			const size_t	 maxChunks = static_cast<size_t>(activeJs->GetWorkerCount()) + 1u;
			const size_t	 numChunks = std::max<size_t>(1u, std::min(maxChunks, (count + minChunkSize - 1u) / minChunkSize));
			const size_t	 chunkSize = (count + numChunks - 1u) / numChunks;

			if (numChunks <= 1u)
			{
				std::sort(m_sortKeys.begin(), m_sortKeys.end());
			}
			else
			{
				activeJs->ParallelFor(
					static_cast<uint32_t>(numChunks),
					[&](const uint32_t chunkIdx) {
						const size_t begin = static_cast<size_t>(chunkIdx) * chunkSize;
						if (begin >= count)
							return;
						const size_t end = std::min(begin + chunkSize, count);
						std::sort(m_sortKeys.begin() + static_cast<std::ptrdiff_t>(begin), m_sortKeys.begin() + static_cast<std::ptrdiff_t>(end));
					},
					1u
				);

				m_sortScratch.resize(count);
				DrawPacketSortKey* src = m_sortKeys.data();
				DrawPacketSortKey* dst = m_sortScratch.data();

				for (size_t width = chunkSize; width < count; width *= 2u)
				{
					const size_t pairCount = (count + 2u * width - 1u) / (2u * width);
					activeJs->ParallelFor(
						static_cast<uint32_t>(pairCount),
						[&](const uint32_t pairIdx) {
							const size_t left = static_cast<size_t>(pairIdx) * 2u * width;
							const size_t mid = std::min(left + width, count);
							const size_t right = std::min(left + 2u * width, count);
							if (mid < right)
								std::merge(src + left, src + mid, src + mid, src + right, dst + left);
							else
								std::copy(src + left, src + right, dst + left);
						},
						1u
					);
					std::swap(src, dst);
				}

				if (src != m_sortKeys.data())
					m_sortKeys.swap(m_sortScratch);
			}
		}
		else
		{
			std::sort(m_sortKeys.begin(), m_sortKeys.end());
		}

		return DrawStreamView{m_packets.data(), m_sortKeys.data(), m_packets.size(), m_indirectBuffer, m_compactedIndirectBuffer, m_countBuffer, m_mdiBuckets, m_instancedIndirectBuffer};
	}

	DrawStreamView::Iterator DrawStreamView::begin() const
	{
		return {m_keys, m_packets};
	}

	DrawStreamView::Iterator DrawStreamView::end() const
	{
		return {m_keys + m_count, m_packets};
	}

	DrawPacket& DrawStreamViewIterator::operator*() const
	{
		return m_packets[m_currentKey->packetId];
	}

	DrawPacket* DrawStreamViewIterator::operator->() const
	{
		return &m_packets[m_currentKey->packetId];
	}

	DrawStreamViewIterator& DrawStreamViewIterator::operator++()
	{
		++m_currentKey;
		return *this;
	}

	DrawStreamViewIterator DrawStreamViewIterator::operator++(int)
	{
		const DrawStreamViewIterator tmp = *this;
		++(*this);
		return tmp;
	}

	bool DrawStreamViewIterator::operator==(const DrawStreamViewIterator& other) const
	{
		return m_currentKey == other.m_currentKey;
	}

	bool DrawStreamViewIterator::operator!=(const DrawStreamViewIterator& other) const
	{
		return m_currentKey != other.m_currentKey;
	}
}
