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

#pragma once

#include <Common/CacheManager.hpp>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <format>
#include <span>
#include <string>

namespace BetterThanNothing
{
	struct PipelineCacheKey
	{
		uint32_t				   vendorId = 0;
		uint32_t				   deviceId = 0;
		uint32_t				   driverVersion = 0;
		std::array<uint8_t, 16>	   uuid{};
	};

	[[nodiscard]] inline std::string ComputePipelineCacheKeyName(const PipelineCacheKey& key)
	{
		const uint64_t uuidHash = CacheManager::HashData(key.uuid.data(), key.uuid.size());
		return std::format("vk_{:04x}_{:04x}_{:08x}_{}", key.vendorId, key.deviceId, key.driverVersion, CacheManager::FormatHash(uuidHash));
	}

	// Validates the Vulkan 1.x VkPipelineCacheHeaderVersionOne layout:
	//   [0..4)   headerSize (uint32_t, >= 32)
	//   [4..8)   headerVersion (uint32_t, == 1)
	//   [8..12)  vendorID (uint32_t)
	//   [12..16) deviceID (uint32_t)
	//   [16..32) pipelineCacheUUID (uint8_t[16])
	[[nodiscard]] inline bool ValidateVkPipelineCacheHeader(const std::span<const uint8_t> data, const PipelineCacheKey& expected) noexcept
	{
		constexpr size_t   kMinHeaderSize = 32u;
		constexpr uint32_t kHeaderVersionOne = 1u;

		if (data.size() < kMinHeaderSize)
			return false;

		uint32_t headerSize = 0;
		uint32_t headerVersion = 0;
		uint32_t vendorId = 0;
		uint32_t deviceId = 0;
		std::memcpy(&headerSize, data.data() + 0, sizeof(uint32_t));
		std::memcpy(&headerVersion, data.data() + 4, sizeof(uint32_t));
		std::memcpy(&vendorId, data.data() + 8, sizeof(uint32_t));
		std::memcpy(&deviceId, data.data() + 12, sizeof(uint32_t));

		if (headerSize < kMinHeaderSize || headerSize > data.size())
			return false;
		if (headerVersion != kHeaderVersionOne)
			return false;
		if (vendorId != expected.vendorId || deviceId != expected.deviceId)
			return false;
		if (std::memcmp(data.data() + 16, expected.uuid.data(), expected.uuid.size()) != 0)
			return false;

		return true;
	}
}
