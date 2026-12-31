#include <gtest/gtest.h>

#include <Common/JobSystem.hpp>
#include <Terrain/TerrainGenerator.hpp>
#include <numeric>

using namespace BetterThanNothing;

TEST(TerrainGeneratorTest, SponzaPlateauIsFlatAndAtTargetHeight)
{
	const TerrainGenerator gen;
	EXPECT_NEAR(gen.SampleHeight(0.0f, 0.0f), -0.18f, 1e-4f);
	EXPECT_NEAR(gen.SampleHeight(-10.0f, 5.0f), -0.18f, 1e-4f);
	EXPECT_NEAR(gen.SampleNormal(0.0f, 0.0f).GetY(), 1.0f, 1e-4f);
}

TEST(TerrainGeneratorTest, ChunkBorderNormalsAreContinuous)
{
	const TerrainGenerator gen;
	const MeshData		   chunkA = gen.GenerateChunkMesh(0, 0);
	const MeshData		   chunkB = gen.GenerateChunkMesh(1, 0);

	const uint32_t stride = gen.GetConfig().quadsPerChunk + 1u;
	ASSERT_EQ(chunkA.vertices.size(), static_cast<size_t>(stride) * stride);
	ASSERT_EQ(chunkB.vertices.size(), static_cast<size_t>(stride) * stride);

	for (uint32_t z = 0; z < stride; ++z)
	{
		const VertexData& rightEdgeA = chunkA.vertices[z * stride + (stride - 1u)];
		const VertexData& leftEdgeB = chunkB.vertices[z * stride];
		EXPECT_NEAR(rightEdgeA.position.GetY(), leftEdgeB.position.GetY(), 1e-5f);
		EXPECT_NEAR(rightEdgeA.normal.GetX(), leftEdgeB.normal.GetX(), 1e-5f);
		EXPECT_NEAR(rightEdgeA.normal.GetY(), leftEdgeB.normal.GetY(), 1e-5f);
		EXPECT_NEAR(rightEdgeA.normal.GetZ(), leftEdgeB.normal.GetZ(), 1e-5f);
	}
}

TEST(TerrainGeneratorTest, SplatWeightsSumToOne)
{
	const TerrainGenerator gen;
	const auto			   w = gen.ComputeSplatWeights(25.0f, 25.0f, 1.5f, 0.1f);
	const float			   sum = std::accumulate(w.begin(), w.end(), 0.0f);
	EXPECT_NEAR(sum, 1.0f, 1e-4f);
}

TEST(TerrainGeneratorTest, WaterChunkOnlyEmitsNearBasins)
{
	const TerrainGenerator gen;
	// Chunk (1, 0) covers [32..64] x [0..32], containing the east lake at (48, 0)
	const MeshData lakeWater = gen.GenerateWaterChunkMesh(1, 0);
	EXPECT_FALSE(lakeWater.vertices.empty());
	EXPECT_FALSE(lakeWater.indices.empty());
	for (const auto& v : lakeWater.vertices)
		EXPECT_FLOAT_EQ(v.position.GetY(), gen.GetConfig().waterLevel);
}

TEST(TerrainGeneratorTest, WaterDepthIsZeroOutsideGeneratedChunks)
{
	TerrainConfig config = TerrainConfig::CreateSponzaLandscapeDefaults();
	config.waterLevel = 1000.0f; // Make every generated corner wet for a discriminating test.
	config.chunkMinX = -1;
	config.chunkMaxX = 0;
	config.chunkMinZ = -2;
	config.chunkMaxZ = 1;
	config.chunkSize = 8.0f;
	config.quadsPerChunk = 4u;
	const TerrainGenerator gen(config);
	constexpr float minX = -8.0f;
	constexpr float maxX = 8.0f;
	constexpr float minZ = -16.0f;
	constexpr float maxZ = 16.0f;

	EXPECT_GT(gen.SampleWaterDepth(0.0f, 0.0f), 0.0f);
	EXPECT_GT(gen.SampleWaterDepth(minX, minZ), 0.0f);
	EXPECT_GT(gen.SampleWaterDepth(maxX, maxZ), 0.0f);
	EXPECT_FLOAT_EQ(gen.SampleWaterDepth(minX - 0.01f, 0.0f), 0.0f);
	EXPECT_FLOAT_EQ(gen.SampleWaterDepth(maxX + 0.01f, 0.0f), 0.0f);
	EXPECT_FLOAT_EQ(gen.SampleWaterDepth(0.0f, minZ - 0.01f), 0.0f);
	EXPECT_FLOAT_EQ(gen.SampleWaterDepth(0.0f, maxZ + 0.01f), 0.0f);
	EXPECT_FLOAT_EQ(gen.SampleWaterDepth(-1000.0f, 1000.0f), 0.0f);
}

TEST(TerrainGeneratorTest, WaterFlowVelocityBlendsOpposingGradientsThroughZero)
{
	const Vector2 fallback = Vector2(0.85f, 0.52f).Normalized();
	const Vector2 flat = ComputeWaterFlowVelocity(Vector2::Zero);
	EXPECT_NEAR(flat.GetX(), fallback.GetX() * 0.15f, 1e-6f);
	EXPECT_NEAR(flat.GetY(), fallback.GetY() * 0.15f, 1e-6f);

	const Vector2 steep = ComputeWaterFlowVelocity(Vector2(2.0f, 0.0f));
	EXPECT_NEAR(steep.GetX(), -1.0f, 1e-6f);
	EXPECT_NEAR(steep.GetY(), 0.0f, 1e-6f);

	// At the blend midpoint, downhill exactly opposes the fallback direction.
	const Vector2 midpoint = ComputeWaterFlowVelocity(fallback * 0.0055f);
	EXPECT_NEAR(midpoint.GetX(), 0.0f, 1e-6f);
	EXPECT_NEAR(midpoint.GetY(), 0.0f, 1e-6f);
	const Vector2 before = ComputeWaterFlowVelocity(fallback * 0.0054f);
	const Vector2 after = ComputeWaterFlowVelocity(fallback * 0.0056f);
	EXPECT_LT(Vector2::Distance(before, after), 0.011f);
}

TEST(TerrainGeneratorTest, GrassChunkExcludesSponzaAndUnderwater)
{
	const TerrainGenerator gen;
	const MeshData		   grass = gen.GenerateGrassChunkMesh(0, 0);
	EXPECT_FALSE(grass.vertices.empty());
	EXPECT_EQ(grass.vertices.size() % 5u, 0u);
	EXPECT_EQ(grass.indices.size() % 9u, 0u);

	const auto& sponza = gen.GetConfig().sponzaPlateau;
	for (size_t i = 0; i < grass.vertices.size(); i += 5u)
	{
		const Vector3& basePos = grass.vertices[i].position;
		const bool	   insideSponza = basePos.GetX() >= sponza.minX && basePos.GetX() <= sponza.maxX && basePos.GetZ() >= sponza.minZ && basePos.GetZ() <= sponza.maxZ;
		EXPECT_FALSE(insideSponza);
		EXPECT_GE(basePos.GetY(), gen.GetConfig().waterLevel + 0.10f);
	}
}

TEST(TerrainGeneratorTest, GrassChunkDensityFadesWithDistanceFromOrigin)
{
	const TerrainGenerator gen;
	// Chunk (0, 0) center is ~45m from origin: inside the 250m full-density
	// radius, so grass is generated.
	const MeshData nearGrass = gen.GenerateGrassChunkMesh(0, 0);
	EXPECT_FALSE(nearGrass.vertices.empty());

	// Chunks whose center lies beyond the 600m zero-density radius return an
	// empty mesh deterministically (early return before any terrain sampling).
	// (15, 15) center ~1403m; (-16, -16) center ~1403m on the opposite corner.
	const MeshData farGrassA = gen.GenerateGrassChunkMesh(15, 15);
	EXPECT_TRUE(farGrassA.vertices.empty());
	EXPECT_TRUE(farGrassA.indices.empty());
	const MeshData farGrassB = gen.GenerateGrassChunkMesh(-16, -16);
	EXPECT_TRUE(farGrassB.vertices.empty());
	EXPECT_TRUE(farGrassB.indices.empty());
}

TEST(TerrainGeneratorTest, BakeHeightfieldMatchesWorldBoundsAndSamples)
{
	TerrainConfig config = TerrainConfig::CreateSponzaLandscapeDefaults();
	config.heightfieldResolution = 65u;
	const TerrainGenerator		 gen(config);
	const TerrainHeightfieldData hf = gen.BakeHeightfield();

	EXPECT_EQ(hf.width, 65u);
	EXPECT_EQ(hf.height, 65u);
	ASSERT_EQ(hf.heights.size(), static_cast<size_t>(65u * 65u));

	const float expectedOriginX = static_cast<float>(config.chunkMinX) * config.chunkSize;
	const float expectedOriginZ = static_cast<float>(config.chunkMinZ) * config.chunkSize;
	const float expectedExtentX = static_cast<float>(config.chunkMaxX - config.chunkMinX + 1) * config.chunkSize;
	const float expectedExtentZ = static_cast<float>(config.chunkMaxZ - config.chunkMinZ + 1) * config.chunkSize;
	EXPECT_FLOAT_EQ(hf.originX, expectedOriginX);
	EXPECT_FLOAT_EQ(hf.originZ, expectedOriginZ);
	EXPECT_FLOAT_EQ(hf.extentX, expectedExtentX);
	EXPECT_FLOAT_EQ(hf.extentZ, expectedExtentZ);

	EXPECT_NEAR(hf.heights[0], gen.SampleHeight(hf.originX, hf.originZ), 1e-4f);
	EXPECT_NEAR(hf.heights[64u], gen.SampleHeight(hf.originX + hf.extentX, hf.originZ), 1e-4f);
	EXPECT_NEAR(hf.heights[64u * 65u], gen.SampleHeight(hf.originX, hf.originZ + hf.extentZ), 1e-4f);
	EXPECT_NEAR(hf.heights[64u * 65u + 64u], gen.SampleHeight(hf.originX + hf.extentX, hf.originZ + hf.extentZ), 1e-4f);
	// Center texel (32, 32) corresponds to world (0, 0) on the Sponza plateau
	EXPECT_NEAR(hf.heights[32u * 65u + 32u], config.sponzaPlateau.targetHeight, 1e-4f);
}

TEST(TerrainGeneratorTest, ParallelBakeHeightfieldMatchesSequential)
{
	TerrainConfig config = TerrainConfig::CreateSponzaLandscapeDefaults();
	config.heightfieldResolution = 65u;
	const TerrainGenerator gen(config);
	JobSystem			   jobSystem(4);

	const TerrainHeightfieldData seq = gen.BakeHeightfield(nullptr);
	const TerrainHeightfieldData par = gen.BakeHeightfield(&jobSystem);
	EXPECT_EQ(par.heights, seq.heights);
}

TEST(TerrainGeneratorTest, GrassChunkVertexColorMatchesShaderContract)
{
	// A1 regression test: grass_gbuffer.vert / grass_gbuffer.frag expect
	// color = (r = hue variation [0..1], g = stiffness [0.25..0.95], b = random phase [0..1]).
	const TerrainGenerator gen;
	const MeshData		   grass = gen.GenerateGrassChunkMesh(0, 0);
	ASSERT_GE(grass.vertices.size(), 50u);

	float minG = 1e9f;
	float maxG = -1e9f;
	float minB = 1e9f;
	float maxB = -1e9f;
	bool  sawLowPhase = false;
	bool  sawHighPhase = false;

	for (size_t i = 0; i < grass.vertices.size(); i += 5u)
	{
		const Vector3& c = grass.vertices[i].color;
		EXPECT_GE(c.GetX(), 0.0f);
		EXPECT_LE(c.GetX(), 1.0f);
		EXPECT_GE(c.GetY(), 0.25f);
		EXPECT_LE(c.GetY(), 0.95f);
		EXPECT_GE(c.GetZ(), 0.0f);
		EXPECT_LE(c.GetZ(), 1.0f);

		minG = std::min(minG, c.GetY());
		maxG = std::max(maxG, c.GetY());
		minB = std::min(minB, c.GetZ());
		maxB = std::max(maxB, c.GetZ());
		if (c.GetZ() < 0.25f)
			sawLowPhase = true;
		if (c.GetZ() > 0.75f)
			sawHighPhase = true;
	}

	// Previously g was tint [0.75..1.15] and b was height [0.32..0.68].
	EXPECT_LT(minG, 0.50f);
	EXPECT_GT(maxG, 0.70f);
	EXPECT_TRUE(sawLowPhase);
	EXPECT_TRUE(sawHighPhase);
	EXPECT_LT(minB, 0.25f);
	EXPECT_GT(maxB, 0.75f);
}

TEST(TerrainGeneratorTest, BakeGrassDensityMapAndPaintCircle)
{
	const TerrainGenerator	  gen;
	GrassDensityMapData		  dm = gen.BakeGrassDensityMap(257u);
	ASSERT_EQ(dm.width, 257u);
	ASSERT_EQ(dm.height, 257u);
	ASSERT_EQ(dm.densities.size(), static_cast<size_t>(257u * 257u));

	// Sponza interior must have zero grass density.
	EXPECT_FLOAT_EQ(dm.Sample(0.0f, 0.0f), 0.0f);

	// East lake basin center (48, -20) is underwater -> zero density.
	EXPECT_FLOAT_EQ(dm.Sample(48.0f, -20.0f), 0.0f);

	// All texels are normalized in [0, 1].
	for (const float d : dm.densities)
	{
		EXPECT_GE(d, 0.0f);
		EXPECT_LE(d, 1.0f);
	}

	// Artist brush painting should raise density smoothly inside radius.
	dm.PaintCircle(100.0f, 100.0f, 80.0f, 0.9f, 0.5f);
	EXPECT_NEAR(dm.Sample(100.0f, 100.0f), 0.9f, 0.1f);
}
