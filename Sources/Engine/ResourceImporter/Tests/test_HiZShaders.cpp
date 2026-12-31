#include <Common/AssetPath.hpp>
#include <ResourceImporter/ResourceImporter.hpp>
#include <gtest/gtest.h>

using namespace BetterThanNothing;

TEST(HiZShadersTest, CopyDownsampleAndCullCompileToSpirv)
{
	ResourceImporter importer;

	const ImportedShader copy = importer.ImportShader(AssetPath::Resolve("Shaders/hiz/hi_z_copy.comp"));
	EXPECT_EQ(copy.type, EShaderType::Compute);
	EXPECT_FALSE(copy.spirv.empty());

	const ImportedShader downsample = importer.ImportShader(AssetPath::Resolve("Shaders/hiz/hi_z_downsample.comp"));
	EXPECT_EQ(downsample.type, EShaderType::Compute);
	EXPECT_FALSE(downsample.spirv.empty());

	const ImportedShader cull = importer.ImportShader(AssetPath::Resolve("Shaders/hiz/gpu_cull.comp"));
	EXPECT_EQ(cull.type, EShaderType::Compute);
	EXPECT_FALSE(cull.spirv.empty());
}

TEST(HiZShadersTest, MdiGBufferShadersCompileToSpirv)
{
	ResourceImporter importer;

	const ImportedShader vert = importer.ImportShader(AssetPath::Resolve("Shaders/gbuffer/gbuffer_mdi.vert"));
	EXPECT_EQ(vert.type, EShaderType::Vertex);
	EXPECT_FALSE(vert.spirv.empty());

	const ImportedShader frag = importer.ImportShader(AssetPath::Resolve("Shaders/gbuffer/gbuffer_mdi.frag"));
	EXPECT_EQ(frag.type, EShaderType::Fragment);
	EXPECT_FALSE(frag.spirv.empty());
}

TEST(HiZShadersTest, InstancedGBufferVertexShaderCompilesToSpirv)
{
	ResourceImporter importer;

	const ImportedShader vert = importer.ImportShader(AssetPath::Resolve("Shaders/gbuffer/gbuffer_instanced.vert"));
	EXPECT_EQ(vert.type, EShaderType::Vertex);
	EXPECT_FALSE(vert.spirv.empty());
}
