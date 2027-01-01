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

#include <Common/CommandLine.hpp>
#include <Common/Logger.hpp>
#include <Common/RenderSettings.hpp>
#include <Platform/LegacyInputManager.hpp>
#include <ResourceManager/ResourceManager.hpp>
#include <Scene/Scene.hpp>
#include <Scene/SceneObject.hpp>
#include <Scene/SceneObject_Components.hpp>

#include <Common/EKey.hpp>
#include <Common/EMouseButton.hpp>
#include <Core/EntryPoint.hpp>
#include <Math/Matrix4.hpp>
#include <Math/Vector2.hpp>
#include <Math/Vector3.hpp>
#include <Terrain/TerrainBuilder.hpp>

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <memory>

namespace BetterThanNothing
{
	void Runtime::OnEnable(Scene* scene)
	{
		// --- Camera setup: default values, overridable via command-line ---
		float cameraFov = 55.0f;
		float cameraNear = 0.1f;
		float cameraFar = 4000.0f;

		Vector3 cameraPosition(44.0f, 16.0f, 34.0f);
		float cameraYaw = 42.0f;
		float cameraPitch = -15.0f;

		float cameraAperture = 11.0f;
		float cameraShutter = 1.0f / 125.0f;
		float cameraIso = 100.0f;
		float cameraEvComp = 0.0f;

		if (m_cmdLine)
		{
			// --camera-fov
			if (const auto fov = m_cmdLine->GetFloat("camera-fov"))
			{
				if (*fov > 0.0f && *fov < 180.0f)
					cameraFov = *fov;
				else
					Logger::Log<WARNING>("Invalid --camera-fov value {} (expected in (0, 180)), using default {}", *fov, cameraFov);
			}

			// --camera-position x,y,z
			if (const auto posStr = m_cmdLine->GetString("camera-position"))
			{
				float x, y, z;
				if (CommandLine::ParseVec3(*posStr, x, y, z))
					cameraPosition = Vector3(x, y, z);
				else
					Logger::Log<WARNING>("Invalid --camera-position format: '{}' (expected x,y,z)", *posStr);
			}

			// --camera-rotation yaw,pitch
			if (const auto rotStr = m_cmdLine->GetString("camera-rotation"))
			{
				float yaw, pitch;
				if (CommandLine::ParseVec2(*rotStr, yaw, pitch))
				{
					cameraYaw = yaw;
					cameraPitch = pitch;
				}
				else
				{
					Logger::Log<WARNING>("Invalid --camera-rotation format: '{}' (expected yaw,pitch)", *rotStr);
				}
			}

			// --camera-aperture
			if (const auto aperture = m_cmdLine->GetFloat("camera-aperture"))
			{
				if (*aperture > 0.0f)
					cameraAperture = *aperture;
				else
					Logger::Log<WARNING>("Invalid --camera-aperture value {} (expected > 0), using default {}", *aperture, cameraAperture);
			}

			// --camera-shutter
			if (const auto shutter = m_cmdLine->GetFloat("camera-shutter"))
			{
				if (*shutter > 0.0f)
					cameraShutter = *shutter;
				else
					Logger::Log<WARNING>("Invalid --camera-shutter value {} (expected > 0), using default {}", *shutter, cameraShutter);
			}

			// --camera-iso
			if (const auto iso = m_cmdLine->GetFloat("camera-iso"))
			{
				if (*iso > 0.0f)
					cameraIso = *iso;
				else
					Logger::Log<WARNING>("Invalid --camera-iso value {} (expected > 0), using default {}", *iso, cameraIso);
			}

			// --camera-exposure (EV compensation, any finite value is valid)
			if (const auto ev = m_cmdLine->GetFloat("camera-exposure"))
				cameraEvComp = *ev;
		}

		// The camera is a regular scene entity: TransformComponent holds its
		// position/rotation, CameraComponent its lens/exposure state, and the
		// CameraControllerComponent makes the engine's CameraControllerSystem
		// drive it from the input manager every frame (fly-cam).
		SceneObject camera = scene->InitCamera(cameraFov, cameraNear, cameraFar);
		camera.GetComponent<CameraComponent>().SetPhysicalExposure(cameraAperture, cameraShutter, cameraIso, cameraEvComp);
		camera.GetTransform().SetPosition(cameraPosition);
		auto& controller = camera.AddComponent<CameraControllerComponent>();
		controller.SetYawPitch(camera.GetTransform(), cameraYaw, cameraPitch);

		DirectionalLightData directionalLight{};
		directionalLight.revDirection = Vector3(0.55f, -0.40f, 0.72f).Normalized();
		directionalLight.color = Vector3(1.0f, 0.95f, 0.86f);
		directionalLight.illuminanceLux = 115000.0f;

		scene->SetDirectionalLight(directionalLight);

		// Unified scene wind entity (issue #92) shared by grass, clouds, and water.
		auto windObj = scene->CreateObject("WindSystem");
		windObj.AddComponent<WindComponent>();

		LightData redLight{};
		redLight.color = Vector3(1.0f, 0.15f, 0.1f);
		redLight.position = Vector3(15.0f, 1.5f, 5.0f);
		redLight.luminousPowerLm = 150000.0f;
		redLight.radius = 25.0f;

		LightData greenLight{};
		greenLight.color = Vector3(0.15f, 1.0f, 0.2f);
		greenLight.position = Vector3(0.0f, 1.5f, -5.0f);
		greenLight.luminousPowerLm = 150000.0f;
		greenLight.radius = 25.0f;

		LightData blueLight{};
		blueLight.color = Vector3(0.15f, 0.3f, 1.0f);
		blueLight.position = Vector3(-10.0f, 1.5f, 5.0f);
		blueLight.luminousPowerLm = 150000.0f;
		blueLight.radius = 25.0f;

		scene->AddPointLight(redLight);
		scene->AddPointLight(greenLight);
		scene->AddPointLight(blueLight);

		// Kick off async CPU model parsing/optimization BEFORE building terrain &
		// water so model prep overlaps with terrain generation and GPU uploads.
		ResourceManager*	 rm = scene->GetResourceManager();
		AsyncModelPreloadPtr modelPreload;
		if (rm)
		{
			const ModelPreloadRequest startupModels[] = {
				{".assets/tree_elm/scene.gltf", true, 1.0f},
				{".assets/main_sponza/NewSponza_Main_glTF_003.gltf", true, 1.0f},
				{".assets/main_sponza/NewSponza_Curtains_glTF.gltf", true, 1.0f},
				{".assets/main_sponza/NewSponza_IvyGrowth_glTF.gltf", true, 1.0f},
				{".assets/robot/robot.obj", true, 1.0f},
				{".assets/survival_guitar_backpack/scene.gltf", true, 1.0f},
			};
			modelPreload = rm->StartPreloadModelsAsync(startupModels);
		}

		TerrainConfig	  terrainConfig = TerrainConfig::CreateSponzaLandscapeDefaults();
		TreeScatterConfig treeConfig{};
		if (m_randomContext.IsOverridden())
		{
			terrainConfig.seed = m_randomContext.DeriveDomainSeed(RandomDomain::ProceduralGeneration, 1u);
			treeConfig.seed = m_randomContext.DeriveDomainSeed(RandomDomain::ProceduralGeneration, 2u);
		}

		TerrainBuilder terrainBuilder(terrainConfig);
		terrainBuilder.BuildTerrainAndWater(scene);

		if (rm && modelPreload)
			rm->FinishPreloadModelsAsync(std::move(modelPreload));

		terrainBuilder.ScatterTrees(scene, treeConfig);

		scene->LoadModel(".assets/main_sponza/NewSponza_Main_glTF_003.gltf", true);
		scene->LoadModel(".assets/main_sponza/NewSponza_Curtains_glTF.gltf", true);
		scene->LoadModel(".assets/main_sponza/NewSponza_IvyGrowth_glTF.gltf", true);

		// The candle asset authors each flame at 1 candela (~12.6 lm), which is invisible at
		// this scene's daylight-calibrated exposure (EV100 ~13.9). Scale intensities at import
		// so the flames cast a subtle warm pool; the emissive material + bloom carry the glow.
		// Tune this factor to taste (1.0 = asset-authored values).
		// scene->LoadModel(".assets/pkg_d_10k_candles/NewSponza_4_Combined_glTF.gltf", true, 5000.0f);

		auto robot = scene->LoadModel(".assets/robot/robot.obj", true);
		robot.GetTransform().SetPosition(0.0f, 1.0f, 0.0f);
		robot.AddComponent<UpdateComponent>().onUpdate = [](SceneObject& obj, const float deltaTime) -> void {
			if (!obj.HasComponent<TransformComponent>())
				return;

			obj.GetTransform().Rotate(20.0f * deltaTime, Vector3::Up);
		};

		// Showcase for glTF occlusionTexture support (issue #29): this asset packs its AO map
		// in the R channel of the same PNG as metallicRoughness (ORM layout: R=AO, G=roughness,
		// B=metallic). Switch to the AmbientOcclusion debug view to see the texture AO combined
		// with the screen-space/RT AO (min of both) on the backpack straps and guitar body.
		// The asset is authored in centimeters (baked node scales): it is ~519 units tall at
		// scale 1 with its bottom at Y=-248.5, hence the tiny scale to make it ~2 m tall and
		// the Y offset so it rests on the ground next to the robot.
		auto guitarBackpack = scene->LoadModel(".assets/survival_guitar_backpack/scene.gltf", true);
		guitarBackpack.GetTransform().SetPosition(5.0f, 0.96f, 2.0f);
		guitarBackpack.GetTransform().SetScale(0.0039f);
		guitarBackpack.GetTransform().Rotate(30.0f, Vector3::Up);

		// --- Light stress test (benchmarking only) -------------------------------
		// Spawns N point lights in a dense grid inside the atrium (NO geometry), to
		// A/B the tiled path vs the light BVH path at high light counts without the
		// mesh cost polluting the measurement. Enable with:
		//   --stress-lights 5000
		// Optional: --stress-light-cd sets the per-light candela (default is
		// adaptive, ~30000/N clamped to [20, 3000], so the image stays readable).
		// The grid spans ~40x40 m at y=3 m, centered on the atrium, so most lights
		// stay inside the initial camera view. Clamped to the GPU buffer capacity.
		int stressCount = 0;
		float stressCandela = -1.0f; // negative = adaptive default

		if (m_cmdLine)
		{
			if (const auto count = m_cmdLine->GetInt("stress-lights"))
				stressCount = *count;
			if (const auto cd = m_cmdLine->GetFloat("stress-light-cd"))
				stressCandela = *cd;
		}

		if (stressCount > 0)
		{
			constexpr int kMaxStressLights = 16384; // GPU light buffer capacity
			const int     clamped = std::min(stressCount, kMaxStressLights);
			const int     side = static_cast<int>(std::ceil(std::sqrt(static_cast<double>(clamped))));
			const float   spacing = 40.0f / static_cast<float>(side);
			const float   candela = stressCandela >= 0.0f
				? stressCandela
				: std::clamp(30000.0f / static_cast<float>(clamped), 20.0f, 3000.0f);

			int spawned = 0;
			for (int iz = 0; iz < side && spawned < clamped; ++iz)
			{
				for (int ix = 0; ix < side && spawned < clamped; ++ix)
				{
					LightData light{};
					light.position = Vector3((ix - (side - 1) * 0.5f) * spacing, 3.0f, (iz - (side - 1) * 0.5f) * spacing);
					light.color = Vector3(1.0f, 0.62f, 0.32f);
					light.luminousPowerLm = candela * 12.566370614359172f; // candela -> lumens (x4PI)
					light.radius = 10.0f;
					scene->AddPointLight(light, "StressLight");
					++spawned;
				}
			}
			Logger::Log<WARNING>("Light stress test: spawned {} point lights (--stress-lights {}{})",
				spawned, stressCount, stressCount > kMaxStressLights ? " clamped to 16384" : "");
		}

		// Optional opt-in for automated captures; the normal user toggle is H.
		if (m_cmdLine && m_cmdLine->HasFlag("water-heightfield"))
			RenderSettings::Get().enableWaterHeightfieldPrototype = true;
	}

	void Runtime::OnUpdate(Scene* scene, const float deltaTime)
	{
		// Fly-cam input moved to the engine's CameraControllerSystem; this app
		// only keeps its water-heightfield debug tooling here.
		(void)scene;
		(void)deltaTime;

		auto& renderSettings = RenderSettings::Get();
		if (LegacyInputManager::WasKeyPressedThisFrame(EKey::H))
		{
			renderSettings.enableWaterHeightfieldPrototype = !renderSettings.enableWaterHeightfieldPrototype;
			Logger::Log<INFO>("Water heightfield prototype {}{}",
				renderSettings.enableWaterHeightfieldPrototype ? "enabled" : "disabled",
				renderSettings.enableWaterHeightfieldPrototype ? " (right mouse: impulse)" : "");
		}
		const bool rightMousePressedThisStep = LegacyInputManager::WasMouseButtonPressedThisFrame(EMouseButton::Right);
		renderSettings.waterHeightfieldRightMousePressed = renderSettings.waterHeightfieldRightMousePressed || rightMousePressedThisStep;
		renderSettings.waterHeightfieldRightMouseActive = LegacyInputManager::IsMouseButtonPressed(EMouseButton::Right);
		const Vector2 mousePosition = LegacyInputManager::GetMousePosition();
		renderSettings.waterHeightfieldMouseX = mousePosition.GetX();
		renderSettings.waterHeightfieldMouseY = mousePosition.GetY();
		if (rightMousePressedThisStep)
		{
			const Vector2 pressPosition = LegacyInputManager::GetMouseButtonPressPosition(EMouseButton::Right);
			renderSettings.waterHeightfieldRightMousePressX = pressPosition.GetX();
			renderSettings.waterHeightfieldRightMousePressY = pressPosition.GetY();
		}
	}

	void Runtime::OnDisable()
	{
		auto& renderSettings = RenderSettings::Get();
		renderSettings.enableWaterHeightfieldPrototype = false;
		renderSettings.waterHeightfieldRightMouseActive = false;
		renderSettings.waterHeightfieldRightMousePressed = false;
	}

	std::unique_ptr<IEngineApplication> CreateEngineApplication()
	{
		return std::make_unique<Runtime>();
	}
};
