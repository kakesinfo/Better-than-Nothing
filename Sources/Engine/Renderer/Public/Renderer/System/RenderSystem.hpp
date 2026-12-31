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
#include <Data/Graphics/GpuCullData.hpp>
#include <Math/Matrix4.hpp>
#include <Math/Vector3.hpp>
#include <Renderer/RenderFrameSnapshot.hpp>
#include <RenderingDevice/DrawStream.hpp>
#include <RenderingDevice/Handle.hpp>

#include <array>
#include <memory>
#include <span>
#include <unordered_map>
#include <vector>

namespace BetterThanNothing
{
	class JobSystem;
	class ResourceManager;
	class Scene;

	// One mesh entity collected for the TLAS. The Renderer maps meshId to a
	// BLAS handle (cache lookup + creation stay GPU-side) and packs the
	// TlasInstanceDesc from the world matrix.
	struct TlasInstanceInput
	{
		ResourceId meshId = InvalidResourceId;
		Matrix4	   worldMatrix = Matrix4::Identity;
	};

	// Per-view inputs the Renderer owns and the RenderSystem needs to collect
	// draw packets: view-projection matrices (the system builds the cull
	// frustums from them), view flags/positions and descriptor set handles.
	struct RenderViewContext
	{
		Matrix4 mainViewProj = Matrix4::Identity;		// TAA-jittered, mesh culling
		Matrix4 reflectionViewProj = Matrix4::Identity; // mirrored water view
		bool												reflectionEnabled = false;
		bool												refractionEnabled = false;
		bool												grassEnabled = true;
		bool												gpuGrassActive = false;
		bool												gpuCullActive = true;
		bool												useMultiDrawIndirect = false;
		bool												enableInstancing = false;
		Vector3												cameraPosition = Vector3::Zero;
		Vector3												reflectionCameraPosition = Vector3::Zero;
		float												waterCameraCoverage = 0.0f;

		Handle												globalDescriptorSet{};
		Handle												reflectionGlobalDescriptorSet{};
		Handle												refractionGlobalDescriptorSet{};
		std::array<uint32_t, DrawPacket::MaxDynamicOffsets> globalDynamicOffsets{};
		uint32_t											globalDynamicOffsetCount = 0;
		Handle												pointLightDescriptorSet{};
		Handle												waterDescriptorSet{};
		Handle												forwardIblDescriptorSet{};
		Handle												bindlessSceneDescriptorSet{};
		Handle												cpuInstanceDescriptorSet{};
		Handle												gpuInstanceDescriptorSet{};
		Handle												reflectionGpuInstanceDescriptorSet{};
		Handle												refractionGpuInstanceDescriptorSet{};
	};

	// Mesh/draw-stream collection system: iterates the TransformComponent +
	// MeshComponent view, applies the grass/water/alpha/heavy-mesh filtering
	// rules, culls against the main and mirrored view frustums and fills the
	// draw streams. Also collects the TLAS instance list. Owns the draw streams
	// (pure CPU packet collectors); the Renderer consumes them for pass
	// execution and keeps all GPU work (BLAS/TLAS builds, descriptor writes,
	// buffer uploads). Scheduled by the Renderer inside RenderFrame because
	// collection consumes GPU-frame context (descriptor handles and
	// swap-chain-derived view matrices).
	class RenderSystem
	{
	public:
		static constexpr uint32_t kParallelThreshold = 1024u;
		static constexpr uint32_t kMinInstanceBatchSize = 2u;

		explicit RenderSystem(ResourceManager* resourceManager, JobSystem* jobSystem = nullptr);

		void												SetJobSystem(JobSystem* jobSystem) noexcept;
		void												CollectTlasInstances(Scene& scene);
		void												CollectTlasInstances(const RenderFrameSnapshot& snapshot);
		[[nodiscard]] const std::vector<TlasInstanceInput>& GetTlasInstances() const { return m_tlasInstancesScratch; }

		void BuildDrawStreams(Scene& scene, const RenderViewContext& context);
		void BuildDrawStreams(const RenderFrameSnapshot& snapshot, const RenderViewContext& context);

		void CommitFrameHistory(const RenderFrameSnapshot& snapshot);
		void ResetFrameHistory() noexcept;
		[[nodiscard]] Matrix4 ResolvePrevRenderWorldMatrix(const RenderableSnapshot& item, const Matrix4& currentRenderWorld) const noexcept;

		[[nodiscard]] static bool	  ShouldIncludeInAccelerationStructure(const bool isGrassChunk) noexcept { return !isGrassChunk; }
		[[nodiscard]] static bool	  ShouldIncludeInAccelerationStructure(const bool isGrassChunk, const float distanceSq, const bool grassCastRTShadows, const float rtShadowRadius) noexcept
		{
			if (!isGrassChunk)
				return true;
			if (!grassCastRTShadows || rtShadowRadius <= 0.0f)
				return false;
			return distanceSq <= rtShadowRadius * rtShadowRadius;
		}
		[[nodiscard]] static bool	  IntersectsClipFrustum(const Vector3& localMin, const Vector3& localMax, const Matrix4& worldMatrix, const Matrix4& viewProj) noexcept;
		[[nodiscard]] static uint32_t CompareCpuVsGpuVisibility(std::span<const uint8_t> cpuVisible, std::span<const uint32_t> gpuVisible, bool hiZEnabled) noexcept;
		[[nodiscard]] static float	  ComputeTessellationFactor(float distance, float minDistance, float maxDistance, float maxFactor) noexcept;
		[[nodiscard]] static uint32_t EstimateTessellatedTriangles(uint32_t baseTriangles, float tessFactor) noexcept;

		[[nodiscard]] const std::vector<GpuCullObjectData>& GetGpuObjects() const { return m_gpuObjects; }
		[[nodiscard]] bool									ConsumeGpuObjectsDirty();
		[[nodiscard]] const std::vector<MdiObjectData>&		GetMdiObjects() const { return m_mdiObjects; }
		[[nodiscard]] bool									ConsumeMdiObjectsDirty();
		[[nodiscard]] uint32_t								GetMdiBucketCount() const { return m_mdiBucketCount; }
		[[nodiscard]] const std::vector<InstanceData>&		GetInstanceData() const { return m_instanceData; }
		[[nodiscard]] bool									ConsumeInstanceDataDirty();
		[[nodiscard]] uint32_t								GetInstancedBatchCount() const { return m_instancedBatchCount; }
		[[nodiscard]] uint32_t								GetInstancedObjectCount() const { return m_instancedObjectCount; }
		[[nodiscard]] const std::vector<uint8_t>&			GetCpuFrustumVisible() const { return m_cpuFrustumVisible; }
		[[nodiscard]] uint32_t								GetCpuFrustumCulledOpaque() const { return m_cpuFrustumCulledOpaque; }
		[[nodiscard]] uint64_t								GetOpaqueSceneRebuildCount() const noexcept { return m_opaqueSceneRebuildCount; }

		[[nodiscard]] DrawStream* GetOpaqueStream() const { return m_opaqueDrawStream.get(); }
		[[nodiscard]] DrawStream* GetTransparentStream() const { return m_transparentDrawStream.get(); }
		[[nodiscard]] DrawStream* GetTransparentBeforeWaterStream() const { return m_transparentBeforeWaterDrawStream.get(); }
		[[nodiscard]] DrawStream* GetWaterStream() const { return m_waterDrawStream.get(); }
		[[nodiscard]] DrawStream* GetUnderwaterStream() const { return m_underwaterDrawStream.get(); }
		[[nodiscard]] DrawStream* GetWaterReflectionStream() const { return m_waterReflectionDrawStream.get(); }
		[[nodiscard]] DrawStream* GetWaterReflectionTransparentStream() const { return m_waterReflectionTransparentDrawStream.get(); }
		[[nodiscard]] DrawStream* GetWaterRefractionStream() const { return m_waterRefractionDrawStream.get(); }
		[[nodiscard]] DrawStream* GetWaterRefractionTransparentStream() const { return m_waterRefractionTransparentDrawStream.get(); }
		[[nodiscard]] DrawStream* GetWaterFoamStream() const { return m_waterFoamDrawStream.get(); }

	private:
		struct PendingMdiEntry
		{
			uint32_t   objectId = 0u;
			Handle	   pipeline{};
			Handle	   pipelineLayout{};
			Handle	   set1DescriptorSet{};
			Handle	   vertexBuffer{};
			Handle	   indexBuffer{};
			bool	   usesBindlessSet1 = false;
			DrawPacket fallbackPacket{};
			bool	   fallbackUsesPointLightSet2 = false;
			bool	   fallbackUsesForwardIblSet3 = false;
		};

		struct PendingInstanceEntry
		{
			uint32_t   itemOrder = 0u;
			uint32_t   gpuObjectId = UINT32_MAX;
			ResourceId meshId = InvalidResourceId;
			ResourceId materialId = InvalidResourceId;
			Handle	   instancedPipeline{};
			Handle	   instancedPipelineLayout{};
			Handle	   materialDescriptorSet{};
			Handle	   vertexBuffer{};
			Handle	   indexBuffer{};
			uint32_t   indexCount = 0u;
			uint32_t   firstIndex = 0u;
			int32_t	   vertexOffset = 0;
			uint32_t   vertexCount = 0u;
			Matrix4	   worldMatrix = Matrix4::Identity;
			Matrix4	   prevWorldMatrix = Matrix4::Identity;
			float	   distanceToCamera = 0.0f;
			DrawPacket fallbackPacket{};
			bool	   fallbackUsesPointLightSet2 = false;
			bool	   fallbackUsesForwardIblSet3 = false;
			bool	   canUseMdiFallback = false;
			Handle	   mdiPipeline{};
			Handle	   mdiPipelineLayout{};
			uint32_t   mdiMaterialIndex = 0u;
		};

		struct CachedRenderableMeta
		{
			uint32_t		entityId = RenderableSnapshot::InvalidEntityId;
			uint32_t		teleportGeneration = 0u;
			ResourceId		meshId = InvalidResourceId;
			ResourceId		materialId = InvalidResourceId;
			ResourceId		textureId = InvalidResourceId;
			RenderableFlags flags = RenderableFlags::None;
			Matrix4			worldMatrix = Matrix4::Identity;
			Matrix4			prevRenderWorld = Matrix4::Identity;
			uint32_t		gpuObjectId = UINT32_MAX;
			uint32_t		instanceSourceIndex = UINT32_MAX;
			uint32_t		directOpaquePacketIndex = UINT32_MAX;
			bool			isMdiObject = false;
			bool			isTerrainMdi = false;
			bool			isTerrainChunk = false;
		};

		struct CachedMdiBucketTemplate
		{
			MultiDrawIndirectBucket bucket{};
			bool					usesBindlessSet1 = false;
		};

		struct CachedInstancedPacketTemplate
		{
			DrawPacket packet{};
		};

		struct CachedDirectOpaquePacketTemplate
		{
			DrawPacket packet{};
			bool	   usesPointLightSet2 = false;
			bool	   usesForwardIblSet3 = false;
		};

		struct CachedTerrainChunk
		{
			size_t	 itemIndex = 0u;
			uint32_t baseTriangles = 0u;
			Vector3	 localCenter = Vector3::Zero;
		};

		struct WarmDirtyUpdate
		{
			size_t	 itemIndex = 0u;
			Matrix4	 worldMatrix = Matrix4::Identity;
			Matrix4	 prevRenderWorld = Matrix4::Identity;
			uint32_t teleportGeneration = 0u;
			bool	 worldChanged = false;
			bool	 prevChanged = false;
		};

		struct WarmChunkScratch
		{
			std::vector<WarmDirtyUpdate> dirtyUpdates;
			bool						 topologyDirty = false;

			void Clear() noexcept
			{
				dirtyUpdates.clear();
				topologyDirty = false;
			}
		};

		struct ChunkOutput
		{
			std::vector<DrawPacket>						  opaque;
			std::vector<DrawPacket>						  transparent;
			std::vector<DrawPacket>						  transparentBeforeWater;
			std::vector<DrawPacket>						  water;
			std::vector<DrawPacket>						  underwater;
			std::vector<DrawPacket>						  waterReflection;
			std::vector<DrawPacket>						  waterReflectionTransparent;
			std::vector<DrawPacket>						  waterRefraction;
			std::vector<DrawPacket>						  waterRefractionTransparent;
			std::vector<DrawPacket>						  waterFoam;
			std::vector<GpuCullObjectData>				  gpuObjects;
			std::vector<MdiObjectData>					  mdiObjects;
			std::vector<PendingMdiEntry>				  pendingMdi;
			std::vector<PendingInstanceEntry>			  pendingMainInstances;
			std::vector<PendingInstanceEntry>			  pendingReflectionInstances;
			std::vector<PendingInstanceEntry>			  pendingRefractionInstances;
			std::vector<CachedDirectOpaquePacketTemplate> directOpaquePackets;
			std::vector<uint32_t>						  directOpaqueGpuObjIndices;
			std::vector<size_t>							  nonOpaqueIndices;
			std::vector<size_t>							  overflowIndices;
			std::vector<CachedTerrainChunk>				  terrainChunks;
			uint32_t									  cpuFrustumCulledOpaque = 0u;
			uint32_t									  culledDrawCalls = 0u;
			uint32_t									  drawCalls = 0u;
			uint32_t									  verticesRendered = 0u;
			uint32_t									  tessBaseTriangles = 0u;
			uint32_t									  tessSubdividedTriangles = 0u;
			uint32_t									  tessTerrainChunks = 0u;
			uint32_t									  tessWaterChunks = 0u;

			void Clear() noexcept
			{
				opaque.clear();
				transparent.clear();
				transparentBeforeWater.clear();
				water.clear();
				underwater.clear();
				waterReflection.clear();
				waterReflectionTransparent.clear();
				waterRefraction.clear();
				waterRefractionTransparent.clear();
				waterFoam.clear();
				gpuObjects.clear();
				mdiObjects.clear();
				pendingMdi.clear();
				pendingMainInstances.clear();
				pendingReflectionInstances.clear();
				pendingRefractionInstances.clear();
				directOpaquePackets.clear();
				directOpaqueGpuObjIndices.clear();
				nonOpaqueIndices.clear();
				overflowIndices.clear();
				terrainChunks.clear();
				cpuFrustumCulledOpaque = 0u;
				culledDrawCalls = 0u;
				drawCalls = 0u;
				verticesRendered = 0u;
				tessBaseTriangles = 0u;
				tessSubdividedTriangles = 0u;
				tessTerrainChunks = 0u;
				tessWaterChunks = 0u;
			}
		};

		ResourceManager* m_resourceManager = nullptr;
		JobSystem*		 m_jobSystem = nullptr;

		std::unique_ptr<DrawStream> m_opaqueDrawStream;
		std::unique_ptr<DrawStream> m_transparentDrawStream;
		std::unique_ptr<DrawStream> m_transparentBeforeWaterDrawStream;
		std::unique_ptr<DrawStream> m_waterDrawStream;
		std::unique_ptr<DrawStream> m_underwaterDrawStream;
		std::unique_ptr<DrawStream> m_waterReflectionDrawStream;
		std::unique_ptr<DrawStream> m_waterReflectionTransparentDrawStream;
		std::unique_ptr<DrawStream> m_waterRefractionDrawStream;
		std::unique_ptr<DrawStream> m_waterRefractionTransparentDrawStream;
		std::unique_ptr<DrawStream> m_waterFoamDrawStream;

		struct RenderTransformHistoryEntry
		{
			Matrix4	 worldMatrix = Matrix4::Identity;
			uint32_t teleportGeneration = 0u;
		};

		std::vector<TlasInstanceInput>			  m_tlasInstancesScratch;
		std::vector<GpuCullObjectData>			  m_gpuObjects;
		std::vector<GpuCullObjectData>			  m_prevGpuObjects;
		std::vector<MdiObjectData>				  m_mdiObjects;
		std::vector<MdiObjectData>				  m_prevMdiObjects;
		std::vector<PendingMdiEntry>			  m_pendingMdi;
		std::vector<InstanceData>				  m_instanceData;
		std::vector<InstanceData>				  m_prevInstanceData;
		std::vector<PendingInstanceEntry>		  m_pendingMainInstances;
		std::vector<PendingInstanceEntry>		  m_pendingReflectionInstances;
		std::vector<PendingInstanceEntry>		  m_pendingRefractionInstances;
		std::vector<uint8_t>					  m_cpuFrustumVisible;
		std::vector<ChunkOutput>				  m_chunkScratch;
		std::unordered_map<ResourceId, ResourceId> m_fallbackMaterialsScratch;
		std::unordered_map<uint32_t, RenderTransformHistoryEntry> m_prevRenderWorldMatrices;
		std::unordered_map<uint32_t, RenderTransformHistoryEntry> m_currRenderWorldMatrices;
		std::vector<Matrix4>									  m_resolvedWorldMatrices;
		std::vector<uint8_t>									  m_resolvedWorldMatrixValid;
		bool													  m_hasResolvedWorldMatrices = false;
		RenderFrameSnapshot						  m_snapshotScratch;
		bool													  m_opaqueSceneCacheValid = false;
		uint64_t												  m_opaqueSceneConfigSig = 0u;
		std::vector<CachedRenderableMeta>						  m_cachedRenderableMeta;
		std::vector<size_t>										  m_cachedNonOpaqueIndices;
		std::vector<size_t>										  m_coldOverflowIndicesScratch;
		std::vector<CachedTerrainChunk>							  m_cachedTerrainChunks;
		std::vector<CachedMdiBucketTemplate>					  m_cachedMdiBuckets;
		std::vector<CachedInstancedPacketTemplate>				  m_cachedInstancedPackets;
		std::vector<CachedDirectOpaquePacketTemplate>			  m_cachedDirectOpaquePackets;
		std::vector<WarmChunkScratch>							  m_warmChunkScratch;
		std::vector<MultiDrawIndirectBucket>					  m_replayBucketsScratch;
		uint64_t												  m_opaqueSceneRebuildCount = 0u;
		bool									  m_gpuObjectsDirty = true;
		bool									  m_mdiObjectsDirty = true;
		bool									  m_instanceDataDirty = true;
		uint32_t								  m_mdiBucketCount = 0u;
		uint32_t								  m_instancedBatchCount = 0u;
		uint32_t								  m_instancedObjectCount = 0u;
		uint32_t								  m_cpuFrustumCulledOpaque = 0u;
	};
}
