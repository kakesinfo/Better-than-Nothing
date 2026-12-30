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

#include "Renderer/System/RenderSystem.hpp"

#include <Common/Metrics.hpp>
#include <Common/RenderSettings.hpp>
#include <Data/Graphics/DynamicUniformData.hpp>
#include <Math/Frustum.hpp>
#include <Renderer/WaterTransparentRouting.hpp>
#include <ResourceManager/ResourceManager.hpp>
#include <ResourceManager/ResourceManager_Types.hpp>
#include <Scene/Scene.hpp>
#include <Scene/SceneObject_Components.hpp>

#include <algorithm>
#include <cmath>
#include <cstring>

namespace BetterThanNothing
{
	float RenderSystem::ComputeTessellationFactor(const float distance, const float minDistance, const float maxDistance, const float maxFactor) noexcept
	{
		const float clampedMax = std::max(maxFactor, 1.0f);
		if (clampedMax <= 1.0f)
			return 1.0f;
		const float minD = std::max(minDistance, 0.0f);
		const float maxD = std::max(maxDistance, minD + 1.0f);
		const float t = std::clamp((distance - minD) / (maxD - minD), 0.0f, 1.0f);
		const float s = t * t * (3.0f - 2.0f * t);
		float		falloff = 1.0f - s;
		falloff *= falloff;
		return 1.0f + (clampedMax - 1.0f) * falloff;
	}

	uint32_t RenderSystem::EstimateTessellatedTriangles(const uint32_t baseTriangles, const float tessFactor) noexcept
	{
		const float f = std::max(tessFactor, 1.0f);
		return static_cast<uint32_t>(std::lround(static_cast<double>(baseTriangles) * static_cast<double>(f) * static_cast<double>(f)));
	}

	uint32_t RenderSystem::CompareCpuVsGpuVisibility(const std::span<const uint8_t> cpuVisible, const std::span<const uint32_t> gpuVisible, const bool hiZEnabled) noexcept
	{
		const size_t count = std::min(cpuVisible.size(), gpuVisible.size());
		uint32_t	 mismatches = 0u;
		for (size_t i = 0; i < count; ++i)
		{
			const bool cpuVis = (cpuVisible[i] != 0u);
			const bool gpuVis = (gpuVisible[i] != 0u);
			// When Hi-Z is enabled, GPU may legitimately hide objects that pass
			// CPU frustum culling (occlusion). Only flag GPU-visible when CPU culled.
			if (hiZEnabled)
			{
				if (!cpuVis && gpuVis)
					++mismatches;
			}
			else
			{
				if (cpuVis != gpuVis)
					++mismatches;
			}
		}
		return mismatches;
	}

	bool RenderSystem::ConsumeGpuObjectsDirty()
	{
		const bool dirty = m_gpuObjectsDirty;
		m_gpuObjectsDirty = false;
		return dirty;
	}

	RenderSystem::RenderSystem(ResourceManager* resourceManager) : m_resourceManager(resourceManager)
	{
		m_opaqueDrawStream = std::make_unique<DrawStream>();
		m_transparentDrawStream = std::make_unique<DrawStream>();
		m_transparentBeforeWaterDrawStream = std::make_unique<DrawStream>();
		m_waterDrawStream = std::make_unique<DrawStream>();
		m_underwaterDrawStream = std::make_unique<DrawStream>();
		m_waterReflectionDrawStream = std::make_unique<DrawStream>();
		m_waterReflectionTransparentDrawStream = std::make_unique<DrawStream>();
		m_waterRefractionDrawStream = std::make_unique<DrawStream>();
		m_waterRefractionTransparentDrawStream = std::make_unique<DrawStream>();
		m_waterFoamDrawStream = std::make_unique<DrawStream>();
	}

	void RenderSystem::CollectTlasInstances(Scene& scene)
	{
		ExtractRenderFrameSnapshot(scene, RenderSettings::Get(), 1.0f / 60.0f, 0u, m_snapshotScratch);
		CollectTlasInstances(m_snapshotScratch);
	}

	void RenderSystem::CollectTlasInstances(const RenderFrameSnapshot& snapshot)
	{
		const auto& settings = RenderSettings::Get();
		m_tlasInstancesScratch.clear();

		const bool useTess = settings.tessellationSupported && settings.enableTessellation;

		for (const RenderableSnapshot& item : snapshot.renderables)
		{
			if (item.meshId == InvalidResourceId)
				continue;

			const bool isGrass = HasRenderableFlag(item.flags, RenderableFlags::GrassChunk);
			const bool isWater = HasRenderableFlag(item.flags, RenderableFlags::WaterChunk);
			if (!ShouldIncludeInAccelerationStructure(isGrass) || isWater)
				continue;

			// When hardware tessellation displaces the terrain away from the coarse 8x8
			// base mesh, the undisplaced BLAS hovers above concave valleys/shorelines and
			// causes RT shadow and RTAO self-intersection blotches.
			if (useTess && HasRenderableFlag(item.flags, RenderableFlags::TerrainChunk))
				continue;

			if (item.materialId != InvalidResourceId)
			{
				const MaterialResourceCache* material = m_resourceManager->GetMaterialData(item.materialId);
				if (material && material->alphaMode == EAlphaMode::Blend)
					continue;
			}

			const MeshResourceCache* meshData = m_resourceManager->GetMeshData(item.meshId);
			if (!meshData || !meshData->vertexBuffer.IsValid() || !meshData->indexBuffer.IsValid() || meshData->indexCount == 0)
				continue;

			// Skip very heavy meshes (e.g. the 19.5M-triangle merged candle mesh): building
			// and storing their BLAS dominates the RT cost without visible benefit.
			if (settings.excludeHeavyMeshesFromRT && meshData->indexCount / 3u > static_cast<uint32_t>(std::max(settings.rtHeavyMeshTriangleThreshold, 0)))
				continue;

			m_tlasInstancesScratch.push_back(TlasInstanceInput{item.meshId, item.worldMatrix});
		}
	}

	void RenderSystem::BuildDrawStreams(Scene& scene, const RenderViewContext& context)
	{
		ExtractRenderFrameSnapshot(scene, RenderSettings::Get(), 1.0f / 60.0f, 0u, m_snapshotScratch);
		BuildDrawStreams(m_snapshotScratch, context);
	}

	void RenderSystem::BuildDrawStreams(const RenderFrameSnapshot& snapshot, const RenderViewContext& context)
	{
		const auto& settings = RenderSettings::Get();

		const Frustum mainFrustum = Frustum::FromViewProjection(context.mainViewProj);
		const Frustum waterReflectionFrustum = Frustum::FromViewProjection(context.reflectionViewProj);

		const auto estimatedCount = static_cast<uint32_t>(snapshot.renderables.size());
		m_opaqueDrawStream->Reset(estimatedCount);
		m_transparentDrawStream->Reset(estimatedCount / 4);
		m_transparentBeforeWaterDrawStream->Reset(estimatedCount / 4);
		m_waterDrawStream->Reset(estimatedCount / 8);
		m_underwaterDrawStream->Reset(estimatedCount / 8);
		m_waterReflectionDrawStream->Reset(estimatedCount);
		m_waterReflectionTransparentDrawStream->Reset(estimatedCount / 4);
		m_waterRefractionDrawStream->Reset(estimatedCount);
		m_waterRefractionTransparentDrawStream->Reset(estimatedCount / 4);
		m_waterFoamDrawStream->Reset(estimatedCount / 8);

		const bool useGpuCull = settings.enableGPUCulling;
		m_gpuObjects.clear();
		m_cpuFrustumVisible.clear();
		m_cpuFrustumCulledOpaque = 0u;

		if (useGpuCull)
		{
			m_gpuObjects.reserve(estimatedCount);
			if (settings.validateGPUCulling)
				m_cpuFrustumVisible.reserve(estimatedCount);
		}

		const bool useTess = settings.tessellationSupported && settings.enableTessellation;
		uint32_t   tessBaseTriangles = 0u;
		uint32_t   tessSubdividedTriangles = 0u;
		uint32_t   tessTerrainChunks = 0u;
		uint32_t   tessWaterChunks = 0u;

		for (const RenderableSnapshot& item : snapshot.renderables)
		{
			if (item.meshId == InvalidResourceId)
				continue;

			const MeshResourceCache* meshData = m_resourceManager->GetMeshData(item.meshId);
			if (!meshData)
				continue;

			// Hybrid culling mode (CPU frustum + GPU Hi-Z occlusion):
			const bool inMainView = mainFrustum.IntersectsLocalAABB(meshData->boundsMin, meshData->boundsMax, item.worldMatrix);
			const bool inReflectionView = context.reflectionEnabled &&
										  waterReflectionFrustum.IntersectsLocalAABB(meshData->boundsMin, meshData->boundsMax, item.worldMatrix);

			if (!inMainView && !inReflectionView)
			{
				if (useGpuCull)
					++m_cpuFrustumCulledOpaque;
				else
					Metrics::AddCulledDrawCall();
				continue;
			}

			if (HasRenderableFlag(item.flags, RenderableFlags::WaterChunk))
			{
				if (!inMainView)
					continue;
				const PipelineResourceCache* waterPipe = m_resourceManager->GetPipelineData(useTess ? "Water::SurfaceTess" : "Water::Surface");
				if (!waterPipe)
					continue;
				const Vector3  worldCenter = (meshData->boundsMin + meshData->boundsMax) * 0.5f;
				const float	   distToCam = Vector3::Distance(context.cameraPosition, item.worldMatrix.TransformPoint(worldCenter));
				const uint32_t baseTris = meshData->indexCount / 3u;
				const float	   tessFactor = useTess ? ComputeTessellationFactor(distToCam, settings.tessMinDistance, settings.tessMaxDistance, settings.waterTessMaxFactor) : 1.0f;
				tessBaseTriangles += baseTris;
				tessSubdividedTriangles += EstimateTessellatedTriangles(baseTris, tessFactor);
				++tessWaterChunks;

				DrawPacket packet{};
				packet.pipeline = waterPipe->pipeline;
				packet.pipelineLayoutName = waterPipe->layoutName;
				packet.vertexBuffer = meshData->vertexBuffer;
				packet.indexBuffer = meshData->indexBuffer;
				packet.indexCount = meshData->indexCount;
				packet.descriptorSets[0] = context.globalDescriptorSet;
				packet.descriptorSets[1] = context.waterDescriptorSet;
				packet.descriptorSetCount = 2;
				packet.SetPushConstant(DynamicUniformData{item.worldMatrix, item.prevWorldMatrix}, ShaderStageFlags::Vertex);
				packet.distanceToCamera = Vector3::Distance2(context.cameraPosition, item.worldMatrix.GetTranslation());
				m_waterDrawStream->Draw(packet);
				const PipelineResourceCache* underwaterPipe = m_resourceManager->GetPipelineData(useTess ? "Water::UnderwaterTess" : "Water::Underwater");
				if (underwaterPipe)
				{
					DrawPacket underwaterPacket = packet;
					underwaterPacket.pipeline = underwaterPipe->pipeline;
					underwaterPacket.pipelineLayoutName = underwaterPipe->layoutName;
					m_underwaterDrawStream->Draw(underwaterPacket);
				}
				const PipelineResourceCache* foamPipe = m_resourceManager->GetPipelineData(useTess ? "Water::FoamTess" : "Water::Foam");
				if (foamPipe)
				{
					DrawPacket foamPacket = packet;
					foamPacket.pipeline = foamPipe->pipeline;
					foamPacket.pipelineLayoutName = foamPipe->layoutName;
					m_waterFoamDrawStream->Draw(foamPacket);
				}
				continue;
			}

			if (HasRenderableFlag(item.flags, RenderableFlags::GrassChunk))
			{
				if (!settings.enableProceduralGrass)
					continue;
				const PipelineResourceCache* grassPipe = m_resourceManager->GetPipelineData("GBuffer::Grass");
				DrawPacket					 packet{};
				packet.pipeline = grassPipe->pipeline;
				packet.pipelineLayoutName = grassPipe->layoutName;
				packet.vertexBuffer = meshData->vertexBuffer;
				packet.indexBuffer = meshData->indexBuffer;
				packet.indexCount = meshData->indexCount;
				packet.descriptorSets[0] = context.globalDescriptorSet;
				packet.descriptorSetCount = 1;
				packet.SetPushConstant(DynamicUniformData{item.worldMatrix, item.prevWorldMatrix}, ShaderStageFlags::Vertex);
				packet.distanceToCamera = Vector3::Distance2(context.cameraPosition, item.worldMatrix.GetTranslation());
				if (inMainView)
				{
					if (useGpuCull && m_gpuObjects.size() < MAX_GPU_CULL_OBJECTS)
					{
						const uint32_t objId = static_cast<uint32_t>(m_gpuObjects.size());
						uint32_t	   viewMask = GpuCullViewBits::Main;
						if (context.reflectionEnabled)
							viewMask |= GpuCullViewBits::WaterReflection;
						if (context.refractionEnabled)
							viewMask |= GpuCullViewBits::WaterRefraction;
						GpuCullObjectData gpuObj{};
						gpuObj.worldMatrix = item.worldMatrix;
						gpuObj.boundsMin = Vector4(meshData->boundsMin.GetX(), meshData->boundsMin.GetY(), meshData->boundsMin.GetZ(), 0.0f);
						gpuObj.boundsMax = Vector4(meshData->boundsMax.GetX(), meshData->boundsMax.GetY(), meshData->boundsMax.GetZ(), 0.0f);
						gpuObj.objectId = objId;
						gpuObj.indexCount = meshData->indexCount;
						gpuObj.viewMask = viewMask;
						m_gpuObjects.push_back(gpuObj);
						if (settings.validateGPUCulling)
							m_cpuFrustumVisible.push_back(1u);
						packet.indirectCommandIndex = objId;
					}
					m_opaqueDrawStream->Draw(packet);
				}
				else if (useGpuCull)
				{
					++m_cpuFrustumCulledOpaque;
				}
				if (inReflectionView)
				{
					DrawPacket reflectionPacket = packet;
					reflectionPacket.indirectCommandIndex = UINT32_MAX;
					reflectionPacket.descriptorSets[0] = context.reflectionGlobalDescriptorSet;
					reflectionPacket.distanceToCamera = Vector3::Distance2(context.reflectionCameraPosition, item.worldMatrix.GetTranslation());
					m_waterReflectionDrawStream->Draw(reflectionPacket);
				}
				if (inMainView && context.refractionEnabled)
				{
					DrawPacket refractionPacket = packet;
					refractionPacket.indirectCommandIndex = UINT32_MAX;
					refractionPacket.descriptorSets[0] = context.refractionGlobalDescriptorSet;
					m_waterRefractionDrawStream->Draw(refractionPacket);
				}
				continue;
			}

			// Resolve Material (cached lazy fallback if entity only set textureId).
			ResourceId materialId = item.materialId;
			if (materialId == InvalidResourceId)
			{
				MaterialCreateInfo fallbackMat{};
				fallbackMat.diffuseTextureId = item.textureId;
				materialId = m_resourceManager->CreateMaterial(fallbackMat);
			}

			const MaterialResourceCache* material = m_resourceManager->GetMaterialData(materialId);
			const bool					 isTerrainChunk = HasRenderableFlag(item.flags, RenderableFlags::TerrainChunk);
			const std::string			 pipelineKey = (isTerrainChunk && useTess) ? std::string("GBuffer::TerrainTess") : material->pipelineName;
			const PipelineResourceCache* pipeline = m_resourceManager->GetPipelineData(pipelineKey);

			if (isTerrainChunk && inMainView)
			{
				const Vector3  worldCenter = (meshData->boundsMin + meshData->boundsMax) * 0.5f;
				const float	   distToCam = Vector3::Distance(context.cameraPosition, item.worldMatrix.TransformPoint(worldCenter));
				const uint32_t baseTris = meshData->indexCount / 3u;
				const float	   tessFactor = useTess ? ComputeTessellationFactor(distToCam, settings.tessMinDistance, settings.tessMaxDistance, settings.tessMaxFactor) : 1.0f;
				tessBaseTriangles += baseTris;
				tessSubdividedTriangles += EstimateTessellatedTriangles(baseTris, tessFactor);
				++tessTerrainChunks;
			}

			const float distance = Vector3::Distance2(context.cameraPosition, item.worldMatrix.GetTranslation());
			const bool	isTransparent = (material->alphaMode == EAlphaMode::Blend);

			DrawPacket packet{};
			packet.pipeline = pipeline->pipeline;
			packet.pipelineLayoutName = pipeline->layoutName;
			packet.vertexBuffer = meshData->vertexBuffer;
			packet.indexBuffer = meshData->indexBuffer;
			packet.indexCount = meshData->indexCount;
			packet.descriptorSets[0] = context.globalDescriptorSet;
			packet.descriptorSets[1] = material->descriptorSetHandle;
			if (pipeline->layoutName == "GBuffer::Terrain")
			{
				packet.descriptorSetCount = 2;
			}
			else if (pipeline->layoutName == "Forward::PBR")
			{
				packet.descriptorSets[2] = context.pointLightDescriptorSet;
				packet.descriptorSets[3] = context.forwardIblDescriptorSet;
				packet.descriptorSetCount = 4;
			}
			else
			{
				packet.descriptorSets[2] = context.pointLightDescriptorSet;
				packet.descriptorSetCount = 3;
			}
			packet.SetPushConstant(DynamicUniformData{item.worldMatrix, item.prevWorldMatrix}, ShaderStageFlags::Vertex);
			packet.distanceToCamera = distance;
			packet.sortBackToFront = isTransparent;

			if (isTransparent)
			{
				if (inMainView)
				{
					const WaterBoundsY bounds = ComputeWorldBoundsY(meshData->boundsMin, meshData->boundsMax, item.worldMatrix);
					const bool		   cameraAboveWater = context.waterCameraCoverage < 0.5f;
					if (ShouldRenderTransparentBeforeWater(bounds, cameraAboveWater, settings.waterLevel))
						m_transparentBeforeWaterDrawStream->Draw(packet);
					else
						m_transparentDrawStream->Draw(packet);
				}
				if (inReflectionView)
				{
					DrawPacket reflectionPacket = packet;
					reflectionPacket.descriptorSets[0] = context.reflectionGlobalDescriptorSet;
					reflectionPacket.distanceToCamera = Vector3::Distance2(context.reflectionCameraPosition, item.worldMatrix.GetTranslation());
					reflectionPacket.sortBackToFront = true;
					m_waterReflectionTransparentDrawStream->Draw(reflectionPacket);
				}
				if (inMainView && context.refractionEnabled)
				{
					DrawPacket refractionPacket = packet;
					refractionPacket.descriptorSets[0] = context.refractionGlobalDescriptorSet;
					refractionPacket.sortBackToFront = true;
					m_waterRefractionTransparentDrawStream->Draw(refractionPacket);
				}
			}
			else
			{
				if (inMainView)
				{
					if (useGpuCull && m_gpuObjects.size() < MAX_GPU_CULL_OBJECTS)
					{
						const uint32_t objId = static_cast<uint32_t>(m_gpuObjects.size());
						uint32_t	   viewMask = GpuCullViewBits::Main;
						if (context.reflectionEnabled)
							viewMask |= GpuCullViewBits::WaterReflection;
						if (context.refractionEnabled)
							viewMask |= GpuCullViewBits::WaterRefraction;
						GpuCullObjectData gpuObj{};
						gpuObj.worldMatrix = item.worldMatrix;
						gpuObj.boundsMin = Vector4(meshData->boundsMin.GetX(), meshData->boundsMin.GetY(), meshData->boundsMin.GetZ(), 0.0f);
						gpuObj.boundsMax = Vector4(meshData->boundsMax.GetX(), meshData->boundsMax.GetY(), meshData->boundsMax.GetZ(), 0.0f);
						gpuObj.objectId = objId;
						gpuObj.indexCount = meshData->indexCount;
						gpuObj.viewMask = viewMask;
						m_gpuObjects.push_back(gpuObj);
						if (settings.validateGPUCulling)
							m_cpuFrustumVisible.push_back(1u);
						packet.indirectCommandIndex = objId;
					}
					m_opaqueDrawStream->Draw(packet);
				}
				else if (useGpuCull)
				{
					++m_cpuFrustumCulledOpaque;
				}
				if (inReflectionView)
				{
					DrawPacket reflectionPacket = packet;
					reflectionPacket.indirectCommandIndex = UINT32_MAX;
					reflectionPacket.descriptorSets[0] = context.reflectionGlobalDescriptorSet;
					reflectionPacket.distanceToCamera = Vector3::Distance2(context.reflectionCameraPosition, item.worldMatrix.GetTranslation());
					reflectionPacket.sortBackToFront = false;
					m_waterReflectionDrawStream->Draw(reflectionPacket);
				}
				if (inMainView && context.refractionEnabled)
				{
					DrawPacket refractionPacket = packet;
					refractionPacket.indirectCommandIndex = UINT32_MAX;
					refractionPacket.descriptorSets[0] = context.refractionGlobalDescriptorSet;
					refractionPacket.sortBackToFront = false;
					m_waterRefractionDrawStream->Draw(refractionPacket);
				}
			}

			if (inMainView && (!useGpuCull || isTransparent))
				Metrics::AddDrawCall(meshData->vertexCount);
		}

		Metrics::SetTessellationStats(tessBaseTriangles, tessSubdividedTriangles, tessTerrainChunks, tessWaterChunks);

		if (useGpuCull)
		{
			const bool changed = (m_gpuObjects.size() != m_prevGpuObjects.size()) ||
								 (!m_gpuObjects.empty() && std::memcmp(m_gpuObjects.data(), m_prevGpuObjects.data(), m_gpuObjects.size() * sizeof(GpuCullObjectData)) != 0);
			if (changed)
			{
				m_prevGpuObjects = m_gpuObjects;
				m_gpuObjectsDirty = true;
			}
		}
	}
}
