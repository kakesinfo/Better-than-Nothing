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

#include "Math/Matrix4.hpp"
#include "Math/Vector3.hpp"
#include "Math/Vector4.hpp"
#include <cstddef>
#include <cstdint>

namespace BetterThanNothing
{
	namespace GlobalRenderFlags
	{
		inline constexpr uint32_t RTShadowsEnabled = 1u << 0;
		inline constexpr uint32_t ShadowDenoiserEnabled = 1u << 1;
		inline constexpr uint32_t TAAEnabled = 1u << 2;
		inline constexpr uint32_t HistoryValid = 1u << 3;
		inline constexpr uint32_t AOEnabled = 1u << 4;
		inline constexpr uint32_t BendSSSEnabled = 1u << 5;
		inline constexpr uint32_t VolumetricCloudsEnabled = 1u << 6;
		inline constexpr uint32_t SunMoved = 1u << 7;
		inline constexpr uint32_t LightTilingEnabled = 1u << 8;
		inline constexpr uint32_t BloomEnabled = 1u << 9;
		inline constexpr uint32_t WaterFoamHistoryValid = 1u << 10;
		inline constexpr uint32_t RTLightShadowsEnabled = 1u << 11;
		inline constexpr uint32_t DebugCulledFlatColor = 1u << 12;
		inline constexpr uint32_t FroxelAPEnabled = 1u << 13;
		inline constexpr uint32_t CloudShadowMapEnabled = 1u << 14;
		inline constexpr uint32_t CloudCirrusEnabled = 1u << 15;
		inline constexpr uint32_t CloudLightShaftsEnabled = 1u << 16;
		inline constexpr uint32_t CloudHistoryValid = 1u << 17;
		inline constexpr uint32_t TessellationEnabled = 1u << 18;
	}

	struct GlobalUniformData
	{
		alignas(16) Matrix4 projection;
		alignas(16) Matrix4 view;
		alignas(16) Matrix4 viewProj;
		alignas(16) Matrix4 invViewProj;
		alignas(16) Matrix4 unjitteredViewProj;
		alignas(16) Matrix4 prevUnjitteredViewProj;

		alignas(16) Vector3 lightDirection;
		float sunAngularRadius = 0.015f;

		alignas(16) Vector3 lightColor;
		float sunIlluminanceLux = 115000.0f;

		alignas(16) Vector3 cameraPosition;
		float cameraExposure = 1.0f;

		uint32_t pointLightCount = 0;
		uint32_t frameIndex = 0;
		uint32_t screenWidth = 1;
		uint32_t screenHeight = 1;

		uint32_t debugView = 0;
		uint32_t toneMapMode = 0;
		uint32_t flags = 0;
		float	 taaBlendFactor = 0.1f;

		float skyLuminanceNits = 4000.0f;
		float atmosphereAltitudeKm = 0.2f;
		float atmosphereMieAnisotropy = 0.8f;
		float atmosphereMultiScatteringFactor = 1.0f;

		float atmosphereDensityScale = 1.0f;
		float aoRadius = 1.5f;
		float aoPower = 1.4f;
		float irradianceIntensity = 1.0f;

		float time = 0.0f;
		float waterLevel = -1.6f;
		float waterWaveScale = 1.0f;
		float waterFoamIntensity = 1.0f;

		float grassWindStrength = 1.0f;
		float grassWindSpeed = 1.0f;
		float grassFadeDistance = 85.0f;
		float deltaTime = 0.0166f;

		float cloudCoverage = 0.52f;
		float cloudDensity = 1.0f;
		float cloudSpeed = 1.0f;
		float cloudShadowStrength = 0.65f;

		// Light tiling (clustered cull) grid parameters
		uint32_t tileCountX = 0;
		uint32_t tileCountY = 0;
		uint32_t maxLightsPerTile = 0;
		uint32_t tileSizePx = 16;

		// Material emissive multiplier (compensates the scene's exposure calibration)
		float emissiveIntensity = 1.0f;
		// Bloom additive intensity (applied in the tonemap shader)
		float bloomIntensity = 0.1f;

		// Water rendering improvements (issue #45)
		float waterCausticsIntensity = 2.5f;
		float waterFlowStrength = 1.0f;
		float waterDetailNormalStrength = 1.0f;
		float waterSSRStrength = 1.0f;
		float waterUnderwaterFogDensity = 0.12f;
		float waterSpecularAAStrength = 1.0f;
		// Water murkiness 0..1: blends measured absorption presets from clear
		// (red attenuates fastest, blue water) to humic/brown (channel order
		// turns over, blue fastest, amber water) — csarko.sh lake survey.
		float waterMurkiness = 0.0f;
		// Wind speed in m/s driving the base wave roughness (Cox & Munk mean
		// square slope = 0.003 + 0.00512 * U).
		float waterWindSpeed = 0.5f;
		float waterFoamPersistence = 0.85f;
		float waterFoamLifetime = 2.5f;

		// Volumetric clouds — weather-driven layer geometry & coverage map (issue #51)
		float cloudLayerBottomM = 1350.0f;
		float cloudLayerTopM = 3450.0f;
		float cloudCoverageMapScale = 0.00008f;
		float cloudCoverageContrast = 1.0f;
		float cloudNoiseScale = 0.00034f;
		float cloudAmbientIntensity = 1.0f;
		float cloudAmbientOcclusion = 0.8f;
		float cloudDetailStrength = 0.28f;

		// Volumetric clouds — artist-editable lighting model (issue #52, phase 3).
		// Dual-lobe Henyey-Greenstein phase: mix(HG(g0), HG(g1), cloudPhaseBlend).
		float cloudPhaseG0 = -0.25f;
		float cloudPhaseG1 = 0.72f;
		float cloudPhaseBlend = 0.72f;
		// Wrenninge multi-scattering octaves (Hillaire Eq. 19-20): octave i uses
		// scattering weight a^i, extinction scale b^i (keep a <= b for energy
		// conservation) and phase scale c^i (c < 1 widens the scattered lobe).
		float cloudMultiScatterA = 0.5f;
		float cloudMultiScatterB = 0.5f;
		float cloudMultiScatterC = 1.0f;
		// Progressive sun self-shadowing tap range (Hillaire §5.5.2), meters.
		float cloudShadowTapNearM = 140.0f;
		float cloudShadowTapFarM = 420.0f;

		// GPU culling / Hi-Z debug view controls (issue #70).
		uint32_t hiZDebugMip = 0;
		uint32_t _gpuCullPad0 = 0;
		uint32_t _gpuCullPad1 = 0;
		uint32_t _gpuCullPad2 = 0;

		// Clouds & Atmosphere consolidated roadmap (issue #73).
		float				cloudSilverIntensity = 0.65f;
		float				cloudSilverSpread = 0.45f;
		float				cloudWindSkew = 0.25f;
		float				cloudAnvilBias = 0.0f;
		float				cloudCirrusCoverage = 0.20f;
		float				cloudCirrusScale = 0.00004f;
		float				cloudLightShaftIntensity = 0.35f;
		float				cloudTemporalBlend = 0.90f;
		uint32_t			cloudMaxSteps = 64u;
		uint32_t			cloudQualityPreset = 2u;
		float				cloudShadowMapWorldSizeM = 16000.0f;
		float				apFroxelMaxDistM = 32000.0f;
		alignas(16) Matrix4 cloudShadowViewProj = Matrix4::Identity;

		// Hardware tessellation & terrain heightfield bounds (issue #75).
		float terrainHeightfieldOriginX = -1024.0f;
		float terrainHeightfieldOriginZ = -1024.0f;
		float terrainHeightfieldExtentX = 2048.0f;
		float terrainHeightfieldExtentZ = 2048.0f;
		float tessMinDistance = 16.0f;
		float tessMaxDistance = 320.0f;
		float tessMaxFactor = 8.0f;
		float waterTessMaxFactor = 4.0f;

		// Procedural grass shading & far-field parameters (issue #57).
		float grassTranslucency = 0.65f;
		float grassShadowMaskStrength = 0.70f;
		float grassFarParallaxStrength = 0.75f;
		float _grassPad0 = 0.0f;

		// Unified wind state (issue #92).
		alignas(16) Vector4 windDirectionAndSpeed = Vector4(0.8211f, 0.0f, 0.5708f, 4.5f);		  // xyz = dir, w = speed (m/s)
		alignas(16) Vector4 windGustParams = Vector4(0.45f, 0.35f, 0.0f, 0.0f);					  // x = strength, y = freq, z = currentFactor, w = windTime
		alignas(16) Vector4 windTurbulenceParams = Vector4(0.35f, 0.08f, 0.45f, 0.0f);			  // x = amp, y = scale, z = timeScale, w = prevWindTime
		alignas(16) Vector4 windMultipliersAndFlags = Vector4(1.0f, 1.0f, 1.0f, 0.0f);			  // x = grass, y = cloud, z = water, w = overrideActive
		alignas(16) Vector4 altitudeWindDirectionAndSpeed = Vector4(0.5030f, 0.0f, 0.8643f, 27.0f); // xyz = dir, w = speed (m/s)
		alignas(16) Vector4 cloudWindOffset = Vector4(0.0f, 0.0f, 0.0f, 0.0f);					  // xy = currOffsetXZ (m), zw = prevOffsetXZ (m)
	};

	static_assert(offsetof(GlobalUniformData, projection) == 0);
	static_assert(offsetof(GlobalUniformData, view) == 64);
	static_assert(offsetof(GlobalUniformData, viewProj) == 128);
	static_assert(offsetof(GlobalUniformData, invViewProj) == 192);
	static_assert(offsetof(GlobalUniformData, unjitteredViewProj) == 256);
	static_assert(offsetof(GlobalUniformData, prevUnjitteredViewProj) == 320);
	static_assert(offsetof(GlobalUniformData, lightDirection) == 384);
	static_assert(offsetof(GlobalUniformData, sunAngularRadius) == 396);
	static_assert(offsetof(GlobalUniformData, lightColor) == 400);
	static_assert(offsetof(GlobalUniformData, sunIlluminanceLux) == 412);
	static_assert(offsetof(GlobalUniformData, cameraPosition) == 416);
	static_assert(offsetof(GlobalUniformData, cameraExposure) == 428);
	static_assert(offsetof(GlobalUniformData, pointLightCount) == 432);
	static_assert(offsetof(GlobalUniformData, frameIndex) == 436);
	static_assert(offsetof(GlobalUniformData, screenWidth) == 440);
	static_assert(offsetof(GlobalUniformData, screenHeight) == 444);
	static_assert(offsetof(GlobalUniformData, debugView) == 448);
	static_assert(offsetof(GlobalUniformData, toneMapMode) == 452);
	static_assert(offsetof(GlobalUniformData, flags) == 456);
	static_assert(offsetof(GlobalUniformData, taaBlendFactor) == 460);
	static_assert(offsetof(GlobalUniformData, skyLuminanceNits) == 464);
	static_assert(offsetof(GlobalUniformData, atmosphereAltitudeKm) == 468);
	static_assert(offsetof(GlobalUniformData, atmosphereMieAnisotropy) == 472);
	static_assert(offsetof(GlobalUniformData, atmosphereMultiScatteringFactor) == 476);
	static_assert(offsetof(GlobalUniformData, atmosphereDensityScale) == 480);
	static_assert(offsetof(GlobalUniformData, aoRadius) == 484);
	static_assert(offsetof(GlobalUniformData, aoPower) == 488);
	static_assert(offsetof(GlobalUniformData, irradianceIntensity) == 492);
	static_assert(offsetof(GlobalUniformData, time) == 496);
	static_assert(offsetof(GlobalUniformData, waterLevel) == 500);
	static_assert(offsetof(GlobalUniformData, waterWaveScale) == 504);
	static_assert(offsetof(GlobalUniformData, waterFoamIntensity) == 508);
	static_assert(offsetof(GlobalUniformData, grassWindStrength) == 512);
	static_assert(offsetof(GlobalUniformData, grassWindSpeed) == 516);
	static_assert(offsetof(GlobalUniformData, grassFadeDistance) == 520);
	static_assert(offsetof(GlobalUniformData, deltaTime) == 524);
	static_assert(offsetof(GlobalUniformData, cloudCoverage) == 528);
	static_assert(offsetof(GlobalUniformData, cloudDensity) == 532);
	static_assert(offsetof(GlobalUniformData, cloudSpeed) == 536);
	static_assert(offsetof(GlobalUniformData, cloudShadowStrength) == 540);
	static_assert(offsetof(GlobalUniformData, tileCountX) == 544);
	static_assert(offsetof(GlobalUniformData, tileCountY) == 548);
	static_assert(offsetof(GlobalUniformData, maxLightsPerTile) == 552);
	static_assert(offsetof(GlobalUniformData, tileSizePx) == 556);
	static_assert(offsetof(GlobalUniformData, emissiveIntensity) == 560);
	static_assert(offsetof(GlobalUniformData, bloomIntensity) == 564);
	static_assert(offsetof(GlobalUniformData, waterCausticsIntensity) == 568);
	static_assert(offsetof(GlobalUniformData, waterFlowStrength) == 572);
	static_assert(offsetof(GlobalUniformData, waterDetailNormalStrength) == 576);
	static_assert(offsetof(GlobalUniformData, waterSSRStrength) == 580);
	static_assert(offsetof(GlobalUniformData, waterUnderwaterFogDensity) == 584);
	static_assert(offsetof(GlobalUniformData, waterSpecularAAStrength) == 588);
	static_assert(offsetof(GlobalUniformData, waterMurkiness) == 592);
	static_assert(offsetof(GlobalUniformData, waterWindSpeed) == 596);
	static_assert(offsetof(GlobalUniformData, waterFoamPersistence) == 600);
	static_assert(offsetof(GlobalUniformData, waterFoamLifetime) == 604);
	static_assert(offsetof(GlobalUniformData, cloudLayerBottomM) == 608);
	static_assert(offsetof(GlobalUniformData, cloudLayerTopM) == 612);
	static_assert(offsetof(GlobalUniformData, cloudCoverageMapScale) == 616);
	static_assert(offsetof(GlobalUniformData, cloudCoverageContrast) == 620);
	static_assert(offsetof(GlobalUniformData, cloudNoiseScale) == 624);
	static_assert(offsetof(GlobalUniformData, cloudAmbientIntensity) == 628);
	static_assert(offsetof(GlobalUniformData, cloudAmbientOcclusion) == 632);
	static_assert(offsetof(GlobalUniformData, cloudDetailStrength) == 636);
	static_assert(offsetof(GlobalUniformData, cloudPhaseG0) == 640);
	static_assert(offsetof(GlobalUniformData, cloudPhaseG1) == 644);
	static_assert(offsetof(GlobalUniformData, cloudPhaseBlend) == 648);
	static_assert(offsetof(GlobalUniformData, cloudMultiScatterA) == 652);
	static_assert(offsetof(GlobalUniformData, cloudMultiScatterB) == 656);
	static_assert(offsetof(GlobalUniformData, cloudMultiScatterC) == 660);
	static_assert(offsetof(GlobalUniformData, cloudShadowTapNearM) == 664);
	static_assert(offsetof(GlobalUniformData, cloudShadowTapFarM) == 668);
	static_assert(offsetof(GlobalUniformData, hiZDebugMip) == 672);
	static_assert(offsetof(GlobalUniformData, _gpuCullPad0) == 676);
	static_assert(offsetof(GlobalUniformData, _gpuCullPad1) == 680);
	static_assert(offsetof(GlobalUniformData, _gpuCullPad2) == 684);
	static_assert(offsetof(GlobalUniformData, cloudSilverIntensity) == 688);
	static_assert(offsetof(GlobalUniformData, cloudSilverSpread) == 692);
	static_assert(offsetof(GlobalUniformData, cloudWindSkew) == 696);
	static_assert(offsetof(GlobalUniformData, cloudAnvilBias) == 700);
	static_assert(offsetof(GlobalUniformData, cloudCirrusCoverage) == 704);
	static_assert(offsetof(GlobalUniformData, cloudCirrusScale) == 708);
	static_assert(offsetof(GlobalUniformData, cloudLightShaftIntensity) == 712);
	static_assert(offsetof(GlobalUniformData, cloudTemporalBlend) == 716);
	static_assert(offsetof(GlobalUniformData, cloudMaxSteps) == 720);
	static_assert(offsetof(GlobalUniformData, cloudQualityPreset) == 724);
	static_assert(offsetof(GlobalUniformData, cloudShadowMapWorldSizeM) == 728);
	static_assert(offsetof(GlobalUniformData, apFroxelMaxDistM) == 732);
	static_assert(offsetof(GlobalUniformData, cloudShadowViewProj) == 736);
	static_assert(offsetof(GlobalUniformData, terrainHeightfieldOriginX) == 800);
	static_assert(offsetof(GlobalUniformData, terrainHeightfieldOriginZ) == 804);
	static_assert(offsetof(GlobalUniformData, terrainHeightfieldExtentX) == 808);
	static_assert(offsetof(GlobalUniformData, terrainHeightfieldExtentZ) == 812);
	static_assert(offsetof(GlobalUniformData, tessMinDistance) == 816);
	static_assert(offsetof(GlobalUniformData, tessMaxDistance) == 820);
	static_assert(offsetof(GlobalUniformData, tessMaxFactor) == 824);
	static_assert(offsetof(GlobalUniformData, waterTessMaxFactor) == 828);
	static_assert(offsetof(GlobalUniformData, grassTranslucency) == 832);
	static_assert(offsetof(GlobalUniformData, grassShadowMaskStrength) == 836);
	static_assert(offsetof(GlobalUniformData, grassFarParallaxStrength) == 840);
	static_assert(offsetof(GlobalUniformData, _grassPad0) == 844);
	static_assert(offsetof(GlobalUniformData, windDirectionAndSpeed) == 848);
	static_assert(offsetof(GlobalUniformData, windGustParams) == 864);
	static_assert(offsetof(GlobalUniformData, windTurbulenceParams) == 880);
	static_assert(offsetof(GlobalUniformData, windMultipliersAndFlags) == 896);
	static_assert(offsetof(GlobalUniformData, altitudeWindDirectionAndSpeed) == 912);
	static_assert(offsetof(GlobalUniformData, cloudWindOffset) == 928);
	static_assert(sizeof(GlobalUniformData) == 944);
}
