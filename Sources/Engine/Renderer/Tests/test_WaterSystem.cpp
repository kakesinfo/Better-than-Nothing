#include <Data/Graphics/GlobalUniformData.hpp>
#include <Renderer/RenderFrameSnapshot.hpp>
#include <Renderer/System/WaterSystem.hpp>
#include <gtest/gtest.h>

using namespace BetterThanNothing;

namespace
{
	WaterViewContext MakeContext(const Vector3& cameraPos = Vector3(0.0f, 10.0f, 0.0f))
	{
		WaterViewContext ctx{};
		ctx.viewMatrix = Matrix4::Identity.Translate(-cameraPos);
		ctx.projMatrix = Matrix4::Perspective(60.0f, 16.0f / 9.0f, 0.1f, 500.0f);
		ctx.unjitteredViewProj = ctx.projMatrix * ctx.viewMatrix;
		ctx.cameraPosition = cameraPos;
		ctx.elapsedTime = 1.0f;
		ctx.reflectionTargetsValid = true;
		ctx.reflectionWidth = 640;
		ctx.reflectionHeight = 360;
		ctx.refractionTargetsValid = true;
		ctx.refractionWidth = 640;
		ctx.refractionHeight = 360;
		ctx.deviceMaxTessellation = 8.0f;
		return ctx;
	}
}

TEST(WaterSystemTest, EnablesReflectionAndRefractionWhenAboveWaterAndTargetsValid)
{
	WaterSystem			system;
	RenderFrameSnapshot snapshot{};
	snapshot.settings.enableWaterPlanarReflection = true;
	snapshot.settings.waterPlanarReflectionStrength = 0.8f;
	snapshot.settings.enableWaterRefractionTarget = true;
	snapshot.settings.waterRefractionTargetStrength = 0.6f;
	snapshot.settings.waterLevel = 0.0f;
	snapshot.settings.waterTessMaxFactor = 16.0f; // clamped to deviceMaxTessellation=8
	snapshot.settings.debugView = EDebugViewMode::Final;

	const WaterFrameData& frame = system.Update(snapshot, MakeContext(Vector3(0.0f, 10.0f, 0.0f)));

	EXPECT_TRUE(frame.reflectionEnabled);
	EXPECT_TRUE(frame.refractionEnabled);
	EXPECT_FLOAT_EQ(frame.viewData.params.GetX(), 0.8f);
	EXPECT_FLOAT_EQ(frame.viewData.params.GetY(), 0.6f);
	EXPECT_FLOAT_EQ(frame.viewData.params.GetZ(), 640.0f);
	EXPECT_FLOAT_EQ(frame.viewData.params.GetW(), 360.0f);
	EXPECT_FLOAT_EQ(frame.waterTessMaxFactor, 8.0f);
	EXPECT_FLOAT_EQ(frame.clipData[1].params.GetX(), 1.0f); // reflection clip enabled
	EXPECT_FLOAT_EQ(frame.clipData[2].params.GetX(), 1.0f); // refraction clip enabled
}

TEST(WaterSystemTest, DisablesOffscreenViewsInUnsupportedDebugMode)
{
	WaterSystem			system;
	RenderFrameSnapshot snapshot{};
	snapshot.settings.enableWaterPlanarReflection = true;
	snapshot.settings.waterPlanarReflectionStrength = 1.0f;
	snapshot.settings.enableWaterRefractionTarget = true;
	snapshot.settings.waterRefractionTargetStrength = 1.0f;
	snapshot.settings.debugView = EDebugViewMode::Albedo;

	const WaterFrameData& frame = system.Update(snapshot, MakeContext());

	EXPECT_FALSE(frame.reflectionEnabled);
	EXPECT_FALSE(frame.refractionEnabled);
	EXPECT_FLOAT_EQ(frame.viewData.params.GetX(), 0.0f);
	EXPECT_FLOAT_EQ(frame.viewData.params.GetY(), 0.0f);
}

TEST(WaterSystemTest, SpeculativeUpdateDoesNotMutateFoamHistoryUntilCommit)
{
	WaterSystem			system;
	RenderFrameSnapshot snapshot{};
	snapshot.settings.waterLevel = 0.0f;

	// Initially foam history is invalid.
	const Vector3 camPos(0.0f, 10.0f, 0.0f);
	EXPECT_FALSE(system.Update(snapshot, MakeContext(camPos)).foamHistoryValid);

	// Commit a frame where foam was written -> history becomes valid.
	system.CommitFrame(camPos, true);
	EXPECT_TRUE(system.Update(snapshot, MakeContext(camPos)).foamHistoryValid);

	// Teleport camera far away (> 10m => Distance2 > 100): Update reports invalid
	// foam history, but calling Update again back at original pos must STILL see
	// the uncommitted history as valid (speculative PrepareCpuFrame safety).
	EXPECT_FALSE(system.Update(snapshot, MakeContext(Vector3(100.0f, 10.0f, 0.0f))).foamHistoryValid);
	EXPECT_TRUE(system.Update(snapshot, MakeContext(camPos)).foamHistoryValid);

	// Once evaluated and committed at the teleported position without writing foam,
	// history stays invalid.
	EXPECT_FALSE(system.Update(snapshot, MakeContext(Vector3(100.0f, 10.0f, 0.0f))).foamHistoryValid);
	system.CommitFrame(Vector3(100.0f, 10.0f, 0.0f), false);
	EXPECT_FALSE(system.Update(snapshot, MakeContext(Vector3(100.0f, 10.0f, 0.0f))).foamHistoryValid);
}

TEST(WaterSystemTest, ApplyAndBuildOffscreenUniformsPreserveFlagsAndTileGrid)
{
	WaterSystem			system;
	RenderFrameSnapshot snapshot{};
	snapshot.settings.waterLevel = 2.5f;
	snapshot.settings.waterWaveScale = 1.3f;
	snapshot.settings.waterFoamIntensity = 0.7f;
	snapshot.settings.enableWaterPlanarReflection = true;
	snapshot.settings.waterPlanarReflectionStrength = 0.5f;
	snapshot.settings.enableWaterRefractionTarget = true;
	snapshot.settings.waterRefractionTargetStrength = 0.4f;

	system.CommitFrame(Vector3(0.0f, 10.0f, 0.0f), true);
	system.Update(snapshot, MakeContext(Vector3(0.0f, 10.0f, 0.0f)));

	GlobalUniformData mainUniforms{};
	mainUniforms.tileSizePx = 16u;
	mainUniforms.flags = GlobalRenderFlags::RTShadowsEnabled | GlobalRenderFlags::TAAEnabled | GlobalRenderFlags::LightTilingEnabled;
	system.ApplyToGlobalUniforms(mainUniforms);

	EXPECT_FLOAT_EQ(mainUniforms.waterLevel, 2.5f);
	EXPECT_FLOAT_EQ(mainUniforms.waterWaveScale, 1.3f);
	EXPECT_FLOAT_EQ(mainUniforms.waterFoamIntensity, 0.7f);
	EXPECT_NE(mainUniforms.flags & GlobalRenderFlags::WaterFoamHistoryValid, 0u);

	GlobalUniformData reflUniforms{};
	system.BuildReflectionUniforms(mainUniforms, reflUniforms);
	EXPECT_EQ(reflUniforms.screenWidth, 640u);
	EXPECT_EQ(reflUniforms.screenHeight, 360u);
	EXPECT_EQ(reflUniforms.tileCountX, 40u);
	EXPECT_EQ(reflUniforms.tileCountY, 23u);
	EXPECT_EQ(reflUniforms.flags & GlobalRenderFlags::RTShadowsEnabled, 0u);
	EXPECT_EQ(reflUniforms.flags & GlobalRenderFlags::TAAEnabled, 0u);
	EXPECT_EQ(reflUniforms.flags & GlobalRenderFlags::LightTilingEnabled, 0u);

	GlobalUniformData refrUniforms{};
	system.BuildRefractionUniforms(mainUniforms, refrUniforms);
	EXPECT_EQ(refrUniforms.screenWidth, 640u);
	EXPECT_EQ(refrUniforms.screenHeight, 360u);
	EXPECT_EQ(refrUniforms.tileCountX, 40u);
	EXPECT_EQ(refrUniforms.tileCountY, 23u);
	EXPECT_EQ(refrUniforms.flags & GlobalRenderFlags::RTShadowsEnabled, 0u);
}

TEST(WaterSystemTest, InvalidateAndResetHistoryClearFoamValidity)
{
	WaterSystem			system;
	RenderFrameSnapshot snapshot{};
	const Vector3		camPos(0.0f, 10.0f, 0.0f);

	system.CommitFrame(camPos, true);
	EXPECT_TRUE(system.Update(snapshot, MakeContext(camPos)).foamHistoryValid);

	system.InvalidateFoamHistory();
	EXPECT_FALSE(system.Update(snapshot, MakeContext(camPos)).foamHistoryValid);

	system.CommitFrame(camPos, true);
	EXPECT_TRUE(system.Update(snapshot, MakeContext(camPos)).foamHistoryValid);

	system.ResetHistory();
	EXPECT_FALSE(system.Update(snapshot, MakeContext(camPos)).foamHistoryValid);
}
