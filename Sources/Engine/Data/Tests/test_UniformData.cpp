#include <Data/Graphics/DynamicUniformData.hpp>
#include <Data/Graphics/GlobalUniformData.hpp>
#include <Data/Graphics/GpuCullData.hpp>
#include <Data/Graphics/GrassGpuData.hpp>
#include <gtest/gtest.h>

using namespace BetterThanNothing;

TEST(UniformDataTest, DynamicAndGlobalUniformDataMatchStd140Layout)
{
	static_assert(sizeof(DynamicUniformData) == 128);
	static_assert(offsetof(DynamicUniformData, model) == 0);
	static_assert(offsetof(DynamicUniformData, prevModel) == 64);

	static_assert(sizeof(GlobalUniformData) == 944);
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
	static_assert(offsetof(GlobalUniformData, terrainHeightfieldOriginX) == 800);
	static_assert(offsetof(GlobalUniformData, terrainHeightfieldOriginZ) == 804);
	static_assert(offsetof(GlobalUniformData, terrainHeightfieldExtentX) == 808);
	static_assert(offsetof(GlobalUniformData, terrainHeightfieldExtentZ) == 812);
	static_assert(offsetof(GlobalUniformData, tessMinDistance) == 816);
	static_assert(offsetof(GlobalUniformData, tessMaxDistance) == 820);
	static_assert(offsetof(GlobalUniformData, tessMaxFactor) == 824);
	static_assert(offsetof(GlobalUniformData, waterTessMaxFactor) == 828);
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
	static_assert(offsetof(GlobalUniformData, viewProj) == 128);
	static_assert(offsetof(GlobalUniformData, invViewProj) == 192);
	static_assert(offsetof(GlobalUniformData, unjitteredViewProj) == 256);
	static_assert(offsetof(GlobalUniformData, prevUnjitteredViewProj) == 320);
	static_assert(offsetof(GlobalUniformData, pointLightCount) == 432);
	static_assert(offsetof(GlobalUniformData, frameIndex) == 436);
	static_assert(offsetof(GlobalUniformData, screenWidth) == 440);
	static_assert(offsetof(GlobalUniformData, screenHeight) == 444);
	static_assert(offsetof(GlobalUniformData, debugView) == 448);
	static_assert(offsetof(GlobalUniformData, toneMapMode) == 452);
	static_assert(offsetof(GlobalUniformData, flags) == 456);
	static_assert(offsetof(GlobalUniformData, taaBlendFactor) == 460);
	static_assert(offsetof(GlobalUniformData, skyLuminanceNits) == 464);
	static_assert(offsetof(GlobalUniformData, time) == 496);
	static_assert(offsetof(GlobalUniformData, cloudShadowStrength) == 540);
	static_assert(offsetof(GlobalUniformData, tileCountX) == 544);
	static_assert(offsetof(GlobalUniformData, tileCountY) == 548);
	static_assert(offsetof(GlobalUniformData, maxLightsPerTile) == 552);
	static_assert(offsetof(GlobalUniformData, tileSizePx) == 556);
	static_assert(offsetof(GlobalUniformData, emissiveIntensity) == 560);
	static_assert(offsetof(GlobalUniformData, bloomIntensity) == 564);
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

	SUCCEED();
}

TEST(UniformDataTest, GpuCullDataMatchesStd430AndStd140Layout)
{
	static_assert(sizeof(GpuCullObjectData) == 144);
	static_assert(offsetof(GpuCullObjectData, worldMatrix) == 0);
	static_assert(offsetof(GpuCullObjectData, boundsMin) == 64);
	static_assert(offsetof(GpuCullObjectData, boundsMax) == 80);
	static_assert(offsetof(GpuCullObjectData, objectId) == 96);
	static_assert(offsetof(GpuCullObjectData, indexCount) == 100);
	static_assert(offsetof(GpuCullObjectData, viewMask) == 104);
	static_assert(offsetof(GpuCullObjectData, firstIndex) == 108);
	static_assert(offsetof(GpuCullObjectData, vertexOffset) == 112);
	static_assert(offsetof(GpuCullObjectData, bucketIndex) == 116);
	static_assert(offsetof(GpuCullObjectData, bucketFirstCommand) == 120);
	static_assert(offsetof(GpuCullObjectData, instanceBatchIndex) == 124);
	static_assert(offsetof(GpuCullObjectData, instanceBatchFirstInstance) == 128);
	static_assert(offsetof(GpuCullObjectData, instanceSourceIndex) == 132);
	static_assert(offsetof(GpuCullObjectData, _pad2) == 136);
	static_assert(offsetof(GpuCullObjectData, _pad3) == 140);

	static_assert(sizeof(InstanceData) == 128);
	static_assert(offsetof(InstanceData, model) == 0);
	static_assert(offsetof(InstanceData, prevModel) == 64);

	static_assert(sizeof(MdiObjectData) == 144);
	static_assert(offsetof(MdiObjectData, model) == 0);
	static_assert(offsetof(MdiObjectData, prevModel) == 64);
	static_assert(offsetof(MdiObjectData, materialIndex) == 128);

	static_assert(sizeof(BindlessMaterialData) == 64);
	static_assert(offsetof(BindlessMaterialData, baseColorFactor) == 0);
	static_assert(offsetof(BindlessMaterialData, emissiveFactor) == 16);
	static_assert(offsetof(BindlessMaterialData, metallicFactor) == 28);
	static_assert(offsetof(BindlessMaterialData, roughnessFactor) == 32);
	static_assert(offsetof(BindlessMaterialData, alphaCutoff) == 36);
	static_assert(offsetof(BindlessMaterialData, albedoTexIndex) == 40);
	static_assert(offsetof(BindlessMaterialData, normalTexIndex) == 44);
	static_assert(offsetof(BindlessMaterialData, metallicRoughnessTexIndex) == 48);
	static_assert(offsetof(BindlessMaterialData, aoTexIndex) == 52);

	static_assert(sizeof(GpuCullUniformData) == 160);
	static_assert(offsetof(GpuCullUniformData, viewProj) == 0);
	static_assert(offsetof(GpuCullUniformData, prevViewProj) == 64);
	static_assert(offsetof(GpuCullUniformData, objectCount) == 128);
	static_assert(offsetof(GpuCullUniformData, viewBit) == 132);
	static_assert(offsetof(GpuCullUniformData, hiZWidth) == 136);
	static_assert(offsetof(GpuCullUniformData, hiZHeight) == 140);
	static_assert(offsetof(GpuCullUniformData, hiZMipLevels) == 144);
	static_assert(offsetof(GpuCullUniformData, flags) == 148);
	static_assert(offsetof(GpuCullUniformData, depthBias) == 152);
	static_assert(offsetof(GpuCullUniformData, nearPlane) == 156);

	static_assert(sizeof(GpuCullStats) == 16);

	SUCCEED();
}

TEST(UniformDataTest, GrassGpuDataMatchesStd430AndStd140Layout)
{
	static_assert(sizeof(GrassPatchBlade) == 32);
	static_assert(sizeof(GrassBladeSimState) == 32);
	static_assert(sizeof(GrassVisibleBlade) == 64);
	static_assert(sizeof(GrassCullStats) == 32);
	static_assert(offsetof(GrassUniformData, colliders) == 256);
	static_assert(offsetof(GrassUniformData, windDirectionAndSpeed) == 256 + MAX_GRASS_COLLIDERS * 16);
	static_assert(offsetof(GrassUniformData, windGustParams) == 256 + MAX_GRASS_COLLIDERS * 16 + 16);
	static_assert(offsetof(GrassUniformData, windTurbulenceParams) == 256 + MAX_GRASS_COLLIDERS * 16 + 32);
	static_assert(sizeof(GrassUniformData) == 256 + MAX_GRASS_COLLIDERS * 16 + 48);

	SUCCEED();
}
