#include <Data/Graphics/GlobalUniformData.hpp>
#include <Renderer/RenderFrameSnapshot.hpp>
#include <Renderer/System/GrassSystem.hpp>
#include <gtest/gtest.h>

using namespace BetterThanNothing;

TEST(GrassSystemTest, CopiesSettingsAndAppliesUniformsFromSnapshot)
{
	GrassSystem			system;
	RenderFrameSnapshot snapshot{};
	snapshot.settings.enableProceduralGrass = true;
	snapshot.settings.grassWindStrength = 1.75f;
	snapshot.settings.grassWindSpeed = 2.25f;
	snapshot.settings.grassFadeDistance = 120.0f;
	snapshot.settings.grassTranslucency = 0.85f;
	snapshot.settings.grassShadowMaskStrength = 0.55f;
	snapshot.settings.grassFarParallaxStrength = 0.90f;

	const GrassFrameData& frame = system.Update(snapshot);
	EXPECT_TRUE(frame.enabled);
	EXPECT_FLOAT_EQ(frame.windStrength, 1.75f);
	EXPECT_FLOAT_EQ(frame.windSpeed, 2.25f);
	EXPECT_FLOAT_EQ(frame.fadeDistance, 120.0f);
	EXPECT_FLOAT_EQ(frame.translucency, 0.85f);
	EXPECT_FLOAT_EQ(frame.shadowMaskStrength, 0.55f);
	EXPECT_FLOAT_EQ(frame.farParallaxStrength, 0.90f);

	GlobalUniformData uniforms{};
	system.ApplyToGlobalUniforms(uniforms);
	EXPECT_FLOAT_EQ(uniforms.grassWindStrength, 1.75f);
	EXPECT_FLOAT_EQ(uniforms.grassWindSpeed, 2.25f);
	EXPECT_FLOAT_EQ(uniforms.grassFadeDistance, 120.0f);
	EXPECT_FLOAT_EQ(uniforms.grassTranslucency, 0.85f);
	EXPECT_FLOAT_EQ(uniforms.grassShadowMaskStrength, 0.55f);
	EXPECT_FLOAT_EQ(uniforms.grassFarParallaxStrength, 0.90f);
}

TEST(GrassSystemTest, DisabledGrassReportsDisabledAndStillAppliesUniforms)
{
	GrassSystem			system;
	RenderFrameSnapshot snapshot{};
	snapshot.settings.enableProceduralGrass = false;
	snapshot.settings.grassWindStrength = 0.5f;
	snapshot.settings.grassWindSpeed = 0.8f;
	snapshot.settings.grassFadeDistance = 90.0f;

	const GrassFrameData& frame = system.Update(snapshot);
	EXPECT_FALSE(frame.enabled);
	EXPECT_FLOAT_EQ(frame.windStrength, 0.5f);
	EXPECT_FLOAT_EQ(frame.windSpeed, 0.8f);
	EXPECT_FLOAT_EQ(frame.fadeDistance, 90.0f);

	GlobalUniformData uniforms{};
	system.ApplyToGlobalUniforms(uniforms);
	EXPECT_FLOAT_EQ(uniforms.grassWindStrength, 0.5f);
	EXPECT_FLOAT_EQ(uniforms.grassWindSpeed, 0.8f);
	EXPECT_FLOAT_EQ(uniforms.grassFadeDistance, 90.0f);
}

TEST(GrassSystemTest, EncodeMorton2DInterleavesBits)
{
	EXPECT_EQ(GrassSystem::EncodeMorton2D(0, 0), 0u);
	EXPECT_EQ(GrassSystem::EncodeMorton2D(1, 0), 1u);
	EXPECT_EQ(GrassSystem::EncodeMorton2D(0, 1), 2u);
	EXPECT_EQ(GrassSystem::EncodeMorton2D(1, 1), 3u);
	EXPECT_EQ(GrassSystem::EncodeMorton2D(2, 0), 4u);
	EXPECT_EQ(GrassSystem::EncodeMorton2D(0, 2), 8u);
}

TEST(GrassSystemTest, GeneratePregeneratedPatchIsMortonSortedAndInRange)
{
	const auto patch = GrassSystem::GeneratePregeneratedPatch(256u, 42u);
	ASSERT_EQ(patch.size(), 256u);

	uint32_t prevMorton = 0u;
	for (size_t i = 0; i < patch.size(); ++i)
	{
		const auto& b = patch[i];
		const float lx = b.posAngleThreshold.GetX();
		const float lz = b.posAngleThreshold.GetY();
		EXPECT_GE(lx, 0.0f);
		EXPECT_LE(lx, 1.0f);
		EXPECT_GE(lz, 0.0f);
		EXPECT_LE(lz, 1.0f);
		EXPECT_GE(b.posAngleThreshold.GetW(), 0.0f);
		EXPECT_LE(b.posAngleThreshold.GetW(), 1.0f);
		EXPECT_GT(b.shapeColor.GetX(), 0.0f);
		EXPECT_GT(b.shapeColor.GetY(), 0.0f);
		EXPECT_GE(b.shapeColor.GetZ(), 0.25f);
		EXPECT_LE(b.shapeColor.GetZ(), 0.95f);

		const uint16_t mx = static_cast<uint16_t>(lx * 65535.0f);
		const uint16_t mz = static_cast<uint16_t>(lz * 65535.0f);
		const uint32_t morton = GrassSystem::EncodeMorton2D(mx, mz);
		if (i > 0u)
			EXPECT_GE(morton, prevMorton);
		prevMorton = morton;
	}
}

TEST(GrassSystemTest, GenerateBladeTemplateMeshHasCentralSpine)
{
	const MeshData blade = GrassSystem::GenerateBladeTemplateMesh();
	EXPECT_EQ(blade.vertices.size(), 7u);
	EXPECT_EQ(blade.indices.size(), GRASS_BLADE_INDEX_COUNT);
	for (const uint32_t idx : blade.indices)
		EXPECT_LT(idx, blade.vertices.size());
}

TEST(GrassSystemTest, ComputeTileBladeCountLODMatchesFanFormula)
{
	EXPECT_EQ(GrassSystem::ComputeTileBladeCountLOD(0.0f, 0.0f, 100.0f, 1024u), 1024u);
	EXPECT_EQ(GrassSystem::ComputeTileBladeCountLOD(100.0f, 0.0f, 100.0f, 1024u), 128u);
	EXPECT_GT(GrassSystem::ComputeTileBladeCountLOD(20.0f, 0.0f, 100.0f, 1024u),
			  GrassSystem::ComputeTileBladeCountLOD(80.0f, 0.0f, 100.0f, 1024u));
}

TEST(GrassSystemTest, ComputeCylindricalShadowMaskIncreasesWithHeightAndElevation)
{
	const float baseLowSun = GrassSystem::ComputeCylindricalShadowMask(0.0f, 0.0f, 1.0f);
	const float tipLowSun = GrassSystem::ComputeCylindricalShadowMask(1.0f, 0.0f, 1.0f);
	const float baseHighSun = GrassSystem::ComputeCylindricalShadowMask(0.0f, 1.0f, 1.0f);
	const float disabled = GrassSystem::ComputeCylindricalShadowMask(0.0f, 0.0f, 0.0f);

	EXPECT_LT(baseLowSun, tipLowSun);
	EXPECT_LT(baseLowSun, baseHighSun);
	EXPECT_FLOAT_EQ(disabled, 1.0f);
}

TEST(GrassSystemTest, CollectsCameraAndSceneColliders)
{
	GrassSystem			system;
	RenderFrameSnapshot snapshot{};
	snapshot.settings.enableProceduralGrass = true;
	snapshot.settings.enableGrassCollisions = true;
	snapshot.settings.enableGrassCameraCollider = true;
	snapshot.settings.grassCameraColliderRadius = 1.5f;
	snapshot.camera.worldPosition = Vector3(10.0f, 2.0f, 20.0f);
	snapshot.grassColliders.emplace_back(12.0f, 1.0f, 22.0f, 2.0f);

	const GrassFrameData& frame = system.Update(snapshot);
	ASSERT_EQ(frame.activeColliderCount, 2u);
	ASSERT_EQ(frame.colliders.size(), 2u);
	EXPECT_FLOAT_EQ(frame.colliders[0].GetX(), 10.0f);
	EXPECT_FLOAT_EQ(frame.colliders[0].GetW(), 1.5f);
	EXPECT_FLOAT_EQ(frame.colliders[1].GetX(), 12.0f);
	EXPECT_FLOAT_EQ(frame.colliders[1].GetW(), 2.0f);
}
