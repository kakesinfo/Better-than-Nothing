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

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>
#include <span>

namespace BetterThanNothing
{
	struct Bc7Ktx2HeaderInfo
	{
		uint32_t width = 0;
		uint32_t height = 0;
		bool	 isSRGB = false;
		uint64_t dataOffset = 0;
		uint64_t dataSize = 0;
	};

	// Fast-path parser for uncompressed, single-level, 2D BC7 KTX2 payloads.
	// KTX2 header is 80 bytes, followed immediately by the 24-byte level-0 index
	// (byteOffset, byteLength, uncompressedByteLength) = 104 bytes total.
	[[nodiscard]] inline bool ParseUncompressedBC7Ktx2Header(const std::span<const uint8_t> headerBytes, const size_t payloadSize, Bc7Ktx2HeaderInfo& outInfo) noexcept
	{
		constexpr size_t   kKtx2HeaderAndLevel0Size = 104u;
		constexpr uint8_t  kKtx2Magic[12] = {0xAB, 0x4B, 0x54, 0x58, 0x20, 0x32, 0x30, 0xBB, 0x0D, 0x0A, 0x1A, 0x0A};
		constexpr uint32_t kVkFormatBC7UnormBlock = 145u;
		constexpr uint32_t kVkFormatBC7SrgbBlock = 146u;

		if (headerBytes.size() < kKtx2HeaderAndLevel0Size || payloadSize < kKtx2HeaderAndLevel0Size)
			return false;

		if (std::memcmp(headerBytes.data(), kKtx2Magic, sizeof(kKtx2Magic)) != 0)
			return false;

		uint32_t vkFormat = 0;
		uint32_t typeSize = 0;
		uint32_t pixelWidth = 0;
		uint32_t pixelHeight = 0;
		uint32_t pixelDepth = 0;
		uint32_t layerCount = 0;
		uint32_t faceCount = 0;
		uint32_t levelCount = 0;
		uint32_t supercompressionScheme = 0;
		std::memcpy(&vkFormat, headerBytes.data() + 12, sizeof(uint32_t));
		std::memcpy(&typeSize, headerBytes.data() + 16, sizeof(uint32_t));
		std::memcpy(&pixelWidth, headerBytes.data() + 20, sizeof(uint32_t));
		std::memcpy(&pixelHeight, headerBytes.data() + 24, sizeof(uint32_t));
		std::memcpy(&pixelDepth, headerBytes.data() + 28, sizeof(uint32_t));
		std::memcpy(&layerCount, headerBytes.data() + 32, sizeof(uint32_t));
		std::memcpy(&faceCount, headerBytes.data() + 36, sizeof(uint32_t));
		std::memcpy(&levelCount, headerBytes.data() + 40, sizeof(uint32_t));
		std::memcpy(&supercompressionScheme, headerBytes.data() + 44, sizeof(uint32_t));

		if (vkFormat != kVkFormatBC7UnormBlock && vkFormat != kVkFormatBC7SrgbBlock)
			return false;
		if (typeSize != 1u)
			return false;
		if (pixelWidth == 0 || pixelHeight == 0 || pixelDepth != 0)
			return false;
		if (layerCount != 0 || faceCount != 1 || levelCount != 1)
			return false;
		if (supercompressionScheme != 0)
			return false;

		uint64_t byteOffset = 0;
		uint64_t byteLength = 0;
		uint64_t uncompressedByteLength = 0;
		std::memcpy(&byteOffset, headerBytes.data() + 80, sizeof(uint64_t));
		std::memcpy(&byteLength, headerBytes.data() + 88, sizeof(uint64_t));
		std::memcpy(&uncompressedByteLength, headerBytes.data() + 96, sizeof(uint64_t));

		// Cross-check BC7 block byte size against dimensions so a corrupted cache
		// entry can never trigger an OOB GPU read during vkCmdCopyBufferToImage.
		const uint64_t blocksX = (static_cast<uint64_t>(pixelWidth) + 3ull) / 4ull;
		const uint64_t blocksY = (static_cast<uint64_t>(pixelHeight) + 3ull) / 4ull;
		const uint64_t expectedBytes = blocksX * blocksY * 16ull;

		if (byteLength == 0 || byteLength != uncompressedByteLength || byteLength != expectedBytes)
			return false;
		if (byteLength > static_cast<uint64_t>(std::numeric_limits<uint32_t>::max()))
			return false;
		if (byteOffset < kKtx2HeaderAndLevel0Size || byteOffset > payloadSize || byteLength > payloadSize - byteOffset)
			return false;

		outInfo.width = pixelWidth;
		outInfo.height = pixelHeight;
		outInfo.isSRGB = (vkFormat == kVkFormatBC7SrgbBlock);
		outInfo.dataOffset = byteOffset;
		outInfo.dataSize = byteLength;
		return true;
	}
}
