#include <Common/CacheManager.hpp>
#include <filesystem>
#include <fstream>
#include <gtest/gtest.h>
#include <vector>

using namespace BetterThanNothing;

TEST(CacheManagerTest, StreamingHashFileMatchesHashDataAcrossChunkBoundaries)
{
	const auto tempDir = std::filesystem::temp_directory_path() / "btn_cache_manager_test";
	std::filesystem::create_directories(tempDir);

	auto checkSize = [&](const size_t size, const char* name) {
		const auto			 path = tempDir / name;
		std::vector<uint8_t> data(size);
		for (size_t i = 0; i < size; ++i)
			data[i] = static_cast<uint8_t>((i * 131u + 17u) & 0xFFu);

		{
			std::ofstream out(path, std::ios::binary);
			out.write(reinterpret_cast<const char*>(data.data()), static_cast<std::streamsize>(data.size()));
		}

		const uint64_t expected = CacheManager::HashData(data.data(), data.size());
		const uint64_t actual = CacheManager::HashFile(path);
		EXPECT_EQ(actual, expected) << "Mismatch for file size " << size;
	};

	checkSize(17u, "small.bin");
	checkSize(65536u, "exact_chunk.bin");
	checkSize(200003u, "multi_chunk.bin");

	std::error_code ec;
	std::filesystem::remove_all(tempDir, ec);
}
