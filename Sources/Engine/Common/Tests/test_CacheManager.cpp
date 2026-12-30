#include <Common/CacheManager.hpp>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <gtest/gtest.h>
#include <thread>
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

TEST(CacheManagerTest, PersistentFileHashIndexHitsInvalidatesAndIsThreadSafe)
{
	struct CacheGuard
	{
		~CacheGuard()
		{
			CacheManager::SetCacheRoot("");
			CacheManager::SetEnabled(true);
		}
	} guard;

	const auto tempDir = std::filesystem::temp_directory_path() / "btn_file_hash_index_test";
	std::error_code ec;
	std::filesystem::remove_all(tempDir, ec);
	std::filesystem::create_directories(tempDir);

	const auto cacheRoot = tempDir / "cache";
	const auto targetFile = tempDir / "asset.bin";

	auto writeBytes = [](const std::filesystem::path& p, const std::vector<uint8_t>& bytes, const std::filesystem::file_time_type mtime) {
		{
			std::ofstream out(p, std::ios::binary | std::ios::trunc);
			out.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
		}
		std::filesystem::last_write_time(p, mtime);
	};

	const auto now = std::filesystem::file_time_type::clock::now();
	const auto settledTimeA = now - std::chrono::seconds(10);
	const auto settledTimeB = now - std::chrono::seconds(5);

	CacheManager::SetEnabled(true);
	CacheManager::SetCacheRoot(cacheRoot.string());

	// 1. Settled file: populate and persist index, then reload from disk.
	std::vector<uint8_t> contentA(2048u, 0x11u);
	writeBytes(targetFile, contentA, settledTimeA);
	const uint64_t hashA = CacheManager::HashData(contentA.data(), contentA.size());
	EXPECT_EQ(CacheManager::HashFile(targetFile), hashA);

	CacheManager::FlushFileHashCache();
	EXPECT_TRUE(std::filesystem::exists(cacheRoot / "file_hashes.bin"));

	// Reload from disk via SetCacheRoot reset.
	CacheManager::SetCacheRoot(cacheRoot.string());
	EXPECT_EQ(CacheManager::HashFile(targetFile), hashA);

	// 2. Invalidation when mtime changes (same size, different content).
	std::vector<uint8_t> contentB(2048u, 0x22u);
	writeBytes(targetFile, contentB, settledTimeB);
	const uint64_t hashB = CacheManager::HashData(contentB.data(), contentB.size());
	ASSERT_NE(hashA, hashB);
	EXPECT_EQ(CacheManager::HashFile(targetFile), hashB);

	// 3. Invalidation when file size changes (same mtime).
	std::vector<uint8_t> contentC(4096u, 0x22u);
	writeBytes(targetFile, contentC, settledTimeB);
	const uint64_t hashC = CacheManager::HashData(contentC.data(), contentC.size());
	ASSERT_NE(hashB, hashC);
	EXPECT_EQ(CacheManager::HashFile(targetFile), hashC);

	// 4. Racy-clean guard: freshly written file (mtime = now) overwritten with same size & identical mtime must return new hash.
	const auto			 racyFile = tempDir / "racy.bin";
	const auto			 racyTime = std::filesystem::file_time_type::clock::now();
	std::vector<uint8_t> racyA(1024u, 0xAAu);
	writeBytes(racyFile, racyA, racyTime);
	const uint64_t racyHashA = CacheManager::HashData(racyA.data(), racyA.size());
	EXPECT_EQ(CacheManager::HashFile(racyFile), racyHashA);

	std::vector<uint8_t> racyB(1024u, 0xBBu);
	writeBytes(racyFile, racyB, racyTime);
	const uint64_t racyHashB = CacheManager::HashData(racyB.data(), racyB.size());
	ASSERT_NE(racyHashA, racyHashB);
	EXPECT_EQ(CacheManager::HashFile(racyFile), racyHashB);

	// 5. Disabled cache bypasses index.
	CacheManager::SetEnabled(false);
	EXPECT_EQ(CacheManager::HashFile(targetFile), hashC);
	CacheManager::SetEnabled(true);

	// 6. Corrupted file_hashes.bin is gracefully ignored and rebuilt.
	CacheManager::FlushFileHashCache();
	{
		std::ofstream corrupt(cacheRoot / "file_hashes.bin", std::ios::binary | std::ios::trunc);
		const char	  garbage[] = "CORRUPT_INDEX";
		corrupt.write(garbage, sizeof(garbage));
	}
	CacheManager::SetCacheRoot(cacheRoot.string());
	EXPECT_EQ(CacheManager::HashFile(targetFile), hashC);
	CacheManager::FlushFileHashCache();
	EXPECT_TRUE(std::filesystem::exists(cacheRoot / "file_hashes.bin"));

	// 7. Concurrent multi-threaded HashFile + FlushFileHashCache.
	std::vector<std::thread> threads;
	threads.reserve(8);
	for (int t = 0; t < 8; ++t)
	{
		threads.emplace_back([&, t]() {
			for (int i = 0; i < 20; ++i)
			{
				EXPECT_EQ(CacheManager::HashFile(targetFile), hashC);
				if ((i + t) % 5 == 0)
					CacheManager::FlushFileHashCache();
			}
		});
	}
	for (auto& th : threads)
		th.join();

	std::filesystem::remove_all(tempDir, ec);
}
