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

#include <Math/Matrix4.hpp>
#include <Math/Vector3.hpp>
#include <RenderingDevice/DrawStream.hpp>
#include <RenderingDevice/Handle.hpp>
#include <algorithm>
#include <array>
#include <cstdint>
#include <span>
#include <string_view>

namespace BetterThanNothing
{
	class RenderingDevice;
	class ResourceManager;
	class Scene;
	class Editor;

	struct FfxShadowDenoiserResources
	{
		Handle input{};
		Handle output{};
		Handle scratch[2]{};
		Handle moments[2]{};
		Handle tileMaskBuffer{};
		Handle tileMetaBuffer{};
		Handle prepareDescriptorSet{};
		Handle classifyDescriptorSets[2]{};
		Handle filterDescriptorSets[3]{};
	};

	// Continuous AO denoiser resources (mean+variance spatio-temporal filter,
	// see Shaders/ao/ao_denoise.comp). Unlike the FFX shadow denoiser, raw AO
	// stays continuous: input is R16F, every other target is RG16F (mean+variance).
	struct AODenoiserResources
	{
		Handle input{};		 // Raw continuous AO written by the RTAO/GTAO passes (R16F)
		Handle output{};	 // Final denoised AO sampled by deferred lighting (RG16F)
		Handle scratch[2]{}; // Ping-pong mean+variance targets for the A-Trous passes (RG16F)
		Handle history{};	 // Temporal mean+variance history (RG16F)
		Handle temporalDescriptorSet{};
		Handle filterDescriptorSets[3]{}; // One set per A-Trous step (1, 2, 4)
	};

	// Independent G-Buffer/HDR set used by planar reflection and, later, the
	// refraction target. Offscreen passes must not overwrite the main targets:
	// the main deferred pass still has to run after the reflection pass.
	struct WaterOffscreenTargets
	{
		Handle	 color{};
		Handle	 depth{};
		Handle	 gbufferAlbedo{};
		Handle	 gbufferNormal{};
		Handle	 gbufferMaterial{};
		Handle	 gbufferMotion{};
		Handle	 gbufferEmissive{};
		uint32_t width = 0;
		uint32_t height = 0;

		[[nodiscard]] bool IsValid() const noexcept
		{
			return color.IsValid() && depth.IsValid() && gbufferAlbedo.IsValid() && gbufferNormal.IsValid() && gbufferMaterial.IsValid() &&
				   gbufferMotion.IsValid() && gbufferEmissive.IsValid() && width > 0 && height > 0;
		}
	};

	struct GpuCullViewHandles
	{
		Handle descriptorSet{};
		Handle countBuffer{};
		Handle statsBuffer{};
		Handle instancedIndirectBuffer{};
		bool   enabled = false;
	};

	struct RenderPassContext
	{
		RenderingDevice* renderingDevice = nullptr;
		ResourceManager* resourceManager = nullptr;
		Editor*			 editor = nullptr;
		Scene*			 scene = nullptr;

		uint32_t frameIndex = 0;
		uint32_t temporalFrameIndex = 0;
		uint32_t swapChainImageIndex = 0;
		uint32_t viewportWidth = 0;
		uint32_t viewportHeight = 0;
		float	 deltaTime = 0.0f;
		float	 elapsedTime = 0.0f;
		bool	 useMsaa = false;

		Handle					   colorTarget{};
		Handle					   depthTarget{};
		Handle					   gbufferAlbedo{};
		Handle					   gbufferNormal{};
		Handle					   gbufferMaterial{};
		Handle					   gbufferMotion{};
		Handle					   gbufferEmissive{};
		Handle					   prevDepthTarget{};
		Handle					   prevNormalTarget{};
		Handle					   hdrColor{};
		Handle					   waterSceneColorCopy{};
		Handle					   waterDepthCopy{};
		Handle					   waterUnderwaterColor{};
		Handle					   waterUnderwaterDepth{};
		WaterOffscreenTargets	   waterReflectionTargets{};
		Handle					   waterReflectionGlobalDescriptorSet{};
		Handle					   waterReflectionDeferredDescriptorSet{};
		Handle					   waterReflectionSkyDescriptorSet{};
		Matrix4					   waterReflectionViewProj = Matrix4::Identity;
		Matrix4					   waterReflectionProjection = Matrix4::Identity;
		Matrix4					   waterReflectionInverseProjection = Matrix4::Identity;
		Matrix4					   waterReflectionInverseViewProj = Matrix4::Identity;
		Vector3					   waterReflectionCameraPosition{};
		DrawStream*				   waterReflectionStream = nullptr;
		DrawStream*				   waterReflectionTransparentStream = nullptr;
		bool					   waterReflectionEnabled = false;
		WaterOffscreenTargets	   waterRefractionTargets{};
		Handle					   waterRefractionGlobalDescriptorSet{};
		Handle					   waterRefractionDeferredDescriptorSet{};
		DrawStream*				   waterRefractionStream = nullptr;
		DrawStream*				   waterRefractionTransparentStream = nullptr;
		bool					   waterRefractionEnabled = false;
		Handle					   waterFoamCurrent{};
		Handle					   waterFoamHistory{};
		bool					   waterFoamTargetsNeedClear = false;
		DrawStream*				   waterFoamStream = nullptr;
		bool					   waterFoamWritten = false;
		Handle					   taaHistoryRead{};
		Handle					   taaResolved{};
		FfxShadowDenoiserResources rtShadowDenoiser{};
		Handle					   sssOutput{};
		AODenoiserResources		   aoDenoiser{};
		Handle					   aoRaw{};
		Handle					   aoDenoised{};
		Handle					   topLevelAS{};
		Handle					   transmittanceLUT{};
		Handle					   multiScatteringLUT{};
		Handle					   skyViewLUT{};
		Handle					   irradianceLUT{};
		Handle					   groundIrradianceLUT{};
		Handle					   prefilteredEnvLUT{};
		Handle					   brdfLUT{};
		Handle											 globalDescriptorSet{};
		std::array<uint32_t, DrawPacket::MaxDynamicOffsets> globalDynamicOffsets{};
		uint32_t										 globalDynamicOffsetCount = 0;

		[[nodiscard]] std::span<const uint32_t> GetGlobalDynamicOffsets() const noexcept
		{
			return {globalDynamicOffsets.data(), std::min<size_t>(globalDynamicOffsetCount, globalDynamicOffsets.size())};
		}
		Handle					   deferredLightingDescriptorSet{};
		Handle					   waterDescriptorSet{};
		Handle					   waterUnderwaterCompositeDescriptorSet{};
		Handle					   tileLightCountBuffer{};
		bool					   lightTilingEnabled = false;
		uint32_t				   lightTileCountX = 0;
		uint32_t				   lightTileCountY = 0;

		// Bloom (half-res ping-pong targets + one descriptor set per blur step)
		Handle bloomTargetA{};
		Handle bloomTargetB{};
		Handle bloomPrefilterDescriptorSet{};
		Handle bloomBlurHDescriptorSet{};
		Handle bloomBlurVDescriptorSet{};
		Handle taaDescriptorSet{};
		float  taaJitterOffsetUvX = 0.0f;
		float  taaJitterOffsetUvY = 0.0f;
		Handle tonemapDescriptorSet{};
		Handle rcasResolved{};
		Handle rcasDescriptorSet{};
		Handle linearClampSampler{};
		Handle rtShadowTraceDescriptorSet{};
		Handle sssDescriptorSet{};
		Handle rtaoDescriptorSet{};
		Handle gtaoDescriptorSet{};
		Handle skyBrdfDescriptorSet{};
		Handle skyTransmittanceDescriptorSet{};
		Handle skyMultiScatteringDescriptorSet{};
		Handle skyViewDescriptorSet{};
		Handle skyIrradianceDescriptorSet{};
		Handle skyGroundIrradianceDescriptorSet{};
		Handle skyPrefilterDescriptorSet{};
		Handle skyRenderDescriptorSet{};
		// Dedicated volumetric cloud passes (issue #52, #63, #73).
		Handle cloudRaymarchDescriptorSet{};
		Handle cloudCompositeDescriptorSet{};

		// Froxel volume aerial perspective (issue #62, #73 Phase 1).
		Handle apFroxelRead{};
		Handle apFroxelWrite{};
		Handle apFroxelDescriptorSet{};

		// Raymarched cloud shadow map (issue #65, #73 Phase 3).
		Handle				  cloudShadowMap{};
		uint32_t			  cloudShadowMapRes = 0;
		uint32_t			  cloudShadowMapMipLevels = 1;
		Handle				  cloudShadowMapDescriptorSet{};
		std::array<Handle, 6> cloudShadowBlurDescriptorSets{};
		bool				  cloudShadowFullUpdate = true;

		// Half-res temporal volumetric clouds (issue #65, #73 Phase 2).
		Handle	 cloudHalfTarget{};
		Handle	 cloudHalfDepthTarget{};
		Handle	 cloudHistoryRead{};
		Handle	 cloudHistoryWrite{};
		Handle	 cloudHistoryDepthRead{};
		Handle	 cloudHistoryDepthWrite{};
		uint32_t cloudHalfWidth = 0;
		uint32_t cloudHalfHeight = 0;
		Handle	 cloudReprojectDescriptorSet{};

		// Water reflection clouds (issue #65, #73 Phase 5).
		Handle waterReflectionCloudRead{};
		Handle waterReflectionCloudWrite{};
		Handle waterReflectionCloudDescriptorSet{};

		// Editor viewport offscreen target (issue #60 C, debug builds only).
		// When editorViewportActive is true, PostProcessPass writes the final
		// tonemapped image here instead of the swapchain, and EditorPass
		// displays it inside the docked Viewport window via ImGui::Image().
		Handle	 editorViewportTarget{};
		uint32_t editorViewportWidth = 0;
		uint32_t editorViewportHeight = 0;
		bool	 editorViewportActive = false;

		Matrix4 unjitteredViewProj = Matrix4::Identity;
		Matrix4 projection = Matrix4::Identity;
		Matrix4 inverseProjection = Matrix4::Identity;
		Matrix4 inverseViewProj = Matrix4::Identity;
		Matrix4 previousView = Matrix4::Identity;
		Vector3 cameraPosition{};
		float	waterCameraCoverage = 0.0f;
		Vector3 lightDirection{0.0f, -1.0f, 0.0f};
		bool	resetShadowHistory = false;
		// Offscreen water views reuse the already-built atmosphere LUTs. Only
		// the main camera may dirty/rebuild those shared resources.
		bool skipAtmosphereLutUpdates = false;

		DrawStream* opaqueStream = nullptr;
		DrawStream* transparentStream = nullptr;
		DrawStream* transparentBeforeWaterStream = nullptr;
		DrawStream* waterStream = nullptr;
		DrawStream* waterUnderwaterStream = nullptr;

		// GPU-driven culling & Hi-Z pyramid (issue #70).
		static constexpr uint32_t		   kMaxHiZMipSets = 16;
		Handle							   hiZPyramid{};
		Handle							   hiZCopyDescriptorSet{};
		std::array<Handle, kMaxHiZMipSets> hiZDownsampleDescriptorSets{};
		uint32_t						   hiZDownsampleDescriptorSetCount = 0;
		uint32_t						   hiZWidth = 0;
		uint32_t						   hiZHeight = 0;
		uint32_t						   hiZMipLevels = 1;
		bool							   gpuCullEnabled = false;
		bool							   freezeCulling = false;
		uint32_t						   gpuCullObjectCount = 0;
		uint32_t						   instancedBatchCount = 0;
		std::array<GpuCullViewHandles, 3>  gpuCullViews{}; // 0 = main, 1 = water reflection, 2 = water refraction

		// GPU-driven instanced & responsive grass (issue #57).
		bool	 grassIndirectEnabled = false;
		Handle	 grassComputeDescriptorSet{};
		Handle	 grassRenderDescriptorSet{};
		Handle	 grassIndirectBuffer{};
		Handle	 grassStatsBuffer{};
		Handle	 grassBladeVertexBuffer{};
		Handle	 grassBladeIndexBuffer{};
		uint32_t grassBladeIndexCount = 0u;
		uint32_t grassBladeFirstIndex = 0u;
		int32_t	 grassBladeVertexOffset = 0;
		uint32_t grassTotalCandidateBlades = 0u;
	};

	[[nodiscard]] inline bool ShouldExecuteWaterOffscreenView(const bool enabled, const DrawStream* mainWaterStream, const DrawStream* offscreenStream) noexcept
	{
		// No main-view water means nobody can sample the offscreen result. An
		// empty offscreen stream still runs once to clear/initialize its targets.
		return enabled && mainWaterStream != nullptr && !mainWaterStream->Empty() && offscreenStream != nullptr;
	}

	class IRenderPass
	{
	public:
		virtual ~IRenderPass() = default;

		[[nodiscard]] virtual std::string_view GetName() const = 0;
		virtual void						   Execute(RenderPassContext& ctx) = 0;
	};
}
