/*
 *	Better than Nothing
 *	Copyright (C) 2026 kakesinfo
 *
 *	This program is free software: you can redistribute it and/or modify
 *	it under the terms of the GNU General Public License as published by
 * 	the Free Software Foundation, either version 3 of the License, or
 *	(at your option) any later version.
 *
 *	This program is distributed in the hope that it will be useful,
 *	but WITHOUT ANY WARRANTY; without even the implied warranty of
 *	MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 *	GNU General Public License for more details.
 *
 *	You should have received a copy of the GNU General Public License
 * 	along with this program.  If not, see <https://www.gnu.org/licenses/>.
 */

#include "Runtime.hpp"

#include <Common/Logger.hpp>
#include <Platform/LegacyInputManager.hpp>
#include <Scene/Camera.hpp>
#include <Scene/Scene.hpp>
#include <Scene/SceneObject.hpp>

#include <Common/EKey.hpp>
#include <Common/EMouseButton.hpp>
#include <Core/EntryPoint.hpp>
#include <Math/Matrix4.hpp>
#include <Math/Vector2.hpp>
#include <Math/Vector3.hpp>
#include <Terrain/TerrainSystem.hpp>

#include <memory>

namespace BetterThanNothing
{
	void Runtime::OnEnable(Scene* scene)
	{
		scene->InitCamera(55.0f, 0.1f, 1000.0f);
		scene->GetCamera()->SetPhysicalExposure(11.0f, 1.0f / 125.0f, 100.0f);
		scene->GetCamera()->SetPosition(Vector3(44.0f, 16.0f, 34.0f));
		scene->GetCamera()->Rotate(42.0f, -15.0f);

		DirectionalLightData directionalLight{};
		directionalLight.revDirection = Vector3(0.55f, -0.40f, 0.72f).Normalized();
		directionalLight.color = Vector3(1.0f, 0.95f, 0.86f);
		directionalLight.illuminanceLux = 115000.0f;

		scene->SetDirectionalLight(directionalLight);

		PointLightData redLight{};
		redLight.color = Vector3(1.0f, 0.15f, 0.1f);
		redLight.position = Vector3(15.0f, 1.5f, 5.0f);
		redLight.luminousPowerLm = 150000.0f;
		redLight.radius = 25.0f;

		PointLightData greenLight{};
		greenLight.color = Vector3(0.15f, 1.0f, 0.2f);
		greenLight.position = Vector3(0.0f, 1.5f, -5.0f);
		greenLight.luminousPowerLm = 150000.0f;
		greenLight.radius = 25.0f;

		PointLightData blueLight{};
		blueLight.color = Vector3(0.15f, 0.3f, 1.0f);
		blueLight.position = Vector3(-10.0f, 1.5f, 5.0f);
		blueLight.luminousPowerLm = 150000.0f;
		blueLight.radius = 25.0f;

		scene->AddPointLight(redLight);
		scene->AddPointLight(greenLight);
		scene->AddPointLight(blueLight);

		// TerrainSystem terrainSystem;
		// terrainSystem.BuildTerrainAndWater(scene);
		// terrainSystem.ScatterTrees(scene);

		scene->LoadModel(".assets/main_sponza/NewSponza_Main_glTF_003.gltf", true);
		scene->LoadModel(".assets/main_sponza/NewSponza_Curtains_glTF.gltf", true);
		scene->LoadModel(".assets/main_sponza/NewSponza_IvyGrowth_glTF.gltf", true);
		// The candle asset authors each flame at 1 candela (~12.6 lm), which is invisible at
		// this scene's daylight-calibrated exposure (EV100 ~13.9). Scale intensities at import
		// so the flames cast a subtle warm pool; the emissive material + bloom carry the glow.
		// Tune this factor to taste (1.0 = asset-authored values).
		scene->LoadModel(".assets/pkg_d_10k_candles/NewSponza_4_Combined_glTF.gltf", true, 5000.0f);

		auto robot = scene->LoadModel(".assets/robot/robot.obj", true);
		robot.GetTransform().SetPosition(0.0f, 1.0f, 0.0f);
		robot.AddComponent<UpdateComponent>().onUpdate = [](SceneObject& obj, const float deltaTime) -> void {
			if (!obj.HasComponent<TransformComponent>())
				return;

			obj.GetTransform().Rotate(20.0f * deltaTime, Vector3::Up);
		};
	}

	void Runtime::OnUpdate(Scene* scene, const float deltaTime)
	{
		if (LegacyInputManager::IsMouseButtonPressed(EMouseButton::Left))
		{
			constexpr float rotateSpeed = 0.1f;
			const Vector2	delta = LegacyInputManager::GetMouseDelta();
			scene->GetCamera()->Rotate(-delta.GetX() * rotateSpeed, -delta.GetY() * rotateSpeed);
		}

		const float moveSpeed = 12.0f * deltaTime;

		auto deltaPos = Vector3::Zero;

		if (LegacyInputManager::IsKeyPressed(EKey::W))
			deltaPos += scene->GetCamera()->GetForward() * moveSpeed;
		if (LegacyInputManager::IsKeyPressed(EKey::S))
			deltaPos -= scene->GetCamera()->GetForward() * moveSpeed;
		if (LegacyInputManager::IsKeyPressed(EKey::D))
			deltaPos += scene->GetCamera()->GetRight() * moveSpeed;
		if (LegacyInputManager::IsKeyPressed(EKey::A))
			deltaPos -= scene->GetCamera()->GetRight() * moveSpeed;
		if (LegacyInputManager::IsKeyPressed(EKey::Space))
			deltaPos += Vector3::Up * moveSpeed;
		if (LegacyInputManager::IsKeyPressed(EKey::LeftShift))
			deltaPos -= Vector3::Up * moveSpeed;

		scene->GetCamera()->Move(deltaPos);
	}

	void Runtime::OnDisable() {}

	std::unique_ptr<IEngineApplication> CreateEngineApplication()
	{
		return std::make_unique<Runtime>();
	}
};
