#include <Common/RenderSettings.hpp>
#include <Math/Matrix4.hpp>
#include <Math/Quaternion.hpp>
#include <Math/Vector3.hpp>
#include <Renderer/System/LightSystem.hpp>
#include <Scene/Scene.hpp>
#include <Scene/SceneObject.hpp>
#include <Scene/SceneObject_Components.hpp>
#include <Scene/System/TransformSystem.hpp>
#include <gtest/gtest.h>

#include <cmath>

using namespace BetterThanNothing;

namespace
{
	// Camera at the origin looking down -Z (identity view), 90° fov.
	Matrix4 MakeViewProj()
	{
		const Matrix4 view = Matrix4::Identity;
		const Matrix4 proj = Matrix4::Perspective(90.0f, 1.0f, 0.1f, 100.0f);
		return proj * view;
	}

	void AddPointLightAt(Scene& scene, const Vector3& position)
	{
		LightData data{};
		data.position = position;
		data.radius = 5.0f;
		data.luminousPowerLm = 1000.0f;
		scene.AddPointLight(data, "TestLight");
	}

	// Restores the global setting even when an ASSERT returns early.
	class ScopedMaxPointLights final
	{
	public:
		explicit ScopedMaxPointLights(const int value) : m_settings(RenderSettings::Get()), m_previous(m_settings.maxPointLights)
		{
			m_settings.maxPointLights = value;
		}

		~ScopedMaxPointLights() { m_settings.maxPointLights = m_previous; }

		ScopedMaxPointLights(const ScopedMaxPointLights&) = delete;
		ScopedMaxPointLights& operator=(const ScopedMaxPointLights&) = delete;

	private:
		RenderSettingsData& m_settings;
		int					m_previous;
	};
}

TEST(LightSystemTest, CollectsLightsInsideFrustumAndCullsOthers)
{
	Scene scene(nullptr);
	AddPointLightAt(scene, Vector3(0.0f, 0.0f, -10.0f)); // in front of the camera
	AddPointLightAt(scene, Vector3(0.0f, 0.0f, 10.0f));	 // behind the camera
	TransformSystem::UpdateTransforms(scene.GetRegistry());

	LightSystem			  system;
	const LightFrameData& frame = system.Update(scene, MakeViewProj(), Vector3::Zero);

	ASSERT_EQ(frame.Count(), 1u);
	EXPECT_FLOAT_EQ(frame.lights[0].position.GetZ(), -10.0f);
	EXPECT_EQ(frame.lights[0].type, ELightType::Point);
}

TEST(LightSystemTest, EmptySceneProducesEmptyFrameData)
{
	Scene		scene(nullptr);
	LightSystem system;

	const LightFrameData& frame = system.Update(scene, MakeViewProj(), Vector3::Zero);
	EXPECT_EQ(frame.Count(), 0u);
}

TEST(LightSystemTest, SpotLightDirectionComesFromWorldMinusZAxis)
{
	Scene		scene(nullptr);
	SceneObject spot = scene.CreateObject("spot");
	spot.GetTransform().SetPosition(Vector3(0.0f, 0.0f, -10.0f));
	// +90° yaw about Up maps the node's -Z axis to world -X.
	spot.GetTransform().SetRotation(Quaternion::AngleAxis(90.0f, Vector3::Up));
	auto& light = spot.AddComponent<SpotLightComponent>();
	light.innerConeAngle = 0.1f;
	light.outerConeAngle = 0.5f;
	TransformSystem::UpdateTransforms(scene.GetRegistry());

	LightSystem			  system;
	const LightFrameData& frame = system.Update(scene, MakeViewProj(), Vector3::Zero);

	ASSERT_EQ(frame.Count(), 1u);
	const LightData& data = frame.lights[0];
	EXPECT_EQ(data.type, ELightType::Spot);
	EXPECT_NEAR(data.direction.GetX(), -1.0f, 1e-5f);
	EXPECT_NEAR(data.direction.GetY(), 0.0f, 1e-5f);
	EXPECT_NEAR(data.direction.GetZ(), 0.0f, 1e-5f);
	EXPECT_FLOAT_EQ(data.cosInnerCone, std::cos(0.1f));
	EXPECT_FLOAT_EQ(data.cosOuterCone, std::cos(0.5f));
}

TEST(LightSystemTest, CapsUploadToTheNearestLights)
{
	Scene				 scene(nullptr);
	ScopedMaxPointLights maxPointLights(2);

	AddPointLightAt(scene, Vector3(0.0f, 0.0f, -5.0f));
	AddPointLightAt(scene, Vector3(0.0f, 0.0f, -10.0f));
	AddPointLightAt(scene, Vector3(0.0f, 0.0f, -50.0f));
	TransformSystem::UpdateTransforms(scene.GetRegistry());

	LightSystem			  system;
	const LightFrameData& frame = system.Update(scene, MakeViewProj(), Vector3::Zero);

	ASSERT_EQ(frame.Count(), 2u);
	// The farthest light must be excluded; the two nearest are kept.
	for (const LightData& light : frame.lights)
		EXPECT_NE(light.position.GetZ(), -50.0f);
}
