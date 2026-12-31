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

#include "ResourceManager/ResourceManager.hpp"

#include "RenderingDevice/PipelineDescription.hpp"
#include "RenderingDevice/ShaderDescription.hpp"
#include "ResourceManager/PipelineBlueprint.hpp"

#include <Common/AssetPath.hpp>
#include <Common/CacheManager.hpp>
#include <Common/JobSystem.hpp>
#include <Common/Logger.hpp>
#include <Common/RenderSettings.hpp>
#include <Common/StartupProgress.hpp>
#include <Data/Graphics/MaterialUniformData.hpp>
#include <Data/Graphics/MeshData.hpp>
#include <Data/Graphics/VertexData.hpp>
#include <RenderingDevice/RenderingDevice.hpp>
#include <RenderingDevice/SamplerDescription.hpp>
#include <RenderingDevice/TextureDescription.hpp>
#include <ResourceImporter/ResourceImporter.hpp>
#include <ResourceManager/ResourceManager_Types.hpp>
#include <array>
#include <chrono>
#include <filesystem>
#include <limits>
#include <mutex>
#include <shared_mutex>
#include <unordered_set>

namespace BetterThanNothing
{
	static EPipelineLayoutBindingKind ClassifyPipelineLayoutBindingKind(const std::string_view layoutName) noexcept
	{
		if (layoutName == "GBuffer::Terrain")
			return EPipelineLayoutBindingKind::Terrain2Set;
		if (layoutName == "Forward::PBR")
			return EPipelineLayoutBindingKind::ForwardPBR4Set;
		return EPipelineLayoutBindingKind::Standard3Set;
	}

	static EAlphaMode ConvertAlphaMode(const EImportedAlphaMode mode)
	{
		switch (mode)
		{
			case EImportedAlphaMode::Mask:
				return EAlphaMode::Mask;
			case EImportedAlphaMode::Blend:
				return EAlphaMode::Blend;
			case EImportedAlphaMode::Opaque:
			case EImportedAlphaMode::NONE:
			default:
				return EAlphaMode::Opaque;
		}
	}

	ResourceManager::UploadBatchScope::UploadBatchScope(ResourceManager* resourceManager) : m_renderingDevice(resourceManager ? resourceManager->m_renderingDevice : nullptr)
	{
		if (m_renderingDevice)
			m_renderingDevice->BeginUploadBatch();
	}

	ResourceManager::UploadBatchScope::~UploadBatchScope()
	{
		if (m_renderingDevice)
			m_renderingDevice->EndUploadBatch();
	}

	ResourceManager::PipelineBatchScope::PipelineBatchScope(ResourceManager* resourceManager) : m_resourceManager(resourceManager)
	{
		if (m_resourceManager)
			m_resourceManager->BeginPipelineBatch();
	}

	ResourceManager::PipelineBatchScope::~PipelineBatchScope()
	{
		if (m_resourceManager)
		{
			try
			{
				m_resourceManager->EndPipelineBatch();
			}
			catch (const std::exception& e)
			{
				Logger::Log<ERROR>("PipelineBatchScope failed during EndPipelineBatch: {}", e.what());
			}
			catch (...)
			{
				Logger::Log<ERROR>("PipelineBatchScope failed with unknown exception during EndPipelineBatch");
			}
		}
	}

	struct AsyncModelPreload
	{
		struct PendingModel
		{
			std::string resolvedPath;
			std::string cacheKey;
			bool		preTransform = true;
			float		lightIntensityScale = 1.0f;
		};
		struct ImportedResult
		{
			ImportedModel model;
			bool		  ok = false;
		};

		std::vector<PendingModel>	pending;
		std::vector<ImportedResult> results;
		std::unique_ptr<JobSystem>	fallbackPool;
		JobSystem*					pool = nullptr;
		JobCounter					counter;
	};

	static constexpr uint32_t kDefaultVertexChunkVertices = static_cast<uint32_t>((64u * 1024u * 1024u) / sizeof(VertexData));
	static constexpr uint32_t kDefaultIndexChunkIndices = static_cast<uint32_t>((32u * 1024u * 1024u) / sizeof(uint32_t));

	struct ResourceManager::UberGeometryState
	{
		mutable std::mutex	mutex;
		UberBufferAllocator vertexAllocator{sizeof(VertexData), kDefaultVertexChunkVertices, static_cast<uint32_t>(std::numeric_limits<int32_t>::max())};
		UberBufferAllocator indexAllocator{sizeof(uint32_t), kDefaultIndexChunkIndices};
		std::vector<Handle> vertexChunks;
		std::vector<Handle> indexChunks;
		uint32_t			standaloneMeshCount = 0u;
		double				totalBufferCreateMs = 0.0;
	};

	ResourceManager::ResourceManager(RenderingDevice* renderingDevice, JobSystem* jobSystem)
		: m_renderingDevice(renderingDevice),
		  m_jobSystem(jobSystem),
		  m_uberGeometry(std::make_unique<UberGeometryState>())
	{
		m_importer = std::make_unique<ResourceImporter>();
	}

	ResourceManager::~ResourceManager()
	{
		CacheManager::FlushFileHashCache();
		Clear();
	}

	std::unique_ptr<ResourceManager> ResourceManager::Create(RenderingDevice* renderingDevice, JobSystem* jobSystem)
	{
		return std::make_unique<ResourceManager>(renderingDevice, jobSystem);
	}

	ResourceId ResourceManager::GenerateUniqueResourceId()
	{
		if (!m_freeIds.empty())
		{
			const auto resourceId = m_freeIds.back();
			m_freeIds.pop_back();
			return resourceId;
		}

		return ++m_nextResourceId;
	}

	void ResourceManager::Clear()
	{
		if (!m_renderingDevice)
			return;

		m_renderingDevice->WaitIdle();

		std::unique_lock lock(m_resourceMutex);

		for (const auto& pipeline : m_pipelines)
		{
			if (pipeline && pipeline->pipeline.IsValid())
				m_renderingDevice->DestroyPipeline(pipeline->pipeline);
		}
		m_pipelines.clear();
		m_pipelinesLUT.clear();

		for (const auto& [id, shader] : m_shaders)
		{
			if (shader->module.IsValid())
				m_renderingDevice->DestroyShader(shader->module);
		}
		m_shaders.clear();
		m_shadersLUT.clear();

		for (const auto& mesh : m_meshes)
		{
			if (!mesh || mesh->usesUberBuffer)
				continue;
			if (mesh->vertexBuffer.IsValid())
				m_renderingDevice->DestroyBuffer(mesh->vertexBuffer);
			if (mesh->indexBuffer.IsValid())
				m_renderingDevice->DestroyBuffer(mesh->indexBuffer);
		}
		m_meshes.clear();

		if (m_uberGeometry)
		{
			std::lock_guard uberLock(m_uberGeometry->mutex);
			for (const Handle& vb : m_uberGeometry->vertexChunks)
			{
				if (vb.IsValid())
					m_renderingDevice->DestroyBuffer(vb);
			}
			for (const Handle& ib : m_uberGeometry->indexChunks)
			{
				if (ib.IsValid())
					m_renderingDevice->DestroyBuffer(ib);
			}
			m_uberGeometry->vertexChunks.clear();
			m_uberGeometry->indexChunks.clear();
			m_uberGeometry->vertexAllocator.Reset();
			m_uberGeometry->indexAllocator.Reset();
			m_uberGeometry->standaloneMeshCount = 0u;
			m_uberGeometry->totalBufferCreateMs = 0.0;
		}

		for (const auto& material : m_materials)
		{
			if (!material)
				continue;
			if (material->descriptorSetHandle.IsValid())
				m_renderingDevice->DestroyDescriptorSet(material->descriptorSetHandle);
			if (material->uniformBufferHandle.IsValid())
				m_renderingDevice->DestroyBuffer(material->uniformBufferHandle);
		}
		m_materials.clear();
		m_materialsLUT.clear();
		m_materialCount = 0;

		for (const auto& [id, texture] : m_textures)
		{
			if (texture->descriptorSetHandle.IsValid())
				m_renderingDevice->DestroyDescriptorSet(texture->descriptorSetHandle);
			if (texture->textureHandle.IsValid())
				m_renderingDevice->DestroyTexture(texture->textureHandle);
		}
		m_textures.clear();
		m_texturesLUT.clear();

		m_models.clear();
		m_modelsLUT.clear();
		m_freeIds.clear();
		m_nextResourceId = 0;
	}

	ResourceId ResourceManager::CreateSolidColorTexture(const std::string& cacheKey, const uint8_t r, const uint8_t g, const uint8_t b, const uint8_t a, const bool isSRGB)
	{
		{
			std::shared_lock lock(m_resourceMutex);
			if (const auto it = m_texturesLUT.find(cacheKey); it != m_texturesLUT.end())
				return it->second;
		}

		const std::array<uint8_t, 4> pixel = {r, g, b, a};

		auto gpuData = std::make_unique<TextureResourceCache>();
		gpuData->width = 1;
		gpuData->height = 1;
		gpuData->channels = 4;
		gpuData->size = 4;

		TextureFromDataDescription desc{};
		desc.data = pixel.data();
		desc.dataSize = pixel.size();
		desc.width = 1;
		desc.height = 1;
		desc.channels = 4;
		desc.format = isSRGB ? TextureFormat::R8G8B8A8_SRGB : TextureFormat::R8G8B8A8_UNORM;
		desc.generateMipmaps = false;

		gpuData->textureHandle = m_renderingDevice->CreateTextureFromData(desc);
		gpuData->samplerHandle = m_renderingDevice->GetOrCreateTextureSampler(SamplerDescription{});

		std::unique_lock lock(m_resourceMutex);
		if (const auto it = m_texturesLUT.find(cacheKey); it != m_texturesLUT.end())
		{
			m_renderingDevice->DestroyTexture(gpuData->textureHandle);
			return it->second;
		}
		const ResourceId textureId = GenerateUniqueResourceId();
		m_textures[textureId] = std::move(gpuData);
		m_texturesLUT[cacheKey] = textureId;
		return textureId;
	}

	ResourceId ResourceManager::GetDefaultTexture()
	{
		const std::string resolvedDefault = AssetPath::Resolve(".assets/default_texture.png");
		std::error_code	  ec;
		if (std::filesystem::exists(resolvedDefault, ec))
			return LoadTexture(resolvedDefault, 2048, true); // sRGB color

		return CreateSolidColorTexture("__builtin_white__", 255, 255, 255, 255, true); // sRGB
	}

	ResourceId ResourceManager::GetDefaultNormalTexture()
	{
		return CreateSolidColorTexture("__builtin_flat_normal__", 128, 128, 255, 255, false); // Linear data
	}

	ResourceId ResourceManager::GetDefaultMetallicRoughnessTexture()
	{
		return CreateSolidColorTexture("__builtin_default_mr__", 255, 255, 255, 255, false); // Linear data
	}

	ResourceId ResourceManager::GetDefaultAOTexture()
	{
		// Solid white = AO 1.0 (no occlusion), linear data. Neutral fallback so
		// materials without an occlusion map render exactly as before.
		return CreateSolidColorTexture("__builtin_default_ao__", 255, 255, 255, 255, false); // Linear data
	}

	ResourceId ResourceManager::CreateMaterial(const MaterialCreateInfo& info)
	{
		const ResourceId  diffuseId = info.diffuseTextureId != InvalidResourceId ? info.diffuseTextureId : GetDefaultTexture();
		const ResourceId  normalId = info.normalTextureId != InvalidResourceId ? info.normalTextureId : GetDefaultNormalTexture();
		const ResourceId  mrId = info.metallicRoughnessTextureId != InvalidResourceId ? info.metallicRoughnessTextureId : GetDefaultMetallicRoughnessTexture();
		const ResourceId  aoId = info.aoTextureId != InvalidResourceId ? info.aoTextureId : GetDefaultAOTexture();
		std::string pipelineName = !info.pipelineName.empty()
											 ? info.pipelineName
											 : (info.alphaMode == EAlphaMode::Blend
													? "Forward::Transparent"
													: (info.alphaMode == EAlphaMode::Mask ? "GBuffer::Masked" : "GBuffer::Opaque"));
		// glTF doubleSided materials must not be back-face culled. GBuffer::Masked,
		// GBuffer::Grass and the terrain pipelines already use CullMode::None, so only
		// the opaque gbuffer and forward transparent pipelines need a double-sided variant.
		if (info.doubleSided && info.pipelineName.empty())
		{
			if (pipelineName == "GBuffer::Opaque")
				pipelineName = "GBuffer::OpaqueDoubleSided";
			else if (pipelineName == "Forward::Transparent")
				pipelineName = "Forward::TransparentDoubleSided";
		}

		const std::string cacheKey = std::to_string(diffuseId) + "|" + std::to_string(normalId) + "|" + std::to_string(mrId) + "|" + std::to_string(aoId) + "|" +
									 std::to_string(static_cast<uint8_t>(info.alphaMode)) + "|" + pipelineName + "|" +
									 std::to_string(info.baseColorFactor.GetX()) + "," + std::to_string(info.baseColorFactor.GetY()) + "," +
									 std::to_string(info.baseColorFactor.GetZ()) + "," + std::to_string(info.baseColorFactor.GetW()) + "|" +
									 std::to_string(info.metallicFactor) + "|" + std::to_string(info.roughnessFactor) + "|" + std::to_string(info.alphaCutoff) + "|" +
									 std::to_string(info.emissiveFactor.GetX()) + "," + std::to_string(info.emissiveFactor.GetY()) + "," + std::to_string(info.emissiveFactor.GetZ()) + "|" +
									 (info.doubleSided ? "ds" : "ss");
		{
			std::shared_lock lock(m_resourceMutex);
			if (const auto it = m_materialsLUT.find(cacheKey); it != m_materialsLUT.end())
				return it->second;
		}

		const TextureResourceCache* diffuseTex = GetTextureData(diffuseId);
		const TextureResourceCache* normalTex = GetTextureData(normalId);
		const TextureResourceCache* mrTex = GetTextureData(mrId);
		const TextureResourceCache* aoTex = GetTextureData(aoId);

		MaterialUniformData uboData{};
		uboData.baseColorFactor = info.baseColorFactor;
		uboData.metallicFactor = info.metallicFactor;
		uboData.roughnessFactor = info.roughnessFactor;
		uboData.alphaCutoff = (info.alphaMode == EAlphaMode::Mask) ? info.alphaCutoff : 0.0f;
		uboData.emissiveFactor = info.emissiveFactor;

		const Handle uboHandle = m_renderingDevice->CreateUniformBuffer(sizeof(MaterialUniformData));
		m_renderingDevice->CopyDataToBuffer(uboHandle, &uboData, sizeof(MaterialUniformData));

		// Set 1 "Material" layout: 0 = albedo, 1 = normal, 2 = metallicRoughness,
		// 3 = occlusion (AO), 4 = MaterialUniformData UBO.
		const std::array<TextureBindingUpdate, 4> bindings = {{
			{.binding = 0, .textureHandle = diffuseTex->textureHandle, .samplerHandle = diffuseTex->samplerHandle},
			{.binding = 1, .textureHandle = normalTex->textureHandle, .samplerHandle = normalTex->samplerHandle},
			{.binding = 2, .textureHandle = mrTex->textureHandle, .samplerHandle = mrTex->samplerHandle},
			{.binding = 3, .textureHandle = aoTex->textureHandle, .samplerHandle = aoTex->samplerHandle},
		}};

		auto material = std::make_unique<MaterialResourceCache>();
		material->alphaMode = info.alphaMode;
		material->alphaCutoff = info.alphaCutoff;
		material->diffuseTextureId = diffuseId;
		material->normalTextureId = normalId;
		material->metallicRoughnessTextureId = mrId;
		material->aoTextureId = aoId;
		material->pipelineName = pipelineName;
		material->uniformBufferHandle = uboHandle;
		material->descriptorSetHandle = m_renderingDevice->CreateMaterialDescriptorSet(bindings, 4, uboHandle, sizeof(MaterialUniformData), "Material");

		std::unique_lock lock(m_resourceMutex);
		if (const auto it = m_materialsLUT.find(cacheKey); it != m_materialsLUT.end())
		{
			m_renderingDevice->DestroyDescriptorSet(material->descriptorSetHandle);
			m_renderingDevice->DestroyBuffer(material->uniformBufferHandle);
			return it->second;
		}
		material->name = info.name.empty() ? ("Material_" + std::to_string(m_materialCount)) : info.name;
		const ResourceId materialId = GenerateUniqueResourceId();
		StoreDense(m_materials, materialId, std::move(material));
		m_materialsLUT[cacheKey] = materialId;
		++m_materialCount;

		return materialId;
	}

	ResourceId ResourceManager::CreateFloatTexture(const std::string& cacheKey, const float* data, const uint32_t width, const uint32_t height)
	{
		{
			std::shared_lock lock(m_resourceMutex);
			if (const auto it = m_texturesLUT.find(cacheKey); it != m_texturesLUT.end())
				return it->second;
		}

		if (!data || width == 0u || height == 0u)
			throw std::runtime_error("Invalid float texture data for: " + cacheKey);

		const size_t dataSize = static_cast<size_t>(width) * static_cast<size_t>(height) * sizeof(float);

		auto gpuData = std::make_unique<TextureResourceCache>();
		gpuData->width = static_cast<int32_t>(width);
		gpuData->height = static_cast<int32_t>(height);
		gpuData->channels = 1;
		gpuData->size = static_cast<int32_t>(dataSize);

		TextureFromDataDescription desc{};
		desc.data = data;
		desc.dataSize = dataSize;
		desc.width = width;
		desc.height = height;
		desc.channels = 1;
		desc.format = TextureFormat::R32_SFLOAT;
		desc.generateMipmaps = false;

		gpuData->textureHandle = m_renderingDevice->CreateTextureFromData(desc);

		const bool			linearOk = m_renderingDevice->IsFormatLinearFilterSupported(TextureFormat::R32_SFLOAT);
		SamplerDescription	samplerDesc{};
		samplerDesc.magFilter = linearOk ? SamplerFilter::Linear : SamplerFilter::Nearest;
		samplerDesc.minFilter = linearOk ? SamplerFilter::Linear : SamplerFilter::Nearest;
		samplerDesc.mipmapMode = SamplerMipmapMode::Nearest;
		samplerDesc.addressModeU = SamplerAddressMode::ClampToEdge;
		samplerDesc.addressModeV = SamplerAddressMode::ClampToEdge;
		samplerDesc.addressModeW = SamplerAddressMode::ClampToEdge;
		samplerDesc.anisotropyEnable = false;
		samplerDesc.maxLod = 0.0f;
		gpuData->samplerHandle = m_renderingDevice->GetOrCreateTextureSampler(samplerDesc);

		std::unique_lock lock(m_resourceMutex);
		if (const auto it = m_texturesLUT.find(cacheKey); it != m_texturesLUT.end())
		{
			m_renderingDevice->DestroyTexture(gpuData->textureHandle);
			return it->second;
		}
		const ResourceId textureId = GenerateUniqueResourceId();
		m_textures[textureId] = std::move(gpuData);
		m_texturesLUT[cacheKey] = textureId;
		return textureId;
	}

	ResourceId ResourceManager::CreateTerrainMaterial(const TerrainMaterialCreateInfo& info)
	{
		const std::string matName = info.name.empty() ? "TerrainMaterial" : info.name;
		{
			std::shared_lock lock(m_resourceMutex);
			if (const auto it = m_materialsLUT.find(matName); it != m_materialsLUT.end())
				return it->second;
		}

		const Handle descriptorSet = m_renderingDevice->CreateDescriptorSet("TerrainMaterial");
		for (uint32_t layer = 0; layer < static_cast<uint32_t>(info.albedoTextures.size()); ++layer)
		{
			const ResourceId albId = info.albedoTextures[layer] != InvalidResourceId ? info.albedoTextures[layer] : GetDefaultTexture();
			const ResourceId nrmId = info.normalTextures[layer] != InvalidResourceId ? info.normalTextures[layer] : GetDefaultNormalTexture();
			const ResourceId rghId = info.roughnessTextures[layer] != InvalidResourceId ? info.roughnessTextures[layer] : GetDefaultMetallicRoughnessTexture();

			const TextureResourceCache* albTex = GetTextureData(albId);
			const TextureResourceCache* nrmTex = GetTextureData(nrmId);
			const TextureResourceCache* rghTex = GetTextureData(rghId);

			m_renderingDevice->UpdateDescriptorCombinedImage(descriptorSet, layer * 3u + 0u, albTex->textureHandle, albTex->samplerHandle);
			m_renderingDevice->UpdateDescriptorCombinedImage(descriptorSet, layer * 3u + 1u, nrmTex->textureHandle, nrmTex->samplerHandle);
			m_renderingDevice->UpdateDescriptorCombinedImage(descriptorSet, layer * 3u + 2u, rghTex->textureHandle, rghTex->samplerHandle);
		}

		ResourceId hfId = info.heightfieldTexture;
		if (hfId == InvalidResourceId)
		{
			constexpr float zeroHeight = 0.0f;
			hfId = CreateFloatTexture("__builtin_zero_r32f__", &zeroHeight, 1u, 1u);
		}
		const TextureResourceCache* hfTex = GetTextureData(hfId);
		m_renderingDevice->UpdateDescriptorCombinedImage(descriptorSet, 24u, hfTex->textureHandle, hfTex->samplerHandle);

		auto material = std::make_unique<MaterialResourceCache>();
		material->name = matName;
		material->pipelineName = "GBuffer::Terrain";
		material->descriptorSetHandle = descriptorSet;

		std::unique_lock lock(m_resourceMutex);
		if (const auto it = m_materialsLUT.find(matName); it != m_materialsLUT.end())
		{
			m_renderingDevice->DestroyDescriptorSet(descriptorSet);
			return it->second;
		}
		const ResourceId materialId = GenerateUniqueResourceId();
		StoreDense(m_materials, materialId, std::move(material));
		m_materialsLUT[matName] = materialId;
		++m_materialCount;
		return materialId;
	}

	void ResourceManager::AllocateMeshGeometry(
		const std::span<const VertexData> vertices,
		const std::span<const uint32_t>	  indices,
		MeshResourceCache&				  outMesh)
	{
		const auto startTime = std::chrono::steady_clock::now();

		if (RenderSettings::Get().enableUberGeometryBuffers)
		{
			std::lock_guard lock(m_uberGeometry->mutex);

			const auto vAlloc = m_uberGeometry->vertexAllocator.Allocate(static_cast<uint32_t>(vertices.size()));
			bool	   createdVbChunk = false;
			if (vAlloc.createdNewChunk)
			{
				try
				{
					m_uberGeometry->vertexChunks.push_back(m_renderingDevice->CreateEmptyVertexBuffer(vAlloc.newChunkByteSize));
					createdVbChunk = true;
				}
				catch (...)
				{
					m_uberGeometry->vertexAllocator.RollbackLastChunk();
					throw;
				}
			}

			UberBufferAllocator::Allocation iAlloc{};
			bool							hasIAlloc = false;
			bool							createdIbChunk = false;
			try
			{
				iAlloc = m_uberGeometry->indexAllocator.Allocate(static_cast<uint32_t>(indices.size()));
				hasIAlloc = true;
				if (iAlloc.createdNewChunk)
				{
					m_uberGeometry->indexChunks.push_back(m_renderingDevice->CreateEmptyIndexBuffer(iAlloc.newChunkByteSize));
					createdIbChunk = true;
				}
			}
			catch (...)
			{
				if (hasIAlloc)
					m_uberGeometry->indexAllocator.RollbackAllocation(iAlloc);
				if (createdVbChunk)
				{
					m_renderingDevice->DestroyBuffer(m_uberGeometry->vertexChunks.back());
					m_uberGeometry->vertexChunks.pop_back();
				}
				m_uberGeometry->vertexAllocator.RollbackAllocation(vAlloc);
				throw;
			}

			const Handle vbHandle = m_uberGeometry->vertexChunks[vAlloc.chunkIndex];
			const Handle ibHandle = m_uberGeometry->indexChunks[iAlloc.chunkIndex];

			if (!m_renderingDevice->StageDataToBuffer(vbHandle, vertices.data(), vAlloc.byteSize, vAlloc.byteOffset) ||
				!m_renderingDevice->StageDataToBuffer(ibHandle, indices.data(), iAlloc.byteSize, iAlloc.byteOffset))
			{
				if (createdIbChunk)
				{
					m_renderingDevice->DestroyBuffer(m_uberGeometry->indexChunks.back());
					m_uberGeometry->indexChunks.pop_back();
				}
				m_uberGeometry->indexAllocator.RollbackAllocation(iAlloc);
				if (createdVbChunk)
				{
					m_renderingDevice->DestroyBuffer(m_uberGeometry->vertexChunks.back());
					m_uberGeometry->vertexChunks.pop_back();
				}
				m_uberGeometry->vertexAllocator.RollbackAllocation(vAlloc);
				throw std::runtime_error("Failed to stage mesh geometry into uber buffers!");
			}

			outMesh.vertexBuffer = vbHandle;
			outMesh.vertexCount = vAlloc.elementCount;
			outMesh.vertexOffset = static_cast<int32_t>(vAlloc.elementOffset);
			outMesh.vertexByteOffset = vAlloc.byteOffset;
			outMesh.indexBuffer = ibHandle;
			outMesh.indexCount = iAlloc.elementCount;
			outMesh.firstIndex = iAlloc.elementOffset;
			outMesh.indexByteOffset = iAlloc.byteOffset;
			outMesh.usesUberBuffer = true;

			const auto endTime = std::chrono::steady_clock::now();
			m_uberGeometry->totalBufferCreateMs += std::chrono::duration<double, std::milli>(endTime - startTime).count();
			return;
		}

		const size_t vertexBufferSize = sizeof(VertexData) * vertices.size();
		const size_t indexBufferSize = sizeof(uint32_t) * indices.size();
		outMesh.vertexBuffer = m_renderingDevice->CreateVertexBuffer(vertices.data(), vertexBufferSize);
		outMesh.vertexCount = static_cast<uint32_t>(vertices.size());
		outMesh.vertexOffset = 0;
		outMesh.vertexByteOffset = 0u;
		outMesh.indexBuffer = m_renderingDevice->CreateIndexBuffer(indices.data(), indexBufferSize);
		outMesh.indexCount = static_cast<uint32_t>(indices.size());
		outMesh.firstIndex = 0u;
		outMesh.indexByteOffset = 0u;
		outMesh.usesUberBuffer = false;

		const auto endTime = std::chrono::steady_clock::now();
		std::lock_guard lock(m_uberGeometry->mutex);
		++m_uberGeometry->standaloneMeshCount;
		m_uberGeometry->totalBufferCreateMs += std::chrono::duration<double, std::milli>(endTime - startTime).count();
	}

	UberGeometryStats ResourceManager::GetUberGeometryStats() const
	{
		UberGeometryStats stats{};
		if (!m_uberGeometry)
			return stats;
		std::lock_guard lock(m_uberGeometry->mutex);
		stats.vertex = m_uberGeometry->vertexAllocator.GetStats();
		stats.index = m_uberGeometry->indexAllocator.GetStats();
		stats.standaloneMeshCount = m_uberGeometry->standaloneMeshCount;
		stats.totalBufferCreateMs = m_uberGeometry->totalBufferCreateMs;
		return stats;
	}

	ResourceId ResourceManager::CreateMesh(const MeshData& meshData)
	{
		if (meshData.vertices.empty() || meshData.indices.empty())
			throw std::runtime_error("Cannot create GPU mesh from empty MeshData");

		auto meshGpuData = std::make_unique<MeshResourceCache>();
		AllocateMeshGeometry(meshData.vertices, meshData.indices, *meshGpuData);

		Vector3 minBounds(std::numeric_limits<float>::max());
		Vector3 maxBounds(std::numeric_limits<float>::lowest());
		for (const auto& v : meshData.vertices)
		{
			minBounds = Vector3::Min(minBounds, v.position);
			maxBounds = Vector3::Max(maxBounds, v.position);
		}
		meshGpuData->boundsMin = minBounds;
		meshGpuData->boundsMax = maxBounds;

		std::unique_lock lock(m_resourceMutex);
		const ResourceId meshId = GenerateUniqueResourceId();
		StoreDense(m_meshes, meshId, std::move(meshGpuData));
		return meshId;
	}

	namespace
	{
		void CollectModelTextureRequests(const ImportedModel& importedModel, std::vector<TexturePreloadRequest>& outRequests)
		{
			for (const auto& importedMat : importedModel.materials)
			{
				if (importedMat.diffuseTexturePath.has_value())
					outRequests.push_back({importedMat.diffuseTexturePath.value(), 2048u, true});
				if (importedMat.normalTexturePath.has_value())
				{
					std::error_code	  ec;
					const std::string resolvedNorm = AssetPath::Resolve(importedMat.normalTexturePath.value());
					if (std::filesystem::exists(resolvedNorm, ec))
						outRequests.push_back({resolvedNorm, 2048u, false});
				}
				if (importedMat.metallicRoughnessTexturePath.has_value())
				{
					std::error_code	  ec;
					const std::string resolvedMr = AssetPath::Resolve(importedMat.metallicRoughnessTexturePath.value());
					if (std::filesystem::exists(resolvedMr, ec))
						outRequests.push_back({resolvedMr, 2048u, false});
				}
				if (importedMat.occlusionTexturePath.has_value())
				{
					std::error_code	  ec;
					const std::string resolvedAo = AssetPath::Resolve(importedMat.occlusionTexturePath.value());
					if (std::filesystem::exists(resolvedAo, ec))
						outRequests.push_back({resolvedAo, 2048u, false});
				}
			}
		}

		std::string MakeModelCacheKey(const std::string& resolvedPath, const bool preTransform, const float lightIntensityScale)
		{
			return resolvedPath + (preTransform ? "|pre" : "|raw") + "|lights=" + std::to_string(lightIntensityScale);
		}
	}

	ResourceId ResourceManager::UploadImportedModel(const std::string& cacheKey, const std::string& resolvedPath, const ImportedModel& importedModel)
	{
		{
			std::shared_lock lock(m_resourceMutex);
			if (const auto it = m_modelsLUT.find(cacheKey); it != m_modelsLUT.end())
				return it->second;
		}

		ModelResource model;
		model.meshes.reserve(importedModel.meshes.size());

		const ResourceId defaultTexId = GetDefaultTexture();
		const ResourceId defaultNormalId = GetDefaultNormalTexture();
		const ResourceId defaultMrId = GetDefaultMetallicRoughnessTexture();
		const ResourceId defaultAoId = GetDefaultAOTexture();

		for (const auto& mesh : importedModel.meshes)
		{
			MeshResource meshResource{};

			if (!mesh.vertices.empty() && !mesh.indices.empty())
			{
				auto meshGpuData = std::make_unique<MeshResourceCache>();
				AllocateMeshGeometry(mesh.vertices, mesh.indices, *meshGpuData);
				meshGpuData->boundsMin = mesh.min;
				meshGpuData->boundsMax = mesh.max;

				std::unique_lock lock(m_resourceMutex);
				const ResourceId meshId = GenerateUniqueResourceId();
				StoreDense(m_meshes, meshId, std::move(meshGpuData));
				meshResource.id = meshId;
			}

			MaterialCreateInfo matInfo{};
			matInfo.diffuseTextureId = defaultTexId;
			matInfo.normalTextureId = defaultNormalId;
			matInfo.metallicRoughnessTextureId = defaultMrId;
			matInfo.aoTextureId = defaultAoId;
			matInfo.alphaMode = EAlphaMode::Opaque;

			if (mesh.materialId.has_value() && mesh.materialId.value() < importedModel.materials.size())
			{
				const ImportedMaterial& importedMat = importedModel.materials[mesh.materialId.value()];
				matInfo.alphaMode = ConvertAlphaMode(importedMat.alphaMode);
				matInfo.alphaCutoff = importedMat.alphaCutoff;
				matInfo.baseColorFactor = importedMat.baseColorFactor;
				matInfo.metallicFactor = importedMat.metallicFactor;
				matInfo.roughnessFactor = importedMat.roughnessFactor;
				matInfo.emissiveFactor = importedMat.emissiveFactor;
				matInfo.doubleSided = importedMat.doubleSided;

				if (importedMat.diffuseTexturePath.has_value())
					matInfo.diffuseTextureId = LoadTexture(importedMat.diffuseTexturePath.value(), 2048, true);

				if (importedMat.normalTexturePath.has_value())
				{
					std::error_code	  ec;
					const std::string resolvedNorm = AssetPath::Resolve(importedMat.normalTexturePath.value());
					if (std::filesystem::exists(resolvedNorm, ec))
						matInfo.normalTextureId = LoadTexture(resolvedNorm, 2048, false);
				}

				if (importedMat.metallicRoughnessTexturePath.has_value())
				{
					std::error_code	  ec;
					const std::string resolvedMr = AssetPath::Resolve(importedMat.metallicRoughnessTexturePath.value());
					if (std::filesystem::exists(resolvedMr, ec))
						matInfo.metallicRoughnessTextureId = LoadTexture(resolvedMr, 2048, false);
				}

				if (importedMat.occlusionTexturePath.has_value())
				{
					std::error_code	  ec;
					const std::string resolvedAo = AssetPath::Resolve(importedMat.occlusionTexturePath.value());
					if (std::filesystem::exists(resolvedAo, ec))
						matInfo.aoTextureId = LoadTexture(resolvedAo, 2048, false);
				}
			}

			meshResource.textureId = matInfo.diffuseTextureId;
			meshResource.materialId = CreateMaterial(matInfo);
			model.meshes.push_back(meshResource);
		}

		model.nodes.reserve(importedModel.nodes.size());
		for (const auto& importedNode : importedModel.nodes)
		{
			ModelNodeResource node{};
			node.name = importedNode.name;
			node.localTransform = importedNode.transform;
			node.meshIndices = importedNode.meshes;
			node.children = importedNode.children;

			if (importedNode.light.has_value())
			{
				const auto&		   importedLight = importedNode.light.value();
				ModelLightResource light{};
				switch (importedLight.type)
				{
					case EImportedLightType::Directional:	light.type = EModelLightType::Directional;	break;
					case EImportedLightType::Spot:			light.type = EModelLightType::Spot;			break;
					default:								light.type = EModelLightType::Point;			break;
				}
				light.color = importedLight.color;
				light.luminousPowerLm = importedLight.luminousPowerLm;
				light.illuminanceLux = importedLight.illuminanceLux;
				light.radius = importedLight.radius;
				light.direction = importedLight.direction;
				light.innerConeAngle = importedLight.innerConeAngle;
				light.outerConeAngle = importedLight.outerConeAngle;
				node.light = std::move(light);
			}

			model.nodes.push_back(std::move(node));
		}
		model.rootNodes = importedModel.rootNodes;

		ResourceId modelId = InvalidResourceId;
		size_t	   submeshCount = 0;
		size_t	   nodeCount = 0;
		{
			std::unique_lock lock(m_resourceMutex);
			if (const auto it = m_modelsLUT.find(cacheKey); it != m_modelsLUT.end())
				return it->second;
			model.id = GenerateUniqueResourceId();
			modelId = model.id;
			submeshCount = model.meshes.size();
			nodeCount = model.nodes.size();
			m_modelsLUT[cacheKey] = modelId;
			m_models[modelId] = std::move(model);
		}

		Logger::Log<INFO>("ModelResource cached: {} ({} submeshes, {} nodes)", resolvedPath, submeshCount, nodeCount);

		return modelId;
	}

	ResourceId ResourceManager::LoadModel(const std::string& path, bool preTransform, const float lightIntensityScale)
	{
		const std::string resolvedPath = AssetPath::Resolve(path);
		const std::string cacheKey = MakeModelCacheKey(resolvedPath, preTransform, lightIntensityScale);
		{
			std::shared_lock lock(m_resourceMutex);
			if (const auto it = m_modelsLUT.find(cacheKey); it != m_modelsLUT.end())
				return it->second;
		}

		const ImportedModel importedModel = m_importer->ImportModel(resolvedPath, preTransform, lightIntensityScale, m_jobSystem);

		std::vector<TexturePreloadRequest> texRequests;
		CollectModelTextureRequests(importedModel, texRequests);
		if (!texRequests.empty())
			PreloadTexturesParallel(texRequests);

		RenderingDevice::UploadBatchScope uploadBatch(m_renderingDevice);
		return UploadImportedModel(cacheKey, resolvedPath, importedModel);
	}

	void AsyncModelPreloadDeleter::operator()(AsyncModelPreload* ptr) const noexcept
	{
		if (!ptr)
			return;
		if (ptr->pool && !ptr->counter.IsComplete())
			ptr->pool->Wait(ptr->counter);
		delete ptr;
	}

	std::unique_ptr<AsyncModelPreload, AsyncModelPreloadDeleter> ResourceManager::StartPreloadModelsAsync(const std::span<const ModelPreloadRequest> requests)
	{
		AsyncModelPreloadPtr preload(new AsyncModelPreload());
		std::unordered_set<std::string> seen;
		{
			std::shared_lock lock(m_resourceMutex);
			for (const ModelPreloadRequest& req : requests)
			{
				if (req.path.empty())
					continue;
				const std::string resolved = AssetPath::Resolve(req.path);
				std::error_code	  ec;
				if (!std::filesystem::exists(resolved, ec))
				{
					Logger::Log<WARNING>("Skipping missing preload model: {}", req.path);
					continue;
				}
				const std::string cacheKey = MakeModelCacheKey(resolved, req.preTransform, req.lightIntensityScale);
				if (m_modelsLUT.contains(cacheKey) || !seen.insert(cacheKey).second)
					continue;
				preload->pending.push_back({resolved, cacheKey, req.preTransform, req.lightIntensityScale});
			}
		}

		if (preload->pending.empty())
			return preload;

		preload->results.resize(preload->pending.size());
		preload->pool = m_jobSystem;
		if (!preload->pool)
		{
			preload->fallbackPool = std::make_unique<JobSystem>();
			preload->pool = preload->fallbackPool.get();
		}

		// Parse and optimize all models in parallel (with nested parallel meshoptimizer).
		AsyncModelPreload* raw = preload.get();
		raw->pool->Dispatch(
			static_cast<uint32_t>(raw->pending.size()),
			[this, raw](const uint32_t index) {
				const AsyncModelPreload::PendingModel& item = raw->pending[index];
				try
				{
					raw->results[index].model = m_importer->ImportModel(item.resolvedPath, item.preTransform, item.lightIntensityScale, raw->pool);
					raw->results[index].ok = true;
				}
				catch (const std::exception& e)
				{
					Logger::Log<WARNING>("Failed to preload model {}: {}", item.resolvedPath, e.what());
				}
			},
			&raw->counter
		);
		return preload;
	}

	void ResourceManager::FinishPreloadModelsAsync(AsyncModelPreloadPtr preload)
	{
		if (!preload || preload->pending.empty())
			return;

		{
			StartupProgressTracker::StageScope stage(
				GetStartupProgress(),
				"Importing 3D models...",
				0.70f,
				0.12f,
				&preload->counter,
				static_cast<uint32_t>(preload->pending.size()),
				"models");
			preload->pool->Wait(preload->counter);
		}
		CacheManager::FlushFileHashCache();

		// Collect all unique textures (sRGB + Linear) across all loaded models and decode in one batch.
		std::vector<TexturePreloadRequest> texRequests;
		for (const auto& res : preload->results)
		{
			if (res.ok)
				CollectModelTextureRequests(res.model, texRequests);
		}
		if (!texRequests.empty())
			PreloadTexturesParallel(texRequests);

		// Upload all meshes and materials on the calling thread in a single GPU upload batch.
		RenderingDevice::UploadBatchScope uploadBatch(m_renderingDevice);
		for (size_t i = 0; i < preload->pending.size(); ++i)
		{
			if (!preload->results[i].ok)
				continue;
			UploadImportedModel(preload->pending[i].cacheKey, preload->pending[i].resolvedPath, preload->results[i].model);
		}
	}

	void ResourceManager::PreloadModelsParallel(const std::span<const ModelPreloadRequest> requests)
	{
		FinishPreloadModelsAsync(StartPreloadModelsAsync(requests));
	}

	ResourceId ResourceManager::LoadTexture(const std::string& path, const uint32_t maxDimension, const bool isSRGB)
	{
		if (path.empty())
			return GetDefaultTexture();

		const std::string texturePath = AssetPath::Resolve(path);

		// Include colorSpace in LUT key to avoid collisions between sRGB and linear versions
		const std::string lutKey = texturePath + (isSRGB ? "|srgb" : "|linear");
		{
			std::shared_lock lock(m_resourceMutex);
			if (const auto it = m_texturesLUT.find(lutKey); it != m_texturesLUT.end())
				return it->second;
		}

		ImportedTexture importedTexture = m_importer->ImportTexture(texturePath, maxDimension,
			isSRGB ? ETextureColorSpace::SRGB : ETextureColorSpace::Linear);

		auto gpuData = std::make_unique<TextureResourceCache>();
		gpuData->channels = static_cast<int32_t>(importedTexture.channels);
		gpuData->size = static_cast<int32_t>(importedTexture.size);
		gpuData->width = static_cast<int32_t>(importedTexture.width);
		gpuData->height = static_cast<int32_t>(importedTexture.height);

		TextureFromDataDescription desc{};
		desc.data = importedTexture.data.data();
		desc.dataSize = importedTexture.size;
		desc.width = importedTexture.width;
		desc.height = importedTexture.height;
		desc.channels = importedTexture.channels;

		// Set format based on compression and color space
		if (importedTexture.isCompressed && importedTexture.format == EImportedTextureFormat::BC7)
		{
			desc.format = importedTexture.isSRGB ? TextureFormat::BC7_SRGB : TextureFormat::BC7_UNORM;
			desc.generateMipmaps = false; // Cannot generate mipmaps for compressed formats via blit
		}
		else
		{
			desc.format = importedTexture.isSRGB ? TextureFormat::R8G8B8A8_SRGB : TextureFormat::R8G8B8A8_UNORM;
			desc.generateMipmaps = true;
		}

		gpuData->textureHandle = m_renderingDevice->CreateTextureFromData(desc);
		gpuData->samplerHandle = m_renderingDevice->GetOrCreateTextureSampler(SamplerDescription{});

		ResourceId textureId = InvalidResourceId;
		{
			std::unique_lock lock(m_resourceMutex);
			if (const auto it = m_texturesLUT.find(lutKey); it != m_texturesLUT.end())
			{
				m_renderingDevice->DestroyTexture(gpuData->textureHandle);
				return it->second;
			}
			textureId = GenerateUniqueResourceId();
			m_textures[textureId] = std::move(gpuData);
			m_texturesLUT[lutKey] = textureId;
		}

		Logger::Log<INFO>("TextureResourceCache created and cached for Texture: {}", texturePath);

		return textureId;
	}

	void ResourceManager::PreloadTexturesParallel(const std::vector<std::string>& paths, const uint32_t maxDimension, const bool isSRGB)
	{
		if (paths.empty())
			return;
		std::vector<TexturePreloadRequest> requests;
		requests.reserve(paths.size());
		for (const auto& path : paths)
			requests.push_back({path, maxDimension, isSRGB});
		PreloadTexturesParallel(requests);
	}

	void ResourceManager::PreloadTexturesParallel(const std::span<const TexturePreloadRequest> requests)
	{
		struct PendingTexture
		{
			std::string path;
			std::string lutKey;
			uint32_t	maxDimension = 2048;
			bool		isSRGB = true;
		};

		std::vector<PendingTexture>		toLoad;
		std::unordered_set<std::string> seen;

		{
			std::shared_lock lock(m_resourceMutex);
			for (const TexturePreloadRequest& req : requests)
			{
				if (req.path.empty())
					continue;

				const std::string resolved = AssetPath::Resolve(req.path);
				const std::string lutKey = resolved + (req.isSRGB ? "|srgb" : "|linear");
				if (m_texturesLUT.contains(lutKey) || !seen.insert(lutKey).second)
					continue;

				toLoad.push_back({resolved, lutKey, req.maxDimension, req.isSRGB});
			}
		}

		if (toLoad.empty())
			return;

		struct DecodedResult
		{
			ImportedTexture texture;
			bool			ok = false;
		};

		std::vector<DecodedResult> results(toLoad.size());
		std::unique_ptr<JobSystem> fallbackPool;
		JobSystem*				   pool = m_jobSystem;
		if (!pool)
		{
			fallbackPool = std::make_unique<JobSystem>();
			pool = fallbackPool.get();
		}

		{
			JobCounter texCounter;
			pool->Dispatch(
				static_cast<uint32_t>(toLoad.size()),
				[this, &toLoad, &results](const uint32_t index) {
					const PendingTexture& req = toLoad[index];
					DecodedResult&		  res = results[index];
					try
					{
						res.texture = m_importer->ImportTexture(req.path, req.maxDimension,
							req.isSRGB ? ETextureColorSpace::SRGB : ETextureColorSpace::Linear);
						res.ok = true;
					}
					catch (const std::exception& e)
					{
						Logger::Log<WARNING>("Failed to preload texture {}: {}", req.path, e.what());
					}
				},
				&texCounter);
			StartupProgressTracker::StageScope stage(
				GetStartupProgress(),
				"Decoding textures...",
				0.82f,
				0.12f,
				&texCounter,
				static_cast<uint32_t>(toLoad.size()),
				"textures");
			pool->Wait(texCounter);
		}
		CacheManager::FlushFileHashCache();

		bool hasAnyDecoded = false;
		for (const auto& item : results)
		{
			if (item.ok)
			{
				hasAnyDecoded = true;
				break;
			}
		}
		if (!hasAnyDecoded)
			return;

		// Vulkan uploads remain confined to the calling thread.
		RenderingDevice::UploadBatchScope uploadBatch(m_renderingDevice);
		for (size_t i = 0; i < toLoad.size(); ++i)
		{
			if (!results[i].ok)
				continue;

			const std::string& lutKey = toLoad[i].lutKey;
			{
				std::shared_lock lock(m_resourceMutex);
				if (m_texturesLUT.contains(lutKey))
					continue;
			}

			const ImportedTexture& tex = results[i].texture;
			auto				   gpuData = std::make_unique<TextureResourceCache>();
			gpuData->channels = static_cast<int32_t>(tex.channels);
			gpuData->size = static_cast<int32_t>(tex.size);
			gpuData->width = static_cast<int32_t>(tex.width);
			gpuData->height = static_cast<int32_t>(tex.height);

			TextureFromDataDescription desc{};
			desc.data = tex.data.data();
			desc.dataSize = tex.size;
			desc.width = tex.width;
			desc.height = tex.height;
			desc.channels = tex.channels;

			if (tex.isCompressed && tex.format == EImportedTextureFormat::BC7)
			{
				desc.format = tex.isSRGB ? TextureFormat::BC7_SRGB : TextureFormat::BC7_UNORM;
				desc.generateMipmaps = false;
			}
			else
			{
				desc.format = tex.isSRGB ? TextureFormat::R8G8B8A8_SRGB : TextureFormat::R8G8B8A8_UNORM;
				desc.generateMipmaps = true;
			}

			gpuData->textureHandle = m_renderingDevice->CreateTextureFromData(desc);
			gpuData->samplerHandle = m_renderingDevice->GetOrCreateTextureSampler(SamplerDescription{});

			std::unique_lock lock(m_resourceMutex);
			if (m_texturesLUT.contains(lutKey))
			{
				m_renderingDevice->DestroyTexture(gpuData->textureHandle);
				continue;
			}
			const auto textureId = GenerateUniqueResourceId();
			m_textures[textureId] = std::move(gpuData);
			m_texturesLUT[lutKey] = textureId;
		}
	}

	void ResourceManager::PreloadShadersParallel(const std::span<const std::string_view> paths)
	{
		std::vector<std::string>		toLoad;
		std::unordered_set<std::string> seen;

		{
			std::shared_lock lock(m_resourceMutex);
			for (const std::string_view path : paths)
			{
				if (path.empty())
					continue;
				const std::string resolved = AssetPath::Resolve(path);
				if (m_shadersLUT.contains(resolved) || !seen.insert(resolved).second)
					continue;
				toLoad.push_back(resolved);
			}
		}

		if (toLoad.empty())
			return;

		struct ShaderResult
		{
			ImportedShader shader;
			bool		   ok = false;
		};

		std::vector<ShaderResult>  results(toLoad.size());
		std::unique_ptr<JobSystem> fallbackPool;
		JobSystem*				   pool = m_jobSystem;
		if (!pool)
		{
			fallbackPool = std::make_unique<JobSystem>();
			pool = fallbackPool.get();
		}

		{
			JobCounter shaderCounter;
			pool->Dispatch(
				static_cast<uint32_t>(toLoad.size()),
				[this, &toLoad, &results](const uint32_t index) {
					try
					{
						results[index].shader = m_importer->ImportShader(toLoad[index]);
						results[index].ok = true;
					}
					catch (const std::exception& e)
					{
						Logger::Log<WARNING>("Failed to preload shader {}: {}", toLoad[index], e.what());
					}
				},
				&shaderCounter);
			StartupProgressTracker::StageScope stage(
				GetStartupProgress(),
				"Compiling shaders...",
				0.00f,
				0.35f,
				&shaderCounter,
				static_cast<uint32_t>(toLoad.size()),
				"shaders");
			pool->Wait(shaderCounter);
		}
		CacheManager::FlushFileHashCache();

		for (size_t i = 0; i < toLoad.size(); ++i)
		{
			if (!results[i].ok)
				continue;

			const std::string& resolvedPath = toLoad[i];
			{
				std::shared_lock lock(m_resourceMutex);
				if (m_shadersLUT.contains(resolvedPath))
					continue;
			}

			auto gpuData = std::make_unique<ShaderResourceCache>();
			gpuData->name = std::filesystem::path(resolvedPath).filename().string();
			gpuData->type = results[i].shader.type;
			gpuData->module = m_renderingDevice->CreateShader({gpuData->name, results[i].shader.type, std::move(results[i].shader.spirv)});

			std::unique_lock lock(m_resourceMutex);
			if (m_shadersLUT.contains(resolvedPath))
			{
				m_renderingDevice->DestroyShader(gpuData->module);
				continue;
			}
			const ResourceId shaderId = GenerateUniqueResourceId();
			m_shaders[shaderId] = std::move(gpuData);
			m_shadersLUT[resolvedPath] = shaderId;
		}
	}

	ResourceId ResourceManager::LoadShader(const std::string& path)
	{
		const std::string resolvedPath = AssetPath::Resolve(path);
		{
			std::shared_lock lock(m_resourceMutex);
			if (const auto it = m_shadersLUT.find(resolvedPath); it != m_shadersLUT.end())
				return it->second;
		}

		ImportedShader importedShader = m_importer->ImportShader(resolvedPath);

		auto gpuData = std::make_unique<ShaderResourceCache>();
		gpuData->name = std::filesystem::path(resolvedPath).filename().string();
		gpuData->type = importedShader.type;
		gpuData->module = m_renderingDevice->CreateShader({gpuData->name, importedShader.type, std::move(importedShader.spirv)});

		ResourceId shaderId = InvalidResourceId;
		{
			std::unique_lock lock(m_resourceMutex);
			if (const auto it = m_shadersLUT.find(resolvedPath); it != m_shadersLUT.end())
			{
				m_renderingDevice->DestroyShader(gpuData->module);
				return it->second;
			}
			shaderId = GenerateUniqueResourceId();
			m_shaders[shaderId] = std::move(gpuData);
			m_shadersLUT[resolvedPath] = shaderId;
		}

		Logger::Log<INFO>("ShaderResourceCache created and cached for Shader: {}", resolvedPath);

		return shaderId;
	}

	void ResourceManager::BeginPipelineBatch()
	{
		std::unique_lock lock(m_resourceMutex);
		++m_pipelineBatchDepth;
	}

	void ResourceManager::EndPipelineBatch()
	{
		std::vector<ResourceId>					  pendingGraphicsIds;
		std::vector<PipelineDescription>		  pendingGraphics;
		std::vector<ResourceId>					  pendingComputeIds;
		std::vector<ComputePipelineCreateRequest> pendingCompute;

		{
			std::unique_lock lock(m_resourceMutex);
			if (m_pipelineBatchDepth == 0)
				return;
			if (--m_pipelineBatchDepth > 0)
				return;

			pendingGraphicsIds = std::move(m_pendingGraphicsPipelineIds);
			pendingGraphics = std::move(m_pendingGraphicsPipelines);
			pendingComputeIds = std::move(m_pendingComputePipelineIds);
			pendingCompute = std::move(m_pendingComputePipelines);
			m_pendingGraphicsPipelineIds.clear();
			m_pendingGraphicsPipelines.clear();
			m_pendingComputePipelineIds.clear();
			m_pendingComputePipelines.clear();
		}

		if (!m_renderingDevice)
			return;

		bool		   createdAny = false;
		const uint32_t totalPipelines = static_cast<uint32_t>(pendingGraphics.size() + pendingCompute.size());
		JobCounter	   pipelineCounter(totalPipelines);
		{
			StartupProgressTracker::StageScope stage(
				GetStartupProgress(),
				"Creating Vulkan pipelines...",
				0.35f,
				0.20f,
				totalPipelines > 0u ? &pipelineCounter : nullptr,
				totalPipelines,
				"pipelines");

			if (!pendingGraphics.empty())
			{
				const std::vector<Handle> handles = m_renderingDevice->CreatePipelinesBatch(pendingGraphics, m_jobSystem, &pipelineCounter);
				std::unique_lock		  lock(m_resourceMutex);
				for (size_t i = 0; i < handles.size(); ++i)
				{
					const ResourceId id = pendingGraphicsIds[i];
					if (id < m_pipelines.size() && m_pipelines[static_cast<size_t>(id)])
						m_pipelines[static_cast<size_t>(id)]->pipeline = handles[i];
				}
				Logger::Log<INFO>("Batched creation of {} graphics pipelines", handles.size());
				createdAny = true;
			}

			if (!pendingCompute.empty())
			{
				const std::vector<Handle> handles = m_renderingDevice->CreateComputePipelinesBatch(pendingCompute, m_jobSystem, &pipelineCounter);
				std::unique_lock		  lock(m_resourceMutex);
				for (size_t i = 0; i < handles.size(); ++i)
				{
					const ResourceId id = pendingComputeIds[i];
					if (id < m_pipelines.size() && m_pipelines[static_cast<size_t>(id)])
						m_pipelines[static_cast<size_t>(id)]->pipeline = handles[i];
				}
				Logger::Log<INFO>("Batched creation of {} compute pipelines", handles.size());
				createdAny = true;
			}
		}

		if (createdAny)
			m_renderingDevice->SavePipelineCache();
	}

	ResourceId ResourceManager::CreatePipeline(const std::string& name, const std::function<void(PipelineBlueprint*)>& callback)
	{
		{
			std::shared_lock lock(m_resourceMutex);
			if (const auto it = m_pipelinesLUT.find(name); it != m_pipelinesLUT.end())
				return it->second;
		}

		PipelineBlueprint blueprint;
		callback(&blueprint);

		PipelineDescription desc{};
		desc.vertexLayout = blueprint.GetVertexLayout();
		desc.layoutName = blueprint.GetPipelineLayout();
		desc.depthTest = blueprint.GetDepthTest();
		desc.depthWrite = blueprint.GetDepthWrite();
		desc.blendEnable = blueprint.GetBlendEnable();
		desc.alphaToCoverage = blueprint.GetAlphaToCoverage();
		desc.wireframe = blueprint.GetWireframe();
		desc.cullMode = blueprint.GetCullMode();
		desc.useMsaa = blueprint.GetUseMsaa();
		desc.colorFormat = blueprint.GetColorFormat();
		desc.depthFormat = blueprint.GetDepthFormat();
		desc.colorFormats = blueprint.GetColorFormats();
		desc.topology = blueprint.GetTopology();
		desc.patchControlPoints = blueprint.GetPatchControlPoints();
		desc.shaders.reserve(blueprint.GetShaders().size());
		for (const auto& shaderId : blueprint.GetShaders())
			desc.shaders.push_back(GetShaderData(shaderId)->module);

		auto cache = std::make_unique<PipelineResourceCache>();
		cache->name = name;
		cache->layoutName = desc.layoutName;
		cache->pipelineLayout = m_renderingDevice->GetPipelineLayoutHandle(desc.layoutName);
		cache->bindingKind = ClassifyPipelineLayoutBindingKind(desc.layoutName);

		{
			std::unique_lock lock(m_resourceMutex);
			if (const auto it = m_pipelinesLUT.find(name); it != m_pipelinesLUT.end())
				return it->second;
			if (m_pipelineBatchDepth > 0)
			{
				const ResourceId pipelineId = GenerateUniqueResourceId();
				StoreDense(m_pipelines, pipelineId, std::move(cache));
				m_pipelinesLUT[name] = pipelineId;
				m_pendingGraphicsPipelineIds.push_back(pipelineId);
				m_pendingGraphicsPipelines.push_back(std::move(desc));
				return pipelineId;
			}
		}

		cache->pipeline = m_renderingDevice->CreatePipeline(desc);

		ResourceId pipelineId = InvalidResourceId;
		{
			std::unique_lock lock(m_resourceMutex);
			if (const auto it = m_pipelinesLUT.find(name); it != m_pipelinesLUT.end())
			{
				m_renderingDevice->DestroyPipeline(cache->pipeline);
				return it->second;
			}
			pipelineId = GenerateUniqueResourceId();
			StoreDense(m_pipelines, pipelineId, std::move(cache));
			m_pipelinesLUT[name] = pipelineId;
		}

		Logger::Log<INFO>("PipelineResourceCache created and cached for Pipeline: {}", name);

		return pipelineId;
	}

	ResourceId ResourceManager::CreateComputePipeline(const std::string& name, const ResourceId shaderId, const std::string& layoutName)
	{
		{
			std::shared_lock lock(m_resourceMutex);
			if (const auto it = m_pipelinesLUT.find(name); it != m_pipelinesLUT.end())
				return it->second;
		}

		auto cache = std::make_unique<PipelineResourceCache>();
		cache->name = name;
		cache->layoutName = layoutName;
		cache->pipelineLayout = m_renderingDevice->GetPipelineLayoutHandle(layoutName);
		cache->bindingKind = ClassifyPipelineLayoutBindingKind(layoutName);
		const Handle shaderModule = GetShaderData(shaderId)->module;

		{
			std::unique_lock lock(m_resourceMutex);
			if (const auto it = m_pipelinesLUT.find(name); it != m_pipelinesLUT.end())
				return it->second;
			if (m_pipelineBatchDepth > 0)
			{
				const ResourceId pipelineId = GenerateUniqueResourceId();
				StoreDense(m_pipelines, pipelineId, std::move(cache));
				m_pipelinesLUT[name] = pipelineId;
				m_pendingComputePipelineIds.push_back(pipelineId);
				m_pendingComputePipelines.push_back(ComputePipelineCreateRequest{shaderModule, layoutName});
				return pipelineId;
			}
		}

		cache->pipeline = m_renderingDevice->CreateComputePipeline(shaderModule, layoutName);

		ResourceId pipelineId = InvalidResourceId;
		{
			std::unique_lock lock(m_resourceMutex);
			if (const auto it = m_pipelinesLUT.find(name); it != m_pipelinesLUT.end())
			{
				m_renderingDevice->DestroyPipeline(cache->pipeline);
				return it->second;
			}
			pipelineId = GenerateUniqueResourceId();
			StoreDense(m_pipelines, pipelineId, std::move(cache));
			m_pipelinesLUT[name] = pipelineId;
		}

		Logger::Log<INFO>("Compute PipelineResourceCache created and cached for Pipeline: {}", name);
		return pipelineId;
	}

	ResourceManager::ReadView::ReadView(const ResourceManager& manager) noexcept
		: m_manager(manager), m_lock(manager.m_resourceMutex)
	{
	}

	const MeshResourceCache* ResourceManager::ReadView::FindMesh(const ResourceId id) const noexcept
	{
		if (id == InvalidResourceId || id >= m_manager.m_meshes.size())
			return nullptr;
		return m_manager.m_meshes[static_cast<size_t>(id)].get();
	}

	const MaterialResourceCache* ResourceManager::ReadView::FindMaterial(const ResourceId id) const noexcept
	{
		if (id == InvalidResourceId || id >= m_manager.m_materials.size())
			return nullptr;
		return m_manager.m_materials[static_cast<size_t>(id)].get();
	}

	const PipelineResourceCache* ResourceManager::ReadView::FindPipeline(const ResourceId id) const noexcept
	{
		if (id == InvalidResourceId || id >= m_manager.m_pipelines.size())
			return nullptr;
		return m_manager.m_pipelines[static_cast<size_t>(id)].get();
	}

	const PipelineResourceCache* ResourceManager::ReadView::FindPipeline(const std::string_view name) const noexcept
	{
		const auto lutIt = m_manager.m_pipelinesLUT.find(name);
		if (lutIt == m_manager.m_pipelinesLUT.end())
			return nullptr;
		return FindPipeline(lutIt->second);
	}

	MeshResourceCache* ResourceManager::GetMeshData(const ResourceId id) const
	{
		std::shared_lock lock(m_resourceMutex);
		if (id == InvalidResourceId || id >= m_meshes.size() || !m_meshes[static_cast<size_t>(id)])
			throw std::runtime_error("No MeshResourceCache for ResourceId: " + std::to_string(id));
		return m_meshes[static_cast<size_t>(id)].get();
	}

	TextureResourceCache* ResourceManager::GetTextureData(const ResourceId id) const
	{
		std::shared_lock lock(m_resourceMutex);
		const auto		 it = m_textures.find(id);
		if (it == m_textures.end())
			throw std::runtime_error("No TextureResourceCache for ResourceId: " + std::to_string(id));
		return it->second.get();
	}

	MaterialResourceCache* ResourceManager::GetMaterialData(const ResourceId id) const
	{
		std::shared_lock lock(m_resourceMutex);
		if (id == InvalidResourceId || id >= m_materials.size() || !m_materials[static_cast<size_t>(id)])
			throw std::runtime_error("No MaterialResourceCache for ResourceId: " + std::to_string(id));
		return m_materials[static_cast<size_t>(id)].get();
	}

	const ModelResource* ResourceManager::GetModelData(const ResourceId id) const
	{
		std::shared_lock lock(m_resourceMutex);
		const auto		 it = m_models.find(id);
		if (it == m_models.end())
			throw std::runtime_error("No ModelResource for ResourceId: " + std::to_string(id));
		return &it->second;
	}

	ShaderResourceCache* ResourceManager::GetShaderData(const ResourceId id) const
	{
		std::shared_lock lock(m_resourceMutex);
		const auto		 it = m_shaders.find(id);
		if (it == m_shaders.end())
			throw std::runtime_error("No ShaderResourceCache for ResourceId: " + std::to_string(id));
		return it->second.get();
	}

	PipelineResourceCache* ResourceManager::GetPipelineData(const ResourceId id) const
	{
		std::shared_lock lock(m_resourceMutex);
		if (id == InvalidResourceId || id >= m_pipelines.size() || !m_pipelines[static_cast<size_t>(id)])
			throw std::runtime_error("No PipelineResourceCache for ResourceId: " + std::to_string(id));
		return m_pipelines[static_cast<size_t>(id)].get();
	}

	PipelineResourceCache* ResourceManager::GetPipelineData(const std::string_view name) const
	{
		std::shared_lock lock(m_resourceMutex);
		const auto		 lutIt = m_pipelinesLUT.find(name);
		if (lutIt == m_pipelinesLUT.end() || lutIt->second >= m_pipelines.size() || !m_pipelines[static_cast<size_t>(lutIt->second)])
			throw std::runtime_error("No PipelineResourceCache for name: " + std::string(name));
		return m_pipelines[static_cast<size_t>(lutIt->second)].get();
	}

	ResourceId ResourceManager::RegisterMeshCacheForTest(const MeshResourceCache& cache)
	{
		std::unique_lock lock(m_resourceMutex);
		const ResourceId id = GenerateUniqueResourceId();
		StoreDense(m_meshes, id, std::make_unique<MeshResourceCache>(cache));
		return id;
	}

	ResourceId ResourceManager::RegisterMaterialCacheForTest(const MaterialResourceCache& cache)
	{
		std::unique_lock lock(m_resourceMutex);
		const ResourceId id = GenerateUniqueResourceId();
		StoreDense(m_materials, id, std::make_unique<MaterialResourceCache>(cache));
		++m_materialCount;
		return id;
	}

	ResourceId ResourceManager::RegisterPipelineCacheForTest(const PipelineResourceCache& cache)
	{
		std::unique_lock lock(m_resourceMutex);
		if (const auto it = m_pipelinesLUT.find(cache.name); it != m_pipelinesLUT.end())
		{
			auto copy = std::make_unique<PipelineResourceCache>(cache);
			if (!copy->layoutName.empty())
				copy->bindingKind = ClassifyPipelineLayoutBindingKind(copy->layoutName);
			StoreDense(m_pipelines, it->second, std::move(copy));
			return it->second;
		}
		const ResourceId id = GenerateUniqueResourceId();
		auto			 copy = std::make_unique<PipelineResourceCache>(cache);
		if (!copy->layoutName.empty())
			copy->bindingKind = ClassifyPipelineLayoutBindingKind(copy->layoutName);
		m_pipelinesLUT[copy->name] = id;
		StoreDense(m_pipelines, id, std::move(copy));
		return id;
	}
}
