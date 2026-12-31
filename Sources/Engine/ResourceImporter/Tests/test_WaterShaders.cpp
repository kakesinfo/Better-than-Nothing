#include <Common/AssetPath.hpp>
#include <ResourceImporter/ResourceImporter.hpp>
#include <gtest/gtest.h>
#include <array>
#include <fstream>
#include <iterator>
#include <string>
#include <utility>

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

TEST(WaterShadersTest, OpticalPresetsAreSharedByEveryConsumer)
{
	const std::array<std::pair<const char*, const char*>, 5> consumers{{
		{"Shaders/water/water.frag", "#include \"water_optics_common.glsl\""},
		{"Shaders/water/water_underwater.frag", "#include \"water_optics_common.glsl\""},
		{"Shaders/deferred/deferred_lighting.comp", "#include \"Shaders/water/water_optics_common.glsl\""},
		{"Shaders/postprocess/tonemap.frag", "#include \"Shaders/water/water_optics_common.glsl\""},
		{"Shaders/main/main.frag", "#include \"Shaders/water/water_optics_common.glsl\""},
	}};

	for (const auto& [path, include] : consumers)
	{
		SCOPED_TRACE(path);
		std::ifstream input(AssetPath::Resolve(path));
		ASSERT_TRUE(input.good());
		const std::string source((std::istreambuf_iterator<char>(input)), std::istreambuf_iterator<char>());
		EXPECT_NE(source.find(include), std::string::npos);
		EXPECT_EQ(source.find("vec3 WaterPresetValue("), std::string::npos);
		EXPECT_EQ(source.find("vec3 WaterAbsorptionCoeff("), std::string::npos);
		EXPECT_EQ(source.find("vec3 WaterScatterAlbedo("), std::string::npos);
	}

	std::ifstream input(AssetPath::Resolve("Shaders/water/water_optics_common.glsl"));
	ASSERT_TRUE(input.good());
	const std::string source((std::istreambuf_iterator<char>(input)), std::istreambuf_iterator<char>());
	EXPECT_NE(source.find("vec3 WaterPresetValue("), std::string::npos);
	EXPECT_NE(source.find("vec3 WaterAbsorptionCoeff("), std::string::npos);
	EXPECT_NE(source.find("vec3 WaterScatterAlbedo("), std::string::npos);
	EXPECT_EQ(source.find("0.97756868"), std::string::npos);
	EXPECT_EQ(source.find("0.96636376"), std::string::npos);
	EXPECT_NE(source.find("vec3 WaterUnderwaterScatterColor("), std::string::npos);

	for (const char* path : {"Shaders/deferred/deferred_lighting.comp", "Shaders/water/water_underwater.frag"})
	{
		SCOPED_TRACE(path);
		std::ifstream consumer(AssetPath::Resolve(path));
		ASSERT_TRUE(consumer.good());
		const std::string consumerSrc((std::istreambuf_iterator<char>(consumer)), std::istreambuf_iterator<char>());
		EXPECT_NE(consumerSrc.find("WaterUnderwaterScatterColor("), std::string::npos);
	}
}

TEST(WaterShadersTest, CausticsUseSnellEntryAndHoistInvariantWork)
{
	const auto readText = [](const char* path) {
		std::ifstream input(AssetPath::Resolve(path));
		EXPECT_TRUE(input.good()) << path;
		return std::string((std::istreambuf_iterator<char>(input)), std::istreambuf_iterator<char>());
	};
	const auto countOccurrences = [](const std::string& source, const std::string& needle) {
		std::size_t count = 0;
		for (std::size_t pos = source.find(needle); pos != std::string::npos; pos = source.find(needle, pos + needle.size()))
			++count;
		return count;
	};

	const std::string optics = readText("Shaders/water/water_optics_common.glsl");
	EXPECT_NE(optics.find("refract(-sunL, vec3(0.0, 1.0, 0.0), 1.0 / WATER_IOR)"), std::string::npos);
	EXPECT_NE(optics.find("worldXZ - down.xz * (waterDepth / max(-down.y, 1e-4))"), std::string::npos);

	const std::string deferred = readText("Shaders/deferred/deferred_lighting.comp");
	EXPECT_NE(deferred.find("WaterCausticEntryXZ(worldPos.xz, waterDepth, sunL)"), std::string::npos);
	EXPECT_EQ(deferred.find("worldPos.xz + sunL.xz * (waterDepth"), std::string::npos);
	EXPECT_EQ(countOccurrences(deferred, "WaterCoverageAt(worldPos.xz, worldPos.y, globalUniforms.waterLevel, localWaterLevel)"), 1u);

	const std::string waves = readText("Shaders/water/wave_common.glsl");
	const std::size_t evalBegin = waves.find("void EvaluateWaterWaves(");
	const std::size_t heightBegin = waves.find("float GerstnerHeight(");
	const std::size_t orbitalBegin = waves.find("vec2 GerstnerOrbital(");
	ASSERT_NE(evalBegin, std::string::npos);
	ASSERT_NE(heightBegin, std::string::npos);
	ASSERT_NE(orbitalBegin, std::string::npos);
	const std::string evalBody = waves.substr(evalBegin, heightBegin - evalBegin);
	const std::string heightBody = waves.substr(heightBegin, orbitalBegin - heightBegin);
	const std::string orbital = waves.substr(orbitalBegin);
	for (const std::string& body : {evalBody, heightBody, orbital})
	{
		EXPECT_EQ(countOccurrences(body, "WaterDomainWarp("), 1u);
		EXPECT_NE(body.find("WaterWavePhaseFromWarpedXZ(wave, warpedXZ, t, depth, windDirXZ)"), std::string::npos);
		EXPECT_EQ(body.find("WaterWavePhase(wave, xz, t, depth, windDirXZ)"), std::string::npos);
	}
}

TEST(WaterShadersTest, UnderwaterVisibilityUsesLocalFacingInsteadOfGlobalRayY)
{
	std::ifstream input(AssetPath::Resolve("Shaders/water/water_underwater.frag"));
	ASSERT_TRUE(input.good());
	const std::string source((std::istreambuf_iterator<char>(input)), std::istreambuf_iterator<char>());

	EXPECT_NE(source.find("float facing = dot(rayDir, N);"), std::string::npos);
	EXPECT_NE(source.find("float cosI = clamp(facing, 0.0, 1.0);"), std::string::npos);
	EXPECT_NE(source.find("float facingWidth = max(fwidth(facing), 1e-5);"), std::string::npos);
	EXPECT_NE(source.find("float underside = smoothstep(0.0, facingWidth, facing);"), std::string::npos);
	EXPECT_NE(source.find("hitCoverage * occlusion * underside"), std::string::npos);
	EXPECT_NE(source.find("underside < 0.5"), std::string::npos);
	EXPECT_NE(source.find("refrIsAboveWater"), std::string::npos);
	EXPECT_EQ(source.find("rayDir.y <= 0.001"), std::string::npos);

	const std::size_t derivative = source.find("fwidth(facing)");
	ASSERT_NE(derivative, std::string::npos);
	const std::size_t visibilityDiscard = source.find("if (dist <= 0.0001", derivative);
	ASSERT_NE(visibilityDiscard, std::string::npos);
	EXPECT_LT(derivative, visibilityDiscard);
}

TEST(WaterShadersTest, PlanarReflectionPrecedesAndGatesSSR)
{
	std::ifstream input(AssetPath::Resolve("Shaders/water/water.frag"));
	ASSERT_TRUE(input.good());
	const std::string source((std::istreambuf_iterator<char>(input)), std::istreambuf_iterator<char>());

	const std::size_t planar = source.find("vec4 planarReflection = SamplePlanarReflection(inWorldPos");
	const std::size_t gate = source.find("globalUniforms.waterSSRStrength > 0.001 && planarBlend < 0.999");
	const std::size_t ssr = source.find("vec4 ssr = SampleSSR(inWorldPos");
	ASSERT_NE(planar, std::string::npos);
	ASSERT_NE(gate, std::string::npos);
	ASSERT_NE(ssr, std::string::npos);
	EXPECT_LT(planar, gate);
	EXPECT_LT(gate, ssr);
}

TEST(WaterShadersTest, DistortionUsesOnlyTangentialViewSpacePerturbation)
{
	std::ifstream input(AssetPath::Resolve("Shaders/water/water.frag"));
	ASSERT_TRUE(input.good());
	const std::string source((std::istreambuf_iterator<char>(input)), std::istreambuf_iterator<char>());

	EXPECT_EQ(source.find("uv += N.xz"), std::string::npos);
	EXPECT_EQ(source.find("vec2 offset = N.xz"), std::string::npos);
	EXPECT_EQ(source.find("vec2 refractOffset = N.xz"), std::string::npos);
	EXPECT_EQ(source.find("vec4(direction, 0.0)"), std::string::npos);
	EXPECT_EQ(source.find("vec3 reflectedN"), std::string::npos);
	EXPECT_NE(source.find("vec4(N.x, 0.0, N.z, 0.0)"), std::string::npos);
	EXPECT_NE(source.find("return vec2(viewXY.x, -viewXY.y);"), std::string::npos);
	EXPECT_NE(source.find("return vec2(-viewXY.x, viewXY.y);"), std::string::npos);
	EXPECT_NE(source.find("uv += WaterPlanarDirectionXY(N)"), std::string::npos);
	EXPECT_NE(source.find("vec2 offset = WaterScreenDirectionXY(N)"), std::string::npos);
	EXPECT_NE(source.find("vec2 refractOffset = WaterScreenDirectionXY(N)"), std::string::npos);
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

TEST(WaterShadersTest, TonemapUnderwaterVeilGatesSunAndDistance)
{
	ResourceImporter importer;
	const ImportedShader tonemap = importer.ImportShader(AssetPath::Resolve("Shaders/postprocess/tonemap.frag"));
	EXPECT_EQ(tonemap.type, EShaderType::Fragment);
	EXPECT_FALSE(tonemap.spirv.empty());

	std::ifstream input(AssetPath::Resolve("Shaders/postprocess/tonemap.frag"));
	ASSERT_TRUE(input.good());
	const std::string source((std::istreambuf_iterator<char>(input)), std::istreambuf_iterator<char>());
	EXPECT_NE(source.find("sunHorizonFade"), std::string::npos);
	EXPECT_NE(source.find("distFactor"), std::string::npos);
}

TEST(WaterShadersTest, ForwardMainShaderCompilesWithSharedUnderwaterFog)
{
	ResourceImporter importer;
	const ImportedShader mainFrag = importer.ImportShader(AssetPath::Resolve("Shaders/main/main.frag"));
	EXPECT_EQ(mainFrag.type, EShaderType::Fragment);
	EXPECT_FALSE(mainFrag.spirv.empty());

	std::ifstream input(AssetPath::Resolve("Shaders/main/main.frag"));
	ASSERT_TRUE(input.good());
	const std::string source((std::istreambuf_iterator<char>(input)), std::istreambuf_iterator<char>());
	EXPECT_NE(source.find("WaterUnderwaterScatterColor("), std::string::npos);
}
