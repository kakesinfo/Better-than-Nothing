#include <Scene/Scene.hpp>
#include <Scene/System/ISystem.hpp>
#include <Scene/System/SystemManager.hpp>
#include <gtest/gtest.h>

#include <string>
#include <vector>

using namespace BetterThanNothing;

namespace
{
	class RecordingSystem final : public ISystem
	{
	public:
		RecordingSystem(std::vector<std::string>* log, std::string name) : m_log(log), m_name(std::move(name)) {}

		void Update(Scene&, const float deltaTime) override
		{
			m_log->push_back(m_name);
			m_lastDeltaTime = deltaTime;
		}

		[[nodiscard]] std::string_view GetName() const override { return m_name; }

		float m_lastDeltaTime = 0.0f;

	private:
		std::vector<std::string>* m_log;
		std::string				  m_name;
	};
}

TEST(SystemManagerTest, SystemsRunInRegistrationOrder)
{
	Scene					 scene(nullptr);
	SystemManager			 manager;
	std::vector<std::string> log;

	manager.AddSystem<RecordingSystem>(&log, "first");
	manager.AddSystem<RecordingSystem>(&log, "second");
	manager.AddSystem<RecordingSystem>(&log, "third");

	manager.Update(scene, 0.016f);

	EXPECT_EQ(log, (std::vector<std::string>{"first", "second", "third"}));
}

TEST(SystemManagerTest, DisabledSystemsAreSkipped)
{
	Scene					 scene(nullptr);
	SystemManager			 manager;
	std::vector<std::string> log;

	manager.AddSystem<RecordingSystem>(&log, "first");
	manager.AddSystem<RecordingSystem>(&log, "second");

	ASSERT_TRUE(manager.SetEnabled("first", false));
	manager.Update(scene, 0.016f);
	EXPECT_EQ(log, (std::vector<std::string>{"second"}));

	ASSERT_TRUE(manager.SetEnabled("first", true));
	log.clear();
	manager.Update(scene, 0.016f);
	EXPECT_EQ(log, (std::vector<std::string>{"first", "second"}));
}

TEST(SystemManagerTest, SetEnabledReturnsFalseForUnknownName)
{
	SystemManager manager;
	EXPECT_FALSE(manager.SetEnabled("does-not-exist", false));
}

TEST(SystemManagerTest, DeltaTimeIsPropagatedToSystems)
{
	Scene					 scene(nullptr);
	SystemManager			 manager;
	std::vector<std::string> log;

	RecordingSystem& system = manager.AddSystem<RecordingSystem>(&log, "recorder");
	manager.Update(scene, 0.5f);

	EXPECT_FLOAT_EQ(system.m_lastDeltaTime, 0.5f);
}

TEST(SystemManagerTest, GetSystemReturnsRegisteredInstance)
{
	Scene					 scene(nullptr);
	SystemManager			 manager;
	std::vector<std::string> log;

	RecordingSystem& added = manager.AddSystem<RecordingSystem>(&log, "recorder");
	EXPECT_EQ(manager.GetSystem<RecordingSystem>(), &added);
	EXPECT_EQ(manager.GetSystemCount(), 1u);

	SystemManager emptyManager;
	EXPECT_EQ(emptyManager.GetSystem<RecordingSystem>(), nullptr);
}
