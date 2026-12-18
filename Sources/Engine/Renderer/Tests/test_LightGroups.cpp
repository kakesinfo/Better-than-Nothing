#include <Renderer/LightGroups.hpp>
#include <gtest/gtest.h>

using namespace BetterThanNothing;

namespace
{
	PointLightData MakeLight(const float x, const float y, const float z, const float radius = 1.0f)
	{
		PointLightData data{};
		data.position = Vector3(x, y, z);
		data.radius = radius;
		return data;
	}
}

TEST(LightGroupsTest, EmptyInputYieldsOnlyEmptyGroups)
{
	std::vector<PointLightData> lights;
	std::vector<LightGroupData> groups;
	std::vector<uint32_t>		reordered;

	BuildLightGroups(lights, 4u, groups, reordered);

	EXPECT_EQ(groups.size(), 64u);
	EXPECT_TRUE(reordered.empty());
	for (const auto& group : groups)
	{
		EXPECT_EQ(group.count, 0u);
		// Inverted AABB: never intersects anything.
		EXPECT_GT(group.bmin.GetX(), group.bmax.GetX());
	}
}

TEST(LightGroupsTest, AllLightsAreReorderedIntoContiguousGroupRanges)
{
	std::vector<PointLightData> lights;
	for (int i = 0; i < 8; ++i)
		lights.push_back(MakeLight(static_cast<float>(i) * 10.0f, 0.0f, 0.0f));

	std::vector<LightGroupData> groups;
	std::vector<uint32_t>		reordered;
	BuildLightGroups(lights, 4u, groups, reordered);

	ASSERT_EQ(reordered.size(), lights.size());

	// Every light appears exactly once in the reordered list.
	std::vector<bool> seen(lights.size(), false);
	for (const uint32_t index : reordered)
	{
		ASSERT_LT(index, static_cast<uint32_t>(lights.size()));
		EXPECT_FALSE(seen[index]);
		seen[index] = true;
	}

	// Group ranges are contiguous, non-overlapping, cover all lights, and each
	// group AABB bounds the spheres of its lights.
	uint32_t expectedStart = 0u;
	uint32_t total = 0u;
	for (const auto& group : groups)
	{
		EXPECT_EQ(group.startIndex, expectedStart);
		expectedStart += group.count;
		total += group.count;
		for (uint32_t k = 0; k < group.count; ++k)
		{
			const PointLightData& light = lights[reordered[group.startIndex + k]];
			EXPECT_LE(group.bmin.GetX(), light.position.GetX() - light.radius + 1e-4f);
			EXPECT_GE(group.bmax.GetX(), light.position.GetX() + light.radius - 1e-4f);
			EXPECT_LE(group.bmin.GetY(), light.position.GetY() - light.radius + 1e-4f);
			EXPECT_GE(group.bmax.GetY(), light.position.GetY() + light.radius - 1e-4f);
		}
	}
	EXPECT_EQ(total, static_cast<uint32_t>(lights.size()));
}

TEST(LightGroupsTest, ClusteredLightsOccupyFewGroups)
{
	// Two tight clusters far apart along X: most of the 4x4x4 grid stays empty.
	std::vector<PointLightData> lights;
	for (int i = 0; i < 16; ++i)
	{
		lights.push_back(MakeLight(0.1f * static_cast<float>(i), 0.0f, 0.0f));
		lights.push_back(MakeLight(100.0f + 0.1f * static_cast<float>(i), 0.0f, 0.0f));
	}

	std::vector<LightGroupData> groups;
	std::vector<uint32_t>		reordered;
	BuildLightGroups(lights, 4u, groups, reordered);

	uint32_t nonEmpty = 0u;
	uint32_t total = 0u;
	for (const auto& group : groups)
	{
		if (group.count > 0u)
			++nonEmpty;
		total += group.count;
	}
	EXPECT_LE(nonEmpty, 8u);
	EXPECT_EQ(total, static_cast<uint32_t>(lights.size()));
}
