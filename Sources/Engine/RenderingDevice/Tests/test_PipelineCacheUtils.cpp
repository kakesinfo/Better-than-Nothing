#include <RenderingDevice/PipelineCacheUtils.hpp>
#include <cstring>
#include <gtest/gtest.h>
#include <vector>

using namespace BetterThanNothing;

TEST(PipelineCacheUtilsTest, KeyNameIsDeterministicAndChangesWithDriverOrUuid)
{
	PipelineCacheKey keyA{};
	keyA.vendorId = 0x10DE;
	keyA.deviceId = 0x2684;
	keyA.driverVersion = 0x01020304;
	keyA.uuid = {1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16};

	PipelineCacheKey keyB = keyA;
	EXPECT_EQ(ComputePipelineCacheKeyName(keyA), ComputePipelineCacheKeyName(keyB));

	keyB.driverVersion = 0x01020305;
	EXPECT_NE(ComputePipelineCacheKeyName(keyA), ComputePipelineCacheKeyName(keyB));

	keyB = keyA;
	keyB.uuid[15] = 99;
	EXPECT_NE(ComputePipelineCacheKeyName(keyA), ComputePipelineCacheKeyName(keyB));
}

TEST(PipelineCacheUtilsTest, ValidateVkPipelineCacheHeaderAcceptsValidAndRejectsMismatches)
{
	PipelineCacheKey key{};
	key.vendorId = 0x1002;
	key.deviceId = 0x744C;
	key.driverVersion = 42;
	key.uuid = {0xAA, 0xBB, 0xCC, 0xDD, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12};

	std::vector<uint8_t> data(64, 0);
	const uint32_t		 headerSize = 32u;
	const uint32_t		 headerVersion = 1u;
	std::memcpy(data.data() + 0, &headerSize, 4);
	std::memcpy(data.data() + 4, &headerVersion, 4);
	std::memcpy(data.data() + 8, &key.vendorId, 4);
	std::memcpy(data.data() + 12, &key.deviceId, 4);
	std::memcpy(data.data() + 16, key.uuid.data(), 16);

	EXPECT_TRUE(ValidateVkPipelineCacheHeader(data, key));

	// Too small
	EXPECT_FALSE(ValidateVkPipelineCacheHeader(std::span<const uint8_t>(data.data(), 16), key));

	// Bad header version
	auto badVersion = data;
	const uint32_t v2 = 2u;
	std::memcpy(badVersion.data() + 4, &v2, 4);
	EXPECT_FALSE(ValidateVkPipelineCacheHeader(badVersion, key));

	// Vendor mismatch
	PipelineCacheKey wrongVendor = key;
	wrongVendor.vendorId = 0x10DE;
	EXPECT_FALSE(ValidateVkPipelineCacheHeader(data, wrongVendor));

	// UUID mismatch
	PipelineCacheKey wrongUuid = key;
	wrongUuid.uuid[0] = 0xFF;
	EXPECT_FALSE(ValidateVkPipelineCacheHeader(data, wrongUuid));
}
