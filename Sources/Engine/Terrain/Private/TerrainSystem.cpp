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

#include <Common/AssetPath.hpp>
#include <Common/Logger.hpp>
#include <Common/RenderSettings.hpp>
#include <Data/Graphics/WaterViewData.hpp>
#include <ResourceManager/ResourceManager.hpp>
#include <Scene/Scene.hpp>
#include <Scene/SceneObject.hpp>
#include <Scene/SceneObject_Components.hpp>
#include <Terrain/Noise.hpp>
#include <Terrain/TerrainSystem.hpp>
#include <algorithm>
#include <filesystem>

namespace BetterThanNothing
{
	std::array<std::string, 8> TerrainSystem::s_textureOverrides{};

	TerrainSystem::TerrainSystem(const TerrainConfig& config) : m_config(config), m_generator(config) {}

	void TerrainSystem::mapTexture(const TerrainTextureType type, const std::string& texturePath)
	{
		const auto idx = static_cast<size_t>(type);
		if (idx < s_textureOverrides.size())
			s_textureOverrides[idx] = texturePath;
	}

	const std::array<std::string, 8>& TerrainSystem::GetTextureOverrides()
	{
		return s_textureOverrides;
	}

	std::vector<Vector3> TerrainSystem::ComputeTreePositions(const TreeScatterConfig& config) const
	{
		std::vector<Vector3> positions;
		positions.reserve(config.targetCount);

		const float minWorldX = static_cast<float>(m_config.chunkMinX) * m_config.chunkSize + 4.0f;
		const float maxWorldX = static_cast<float>(m_config.chunkMaxX + 1) * m_config.chunkSize - 4.0f;
		const float minWorldZ = static_cast<float>(m_config.chunkMinZ) * m_config.chunkSize + 4.0f;
		const float maxWorldZ = static_cast<float>(m_config.chunkMaxZ + 1) * m_config.chunkSize - 4.0f;
		const float minSpacingSq = config.minSpacing * config.minSpacing;

		SeededRng		   rng(config.seed);
		constexpr uint32_t MAX_ATTEMPTS = 4096u;

		for (uint32_t attempt = 0; attempt < MAX_ATTEMPTS && positions.size() < config.targetCount; ++attempt)
		{
			const float wx = rng.NextRange(minWorldX, maxWorldX);
			const float wz = rng.NextRange(minWorldZ, maxWorldZ);

			if (wx >= config.exclusionMinX && wx <= config.exclusionMaxX && wz >= config.exclusionMinZ && wz <= config.exclusionMaxZ)
				continue;

			const float wy = m_generator.SampleHeight(wx, wz);
			if (wy < m_config.waterLevel + 0.35f)
				continue;

			const float slope = m_generator.SampleSlope(wx, wz);
			if (slope > config.maxSlope)
				continue;

			bool tooClose = false;
			for (const Vector3& existing : positions)
			{
				const float dx = wx - existing.GetX();
				const float dz = wz - existing.GetZ();
				if (dx * dx + dz * dz < minSpacingSq)
				{
					tooClose = true;
					break;
				}
			}
			if (tooClose)
				continue;

			positions.emplace_back(wx, wy, wz);
		}

		return positions;
	}

	void TerrainSystem::BuildTerrainAndWater(Scene* scene)
	{
		if (!scene || !scene->GetResourceManager())
			return;

		ResourceManager* rm = scene->GetResourceManager();

		// The baked terrain, water bodies and render uniforms must start from the
		// same level. Runtime edits/multiple water systems still need a single-owner
		// rebuild policy rather than independently mutating these values.
		RenderSettings::Get().waterLevel = m_config.waterLevel;

		SceneObject			  waterSystemObject = scene->CreateObject("WaterSystem");
		WaterSystemComponent& waterSystem = waterSystemObject.AddComponent<WaterSystemComponent>();
		constexpr std::size_t maxWaterBodies = MAX_WATER_BODIES;
		if (m_config.waterBasins.size() > maxWaterBodies)
			Logger::Log<WARNING>("TerrainSystem: {} water basins supplied; only the first {} are uploaded", m_config.waterBasins.size(), maxWaterBodies);
		waterSystem.bodies.reserve(std::min(m_config.waterBasins.size(), maxWaterBodies));
		for (const TerrainWaterBasin& basin : m_config.waterBasins)
		{
			if (waterSystem.bodies.size() >= maxWaterBodies)
				break;
			const float minRadius = std::max(std::min(basin.radiusX, basin.radiusZ), 1.0f);
			waterSystem.bodies.push_back(
				WaterBodyDescriptor{
					.centerX = basin.centerX,
					.centerZ = basin.centerZ,
					.radiusX = std::max(basin.radiusX, 1e-3f),
					.radiusZ = std::max(basin.radiusZ, 1e-3f),
					.waterLevel = m_config.waterLevel,
					.depth = basin.depth,
					.blendMargin = basin.blendMargin,
					.outerRadius = 1.0f + basin.blendMargin / minRadius,
				}
			);
		}
		waterSystem.sampleHeight = [generator = m_generator](const float x, const float z) { return generator.SampleHeight(x, z); };
		waterSystem.sampleWaterDepth = [generator = m_generator](const float x, const float z) { return generator.SampleWaterDepth(x, z); };

		std::vector<std::string> pathsToPreloadSRGB;
		std::vector<std::string> pathsToPreloadLinear;
		pathsToPreloadSRGB.reserve(m_config.layers.size());
		pathsToPreloadLinear.reserve(m_config.layers.size() * 2u);
		for (size_t i = 0; i < m_config.layers.size(); ++i)
		{
			const std::string& albedoPath = !s_textureOverrides[i].empty() ? s_textureOverrides[i] : m_config.layers[i].albedoPath;
			if (!albedoPath.empty() && std::filesystem::exists(AssetPath::Resolve(albedoPath)))
				pathsToPreloadSRGB.push_back(albedoPath);
			for (const std::string& p : {m_config.layers[i].normalPath, m_config.layers[i].roughnessPath})
			{
				if (!p.empty() && std::filesystem::exists(AssetPath::Resolve(p)))
					pathsToPreloadLinear.push_back(p);
			}
		}
		if (!pathsToPreloadSRGB.empty())
			rm->PreloadTexturesParallel(pathsToPreloadSRGB, 1024, true); // sRGB color
		if (!pathsToPreloadLinear.empty())
			rm->PreloadTexturesParallel(pathsToPreloadLinear, 1024, false); // Linear data

		auto loadOrDefault = [&](const std::string& path, const ResourceId fallback, const bool isSRGB = true) -> ResourceId {
			if (!path.empty() && std::filesystem::exists(AssetPath::Resolve(path)))
				return rm->LoadTexture(path, 1024, isSRGB);
			return fallback;
		};

		const TerrainHeightfieldData heightfield = m_generator.BakeHeightfield();
		RenderSettings::Get().terrainHeightfieldOriginX = heightfield.originX;
		RenderSettings::Get().terrainHeightfieldOriginZ = heightfield.originZ;
		RenderSettings::Get().terrainHeightfieldExtentX = heightfield.extentX;
		RenderSettings::Get().terrainHeightfieldExtentZ = heightfield.extentZ;
		const ResourceId heightfieldTexId = rm->CreateFloatTexture("TerrainHeightfield", heightfield.heights.data(), heightfield.width, heightfield.height);
		RenderSettings::Get().terrainHeightfieldTextureId = heightfieldTexId;

		TerrainMaterialCreateInfo matInfo{};
		matInfo.name = "SponzaTerrainMaterial";
		matInfo.heightfieldTexture = heightfieldTexId;
		for (size_t i = 0; i < m_config.layers.size(); ++i)
		{
			const std::string& albedoPath = !s_textureOverrides[i].empty() ? s_textureOverrides[i] : m_config.layers[i].albedoPath;
			matInfo.albedoTextures[i] = loadOrDefault(albedoPath, rm->GetDefaultTexture(), true);							// sRGB
			matInfo.normalTextures[i] = loadOrDefault(m_config.layers[i].normalPath, rm->GetDefaultNormalTexture(), false); // Linear
			matInfo.roughnessTextures[i] = loadOrDefault(m_config.layers[i].roughnessPath, rm->GetDefaultMetallicRoughnessTexture(), false); // Linear
		}

		const ResourceId terrainMatId = rm->CreateTerrainMaterial(matInfo);

		// Group chunks under parent folders to keep the scene hierarchy clean
		SceneObject terrainGroup = scene->CreateObject("Terrain");
		SceneObject grassGroup = scene->CreateObject("Grass");
		SceneObject waterGroup = scene->CreateObject("Water");

		for (int32_t cz = m_config.chunkMinZ; cz <= m_config.chunkMaxZ; ++cz)
		{
			for (int32_t cx = m_config.chunkMinX; cx <= m_config.chunkMaxX; ++cx)
			{
				const MeshData terrainMesh = m_generator.GenerateChunkMesh(cx, cz);
				if (!terrainMesh.vertices.empty() && !terrainMesh.indices.empty())
				{
					SceneObject obj = scene->CreateObject("TerrainChunk_" + std::to_string(cx) + "_" + std::to_string(cz));
					scene->SetParent(obj.GetEntity(), terrainGroup.GetEntity());
					MeshComponent& mc = obj.AddComponent<MeshComponent>();
					mc.meshId = rm->CreateMesh(terrainMesh);
					mc.materialId = terrainMatId;
					obj.AddComponent<TerrainChunkComponent>(TerrainChunkComponent{.chunkX = cx, .chunkZ = cz});
				}

				const MeshData grassMesh = m_generator.GenerateGrassChunkMesh(cx, cz);
				if (!grassMesh.vertices.empty() && !grassMesh.indices.empty())
				{
					SceneObject grassObj = scene->CreateObject("GrassChunk_" + std::to_string(cx) + "_" + std::to_string(cz));
					scene->SetParent(grassObj.GetEntity(), grassGroup.GetEntity());
					MeshComponent& mc = grassObj.AddComponent<MeshComponent>();
					mc.meshId = rm->CreateMesh(grassMesh);
					grassObj.AddComponent<GrassChunkComponent>();
				}

				const MeshData waterMesh = m_generator.GenerateWaterChunkMesh(cx, cz);
				if (!waterMesh.vertices.empty() && !waterMesh.indices.empty())
				{
					SceneObject waterObj = scene->CreateObject("WaterChunk_" + std::to_string(cx) + "_" + std::to_string(cz));
					scene->SetParent(waterObj.GetEntity(), waterGroup.GetEntity());
					MeshComponent& mc = waterObj.AddComponent<MeshComponent>();
					mc.meshId = rm->CreateMesh(waterMesh);
					waterObj.AddComponent<WaterChunkComponent>();
				}
			}
		}

		Logger::Log<INFO>("TerrainSystem: built terrain, grass, and water chunks");
	}

	void TerrainSystem::ScatterTrees(Scene* scene, const TreeScatterConfig& config)
	{
		if (!scene || config.modelPath.empty())
			return;

		if (!std::filesystem::exists(AssetPath::Resolve(config.modelPath)))
		{
			Logger::Log<WARNING>("TerrainSystem: tree model '{}' not found; skipping tree scatter", config.modelPath);
			return;
		}

		const std::vector<Vector3> positions = ComputeTreePositions(config);
		SeededRng				   rng(config.seed + 555u);

		// Group all tree instances under a single parent folder in the
		// hierarchy instead of polluting the scene root with one entry per tree.
		const std::string folderName = std::filesystem::path(config.modelPath).parent_path().filename().string();
		const std::string groupName =
			folderName.empty() ? "Trees (" + std::to_string(positions.size()) + ")" : folderName + " (" + std::to_string(positions.size()) + ")";
		SceneObject group = scene->CreateObject(groupName);

		for (const Vector3& pos : positions)
		{
			SceneObject tree = scene->LoadModel(config.modelPath, true);
			scene->SetParent(tree.GetEntity(), group.GetEntity());
			const float yaw = rng.NextRange(0.0f, 360.0f);
			const float scale = rng.NextRange(config.minScale, config.maxScale);
			tree.GetTransform().SetPosition(pos);
			tree.GetTransform().SetEulerDegrees(Vector3(0.0f, yaw, 0.0f));
			tree.GetTransform().SetScale(Vector3(scale, scale, scale));
		}

		Logger::Log<INFO>("TerrainSystem: scattered {} trees under '{}'", positions.size(), groupName);
	}
}
