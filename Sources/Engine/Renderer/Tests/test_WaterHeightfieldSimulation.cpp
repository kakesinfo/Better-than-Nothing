#include <Renderer/WaterHeightfieldSimulation.hpp>
#include <gtest/gtest.h>
#include <algorithm>
#include <cmath>
#include <limits>

using namespace BetterThanNothing;

namespace
{
	constexpr std::size_t Index(const int x, const int z)
	{
		return static_cast<std::size_t>(z) * WaterHeightfieldSimulation::kVerticesPerSide + x;
	}
}

TEST(WaterHeightfieldSimulationTest, FractionalMotionIsStableAndCellShiftReprojectsExactly)
{
	WaterHeightfieldSimulation simulation{};
	simulation.Reset(Vector2(0.0f, 0.0f), 0.5f);
	EXPECT_FLOAT_EQ(simulation.GetOrigin().GetX(), -32.0f);
	EXPECT_FLOAT_EQ(simulation.GetOrigin().GetY(), -32.0f);
	simulation.ApplyImpulse(Vector2(0.0f, 0.0f), 2.0f);
	const auto before = simulation.GetVelocities();
	ASSERT_GT(before[Index(64, 64)], 0.0f);

	simulation.Reproject(Vector2(0.1f, 0.1f)); // same snapped cell
	EXPECT_EQ(simulation.GetVelocities(), before);

	simulation.Reproject(Vector2(0.5f, 0.0f)); // exactly one cell +X
	EXPECT_FLOAT_EQ(simulation.GetOrigin().GetX(), -31.5f);
	EXPECT_FLOAT_EQ(simulation.GetVelocities()[Index(63, 64)], before[Index(64, 64)]);
	EXPECT_FLOAT_EQ(simulation.GetVelocities()[Index(64, 64)], before[Index(65, 64)]);
}

TEST(WaterHeightfieldSimulationTest, ReprojectionKeepsEveryDirichletBorderAtRest)
{
	WaterHeightfieldSimulation simulation{};
	simulation.Reset(Vector2(0.0f, 0.0f), 0.5f);
	// Excite interior cell x=1. A +1-cell reprojection maps it onto x=0.
	simulation.ApplyImpulse(Vector2(-31.4f, 0.0f), 2.0f);
	const auto before = simulation.GetVelocities();
	ASSERT_GT(before[Index(1, 64)], 0.0f);

	simulation.Reproject(Vector2(0.5f, 0.0f));
	for (int i = 0; i < WaterHeightfieldSimulation::kVerticesPerSide; ++i)
	{
		for (const std::size_t index : {Index(i, 0), Index(i, WaterHeightfieldSimulation::kCells),
			Index(0, i), Index(WaterHeightfieldSimulation::kCells, i)})
		{
			EXPECT_FLOAT_EQ(simulation.GetHeights()[index], 0.0f);
			EXPECT_FLOAT_EQ(simulation.GetVelocities()[index], 0.0f);
		}
	}
}

TEST(WaterHeightfieldSimulationTest, NegativeCoordinatesAndLargeTeleportResetCleanly)
{
	WaterHeightfieldSimulation simulation{};
	simulation.Reset(Vector2(-0.3f, -0.3f), 0.5f);
	EXPECT_FLOAT_EQ(simulation.GetOrigin().GetX(), -32.5f);
	EXPECT_FLOAT_EQ(simulation.GetOrigin().GetY(), -32.5f);
	simulation.ApplyImpulse(Vector2(-0.3f, -0.3f), 1.0f);
	simulation.Reproject(Vector2(1000.0f, 1000.0f));
	EXPECT_TRUE(std::all_of(simulation.GetVelocities().begin(), simulation.GetVelocities().end(), [](float v) { return v == 0.0f; }));
	EXPECT_TRUE(std::all_of(simulation.GetHeights().begin(), simulation.GetHeights().end(), [](float h) { return h == 0.0f; }));
	EXPECT_FLOAT_EQ(simulation.GetAccumulator(), 0.0f);
}

TEST(WaterHeightfieldSimulationTest, ImpulseIsSymmetricFiniteAndBordersStayAtRest)
{
	WaterHeightfieldSimulation simulation{};
	simulation.Reset(Vector2(0.0f, 0.0f), 0.5f);
	simulation.ApplyImpulse(Vector2(0.0f, 0.0f), 2.0f);
	EXPECT_FLOAT_EQ(simulation.GetVelocities()[Index(63, 64)], simulation.GetVelocities()[Index(65, 64)]);
	EXPECT_FLOAT_EQ(simulation.GetVelocities()[Index(64, 63)], simulation.GetVelocities()[Index(64, 65)]);
	for (int i = 0; i < 8; ++i)
		simulation.Step(WaterHeightfieldSimulation::kFixedDeltaTime);
	EXPECT_TRUE(std::all_of(simulation.GetHeights().begin(), simulation.GetHeights().end(), [](float h) { return std::isfinite(h); }));
	EXPECT_TRUE(std::all_of(simulation.GetVelocities().begin(), simulation.GetVelocities().end(), [](float v) { return std::isfinite(v); }));
	EXPECT_FLOAT_EQ(simulation.GetHeights()[Index(0, 0)], 0.0f);
	EXPECT_FLOAT_EQ(simulation.GetVelocities()[Index(0, 0)], 0.0f);
}

TEST(WaterHeightfieldSimulationTest, LaplacianUsesPhysicalCellArea)
{
	constexpr float dt = WaterHeightfieldSimulation::kFixedDeltaTime;
	for (const float requestedCellSize : {0.25f, 0.5f, 1.0f})
	{
		SCOPED_TRACE(requestedCellSize);
		WaterHeightfieldSimulation simulation{};
		simulation.Reset(Vector2(0.0f, 0.0f), requestedCellSize);
		simulation.ApplyImpulse(Vector2(0.0f, 0.0f), 2.0f);
		simulation.Step(dt);
		const auto previousHeights = simulation.GetHeights();
		const auto previousVelocities = simulation.GetVelocities();
		simulation.Step(dt);
		const auto& nextHeights = simulation.GetHeights();
		const auto& nextVelocities = simulation.GetVelocities();
		const float cellSize = simulation.GetCellSize();
		const float damping = std::exp(-1.5f * dt);

		auto expectSubstep = [&](const int x, const int z) {
			const std::size_t index = Index(x, z);
			const float laplacian = (previousHeights[Index(x - 1, z)] + previousHeights[Index(x + 1, z)]
				+ previousHeights[Index(x, z - 1)] + previousHeights[Index(x, z + 1)]
				- 4.0f * previousHeights[index]) / (cellSize * cellSize);
			const float expectedVelocity = (previousVelocities[index]
				+ simulation.GetWaveSpeed() * simulation.GetWaveSpeed() * laplacian * dt) * damping;
			EXPECT_NEAR(nextVelocities[index], expectedVelocity, 1e-4f);
			EXPECT_NEAR(nextHeights[index], previousHeights[index] + expectedVelocity * dt, 1e-4f);
		};
		expectSubstep(64, 64);
		expectSubstep(63, 64);
		expectSubstep(64, 63);
		expectSubstep(60, 60);
	}
}

TEST(WaterHeightfieldSimulationTest, NonFiniteInputsLeaveStateUntouched)
{
	constexpr float nan = std::numeric_limits<float>::quiet_NaN();
	constexpr float infinity = std::numeric_limits<float>::infinity();
	WaterHeightfieldSimulation simulation{};
	simulation.Reset(Vector2(0.0f, 0.0f), 0.5f);
	simulation.ApplyImpulse(Vector2(0.0f, 0.0f), 1.0f);
	simulation.Step(WaterHeightfieldSimulation::kFixedDeltaTime);
	const auto previousHeights = simulation.GetHeights();
	const auto previousVelocities = simulation.GetVelocities();
	const float previousAccumulator = simulation.GetAccumulator();

	simulation.Step(nan);
	simulation.Step(infinity);
	simulation.ApplyImpulse(Vector2(nan, 0.0f), 1.0f);
	simulation.ApplyImpulse(Vector2(0.0f, infinity), 1.0f);
	simulation.ApplyImpulse(Vector2(0.0f, 0.0f), nan);
	simulation.Reproject(Vector2(nan, infinity));
	EXPECT_EQ(simulation.GetHeights(), previousHeights);
	EXPECT_EQ(simulation.GetVelocities(), previousVelocities);
	EXPECT_FLOAT_EQ(simulation.GetAccumulator(), previousAccumulator);

	simulation.Step(WaterHeightfieldSimulation::kFixedDeltaTime);
	EXPECT_TRUE(std::all_of(simulation.GetHeights().begin(), simulation.GetHeights().end(), [](float h) { return std::isfinite(h); }));
	EXPECT_TRUE(std::all_of(simulation.GetVelocities().begin(), simulation.GetVelocities().end(), [](float v) { return std::isfinite(v); }));
}

TEST(WaterHeightfieldSimulationTest, InvalidResetAndHugeCoordinatesAreRejected)
{
	constexpr float nan = std::numeric_limits<float>::quiet_NaN();
	constexpr float infinity = std::numeric_limits<float>::infinity();
	WaterHeightfieldSimulation simulation{};
	simulation.Reset(Vector2(nan, 0.0f), 0.5f);
	EXPECT_FALSE(simulation.IsInitialized());
	simulation.Reset(Vector2(0.0f, 0.0f), infinity);
	EXPECT_FALSE(simulation.IsInitialized());
	simulation.Reset(Vector2(1e30f, 0.0f), 0.5f);
	EXPECT_FALSE(simulation.IsInitialized());

	simulation.Reset(Vector2(0.0f, 0.0f), 0.5f);
	ASSERT_TRUE(simulation.IsInitialized());
	const Vector2 origin = simulation.GetOrigin();
	simulation.Reproject(Vector2(1e30f, -1e30f));
	EXPECT_EQ(simulation.GetOrigin(), origin);
	simulation.ApplyImpulse(Vector2(1e30f, -1e30f), 1.0f);
	EXPECT_TRUE(std::all_of(simulation.GetVelocities().begin(), simulation.GetVelocities().end(), [](float v) { return v == 0.0f; }));
	simulation.ApplyImpulse(Vector2(0.0f, 0.0f), 1.0f);
	simulation.Step(WaterHeightfieldSimulation::kFixedDeltaTime);
	EXPECT_TRUE(std::all_of(simulation.GetHeights().begin(), simulation.GetHeights().end(), [](float h) { return std::isfinite(h); }));
}

TEST(WaterHeightfieldSimulationTest, MinimumCellSizeRemainsStableOverTenSeconds)
{
	WaterHeightfieldSimulation simulation{};
	simulation.Reset(Vector2(0.0f, 0.0f), 0.01f);
	simulation.ApplyImpulse(Vector2(0.0f, 0.0f), 1.0f);
	for (int step = 0; step < 600; ++step)
		simulation.Step(WaterHeightfieldSimulation::kFixedDeltaTime);

	EXPECT_LE(simulation.GetWaveSpeed() * WaterHeightfieldSimulation::kFixedDeltaTime / simulation.GetCellSize(),
		1.0f / std::sqrt(2.0f) + 1e-5f);
	for (const float height : simulation.GetHeights())
	{
		EXPECT_TRUE(std::isfinite(height));
		EXPECT_LT(std::abs(height), 100.0f);
	}
	for (const float velocity : simulation.GetVelocities())
	{
		EXPECT_TRUE(std::isfinite(velocity));
		EXPECT_LT(std::abs(velocity), 100.0f);
	}
}

TEST(WaterHeightfieldSimulationTest, MinimumCellSizeExercisesCflClampWithSafetyMargin)
{
	WaterHeightfieldSimulation simulation{};
	simulation.Reset(Vector2(0.0f, 0.0f), 0.01f);
	ASSERT_FLOAT_EQ(simulation.GetCellSize(), 0.05f);
	EXPECT_LT(simulation.GetWaveSpeed(), 2.0f);

	const float cfl = simulation.GetWaveSpeed() * WaterHeightfieldSimulation::kFixedDeltaTime / simulation.GetCellSize();
	EXPECT_NEAR(cfl, 0.90f / std::sqrt(2.0f), 1e-5f);
	EXPECT_LE(cfl, 0.90f / std::sqrt(2.0f) + 1e-5f);
}

TEST(WaterHeightfieldSimulationTest, CflLimitAndSubstepCapPreventInstability)
{
	WaterHeightfieldSimulation simulation{};
	simulation.Reset(Vector2(0.0f, 0.0f), 0.01f);
	const float cfl = simulation.GetWaveSpeed() * WaterHeightfieldSimulation::kFixedDeltaTime / simulation.GetCellSize();
	EXPECT_LE(cfl, 1.0f / std::sqrt(2.0f) + 1e-5f);
	simulation.ApplyImpulse(Vector2(0.0f, 0.0f), 1.0f);
	simulation.Step(1.0f);
	EXPECT_FLOAT_EQ(simulation.GetAccumulator(), 0.0f);
	EXPECT_TRUE(std::all_of(simulation.GetHeights().begin(), simulation.GetHeights().end(), [](float h) { return std::isfinite(h); }));
}

TEST(WaterHeightfieldSimulationTest, ResetClearsAllHistoryBeforeReenable)
{
	WaterHeightfieldSimulation simulation{};
	simulation.Reset(Vector2(0.0f, 0.0f), 0.5f);
	simulation.ApplyImpulse(Vector2(0.0f, 0.0f), 2.0f);
	simulation.Step(WaterHeightfieldSimulation::kFixedDeltaTime);
	ASSERT_TRUE(std::any_of(simulation.GetVelocities().begin(), simulation.GetVelocities().end(), [](float v) { return v != 0.0f; }));

	simulation.Reset(Vector2(0.25f, -0.25f), 0.5f);
	EXPECT_TRUE(simulation.IsInitialized());
	EXPECT_TRUE(std::all_of(simulation.GetHeights().begin(), simulation.GetHeights().end(), [](float h) { return h == 0.0f; }));
	EXPECT_TRUE(std::all_of(simulation.GetVelocities().begin(), simulation.GetVelocities().end(), [](float v) { return v == 0.0f; }));
	EXPECT_FLOAT_EQ(simulation.GetAccumulator(), 0.0f);
}
