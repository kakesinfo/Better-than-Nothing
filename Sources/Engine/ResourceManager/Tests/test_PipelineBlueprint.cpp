#include <RenderingDevice/Handle.hpp>
#include <RenderingDevice/PipelineDescription.hpp>
#include <ResourceManager/PipelineBlueprint.hpp>
#include <gtest/gtest.h>

using namespace BetterThanNothing;

TEST(PipelineBlueprintMrt, DefaultsToEmptyColorFormats)
{
	PipelineBlueprint blueprint;
	EXPECT_TRUE(blueprint.GetColorFormats().empty());

	PipelineDescription desc{};
	EXPECT_TRUE(desc.colorFormats.empty());
}

TEST(PipelineBlueprintMrt, DefaultsToD32DepthUnlessExplicitlyDisabled)
{
	PipelineBlueprint blueprint;
	EXPECT_EQ(blueprint.GetDepthFormat(), TextureFormat::D32_SFLOAT);

	blueprint.SetDepthFormat(TextureFormat::Undefined);
	EXPECT_EQ(blueprint.GetDepthFormat(), TextureFormat::Undefined);
}

TEST(PipelineBlueprintMrt, SetColorFormatsStoresAndChainsFourTargets)
{
	PipelineBlueprint blueprint;
	const std::vector<TextureFormat> mrtFormats = {
		TextureFormat::R8G8B8A8_UNORM,
		TextureFormat::R16G16_SFLOAT,
		TextureFormat::R8G8B8A8_UNORM,
		TextureFormat::R16G16_SFLOAT,
	};

	PipelineBlueprint* chained = blueprint.SetColorFormats(mrtFormats);
	EXPECT_EQ(chained, &blueprint);
	ASSERT_EQ(blueprint.GetColorFormats().size(), 4u);
	EXPECT_EQ(blueprint.GetColorFormats(), mrtFormats);
}

TEST(PipelineBlueprintMrt, DefaultsToTriangleListAndSupportsTessellationPatches)
{
	PipelineBlueprint blueprint;
	EXPECT_EQ(blueprint.GetTopology(), PrimitiveTopology::TriangleList);
	EXPECT_EQ(blueprint.GetPatchControlPoints(), 0u);

	PipelineBlueprint* chained = blueprint.SetTopology(PrimitiveTopology::PatchList)->SetPatchControlPoints(3u);
	EXPECT_EQ(chained, &blueprint);
	EXPECT_EQ(blueprint.GetTopology(), PrimitiveTopology::PatchList);
	EXPECT_EQ(blueprint.GetPatchControlPoints(), 3u);
}
