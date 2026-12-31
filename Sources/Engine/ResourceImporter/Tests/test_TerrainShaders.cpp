#include <Common/AssetPath.hpp>
#include <ResourceImporter/ResourceImporter.hpp>
#include <gtest/gtest.h>

using namespace BetterThanNothing;

TEST(TerrainShadersTest, CompileTerrainGBufferFragShader)
{
	ResourceImporter	 importer;
	const ImportedShader frag = importer.ImportShader(AssetPath::Resolve("Shaders/gbuffer/terrain_gbuffer.frag"));
	EXPECT_EQ(frag.type, EShaderType::Fragment);
	EXPECT_FALSE(frag.spirv.empty());
}

TEST(TerrainShadersTest, CompileGrassGBufferShaders)
{
	ResourceImporter	 importer;
	const ImportedShader vert = importer.ImportShader(AssetPath::Resolve("Shaders/gbuffer/grass_gbuffer.vert"));
	EXPECT_EQ(vert.type, EShaderType::Vertex);
	EXPECT_FALSE(vert.spirv.empty());

	const ImportedShader frag = importer.ImportShader(AssetPath::Resolve("Shaders/gbuffer/grass_gbuffer.frag"));
	EXPECT_EQ(frag.type, EShaderType::Fragment);
	EXPECT_FALSE(frag.spirv.empty());
}

TEST(TerrainShadersTest, CompileWaterShaders)
{
	ResourceImporter	 importer;
	const ImportedShader vert = importer.ImportShader(AssetPath::Resolve("Shaders/water/water.vert"));
	EXPECT_EQ(vert.type, EShaderType::Vertex);
	EXPECT_FALSE(vert.spirv.empty());

	const ImportedShader frag = importer.ImportShader(AssetPath::Resolve("Shaders/water/water.frag"));
	EXPECT_EQ(frag.type, EShaderType::Fragment);
	EXPECT_FALSE(frag.spirv.empty());
}

TEST(TerrainShadersTest, CompileUnderwaterWaterShaders)
{
	ResourceImporter importer;
	// The underwater pipeline shares water.vert, compiled in CompileWaterShaders.
	const ImportedShader frag = importer.ImportShader(AssetPath::Resolve("Shaders/water/water_underwater.frag"));
	EXPECT_EQ(frag.type, EShaderType::Fragment);
	EXPECT_FALSE(frag.spirv.empty());
}

TEST(TerrainShadersTest, CompilePersistentFoamShader)
{
	ResourceImporter importer;
	const ImportedShader frag = importer.ImportShader(AssetPath::Resolve("Shaders/water/water_foam.frag"));
	EXPECT_EQ(frag.type, EShaderType::Fragment);
	EXPECT_FALSE(frag.spirv.empty());
}

TEST(TerrainShadersTest, CompileTerrainTessellationShaders)
{
	ResourceImporter	 importer;
	const ImportedShader vert = importer.ImportShader(AssetPath::Resolve("Shaders/gbuffer/terrain_tess.vert"));
	EXPECT_EQ(vert.type, EShaderType::Vertex);
	EXPECT_FALSE(vert.spirv.empty());

	const ImportedShader tesc = importer.ImportShader(AssetPath::Resolve("Shaders/gbuffer/terrain_tess.tesc"));
	EXPECT_EQ(tesc.type, EShaderType::TessellationControl);
	EXPECT_FALSE(tesc.spirv.empty());

	const ImportedShader tese = importer.ImportShader(AssetPath::Resolve("Shaders/gbuffer/terrain_tess.tese"));
	EXPECT_EQ(tese.type, EShaderType::TessellationEvaluation);
	EXPECT_FALSE(tese.spirv.empty());
}

TEST(TerrainShadersTest, CompileWaterTessellationShaders)
{
	ResourceImporter	 importer;
	const ImportedShader vert = importer.ImportShader(AssetPath::Resolve("Shaders/water/water_tess.vert"));
	EXPECT_EQ(vert.type, EShaderType::Vertex);
	EXPECT_FALSE(vert.spirv.empty());

	const ImportedShader tesc = importer.ImportShader(AssetPath::Resolve("Shaders/water/water_tess.tesc"));
	EXPECT_EQ(tesc.type, EShaderType::TessellationControl);
	EXPECT_FALSE(tesc.spirv.empty());

	const ImportedShader tese = importer.ImportShader(AssetPath::Resolve("Shaders/water/water_tess.tese"));
	EXPECT_EQ(tese.type, EShaderType::TessellationEvaluation);
	EXPECT_FALSE(tese.spirv.empty());
}

TEST(TerrainShadersTest, CompileGpuGrassShaders)
{
	ResourceImporter	 importer;
	const ImportedShader sim = importer.ImportShader(AssetPath::Resolve("Shaders/grass/grass_simulate.comp"));
	EXPECT_EQ(sim.type, EShaderType::Compute);
	EXPECT_FALSE(sim.spirv.empty());

	const ImportedShader cull = importer.ImportShader(AssetPath::Resolve("Shaders/grass/grass_cull.comp"));
	EXPECT_EQ(cull.type, EShaderType::Compute);
	EXPECT_FALSE(cull.spirv.empty());

	const ImportedShader vert = importer.ImportShader(AssetPath::Resolve("Shaders/grass/grass_instanced.vert"));
	EXPECT_EQ(vert.type, EShaderType::Vertex);
	EXPECT_FALSE(vert.spirv.empty());
}

TEST(TerrainShadersTest, CompileTerrainMdiShaders)
{
	ResourceImporter	 importer;
	const ImportedShader vert = importer.ImportShader(AssetPath::Resolve("Shaders/gbuffer/terrain_mdi.vert"));
	EXPECT_EQ(vert.type, EShaderType::Vertex);
	EXPECT_FALSE(vert.spirv.empty());

	const ImportedShader tessVert = importer.ImportShader(AssetPath::Resolve("Shaders/gbuffer/terrain_tess_mdi.vert"));
	EXPECT_EQ(tessVert.type, EShaderType::Vertex);
	EXPECT_FALSE(tessVert.spirv.empty());
}
