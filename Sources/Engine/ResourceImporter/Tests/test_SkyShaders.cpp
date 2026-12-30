#include <Common/AssetPath.hpp>
#include <ResourceImporter/ResourceImporter.hpp>
#include <gtest/gtest.h>

using namespace BetterThanNothing;

TEST(SkyShadersTest, CompileTransmittanceLutShader)
{
	ResourceImporter	 importer;
	const ImportedShader comp = importer.ImportShader(AssetPath::Resolve("Shaders/sky/transmittance_lut.comp"));
	EXPECT_EQ(comp.type, EShaderType::Compute);
	EXPECT_FALSE(comp.spirv.empty());
}

TEST(SkyShadersTest, CompileMultiScatteringLutShader)
{
	ResourceImporter	 importer;
	const ImportedShader comp = importer.ImportShader(AssetPath::Resolve("Shaders/sky/multiscattering_lut.comp"));
	EXPECT_EQ(comp.type, EShaderType::Compute);
	EXPECT_FALSE(comp.spirv.empty());
}

TEST(SkyShadersTest, CompileGroundIrradianceLutShader)
{
	ResourceImporter	 importer;
	const ImportedShader comp = importer.ImportShader(AssetPath::Resolve("Shaders/sky/ground_irradiance_lut.comp"));
	EXPECT_EQ(comp.type, EShaderType::Compute);
	EXPECT_FALSE(comp.spirv.empty());
}

TEST(SkyShadersTest, CompileSkyViewLutShader)
{
	ResourceImporter	 importer;
	const ImportedShader comp = importer.ImportShader(AssetPath::Resolve("Shaders/sky/skyview_lut.comp"));
	EXPECT_EQ(comp.type, EShaderType::Compute);
	EXPECT_FALSE(comp.spirv.empty());
}

TEST(SkyShadersTest, CompileBrdfLutShader)
{
	ResourceImporter	 importer;
	const ImportedShader comp = importer.ImportShader(AssetPath::Resolve("Shaders/sky/brdf_lut.comp"));
	EXPECT_EQ(comp.type, EShaderType::Compute);
	EXPECT_FALSE(comp.spirv.empty());
}

TEST(SkyShadersTest, CompileIrradianceAndPrefilterShaders)
{
	ResourceImporter	 importer;
	const ImportedShader irr = importer.ImportShader(AssetPath::Resolve("Shaders/sky/irradiance_convolve.comp"));
	EXPECT_EQ(irr.type, EShaderType::Compute);
	EXPECT_FALSE(irr.spirv.empty());

	const ImportedShader pref = importer.ImportShader(AssetPath::Resolve("Shaders/sky/prefilter_env.comp"));
	EXPECT_EQ(pref.type, EShaderType::Compute);
	EXPECT_FALSE(pref.spirv.empty());
}

TEST(SkyShadersTest, CompileSkyRenderShader)
{
	ResourceImporter	 importer;
	const ImportedShader comp = importer.ImportShader(AssetPath::Resolve("Shaders/sky/sky_render.comp"));
	EXPECT_EQ(comp.type, EShaderType::Compute);
	EXPECT_FALSE(comp.spirv.empty());
}

TEST(SkyShadersTest, CompileCloudRaymarchShader)
{
	ResourceImporter	 importer;
	const ImportedShader comp = importer.ImportShader(AssetPath::Resolve("Shaders/clouds/cloud_raymarch.comp"));
	EXPECT_EQ(comp.type, EShaderType::Compute);
	EXPECT_FALSE(comp.spirv.empty());
}

TEST(SkyShadersTest, CompileCloudCompositeShader)
{
	ResourceImporter	 importer;
	const ImportedShader comp = importer.ImportShader(AssetPath::Resolve("Shaders/clouds/cloud_composite.comp"));
	EXPECT_EQ(comp.type, EShaderType::Compute);
	EXPECT_FALSE(comp.spirv.empty());
}

TEST(SkyShadersTest, CompileAerialPerspectiveFroxelsShader)
{
	ResourceImporter	 importer;
	const ImportedShader comp = importer.ImportShader(AssetPath::Resolve("Shaders/sky/aerial_perspective_froxels.comp"));
	EXPECT_EQ(comp.type, EShaderType::Compute);
	EXPECT_FALSE(comp.spirv.empty());
}

TEST(SkyShadersTest, CompileCloudReprojectShader)
{
	ResourceImporter	 importer;
	const ImportedShader comp = importer.ImportShader(AssetPath::Resolve("Shaders/clouds/cloud_reproject.comp"));
	EXPECT_EQ(comp.type, EShaderType::Compute);
	EXPECT_FALSE(comp.spirv.empty());
}

TEST(SkyShadersTest, CompileCloudShadowMapShader)
{
	ResourceImporter	 importer;
	const ImportedShader comp = importer.ImportShader(AssetPath::Resolve("Shaders/clouds/cloud_shadow_map.comp"));
	EXPECT_EQ(comp.type, EShaderType::Compute);
	EXPECT_FALSE(comp.spirv.empty());
}

TEST(SkyShadersTest, CompileCloudShadowBlurShader)
{
	ResourceImporter	 importer;
	const ImportedShader comp = importer.ImportShader(AssetPath::Resolve("Shaders/clouds/cloud_shadow_blur.comp"));
	EXPECT_EQ(comp.type, EShaderType::Compute);
	EXPECT_FALSE(comp.spirv.empty());
}

TEST(SkyShadersTest, CompileCloudWaterReflectionShader)
{
	ResourceImporter	 importer;
	const ImportedShader comp = importer.ImportShader(AssetPath::Resolve("Shaders/clouds/cloud_water_reflection.comp"));
	EXPECT_EQ(comp.type, EShaderType::Compute);
	EXPECT_FALSE(comp.spirv.empty());
}
