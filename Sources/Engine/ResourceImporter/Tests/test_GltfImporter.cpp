#include <Common/AssetPath.hpp>
#include <ResourceImporter/Importer.hpp>
#include <gtest/gtest.h>

#include <algorithm>
#include <filesystem>
#include <fstream>

using namespace BetterThanNothing;

TEST(GltfImporterTest, PreTransformMergesTreeElmByMaterialAndConvertsFoliageToMask)
{
	const std::string resolved = AssetPath::Resolve(".assets/tree_elm/scene.gltf");
	if (!std::filesystem::exists(resolved))
		GTEST_SKIP() << "tree_elm asset not found at " << resolved;

	GltfImporter	  importer;
	const ImportedModel model = importer.Import({resolved, true});

	EXPECT_EQ(model.nodes.size(), 1u);
	EXPECT_EQ(model.rootNodes.size(), 1u);
	EXPECT_EQ(model.meshes.size(), 3u);

	const bool hasMask = std::ranges::any_of(model.materials, [](const ImportedMaterial& mat) {
		return mat.alphaMode == EImportedAlphaMode::Mask;
	});
	EXPECT_TRUE(hasMask);
}

TEST(GltfImporterTest, EmissiveStrengthAndDoubleSidedAreImported)
{
	const std::filesystem::path dir = std::filesystem::temp_directory_path() / "btn_gltf_importer_test";
	std::filesystem::create_directories(dir);
	const std::filesystem::path filePath = dir / "emissive_strength.gltf";

	{
		std::ofstream out(filePath);
		out << R"({
			"asset": { "version": "2.0" },
			"scene": 0,
			"scenes": [ { "nodes": [] } ],
			"extensionsUsed": ["KHR_materials_emissive_strength"],
			"materials": [
				{
					"name": "StrengthMat",
					"emissiveFactor": [1.0, 0.5, 0.25],
					"doubleSided": true,
					"extensions": { "KHR_materials_emissive_strength": { "emissiveStrength": 4.0 } }
				},
				{
					"name": "PlainMat",
					"emissiveFactor": [0.0, 1.0, 0.0]
				}
			]
		})";
	}

	GltfImporter	  importer;
	const ImportedModel model = importer.Import({filePath.string(), true});

	ASSERT_EQ(model.materials.size(), 2u);

	// KHR_materials_emissive_strength folds into emissiveFactor: (1, 0.5, 0.25) * 4.
	EXPECT_NEAR(model.materials[0].emissiveFactor.GetX(), 4.0f, 1e-4f);
	EXPECT_NEAR(model.materials[0].emissiveFactor.GetY(), 2.0f, 1e-4f);
	EXPECT_NEAR(model.materials[0].emissiveFactor.GetZ(), 1.0f, 1e-4f);
	EXPECT_TRUE(model.materials[0].doubleSided);

	// A material without the extension keeps its authored values.
	EXPECT_NEAR(model.materials[1].emissiveFactor.GetX(), 0.0f, 1e-4f);
	EXPECT_NEAR(model.materials[1].emissiveFactor.GetY(), 1.0f, 1e-4f);
	EXPECT_NEAR(model.materials[1].emissiveFactor.GetZ(), 0.0f, 1e-4f);
	EXPECT_FALSE(model.materials[1].doubleSided);

	std::filesystem::remove_all(dir);
}

TEST(GltfImporterTest, OcclusionTexturePathIsImported)
{
	const std::filesystem::path dir = std::filesystem::temp_directory_path() / "btn_gltf_occlusion_test";
	std::filesystem::create_directories(dir);
	const std::filesystem::path filePath = dir / "occlusion.gltf";

	{
		std::ofstream out(filePath);
		out << R"({
			"asset": { "version": "2.0" },
			"scene": 0,
			"scenes": [ { "nodes": [] } ],
			"images": [
				{ "uri": "ao_map.png" },
				{ "uri": "mr_map.png" }
			],
			"textures": [
				{ "source": 0 },
				{ "source": 1 }
			],
			"materials": [
				{
					"name": "AoMat",
					"occlusionTexture": { "index": 0 },
					"pbrMetallicRoughness": {
						"metallicRoughnessTexture": { "index": 1 }
					}
				},
				{
					"name": "NoAoMat",
					"pbrMetallicRoughness": {}
				}
			]
		})";
	}

	GltfImporter	  importer;
	const ImportedModel model = importer.Import({filePath.string(), true});

	ASSERT_EQ(model.materials.size(), 2u);

	// Material with an occlusionTexture gets its path resolved next to the MR path.
	ASSERT_TRUE(model.materials[0].occlusionTexturePath.has_value());
	EXPECT_EQ(model.materials[0].occlusionTexturePath.value(), (dir / "ao_map.png").string());
	ASSERT_TRUE(model.materials[0].metallicRoughnessTexturePath.has_value());
	EXPECT_EQ(model.materials[0].metallicRoughnessTexturePath.value(), (dir / "mr_map.png").string());

	// Material without occlusionTexture keeps the field empty (AO=1 fallback at runtime).
	EXPECT_FALSE(model.materials[1].occlusionTexturePath.has_value());

	std::filesystem::remove_all(dir);
}
