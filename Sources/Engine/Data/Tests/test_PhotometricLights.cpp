#include <Data/Graphics/DirectionalLightData.hpp>
#include <Data/Graphics/LightData.hpp>
#include <gtest/gtest.h>

using namespace BetterThanNothing;

TEST(PhotometricLightsTest, DefaultsAndStd430LayoutAreValid)
{
	// Natural std430 layout shared with the GLSL LightData struct (a member after
	// a vec3 sits at its natural offset — these asserts lock the GPU contract).
	static_assert(sizeof(LightData) == 64);
	static_assert(offsetof(LightData, position) == 0);
	static_assert(offsetof(LightData, radius) == 12);
	static_assert(offsetof(LightData, color) == 16);
	static_assert(offsetof(LightData, luminousPowerLm) == 28);
	static_assert(offsetof(LightData, direction) == 32);
	static_assert(offsetof(LightData, cosInnerCone) == 44);
	static_assert(offsetof(LightData, cosOuterCone) == 48);
	static_assert(offsetof(LightData, type) == 52);

	const DirectionalLightData dir{};
	EXPECT_FLOAT_EQ(dir.illuminanceLux, 100000.0f);

	const LightData pt{};
	EXPECT_FLOAT_EQ(pt.luminousPowerLm, 150000.0f);
	EXPECT_FLOAT_EQ(pt.radius, 25.0f);
	EXPECT_EQ(pt.type, ELightType::Point);
	EXPECT_FLOAT_EQ(pt.cosInnerCone, 1.0f);
	EXPECT_FLOAT_EQ(pt.cosOuterCone, 1.0f);
}
