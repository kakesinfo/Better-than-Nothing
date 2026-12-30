#include <Common/AssetPath.hpp>
#include <Common/JobSystem.hpp>
#include <ResourceImporter/ResourceImporter.hpp>
#include <ResourceImporter/ResourceImporter_Types.hpp>
#include <filesystem>
#include <gtest/gtest.h>
#include <string>
#include <vector>

using namespace BetterThanNothing;

TEST(ResourceManagerThreadingTest, ParallelTextureImportMatchesSequential)
{
	const std::vector<std::string> candidates = {
		AssetPath::Resolve(".assets/robot/robot.png"),
		AssetPath::Resolve(".assets/main_sponza/textures/curtain_fabric_red_BaseColor.png"),
		AssetPath::Resolve(".assets/main_sponza/textures/curtain_fabric_blue_BaseColor.png"),
		AssetPath::Resolve(".assets/main_sponza/textures/curtain_fabric_green_BaseColor.png"),
	};

	std::vector<std::string> existing;
	for (const auto& p : candidates)
	{
		if (std::filesystem::exists(p))
			existing.push_back(p);
	}

	if (existing.size() < 2)
		GTEST_SKIP() << "Not enough test textures available under .assets/";

	ResourceImporter importer;

	std::vector<ImportedTexture> sequential(existing.size());
	for (size_t i = 0; i < existing.size(); ++i)
		sequential[i] = importer.ImportTexture(existing[i], 1024, ETextureColorSpace::SRGB);

	JobSystem					 jobSystem(4);
	std::vector<ImportedTexture> parallel(existing.size());
	jobSystem.ParallelFor(static_cast<uint32_t>(existing.size()), [&](const uint32_t i) {
		parallel[i] = importer.ImportTexture(existing[i], 1024, ETextureColorSpace::SRGB);
	});

	for (size_t i = 0; i < existing.size(); ++i)
	{
		EXPECT_EQ(parallel[i].width, sequential[i].width);
		EXPECT_EQ(parallel[i].height, sequential[i].height);
		EXPECT_EQ(parallel[i].channels, sequential[i].channels);
		EXPECT_EQ(parallel[i].format, sequential[i].format);
		EXPECT_EQ(parallel[i].isCompressed, sequential[i].isCompressed);
		EXPECT_EQ(parallel[i].isSRGB, sequential[i].isSRGB);
		EXPECT_EQ(parallel[i].data, sequential[i].data);
	}
}
