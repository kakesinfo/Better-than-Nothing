#include <Renderer/RenderPass.hpp>
#include <gtest/gtest.h>

using namespace BetterThanNothing;

TEST(RenderTargetsTest, RenderPassContextExposesGBufferHistoryAndHdrHandles)
{
	RenderPassContext ctx{};
	EXPECT_FALSE(ctx.gbufferAlbedo.IsValid());
	EXPECT_FALSE(ctx.gbufferNormal.IsValid());
	EXPECT_FALSE(ctx.gbufferMaterial.IsValid());
	EXPECT_FALSE(ctx.gbufferMotion.IsValid());
	EXPECT_FALSE(ctx.prevDepthTarget.IsValid());
	EXPECT_FALSE(ctx.prevNormalTarget.IsValid());
	EXPECT_FALSE(ctx.hdrColor.IsValid());
	EXPECT_FALSE(ctx.depthTarget.IsValid());
	EXPECT_FALSE(ctx.waterReflectionTargets.IsValid());
	EXPECT_FALSE(ctx.waterRefractionTargets.IsValid());
	EXPECT_FALSE(ctx.waterReflectionEnabled);
	EXPECT_FALSE(ctx.waterRefractionEnabled);
	EXPECT_FALSE(ctx.waterFoamCurrent.IsValid());
	EXPECT_FALSE(ctx.waterFoamHistory.IsValid());
	EXPECT_FALSE(ctx.waterUnderwaterColor.IsValid());
	EXPECT_FALSE(ctx.waterUnderwaterDepth.IsValid());
	EXPECT_FALSE(ctx.waterUnderwaterCompositeDescriptorSet.IsValid());
	EXPECT_FALSE(ctx.waterFoamWritten);
}

TEST(RenderTargetsTest, WaterOffscreenTargetsRequireCompleteHalfResSet)
{
	WaterOffscreenTargets targets{};
	EXPECT_FALSE(targets.IsValid());

	const Handle valid(1u, 1u, 1u);
	targets.color = valid;
	targets.depth = valid;
	targets.gbufferAlbedo = valid;
	targets.gbufferNormal = valid;
	targets.gbufferMaterial = valid;
	targets.gbufferMotion = valid;
	targets.gbufferEmissive = valid;
	targets.width = 640;
	targets.height = 360;
	EXPECT_TRUE(targets.IsValid());

	targets.gbufferMotion = {};
	EXPECT_FALSE(targets.IsValid());
}
