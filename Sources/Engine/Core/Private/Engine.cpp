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

#include <Common/EKey.hpp>
#include <Common/CommandLine.hpp>
#include <Common/Logger.hpp>
#include <Common/Metrics.hpp>
#include <Common/RenderSettings.hpp>
#include <Core/Engine.hpp>

#include "Platform/Platform.hpp"

#include <Core/IEngineApplication.hpp>
#include <Core/System/CameraControllerSystem.hpp>
#include <Editor/Editor.hpp>
#include <Editor/LogPanel.hpp>
#include <Editor/PerfPanel.hpp>
#include <Editor/ScenePanel.hpp>
#include <Editor/SettingsPanel.hpp>
#include <Editor/ViewportPanel.hpp>
#include <Editor/WorldSettingsPanel.hpp>
#include <Platform/LegacyInputManager.hpp>
#include <Renderer/Renderer.hpp>
#include <RenderingDevice/RenderingDevice.hpp>
#include <ResourceManager/ResourceManager.hpp>
#include <Scene/Scene.hpp>
#include <Scene/SceneObject.hpp>
#include <Scene/SceneObject_Components.hpp>
#include <Scene/System/CameraSystem.hpp>
#include <Scene/System/SystemManager.hpp>
#include <Scene/System/TransformSystem.hpp>
#include <Scene/System/UpdateSystem.hpp>
#include <algorithm>
#include <chrono>
#include <format>
#include <thread>

namespace BetterThanNothing
{
	Engine::Engine(IEngineApplication* application, const CommandLine& cmdLine)
		: m_application(application)
		, m_cmdLine(cmdLine)
	{
		// --- Window settings from command line ---
		int32_t windowWidth = 1280;
		int32_t windowHeight = 720;
		bool windowFullscreen = false;

		if (const auto w = cmdLine.GetInt("width"))
		{
			if (*w > 0)
				windowWidth = *w;
			else
				Logger::Log<WARNING>("Invalid --width value {} (expected > 0), using default {}", *w, windowWidth);
		}
		if (const auto h = cmdLine.GetInt("height"))
		{
			if (*h > 0)
				windowHeight = *h;
			else
				Logger::Log<WARNING>("Invalid --height value {} (expected > 0), using default {}", *h, windowHeight);
		}
		if (cmdLine.HasFlag("fullscreen"))
			windowFullscreen = true;

		PlatformCreateInfo platformCreateInfo{
			.windowTitle = "Better Than Nothing",
			.windowWidth = windowWidth,
			.windowHeight = windowHeight,
			.windowFullscreen = windowFullscreen,
			.windowResizable = true,
		};
		m_platform = Platform::Create(platformCreateInfo);
		LegacyInputManager::Initialize();

		// --- Render settings from command line ---
		auto& settings = RenderSettings::Get();

		if (cmdLine.HasFlag("no-taa"))
			settings.enableTAA = false;
		if (cmdLine.HasFlag("no-rt-shadows"))
			settings.enableRTShadows = false;
		if (cmdLine.HasFlag("no-bloom"))
			settings.enableBloom = false;
		if (cmdLine.HasFlag("no-grass"))
			settings.enableProceduralGrass = false;
		if (cmdLine.HasFlag("no-clouds"))
			settings.enableClouds = false;
		if (cmdLine.HasFlag("no-water-reflection"))
			settings.enableWaterPlanarReflection = false;
		if (cmdLine.HasFlag("no-water-refraction"))
			settings.enableWaterRefractionTarget = false;
		if (cmdLine.HasFlag("no-sss"))
			settings.enableScreenSpaceShadows = false;
		if (cmdLine.HasFlag("no-light-tiling"))
			settings.enableLightTiling = false;

		// --- VSync ---
		// Triple buffering (mailbox) when enabled, immediate mode (tearing, minimal
		// latency) when disabled.
		EBufferingMode bufferingMode = EBufferingMode::Triple;
		if (const auto vsync = cmdLine.GetBool("vsync"))
			bufferingMode = *vsync ? EBufferingMode::Triple : EBufferingMode::Immediate;

		// --- Validation layers ---
		// Default: enabled in Debug builds, disabled in Release. Both can be
		// overridden explicitly from the command line.
#ifdef NDEBUG
		bool enableValidation = false;
#else
		bool enableValidation = true;
#endif
		if (cmdLine.HasFlag("validation"))
			enableValidation = true;
		if (cmdLine.HasFlag("no-validation"))
			enableValidation = false;

		m_renderingDevice = RenderingDevice::Create({m_platform.get(), bufferingMode, enableValidation});
		m_resourceManager = ResourceManager::Create(m_renderingDevice.get());

#ifndef NDEBUG
		m_editor = Editor::Create(m_platform.get(), m_renderingDevice.get());
		m_editor->AddPanel<ViewportPanel>(m_editor.get());
		m_editor->AddPanel<ScenePanel>();
		m_editor->AddPanel<SettingsPanel>();
		m_editor->AddPanel<WorldSettingsPanel>();
		m_editor->AddPanel<PerfPanel>();
		m_editor->AddPanel<LogPanel>();
#endif

		m_renderer = Renderer::Create(m_renderingDevice.get(), m_resourceManager.get(), m_editor.get());

		m_defaultScene = Scene::Create(m_resourceManager.get());

		// --- System layer: per-frame logic, run in registration order ---
		// Input/camera control first, then entity callbacks, then transform
		// propagation, then camera view state refresh (reads world matrices).
		m_systemManager = std::make_unique<SystemManager>();
		m_systemManager->AddSystem<CameraControllerSystem>();
		m_systemManager->AddSystem<UpdateSystem>();
		m_systemManager->AddSystem<TransformSystem>();
		m_systemManager->AddSystem<CameraSystem>();
	}

	Engine::~Engine()
	{
		if (m_renderingDevice)
			m_renderingDevice->WaitIdle();

		m_systemManager.reset();
		m_defaultScene.reset();
		m_renderer.reset();
		m_editor.reset();
		m_resourceManager.reset();
		m_renderingDevice.reset();
		m_platform.reset();
	}

	void Engine::Run() const
	{
		bool shouldClose = false;
		auto lastTime = std::chrono::steady_clock::now();

		// Give the application access to command-line arguments before OnEnable
		m_application->SetCommandLine(&m_cmdLine);

		m_application->OnEnable(m_defaultScene.get());
		TransformSystem::UpdateTransforms(m_defaultScene->GetRegistry());
		CameraSystem::UpdateCameras(m_defaultScene->GetRegistry());

		m_platform->ShowWindow();

		// --- Benchmark mode: render a fixed number of frames then exit ---
		int maxFrames = 0; // 0 = unlimited
		if (const auto framesOpt = m_cmdLine.GetInt("frames"))
		{
			if (*framesOpt > 0)
				maxFrames = *framesOpt;
			else
				Logger::Log<WARNING>("Invalid --frames value {} (expected > 0), ignoring", *framesOpt);
		}
		int frameCount = 0;

		while (m_platform->IsRunning() && !shouldClose)
		{
			Metrics::BeginRecording();

			const auto	currentTime = std::chrono::steady_clock::now();
			const float rawDeltaTime = std::chrono::duration<float>(currentTime - lastTime).count();
			lastTime = currentTime;

			const float deltaTime = std::clamp(rawDeltaTime, 0.0f, 0.1f);

			Metrics::SetFrameTime(rawDeltaTime * 1000.0f);
			Metrics::SetFps(rawDeltaTime > 0.0f ? (1.0f / rawDeltaTime) : 0.0f);

			m_platform->PollEvents();

			const auto [logicalWidth, logicalHeight] = m_platform->GetWindowLogicalSize();
			if (logicalWidth > 0 && logicalHeight > 0)
			{
				auto& settings = RenderSettings::Get();
				settings.windowLogicalWidth = static_cast<uint32_t>(logicalWidth);
				settings.windowLogicalHeight = static_cast<uint32_t>(logicalHeight);
			}

			if (LegacyInputManager::IsKeyPressed(EKey::Escape))
				shouldClose = true;

			m_application->OnUpdate(m_defaultScene.get(), deltaTime);
			m_systemManager->Update(*m_defaultScene, deltaTime);

			m_renderer->RenderFrame(m_defaultScene.get());

			LegacyInputManager::EndFrame();

			Metrics::EndRecording();

			// --- Benchmark frame counting ---
			if (maxFrames > 0 && ++frameCount >= maxFrames)
			{
				Logger::Log<INFO>("Rendered {} frames, exiting (--frames {})", frameCount, maxFrames);
				shouldClose = true;
			}

			const auto elapsed = std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now() - currentTime);
			const auto sleepDuration = RenderSettings::ComputeFrameSleepDuration(elapsed, RenderSettings::Get().targetFps);
			if (sleepDuration.count() > 0)
				std::this_thread::sleep_for(sleepDuration);
		}

		m_application->OnDisable();
	}

	int BootEngine(IEngineApplication* app, int argc, char** argv)
	{
		const CommandLine cmdLine(argc, argv);

		// Handle --help early and exit
		if (cmdLine.HasFlag("help"))
		{
			CommandLine::PrintHelp();
			return EXIT_SUCCESS;
		}

		const Engine engine(app, cmdLine);
		engine.Run();
		return EXIT_SUCCESS;
	}
};
