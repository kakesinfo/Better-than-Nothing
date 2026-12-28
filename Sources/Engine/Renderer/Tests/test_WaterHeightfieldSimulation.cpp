#include <Renderer/WaterHeightfieldSimulation.hpp>
#include <gtest/gtest.h>
#include <algorithm>
#include <cmath>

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
