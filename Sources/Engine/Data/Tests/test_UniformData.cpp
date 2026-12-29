#include <Data/Graphics/DynamicUniformData.hpp>
#include <Data/Graphics/GlobalUniformData.hpp>
#include <gtest/gtest.h>

using namespace BetterThanNothing;

TEST(UniformDataTest, DynamicAndGlobalUniformDataMatchStd140Layout)
{
	static_assert(sizeof(DynamicUniformData) == 128);
	static_assert(offsetof(DynamicUniformData, model) == 0);
	static_assert(offsetof(DynamicUniformData, prevModel) == 64);

	static_assert(sizeof(GlobalUniformData) == 672);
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
