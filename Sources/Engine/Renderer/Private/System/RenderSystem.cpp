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

#include <Common/JobSystem.hpp>
#include <Common/Logger.hpp>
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
#include <cassert>
#include <cmath>
#include <cstring>
#include <string_view>

namespace BetterThanNothing
{
	namespace
	{
		[[nodiscard]] std::string_view ResolveMdiPipelineName(const std::string_view pipelineName) noexcept
		{
			if (pipelineName == "GBuffer::Opaque")
				return "GBuffer::OpaqueMDI";
			if (pipelineName == "GBuffer::OpaqueDoubleSided")
				return "GBuffer::OpaqueDoubleSidedMDI";
			if (pipelineName == "GBuffer::Masked")
				return "GBuffer::MaskedMDI";
			return {};
		}

		[[nodiscard]] std::string_view ResolveInstancedPipelineName(const std::string_view pipelineName) noexcept
		{
			if (pipelineName == "GBuffer::Opaque")
				return "GBuffer::OpaqueInstanced";
			if (pipelineName == "GBuffer::OpaqueDoubleSided")
				return "GBuffer::OpaqueDoubleSidedInstanced";
			if (pipelineName == "GBuffer::Masked")
				return "GBuffer::MaskedInstanced";
			return {};
		}
	}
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

	bool RenderSystem::ConsumeMdiObjectsDirty()
	{
		const bool dirty = m_mdiObjectsDirty;
		m_mdiObjectsDirty = false;
		return dirty;
	}

	bool RenderSystem::ConsumeInstanceDataDirty()
	{
		const bool dirty = m_instanceDataDirty;
		m_instanceDataDirty = false;
		return dirty;
	}

	RenderSystem::RenderSystem(ResourceManager* resourceManager, JobSystem* jobSystem)
		: m_resourceManager(resourceManager), m_jobSystem(jobSystem ? jobSystem : (resourceManager ? resourceManager->GetJobSystem() : nullptr))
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

		SetJobSystem(m_jobSystem);
	}

	void RenderSystem::SetJobSystem(JobSystem* jobSystem) noexcept
	{
		m_jobSystem = jobSystem;
		m_opaqueDrawStream->SetJobSystem(jobSystem);
		m_transparentDrawStream->SetJobSystem(jobSystem);
		m_transparentBeforeWaterDrawStream->SetJobSystem(jobSystem);
		m_waterDrawStream->SetJobSystem(jobSystem);
		m_underwaterDrawStream->SetJobSystem(jobSystem);
		m_waterReflectionDrawStream->SetJobSystem(jobSystem);
		m_waterReflectionTransparentDrawStream->SetJobSystem(jobSystem);
		m_waterRefractionDrawStream->SetJobSystem(jobSystem);
		m_waterRefractionTransparentDrawStream->SetJobSystem(jobSystem);
		m_waterFoamDrawStream->SetJobSystem(jobSystem);
	}

	void RenderSystem::CollectTlasInstances(Scene& scene)
	{
		const auto& settings = RenderSettings::Get();
		ExtractRenderFrameSnapshot(scene, settings, settings.fixedDeltaTime, 0u, m_snapshotScratch, 1.0f, settings.fixedDeltaTime);
		CollectTlasInstances(m_snapshotScratch);
	}

	void RenderSystem::CollectTlasInstances(const RenderFrameSnapshot& snapshot)
	{
		const auto& settings = RenderSettings::Get();
		const float alpha = std::clamp(snapshot.interpolationAlpha, 0.0f, 1.0f);
		m_tlasInstancesScratch.clear();

		const bool useTess = settings.tessellationSupported && settings.enableTessellation;
		const auto readView = m_resourceManager->AcquireReadView();

		for (const RenderableSnapshot& item : snapshot.renderables)
		{
			if (item.meshId == InvalidResourceId)
				continue;

			const bool isGrass = HasRenderableFlag(item.flags, RenderableFlags::GrassChunk);
			const bool isWater = HasRenderableFlag(item.flags, RenderableFlags::WaterChunk);
			if (isWater)
				continue;
			if (isGrass)
			{
				const float distSq = Vector3::Distance2(snapshot.camera.worldPosition, item.worldMatrix.GetTranslation());
				const bool	allowLegacyGrassRT = settings.grassCastRTShadows && !settings.enableGpuGrass;
				if (!ShouldIncludeInAccelerationStructure(isGrass, distSq, allowLegacyGrassRT, settings.grassRTShadowRadius))
					continue;
			}

			// When hardware tessellation displaces the terrain away from the coarse 8x8
			// base mesh, the undisplaced BLAS hovers above concave valleys/shorelines and
			// causes RT shadow and RTAO self-intersection blotches.
			if (useTess && HasRenderableFlag(item.flags, RenderableFlags::TerrainChunk))
				continue;

			if (item.materialId != InvalidResourceId)
			{
				const MaterialResourceCache* material = readView.FindMaterial(item.materialId);
				if (material && material->alphaMode == EAlphaMode::Blend)
					continue;
			}

			const MeshResourceCache* meshData = readView.FindMesh(item.meshId);
			if (!meshData || !meshData->vertexBuffer.IsValid() || !meshData->indexBuffer.IsValid() || meshData->indexCount == 0)
				continue;

			// Skip very heavy meshes (e.g. the 19.5M-triangle merged candle mesh): building
			// and storing their BLAS dominates the RT cost without visible benefit.
			if (settings.excludeHeavyMeshesFromRT && meshData->indexCount / 3u > static_cast<uint32_t>(std::max(settings.rtHeavyMeshTriangleThreshold, 0)))
				continue;

			m_tlasInstancesScratch.push_back(TlasInstanceInput{item.meshId, Matrix4::InterpolateTRS(item.prevWorldMatrix, item.worldMatrix, alpha)});
		}
	}

	void RenderSystem::CommitFrameHistory(const RenderFrameSnapshot& snapshot)
	{
		const float alpha = std::clamp(snapshot.interpolationAlpha, 0.0f, 1.0f);
		const bool	useCached = m_hasResolvedWorldMatrices && m_resolvedWorldMatrices.size() == snapshot.renderables.size() &&
								m_resolvedWorldMatrixValid.size() == snapshot.renderables.size();
		m_currRenderWorldMatrices.clear();
		m_currRenderWorldMatrices.reserve(snapshot.renderables.size());
		for (size_t i = 0; i < snapshot.renderables.size(); ++i)
		{
			const RenderableSnapshot& item = snapshot.renderables[i];
			if (item.entityId == RenderableSnapshot::InvalidEntityId)
				continue;
			const Matrix4 worldMatrix =
				(useCached && m_resolvedWorldMatrixValid[i]) ? m_resolvedWorldMatrices[i] : Matrix4::InterpolateTRS(item.prevWorldMatrix, item.worldMatrix, alpha);
			m_currRenderWorldMatrices[item.entityId] = RenderTransformHistoryEntry{
				worldMatrix,
				item.teleportGeneration
			};
		}
		m_prevRenderWorldMatrices.swap(m_currRenderWorldMatrices);
		m_hasResolvedWorldMatrices = false;
	}

	void RenderSystem::ResetFrameHistory() noexcept
	{
		m_prevRenderWorldMatrices.clear();
		m_currRenderWorldMatrices.clear();
		m_resolvedWorldMatrices.clear();
		m_resolvedWorldMatrixValid.clear();
		m_hasResolvedWorldMatrices = false;
	}

	Matrix4 RenderSystem::ResolvePrevRenderWorldMatrix(const RenderableSnapshot& item, const Matrix4& currentRenderWorld) const noexcept
	{
		if (item.entityId == RenderableSnapshot::InvalidEntityId)
			return item.prevWorldMatrix;

		const auto it = m_prevRenderWorldMatrices.find(item.entityId);
		if (it != m_prevRenderWorldMatrices.end() && it->second.teleportGeneration == item.teleportGeneration)
			return it->second.worldMatrix;

		return currentRenderWorld;
	}

	void RenderSystem::BuildDrawStreams(Scene& scene, const RenderViewContext& context)
	{
		const auto& settings = RenderSettings::Get();
		ExtractRenderFrameSnapshot(scene, settings, settings.fixedDeltaTime, 0u, m_snapshotScratch, 1.0f, settings.fixedDeltaTime);
		BuildDrawStreams(m_snapshotScratch, context);
	}

	void RenderSystem::BuildDrawStreams(const RenderFrameSnapshot& snapshot, const RenderViewContext& context)
	{
		const auto& settings = RenderSettings::Get();
		const float alpha = std::clamp(snapshot.interpolationAlpha, 0.0f, 1.0f);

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

		const bool useGpuCull = settings.enableGPUCulling && context.gpuCullActive;
		const bool useMdi = useGpuCull && context.useMultiDrawIndirect;
		const bool useBindlessMdi = useMdi && context.bindlessSceneDescriptorSet.IsValid();
		const bool useInstancing = context.enableInstancing && context.cpuInstanceDescriptorSet.IsValid();
		const bool useGpuInstancing = useInstancing && useGpuCull && context.gpuInstanceDescriptorSet.IsValid();
		m_gpuObjects.clear();
		m_mdiObjects.clear();
		m_pendingMdi.clear();
		m_instanceData.clear();
		m_pendingMainInstances.clear();
		m_pendingReflectionInstances.clear();
		m_pendingRefractionInstances.clear();
		m_cpuFrustumVisible.clear();
		m_cpuFrustumCulledOpaque = 0u;
		m_mdiBucketCount = 0u;
		m_instancedBatchCount = 0u;
		m_instancedObjectCount = 0u;

		if (useGpuCull)
		{
			m_gpuObjects.reserve(estimatedCount);
			if (useBindlessMdi)
				m_mdiObjects.reserve(estimatedCount);
			if (useMdi)
				m_pendingMdi.reserve(estimatedCount);
			if (settings.validateGPUCulling)
				m_cpuFrustumVisible.reserve(estimatedCount);
		}
		if (useInstancing)
		{
			m_instanceData.reserve(estimatedCount);
			m_pendingMainInstances.reserve(estimatedCount);
			if (context.reflectionEnabled)
				m_pendingReflectionInstances.reserve(estimatedCount);
			if (context.refractionEnabled)
				m_pendingRefractionInstances.reserve(estimatedCount);
		}

		const bool useTess = settings.tessellationSupported && settings.enableTessellation;

		// Pre-pass: resolve any lazy fallback materials BEFORE acquiring the
		// ResourceManager ReadView (shared_lock), avoiding a shared_lock ->
		// unique_lock deadlock inside CreateMaterial().
		m_fallbackMaterialsScratch.clear();
		for (const RenderableSnapshot& item : snapshot.renderables)
		{
			if (item.meshId == InvalidResourceId || item.materialId != InvalidResourceId)
				continue;
			if (HasRenderableFlag(item.flags, RenderableFlags::WaterChunk) || HasRenderableFlag(item.flags, RenderableFlags::GrassChunk))
				continue;
			if (m_fallbackMaterialsScratch.contains(item.textureId))
				continue;
			MaterialCreateInfo fallbackMat{};
			fallbackMat.diffuseTextureId = item.textureId;
			m_fallbackMaterialsScratch[item.textureId] = m_resourceManager->CreateMaterial(fallbackMat);
		}

		// Acquire ONE shared lock for the entire culling pass.
		const auto readView = m_resourceManager->AcquireReadView();

		const PipelineResourceCache* waterPipe = readView.FindPipeline(useTess ? "Water::SurfaceTess" : "Water::Surface");
		const PipelineResourceCache* underwaterPipe = readView.FindPipeline(useTess ? "Water::UnderwaterTess" : "Water::Underwater");
		const PipelineResourceCache* foamPipe = readView.FindPipeline(useTess ? "Water::FoamTess" : "Water::Foam");
		const PipelineResourceCache* grassPipe = readView.FindPipeline("GBuffer::Grass");
		const PipelineResourceCache* terrainTessPipe = useTess ? readView.FindPipeline("GBuffer::TerrainTess") : nullptr;
		const PipelineResourceCache* terrainMdiPipe = useMdi ? readView.FindPipeline("GBuffer::TerrainMDI") : nullptr;
		const PipelineResourceCache* terrainTessMdiPipe = (useMdi && useTess) ? readView.FindPipeline("GBuffer::TerrainTessMDI") : nullptr;

		const auto processItem = [&](const size_t itemIndex, const RenderableSnapshot& item, auto&& emitOpaque, auto&& emitTransparent, auto&& emitTransparentBeforeWater, auto&& emitWater, auto&& emitUnderwater, auto&& emitFoam, auto&& emitReflection, auto&& emitReflectionTransparent, auto&& emitRefraction, auto&& emitRefractionTransparent, std::vector<GpuCullObjectData>& gpuObjects, std::vector<MdiObjectData>& mdiObjects, std::vector<PendingMdiEntry>& pendingMdi, std::vector<PendingInstanceEntry>& pendingMainInstances, std::vector<PendingInstanceEntry>& pendingReflectionInstances, std::vector<PendingInstanceEntry>& pendingRefractionInstances, uint32_t& cpuFrustumCulledOpaque, uint32_t& culledDrawCalls, uint32_t& drawCalls, uint32_t& verticesRendered, uint32_t& tessBaseTriangles, uint32_t& tessSubdividedTriangles, uint32_t& tessTerrainChunks, uint32_t& tessWaterChunks) {
			if (item.meshId == InvalidResourceId)
				return;

			const MeshResourceCache* meshData = readView.FindMesh(item.meshId);
			if (!meshData)
				return;

			// Interpolate between previous and current fixed simulation states for rendering,
			// while keeping previous-render world matrices separate for TAA/motion vectors.
			const Matrix4 worldMatrix = Matrix4::InterpolateTRS(item.prevWorldMatrix, item.worldMatrix, alpha);
			m_resolvedWorldMatrices[itemIndex] = worldMatrix;
			m_resolvedWorldMatrixValid[itemIndex] = 1u;
			const Matrix4 prevRenderWorld = ResolvePrevRenderWorldMatrix(item, worldMatrix);

			// Hybrid culling mode (CPU frustum + GPU Hi-Z occlusion):
			const bool inMainView = mainFrustum.IntersectsLocalAABB(meshData->boundsMin, meshData->boundsMax, worldMatrix);
			const bool inReflectionView = context.reflectionEnabled &&
										  waterReflectionFrustum.IntersectsLocalAABB(meshData->boundsMin, meshData->boundsMax, worldMatrix);

			if (!inMainView && !inReflectionView)
			{
				if (useGpuCull)
					++cpuFrustumCulledOpaque;
				else
					++culledDrawCalls;
				return;
			}

			if (HasRenderableFlag(item.flags, RenderableFlags::WaterChunk))
			{
				if (!inMainView || !waterPipe)
					return;
				const Vector3  worldCenter = (meshData->boundsMin + meshData->boundsMax) * 0.5f;
				const float	   distToCam = Vector3::Distance(context.cameraPosition, worldMatrix.TransformPoint(worldCenter));
				const uint32_t baseTris = meshData->indexCount / 3u;
				const float	   tessFactor = useTess ? ComputeTessellationFactor(distToCam, settings.tessMinDistance, settings.tessMaxDistance, settings.waterTessMaxFactor) : 1.0f;
				tessBaseTriangles += baseTris;
				tessSubdividedTriangles += EstimateTessellatedTriangles(baseTris, tessFactor);
				++tessWaterChunks;

				DrawPacket packet{};
				packet.pipeline = waterPipe->pipeline;
				packet.pipelineLayout = waterPipe->pipelineLayout;
				packet.vertexBuffer = meshData->vertexBuffer;
				packet.indexBuffer = meshData->indexBuffer;
				packet.indexCount = meshData->indexCount;
				packet.firstIndex = meshData->firstIndex;
				packet.vertexOffset = meshData->vertexOffset;
				packet.descriptorSets[0] = context.globalDescriptorSet;
				packet.descriptorSets[1] = context.waterDescriptorSet;
				packet.descriptorSetCount = 2;
				packet.dynamicOffsets = context.globalDynamicOffsets;
				packet.dynamicOffsetCount = context.globalDynamicOffsetCount;
				packet.SetPushConstant(DynamicUniformData{worldMatrix, prevRenderWorld}, ShaderStageFlags::Vertex);
				packet.distanceToCamera = Vector3::Distance2(context.cameraPosition, worldMatrix.GetTranslation());
				emitWater(packet);
				if (underwaterPipe)
				{
					DrawPacket underwaterPacket = packet;
					underwaterPacket.pipeline = underwaterPipe->pipeline;
					underwaterPacket.pipelineLayout = underwaterPipe->pipelineLayout;
					emitUnderwater(underwaterPacket);
				}
				if (foamPipe)
				{
					DrawPacket foamPacket = packet;
					foamPacket.pipeline = foamPipe->pipeline;
					foamPacket.pipelineLayout = foamPipe->pipelineLayout;
					emitFoam(foamPacket);
				}
				return;
			}

			if (HasRenderableFlag(item.flags, RenderableFlags::GrassChunk))
			{
				if (!context.grassEnabled || context.gpuGrassActive || !grassPipe)
					return;
				DrawPacket packet{};
				packet.pipeline = grassPipe->pipeline;
				packet.pipelineLayout = grassPipe->pipelineLayout;
				packet.vertexBuffer = meshData->vertexBuffer;
				packet.indexBuffer = meshData->indexBuffer;
				packet.indexCount = meshData->indexCount;
				packet.firstIndex = meshData->firstIndex;
				packet.vertexOffset = meshData->vertexOffset;
				packet.descriptorSets[0] = context.globalDescriptorSet;
				packet.descriptorSetCount = 1;
				packet.dynamicOffsets = context.globalDynamicOffsets;
				packet.dynamicOffsetCount = context.globalDynamicOffsetCount;
				packet.SetPushConstant(DynamicUniformData{worldMatrix, prevRenderWorld}, ShaderStageFlags::Vertex);
				packet.distanceToCamera = Vector3::Distance2(context.cameraPosition, worldMatrix.GetTranslation());
				if (inMainView)
				{
					if (useGpuCull && gpuObjects.size() < MAX_GPU_CULL_OBJECTS)
					{
						const uint32_t objId = static_cast<uint32_t>(gpuObjects.size());
						uint32_t	   viewMask = GpuCullViewBits::Main;
						if (context.reflectionEnabled)
							viewMask |= GpuCullViewBits::WaterReflection;
						if (context.refractionEnabled)
							viewMask |= GpuCullViewBits::WaterRefraction;
						GpuCullObjectData gpuObj{};
						gpuObj.worldMatrix = worldMatrix;
						gpuObj.boundsMin = Vector4(meshData->boundsMin.GetX(), meshData->boundsMin.GetY(), meshData->boundsMin.GetZ(), 0.0f);
						gpuObj.boundsMax = Vector4(meshData->boundsMax.GetX(), meshData->boundsMax.GetY(), meshData->boundsMax.GetZ(), 0.0f);
						gpuObj.objectId = objId;
						gpuObj.indexCount = meshData->indexCount;
						gpuObj.viewMask = viewMask;
						gpuObj.firstIndex = meshData->firstIndex;
						gpuObj.vertexOffset = meshData->vertexOffset;
						gpuObjects.push_back(gpuObj);
						if (useBindlessMdi)
							mdiObjects.push_back(MdiObjectData{});
						packet.indirectCommandIndex = objId;
					}
					emitOpaque(packet);
				}
				else if (useGpuCull)
				{
					++cpuFrustumCulledOpaque;
				}
				if (inReflectionView)
				{
					DrawPacket reflectionPacket = packet;
					reflectionPacket.indirectCommandIndex = UINT32_MAX;
					reflectionPacket.descriptorSets[0] = context.reflectionGlobalDescriptorSet;
					reflectionPacket.distanceToCamera = Vector3::Distance2(context.reflectionCameraPosition, worldMatrix.GetTranslation());
					emitReflection(reflectionPacket);
				}
				if (inMainView && context.refractionEnabled)
				{
					DrawPacket refractionPacket = packet;
					refractionPacket.indirectCommandIndex = UINT32_MAX;
					refractionPacket.descriptorSets[0] = context.refractionGlobalDescriptorSet;
					emitRefraction(refractionPacket);
				}
				return;
			}

			// Resolve Material (pre-pass already ensured fallback materials exist).
			ResourceId materialId = item.materialId;
			if (materialId == InvalidResourceId)
			{
				const auto it = m_fallbackMaterialsScratch.find(item.textureId);
				if (it == m_fallbackMaterialsScratch.end())
					return;
				materialId = it->second;
			}

			const MaterialResourceCache* material = readView.FindMaterial(materialId);
			if (!material)
				return;
			const bool					 isTerrainChunk = HasRenderableFlag(item.flags, RenderableFlags::TerrainChunk);
			const PipelineResourceCache* pipeline = (isTerrainChunk && useTess) ? terrainTessPipe : readView.FindPipeline(material->pipelineName);
			if (!pipeline)
				return;

			if (isTerrainChunk && inMainView)
			{
				const Vector3  worldCenter = (meshData->boundsMin + meshData->boundsMax) * 0.5f;
				const float	   distToCam = Vector3::Distance(context.cameraPosition, worldMatrix.TransformPoint(worldCenter));
				const uint32_t baseTris = meshData->indexCount / 3u;
				const float	   tessFactor = useTess ? ComputeTessellationFactor(distToCam, settings.tessMinDistance, settings.tessMaxDistance, settings.tessMaxFactor) : 1.0f;
				tessBaseTriangles += baseTris;
				tessSubdividedTriangles += EstimateTessellatedTriangles(baseTris, tessFactor);
				++tessTerrainChunks;
			}

			const float distance = Vector3::Distance2(context.cameraPosition, worldMatrix.GetTranslation());
			const bool	isTransparent = (material->alphaMode == EAlphaMode::Blend);

			DrawPacket packet{};
			packet.pipeline = pipeline->pipeline;
			packet.pipelineLayout = pipeline->pipelineLayout;
			packet.vertexBuffer = meshData->vertexBuffer;
			packet.indexBuffer = meshData->indexBuffer;
			packet.indexCount = meshData->indexCount;
			packet.firstIndex = meshData->firstIndex;
			packet.vertexOffset = meshData->vertexOffset;
			packet.descriptorSets[0] = context.globalDescriptorSet;
			packet.descriptorSets[1] = material->descriptorSetHandle;
			packet.dynamicOffsets = context.globalDynamicOffsets;
			packet.dynamicOffsetCount = context.globalDynamicOffsetCount;
			switch (pipeline->bindingKind)
			{
				case EPipelineLayoutBindingKind::Terrain2Set:
					packet.descriptorSetCount = 2;
					break;
				case EPipelineLayoutBindingKind::ForwardPBR4Set:
					packet.descriptorSets[2] = context.pointLightDescriptorSet;
					packet.descriptorSets[3] = context.forwardIblDescriptorSet;
					packet.descriptorSetCount = 4;
					break;
				case EPipelineLayoutBindingKind::Standard3Set:
				default:
					packet.descriptorSets[2] = context.pointLightDescriptorSet;
					packet.descriptorSetCount = 3;
					break;
			}
			packet.SetPushConstant(DynamicUniformData{worldMatrix, prevRenderWorld}, ShaderStageFlags::Vertex);
			packet.distanceToCamera = distance;
			packet.sortBackToFront = isTransparent;

			if (isTransparent)
			{
				if (inMainView)
				{
					const WaterBoundsY bounds = ComputeWorldBoundsY(meshData->boundsMin, meshData->boundsMax, worldMatrix);
					const bool		   cameraAboveWater = context.waterCameraCoverage < 0.5f;
					if (ShouldRenderTransparentBeforeWater(bounds, cameraAboveWater, settings.waterLevel))
						emitTransparentBeforeWater(packet);
					else
						emitTransparent(packet);
				}
				if (inReflectionView)
				{
					DrawPacket reflectionPacket = packet;
					reflectionPacket.descriptorSets[0] = context.reflectionGlobalDescriptorSet;
					reflectionPacket.distanceToCamera = Vector3::Distance2(context.reflectionCameraPosition, worldMatrix.GetTranslation());
					reflectionPacket.sortBackToFront = true;
					emitReflectionTransparent(reflectionPacket);
				}
				if (inMainView && context.refractionEnabled)
				{
					DrawPacket refractionPacket = packet;
					refractionPacket.descriptorSets[0] = context.refractionGlobalDescriptorSet;
					refractionPacket.sortBackToFront = true;
					emitRefractionTransparent(refractionPacket);
				}
			}
			else
			{
				const std::string_view		 instPipeName = (!isTerrainChunk && useInstancing) ? ResolveInstancedPipelineName(material->pipelineName) : std::string_view{};
				const PipelineResourceCache* instPipe = !instPipeName.empty() ? readView.FindPipeline(instPipeName) : nullptr;
				bool						 deferredMainInstance = false;

				if (inMainView)
				{
					bool	 emittedAsMdi = false;
					uint32_t objId = UINT32_MAX;
					if (useGpuCull && gpuObjects.size() < MAX_GPU_CULL_OBJECTS)
					{
						objId = static_cast<uint32_t>(gpuObjects.size());
						uint32_t viewMask = GpuCullViewBits::Main;
						if (context.reflectionEnabled)
							viewMask |= GpuCullViewBits::WaterReflection;
						if (context.refractionEnabled)
							viewMask |= GpuCullViewBits::WaterRefraction;
						GpuCullObjectData gpuObj{};
						gpuObj.worldMatrix = worldMatrix;
						gpuObj.boundsMin = Vector4(meshData->boundsMin.GetX(), meshData->boundsMin.GetY(), meshData->boundsMin.GetZ(), 0.0f);
						gpuObj.boundsMax = Vector4(meshData->boundsMax.GetX(), meshData->boundsMax.GetY(), meshData->boundsMax.GetZ(), 0.0f);
						gpuObj.objectId = objId;
						gpuObj.indexCount = meshData->indexCount;
						gpuObj.viewMask = viewMask;
						gpuObj.firstIndex = meshData->firstIndex;
						gpuObj.vertexOffset = meshData->vertexOffset;
						gpuObjects.push_back(gpuObj);
						packet.indirectCommandIndex = objId;
					}

					const std::string_view mdiPipeName =
						(!isTerrainChunk && useBindlessMdi && objId != UINT32_MAX) ? ResolveMdiPipelineName(material->pipelineName) : std::string_view{};
					const PipelineResourceCache* mdiPipe =
						(!mdiPipeName.empty() && material->bindlessIndex != UINT32_MAX) ? readView.FindPipeline(mdiPipeName) : nullptr;
					const bool canTerrainMdi = isTerrainChunk && useMdi && objId != UINT32_MAX &&
											   material->pipelineName == "GBuffer::Terrain" &&
											   material->descriptorSetHandle.IsValid() &&
											   worldMatrix == Matrix4::Identity &&
											   prevRenderWorld == Matrix4::Identity;
					const PipelineResourceCache* terrainMdiTargetPipe = canTerrainMdi ? (useTess ? terrainTessMdiPipe : terrainMdiPipe) : nullptr;

					const bool canInstanceMain = (instPipe != nullptr) && (!useGpuCull || (useGpuInstancing && objId != UINT32_MAX));
					if (canInstanceMain)
					{
						if (useBindlessMdi && objId != UINT32_MAX)
							mdiObjects.push_back(MdiObjectData{});

						PendingInstanceEntry entry{};
						entry.itemOrder = static_cast<uint32_t>(itemIndex);
						entry.gpuObjectId = objId;
						entry.meshId = item.meshId;
						entry.materialId = materialId;
						entry.instancedPipeline = instPipe->pipeline;
						entry.instancedPipelineLayout = instPipe->pipelineLayout;
						entry.materialDescriptorSet = material->descriptorSetHandle;
						entry.vertexBuffer = meshData->vertexBuffer;
						entry.indexBuffer = meshData->indexBuffer;
						entry.indexCount = meshData->indexCount;
						entry.firstIndex = meshData->firstIndex;
						entry.vertexOffset = meshData->vertexOffset;
						entry.vertexCount = meshData->vertexCount;
						entry.worldMatrix = worldMatrix;
						entry.prevWorldMatrix = prevRenderWorld;
						entry.distanceToCamera = distance;
						entry.fallbackPacket = packet;
						if (mdiPipe != nullptr)
						{
							entry.canUseMdiFallback = true;
							entry.mdiPipeline = mdiPipe->pipeline;
							entry.mdiPipelineLayout = mdiPipe->pipelineLayout;
							entry.mdiMaterialIndex = material->bindlessIndex;
						}
						pendingMainInstances.push_back(entry);
						deferredMainInstance = true;
					}
					else if (useMdi && objId != UINT32_MAX)
					{
						if (terrainMdiTargetPipe)
						{
							if (useBindlessMdi)
								mdiObjects.push_back(MdiObjectData{});
							pendingMdi.push_back(PendingMdiEntry{
								.objectId = objId,
								.pipeline = terrainMdiTargetPipe->pipeline,
								.pipelineLayout = terrainMdiTargetPipe->pipelineLayout,
								.set1DescriptorSet = material->descriptorSetHandle,
								.vertexBuffer = meshData->vertexBuffer,
								.indexBuffer = meshData->indexBuffer,
								.fallbackPacket = packet,
							});
							emittedAsMdi = true;
						}
						else if (mdiPipe)
						{
							MdiObjectData mdiObj{};
							mdiObj.model = worldMatrix;
							mdiObj.prevModel = prevRenderWorld;
							mdiObj.materialIndex = material->bindlessIndex;
							mdiObjects.push_back(mdiObj);
							pendingMdi.push_back(PendingMdiEntry{
								.objectId = objId,
								.pipeline = mdiPipe->pipeline,
								.pipelineLayout = mdiPipe->pipelineLayout,
								.set1DescriptorSet = context.bindlessSceneDescriptorSet,
								.vertexBuffer = meshData->vertexBuffer,
								.indexBuffer = meshData->indexBuffer,
								.fallbackPacket = packet,
							});
							emittedAsMdi = true;
						}
						else if (useBindlessMdi)
						{
							mdiObjects.push_back(MdiObjectData{});
						}
					}

					if (!deferredMainInstance && !emittedAsMdi)
						emitOpaque(packet);
				}
				else if (useGpuCull)
				{
					++cpuFrustumCulledOpaque;
				}
				if (inReflectionView)
				{
					DrawPacket reflectionPacket = packet;
					reflectionPacket.indirectCommandIndex = UINT32_MAX;
					reflectionPacket.descriptorSets[0] = context.reflectionGlobalDescriptorSet;
					reflectionPacket.distanceToCamera = Vector3::Distance2(context.reflectionCameraPosition, worldMatrix.GetTranslation());
					reflectionPacket.sortBackToFront = false;
					if (instPipe != nullptr)
					{
						PendingInstanceEntry entry{};
						entry.itemOrder = static_cast<uint32_t>(itemIndex);
						entry.meshId = item.meshId;
						entry.materialId = materialId;
						entry.instancedPipeline = instPipe->pipeline;
						entry.instancedPipelineLayout = instPipe->pipelineLayout;
						entry.materialDescriptorSet = material->descriptorSetHandle;
						entry.vertexBuffer = meshData->vertexBuffer;
						entry.indexBuffer = meshData->indexBuffer;
						entry.indexCount = meshData->indexCount;
						entry.firstIndex = meshData->firstIndex;
						entry.vertexOffset = meshData->vertexOffset;
						entry.vertexCount = meshData->vertexCount;
						entry.worldMatrix = worldMatrix;
						entry.prevWorldMatrix = prevRenderWorld;
						entry.distanceToCamera = reflectionPacket.distanceToCamera;
						entry.fallbackPacket = reflectionPacket;
						pendingReflectionInstances.push_back(entry);
					}
					else
					{
						emitReflection(reflectionPacket);
					}
				}
				if (inMainView && context.refractionEnabled)
				{
					DrawPacket refractionPacket = packet;
					refractionPacket.indirectCommandIndex = UINT32_MAX;
					refractionPacket.descriptorSets[0] = context.refractionGlobalDescriptorSet;
					refractionPacket.sortBackToFront = false;
					if (instPipe != nullptr)
					{
						PendingInstanceEntry entry{};
						entry.itemOrder = static_cast<uint32_t>(itemIndex);
						entry.meshId = item.meshId;
						entry.materialId = materialId;
						entry.instancedPipeline = instPipe->pipeline;
						entry.instancedPipelineLayout = instPipe->pipelineLayout;
						entry.materialDescriptorSet = material->descriptorSetHandle;
						entry.vertexBuffer = meshData->vertexBuffer;
						entry.indexBuffer = meshData->indexBuffer;
						entry.indexCount = meshData->indexCount;
						entry.firstIndex = meshData->firstIndex;
						entry.vertexOffset = meshData->vertexOffset;
						entry.vertexCount = meshData->vertexCount;
						entry.worldMatrix = worldMatrix;
						entry.prevWorldMatrix = prevRenderWorld;
						entry.distanceToCamera = refractionPacket.distanceToCamera;
						entry.fallbackPacket = refractionPacket;
						pendingRefractionInstances.push_back(entry);
					}
					else
					{
						emitRefraction(refractionPacket);
					}
				}

				if (inMainView && !useGpuCull && !deferredMainInstance)
				{
					++drawCalls;
					verticesRendered += meshData->vertexCount;
				}
				return;
			}

			if (inMainView && (!useGpuCull || isTransparent))
			{
				++drawCalls;
				verticesRendered += meshData->vertexCount;
			}
		};

		uint32_t culledDrawCalls = 0u;
		uint32_t drawCalls = 0u;
		uint32_t verticesRendered = 0u;
		uint32_t tessBaseTriangles = 0u;
		uint32_t tessSubdividedTriangles = 0u;
		uint32_t tessTerrainChunks = 0u;
		uint32_t tessWaterChunks = 0u;

		const size_t itemCount = snapshot.renderables.size();
		m_resolvedWorldMatrices.resize(itemCount);
		m_resolvedWorldMatrixValid.assign(itemCount, 0u);
		m_hasResolvedWorldMatrices = false;
		if (m_jobSystem && m_jobSystem->GetWorkerCount() > 0 && itemCount >= kParallelThreshold)
		{
			constexpr size_t minChunkSize = 256u;
			const size_t	 maxChunks = static_cast<size_t>(m_jobSystem->GetWorkerCount()) + 1u;
			const size_t	 numChunks = std::max<size_t>(1u, std::min(maxChunks, (itemCount + minChunkSize - 1u) / minChunkSize));
			const size_t	 chunkSize = (itemCount + numChunks - 1u) / numChunks;

			m_chunkScratch.resize(numChunks);
			for (ChunkOutput& chunk : m_chunkScratch)
				chunk.Clear();

			m_jobSystem->ParallelFor(
				static_cast<uint32_t>(numChunks),
				[&](const uint32_t chunkIdx) {
					const size_t begin = static_cast<size_t>(chunkIdx) * chunkSize;
					if (begin >= itemCount)
						return;
					const size_t end = std::min(begin + chunkSize, itemCount);
					ChunkOutput& chunk = m_chunkScratch[chunkIdx];
					for (size_t i = begin; i < end; ++i)
					{
						processItem(
							i,
							snapshot.renderables[i],
							[&](const DrawPacket& p) { chunk.opaque.push_back(p); },
							[&](const DrawPacket& p) { chunk.transparent.push_back(p); },
							[&](const DrawPacket& p) { chunk.transparentBeforeWater.push_back(p); },
							[&](const DrawPacket& p) { chunk.water.push_back(p); },
							[&](const DrawPacket& p) { chunk.underwater.push_back(p); },
							[&](const DrawPacket& p) { chunk.waterFoam.push_back(p); },
							[&](const DrawPacket& p) { chunk.waterReflection.push_back(p); },
							[&](const DrawPacket& p) { chunk.waterReflectionTransparent.push_back(p); },
							[&](const DrawPacket& p) { chunk.waterRefraction.push_back(p); },
							[&](const DrawPacket& p) { chunk.waterRefractionTransparent.push_back(p); },
							chunk.gpuObjects,
							chunk.mdiObjects,
							chunk.pendingMdi,
							chunk.pendingMainInstances,
							chunk.pendingReflectionInstances,
							chunk.pendingRefractionInstances,
							chunk.cpuFrustumCulledOpaque,
							chunk.culledDrawCalls,
							chunk.drawCalls,
							chunk.verticesRendered,
							chunk.tessBaseTriangles,
							chunk.tessSubdividedTriangles,
							chunk.tessTerrainChunks,
							chunk.tessWaterChunks
						);
					}
				},
				1u
			);

			for (const ChunkOutput& chunk : m_chunkScratch)
			{
				const uint32_t baseObjId = static_cast<uint32_t>(m_gpuObjects.size());
				if (useGpuCull)
				{
					const size_t remaining = m_gpuObjects.size() < MAX_GPU_CULL_OBJECTS ? (MAX_GPU_CULL_OBJECTS - m_gpuObjects.size()) : 0u;
					const size_t copyCount = std::min(chunk.gpuObjects.size(), remaining);
					for (size_t i = 0; i < copyCount; ++i)
					{
						GpuCullObjectData obj = chunk.gpuObjects[i];
						obj.objectId = baseObjId + static_cast<uint32_t>(i);
						m_gpuObjects.push_back(obj);
						if (useBindlessMdi)
						{
							assert(i < chunk.mdiObjects.size());
							m_mdiObjects.push_back(chunk.mdiObjects[i]);
						}
					}
					if (useMdi)
					{
						for (const PendingMdiEntry& entry : chunk.pendingMdi)
						{
							const uint64_t remapped = static_cast<uint64_t>(baseObjId) + static_cast<uint64_t>(entry.objectId);
							if (remapped < MAX_GPU_CULL_OBJECTS)
							{
								PendingMdiEntry remappedEntry = entry;
								remappedEntry.objectId = static_cast<uint32_t>(remapped);
								if (remappedEntry.fallbackPacket.indirectCommandIndex != UINT32_MAX)
									remappedEntry.fallbackPacket.indirectCommandIndex = static_cast<uint32_t>(remapped);
								m_pendingMdi.push_back(remappedEntry);
							}
							else
							{
								DrawPacket fallbackPacket = entry.fallbackPacket;
								fallbackPacket.indirectCommandIndex = UINT32_MAX;
								m_opaqueDrawStream->Draw(fallbackPacket);
							}
						}
					}
					if (settings.validateGPUCulling && copyCount > 0u)
						m_cpuFrustumVisible.insert(m_cpuFrustumVisible.end(), copyCount, 1u);
				}

				if (useInstancing)
				{
					for (const PendingInstanceEntry& entry : chunk.pendingMainInstances)
					{
						PendingInstanceEntry remappedEntry = entry;
						if (useGpuCull && remappedEntry.gpuObjectId != UINT32_MAX)
						{
							const uint64_t remapped = static_cast<uint64_t>(baseObjId) + static_cast<uint64_t>(remappedEntry.gpuObjectId);
							if (remapped < MAX_GPU_CULL_OBJECTS)
							{
								remappedEntry.gpuObjectId = static_cast<uint32_t>(remapped);
								remappedEntry.fallbackPacket.indirectCommandIndex = static_cast<uint32_t>(remapped);
								m_pendingMainInstances.push_back(remappedEntry);
							}
							else
							{
								remappedEntry.fallbackPacket.indirectCommandIndex = UINT32_MAX;
								m_opaqueDrawStream->Draw(remappedEntry.fallbackPacket);
							}
						}
						else
						{
							m_pendingMainInstances.push_back(remappedEntry);
						}
					}
					m_pendingReflectionInstances.insert(
						m_pendingReflectionInstances.end(),
						chunk.pendingReflectionInstances.begin(),
						chunk.pendingReflectionInstances.end());
					m_pendingRefractionInstances.insert(
						m_pendingRefractionInstances.end(),
						chunk.pendingRefractionInstances.begin(),
						chunk.pendingRefractionInstances.end());
				}

				for (DrawPacket p : chunk.opaque)
				{
					if (p.indirectCommandIndex != UINT32_MAX)
					{
						const uint64_t remapped = static_cast<uint64_t>(baseObjId) + static_cast<uint64_t>(p.indirectCommandIndex);
						p.indirectCommandIndex = (remapped < MAX_GPU_CULL_OBJECTS) ? static_cast<uint32_t>(remapped) : UINT32_MAX;
					}
					m_opaqueDrawStream->Draw(p);
				}
				for (const DrawPacket& p : chunk.transparent)
					m_transparentDrawStream->Draw(p);
				for (const DrawPacket& p : chunk.transparentBeforeWater)
					m_transparentBeforeWaterDrawStream->Draw(p);
				for (const DrawPacket& p : chunk.water)
					m_waterDrawStream->Draw(p);
				for (const DrawPacket& p : chunk.underwater)
					m_underwaterDrawStream->Draw(p);
				for (const DrawPacket& p : chunk.waterFoam)
					m_waterFoamDrawStream->Draw(p);
				for (const DrawPacket& p : chunk.waterReflection)
					m_waterReflectionDrawStream->Draw(p);
				for (const DrawPacket& p : chunk.waterReflectionTransparent)
					m_waterReflectionTransparentDrawStream->Draw(p);
				for (const DrawPacket& p : chunk.waterRefraction)
					m_waterRefractionDrawStream->Draw(p);
				for (const DrawPacket& p : chunk.waterRefractionTransparent)
					m_waterRefractionTransparentDrawStream->Draw(p);

				m_cpuFrustumCulledOpaque += chunk.cpuFrustumCulledOpaque;
				culledDrawCalls += chunk.culledDrawCalls;
				drawCalls += chunk.drawCalls;
				verticesRendered += chunk.verticesRendered;
				tessBaseTriangles += chunk.tessBaseTriangles;
				tessSubdividedTriangles += chunk.tessSubdividedTriangles;
				tessTerrainChunks += chunk.tessTerrainChunks;
				tessWaterChunks += chunk.tessWaterChunks;
			}
		}
		else
		{
			for (size_t i = 0; i < itemCount; ++i)
			{
				processItem(
					i,
					snapshot.renderables[i],
					[&](const DrawPacket& p) { m_opaqueDrawStream->Draw(p); },
					[&](const DrawPacket& p) { m_transparentDrawStream->Draw(p); },
					[&](const DrawPacket& p) { m_transparentBeforeWaterDrawStream->Draw(p); },
					[&](const DrawPacket& p) { m_waterDrawStream->Draw(p); },
					[&](const DrawPacket& p) { m_underwaterDrawStream->Draw(p); },
					[&](const DrawPacket& p) { m_waterFoamDrawStream->Draw(p); },
					[&](const DrawPacket& p) { m_waterReflectionDrawStream->Draw(p); },
					[&](const DrawPacket& p) { m_waterReflectionTransparentDrawStream->Draw(p); },
					[&](const DrawPacket& p) { m_waterRefractionDrawStream->Draw(p); },
					[&](const DrawPacket& p) { m_waterRefractionTransparentDrawStream->Draw(p); },
					m_gpuObjects,
					m_mdiObjects,
					m_pendingMdi,
					m_pendingMainInstances,
					m_pendingReflectionInstances,
					m_pendingRefractionInstances,
					m_cpuFrustumCulledOpaque,
					culledDrawCalls,
					drawCalls,
					verticesRendered,
					tessBaseTriangles,
					tessSubdividedTriangles,
					tessTerrainChunks,
					tessWaterChunks
				);
			}
			if (useGpuCull && settings.validateGPUCulling)
				m_cpuFrustumVisible.assign(m_gpuObjects.size(), 1u);
		}

		m_hasResolvedWorldMatrices = true;

		if (useInstancing)
		{
			struct InstanceBatchKey
			{
				uint32_t   pipelineId = 0u;
				ResourceId meshId = InvalidResourceId;
				ResourceId materialId = InvalidResourceId;

				bool operator<(const InstanceBatchKey& other) const noexcept
				{
					if (pipelineId != other.pipelineId)
						return pipelineId < other.pipelineId;
					if (meshId != other.meshId)
						return meshId < other.meshId;
					return materialId < other.materialId;
				}
				bool operator==(const InstanceBatchKey& other) const noexcept
				{
					return pipelineId == other.pipelineId && meshId == other.meshId && materialId == other.materialId;
				}
			};

			const auto resolveInstances = [&](std::vector<PendingInstanceEntry>& pending, DrawStream* targetStream, const Handle viewGlobalSet, const bool isMainView, const bool isGpuCulledView) {
				if (pending.empty() || !targetStream)
					return;

				std::sort(pending.begin(), pending.end(), [](const PendingInstanceEntry& a, const PendingInstanceEntry& b) {
					const InstanceBatchKey ka{a.instancedPipeline.GetId(), a.meshId, a.materialId};
					const InstanceBatchKey kb{b.instancedPipeline.GetId(), b.meshId, b.materialId};
					if (ka != kb)
						return ka < kb;
					return a.itemOrder < b.itemOrder;
				});

				size_t idx = 0u;
				while (idx < pending.size())
				{
					const InstanceBatchKey key{pending[idx].instancedPipeline.GetId(), pending[idx].meshId, pending[idx].materialId};
					size_t				   endIdx = idx + 1u;
					while (endIdx < pending.size())
					{
						const InstanceBatchKey nextKey{pending[endIdx].instancedPipeline.GetId(), pending[endIdx].meshId, pending[endIdx].materialId};
						if (nextKey != key)
							break;
						++endIdx;
					}

					const size_t count = endIdx - idx;
					const bool	 fitsInstances = (m_instanceData.size() + count) <= MAX_INSTANCED_OBJECTS;
					const bool	 fitsBatch = !isGpuCulledView || (m_instancedBatchCount < MAX_INSTANCE_BATCHES);
					bool		 allHaveValidGpuObjId = true;
					if (isGpuCulledView)
					{
						for (size_t e = idx; e < endIdx; ++e)
						{
							if (pending[e].gpuObjectId >= m_gpuObjects.size())
							{
								allHaveValidGpuObjId = false;
								break;
							}
						}
					}

					if (count >= kMinInstanceBatchSize && fitsInstances && fitsBatch && allHaveValidGpuObjId)
					{
						const uint32_t				firstInstance = static_cast<uint32_t>(m_instanceData.size());
						const uint32_t				batchIdx = isGpuCulledView ? m_instancedBatchCount++ : UINT32_MAX;
						const PendingInstanceEntry& first = pending[idx];

						for (size_t e = idx; e < endIdx; ++e)
						{
							const PendingInstanceEntry& entry = pending[e];
							const uint32_t				srcIdx = static_cast<uint32_t>(m_instanceData.size());
							m_instanceData.push_back(InstanceData{entry.worldMatrix, entry.prevWorldMatrix});
							if (isGpuCulledView && entry.gpuObjectId < m_gpuObjects.size())
							{
								m_gpuObjects[entry.gpuObjectId].instanceBatchIndex = batchIdx;
								m_gpuObjects[entry.gpuObjectId].instanceBatchFirstInstance = firstInstance;
								m_gpuObjects[entry.gpuObjectId].instanceSourceIndex = srcIdx;
							}
						}

						DrawPacket instPacket{};
						instPacket.pipeline = first.instancedPipeline;
						instPacket.pipelineLayout = first.instancedPipelineLayout;
						instPacket.vertexBuffer = first.vertexBuffer;
						instPacket.indexBuffer = first.indexBuffer;
						instPacket.indexCount = first.indexCount;
						instPacket.firstIndex = first.firstIndex;
						instPacket.vertexOffset = first.vertexOffset;
						instPacket.instanceCount = isGpuCulledView ? 1u : static_cast<uint32_t>(count);
						instPacket.firstInstance = isGpuCulledView ? 0u : firstInstance;
						instPacket.indirectCommandIndex = isGpuCulledView ? batchIdx : UINT32_MAX;
						instPacket.useInstancedIndirectBuffer = isGpuCulledView;
						instPacket.descriptorSets[0] = viewGlobalSet;
						instPacket.descriptorSets[1] = first.materialDescriptorSet;
						instPacket.descriptorSets[2] = isGpuCulledView ? context.gpuInstanceDescriptorSet : context.cpuInstanceDescriptorSet;
						instPacket.descriptorSetCount = 3u;
						instPacket.dynamicOffsets = context.globalDynamicOffsets;
						instPacket.dynamicOffsetCount = context.globalDynamicOffsetCount;
						instPacket.pushConstantSize = 0u;
						instPacket.distanceToCamera = first.distanceToCamera;
						targetStream->Draw(instPacket);

						if (isMainView)
						{
							m_instancedObjectCount += static_cast<uint32_t>(count);
							if (!useGpuCull)
							{
								++drawCalls;
								verticesRendered += first.vertexCount * static_cast<uint32_t>(count);
							}
						}
					}
					else
					{
						for (size_t e = idx; e < endIdx; ++e)
						{
							const PendingInstanceEntry& entry = pending[e];
							if (isMainView && useBindlessMdi && entry.canUseMdiFallback && entry.gpuObjectId < m_mdiObjects.size())
							{
								MdiObjectData mdiObj{};
								mdiObj.model = entry.worldMatrix;
								mdiObj.prevModel = entry.prevWorldMatrix;
								mdiObj.materialIndex = entry.mdiMaterialIndex;
								m_mdiObjects[entry.gpuObjectId] = mdiObj;
								m_pendingMdi.push_back(PendingMdiEntry{
									.objectId = entry.gpuObjectId,
									.pipeline = entry.mdiPipeline,
									.pipelineLayout = entry.mdiPipelineLayout,
									.set1DescriptorSet = context.bindlessSceneDescriptorSet,
									.vertexBuffer = entry.vertexBuffer,
									.indexBuffer = entry.indexBuffer,
									.fallbackPacket = entry.fallbackPacket,
								});
							}
							else
							{
								targetStream->Draw(entry.fallbackPacket);
								if (isMainView && !useGpuCull)
								{
									++drawCalls;
									verticesRendered += entry.vertexCount;
								}
							}
						}
					}

					idx = endIdx;
				}
			};

			resolveInstances(m_pendingMainInstances, m_opaqueDrawStream.get(), context.globalDescriptorSet, true, useGpuInstancing);
			resolveInstances(m_pendingReflectionInstances, m_waterReflectionDrawStream.get(), context.reflectionGlobalDescriptorSet, false, false);
			resolveInstances(m_pendingRefractionInstances, m_waterRefractionDrawStream.get(), context.refractionGlobalDescriptorSet, false, false);
		}

		if (useMdi && !m_pendingMdi.empty())
		{
			struct BucketKey
			{
				Handle pipeline{};
				Handle set1DescriptorSet{};
				Handle vertexBuffer{};
				Handle indexBuffer{};

				bool operator<(const BucketKey& other) const noexcept
				{
					if (pipeline != other.pipeline)
						return pipeline < other.pipeline;
					if (set1DescriptorSet != other.set1DescriptorSet)
						return set1DescriptorSet < other.set1DescriptorSet;
					if (vertexBuffer != other.vertexBuffer)
						return vertexBuffer < other.vertexBuffer;
					return indexBuffer < other.indexBuffer;
				}
				bool operator==(const BucketKey& other) const noexcept
				{
					return pipeline == other.pipeline && set1DescriptorSet == other.set1DescriptorSet &&
						   vertexBuffer == other.vertexBuffer && indexBuffer == other.indexBuffer;
				}
			};

			// Sort entries deterministically by (pipeline, set1DescriptorSet, vertexBuffer, indexBuffer, objectId).
			std::sort(m_pendingMdi.begin(), m_pendingMdi.end(), [](const PendingMdiEntry& a, const PendingMdiEntry& b) {
				const BucketKey ka{a.pipeline, a.set1DescriptorSet, a.vertexBuffer, a.indexBuffer};
				const BucketKey kb{b.pipeline, b.set1DescriptorSet, b.vertexBuffer, b.indexBuffer};
				if (ka != kb)
					return ka < kb;
				return a.objectId < b.objectId;
			});

			std::vector<MultiDrawIndirectBucket> buckets;
			uint32_t							 runningFirstCommand = 0u;
			size_t								 idx = 0u;
			while (idx < m_pendingMdi.size() && buckets.size() < MAX_MDI_BUCKETS)
			{
				const BucketKey key{
					m_pendingMdi[idx].pipeline,
					m_pendingMdi[idx].set1DescriptorSet,
					m_pendingMdi[idx].vertexBuffer,
					m_pendingMdi[idx].indexBuffer,
				};
				size_t endIdx = idx + 1u;
				while (endIdx < m_pendingMdi.size())
				{
					const BucketKey nextKey{
						m_pendingMdi[endIdx].pipeline,
						m_pendingMdi[endIdx].set1DescriptorSet,
						m_pendingMdi[endIdx].vertexBuffer,
						m_pendingMdi[endIdx].indexBuffer,
					};
					if (nextKey != key)
						break;
					++endIdx;
				}

				const uint32_t bucketIndex = static_cast<uint32_t>(buckets.size());
				const uint32_t count = static_cast<uint32_t>(endIdx - idx);

				MultiDrawIndirectBucket bucket{};
				bucket.pipeline = m_pendingMdi[idx].pipeline;
				bucket.pipelineLayout = m_pendingMdi[idx].pipelineLayout;
				bucket.vertexBuffer = m_pendingMdi[idx].vertexBuffer;
				bucket.indexBuffer = m_pendingMdi[idx].indexBuffer;
				bucket.globalDescriptorSet = context.globalDescriptorSet;
				bucket.set1DescriptorSet = m_pendingMdi[idx].set1DescriptorSet;
				bucket.dynamicOffsets = context.globalDynamicOffsets;
				bucket.dynamicOffsetCount = context.globalDynamicOffsetCount;
				bucket.bucketIndex = bucketIndex;
				bucket.firstCommand = runningFirstCommand;
				bucket.maxDrawCount = count;

				for (size_t e = idx; e < endIdx; ++e)
				{
					const uint32_t objId = m_pendingMdi[e].objectId;
					if (objId < m_gpuObjects.size())
					{
						m_gpuObjects[objId].bucketIndex = bucketIndex;
						m_gpuObjects[objId].bucketFirstCommand = runningFirstCommand;
					}
				}

				buckets.push_back(bucket);
				runningFirstCommand += count;
				idx = endIdx;
			}

			if (idx < m_pendingMdi.size())
			{
				const size_t fallbackCount = m_pendingMdi.size() - idx;
				Logger::Log<WARNING>(
					"MDI bucket limit ({}) reached; falling back to per-packet indirect draws for {} object(s).",
					MAX_MDI_BUCKETS,
					fallbackCount);
				for (size_t e = idx; e < m_pendingMdi.size(); ++e)
					m_opaqueDrawStream->Draw(m_pendingMdi[e].fallbackPacket);
			}

			m_mdiBucketCount = static_cast<uint32_t>(buckets.size());
			m_opaqueDrawStream->SetMdiBuckets(std::move(buckets));
		}

		Metrics::AddCulledDrawCalls(culledDrawCalls);
		Metrics::AddDrawCalls(drawCalls, verticesRendered);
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

			if (useBindlessMdi)
			{
				const bool mdiChanged = (m_mdiObjects.size() != m_prevMdiObjects.size()) ||
										(!m_mdiObjects.empty() && std::memcmp(m_mdiObjects.data(), m_prevMdiObjects.data(), m_mdiObjects.size() * sizeof(MdiObjectData)) != 0);
				if (mdiChanged)
				{
					m_prevMdiObjects = m_mdiObjects;
					m_mdiObjectsDirty = true;
				}
			}
		}

		if (useInstancing)
		{
			const bool instChanged = (m_instanceData.size() != m_prevInstanceData.size()) ||
									 (!m_instanceData.empty() && std::memcmp(m_instanceData.data(), m_prevInstanceData.data(), m_instanceData.size() * sizeof(InstanceData)) != 0);
			if (instChanged)
			{
				m_prevInstanceData = m_instanceData;
				m_instanceDataDirty = true;
			}
		}
	}
}
