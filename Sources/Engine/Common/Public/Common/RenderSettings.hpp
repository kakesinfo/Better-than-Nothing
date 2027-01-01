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

#pragma once

#include <Common/Random.hpp>
#include <Common/ResourceId.hpp>
#include <chrono>
#include <cstdint>
#include <type_traits>

namespace BetterThanNothing
{
	enum class EDebugViewMode : uint32_t
	{
		Final = 0,
		Albedo = 1,
		WorldNormal = 2,
		Metallic = 3,
		Roughness = 4,
		MotionVectors = 5,
		RTShadows = 6,
		AmbientOcclusion = 7,
		DiffuseIrradiance = 8,
		Depth = 9,
		ScreenSpaceShadows = 10,
		CloudTransmittance = 11,
		LightTileHeatmap = 12,
		HiZPyramid = 13,
		AerialPerspectiveFroxels = 14,
		CloudDensity = 15,
		CloudStepCount = 16,
		CloudShadowMap = 17,
		CloudWeatherMap = 18,
		CloudTileCostHeatmap = 19,
		WindFieldSlice = 20,
		WindFieldMagnitude = 21
	};

	enum class ECloudQualityPreset : uint32_t
	{
		Low = 0,
		Medium = 1,
		High = 2
	};

	enum class EToneMapMode : uint32_t
	{
		AgX = 0,
		ACES = 1,
		Reinhard = 2
	};

	enum class EAOMode : uint32_t
	{
		Off = 0,
		GTAO = 1,
		RTAO = 2
	};

	// Weather presets (issue #51): named states that jointly drive atmosphere
	// (Mie anisotropy, density) and clouds (coverage, layer altitude, ambient).
	// Transitions are smoothly lerped over time in the Renderer.
	enum class EWeatherPreset : uint32_t
	{
		Custom = 0,
		Clear = 1,
		PartlyCloudy = 2,
		Overcast = 3,
		Rain = 4,
		Fog = 5
	};

	struct RenderSettingsData
	{
		EDebugViewMode debugView = EDebugViewMode::Final;
		EToneMapMode   toneMapMode = EToneMapMode::AgX;
		EAOMode		   aoMode = EAOMode::RTAO;

		bool rtSupported = false;

		bool  enableTAA = true;
		float taaBlendFactor = 0.1f;

		// Native RCAS sharpening (FidelityFX formula, without the Windows-only FSR upscaler backend)
		bool  fsrEnableSharpening = true;
		float fsrSharpness = 0.70f;

		bool enableRTShadows = true;
		// Opt-in per-light ray-traced shadows (v1): casts one shadow ray per
		// tile-list light against the TLAS and multiplies the light radiance by
		// the visibility. Default OFF: costs one ray per light per pixel.
		bool enableRTLightShadows = false;
		bool enableScreenSpaceShadows = true;
		bool enableClouds = true;
		bool enableLightTiling = true;
		bool enableUberGeometryBuffers = true;
		bool multiDrawIndirectSupported = false;
		bool enableMultiDrawIndirect = true;
		bool enableInstancedRendering = true;
		// Max point lights uploaded per frame (nearest-to-camera selection).
		// GPU buffers are allocated up to 8192; raise this to trade FPS for light count.
		int maxPointLights = 1000;

		// Exclude very heavy meshes (e.g. merged candle meshes with millions of
		// triangles) from the ray-tracing TLAS: their BLAS build cost and memory
		// footprint dominate without visible benefit for shadows/AO.
		bool excludeHeavyMeshesFromRT = true;
		int	 rtHeavyMeshTriangleThreshold = 1000000;

		// Emissive materials & bloom post-process
		bool  enableBloom = true;
		float bloomThreshold = 1.0f;
		float bloomIntensity = 0.1f;
		// Multiplies material emissiveFactor; compensates the scene's exposure
		// calibration (daylight EV (~14) makes unit emissive invisible).
		float emissiveIntensity = 10000.0f;

		float aoRadius = 1.5f;
		float aoStrength = 1.4f;

		float sunAngularRadius = 0.015f;
		float skyLuminanceNits = 4000.0f;
		float atmosphereAltitudeKm = 0.2f;
		float atmosphereMieAnisotropy = 0.8f;
		float atmosphereMultiScatteringFactor = 1.0f;
		float atmosphereDensityScale = 1.0f;
		float irradianceIntensity = 1.0f;

		float cloudCoverage = 0.52f;
		float cloudDensity = 1.0f;
		float cloudSpeed = 1.0f;
		float cloudShadowStrength = 0.65f;

		// Volumetric clouds — weather-driven layer & coverage map (issue #51)
		float cloudLayerBottomM = 1350.0f;
		float cloudLayerTopM = 3450.0f;
		float cloudCoverageMapScale = 0.00008f;
		float cloudCoverageContrast = 1.0f;
		float cloudNoiseScale = 0.00034f;
		float cloudAmbientIntensity = 1.0f;
		float cloudAmbientOcclusion = 0.8f;
		float cloudDetailStrength = 0.28f;

		// Volumetric clouds — artist-editable lighting model (issue #52, phase 3).
		// Not weather-preset driven: manual control only.
		float cloudPhaseG0 = -0.25f;
		float cloudPhaseG1 = 0.72f;
		float cloudPhaseBlend = 0.72f;
		float cloudMultiScatterA = 0.5f;
		float cloudMultiScatterB = 0.5f;
		float cloudMultiScatterC = 1.0f;
		float cloudShadowTapNearM = 140.0f;
		float cloudShadowTapFarM = 420.0f;

		// Clouds & Atmosphere consolidated roadmap (issue #73)
		ECloudQualityPreset cloudQualityPreset = ECloudQualityPreset::High;
		bool				enableFroxelAP = true;
		bool				enableCloudShadowMap = true;
		bool				enableCloudCirrus = true;
		bool				enableCloudLightShafts = true;
		float				cloudSilverIntensity = 0.65f;
		float				cloudSilverSpread = 0.45f;
		float				cloudWindSkew = 0.25f;
		float				cloudAnvilBias = 0.0f;
		float				cloudCirrusCoverage = 0.20f;
		float				cloudCirrusScale = 0.00004f;
		float				cloudLightShaftIntensity = 0.35f;
		float				cloudTemporalBlend = 0.85f;
		uint32_t			cloudMaxSteps = 64u;
		uint32_t			cloudShadowMapResolution = 768u;
		float				cloudShadowMapWorldSizeM = 16000.0f;
		float				apFroxelMaxDistM = 32000.0f;

		// Weather preset system: named states with smooth transitions.
		// When a preset is selected (not Custom), the Renderer lerps the
		// atmosphere + cloud parameters toward the preset targets each frame.
		EWeatherPreset weatherPreset = EWeatherPreset::Custom;
		float		   weatherTransitionSpeed = 0.5f; // 1/s — higher = faster transitions

		bool	   enableProceduralGrass = true;
		bool	   enableGpuGrass = true;
		float	   grassWindStrength = 1.0f;
		float	   grassWindSpeed = 1.0f;
		float	   grassFadeDistance = 145.0f;
		float	   grassTranslucency = 0.65f;
		float	   grassShadowMaskStrength = 0.70f;
		bool	   grassCastRTShadows = false;
		float	   grassRTShadowRadius = 35.0f;
		bool	   enableGrassOrientationCull = true;
		float	   grassOrientationCullThreshold = 0.90f;
		bool	   enableGrassDistanceCull = true;
		bool	   enableGrassOcclusionCull = true;
		bool	   enableGrassSimulation = true;
		bool	   enableGrassCollisions = true;
		bool	   enableGrassCameraCollider = true;
		float	   grassCameraColliderRadius = 1.15f;
		float	   grassCollisionDecayRate = 0.35f;
		float	   grassDensityScale = 1.0f;
		float	   grassFarParallaxStrength = 0.75f;
		ResourceId grassDensityMapTextureId = InvalidResourceId;

		float waterLevel = -1.6f;
		float waterWaveScale = 1.0f;
		float waterFoamIntensity = 1.0f;
		float waterCausticsIntensity = 2.5f;
		float waterFlowStrength = 1.0f;
		float waterDetailNormalStrength = 1.0f;
		float waterSSRStrength = 1.0f;
		float waterUnderwaterFogDensity = 0.12f;
		float waterSpecularAAStrength = 1.0f;
		// Six intervals: clear lake, Jerlov I/IA/IB/II/III, humic lake.
		float waterMurkiness = 0.0f;
		float waterWindSpeed = 0.5f;
		bool  enableWaterPlanarReflection = true;
		float waterPlanarReflectionStrength = 1.0f;
		bool  enableWaterRefractionTarget = true;
		float waterRefractionTargetStrength = 1.0f;
		float waterFoamPersistence = 0.85f;
		float waterFoamLifetime = 2.5f;
		float waterSubmersionBlendWidth = 0.35f;

		// Default-off visual prototype (H toggles, right mouse applies impulses).
		// This is intentionally separate from the water surface and physics.
		bool  enableWaterHeightfieldPrototype = false;
		bool  waterHeightfieldRightMouseActive = false;
		bool  waterHeightfieldRightMousePressed = false; // latched this-frame edge
		float waterHeightfieldMouseX = 0.0f;
		float waterHeightfieldMouseY = 0.0f;
		float waterHeightfieldRightMousePressX = 0.0f;
		float waterHeightfieldRightMousePressY = 0.0f;

		// SDL mouse events use logical window coordinates; the swapchain may use
		// a different physical pixel extent on HiDPI displays.
		uint32_t windowLogicalWidth = 0u;
		uint32_t windowLogicalHeight = 0u;

		int targetFps = 0;
		int sssDebugMode = 0;

		// Fixed-timestep simulation clock (issue #42, Gaffer On Games: Fix Your Timestep).
		// Excess accumulator time after hitting maxSimulationSubsteps is dropped to
		// prevent a spiral of death after long hitches.
		float fixedDeltaTime = 1.0f / 60.0f;
		float maxFrameTime = 0.25f;
		int	  maxSimulationSubsteps = 8;
		bool  enableRenderInterpolation = true;

		float sssSurfaceThickness = 0.005f;
		float sssBilinearThreshold = 0.02f;
		float sssShadowContrast = 2.0f;
		bool  sssIgnoreEdgePixels = false;
		bool  sssBilinearOffsetMode = false;
		bool  sssUseEarlyOut = true;

		// GPU-driven culling: fused frustum + Hi-Z occlusion compute pass (issue #70).
		bool  enableGPUCulling = true;
		bool  enableHiZOcclusion = true;
		bool  freezeCulling = false;
		bool  debugShowCulled = false;
		bool  validateGPUCulling = false;
		int	  hiZDebugMip = 0;
		float hiZDepthBias = 0.00001f;

		// Hardware tessellation for terrain & water procedural grids (issue #75).
		bool  tessellationSupported = false;
		bool  enableTessellation = true;
		float tessMinDistance = 16.0f;
		float tessMaxDistance = 320.0f;
		float tessMaxFactor = 8.0f;
		float waterTessMaxFactor = 4.0f;
		float terrainHeightfieldOriginX = -1024.0f;
		float terrainHeightfieldOriginZ = -1024.0f;
		float	   terrainHeightfieldExtentX = 2048.0f;
		float	   terrainHeightfieldExtentZ = 2048.0f;
		ResourceId terrainHeightfieldTextureId = InvalidResourceId;

		// Editor viewport input state (debug builds only, issue #60 C5).
		// Updated by the Editor during RenderPanels; read by CameraControllerSystem
		// to gate camera controls on the viewport being hovered/focused.
		bool editorViewportHovered = false;
		bool editorViewportFocused = false;
		bool editorViewportActive = false; // true when the offscreen viewport path is in use
		bool editorViewportGizmoActive = false; // true when hovering/dragging gizmo, billboards, or viewport overlay
		bool editorSimulationPaused = false; // true in Edit mode; false in Play mode and Release builds

		// Wind debug visualization controls (issue #92).
		bool  debugShowWindVectors = false;
		int	  debugWindVectorColorMode = 0; // 0 = Magnitude, 1 = Direction RGB (GoW)
		float debugWindGridExtentM = 24.0f;

		// Determinism / RNG (issue #31).
		uint64_t masterSeed = kDefaultMasterSeed;
		bool	 masterSeedOverridden = false;
		bool	 deterministicMode = false;
	};

	static_assert(std::is_trivially_copyable_v<RenderSettingsData>, "RenderSettingsData must remain trivially copyable for per-frame snapshotting");

	class RenderSettings
	{
	public:
		// Returns the active thread-local snapshot if ScopedThreadSnapshot is
		// bound on the calling thread, otherwise the global settings instance.
		[[nodiscard]] static RenderSettingsData& Get() noexcept;

		class ScopedThreadSnapshot
		{
		public:
			explicit ScopedThreadSnapshot(RenderSettingsData& snapshot) noexcept;
			~ScopedThreadSnapshot() noexcept;

			ScopedThreadSnapshot(const ScopedThreadSnapshot&) = delete;
			ScopedThreadSnapshot& operator=(const ScopedThreadSnapshot&) = delete;

		private:
			RenderSettingsData* m_previous = nullptr;
		};

		static void ApplyCloudQualityPreset(RenderSettingsData& settings, const ECloudQualityPreset preset) noexcept
		{
			settings.cloudQualityPreset = preset;
			switch (preset)
			{
				case ECloudQualityPreset::Low:
					settings.cloudMaxSteps = 32u;
					settings.cloudTemporalBlend = 0.78f;
					settings.cloudShadowMapResolution = 256u;
					break;
				case ECloudQualityPreset::Medium:
					settings.cloudMaxSteps = 48u;
					settings.cloudTemporalBlend = 0.82f;
					settings.cloudShadowMapResolution = 512u;
					break;
				case ECloudQualityPreset::High:
				default:
					settings.cloudMaxSteps = 64u;
					settings.cloudTemporalBlend = 0.85f;
					settings.cloudShadowMapResolution = 768u;
					break;
			}
		}

		[[nodiscard]] static std::chrono::microseconds ComputeFrameSleepDuration(const std::chrono::microseconds elapsed, const int targetFps) noexcept
		{
			if (targetFps <= 0)
				return std::chrono::microseconds{0};

			const auto targetFrameTime = std::chrono::microseconds(1000000 / targetFps);
			if (elapsed >= targetFrameTime)
				return std::chrono::microseconds{0};

			return targetFrameTime - elapsed;
		}
	};

	class WeatherPresetController
	{
	public:
		void Apply(RenderSettingsData& settings, float deltaTime);

	private:
		bool		   m_transitionActive = false;
		EWeatherPreset m_lastPreset = EWeatherPreset::Custom;
	};
}
