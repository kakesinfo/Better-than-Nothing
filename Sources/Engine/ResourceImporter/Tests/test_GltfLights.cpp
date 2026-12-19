#include <Common/AssetPath.hpp>
#include <ResourceImporter/Importer.hpp>
#include <gtest/gtest.h>

#include <filesystem>
#include <fstream>

using namespace BetterThanNothing;

namespace
{
	// Minimal glTF with 5 KHR_lights_punctual definitions: a point light with range,
	// a directional light, a zero-intensity point light (skipped), a spot light
	// (cone angles + default range) and a point light without range (default radius).
	// No buffers/meshes required.
	constexpr const char* kLightTestGltf = R"(
{
	"asset": { "version": "2.0" },
	"extensionsUsed": ["KHR_lights_punctual"],
	"extensions": {
		"KHR_lights_punctual": {
			"lights": [
				{ "name": "point", "type": "point", "color": [1.0, 0.5, 0.25], "intensity": 2.0, "range": 5.0 },
				{ "name": "sun", "type": "directional", "color": [1.0, 1.0, 1.0], "intensity": 3.0 },
				{ "name": "zero", "type": "point", "intensity": 0.0 },
				{ "name": "spot", "type": "spot", "intensity": 4.0, "spot": { "innerConeAngle": 0.1, "outerConeAngle": 0.5 } },
				{ "name": "nolimit", "type": "point", "intensity": 1.0 }
			]
		}
	},
	"nodes": [
		{ "name": "pointNode", "translation": [1.0, 2.0, 3.0], "extensions": { "KHR_lights_punctual": { "light": 0 } } },
		{ "name": "sunNode", "rotation": [0.70710678, 0.0, 0.0, 0.70710678], "extensions": { "KHR_lights_punctual": { "light": 1 } } },
		{ "name": "zeroNode", "extensions": { "KHR_lights_punctual": { "light": 2 } } },
		{ "name": "spotNode", "extensions": { "KHR_lights_punctual": { "light": 3 } } },
		{ "name": "nolimitNode", "extensions": { "KHR_lights_punctual": { "light": 4 } } }
	],
	"scenes": [ { "nodes": [0, 1, 2, 3, 4] } ],
	"scene": 0,
	"materials": [
		{ "name": "flame", "emissiveFactor": [1.0, 1.0, 0.0], "pbrMetallicRoughness": { "baseColorFactor": [0.18, 0.18, 0.18, 1.0] } }
	]
}
)";

	constexpr float kFourPi = 12.566370614359172f;

	std::filesystem::path WriteLightTestGltf()
	{
		const auto path = std::filesystem::temp_directory_path() / "btn_khr_lights_test.gltf";
		std::ofstream file(path, std::ios::trunc);
		file << kLightTestGltf;
		file.close();
		return path;
	}
}

TEST(GltfImporterTest, KhrLightsPunctual_PreTransformSpawnsLightNodes)
{
	const auto path = WriteLightTestGltf();

	GltfImporter	  importer;
	const ImportedModel model = importer.Import({path.string(), true});

	// Root + one node per supported light (only the zero-intensity light is skipped).
	ASSERT_EQ(model.rootNodes.size(), 1u);
	ASSERT_EQ(model.nodes.size(), 5u);
	ASSERT_EQ(model.nodes[0].children.size(), 4u);

	const ImportedNode& pointNode = model.nodes[model.nodes[0].children[0]];
	ASSERT_TRUE(pointNode.light.has_value());
	EXPECT_EQ(pointNode.light->type, EImportedLightType::Point);
	EXPECT_NEAR(pointNode.light->luminousPowerLm, 2.0f * kFourPi, 1e-3f);
	EXPECT_FLOAT_EQ(pointNode.light->radius, 5.0f);
	EXPECT_NEAR(pointNode.light->color.GetX(), 1.0f, 1e-5f);
	EXPECT_NEAR(pointNode.light->color.GetY(), 0.5f, 1e-5f);
	EXPECT_NEAR(pointNode.light->color.GetZ(), 0.25f, 1e-5f);

	// World-space transform is baked into the light node (preTransform flattens the tree).
	const Vector3 position = pointNode.transform.GetTranslation();
	EXPECT_NEAR(position.GetX(), 1.0f, 1e-5f);
	EXPECT_NEAR(position.GetY(), 2.0f, 1e-5f);
	EXPECT_NEAR(position.GetZ(), 3.0f, 1e-5f);

	const ImportedNode& sunNode = model.nodes[model.nodes[0].children[1]];
	ASSERT_TRUE(sunNode.light.has_value());
	EXPECT_EQ(sunNode.light->type, EImportedLightType::Directional);
	EXPECT_FLOAT_EQ(sunNode.light->illuminanceLux, 3.0f);
	// Node rotated +90 degrees around X: the glTF -Z emission axis becomes +Y.
	EXPECT_NEAR(sunNode.light->direction.GetX(), 0.0f, 1e-5f);
	EXPECT_NEAR(sunNode.light->direction.GetY(), 1.0f, 1e-5f);
	EXPECT_NEAR(sunNode.light->direction.GetZ(), 0.0f, 1e-5f);

	// Spot light: candela * 4PI -> lumens, cone angles in radians, default radius
	// (no glTF range), emission direction = node -Z (no rotation here).
	const ImportedNode& spotNode = model.nodes[model.nodes[0].children[2]];
	ASSERT_TRUE(spotNode.light.has_value());
	EXPECT_EQ(spotNode.light->type, EImportedLightType::Spot);
	EXPECT_NEAR(spotNode.light->luminousPowerLm, 4.0f * kFourPi, 1e-3f);
	EXPECT_FLOAT_EQ(spotNode.light->innerConeAngle, 0.1f);
	EXPECT_FLOAT_EQ(spotNode.light->outerConeAngle, 0.5f);
	EXPECT_FLOAT_EQ(spotNode.light->radius, 3.0f);
	EXPECT_NEAR(spotNode.light->direction.GetX(), 0.0f, 1e-5f);
	EXPECT_NEAR(spotNode.light->direction.GetY(), 0.0f, 1e-5f);
	EXPECT_NEAR(spotNode.light->direction.GetZ(), -1.0f, 1e-5f);

	// Point light without glTF range gets the engine's default cutoff radius.
	const ImportedNode& nolimitNode = model.nodes[model.nodes[0].children[3]];
	ASSERT_TRUE(nolimitNode.light.has_value());
	EXPECT_EQ(nolimitNode.light->type, EImportedLightType::Point);
	EXPECT_FLOAT_EQ(nolimitNode.light->radius, 3.0f);
	EXPECT_NEAR(nolimitNode.light->luminousPowerLm, 1.0f * kFourPi, 1e-3f);

	std::filesystem::remove(path);
}

TEST(GltfImporterTest, KhrLightsPunctual_HierarchyModeAttachesLightsToNodes)
{
	const auto path = WriteLightTestGltf();

	GltfImporter	  importer;
	const ImportedModel model = importer.Import({path.string(), false});

	ASSERT_EQ(model.nodes.size(), 5u);

	ASSERT_TRUE(model.nodes[0].light.has_value());
	EXPECT_EQ(model.nodes[0].light->type, EImportedLightType::Point);
	EXPECT_NEAR(model.nodes[0].light->luminousPowerLm, 2.0f * kFourPi, 1e-3f);

	ASSERT_TRUE(model.nodes[1].light.has_value());
	EXPECT_EQ(model.nodes[1].light->type, EImportedLightType::Directional);
	EXPECT_FLOAT_EQ(model.nodes[1].light->illuminanceLux, 3.0f);
	EXPECT_NEAR(model.nodes[1].light->direction.GetY(), 1.0f, 1e-5f);

	// Zero-intensity light is skipped; the spot light is imported with its cone.
	EXPECT_FALSE(model.nodes[2].light.has_value());
	ASSERT_TRUE(model.nodes[3].light.has_value());
	EXPECT_EQ(model.nodes[3].light->type, EImportedLightType::Spot);
	EXPECT_FLOAT_EQ(model.nodes[3].light->innerConeAngle, 0.1f);
	EXPECT_FLOAT_EQ(model.nodes[3].light->outerConeAngle, 0.5f);

	ASSERT_TRUE(model.nodes[4].light.has_value());
	EXPECT_FLOAT_EQ(model.nodes[4].light->radius, 3.0f);

	std::filesystem::remove(path);
}

TEST(GltfImporterTest, KhrLightsPunctual_IntensityScaleMultipliesPhotometricUnits)
{
	const auto path = WriteLightTestGltf();

	GltfImporter	  importer;
	const ImportedModel model = importer.Import({path.string(), true, 1000.0f});

	ASSERT_EQ(model.nodes.size(), 5u);

	// Point light: candela * 4PI * scale -> lumens.
	const ImportedNode& pointNode = model.nodes[model.nodes[0].children[0]];
	ASSERT_TRUE(pointNode.light.has_value());
	EXPECT_NEAR(pointNode.light->luminousPowerLm, 2.0f * kFourPi * 1000.0f, 1e-1f);
	// Authored range is not scaled.
	EXPECT_FLOAT_EQ(pointNode.light->radius, 5.0f);

	// Directional light: lux * scale.
	const ImportedNode& sunNode = model.nodes[model.nodes[0].children[1]];
	ASSERT_TRUE(sunNode.light.has_value());
	EXPECT_FLOAT_EQ(sunNode.light->illuminanceLux, 3000.0f);

	std::filesystem::remove(path);
}

TEST(GltfImporterTest, EmissiveFactorIsImported)
{
	const auto path = WriteLightTestGltf();

	GltfImporter	  importer;
	const ImportedModel model = importer.Import({path.string(), true});

	ASSERT_EQ(model.materials.size(), 1u);
	EXPECT_NEAR(model.materials[0].emissiveFactor.GetX(), 1.0f, 1e-5f);
	EXPECT_NEAR(model.materials[0].emissiveFactor.GetY(), 1.0f, 1e-5f);
	EXPECT_NEAR(model.materials[0].emissiveFactor.GetZ(), 0.0f, 1e-5f);

	std::filesystem::remove(path);
}
