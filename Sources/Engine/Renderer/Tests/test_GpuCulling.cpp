#include "Passes/HiZPass.hpp"

#include <Common/RenderSettings.hpp>
#include <Math/Matrix4.hpp>
#include <Math/Vector3.hpp>
#include <Renderer/System/RenderSystem.hpp>
#include <gtest/gtest.h>

#include <array>

using namespace BetterThanNothing;

TEST(HiZPassTest, ComputeMipLevelsMatchesExpectedChainLength)
{
	EXPECT_EQ(HiZPass::ComputeMipLevels(0u, 0u), 1u);
	EXPECT_EQ(HiZPass::ComputeMipLevels(1u, 1u), 1u);
	EXPECT_EQ(HiZPass::ComputeMipLevels(2u, 2u), 2u);
	EXPECT_EQ(HiZPass::ComputeMipLevels(1920u, 1080u), 11u);
	EXPECT_EQ(HiZPass::ComputeMipLevels(1280u, 720u), 11u);
	EXPECT_EQ(HiZPass::ComputeMipLevels(256u, 128u), 9u);
}

TEST(HiZPassTest, IsCameraCutDetectsLargeTranslationAndRotation)
{
	const Matrix4 id = Matrix4::Identity;
	EXPECT_FALSE(HiZPass::IsCameraCut(Vector3(0.0f, 0.0f, 0.0f), Vector3(1.0f, 0.0f, 0.0f), id, id));
	EXPECT_TRUE(HiZPass::IsCameraCut(Vector3(0.0f, 0.0f, 0.0f), Vector3(11.0f, 0.0f, 0.0f), id, id));

	const Matrix4 flipped = Matrix4::Identity.Rotate(180.0f, Vector3::Up);
	EXPECT_TRUE(HiZPass::IsCameraCut(Vector3::Zero, Vector3::Zero, id, flipped));
}

TEST(GpuCullingTest, CompareCpuVsGpuVisibilityRespectsHiZMode)
{
	const std::array<uint8_t, 4>	cpu = {1u, 1u, 0u, 0u};
	const std::array<uint32_t, 4>	gpuOccluded = {1u, 0u, 0u, 0u};
	const std::array<uint32_t, 4>	gpuFalsePos = {1u, 1u, 1u, 0u};

	// Without Hi-Z, occlusion discrepancy counts as a mismatch.
	EXPECT_EQ(RenderSystem::CompareCpuVsGpuVisibility(cpu, gpuOccluded, false), 1u);
	// With Hi-Z, GPU may legitimately hide objects inside the frustum.
	EXPECT_EQ(RenderSystem::CompareCpuVsGpuVisibility(cpu, gpuOccluded, true), 0u);
	// GPU visible when CPU frustum culled is always a mismatch.
	EXPECT_EQ(RenderSystem::CompareCpuVsGpuVisibility(cpu, gpuFalsePos, true), 1u);
}

TEST(GpuCullingTest, RenderSettingsDefaultsAreValid)
{
	const RenderSettingsData& s = RenderSettings::Get();
	EXPECT_TRUE(s.enableGPUCulling);
	EXPECT_TRUE(s.enableHiZOcclusion);
	EXPECT_FALSE(s.freezeCulling);
	EXPECT_FALSE(s.debugShowCulled);
	EXPECT_FALSE(s.validateGPUCulling);
	EXPECT_GE(s.hiZDebugMip, 0);
	EXPECT_GT(s.hiZDepthBias, 0.0f);
}
