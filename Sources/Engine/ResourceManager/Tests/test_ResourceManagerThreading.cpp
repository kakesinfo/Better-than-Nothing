#include <Common/AssetPath.hpp>
#include <Common/JobSystem.hpp>
#include <ResourceImporter/ResourceImporter.hpp>
#include <ResourceImporter/ResourceImporter_Types.hpp>
#include <ResourceManager/ResourceManager.hpp>
#include <ResourceManager/ResourceManager_Types.hpp>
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

TEST(ResourceManagerThreadingTest, DenseReadViewConcurrentLookupsAreSafe)
{
	ResourceManager rm(nullptr);

	constexpr uint32_t		kCount = 256u;
	std::vector<ResourceId> meshIds;
	std::vector<ResourceId> matIds;
	meshIds.reserve(kCount);
	matIds.reserve(kCount);

	for (uint32_t i = 0; i < kCount; ++i)
	{
		MeshResourceCache mesh{};
		mesh.indexCount = (i + 1u) * 3u;
		mesh.vertexCount = (i + 1u) * 4u;
		meshIds.push_back(rm.RegisterMeshCacheForTest(mesh));

		MaterialResourceCache mat{};
		mat.pipelineName = (i % 2u == 0u) ? "GBuffer::Opaque" : "Forward::PBR";
		mat.alphaMode = (i % 5u == 0u) ? EAlphaMode::Blend : EAlphaMode::Opaque;
		matIds.push_back(rm.RegisterMaterialCacheForTest(mat));
	}

	PipelineResourceCache pOpaque{};
	pOpaque.name = "GBuffer::Opaque";
	pOpaque.layoutName = "GBuffer::Standard";
	pOpaque.pipeline = Handle(1u, 1u, static_cast<uint8_t>(HandleType::Pipeline));
	pOpaque.pipelineLayout = Handle(1u, 1u, static_cast<uint8_t>(HandleType::PipelineLayout));
	const ResourceId opaqueId = rm.RegisterPipelineCacheForTest(pOpaque);

	PipelineResourceCache pForward{};
	pForward.name = "Forward::PBR";
	pForward.layoutName = "Forward::PBR";
	pForward.pipeline = Handle(2u, 1u, static_cast<uint8_t>(HandleType::Pipeline));
	pForward.pipelineLayout = Handle(2u, 1u, static_cast<uint8_t>(HandleType::PipelineLayout));
	const ResourceId forwardId = rm.RegisterPipelineCacheForTest(pForward);

	JobSystem js(4);
	{
		const auto view = rm.AcquireReadView();
		EXPECT_EQ(view.FindMesh(InvalidResourceId), nullptr);
		EXPECT_EQ(view.FindMaterial(InvalidResourceId), nullptr);
		EXPECT_EQ(view.FindPipeline(InvalidResourceId), nullptr);
		EXPECT_EQ(view.FindPipeline("DoesNotExist"), nullptr);
		ASSERT_NE(view.FindPipeline(opaqueId), nullptr);
		EXPECT_EQ(view.FindPipeline(opaqueId)->bindingKind, EPipelineLayoutBindingKind::Standard3Set);
		ASSERT_NE(view.FindPipeline(forwardId), nullptr);
		EXPECT_EQ(view.FindPipeline(forwardId)->bindingKind, EPipelineLayoutBindingKind::ForwardPBR4Set);

		std::atomic<uint32_t> failures{0u};
		js.ParallelFor(1024u, [&](const uint32_t iter) {
			const uint32_t			   idx = iter % kCount;
			const MeshResourceCache*   mesh = view.FindMesh(meshIds[idx]);
			const MaterialResourceCache* mat = view.FindMaterial(matIds[idx]);
			const PipelineResourceCache* pipe = view.FindPipeline(mat ? std::string_view(mat->pipelineName) : std::string_view{});
			if (!mesh || mesh->indexCount != (idx + 1u) * 3u || !mat || !pipe)
				failures.fetch_add(1u, std::memory_order_relaxed);
		});
		EXPECT_EQ(failures.load(), 0u);
	}
}
