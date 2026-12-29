#include <Math/Quaternion.hpp>
#include <Math/Vector3.hpp>
#include <Scene/SceneObject_Components.hpp>
#include <gtest/gtest.h>

using namespace BetterThanNothing;

TEST(CameraControllerComponentTest, SetYawPitchClampsPitch)
{
	CameraControllerComponent controller;

	controller.SetYawPitch(42.0f, 120.0f);
	EXPECT_FLOAT_EQ(controller.yaw, 42.0f);
	EXPECT_FLOAT_EQ(controller.pitch, CameraControllerComponent::MaxPitchDegrees);

	controller.SetYawPitch(-10.0f, -120.0f);
	EXPECT_FLOAT_EQ(controller.yaw, -10.0f);
	EXPECT_FLOAT_EQ(controller.pitch, -CameraControllerComponent::MaxPitchDegrees);
}

TEST(CameraControllerComponentTest, TransformOverloadSynchronizesRotation)
{
	CameraControllerComponent controller;
	TransformComponent		  transform;

	controller.SetYawPitch(transform, 42.0f, -15.0f);

	const Quaternion expected = (Quaternion::AngleAxis(42.0f, Vector3::Up) * Quaternion::AngleAxis(-15.0f, Vector3::Right)).Normalized();
	EXPECT_EQ(controller.ComputeRotation(), expected);
	EXPECT_EQ(transform.rotation, expected);
}
