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

#include "Handle.hpp"
#include "Types.hpp"

#include <Common/EShaderType.hpp>
#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <span>
#include <type_traits>
#include <vector>

namespace BetterThanNothing
{
	class DrawStreamView;
	class DrawStreamViewIterator;
	class JobSystem;

	// Layout-identical to VkDrawIndexedIndirectCommand (20 bytes).
	struct DrawIndexedIndirectCommand
	{
		uint32_t indexCount = 0;
		uint32_t instanceCount = 0;
		uint32_t firstIndex = 0;
		int32_t	 vertexOffset = 0;
		uint32_t firstInstance = 0;
	};
	static_assert(sizeof(DrawIndexedIndirectCommand) == 20);

	struct DrawPacket
	{
		static constexpr uint32_t MaxDescriptorSets = 4;
		static constexpr uint32_t MaxDynamicOffsets = 4;
		static constexpr uint32_t MaxPushConstantSize = 128;

		Handle									   pipeline{};
		Handle									   pipelineLayout{};
		Handle									   vertexBuffer{};
		Handle									   indexBuffer{};
		uint32_t								   indexCount = 0;
		uint32_t								   firstIndex = 0;
		int32_t									   vertexOffset = 0;
		uint32_t								   instanceCount = 1;
		uint32_t								   firstInstance = 0;
		uint32_t								   indirectCommandIndex = UINT32_MAX;
		bool									   useInstancedIndirectBuffer = false;
		std::array<Handle, MaxDescriptorSets>	   descriptorSets{};
		uint32_t								   descriptorSetCount = 0;
		std::array<uint32_t, MaxDynamicOffsets>	   dynamicOffsets{};
		uint32_t								   dynamicOffsetCount = 0;
		std::array<std::byte, MaxPushConstantSize> pushConstantData{};
		uint32_t								   pushConstantSize = 0;
		ShaderStageFlags						   pushConstantStages = ShaderStageFlags::Vertex;
		float									   distanceToCamera = 0.0f;
		bool									   sortBackToFront = false;

		template <typename T>
		void SetPushConstant(const T& value, const ShaderStageFlags stages = ShaderStageFlags::Vertex)
		{
			static_assert(std::is_trivially_copyable_v<T>, "Push constant data must be trivially copyable");
			static_assert(sizeof(T) <= MaxPushConstantSize, "Push constant exceeds 128-byte minimum Vulkan guarantee");
			std::memcpy(pushConstantData.data(), &value, sizeof(T));
			pushConstantSize = static_cast<uint32_t>(sizeof(T));
			pushConstantStages = stages;
		}
	};
	static_assert(std::is_trivially_copyable_v<DrawPacket>, "DrawPacket must be trivially copyable (no heap allocations)");

	// Bucket of GPU-culled draws executed by a single vkCmdDrawIndexedIndirectCount call.
	struct MultiDrawIndirectBucket
	{
		Handle												pipeline{};
		Handle												pipelineLayout{};
		Handle												vertexBuffer{};
		Handle												indexBuffer{};
		Handle												globalDescriptorSet{};
		Handle												set1DescriptorSet{};
		std::array<uint32_t, DrawPacket::MaxDynamicOffsets> dynamicOffsets{};
		uint32_t											dynamicOffsetCount = 0u;
		uint32_t											bucketIndex = 0u;
		uint32_t											firstCommand = 0u;
		uint32_t											maxDrawCount = 0u;
	};
	static_assert(std::is_trivially_copyable_v<MultiDrawIndirectBucket>, "MultiDrawIndirectBucket must be trivially copyable");

	// Tracks last-bound descriptor sets and set-0 dynamic offsets within a single
	// ExecuteDrawStream call so redundant binds are skipped while offset or layout
	// changes always trigger a rebind.
	struct DrawStreamDescriptorBindCache
	{
		Handle												lastPipelineLayout{};
		std::array<Handle, DrawPacket::MaxDescriptorSets>	lastDescriptorSets{};
		std::array<uint32_t, DrawPacket::MaxDynamicOffsets> lastSet0DynamicOffsets{};
		uint32_t											lastSet0DynamicOffsetCount = 0u;

		bool OnPipelineLayout(const Handle layout) noexcept
		{
			if (lastPipelineLayout == layout)
				return false;
			lastPipelineLayout = layout;
			lastDescriptorSets.fill({});
			lastSet0DynamicOffsetCount = 0u;
			return true;
		}

		bool ShouldBindDescriptorSet(
			const uint32_t										setIdx,
			const Handle										setHandle,
			const std::array<uint32_t, DrawPacket::MaxDynamicOffsets>& dynamicOffsets,
			uint32_t											dynamicOffsetCount) noexcept
		{
			if (!setHandle.IsValid() || setIdx >= DrawPacket::MaxDescriptorSets)
				return false;

			dynamicOffsetCount = std::min(dynamicOffsetCount, DrawPacket::MaxDynamicOffsets);
			bool offsetsChanged = false;
			if (setIdx == 0u)
			{
				offsetsChanged = (dynamicOffsetCount != lastSet0DynamicOffsetCount);
				if (!offsetsChanged)
				{
					for (uint32_t o = 0u; o < dynamicOffsetCount; ++o)
					{
						if (dynamicOffsets[o] != lastSet0DynamicOffsets[o])
						{
							offsetsChanged = true;
							break;
						}
					}
				}
			}

			if (lastDescriptorSets[setIdx] == setHandle && !offsetsChanged)
				return false;

			lastDescriptorSets[setIdx] = setHandle;
			if (setIdx == 0u)
			{
				lastSet0DynamicOffsets = dynamicOffsets;
				lastSet0DynamicOffsetCount = dynamicOffsetCount;
			}
			return true;
		}
	};

	struct DrawPacketSortKey
	{
		uint32_t packetId = 0;
		uint64_t key = 0;

		bool operator<(const DrawPacketSortKey& other) const;
	};

	class DrawStream
	{
	public:
		static constexpr size_t kParallelSortThreshold = 1024u;

		DrawStream() = default;
		~DrawStream() = default;

		void						 SetJobSystem(JobSystem* jobSystem) noexcept { m_jobSystem = jobSystem; }
		void						 Reset(std::uint32_t newSize);
		void						 Draw(const DrawPacket& drawPacket);
		void						 SetIndirectBuffers(Handle perObjectIndirectBuffer, Handle compactedIndirectBuffer = {}, Handle countBuffer = {}, Handle instancedIndirectBuffer = {});
		void						 ClearIndirectBuffers();
		[[nodiscard]] Handle		 GetIndirectBuffer() const { return m_indirectBuffer; }
		[[nodiscard]] Handle		 GetCompactedIndirectBuffer() const { return m_compactedIndirectBuffer; }
		[[nodiscard]] Handle		 GetCountBuffer() const { return m_countBuffer; }
		[[nodiscard]] Handle		 GetInstancedIndirectBuffer() const { return m_instancedIndirectBuffer; }
		[[nodiscard]] bool			 IsIndirectEnabled() const { return m_indirectBuffer.IsValid(); }
		void										SetMdiBuckets(std::vector<MultiDrawIndirectBucket> buckets);
		void										SetMdiBuckets(std::span<const MultiDrawIndirectBucket> buckets);
		[[nodiscard]] const std::vector<MultiDrawIndirectBucket>& GetMdiBuckets() const noexcept { return m_mdiBuckets; }
		[[nodiscard]] DrawStreamView				Build(JobSystem* jobSystem = nullptr);
		[[nodiscard]] bool							Empty() const { return m_packets.empty() && m_mdiBuckets.empty(); }
		[[nodiscard]] size_t						Size() const { return m_packets.size(); }

	private:
		JobSystem*							 m_jobSystem = nullptr;
		std::vector<DrawPacket>				 m_packets;
		std::vector<DrawPacketSortKey>		 m_sortKeys;
		std::vector<DrawPacketSortKey>		 m_sortScratch;
		std::vector<MultiDrawIndirectBucket> m_mdiBuckets;
		Handle								 m_indirectBuffer{};
		Handle								 m_compactedIndirectBuffer{};
		Handle								 m_countBuffer{};
		Handle								 m_instancedIndirectBuffer{};
	};

	class DrawStreamView
	{
	public:
		using Iterator = DrawStreamViewIterator;

		DrawStreamView(DrawPacket* packets, DrawPacketSortKey* keys, size_t count, Handle indirectBuffer = {}, Handle compactedIndirectBuffer = {}, Handle countBuffer = {}, std::span<const MultiDrawIndirectBucket> mdiBuckets = {}, Handle instancedIndirectBuffer = {})
			: m_packets(packets), m_keys(keys), m_count(count), m_indirectBuffer(indirectBuffer), m_compactedIndirectBuffer(compactedIndirectBuffer), m_countBuffer(countBuffer), m_instancedIndirectBuffer(instancedIndirectBuffer), m_mdiBuckets(mdiBuckets) {}
		~DrawStreamView() = default;

		[[nodiscard]] Iterator								   begin() const;
		[[nodiscard]] Iterator								   end() const;
		[[nodiscard]] Handle								   GetIndirectBuffer() const { return m_indirectBuffer; }
		[[nodiscard]] Handle								   GetCompactedIndirectBuffer() const { return m_compactedIndirectBuffer; }
		[[nodiscard]] Handle								   GetCountBuffer() const { return m_countBuffer; }
		[[nodiscard]] Handle								   GetInstancedIndirectBuffer() const { return m_instancedIndirectBuffer; }
		[[nodiscard]] bool									   IsIndirectEnabled() const { return m_indirectBuffer.IsValid(); }
		[[nodiscard]] std::span<const MultiDrawIndirectBucket> GetMdiBuckets() const noexcept { return m_mdiBuckets; }

	private:
		DrawPacket*								 m_packets;
		DrawPacketSortKey*						 m_keys;
		size_t									 m_count;
		Handle									 m_indirectBuffer{};
		Handle									 m_compactedIndirectBuffer{};
		Handle									 m_countBuffer{};
		Handle									 m_instancedIndirectBuffer{};
		std::span<const MultiDrawIndirectBucket> m_mdiBuckets{};
	};

	class DrawStreamViewIterator
	{
	public:
		DrawStreamViewIterator(DrawPacketSortKey* currentKey, DrawPacket* packets) : m_currentKey(currentKey), m_packets(packets) {}
		~DrawStreamViewIterator() = default;

		DrawPacket&				operator*() const;
		DrawPacket*				operator->() const;
		DrawStreamViewIterator& operator++();
		DrawStreamViewIterator	operator++(int);

		bool operator==(const DrawStreamViewIterator& other) const;
		bool operator!=(const DrawStreamViewIterator& other) const;

	private:
		DrawPacketSortKey* m_currentKey;
		DrawPacket*		   m_packets;
	};
}
