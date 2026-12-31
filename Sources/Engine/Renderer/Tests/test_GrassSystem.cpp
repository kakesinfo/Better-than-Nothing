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

	const GrassFrameData& frame = system.Update(snapshot);
	EXPECT_TRUE(frame.enabled);
	EXPECT_FLOAT_EQ(frame.windStrength, 1.75f);
	EXPECT_FLOAT_EQ(frame.windSpeed, 2.25f);
	EXPECT_FLOAT_EQ(frame.fadeDistance, 120.0f);

	GlobalUniformData uniforms{};
	system.ApplyToGlobalUniforms(uniforms);
	EXPECT_FLOAT_EQ(uniforms.grassWindStrength, 1.75f);
	EXPECT_FLOAT_EQ(uniforms.grassWindSpeed, 2.25f);
	EXPECT_FLOAT_EQ(uniforms.grassFadeDistance, 120.0f);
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
