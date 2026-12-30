#include "../Private/ModelCache.hpp"
#include <Common/AssetPath.hpp>
#include <Common/CacheManager.hpp>
#include <Common/JobSystem.hpp>
#include <ResourceImporter/ResourceImporter.hpp>
#include <filesystem>
#include <fstream>
#include <gtest/gtest.h>
#include <thread>
#include <vector>

using namespace BetterThanNothing;

TEST(ModelCacheTest, SerializeDeserializeRoundTripPreservesAllFields)
{
	ImportedModel src{};
	src.path = "test/model.gltf";

	ImportedMaterial mat{};
	mat.id = 3u;
	mat.alphaMode = EImportedAlphaMode::Mask;
	mat.alphaCutoff = 0.45f;
	mat.diffuseTexturePath = "albedo.png";
	mat.normalTexturePath = "normal.png";
	mat.metallicRoughnessTexturePath = "mr.png";
	mat.occlusionTexturePath = "ao.png";
	mat.baseColorFactor = Vector4(0.8f, 0.7f, 0.6f, 0.9f);
	mat.metallicFactor = 0.35f;
	mat.roughnessFactor = 0.65f;
	mat.emissiveFactor = Vector3(2.0f, 1.0f, 0.5f);
	mat.doubleSided = true;
	src.materials.push_back(mat);

	ImportedMesh mesh{};
	mesh.id = 0u;
	mesh.materialId = 0u;
	mesh.min = Vector3(-1.0f, -2.0f, -3.0f);
	mesh.max = Vector3(4.0f, 5.0f, 6.0f);
	mesh.vertices.push_back({Vector3(1.0f, 2.0f, 3.0f), Vector3(1.0f, 0.0f, 0.0f), Vector2(0.25f, 0.75f), Vector3(0.0f, 1.0f, 0.0f)});
	mesh.vertices.push_back({Vector3(4.0f, 5.0f, 6.0f), Vector3(0.0f, 1.0f, 0.0f), Vector2(0.5f, 0.5f), Vector3(1.0f, 0.0f, 0.0f)});
	mesh.indices = {0u, 1u, 0u};
	src.meshes.push_back(mesh);

	ImportedNode node{};
	node.name = "SpotNode";
	node.transform = Matrix4::TRS(Vector3(1.0f, 2.0f, 3.0f), Quaternion::Identity, Vector3(2.0f, 2.0f, 2.0f));
	node.meshes = {0u};
	node.children = {};
	ImportedLight light{};
	light.type = EImportedLightType::Spot;
	light.color = Vector3(1.0f, 0.8f, 0.6f);
	light.luminousPowerLm = 5000.0f;
	light.illuminanceLux = 0.0f;
	light.radius = 12.0f;
	light.direction = Vector3(0.0f, -1.0f, 0.0f);
	light.innerConeAngle = 0.2f;
	light.outerConeAngle = 0.5f;
	node.light = light;
	src.nodes.push_back(node);
	src.rootNodes = {0u};

	std::vector<uint8_t> bytes;
	ASSERT_TRUE(SerializeImportedModel(src, bytes));

	ImportedModel dst{};
	ASSERT_TRUE(DeserializeImportedModel(bytes, dst));

	ASSERT_EQ(dst.materials.size(), 1u);
	EXPECT_EQ(dst.materials[0].alphaMode, EImportedAlphaMode::Mask);
	EXPECT_FLOAT_EQ(dst.materials[0].alphaCutoff, 0.45f);
	EXPECT_EQ(dst.materials[0].diffuseTexturePath, "albedo.png");
	EXPECT_EQ(dst.materials[0].occlusionTexturePath, "ao.png");
	EXPECT_TRUE(dst.materials[0].doubleSided);
	EXPECT_FLOAT_EQ(dst.materials[0].emissiveFactor.GetX(), 2.0f);

	ASSERT_EQ(dst.meshes.size(), 1u);
	ASSERT_EQ(dst.meshes[0].vertices.size(), 2u);
	EXPECT_EQ(dst.meshes[0].indices, src.meshes[0].indices);
	EXPECT_FLOAT_EQ(dst.meshes[0].max.GetZ(), 6.0f);

	ASSERT_EQ(dst.nodes.size(), 1u);
	EXPECT_EQ(dst.nodes[0].name, "SpotNode");
	ASSERT_TRUE(dst.nodes[0].light.has_value());
	EXPECT_EQ(dst.nodes[0].light->type, EImportedLightType::Spot);
	EXPECT_FLOAT_EQ(dst.nodes[0].light->outerConeAngle, 0.5f);
	ASSERT_EQ(dst.rootNodes.size(), 1u);
	EXPECT_EQ(dst.rootNodes[0], 0u);
}

TEST(ModelCacheTest, DeserializeRejectsCorruptedData)
{
	std::vector<uint8_t> garbage = {1, 2, 3, 4, 5, 6, 7, 8};
	ImportedModel		 out{};
	EXPECT_FALSE(DeserializeImportedModel(garbage, out));
}

TEST(ModelCacheTest, CacheKeyChangesWithImportParameters)
{
	const std::string robotPath = AssetPath::Resolve(".assets/robot/robot.obj");
	if (!std::filesystem::exists(robotPath))
		GTEST_SKIP() << "robot.obj not available";

	const std::string k1 = ComputeModelCacheKey(robotPath, true, 1.0f);
	const std::string k2 = ComputeModelCacheKey(robotPath, false, 1.0f);
	const std::string k3 = ComputeModelCacheKey(robotPath, true, 2.0f);
	EXPECT_NE(k1, k2);
	EXPECT_NE(k1, k3);
}

TEST(ModelCacheTest, ParallelImportModelMatchesAndIsRaceFree)
{
	const std::string robotPath = AssetPath::Resolve(".assets/robot/robot.obj");
	if (!std::filesystem::exists(robotPath))
		GTEST_SKIP() << "robot.obj not available";

	ResourceImporter importer;
	JobSystem		 jobSystem(4);

	const ImportedModel baseline = importer.ImportModel(robotPath, true, 1.0f, &jobSystem);

	std::vector<ImportedModel> results(4);
	jobSystem.ParallelFor(4u, [&](const uint32_t i) {
		results[i] = importer.ImportModel(robotPath, true, 1.0f, &jobSystem);
	});

	for (const auto& m : results)
	{
		ASSERT_EQ(m.meshes.size(), baseline.meshes.size());
		ASSERT_EQ(m.nodes.size(), baseline.nodes.size());
		for (size_t i = 0; i < m.meshes.size(); ++i)
		{
			EXPECT_EQ(m.meshes[i].vertices.size(), baseline.meshes[i].vertices.size());
			EXPECT_EQ(m.meshes[i].indices, baseline.meshes[i].indices);
		}
	}
}

TEST(ModelCacheTest, ObjMtlDependencyDetectedAcrossChunkBoundary)
{
	const auto		tempDir = std::filesystem::temp_directory_path() / "btn_obj_mtl_boundary_test";
	std::error_code ec;
	std::filesystem::remove_all(tempDir, ec);
	std::filesystem::create_directories(tempDir);

	const auto firstMtl = tempDir / "first.mtl";
	const auto splitMtl = tempDir / "split.mtl";
	const auto objPath = tempDir / "boundary.obj";

	auto writeText = [](const std::filesystem::path& p, const std::string& content) {
		std::ofstream out(p, std::ios::binary | std::ios::trunc);
		out.write(content.data(), static_cast<std::streamsize>(content.size()));
	};

	writeText(firstMtl, "newmtl first\nKd 1 1 1\n");
	writeText(splitMtl, "newmtl split\nKd 0.1 0.2 0.3\n");

	// Place a mtllib line at line 1 and another straddling the 256 KB chunk boundary (262144 bytes).
	std::string objContent = "mtllib first.mtl\n";
	constexpr size_t targetBoundary = 262144u;
	const std::string commentLine = "# padding line to reach the 256KB chunk boundary cleanly.\n";
	while (objContent.size() + commentLine.size() < targetBoundary - 4u)
		objContent += commentLine;
	if (objContent.size() < targetBoundary - 4u)
		objContent.append(targetBoundary - 4u - objContent.size(), '#');
	objContent += "\nmtllib split.mtl\nv 0 0 0\n";
	writeText(objPath, objContent);

	const std::string keyBefore = ComputeModelCacheKey(objPath.string(), true, 1.0f);

	// Modifying the boundary-straddling .mtl file must change the computed model cache key.
	writeText(splitMtl, "newmtl split\nKd 0.9 0.8 0.7\n");
	const std::string keyAfter = ComputeModelCacheKey(objPath.string(), true, 1.0f);

	EXPECT_NE(keyBefore, keyAfter);

	std::filesystem::remove_all(tempDir, ec);
}
