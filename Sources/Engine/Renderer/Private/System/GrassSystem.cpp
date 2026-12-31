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

#include "Renderer/System/GrassSystem.hpp"

#include <Data/Graphics/GlobalUniformData.hpp>
#include <Renderer/RenderFrameSnapshot.hpp>
#include <algorithm>
#include <cmath>

namespace BetterThanNothing
{
	namespace
	{
		uint32_t Part1By1(uint32_t n) noexcept
		{
			n &= 0x0000FFFFu;
			n = (n ^ (n << 8u)) & 0x00FF00FFu;
			n = (n ^ (n << 4u)) & 0x0F0F0F0Fu;
			n = (n ^ (n << 2u)) & 0x33333333u;
			n = (n ^ (n << 1u)) & 0x55555555u;
			return n;
		}

		// Simple deterministic PCG-style hash RNG (no external header dependency).
		struct LocalRng
		{
			uint32_t state = 1337u;

			uint32_t NextU32() noexcept
			{
				state = state * 747796405u + 2891336453u;
				const uint32_t word = ((state >> ((state >> 28u) + 4u)) ^ state) * 277803737u;
				return (word >> 22u) ^ word;
			}

			float NextFloat() noexcept
			{
				return static_cast<float>(NextU32() & 0x00FFFFFFu) / static_cast<float>(0x01000000u);
			}

			float NextRange(const float minV, const float maxV) noexcept
			{
				return minV + (maxV - minV) * NextFloat();
			}
		};
	}

	uint32_t GrassSystem::EncodeMorton2D(const uint16_t x, const uint16_t y) noexcept
	{
		return Part1By1(x) | (Part1By1(y) << 1u);
	}

	std::vector<GrassPatchBlade> GrassSystem::GeneratePregeneratedPatch(const uint32_t bladeCount, const uint32_t seed)
	{
		std::vector<GrassPatchBlade> blades;
		if (bladeCount == 0u)
			return blades;

		struct IndexedBlade
		{
			uint32_t		morton = 0u;
			GrassPatchBlade blade{};
		};

		std::vector<IndexedBlade> temp;
		temp.reserve(bladeCount);
		LocalRng rng{seed};

		constexpr float kTwoPi = 6.28318530718f;
		// Seed a mix of tufts (natural clumping) and single blades (uniform fill)
		// following Jahrmann & Wimmer §4.
		constexpr uint32_t kBladesPerTuft = 4u;
		uint32_t		   generated = 0u;
		while (generated < bladeCount)
		{
			const float tuftX = rng.NextFloat();
			const float tuftZ = rng.NextFloat();
			const uint32_t countInTuft = std::min(kBladesPerTuft, bladeCount - generated);
			for (uint32_t b = 0u; b < countInTuft; ++b)
			{
				float lx = tuftX + rng.NextRange(-0.025f, 0.025f);
				float lz = tuftZ + rng.NextRange(-0.025f, 0.025f);
				lx = lx - std::floor(lx);
				lz = lz - std::floor(lz);

				const float angle = rng.NextRange(0.0f, kTwoPi);
				const float densityThreshold = rng.NextFloat();
				const float height = rng.NextRange(0.38f, 0.82f);
				const float width = rng.NextRange(0.042f, 0.072f);
				const float stiffness = rng.NextRange(0.25f, 0.95f);
				const float hueVar = rng.NextFloat();

				const uint16_t mx = static_cast<uint16_t>(std::clamp(lx * 65535.0f, 0.0f, 65535.0f));
				const uint16_t mz = static_cast<uint16_t>(std::clamp(lz * 65535.0f, 0.0f, 65535.0f));

				IndexedBlade entry{};
				entry.morton = EncodeMorton2D(mx, mz);
				entry.blade.posAngleThreshold = Vector4(lx, lz, angle, densityThreshold);
				entry.blade.shapeColor = Vector4(height, width, stiffness, hueVar);
				temp.push_back(entry);
				++generated;
			}
		}

		std::sort(temp.begin(), temp.end(), [](const IndexedBlade& a, const IndexedBlade& b) {
			return a.morton < b.morton;
		});

		blades.reserve(bladeCount);
		for (const IndexedBlade& entry : temp)
			blades.push_back(entry.blade);

		return blades;
	}

	MeshData GrassSystem::GenerateBladeTemplateMesh()
	{
		// 7 vertices, 5 triangles:
		//   row 0 (v = 0.00): 0 (u=0), 1 (u=0.5), 2 (u=1)
		//   row 1 (v = 0.50): 3 (u=0), 4 (u=0.5), 5 (u=1)
		//   row 2 (v = 1.00): 6 (u=0.5, tip)
		// Central spine u=0.5 enables the 3D V-fold cross-section displacement (eq. 23).
		MeshData mesh{};
		mesh.vertices.resize(7u);

		auto setVert = [&](const size_t idx, const float u, const float v) {
			VertexData vd{};
			vd.position = Vector3(u - 0.5f, v, 0.0f);
			vd.normal = Vector3(0.0f, 0.0f, 1.0f);
			vd.uv = Vector2(u, v);
			vd.color = Vector3(0.5f, 0.5f, 0.5f);
			mesh.vertices[idx] = vd;
		};

		setVert(0u, 0.0f, 0.0f);
		setVert(1u, 0.5f, 0.0f);
		setVert(2u, 1.0f, 0.0f);
		setVert(3u, 0.0f, 0.5f);
		setVert(4u, 0.5f, 0.5f);
		setVert(5u, 1.0f, 0.5f);
		setVert(6u, 0.5f, 1.0f);

		mesh.indices = {
			0u, 3u, 1u,
			1u, 3u, 4u,
			1u, 4u, 2u,
			2u, 4u, 5u,
			3u, 6u, 5u
		};
		return mesh;
	}

	uint32_t GrassSystem::ComputeTileBladeCountLOD(const float distance, const float nearDist, const float farDist, const uint32_t maxBlades) noexcept
	{
		if (maxBlades == 0u || farDist <= 1e-4f)
			return 0u;
		const float z = std::max(distance, nearDist);
		const float ratio = 1.0f - (7.0f * (z - nearDist)) / (8.0f * farDist);
		const float clamped = std::clamp(ratio, 0.0f, 1.0f);
		return static_cast<uint32_t>(std::round(clamped * static_cast<float>(maxBlades)));
	}

	float GrassSystem::ComputeCylindricalShadowMask(const float normalizedHeight, const float lightElevation, const float strength) noexcept
	{
		const float h = std::clamp(normalizedHeight, 0.0f, 1.0f);
		const float t = std::clamp(h * 0.85f + std::max(lightElevation, 0.0f) * 0.65f, 0.0f, 1.0f);
		const float smooth = t * t * (3.0f - 2.0f * t);
		const float mask = std::clamp(smooth, 0.18f, 1.0f);
		const float s = std::clamp(strength, 0.0f, 1.0f);
		return 1.0f + (mask - 1.0f) * s;
	}

	const GrassFrameData& GrassSystem::Update(const RenderFrameSnapshot& snapshot)
	{
		const auto& s = snapshot.settings;

		GrassFrameData out{};
		out.enabled = s.enableProceduralGrass;
		out.enableGpuGrass = s.enableGpuGrass;
		if (snapshot.wind.valid)
		{
			const float windAlpha = s.enableRenderInterpolation ? snapshot.interpolationAlpha : 1.0f;
			out.windStrength = snapshot.wind.grassMultiplier;
			out.windSpeed = snapshot.wind.GetInterpolatedSpeed(windAlpha);
		}
		else
		{
			out.windStrength = s.grassWindStrength;
			out.windSpeed = s.grassWindSpeed;
		}
		out.fadeDistance = s.grassFadeDistance;
		out.translucency = s.grassTranslucency;
		out.shadowMaskStrength = s.grassShadowMaskStrength;
		out.farParallaxStrength = s.grassFarParallaxStrength;
		out.densityScale = s.grassDensityScale;
		out.enableOrientationCull = s.enableGrassOrientationCull;
		out.orientationCullThreshold = s.grassOrientationCullThreshold;
		out.enableDistanceCull = s.enableGrassDistanceCull;
		out.enableOcclusionCull = s.enableGrassOcclusionCull;
		out.enableSimulation = s.enableGrassSimulation;
		out.enableCollisions = s.enableGrassCollisions;
		out.collisionDecayRate = s.grassCollisionDecayRate;

		// Camera-centered toroidal tile origin.
		const Vector3 camPos = snapshot.camera.worldPosition;
		const int32_t halfGrid = static_cast<int32_t>(GRASS_TILE_GRID_DIM / 2u);
		out.tileOriginX = static_cast<int32_t>(std::floor(camPos.GetX() / GRASS_TILE_SIZE_M)) - halfGrid;
		out.tileOriginZ = static_cast<int32_t>(std::floor(camPos.GetZ() / GRASS_TILE_SIZE_M)) - halfGrid;

		// Collect collision spheres (D2): optional camera/player collider + scene GrassColliderComponents.
		out.colliders.reserve(std::min<size_t>(snapshot.grassColliders.size() + 1u, MAX_GRASS_COLLIDERS));
		if (s.enableGrassCollisions)
		{
			if (s.enableGrassCameraCollider && s.grassCameraColliderRadius > 0.0f)
			{
				out.colliders.emplace_back(camPos.GetX(), camPos.GetY() - 0.85f, camPos.GetZ(), s.grassCameraColliderRadius);
			}

			// If we have more scene colliders than slots, keep the nearest ones to the camera.
			if (snapshot.grassColliders.size() + out.colliders.size() > MAX_GRASS_COLLIDERS)
			{
				std::vector<Vector4> sorted = snapshot.grassColliders;
				std::sort(sorted.begin(), sorted.end(), [&camPos](const Vector4& a, const Vector4& b) {
					const float da = Vector3::Distance2(camPos, Vector3(a.GetX(), a.GetY(), a.GetZ()));
					const float db = Vector3::Distance2(camPos, Vector3(b.GetX(), b.GetY(), b.GetZ()));
					return da < db;
				});
				for (const Vector4& c : sorted)
				{
					if (out.colliders.size() >= MAX_GRASS_COLLIDERS)
						break;
					out.colliders.push_back(c);
				}
			}
			else
			{
				for (const Vector4& c : snapshot.grassColliders)
					out.colliders.push_back(c);
			}
		}
		out.activeColliderCount = static_cast<uint32_t>(out.colliders.size());

		m_frameData = std::move(out);
		return m_frameData;
	}

	void GrassSystem::ApplyToGlobalUniforms(GlobalUniformData& uniforms) const noexcept
	{
		uniforms.grassWindStrength = m_frameData.windStrength;
		uniforms.grassWindSpeed = m_frameData.windSpeed;
		uniforms.grassFadeDistance = m_frameData.fadeDistance;
		uniforms.grassTranslucency = m_frameData.translucency;
		uniforms.grassShadowMaskStrength = m_frameData.shadowMaskStrength;
		uniforms.grassFarParallaxStrength = m_frameData.farParallaxStrength;
	}
}
