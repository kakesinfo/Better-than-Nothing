#include <Common/JobSystem.hpp>
#include <Renderer/CloudNoiseGenerator.hpp>
#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>

using namespace BetterThanNothing;

TEST(CloudNoiseGeneratorTest, Generate3DNoiseProducesCorrectSize)
{
	const auto data = CloudNoiseGenerator::Generate3DNoise(32);
	// 32³ voxels × 4 channels (RGBA8)
	EXPECT_EQ(data.size(), 32u * 32u * 32u * 4u);
}

TEST(CloudNoiseGeneratorTest, Generate3DNoiseIsTileable)
{
	constexpr uint32_t size = 32;
	const auto		   data = CloudNoiseGenerator::Generate3DNoise(size);

	// Check tileability: the noise at x=0 should be close to x=size (wrap).
	// We sample the R channel (Perlin FBM) at opposite edges of each axis.
	// Since the lattice wraps, adjacent-edge values should be continuous.
	auto sampleR = [&](uint32_t x, uint32_t y, uint32_t z) -> float {
		const size_t idx = (static_cast<size_t>(z) * size * size +
							static_cast<size_t>(y) * size +
							static_cast<size_t>(x)) *
						   4;
		return static_cast<float>(data[idx]) / 255.0f;
	};

	// The key property: no hard seam at the wrap boundary.
	// Compare gradient magnitude across the seam vs. typical interior gradient.
	// Interior adjacent-voxel differences should be similar to seam differences.
	double interiorDiffSum = 0.0;
	double seamDiffSum = 0.0;
	int	   interiorCount = 0;
	int	   seamCount = 0;

	for (uint32_t z = 0; z < size; ++z)
		for (uint32_t y = 0; y < size; ++y)
		{
			// Interior gradient (x to x+1)
			if (size > 1)
			{
				interiorDiffSum += std::abs(sampleR(0, y, z) - sampleR(1, y, z));
				++interiorCount;
			}
			// Seam gradient (x=size-1 wraps to x=0)
			seamDiffSum += std::abs(sampleR(size - 1, y, z) - sampleR(0, y, z));
			++seamCount;
		}

	const double interiorAvg = interiorDiffSum / std::max(interiorCount, 1);
	const double seamAvg = seamDiffSum / std::max(seamCount, 1);

	// The seam gradient should not be dramatically larger than interior gradients.
	// Allow up to 3x — tileable noise has continuous but not identical values.
	EXPECT_LT(seamAvg, interiorAvg * 3.0 + 0.05)
		<< "Seam gradient " << seamAvg << " vs interior " << interiorAvg;
}

TEST(CloudNoiseGeneratorTest, Generate3DNoiseChannelsHaveReasonableRange)
{
	const auto data = CloudNoiseGenerator::Generate3DNoise(32);

	// Check each channel uses a reasonable portion of [0, 255].
	// All-white or all-black channels would indicate a generation bug.
	for (int channel = 0; channel < 4; ++channel)
	{
		uint8_t minVal = 255;
		uint8_t maxVal = 0;
		for (size_t i = static_cast<size_t>(channel); i < data.size(); i += 4)
		{
			minVal = std::min(minVal, data[i]);
			maxVal = std::max(maxVal, data[i]);
		}
		EXPECT_GT(maxVal, minVal) << "Channel " << channel << " is constant";
		// Range should span at least 25% of the byte range for useful noise
		EXPECT_GE(static_cast<int>(maxVal) - static_cast<int>(minVal), 32)
			<< "Channel " << channel << " has insufficient range: [" 
			<< static_cast<int>(minVal) << ", " << static_cast<int>(maxVal) << "]";
	}
}

TEST(CloudNoiseGeneratorTest, GenerateCoverageMapProducesCorrectSize)
{
	const auto data = CloudNoiseGenerator::GenerateCoverageMap(256);
	EXPECT_EQ(data.size(), 256u * 256u * 4u);
}

TEST(CloudNoiseGeneratorTest, GenerateCoverageMapIsTileable)
{
	constexpr uint32_t size = 64; // smaller for test speed
	const auto		   data = CloudNoiseGenerator::GenerateCoverageMap(size);

	auto sampleR = [&](uint32_t x, uint32_t y) -> float {
		const size_t idx = (static_cast<size_t>(y) * size + static_cast<size_t>(x)) * 4;
		return static_cast<float>(data[idx]) / 255.0f;
	};

	// Check horizontal wrap seam
	double seamDiff = 0.0;
	double interiorDiff = 0.0;
	for (uint32_t y = 0; y < size; ++y)
	{
		seamDiff += std::abs(sampleR(size - 1, y) - sampleR(0, y));
		if (size > 1)
			interiorDiff += std::abs(sampleR(0, y) - sampleR(1, y));
	}
	seamDiff /= size;
	interiorDiff /= size;

	EXPECT_LT(seamDiff, interiorDiff * 3.0 + 0.05)
		<< "Horizontal seam " << seamDiff << " vs interior " << interiorDiff;
}

TEST(CloudNoiseGeneratorTest, GenerateCoverageMapAlphaIs255)
{
	const auto data = CloudNoiseGenerator::GenerateCoverageMap(64);
	for (size_t i = 3; i < data.size(); i += 4)
		EXPECT_EQ(data[i], 255u) << "Alpha channel should be 255 at index " << i;
}

TEST(CloudNoiseGeneratorTest, Generate3DNoiseIsDeterministic)
{
	const auto a = CloudNoiseGenerator::Generate3DNoise(16);
	const auto b = CloudNoiseGenerator::Generate3DNoise(16);
	EXPECT_EQ(a, b) << "Same seed should produce identical output";
}

TEST(CloudNoiseGeneratorTest, ParallelNoiseMatchesSequentialByteForByte)
{
	JobSystem  jobSystem(4);
	const auto noiseSeq = CloudNoiseGenerator::Generate3DNoise(16, nullptr);
	const auto noisePar = CloudNoiseGenerator::Generate3DNoise(16, &jobSystem);
	EXPECT_EQ(noisePar, noiseSeq);

	const auto covSeq = CloudNoiseGenerator::GenerateCoverageMap(64, nullptr);
	const auto covPar = CloudNoiseGenerator::GenerateCoverageMap(64, &jobSystem);
	EXPECT_EQ(covPar, covSeq);
}

TEST(CloudNoiseGeneratorTest, CustomSeedProducesReproducibleAndDistinctOutputs)
{
	constexpr uint32_t kSeedA = 1001u;
	constexpr uint32_t kSeedB = 2002u;

	const auto noiseA1 = CloudNoiseGenerator::Generate3DNoise(16, nullptr, kSeedA);
	const auto noiseA2 = CloudNoiseGenerator::Generate3DNoise(16, nullptr, kSeedA);
	const auto noiseB = CloudNoiseGenerator::Generate3DNoise(16, nullptr, kSeedB);
	EXPECT_EQ(noiseA1, noiseA2);
	EXPECT_NE(noiseA1, noiseB);

	const auto covA1 = CloudNoiseGenerator::GenerateCoverageMap(32, nullptr, kSeedA);
	const auto covA2 = CloudNoiseGenerator::GenerateCoverageMap(32, nullptr, kSeedA);
	const auto covB = CloudNoiseGenerator::GenerateCoverageMap(32, nullptr, kSeedB);
	EXPECT_EQ(covA1, covA2);
	EXPECT_NE(covA1, covB);

	JobSystem  jobSystem(4);
	const auto noiseAPar = CloudNoiseGenerator::Generate3DNoise(16, &jobSystem, kSeedA);
	const auto covAPar = CloudNoiseGenerator::GenerateCoverageMap(32, &jobSystem, kSeedA);
	EXPECT_EQ(noiseAPar, noiseA1);
	EXPECT_EQ(covAPar, covA1);
}
