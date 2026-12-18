#include <Renderer/LightSelection.hpp>
#include <gtest/gtest.h>

#include <algorithm>

using namespace BetterThanNothing;

namespace
{
	PointLightData MakeLight(const float x, const float y, const float z)
	{
		PointLightData data{};
		data.position = Vector3(x, y, z);
		data.radius = 1.0f;
		return data;
	}

	bool Contains(const std::vector<uint32_t>& indices, const uint32_t value)
	{
		return std::ranges::find(indices, value) != indices.end();
	}
}

TEST(LightSelectionTest, KeepsNearestLightsWithoutHysteresis)
{
	std::vector<PointLightData>	  lights = {MakeLight(10.0f, 0.0f, 0.0f), MakeLight(1.0f, 0.0f, 0.0f), MakeLight(5.0f, 0.0f, 0.0f)};
	std::vector<uint32_t>		  ids = {0u, 1u, 2u};
	std::unordered_set<uint32_t> prev;

	const auto selected = SelectNearestLightIndices(lights, ids, Vector3::Zero, 2u, 1.0f, prev);

	ASSERT_EQ(selected.size(), 2u);
	EXPECT_TRUE(Contains(selected, 1u)); // distance 1
	EXPECT_TRUE(Contains(selected, 2u)); // distance 5
	EXPECT_FALSE(Contains(selected, 0u)); // distance 10
	EXPECT_EQ(prev.size(), 2u);
	EXPECT_TRUE(prev.contains(1u));
	EXPECT_TRUE(prev.contains(2u));
}

TEST(LightSelectionTest, HysteresisKeepsPreviouslySelectedBoundaryLight)
{
	// Light 0 (distance 10) was selected last frame; light 2 (distance 9) is new.
	// Without hysteresis light 2 would displace light 0; with keep = 0.5 light 0's
	// sort key is 100 * 0.5 = 50 < 81, so it stays selected.
	std::vector<PointLightData>	  lights = {MakeLight(10.0f, 0.0f, 0.0f), MakeLight(1.0f, 0.0f, 0.0f), MakeLight(9.0f, 0.0f, 0.0f)};
	std::vector<uint32_t>		  ids = {0u, 1u, 2u};
	std::unordered_set<uint32_t> prev = {0u, 1u};

	const auto selected = SelectNearestLightIndices(lights, ids, Vector3::Zero, 2u, 0.5f, prev);

	ASSERT_EQ(selected.size(), 2u);
	EXPECT_TRUE(Contains(selected, 0u));
	EXPECT_TRUE(Contains(selected, 1u));
	EXPECT_FALSE(Contains(selected, 2u));
}

TEST(LightSelectionTest, HysteresisDoesNotKeepFarLightsIndefinitely)
{
	// Previously selected light 0 is now at distance 100; the new lights at
	// distances 1 and 2 win even with the bonus (key 10000 * 0.5 = 5000).
	std::vector<PointLightData>	  lights = {MakeLight(100.0f, 0.0f, 0.0f), MakeLight(1.0f, 0.0f, 0.0f), MakeLight(2.0f, 0.0f, 0.0f)};
	std::vector<uint32_t>		  ids = {0u, 1u, 2u};
	std::unordered_set<uint32_t> prev = {0u};

	const auto selected = SelectNearestLightIndices(lights, ids, Vector3::Zero, 2u, 0.5f, prev);

	ASSERT_EQ(selected.size(), 2u);
	EXPECT_TRUE(Contains(selected, 1u));
	EXPECT_TRUE(Contains(selected, 2u));
	EXPECT_FALSE(Contains(selected, 0u));
	EXPECT_FALSE(prev.contains(0u));
}
