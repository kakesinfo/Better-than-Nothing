#include <Common/CacheManager.hpp>
#include <ResourceImporter/Bc7Ktx2Header.hpp>
#include <cstring>
#include <filesystem>
#include <gtest/gtest.h>
#include <vector>

using namespace BetterThanNothing;

TEST(Bc7Ktx2HeaderTest, ParsesValidUncompressedBC7AndRejectsInvalid)
{
	constexpr uint8_t  kMagic[12] = {0xAB, 0x4B, 0x54, 0x58, 0x20, 0x32, 0x30, 0xBB, 0x0D, 0x0A, 0x1A, 0x0A};
	constexpr uint32_t kVkFormatBC7Srgb = 146u;
	constexpr uint64_t kDataOffset = 128u;
	constexpr uint64_t kDataSize = 16u;

	std::vector<uint8_t> buf(kDataOffset + kDataSize, 0x5A);
	std::memcpy(buf.data(), kMagic, sizeof(kMagic));
	const uint32_t w = 4u, h = 4u, d = 0u, layers = 0u, faces = 1u, levels = 1u, supercomp = 0u;
	std::memcpy(buf.data() + 12, &kVkFormatBC7Srgb, 4);
	std::memcpy(buf.data() + 20, &w, 4);
	std::memcpy(buf.data() + 24, &h, 4);
	std::memcpy(buf.data() + 28, &d, 4);
	std::memcpy(buf.data() + 32, &layers, 4);
	std::memcpy(buf.data() + 36, &faces, 4);
	std::memcpy(buf.data() + 40, &levels, 4);
	std::memcpy(buf.data() + 44, &supercomp, 4);
	std::memcpy(buf.data() + 80, &kDataOffset, 8);
	std::memcpy(buf.data() + 88, &kDataSize, 8);
	std::memcpy(buf.data() + 96, &kDataSize, 8);

	Bc7Ktx2HeaderInfo info{};
	ASSERT_TRUE(ParseUncompressedBC7Ktx2Header(buf, buf.size(), info));
	EXPECT_EQ(info.width, 4u);
	EXPECT_EQ(info.height, 4u);
	EXPECT_TRUE(info.isSRGB);
	EXPECT_EQ(info.dataOffset, kDataOffset);
	EXPECT_EQ(info.dataSize, kDataSize);

	// Reject supercompressed
	auto superBuf = buf;
	const uint32_t zstd = 2u;
	std::memcpy(superBuf.data() + 44, &zstd, 4);
	EXPECT_FALSE(ParseUncompressedBC7Ktx2Header(superBuf, superBuf.size(), info));

	// Verify CacheManager::TryReadStream round-trip directly into destination buffer.
	const std::filesystem::path prevRoot = CacheManager::GetCacheRoot();
	const std::filesystem::path tempRoot = std::filesystem::temp_directory_path() / "btn_bc7_header_test";
	std::error_code				ec;
	std::filesystem::remove_all(tempRoot, ec);
	CacheManager::SetCacheRoot(tempRoot.string());

	ASSERT_TRUE(CacheManager::TryWrite("Textures", "unit_test_bc7", "ktx2", buf.data(), buf.size()));
	std::vector<uint8_t> readPixels;
	const bool			 ok = CacheManager::TryReadStream("Textures", "unit_test_bc7", "ktx2", [&](std::ifstream& stream, const size_t payloadSize) {
		const std::streampos start = stream.tellg();
		uint8_t				 hdr[104];
		stream.read(reinterpret_cast<char*>(hdr), sizeof(hdr));
		Bc7Ktx2HeaderInfo parsed{};
		if (!stream || !ParseUncompressedBC7Ktx2Header(hdr, payloadSize, parsed))
			return false;
		stream.seekg(start + static_cast<std::streamoff>(parsed.dataOffset), std::ios::beg);
		readPixels.resize(static_cast<size_t>(parsed.dataSize));
		stream.read(reinterpret_cast<char*>(readPixels.data()), static_cast<std::streamsize>(parsed.dataSize));
		return static_cast<bool>(stream);
	});
	EXPECT_TRUE(ok);
	EXPECT_EQ(readPixels.size(), kDataSize);
	for (uint8_t b : readPixels)
		EXPECT_EQ(b, 0x5A);

	CacheManager::SetCacheRoot(prevRoot.string());
	std::filesystem::remove_all(tempRoot, ec);
}
