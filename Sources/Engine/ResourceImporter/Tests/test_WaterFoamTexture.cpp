#include <Common/AssetPath.hpp>
#include <ResourceImporter/Importer.hpp>
#include <gtest/gtest.h>

#include <filesystem>

using namespace BetterThanNothing;

TEST(WaterFoamTextureTest, PhotographicDetailImportsAsLinear512Texture)
{
	const std::string path = AssetPath::Resolve("Assets/Textures/Water/foam_photo.png");
	ASSERT_TRUE(std::filesystem::exists(path)) << "Missing foam texture: " << path;

	TextureImporter importer;
	const ImportedTexture texture = importer.Import({path, 512, ETextureColorSpace::Linear});

	EXPECT_EQ(texture.width, 512u);
	EXPECT_EQ(texture.height, 512u);
	EXPECT_EQ(texture.channels, 4u);
	EXPECT_FALSE(texture.data.empty());
	EXPECT_EQ(texture.size, texture.data.size());
	EXPECT_FALSE(texture.isSRGB);
}
