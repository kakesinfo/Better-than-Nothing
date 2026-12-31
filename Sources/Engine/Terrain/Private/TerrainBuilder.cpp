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
#include <Common/JobSystem.hpp>
#include <Common/Logger.hpp>
#include <Common/RenderSettings.hpp>
#include <Data/Graphics/WaterViewData.hpp>
#include <ResourceManager/ResourceManager.hpp>
#include <Scene/Scene.hpp>
#include <Scene/SceneObject.hpp>
#include <Scene/SceneObject_Components.hpp>
#include <Terrain/Noise.hpp>
#include <Terrain/TerrainBuilder.hpp>
#include <algorithm>
#include <filesystem>

namespace BetterThanNothing
{
	std::array<std::string, 8> TerrainBuilder::s_textureOverrides{};

	TerrainBuilder::TerrainBuilder(const TerrainConfig& config) : m_config(config), m_generator(config) {}

	void TerrainBuilder::mapTexture(const TerrainTextureType type, const std::string& texturePath)
	{
		const auto idx = static_cast<size_t>(type);
		if (idx < s_textureOverrides.size())
			s_textureOverrides[idx] = texturePath;
	}

	const std::array<std::string, 8>& TerrainBuilder::GetTextureOverrides()
	{
		return s_textureOverrides;
	}

	std::vector<Vector3> TerrainBuilder::ComputeTreePositions(const TreeScatterConfig& config) const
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

	void TerrainBuilder::BuildTerrainAndWater(Scene* scene)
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
			Logger::Log<WARNING>("TerrainBuilder: {} water basins supplied; only the first {} are uploaded", m_config.waterBasins.size(), maxWaterBodies);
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

		// Prepare chunk coordinates and kick off CPU heightfield + chunk mesh
		// generation BEFORE loading/uploading terrain textures so CPU terrain
		// synthesis overlaps with disk decode and GPU texture uploads.
		struct ChunkCoords
		{
			int32_t cx = 0;
			int32_t cz = 0;
		};
		struct ChunkMeshes
		{
			MeshData terrain;
			MeshData grass;
			MeshData water;
		};

		std::vector<ChunkCoords> chunkCoords;
		const int32_t			 countX = std::max(0, m_config.chunkMaxX - m_config.chunkMinX + 1);
		const int32_t			 countZ = std::max(0, m_config.chunkMaxZ - m_config.chunkMinZ + 1);
		chunkCoords.reserve(static_cast<size_t>(countX) * static_cast<size_t>(countZ));
		for (int32_t cz = m_config.chunkMinZ; cz <= m_config.chunkMaxZ; ++cz)
		{
			for (int32_t cx = m_config.chunkMinX; cx <= m_config.chunkMaxX; ++cx)
				chunkCoords.push_back({cx, cz});
		}

		TerrainHeightfieldData	 heightfield{};
		GrassDensityMapData		 grassDensityMap{};
		std::vector<ChunkMeshes> generatedChunks(chunkCoords.size());
		JobSystem*				 jobSystem = rm->GetJobSystem();
		JobCounter				 terrainGenCounter;
		bool					 asyncTerrainGenStarted = false;

		auto generateChunkAt = [&](const size_t i) {
			const auto [cx, cz] = chunkCoords[i];
			generatedChunks[i].terrain = m_generator.GenerateChunkMesh(cx, cz);
			generatedChunks[i].grass = m_generator.GenerateGrassChunkMesh(cx, cz);
			generatedChunks[i].water = m_generator.GenerateWaterChunkMesh(cx, cz);
		};

		struct TerrainGenGuard
		{
			JobSystem*	jobSystem = nullptr;
			JobCounter* counter = nullptr;
			bool		active = false;

			void Wait() noexcept
			{
				if (active && jobSystem && counter)
				{
					jobSystem->Wait(*counter);
					active = false;
				}
			}

			~TerrainGenGuard() { Wait(); }
		};
		TerrainGenGuard terrainGenGuard{jobSystem, &terrainGenCounter, false};

		if (jobSystem && !chunkCoords.empty())
		{
			asyncTerrainGenStarted = true;
			terrainGenGuard.active = true;
			jobSystem->Submit([&]() { heightfield = m_generator.BakeHeightfield(jobSystem); }, &terrainGenCounter);
			jobSystem->Submit([&]() { grassDensityMap = m_generator.BakeGrassDensityMap(512u, jobSystem); }, &terrainGenCounter);
			jobSystem->Dispatch(static_cast<uint32_t>(chunkCoords.size()), [&](const uint32_t i) { generateChunkAt(i); }, &terrainGenCounter);
		}

		std::vector<TexturePreloadRequest> textureRequests;
		textureRequests.reserve(m_config.layers.size() * 3u);
		for (size_t i = 0; i < m_config.layers.size(); ++i)
		{
			const std::string& albedoPath = !s_textureOverrides[i].empty() ? s_textureOverrides[i] : m_config.layers[i].albedoPath;
			if (!albedoPath.empty() && std::filesystem::exists(AssetPath::Resolve(albedoPath)))
				textureRequests.push_back({albedoPath, 1024u, true});
			for (const std::string& p : {m_config.layers[i].normalPath, m_config.layers[i].roughnessPath})
			{
				if (!p.empty() && std::filesystem::exists(AssetPath::Resolve(p)))
					textureRequests.push_back({p, 1024u, false});
			}
		}
		if (!textureRequests.empty())
			rm->PreloadTexturesParallel(textureRequests);

		auto loadOrDefault = [&](const std::string& path, const ResourceId fallback, const bool isSRGB = true) -> ResourceId {
			if (!path.empty() && std::filesystem::exists(AssetPath::Resolve(path)))
				return rm->LoadTexture(path, 1024, isSRGB);
			return fallback;
		};

		if (asyncTerrainGenStarted)
		{
			terrainGenGuard.Wait();
		}
		else
		{
			heightfield = m_generator.BakeHeightfield(jobSystem);
			grassDensityMap = m_generator.BakeGrassDensityMap(512u, jobSystem);
			for (size_t i = 0; i < chunkCoords.size(); ++i)
				generateChunkAt(i);
		}

		// Batch heightfield texture + terrain material + all chunk vertex/index uploads into minimal GPU submissions.
		ResourceManager::UploadBatchScope uploadBatch(rm);

		RenderSettings::Get().terrainHeightfieldOriginX = heightfield.originX;
		RenderSettings::Get().terrainHeightfieldOriginZ = heightfield.originZ;
		RenderSettings::Get().terrainHeightfieldExtentX = heightfield.extentX;
		RenderSettings::Get().terrainHeightfieldExtentZ = heightfield.extentZ;
		const ResourceId heightfieldTexId = rm->CreateFloatTexture("TerrainHeightfield", heightfield.heights.data(), heightfield.width, heightfield.height);
		RenderSettings::Get().terrainHeightfieldTextureId = heightfieldTexId;

		const ResourceId grassDensityTexId = rm->CreateFloatTexture("GrassDensityMap", grassDensityMap.densities.data(), grassDensityMap.width, grassDensityMap.height);
		RenderSettings::Get().grassDensityMapTextureId = grassDensityTexId;

		TerrainMaterialCreateInfo matInfo{};
		matInfo.name = "SponzaTerrainMaterial";
		matInfo.heightfieldTexture = heightfieldTexId;
		for (size_t i = 0; i < m_config.layers.size(); ++i)
		{
			const std::string& albedoPath = !s_textureOverrides[i].empty() ? s_textureOverrides[i] : m_config.layers[i].albedoPath;
			matInfo.albedoTextures[i] = loadOrDefault(albedoPath, rm->GetDefaultTexture(), true);
			matInfo.normalTextures[i] = loadOrDefault(m_config.layers[i].normalPath, rm->GetDefaultNormalTexture(), false);
			matInfo.roughnessTextures[i] = loadOrDefault(m_config.layers[i].roughnessPath, rm->GetDefaultMetallicRoughnessTexture(), false);
		}

		const ResourceId terrainMatId = rm->CreateTerrainMaterial(matInfo);

		// Group chunks under parent folders to keep the scene hierarchy clean
		SceneObject terrainGroup = scene->CreateObject("Terrain");
		SceneObject grassGroup = scene->CreateObject("Grass");
		SceneObject waterGroup = scene->CreateObject("Water");

		for (size_t i = 0; i < chunkCoords.size(); ++i)
		{
			const auto [cx, cz] = chunkCoords[i];
			const ChunkMeshes& meshes = generatedChunks[i];

			if (!meshes.terrain.vertices.empty() && !meshes.terrain.indices.empty())
			{
				SceneObject obj = scene->CreateObject("TerrainChunk_" + std::to_string(cx) + "_" + std::to_string(cz));
				scene->SetParent(obj.GetEntity(), terrainGroup.GetEntity());
				MeshComponent& mc = obj.AddComponent<MeshComponent>();
				mc.meshId = rm->CreateMesh(meshes.terrain);
				mc.materialId = terrainMatId;
				obj.AddComponent<TerrainChunkComponent>(TerrainChunkComponent{.chunkX = cx, .chunkZ = cz});
			}

			if (!meshes.grass.vertices.empty() && !meshes.grass.indices.empty())
			{
				SceneObject grassObj = scene->CreateObject("GrassChunk_" + std::to_string(cx) + "_" + std::to_string(cz));
				scene->SetParent(grassObj.GetEntity(), grassGroup.GetEntity());
				MeshComponent& mc = grassObj.AddComponent<MeshComponent>();
				mc.meshId = rm->CreateMesh(meshes.grass);
				grassObj.AddComponent<GrassChunkComponent>();
			}

			if (!meshes.water.vertices.empty() && !meshes.water.indices.empty())
			{
				SceneObject waterObj = scene->CreateObject("WaterChunk_" + std::to_string(cx) + "_" + std::to_string(cz));
				scene->SetParent(waterObj.GetEntity(), waterGroup.GetEntity());
				MeshComponent& mc = waterObj.AddComponent<MeshComponent>();
				mc.meshId = rm->CreateMesh(meshes.water);
				waterObj.AddComponent<WaterChunkComponent>();
			}
		}

		Logger::Log<INFO>("TerrainBuilder: built terrain, grass, and water chunks");
	}

	void TerrainBuilder::ScatterTrees(Scene* scene, const TreeScatterConfig& config)
	{
		if (!scene || config.modelPath.empty())
			return;

		if (!std::filesystem::exists(AssetPath::Resolve(config.modelPath)))
		{
			Logger::Log<WARNING>("TerrainBuilder: tree model '{}' not found; skipping tree scatter", config.modelPath);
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

		Logger::Log<INFO>("TerrainBuilder: scattered {} trees under '{}'", positions.size(), groupName);
	}
}
