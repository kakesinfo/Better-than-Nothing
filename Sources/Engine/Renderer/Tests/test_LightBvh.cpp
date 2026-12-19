#include <Renderer/LightBvh.hpp>
#include <gtest/gtest.h>

#include <algorithm>
#include <random>

using namespace BetterThanNothing;

namespace
{
	LightData MakeLight(const Vector3& position, const float radius, const ELightType type = ELightType::Point)
	{
		LightData data{};
		data.position = position;
		data.radius = radius;
		data.type = type;
		return data;
	}

	std::vector<LightData> MakeRandomLights(const uint32_t count, std::mt19937& rng)
	{
		std::uniform_real_distribution<float> pos(-50.0f, 50.0f);
		std::uniform_real_distribution<float> radius(0.5f, 8.0f);
		std::uniform_int_distribution<int>	  type(0, 1);
		std::vector<LightData>			  lights;
		lights.reserve(count);
		for (uint32_t i = 0; i < count; ++i)
			lights.push_back(MakeLight(
				Vector3(pos(rng), pos(rng), pos(rng)),
				radius(rng),
				type(rng) == 0 ? ELightType::Point : ELightType::Spot));
		return lights;
	}

	// Reorders the lights the same way the renderer uploads them for the BVH path.
	std::vector<LightData> ReorderLights(const std::vector<LightData>& lights, const std::vector<uint32_t>& reorderedIndices)
	{
		std::vector<LightData> reordered;
		reordered.reserve(lights.size());
		for (const uint32_t index : reorderedIndices)
			reordered.push_back(lights[index]);
		return reordered;
	}
}

TEST(LightBvhTest, EmptyInputProducesNoNodes)
{
	std::vector<LightData>	  lights;
	std::vector<LightBvhNode> nodes;
	std::vector<uint32_t>	  reordered;

	BuildLightBvh(lights, 8u, nodes, reordered);

	EXPECT_TRUE(nodes.empty());
	EXPECT_TRUE(reordered.empty());
}

TEST(LightBvhTest, SingleLightProducesOneLeafRoot)
{
	std::vector<LightData>	  lights = {MakeLight(Vector3(1.0f, 2.0f, 3.0f), 4.0f)};
	std::vector<LightBvhNode> nodes;
	std::vector<uint32_t>	  reordered;

	BuildLightBvh(lights, 8u, nodes, reordered);

	ASSERT_EQ(nodes.size(), 1u);
	EXPECT_EQ(nodes[0].flags, LIGHT_BVH_LEAF_FLAG);
	EXPECT_EQ(nodes[0].leftOrStart, 0u);
	EXPECT_EQ(nodes[0].rightOrCount, 1u);
	EXPECT_FLOAT_EQ(nodes[0].maxRadius, 4.0f);
	EXPECT_FLOAT_EQ(nodes[0].bmin.GetX(), -3.0f);
	EXPECT_FLOAT_EQ(nodes[0].bmax.GetX(), 5.0f);
	EXPECT_FLOAT_EQ(nodes[0].bmin.GetY(), -2.0f);
	EXPECT_FLOAT_EQ(nodes[0].bmax.GetZ(), 7.0f);
}

TEST(LightBvhTest, StructureIsValidAndLeavesCoverAllLights)
{
	std::mt19937				  rng(42u);
	const std::vector<LightData> lights = MakeRandomLights(1000u, rng);
	std::vector<LightBvhNode>	  nodes;
	std::vector<uint32_t>		  reordered;

	BuildLightBvh(lights, 8u, nodes, reordered);

	ASSERT_FALSE(nodes.empty());
	EXPECT_LE(nodes.size(), 2u * lights.size());
	ASSERT_EQ(reordered.size(), lights.size());

	// The reordered indices are a permutation of [0, N).
	std::vector<bool> seen(lights.size(), false);
	for (const uint32_t index : reordered)
	{
		ASSERT_LT(index, static_cast<uint32_t>(lights.size()));
		EXPECT_FALSE(seen[index]);
		seen[index] = true;
	}

	// Walk the tree: internal children are valid, leaf ranges are in bounds and
	// each leaf AABB contains its lights' spheres with a sufficient maxRadius.
	std::vector<std::pair<uint32_t, uint32_t>> leafRanges;
	std::vector<uint32_t>					  stack = {0u};
	while (!stack.empty())
	{
		const uint32_t		  nodeIndex = stack.back();
		stack.pop_back();
		const LightBvhNode& node = nodes[nodeIndex];
		ASSERT_LT(nodeIndex, static_cast<uint32_t>(nodes.size()));

		if ((node.flags & LIGHT_BVH_LEAF_FLAG) != 0u)
		{
			EXPECT_LE(node.leftOrStart + node.rightOrCount, static_cast<uint32_t>(lights.size()));
			leafRanges.emplace_back(node.leftOrStart, node.rightOrCount);
			for (uint32_t k = 0; k < node.rightOrCount; ++k)
			{
				const LightData& light = lights[reordered[node.leftOrStart + k]];
				EXPECT_LE(node.bmin.GetX(), light.position.GetX() - light.radius + 1e-4f);
				EXPECT_GE(node.bmax.GetX(), light.position.GetX() + light.radius - 1e-4f);
				EXPECT_LE(node.bmin.GetY(), light.position.GetY() - light.radius + 1e-4f);
				EXPECT_GE(node.bmax.GetY(), light.position.GetY() + light.radius - 1e-4f);
				EXPECT_LE(node.bmin.GetZ(), light.position.GetZ() - light.radius + 1e-4f);
				EXPECT_GE(node.bmax.GetZ(), light.position.GetZ() + light.radius - 1e-4f);
				EXPECT_GE(node.maxRadius, light.radius);
			}
		}
		else
		{
			EXPECT_LT(node.leftOrStart, static_cast<uint32_t>(nodes.size()));
			EXPECT_LT(node.rightOrCount, static_cast<uint32_t>(nodes.size()));
			stack.push_back(node.leftOrStart);
			stack.push_back(node.rightOrCount);
		}
	}

	// Leaf ranges are contiguous, non-overlapping and cover [0, N).
	std::ranges::sort(leafRanges);
	uint32_t expectedStart = 0u;
	for (const auto& [start, count] : leafRanges)
	{
		EXPECT_EQ(start, expectedStart);
		expectedStart += count;
	}
	EXPECT_EQ(expectedStart, static_cast<uint32_t>(lights.size()));
}

TEST(LightBvhTest, TraversalMatchesBruteForce)
{
	std::mt19937				  rng(1234u);
	const std::vector<LightData> lights = MakeRandomLights(500u, rng);
	std::vector<LightBvhNode>	  nodes;
	std::vector<uint32_t>		  reordered;
	BuildLightBvh(lights, 8u, nodes, reordered);
	const std::vector<LightData> reorderedLights = ReorderLights(lights, reordered);

	std::uniform_real_distribution<float> pos(-60.0f, 60.0f);
	std::vector<uint32_t>				  traversed;
	std::vector<uint32_t>				  bruteForce;
	for (uint32_t query = 0; query < 200u; ++query)
	{
		const Vector3 point(pos(rng), pos(rng), pos(rng));

		CollectLightsReachingPoint(nodes, reorderedLights, point, traversed);

		bruteForce.clear();
		for (uint32_t i = 0; i < static_cast<uint32_t>(reorderedLights.size()); ++i)
		{
			const LightData& light = reorderedLights[i];
			if (Vector3::Distance2(point, light.position) <= light.radius * light.radius)
				bruteForce.push_back(i);
		}

		std::ranges::sort(traversed);
		std::ranges::sort(bruteForce);
		EXPECT_EQ(traversed, bruteForce) << "query point " << query;
	}
}
