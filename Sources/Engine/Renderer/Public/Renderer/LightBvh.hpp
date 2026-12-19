/*
 *	Better than Nothing
 *	Copyright (C) 2026 kakesinfo
 *
 *	This program is free software: you can redistribute it and/or modify
 *	it under the terms of the GNU General Public License as published by
 *	the Free Software Foundation, either version 3 of the License, or
 *	(at your option) any later version.
 *
 *	This program is distributed in the hope that it will be useful,
 *	but WITHOUT ANY WARRANTY; without even the implied warranty of
 *	MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 *	GNU General Public License for more details.
 *
 *	You should have received a copy of the GNU General Public License
 *	along with this program.  If not, see <https://www.gnu.org/licenses/>.
 */

#pragma once

#include <Data/Graphics/LightData.hpp>
#include <Math/Vector3.hpp>

#include <algorithm>
#include <cstdint>
#include <vector>

namespace BetterThanNothing
{
	// NOTE: this header is currently NOT used by the renderer. The GPU traversal
	// paths built on it (per-pixel, then per-tile in the cull pass) were both
	// measured SLOWER than the tiled stride cull in the BTN_STRESS_LIGHTS
	// benchmark and were removed — see the PR #32 benchmark notes. It is kept as
	// a pure, unit-tested builder for FUTURE per-point light queries (GI bounce
	// points, light shadow rays — issue #33), where screen-space tiling does not
	// apply. Delete it if that use case never materializes.

	// Bound on the traversal stack depth: a median-split BVH over N lights has
	// depth <= ceil(log2(N)) + 1, so 64 is a >2x margin up to 2^32 lights.
	// The GLSL traversals use the same bound.
	inline constexpr uint32_t LIGHT_BVH_STACK_SIZE = 64u;

	// Builds a binary BVH over the given lights (MegaLights-style light hierarchy).
	// Median split along the longest centroid axis, leaves of at most leafSize
	// lights. outNodes[0] is the root; leaves own a contiguous range of
	// outReorderedIndices, which maps buffer position -> original light index
	// (the caller uploads the lights in that reordered order). Out vectors are
	// resized by the call and reused across frames by the caller.
	inline void BuildLightBvh(
		const std::vector<LightData>& lights,
		const uint32_t				 leafSize,
		std::vector<LightBvhNode>&	 outNodes,
		std::vector<uint32_t>&		 outReorderedIndices)
	{
		const uint32_t count = static_cast<uint32_t>(lights.size());
		outNodes.clear();
		outReorderedIndices.resize(count);
		for (uint32_t i = 0; i < count; ++i)
			outReorderedIndices[i] = i;
		if (count == 0u || leafSize == 0u)
			return;
		outNodes.reserve(2u * count);

		// Depth-first pre-order build over outReorderedIndices[begin, end).
		// Returns the node index; the root is built first, so it lands at index 0.
		const auto buildNode = [&](auto&& self, const uint32_t begin, const uint32_t end) -> uint32_t {
			const uint32_t nodeIndex = static_cast<uint32_t>(outNodes.size());
			outNodes.push_back(LightBvhNode{});

			// Subtree bounds: union of the light spheres, largest radius and the
			// centroid bounds used to pick the split axis.
			const LightData&	first = lights[outReorderedIndices[begin]];
			Vector3			bmin(first.position.GetX() - first.radius, first.position.GetY() - first.radius, first.position.GetZ() - first.radius);
			Vector3			bmax(first.position.GetX() + first.radius, first.position.GetY() + first.radius, first.position.GetZ() + first.radius);
			Vector3			centroidMin = first.position;
			Vector3			centroidMax = first.position;
			float			maxRadius = first.radius;
			for (uint32_t i = begin + 1u; i < end; ++i)
			{
				const LightData& light = lights[outReorderedIndices[i]];
				const Vector3	lo(light.position.GetX() - light.radius, light.position.GetY() - light.radius, light.position.GetZ() - light.radius);
				const Vector3	hi(light.position.GetX() + light.radius, light.position.GetY() + light.radius, light.position.GetZ() + light.radius);
				bmin = Vector3::Min(bmin, lo);
				bmax = Vector3::Max(bmax, hi);
				centroidMin = Vector3::Min(centroidMin, light.position);
				centroidMax = Vector3::Max(centroidMax, light.position);
				maxRadius = std::max(maxRadius, light.radius);
			}

			LightBvhNode node{};
			node.bmin = bmin;
			node.bmax = bmax;
			node.maxRadius = maxRadius;

			if (end - begin <= leafSize)
			{
				node.leftOrStart = begin;
				node.rightOrCount = end - begin;
				node.flags = LIGHT_BVH_LEAF_FLAG;
				outNodes[nodeIndex] = node;
				return nodeIndex;
			}

			// Split along the longest centroid axis at the median.
			const Vector3 extent = centroidMax - centroidMin;
			const uint32_t axis = (extent.GetX() >= extent.GetY() && extent.GetX() >= extent.GetZ())
				? 0u
				: (extent.GetY() >= extent.GetZ() ? 1u : 2u);
			const auto centroidOnAxis = [&](const uint32_t originalIndex) {
				const Vector3& p = lights[originalIndex].position;
				return axis == 0u ? p.GetX() : (axis == 1u ? p.GetY() : p.GetZ());
			};
			const uint32_t mid = begin + (end - begin) / 2u;
			std::ranges::nth_element(
				outReorderedIndices.begin() + begin,
				outReorderedIndices.begin() + mid,
				outReorderedIndices.begin() + end,
				[&](const uint32_t a, const uint32_t b) { return centroidOnAxis(a) < centroidOnAxis(b); });

			const uint32_t leftChild = self(self, begin, mid);
			const uint32_t rightChild = self(self, mid, end);
			// Re-fetch by index: the recursion may have reallocated outNodes.
			node.leftOrStart = leftChild;
			node.rightOrCount = rightChild;
			node.flags = 0u;
			outNodes[nodeIndex] = node;
			return nodeIndex;
		};
		buildNode(buildNode, 0u, count);
	}

	// CPU mirror of the GLSL per-pixel BVH traversal: collects the buffer indices
	// of every light whose sphere reaches the query point. The node prune
	// (distance to the node AABB vs the subtree max radius) is conservative and
	// the leaf test is exact, so the result equals a brute-force over all lights
	// — the unit tests assert exactly that.
	inline void CollectLightsReachingPoint(
		const std::vector<LightBvhNode>& nodes,
		const std::vector<LightData>&	 reorderedLights,
		const Vector3&					 point,
		std::vector<uint32_t>&			 outLightIndices)
	{
		outLightIndices.clear();
		if (nodes.empty())
			return;

		uint32_t stack[LIGHT_BVH_STACK_SIZE];
		uint32_t stackSize = 0u;
		stack[stackSize++] = 0u; // root
		while (stackSize > 0u)
		{
			const LightBvhNode& node = nodes[stack[--stackSize]];
			const Vector3		 closest(
				std::clamp(point.GetX(), node.bmin.GetX(), node.bmax.GetX()),
				std::clamp(point.GetY(), node.bmin.GetY(), node.bmax.GetY()),
				std::clamp(point.GetZ(), node.bmin.GetZ(), node.bmax.GetZ()));
			if (Vector3::Distance2(point, closest) > node.maxRadius * node.maxRadius)
				continue;

			if ((node.flags & LIGHT_BVH_LEAF_FLAG) != 0u)
			{
				for (uint32_t k = 0u; k < node.rightOrCount; ++k)
				{
					const uint32_t  lightIndex = node.leftOrStart + k;
					const LightData& light = reorderedLights[lightIndex];
					if (Vector3::Distance2(point, light.position) <= light.radius * light.radius)
						outLightIndices.push_back(lightIndex);
				}
			}
			else
			{
				stack[stackSize++] = node.leftOrStart;
				stack[stackSize++] = node.rightOrCount;
			}
		}
	}
}
