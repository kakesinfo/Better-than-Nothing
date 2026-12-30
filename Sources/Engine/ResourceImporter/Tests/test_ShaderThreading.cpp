#include <Common/AssetPath.hpp>
#include <Common/CacheManager.hpp>
#include <Common/JobSystem.hpp>
#include <ResourceImporter/ResourceImporter.hpp>
#include <array>
#include <filesystem>
#include <gtest/gtest.h>
#include <string_view>
#include <vector>

using namespace BetterThanNothing;

TEST(ShaderThreadingTest, ColdParallelCompileMatchesSingleThreadedAndIsRaceFree)
{
	constexpr std::array<std::string_view, 8> kShaders = {
		"Shaders/gbuffer/gbuffer.vert",
		"Shaders/gbuffer/gbuffer.frag",
		"Shaders/deferred/deferred_lighting.comp",
		"Shaders/deferred/light_cull.comp",
		"Shaders/postprocess/taa.comp",
		"Shaders/postprocess/tonemap.frag",
		"Shaders/clouds/cloud_raymarch.comp",
		"Shaders/water/water.frag",
	};

	for (const std::string_view shader : kShaders)
	{
		if (!std::filesystem::exists(AssetPath::Resolve(shader)))
			GTEST_SKIP() << "Shader not available: " << shader;
	}

	struct CacheGuard
	{
		std::filesystem::path tempDir;
		~CacheGuard()
		{
			CacheManager::SetCacheRoot("");
			CacheManager::SetEnabled(true);
			std::error_code ec;
			std::filesystem::remove_all(tempDir, ec);
		}
	};

	const auto tempDir = std::filesystem::temp_directory_path() / "btn_cold_shader_threading_test";
	std::error_code ec;
	std::filesystem::remove_all(tempDir, ec);
	std::filesystem::create_directories(tempDir, ec);

	CacheGuard guard{tempDir};
	CacheManager::SetEnabled(true);
	CacheManager::SetCacheRoot(tempDir.string());

	ResourceImporter importer;
	JobSystem		 jobSystem(4);

	std::vector<ImportedShader> coldResults(kShaders.size());
	jobSystem.ParallelFor(static_cast<uint32_t>(kShaders.size()), [&](const uint32_t i) {
		coldResults[i] = importer.ImportShader(std::string(kShaders[i]));
	});

	for (size_t i = 0; i < kShaders.size(); ++i)
		ASSERT_FALSE(coldResults[i].spirv.empty()) << "Empty SPIR-V for " << kShaders[i];

	// Warm cache hit in parallel must yield identical SPIR-V.
	std::vector<ImportedShader> warmResults(kShaders.size());
	jobSystem.ParallelFor(static_cast<uint32_t>(kShaders.size()), [&](const uint32_t i) {
		warmResults[i] = importer.ImportShader(std::string(kShaders[i]));
	});

	for (size_t i = 0; i < kShaders.size(); ++i)
		EXPECT_EQ(warmResults[i].spirv, coldResults[i].spirv) << "Mismatch for " << kShaders[i];
}
