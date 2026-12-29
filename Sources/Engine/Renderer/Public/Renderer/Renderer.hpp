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

#include "RenderPass.hpp"
#include "RenderingDevice/Handle.hpp"
#include <Common/ResourceId.hpp>
#include <Data/Graphics/LightData.hpp>
#include <Data/Graphics/WaterViewData.hpp>
#include <Math/Matrix4.hpp>
#include <RenderingDevice/SamplerDescription.hpp>
#include <RenderingDevice/Types.hpp>
#include <array>
#include <chrono>
#include <memory>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace BetterThanNothing
{
	class ResourceManager;
	class RenderingDevice;
	class Scene;
	class Editor;
	class DrawStream;
	class Frustum;
	struct GlobalUniformData;
	struct TlasInstanceDesc;

	struct AtmosphereLutSpec
	{
		uint32_t	  width = 0;
		uint32_t	  height = 0;
		TextureFormat format = TextureFormat::Undefined;
	};

	class Renderer final
	{
	public:
		explicit Renderer(RenderingDevice* renderingDevice, ResourceManager* resourceManager, Editor* editor);
		~Renderer();

		Renderer(const Renderer&) = delete;
		Renderer& operator=(const Renderer&) = delete;
		Renderer(Renderer&&) = delete;
		Renderer& operator=(Renderer&&) = delete;

		static std::unique_ptr<Renderer> Create(RenderingDevice* renderingDevice, ResourceManager* resourceManager, Editor* editor);

		[[nodiscard]] static float				Halton(uint32_t index, uint32_t base);
		[[nodiscard]] static uint32_t			ComputeRTShadowTileCount(uint32_t width, uint32_t height);
		[[nodiscard]] static SamplerDescription MakePointBorderWhiteSamplerDesc();
		[[nodiscard]] static SamplerDescription MakeSkyViewSamplerDesc();

		[[nodiscard]] static AtmosphereLutSpec GetTransmittanceLutSpec();
		[[nodiscard]] static AtmosphereLutSpec GetMultiScatteringLutSpec();
		[[nodiscard]] static AtmosphereLutSpec GetSkyViewLutSpec();
		[[nodiscard]] static AtmosphereLutSpec GetIrradianceLutSpec();
		[[nodiscard]] static AtmosphereLutSpec GetPrefilteredEnvLutSpec();
		[[nodiscard]] static AtmosphereLutSpec GetBrdfLutSpec();
		[[nodiscard]] static bool			   ShouldIncludeInAccelerationStructure(bool isGrassChunk) noexcept { return !isGrassChunk; }

		void AddPass(std::unique_ptr<IRenderPass> pass);
		void RenderFrame(Scene* scene);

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
		void CreateLightTileBuffers();
		void DestroyLightTileBuffers();
		void CreateBloomTargets(uint32_t width, uint32_t height);
		void DestroyBloomTargets();

		void EnsureRenderTargets();
		void DestroyRenderTargets();
		void CreateAtmosphereLuts();
		void DestroyAtmosphereLuts();

		void	 BuildDrawStreams(Scene* scene, uint32_t frameIndex, bool tlasValid);
		bool	 BuildAccelerationStructures(Scene* scene, uint32_t frameIndex);
		uint32_t UploadLights(const Scene* scene, uint32_t frameIndex, const Frustum& cullFrustum, const Vector3& cameraPosition) const;

		RenderingDevice*			m_renderingDevice = nullptr;
		ResourceManager*			m_resourceManager = nullptr;
		Editor*						m_editor = nullptr;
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

		std::vector<std::unique_ptr<IRenderPass>> m_passes;

		Handle	 m_colorTarget{};
		Handle	 m_depthTarget{};
		Handle	 m_gbufferAlbedo{};
		Handle	 m_gbufferNormal{};
		Handle	 m_gbufferMaterial{};
		Handle	 m_gbufferMotion{};
		Handle	 m_gbufferEmissive{};
		Handle	 m_prevDepthTarget{};
		Handle	 m_prevNormalTarget{};
		Handle	 m_hdrColor{};
		Handle	 m_waterSceneColorCopy{};
		Handle	 m_waterDepthCopy{};
		Handle	 m_waterUnderwaterColor{};
		Handle	 m_waterUnderwaterDepth{};
		WaterOffscreenTargets m_waterReflectionTargets{};
		WaterOffscreenTargets m_waterRefractionTargets{};
		Handle	 m_waterFoamCurrent{};
		Handle	 m_waterFoamHistory{};
		ResourceId m_waterFoamTextureId = InvalidResourceId;
		Handle	 m_waterFoamTexture{};
		Handle	 m_taaHistory[2]{};
		Handle	 m_rcasResolved{};
		FfxShadowDenoiserResources m_rtShadowDenoiser{};
		Handle					 m_sssOutput{};
		AODenoiserResources		 m_aoDenoiser{};
		Handle	 m_aoRaw{};
		Handle	 m_aoDenoised{};
		Handle	 m_transmittanceLUT{};
		Handle	 m_multiScatteringLUT{};
		Handle	 m_skyViewLUT{};
		Handle	 m_irradianceLUT{};
		Handle	 m_prefilteredEnvLUT{};
		Handle	 m_brdfLUT{};
		uint32_t m_temporalReadIndex = 0;
		uint64_t m_lastSwapChainGeneration = 0;
		Matrix4	 m_prevUnjitteredViewProj = Matrix4::Identity;
		Matrix4	 m_denoiserProjection = Matrix4::Identity;
		Matrix4	 m_denoiserInverseProjection = Matrix4::Identity;
		Matrix4	 m_denoiserInverseViewProj = Matrix4::Identity;
		Matrix4	 m_denoiserPreviousView = Matrix4::Identity;
		Matrix4	 m_denoiserCurrentView = Matrix4::Identity;
		Vector3	 m_denoiserCameraPosition{};
		bool	 m_resetShadowHistory = true;
		uint32_t m_frameIndex = 0;
		Matrix4	 m_waterReflectionViewProj = Matrix4::Identity;
		Matrix4	 m_waterReflectionProjection = Matrix4::Identity;
		Matrix4	 m_waterReflectionInverseProjection = Matrix4::Identity;
		Matrix4	 m_waterReflectionInverseViewProj = Matrix4::Identity;
		Vector3	 m_waterReflectionCameraPosition{};
		bool	 m_waterReflectionEnabled = false;
		bool	 m_waterRefractionEnabled = false;
		bool	 m_waterFoamTargetsNeedClear = true;
		bool	 m_waterFoamHistoryValid = false;
		bool	 m_hasPreviousCameraPosition = false;
		Vector3	 m_previousCameraPosition{};

		std::vector<Handle>					m_globalUniformBuffer;
		std::vector<Handle>					m_globalDescriptorSets;
		std::vector<Handle>					m_waterReflectionUniformBuffers;
		std::vector<Handle>					m_waterRefractionUniformBuffers;
		std::vector<Handle>					m_waterReflectionGlobalDescriptorSets;
		std::vector<Handle>					m_waterRefractionGlobalDescriptorSets;
		std::array<std::vector<Handle>, 3>	m_waterClipBuffers; // main, reflection, refraction
		std::vector<Handle>					m_waterViewBuffers;
		std::vector<Handle>					m_pointLightBuffer;
		std::vector<Handle>					m_pointLightDescriptorSets;
		std::vector<Handle>					m_deferredDescriptorSets;
		std::vector<Handle>					m_waterReflectionDeferredDescriptorSets;
		std::vector<Handle>					m_waterReflectionSkyDescriptorSets;
		std::vector<Handle>					m_waterRefractionDeferredDescriptorSets;
		std::vector<Handle>					m_tileLightCountBuffers;
		std::vector<Handle>					m_tileLightIndexBuffers;
		uint32_t							m_lightTileCountX = 0;
		uint32_t							m_lightTileCountY = 0;
		std::vector<Handle>					m_bloomTargetsA;
		std::vector<Handle>					m_bloomTargetsB;
		std::vector<Handle>					m_bloomPrefilterDescriptorSets;
		std::vector<Handle>					m_bloomBlurHDescriptorSets;
		std::vector<Handle>					m_bloomBlurVDescriptorSets;
		std::vector<Handle>					m_taaDescriptorSets[2];
		std::vector<Handle>					m_tonemapDescriptorSets[2];
		std::vector<Handle>					m_rcasDescriptorSets[2];
		struct FfxShadowDescriptorSets
		{
			std::vector<Handle> prepare;
			std::vector<Handle> classify[2];
			std::vector<Handle> filter[3];
		};

		std::vector<Handle>					m_rtShadowTraceDescriptorSets;
		FfxShadowDescriptorSets				m_rtShadowDescriptors{};
		// AO continuous denoiser: one temporal set + one set per A-Trous step,
		// per frame in flight (descriptor updates are immediate, so dispatches
		// sharing a command buffer must not share a set with different resources).
		std::vector<Handle>					m_aoDenoiseTemporalDescriptorSets;
		std::vector<Handle>					m_aoDenoiseFilterDescriptorSets[3];
		std::vector<Handle>					m_sssDescriptorSets;
		std::vector<Handle>					m_rtaoDescriptorSets;
		std::vector<Handle>					m_gtaoDescriptorSets;
		Handle								m_skyBrdfDescriptorSet{};
		Handle								m_skyTransmittanceDescriptorSet{};
		Handle								m_skyMultiScatteringDescriptorSet{};
		Handle								m_skyViewDescriptorSet{};
		Handle								m_skyIrradianceDescriptorSet{};
		Handle								m_skyPrefilterDescriptorSet{};
		Handle								m_forwardIblDescriptorSet{};
		std::vector<Handle>					m_skyRenderDescriptorSets;
		std::vector<Handle>					m_waterDescriptorSets;
		std::vector<Handle>					m_waterUnderwaterCompositeDescriptorSets;
		Vector3								m_lightDirection{0.0f, -1.0f, 0.0f};
		Handle								m_computeNearestSampler{};
		Handle								m_linearClampSampler{};
		Handle								m_waterFoamSampler{};
		Handle								m_pointBorderWhiteSampler{};
		Handle								m_skyViewSampler{};
		mutable std::vector<LightData> m_pointLightsScratch;
		// Nearest-N upload selection with hysteresis (anti-popping): entity ids
		// parallel to the scratch list, selection indices, contiguous staging for
		// the chosen lights and the previous upload's selected set.
		mutable std::vector<uint32_t>		 m_pointLightEntitiesScratch;
		mutable std::vector<uint32_t>		 m_pointLightSelectionScratch;
		mutable std::vector<LightData> m_pointLightsSelectedScratch;
		mutable std::unordered_set<uint32_t> m_prevSelectedLightEntities;
		mutable bool						m_warnedLightLimit = false;

		bool								  m_rtSupported = false;
		std::unordered_map<ResourceId, Handle> m_blasCache;
		std::vector<Handle>					  m_tlasHandles;
		std::vector<Handle>					  m_tlasScratchBuffers;
		std::vector<Handle>					  m_tlasInstanceBuffers;
		std::vector<TlasInstanceDesc>		  m_tlasInstancesScratch;

		std::chrono::steady_clock::time_point m_startTime = std::chrono::steady_clock::now();
		float								  m_lastFrameElapsedSeconds = 0.0f;
	};
}
