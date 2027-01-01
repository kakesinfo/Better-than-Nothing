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

#include "RenderFrameSnapshot.hpp"
#include "RenderPass.hpp"
#include "RenderingDevice/Handle.hpp"
#include <Common/RenderSettings.hpp>
#include <Common/ResourceId.hpp>
#include <Data/Graphics/GpuCullData.hpp>
#include <Data/Graphics/WaterViewData.hpp>
#include <Math/Matrix4.hpp>
#include <Math/Vector2.hpp>
#include <RenderingDevice/SamplerDescription.hpp>
#include <RenderingDevice/Types.hpp>
#include <array>
#include <atomic>
#include <chrono>
#include <memory>
#include <unordered_map>
#include <vector>

namespace BetterThanNothing
{
	class ResourceManager;
	class RenderingDevice;
	class StartupProgressTracker;
	class Scene;
	class Editor;
	class GrassSystem;
	class LightSystem;
	class RenderSystem;
	class WaterSystem;
	struct GlobalUniformData;
	struct TlasInstanceDesc;
	struct BindlessTextureEntry;
	struct BindlessMaterialData;

	struct AtmosphereLutSpec
	{
		uint32_t	  width = 0;
		uint32_t	  height = 0;
		TextureFormat format = TextureFormat::Undefined;
	};

	class Renderer final
	{
	public:
		explicit Renderer(RenderingDevice* renderingDevice, ResourceManager* resourceManager, Editor* editor, bool deferInit = false);
		~Renderer();

		Renderer(const Renderer&) = delete;
		Renderer& operator=(const Renderer&) = delete;
		Renderer(Renderer&&) = delete;
		Renderer& operator=(Renderer&&) = delete;

		static std::unique_ptr<Renderer> Create(RenderingDevice* renderingDevice, ResourceManager* resourceManager, Editor* editor, bool deferInit = false);

		void InitializeDeferred(StartupProgressTracker* progress = nullptr, const std::atomic<bool>* cancelFlag = nullptr);
		[[nodiscard]] bool IsInitialized() const noexcept { return m_initialized.load(std::memory_order_acquire); }
		bool RenderLoadingFrame();

		[[nodiscard]] static float				Halton(uint32_t index, uint32_t base);
		[[nodiscard]] static Vector2			ComputeTaaJitterNdc(uint32_t frameIndex, uint32_t width, uint32_t height);
		[[nodiscard]] static uint32_t			ComputeRTShadowTileCount(uint32_t width, uint32_t height);
		[[nodiscard]] static size_t				AlignUniformBufferStride(size_t elementSize, size_t minAlignment) noexcept;
		[[nodiscard]] static SamplerDescription MakePointBorderWhiteSamplerDesc();
		[[nodiscard]] static SamplerDescription MakeSkyViewSamplerDesc();
		[[nodiscard]] static SamplerDescription MakeCloudCoverageSamplerDesc();
		[[nodiscard]] static SamplerDescription MakeCloudNoise3DSamplerDesc();

		[[nodiscard]] static AtmosphereLutSpec GetTransmittanceLutSpec();
		[[nodiscard]] static AtmosphereLutSpec GetMultiScatteringLutSpec();
		[[nodiscard]] static AtmosphereLutSpec GetSkyViewLutSpec();
		[[nodiscard]] static AtmosphereLutSpec GetIrradianceLutSpec();
		[[nodiscard]] static AtmosphereLutSpec GetGroundIrradianceLutSpec();
		[[nodiscard]] static AtmosphereLutSpec GetPrefilteredEnvLutSpec();
		[[nodiscard]] static AtmosphereLutSpec GetBrdfLutSpec();

		void AddPass(std::unique_ptr<IRenderPass> pass);
		bool RenderFrame(const RenderFrameSnapshot& snapshot);

	private:
		void CreateGlobalUniformBuffers();
		void CreateGlobalUniformDescriptorSets();
		auto GetGlobalUniformBuffer(uint32_t frameIndex) const -> GlobalUniformData*;
		auto GetWaterReflectionUniformBuffer(uint32_t frameIndex) const -> GlobalUniformData*;
		auto GetWaterRefractionUniformBuffer(uint32_t frameIndex) const -> GlobalUniformData*;
		auto GetWaterClipBuffer(uint32_t viewIndex, uint32_t frameIndex) const -> WaterClipData*;
		auto GetWaterViewBuffer(uint32_t frameIndex) const -> WaterViewData*;

		void CreatePointLightBuffers();
		void CreatePointLightDescriptorSets();
		void CreateInstanceBuffers();
		void DestroyInstanceBuffers();
		void EnsureInstanceBufferCapacity(uint32_t requiredInstances);
		void SyncInstanceDataBuffer(uint32_t frameIndex);
		void CreateGpuCullBuffers();
		void DestroyGpuCullBuffers();
		void CreateBindlessResources();
		void DestroyBindlessResources();
		void SyncBindlessResources(uint32_t frameIndex);
		[[nodiscard]] bool IsGpuCullActive(uint32_t frameIndex) const noexcept;
		void CreateGrassGpuResources();
		void DestroyGrassGpuResources();
		void CreateLightTileBuffers();
		void DestroyLightTileBuffers();
		void CreateBloomTargets(uint32_t width, uint32_t height);
		void DestroyBloomTargets();

		void EnsureRenderTargets(uint32_t width, uint32_t height);
		void DestroyRenderTargets();
		void EnsureEditorViewportTarget(uint32_t width, uint32_t height);
		void DestroyEditorViewportTarget();
		void CreateAtmosphereLuts();
		void DestroyAtmosphereLuts();
		void CreateCloudTextures();
		void DestroyCloudTextures();
		void EnsureCloudShadowMap(uint32_t resolution);
		void DestroyCloudShadowMap();
		void CreateFroxelAPTargets();
		void DestroyFroxelAPTargets();
		void CreateWaterReflectionCloudTargets();
		void DestroyWaterReflectionCloudTargets();
		void UpdateCloudShadowViewProj(const Vector3& cameraPos, const Vector3& sunDir, float worldSizeM, uint32_t resolution, Matrix4& outViewProj);

		struct PreparedCpuFrame
		{
			bool	 valid = false;
			bool	 tlasInstancesCollected = false;
			uint32_t width = 0;
			uint32_t height = 0;
			uint32_t frameIndex = 0;
			float	 elapsedTime = 0.0f;
			float	 deltaTime = 1.0f / 60.0f;
			float	 taaJitterOffsetUvX = 0.0f;
			float	 taaJitterOffsetUvY = 0.0f;
			Matrix4	 viewMatrix = Matrix4::Identity;
			Matrix4	 projMatrix = Matrix4::Identity;
			Matrix4	 unjitteredViewProj = Matrix4::Identity;
			Matrix4	 jitteredProj = Matrix4::Identity;
			Matrix4	 viewProj = Matrix4::Identity;
			Vector3	 cameraPosition = Vector3::Zero;
		};

		PreparedCpuFrame PrepareCpuFrame(const RenderFrameSnapshot& snapshot, uint32_t renderWidth, uint32_t renderHeight, uint32_t frameIndex);
		void			 BuildDrawStreams(const RenderFrameSnapshot& snapshot, uint32_t frameIndex, bool tlasValid, const PreparedCpuFrame& prepared);
		bool			 BuildAccelerationStructures(const RenderFrameSnapshot& snapshot, uint32_t frameIndex, bool tlasInstancesPrecollected);

		RenderingDevice*			  m_renderingDevice = nullptr;
		ResourceManager*			  m_resourceManager = nullptr;
		Editor*						  m_editor = nullptr;
		std::atomic<bool>			  m_initialized{false};
		std::unique_ptr<RenderSystem> m_renderSystem;
		std::unique_ptr<LightSystem>  m_lightSystem;
		std::unique_ptr<WaterSystem>  m_waterSystem;
		std::unique_ptr<GrassSystem>  m_grassSystem;

		std::vector<std::unique_ptr<IRenderPass>> m_passes;

		Handle m_colorTarget{};
		Handle m_depthTarget{};
		Handle m_gbufferAlbedo{};
		Handle m_gbufferNormal{};
		Handle m_gbufferMaterial{};
		Handle m_gbufferMotion{};
		Handle m_gbufferEmissive{};
		Handle m_prevDepthTarget{};
		Handle m_prevNormalTarget{};
		Handle m_hdrColor{};
		// Dedicated half-res temporal volumetric cloud targets (issue #52, #63, #73).
		Handle				   m_cloudHalfTarget{};
		Handle				   m_cloudHalfDepthTarget{};
		Handle				   m_cloudHistory[2]{};
		Handle				   m_cloudHistoryDepth[2]{};
		uint32_t			   m_cloudHalfWidth = 0;
		uint32_t			   m_cloudHalfHeight = 0;
		bool				   m_cloudHistoryValid = false;
		ECloudQualityPreset	   m_lastCloudQualityPreset = ECloudQualityPreset::High;

		Handle				   m_apFroxelVolume[2]{};
		std::vector<Handle>	   m_apFroxelDescriptorSets;

		Handle				   m_cloudShadowMap{};
		uint32_t			   m_cloudShadowMapRes = 0;
		uint32_t			   m_cloudShadowMapMipLevels = 6;
		bool				   m_cloudShadowFullUpdate = true;
		Handle				   m_cloudShadowMapDescriptorSet{};
		std::array<Handle, 6>  m_cloudShadowBlurDescriptorSets{};

		Handle				   m_waterReflectionCloudTargets[2]{};
		std::vector<Handle>	   m_waterReflectionCloudDescriptorSets;
		Handle					   m_waterSceneColorCopy{};
		Handle					   m_waterDepthCopy{};
		Handle					   m_waterUnderwaterColor{};
		Handle					   m_waterUnderwaterDepth{};
		WaterOffscreenTargets	   m_waterReflectionTargets{};
		WaterOffscreenTargets	   m_waterRefractionTargets{};
		Handle					   m_waterFoamCurrent{};
		Handle					   m_waterFoamHistory{};
		ResourceId				   m_waterFoamTextureId = InvalidResourceId;
		Handle					   m_waterFoamTexture{};
		Handle					   m_taaHistory[2]{};
		Handle					   m_rcasResolved{};
		FfxShadowDenoiserResources m_rtShadowDenoiser{};
		Handle					   m_sssOutput{};
		AODenoiserResources		   m_aoDenoiser{};
		Handle					   m_aoRaw{};
		Handle					   m_aoDenoised{};
		Handle					   m_transmittanceLUT{};
		Handle					   m_multiScatteringLUT{};
		Handle					   m_skyViewLUT{};
		Handle					   m_irradianceLUT{};
		Handle					   m_groundIrradianceLUT{};
		Handle					   m_prefilteredEnvLUT{};
		Handle					   m_brdfLUT{};
		Handle					   m_cloudCoverageTex{};
		Handle					   m_cloudNoise3DTex{};

		// Editor viewport offscreen target (issue #60 C, debug builds only).
		// Receives the final tonemapped scene when the editor is active;
		// displayed inside the docked Viewport ImGui window.
		Handle	 m_editorViewportTarget{};
		uint32_t m_editorViewportWidth = 0;
		uint32_t m_editorViewportHeight = 0;

		// Active render dimensions (issue #60 C3): when the editor viewport is
		// active, all render targets and the camera projection use the viewport
		// dimensions instead of the swapchain extent, so the aspect ratio stays
		// correct regardless of the docked viewport's shape.
		uint32_t m_renderWidth = 0;
		uint32_t m_renderHeight = 0;
		bool	 m_editorViewportActive = false;

		// Resize debounce (issue #60): during an interactive viewport drag,
		// the requested size changes every frame. Recreating all render
		// targets each frame causes GPU pipeline stalls (WaitIdle). We
		// debounce by only applying size changes that have been stable for
		// kResizeDebounceFrames consecutive frames.
		static constexpr uint32_t kResizeDebounceFrames = 3;
		uint32_t				  m_pendingRenderWidth = 0;
		uint32_t				  m_pendingRenderHeight = 0;
		uint32_t				  m_resizeStableFrames = 0;
		uint32_t				  m_temporalReadIndex = 0;
		uint64_t				  m_lastSwapChainGeneration = 0;
		Matrix4					  m_prevUnjitteredViewProj = Matrix4::Identity;
		float					  m_taaJitterOffsetUvX = 0.0f;
		float					  m_taaJitterOffsetUvY = 0.0f;
		Matrix4					  m_denoiserProjection = Matrix4::Identity;
		Matrix4					  m_denoiserInverseProjection = Matrix4::Identity;
		Matrix4					  m_denoiserInverseViewProj = Matrix4::Identity;
		Matrix4					  m_denoiserPreviousView = Matrix4::Identity;
		Matrix4					  m_denoiserCurrentView = Matrix4::Identity;
		Vector3					  m_denoiserCameraPosition{};
		bool					  m_resetShadowHistory = true;
		uint32_t				  m_frameIndex = 0;
		bool					  m_waterFoamTargetsNeedClear = true;

		Handle				  m_globalUniformBuffer{};
		Handle				  m_globalDescriptorSet{};
		Handle				  m_waterReflectionUniformBuffer{};
		Handle				  m_waterRefractionUniformBuffer{};
		Handle				  m_waterReflectionGlobalDescriptorSet{};
		Handle				  m_waterRefractionGlobalDescriptorSet{};
		std::array<Handle, 3> m_waterClipBuffers{}; // main, reflection, refraction
		size_t				  m_globalUniformAlignedStride = 0;
		size_t				  m_waterClipAlignedStride = 0;
		std::vector<Handle>	  m_waterViewBuffers;
		std::vector<Handle>				   m_pointLightBuffer;
		std::vector<Handle>				   m_pointLightDescriptorSets;
		std::vector<Handle>				   m_deferredDescriptorSets;
		std::vector<Handle>				   m_waterReflectionDeferredDescriptorSets;
		std::vector<Handle>				   m_waterReflectionSkyDescriptorSets;
		std::vector<Handle>				   m_waterRefractionDeferredDescriptorSets;
		std::vector<Handle>				   m_tileLightCountBuffers;
		std::vector<Handle>				   m_tileLightIndexBuffers;
		uint32_t						   m_lightTileCountX = 0;
		uint32_t						   m_lightTileCountY = 0;
		std::vector<Handle>				   m_bloomTargetsA;
		std::vector<Handle>				   m_bloomTargetsB;
		std::vector<Handle>				   m_bloomPrefilterDescriptorSets;
		std::vector<Handle>				   m_bloomBlurHDescriptorSets;
		std::vector<Handle>				   m_bloomBlurVDescriptorSets;
		std::vector<Handle>				   m_taaDescriptorSets[2];
		std::vector<Handle>				   m_tonemapDescriptorSets[2];
		std::vector<Handle>				   m_rcasDescriptorSets[2];
		struct FfxShadowDescriptorSets
		{
			std::vector<Handle> prepare;
			std::vector<Handle> classify[2];
			std::vector<Handle> filter[3];
		};

		std::vector<Handle>		m_rtShadowTraceDescriptorSets;
		FfxShadowDescriptorSets m_rtShadowDescriptors{};
		// AO continuous denoiser: one temporal set + one set per A-Trous step,
		// per frame in flight (descriptor updates are immediate, so dispatches
		// sharing a command buffer must not share a set with different resources).
		std::vector<Handle> m_aoDenoiseTemporalDescriptorSets;
		std::vector<Handle> m_aoDenoiseFilterDescriptorSets[3];
		std::vector<Handle> m_sssDescriptorSets;
		std::vector<Handle> m_rtaoDescriptorSets;
		std::vector<Handle> m_gtaoDescriptorSets;
		Handle				m_skyBrdfDescriptorSet{};
		Handle				m_skyTransmittanceDescriptorSet{};
		Handle				m_skyMultiScatteringDescriptorSet{};
		Handle				m_skyViewDescriptorSet{};
		Handle				m_skyIrradianceDescriptorSet{};
		Handle				m_skyGroundIrradianceDescriptorSet{};
		Handle				m_skyPrefilterDescriptorSet{};
		Handle				m_forwardIblDescriptorSet{};
		std::vector<Handle> m_skyRenderDescriptorSets;
		std::vector<Handle> m_cloudRaymarchDescriptorSets;
		std::vector<Handle> m_cloudReprojectDescriptorSets;
		std::vector<Handle> m_cloudCompositeDescriptorSets;
		std::vector<Handle> m_waterDescriptorSets;
		std::vector<Handle> m_waterUnderwaterCompositeDescriptorSets;
		Vector3				m_lightDirection{0.0f, -1.0f, 0.0f};
		Handle				m_computeNearestSampler{};
		Handle				m_linearClampSampler{};
		Handle				m_waterFoamSampler{};
		Handle				m_pointBorderWhiteSampler{};
		Handle				m_skyViewSampler{};
		Handle				m_cloudCoverageSampler{};
		Handle				m_cloudNoise3DSampler{};

		bool								   m_rtSupported = false;
		bool								   m_tessellationSupported = false;
		bool								   m_mdiSupported = false;
		bool								   m_drawIndirectFirstInstanceSupported = false;
		ResourceId							   m_boundWaterHeightfieldId = InvalidResourceId;
		std::unordered_map<ResourceId, Handle> m_blasCache;
		std::vector<Handle>					   m_tlasHandles;
		std::vector<Handle>					   m_tlasScratchBuffers;
		std::vector<Handle>					   m_tlasInstanceBuffers;
		std::vector<TlasInstanceDesc>		   m_tlasInstancesScratch;

		// GPU-driven culling & Hi-Z pyramid (issue #70).
		Handle				m_hiZPyramid{};
		uint32_t			m_hiZWidth = 0;
		uint32_t			m_hiZHeight = 0;
		uint32_t			m_hiZMipLevels = 1;
		bool				m_hiZValid = false;
		Handle				m_hiZCopyDescriptorSet{};
		std::vector<Handle> m_hiZDownsampleDescriptorSets;

		struct GpuCullViewBuffers
		{
			std::vector<Handle> uniformBuffers;
			std::vector<Handle> perObjectIndirectBuffers;
			std::vector<Handle> compactedIndirectBuffers;
			std::vector<Handle> countBuffers;
			std::vector<Handle> instancedIndirectBuffers;
			std::vector<Handle> gpuVisibleInstanceBuffers;
			std::vector<Handle> gpuInstanceDescriptorSets;
			std::vector<Handle> statsBuffers;
			std::vector<Handle> visibilityBuffers;
			std::vector<Handle> descriptorSets;
		};
		std::vector<Handle>				  m_instanceDataBuffers;
		std::vector<bool>				  m_instanceDataBufferDirty;
		std::vector<Handle>				  m_cpuInstanceDescriptorSets;
		uint32_t						  m_instanceBufferCapacity = 0u;
		std::vector<Handle>				  m_gpuCullObjectBuffers;
		std::vector<bool>				  m_gpuCullObjectBufferDirty;
		struct GpuCullValidationSlot
		{
			std::vector<uint8_t> cpuVisible;
			bool				 hiZUsed = false;
			uint32_t			 objectCount = 0u;
		};
		std::array<GpuCullViewBuffers, 3>  m_gpuCullViews; // 0 = main, 1 = water reflection, 2 = water refraction
		std::vector<GpuCullValidationSlot> m_gpuCullValidationSlots;
		bool							  m_gpuCullFrozen = false;
		Matrix4							  m_frozenViewProj = Matrix4::Identity;
		Matrix4							  m_frozenPrevViewProj = Matrix4::Identity;
		Matrix4							  m_gpuCullPrevMainView = Matrix4::Identity;
		Vector3							  m_gpuCullPrevMainPos{};
		bool							  m_hasGpuCullPrevCamera = false;
		float							  m_lastGpuCullCpuTimeMs = 0.0f;

		// Multi-Draw Indirect & bindless materials (issue #97).
		std::vector<Handle>					   m_mdiObjectBuffers;
		std::vector<bool>					   m_mdiObjectBufferDirty;
		std::vector<Handle>					   m_bindlessMaterialBuffers;
		std::vector<uint64_t>				   m_syncedBindlessMaterialVersion;
		std::vector<uint32_t>				   m_syncedBindlessMaterialCount;
		std::vector<uint64_t>				   m_syncedBindlessMaterialEpoch;
		std::vector<Handle>					   m_bindlessDescriptorSets;
		std::vector<uint32_t>				   m_syncedBindlessTextureCount;
		std::vector<uint64_t>				   m_syncedBindlessTextureVersion;
		std::vector<uint64_t>				   m_syncedBindlessTextureEpoch;
		std::vector<BindlessTextureEntry>	   m_bindlessTextureScratch;
		std::vector<std::pair<Handle, Handle>> m_bindlessTexturePairsScratch;
		std::vector<BindlessMaterialData>	   m_bindlessMaterialScratch;

		// GPU-driven instanced & responsive grass resources (issue #57).
		Handle								  m_grassPatchBuffer{};
		std::array<Handle, 2>				  m_grassSimStateBuffers{};
		uint32_t							  m_grassSimPingPong = 0u;
		Handle								  m_grassBladeVertexBuffer{};
		Handle								  m_grassBladeIndexBuffer{};
		ResourceId							  m_grassBladeMeshId = InvalidResourceId;
		uint32_t							  m_grassBladeIndexCount = 0u;
		uint32_t							  m_grassBladeFirstIndex = 0u;
		int32_t								  m_grassBladeVertexOffset = 0;
		std::vector<Handle>					  m_grassUniformBuffers;
		std::vector<Handle>					  m_grassVisibleBladeBuffers;
		std::vector<Handle>					  m_grassIndirectBuffers;
		std::vector<Handle>					  m_grassStatsBuffers;
		std::array<std::vector<Handle>, 2>	  m_grassComputeDescriptorSets;
		std::vector<Handle>					  m_grassRenderDescriptorSets;
		ResourceId							  m_grassBoundHeightfieldTexId = InvalidResourceId;
		ResourceId							  m_grassBoundDensityMapTexId = InvalidResourceId;
		Matrix4								  m_grassPrevJitteredViewProj = Matrix4::Identity;
		bool								  m_grassHasPrevCamera = false;
		Matrix4								  m_grassPrevMainView = Matrix4::Identity;
		Vector3								  m_grassPrevMainPos{};
		bool								  m_grassSimNeedsReset = true;
		bool								  m_grassGpuReady = false;

		std::chrono::steady_clock::time_point m_startTime = std::chrono::steady_clock::now();
		std::chrono::steady_clock::time_point m_lastRenderWallTime = std::chrono::steady_clock::now();
		float								  m_accumulatedRenderTime = 0.0f;
		float								  m_lastFrameElapsedSeconds = 0.0f;
		float								  m_prevRenderedWindTime = 0.0f;
		bool								  m_hasPrevRenderedWindTime = false;
		Vector3								  m_prevRenderedCloudWindOffset = Vector3::Zero;
		bool								  m_hasPrevRenderedCloudWindOffset = false;
		bool								  m_prevWindValid = false;

		RenderSettingsData m_activeRenderSettings{};
	};
}
