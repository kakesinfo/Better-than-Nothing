/*
 *	Better than Nothing
 *	Copyright (C) 2026 kakesinfo
 *
 *	This program is free software: you can redistribute it and/or modify
 *	it under the terms of the GNU General Public License as published by
 * 	the Free Software Foundation, either version 3 of the License, or
 *	(at your option) any later version.
 *
 *	This program is distributed in the hope that it will be useful,
 *	but WITHOUT ANY WARRANTY; without even the implied warranty of
 *	MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 *	GNU General Public License for more details.
 *
 *	You should have received a copy of the GNU General Public License
 * 	along with this program.  If not, see <https://www.gnu.org/licenses/>.
 */

#pragma once

#include <Common/ResourceId.hpp>
#include <Math/Matrix4.hpp>
#include <Math/Vector4.hpp>
#include <array>
#include <functional>
#include <memory>
#include <optional>
#include <shared_mutex>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace BetterThanNothing
{
	struct PipelineResourceCache;
	struct ShaderResourceCache;
	struct MeshResourceCache;
	struct TextureResourceCache;
	struct MaterialResourceCache;
	struct MeshData;
	enum class EAlphaMode : uint8_t;

	struct MeshResource
	{
		ResourceId id = InvalidResourceId;
		ResourceId textureId = InvalidResourceId;
		ResourceId materialId = InvalidResourceId;
	};

	struct MaterialCreateInfo
	{
		std::string name;
		ResourceId	diffuseTextureId = InvalidResourceId;
		ResourceId	normalTextureId = InvalidResourceId;
		ResourceId	metallicRoughnessTextureId = InvalidResourceId;
		ResourceId	aoTextureId = InvalidResourceId;
		Vector4		baseColorFactor = Vector4(1.0f, 1.0f, 1.0f, 1.0f);
		float		metallicFactor = 0.0f;
		float		roughnessFactor = 1.0f;
		Vector3		emissiveFactor = Vector3::Zero;
		EAlphaMode	alphaMode{};
		float		alphaCutoff = 0.5f;
		std::string pipelineName;
		bool		doubleSided = false;
	};

	struct TerrainMaterialCreateInfo
	{
		std::string				   name;
		std::array<ResourceId, 8> albedoTextures{};
		std::array<ResourceId, 8> normalTextures{};
		std::array<ResourceId, 8> roughnessTextures{};
		ResourceId				   heightfieldTexture = InvalidResourceId;
	};

	enum class EModelLightType : uint8_t
	{
		Point,
		Directional,
		Spot
	};

	// Runtime punctual light attached to a model node, already in engine photometric
	// units (see ImportedLight in the ResourceImporter module for the conversion).
	struct ModelLightResource
	{
		EModelLightType type = EModelLightType::Point;
		Vector3			color = Vector3::One;
		float			luminousPowerLm = 0.0f;
		float			illuminanceLux = 0.0f;
		float			radius = 25.0f;
		Vector3			direction = Vector3(0.0f, -1.0f, 0.0f);
		// Spot only: cone angles in radians (inner < outer).
		float			innerConeAngle = 0.0f;
		float			outerConeAngle = 0.7853981634f;
	};

	struct ModelNodeResource
	{
		std::string			  name;
		Matrix4				  localTransform = Matrix4::Identity;
		std::vector<uint32_t> meshIndices;
		std::vector<uint32_t> children;
		std::optional<ModelLightResource> light;
	};

	struct ModelResource
	{
		ResourceId					   id = InvalidResourceId;
		std::vector<MeshResource>	   meshes;
		std::vector<ModelNodeResource> nodes;
		std::vector<uint32_t>		   rootNodes;
	};

	struct ImportedModel;
	enum class EShaderType : uint32_t;
	class JobSystem;
	class RenderingDevice;
	class ResourceImporter;
	class PipelineBlueprint;

	struct TexturePreloadRequest
	{
		std::string path;
		uint32_t	maxDimension = 2048;
		bool		isSRGB = true;
	};

	struct ModelPreloadRequest
	{
		std::string path;
		bool		preTransform = true;
		float		lightIntensityScale = 1.0f;
	};

	class ResourceManager
	{
	public:
		class UploadBatchScope
		{
		public:
			explicit UploadBatchScope(ResourceManager* resourceManager);
			~UploadBatchScope();

			UploadBatchScope(const UploadBatchScope&) = delete;
			UploadBatchScope& operator=(const UploadBatchScope&) = delete;

		private:
			RenderingDevice* m_renderingDevice = nullptr;
		};

		explicit ResourceManager(RenderingDevice* renderingDevice, JobSystem* jobSystem = nullptr);
		~ResourceManager();

		ResourceManager(const ResourceManager&) = delete;
		ResourceManager& operator=(const ResourceManager&) = delete;
		ResourceManager(ResourceManager&&) = delete;
		ResourceManager& operator=(ResourceManager&&) = delete;

		static std::unique_ptr<ResourceManager> Create(RenderingDevice* renderingDevice, JobSystem* jobSystem = nullptr);
		[[nodiscard]] JobSystem*				GetJobSystem() const noexcept { return m_jobSystem; }

	private:
		ResourceId GenerateUniqueResourceId();
		ResourceId UploadImportedModel(const std::string& cacheKey, const std::string& resolvedPath, const ImportedModel& importedModel);

	public:
		ResourceId LoadModel(const std::string& path, bool preTransform = true, float lightIntensityScale = 1.0f);
		void	   PreloadModelsParallel(std::span<const ModelPreloadRequest> requests);
		ResourceId LoadTexture(const std::string& path, uint32_t maxDimension = 2048, bool isSRGB = true);
		void	   PreloadTexturesParallel(const std::vector<std::string>& paths, uint32_t maxDimension = 2048, bool isSRGB = true);
		void	   PreloadTexturesParallel(std::span<const TexturePreloadRequest> requests);
		void	   PreloadShadersParallel(std::span<const std::string_view> paths);
		ResourceId GetDefaultTexture();
		ResourceId GetDefaultNormalTexture();
		ResourceId GetDefaultMetallicRoughnessTexture();
		ResourceId GetDefaultAOTexture();
		ResourceId CreateMaterial(const MaterialCreateInfo& info);
		ResourceId CreateTerrainMaterial(const TerrainMaterialCreateInfo& info);
		ResourceId CreateFloatTexture(const std::string& cacheKey, const float* data, uint32_t width, uint32_t height);
		ResourceId LoadShader(const std::string& path);
		ResourceId CreateMesh(const MeshData& meshData);
		ResourceId CreatePipeline(const std::string& name, const std::function<void(PipelineBlueprint*)>& callback);
		ResourceId CreateComputePipeline(const std::string& name, ResourceId shaderId, const std::string& layoutName);

		void Clear();

		[[nodiscard]] MeshResourceCache*	 GetMeshData(ResourceId id) const;
		[[nodiscard]] TextureResourceCache*	 GetTextureData(ResourceId id) const;
		[[nodiscard]] MaterialResourceCache* GetMaterialData(ResourceId id) const;
		[[nodiscard]] const ModelResource*	 GetModelData(ResourceId id) const;
		[[nodiscard]] ShaderResourceCache*	 GetShaderData(ResourceId id) const;
		[[nodiscard]] PipelineResourceCache* GetPipelineData(const std::string& name) const;

	private:
		ResourceId CreateSolidColorTexture(const std::string& cacheKey, uint8_t r, uint8_t g, uint8_t b, uint8_t a, bool isSRGB = true);

		RenderingDevice*														m_renderingDevice;
		JobSystem*																m_jobSystem = nullptr;
		std::unique_ptr<ResourceImporter>										m_importer;
		mutable std::shared_mutex												m_resourceMutex;
		std::unordered_map<ResourceId, std::unique_ptr<MeshResourceCache>>		m_meshes;
		std::unordered_map<ResourceId, std::unique_ptr<TextureResourceCache>>	m_textures;
		std::unordered_map<ResourceId, std::unique_ptr<MaterialResourceCache>>	m_materials;
		std::unordered_map<ResourceId, std::unique_ptr<ShaderResourceCache>>	m_shaders;
		std::unordered_map<ResourceId, std::unique_ptr<PipelineResourceCache>>	m_pipelines;
		std::unordered_map<ResourceId, ModelResource>							m_models;
		std::unordered_map<std::string, ResourceId>								m_texturesLUT;
		std::unordered_map<std::string, ResourceId>								m_materialsLUT;
		std::unordered_map<std::string, ResourceId>								m_modelsLUT;
		std::unordered_map<std::string, ResourceId>								m_shadersLUT;
		std::unordered_map<std::string, ResourceId>								m_pipelinesLUT;
		std::vector<ResourceId>													m_freeIds;
		ResourceId																m_nextResourceId = 0;
	};
}
