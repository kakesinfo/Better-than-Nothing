#include <gtest/gtest.h>

#include <Terrain/TerrainBuilder.hpp>
#include <cmath>

using namespace BetterThanNothing;

TEST(TerrainBuilderTest, MapTextureStoresOverrideByType)
{
	TerrainBuilder::mapTexture(TerrainBuilder::GrassTexture, "Assets/Textures/CustomGrass.jpg");
	const auto& overrides = TerrainBuilder::GetTextureOverrides();
	EXPECT_EQ(overrides.size(), 8u);
	EXPECT_EQ(overrides[static_cast<size_t>(TerrainBuilder::GrassTexture)], "Assets/Textures/CustomGrass.jpg");
	TerrainBuilder::mapTexture(TerrainBuilder::GrassTexture, "");
}

TEST(TerrainBuilderTest, MapTextureStoresAdditionalGrassOverrides)
{
	TerrainBuilder::mapTexture(TerrainBuilder::Grass001Texture, "Assets/Textures/Grass001.jpg");
	TerrainBuilder::mapTexture(TerrainBuilder::Grass003Texture, "Assets/Textures/Grass003.jpg");
	TerrainBuilder::mapTexture(TerrainBuilder::Grass004Texture, "Assets/Textures/Grass004.jpg");
	const auto& overrides = TerrainBuilder::GetTextureOverrides();
	EXPECT_EQ(overrides[5], "Assets/Textures/Grass001.jpg");
	EXPECT_EQ(overrides[6], "Assets/Textures/Grass003.jpg");
	EXPECT_EQ(overrides[7], "Assets/Textures/Grass004.jpg");
	TerrainBuilder::mapTexture(TerrainBuilder::Grass001Texture, "");
	TerrainBuilder::mapTexture(TerrainBuilder::Grass003Texture, "");
	TerrainBuilder::mapTexture(TerrainBuilder::Grass004Texture, "");
}

TEST(TerrainBuilderTest, ComputeTreePositionsRespectsSpacingAndExclusions)
{
	const TerrainBuilder	   builder;
	const TreeScatterConfig	   cfg{};
	const std::vector<Vector3> positions = builder.ComputeTreePositions(cfg);

	EXPECT_EQ(positions.size(), cfg.targetCount);

	const float minSpacingSq = cfg.minSpacing * cfg.minSpacing - 1e-3f;
	for (size_t i = 0; i < positions.size(); ++i)
	{
		const Vector3& p = positions[i];
		const bool	   inExclusion = p.GetX() >= cfg.exclusionMinX && p.GetX() <= cfg.exclusionMaxX && p.GetZ() >= cfg.exclusionMinZ && p.GetZ() <= cfg.exclusionMaxZ;
		EXPECT_FALSE(inExclusion);
		EXPECT_GE(p.GetY(), builder.GetGenerator().GetConfig().waterLevel + 0.34f);

		for (size_t j = i + 1; j < positions.size(); ++j)
		{
			const float dx = p.GetX() - positions[j].GetX();
			const float dz = p.GetZ() - positions[j].GetZ();
			EXPECT_GE(dx * dx + dz * dz, minSpacingSq);
		}
	}
}
