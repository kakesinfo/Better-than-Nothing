#include <gtest/gtest.h>

#include <Terrain/TerrainConfig.hpp>

using namespace BetterThanNothing;

TEST(TerrainConfigTest, SponzaLandscapeDefaultsAreConsistent)
{
	const TerrainConfig cfg = TerrainConfig::CreateSponzaLandscapeDefaults();
	EXPECT_FLOAT_EQ(cfg.sponzaPlateau.targetHeight, -0.18f);
	EXPECT_FLOAT_EQ(cfg.waterLevel, -1.60f);
	EXPECT_EQ(cfg.waterBasins.size(), 4u);
	EXPECT_EQ(cfg.layers.size(), 8u);
	EXPECT_EQ(cfg.layers[5].albedoPath, ".assets/Grass001_8K-JPG/Grass001_8K-JPG_Color.jpg");
	EXPECT_EQ(cfg.layers[6].albedoPath, ".assets/Grass003_8K-JPG/Grass003_8K-JPG_Color.jpg");
	EXPECT_EQ(cfg.layers[7].albedoPath, ".assets/Grass004_8K-JPG/Grass004_8K-JPG_Color.jpg");
	EXPECT_EQ(cfg.quadsPerChunk, 8u);
	EXPECT_EQ(cfg.heightfieldResolution, 1024u);
	EXPECT_FLOAT_EQ(cfg.chunkSize, 64.0f);
	for (const auto& layer : cfg.layers)
	{
		EXPECT_FALSE(layer.albedoPath.empty());
		EXPECT_FALSE(layer.normalPath.empty());
		EXPECT_FALSE(layer.roughnessPath.empty());
	}

	const TreeScatterConfig treeCfg{};
	EXPECT_EQ(treeCfg.targetCount, 400u);
	EXPECT_FLOAT_EQ(treeCfg.minSpacing, 12.0f);
	EXPECT_LT(treeCfg.exclusionMinX, treeCfg.exclusionMaxX);
	EXPECT_LT(treeCfg.exclusionMinZ, treeCfg.exclusionMaxZ);
}
