#include <Common/AssetPath.hpp>
#include <ResourceImporter/ResourceImporter.hpp>
#include <gtest/gtest.h>

using namespace BetterThanNothing;

TEST(WaterShadersTest, SharedWaveBankCompilesInEveryWaterEvaluator)
{
	ResourceImporter importer;

	const ImportedShader vert = importer.ImportShader(AssetPath::Resolve("Shaders/water/water.vert"));
	EXPECT_EQ(vert.type, EShaderType::Vertex);
	EXPECT_FALSE(vert.spirv.empty());

	const ImportedShader frag = importer.ImportShader(AssetPath::Resolve("Shaders/water/water.frag"));
	EXPECT_EQ(frag.type, EShaderType::Fragment);
	EXPECT_FALSE(frag.spirv.empty());

	const ImportedShader underwater = importer.ImportShader(AssetPath::Resolve("Shaders/water/water_underwater.frag"));
	EXPECT_EQ(underwater.type, EShaderType::Fragment);
	EXPECT_FALSE(underwater.spirv.empty());

	const ImportedShader underwaterComposite = importer.ImportShader(AssetPath::Resolve("Shaders/water/water_underwater_composite.frag"));
	EXPECT_EQ(underwaterComposite.type, EShaderType::Fragment);
	EXPECT_FALSE(underwaterComposite.spirv.empty());

	const ImportedShader foam = importer.ImportShader(AssetPath::Resolve("Shaders/water/water_foam.frag"));
	EXPECT_EQ(foam.type, EShaderType::Fragment);
	EXPECT_FALSE(foam.spirv.empty());

	// This include uses the project-root resolution path rather than the
	// same-directory path used by the three water shaders above.
	const ImportedShader deferred = importer.ImportShader(AssetPath::Resolve("Shaders/deferred/deferred_lighting.comp"));
	EXPECT_EQ(deferred.type, EShaderType::Compute);
	EXPECT_FALSE(deferred.spirv.empty());
}

TEST(WaterShadersTest, HeightfieldOverlayShadersCompile)
{
	ResourceImporter importer;
	const ImportedShader vert = importer.ImportShader(AssetPath::Resolve("Shaders/water/heightfield_overlay.vert"));
	EXPECT_EQ(vert.type, EShaderType::Vertex);
	EXPECT_FALSE(vert.spirv.empty());

	const ImportedShader frag = importer.ImportShader(AssetPath::Resolve("Shaders/water/heightfield_overlay.frag"));
	EXPECT_EQ(frag.type, EShaderType::Fragment);
	EXPECT_FALSE(frag.spirv.empty());
}
