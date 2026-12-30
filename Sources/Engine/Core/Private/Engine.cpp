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

#include <Common/CommandLine.hpp>
#include <Common/EKey.hpp>
#include <Common/JobSystem.hpp>
#include <Common/Logger.hpp>
#include <Common/Metrics.hpp>
#include <Common/RenderSettings.hpp>
#include <Core/Engine.hpp>
#include <Core/FramePipeline.hpp>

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
#include <Renderer/RenderFrameSnapshot.hpp>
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
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <exception>
#include <format>
#include <mutex>
#include <thread>

namespace BetterThanNothing
{
	Engine::Engine(IEngineApplication* application, const CommandLine& cmdLine) : m_application(application), m_cmdLine(cmdLine)
	{
		// --- Window settings from command line ---
		int32_t windowWidth = 1280;
		int32_t windowHeight = 720;
		bool	windowFullscreen = false;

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

		m_jobSystem = std::make_unique<JobSystem>();
		m_renderingDevice = RenderingDevice::Create({m_platform.get(), bufferingMode, enableValidation});
		m_resourceManager = ResourceManager::Create(m_renderingDevice.get(), m_jobSystem.get());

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
		if (m_jobSystem)
			m_jobSystem->Shutdown();

		if (m_renderingDevice)
			m_renderingDevice->WaitIdle();

		m_systemManager.reset();
		m_defaultScene.reset();
		m_renderer.reset();
		m_editor.reset();
		m_resourceManager.reset();
		m_renderingDevice.reset();
		m_platform.reset();
		m_jobSystem.reset();
	}

	void Engine::Run() const
	{
		// Single-threaded startup on the main thread.
		m_application->SetCommandLine(&m_cmdLine);
		m_application->OnEnable(m_defaultScene.get());
		TransformSystem::UpdateTransforms(m_defaultScene->GetRegistry());
		CameraSystem::UpdateCameras(m_defaultScene->GetRegistry());

		m_platform->ShowWindow();

#ifndef NDEBUG
		if (m_editor)
		{
			m_editor->PublishSceneSnapshot(*m_defaultScene);
			m_editor->PublishSettingsSnapshot(RenderSettings::Get());
			m_editor->BuildUiFrame();
		}
#endif

		// --- Benchmark mode: render a fixed number of frames then exit ---
		int maxFrames = 0; // 0 = unlimited
		if (const auto framesOpt = m_cmdLine.GetInt("frames"))
		{
			if (*framesOpt > 0)
				maxFrames = *framesOpt;
			else
				Logger::Log<WARNING>("Invalid --frames value {} (expected > 0), ignoring", *framesOpt);
		}

		FramePipeline			framePipeline;
		std::atomic<bool>		stopRequested{false};
		std::mutex				mainMutex;
		std::condition_variable mainCv;
		bool					mainTickPending = false;
		std::mutex				exceptionMutex;
		std::exception_ptr		threadException = nullptr;

		auto requestStop = [&]() {
			stopRequested.store(true, std::memory_order_release);
			framePipeline.Stop();
			{
				std::lock_guard lock(mainMutex);
				mainTickPending = true;
			}
			mainCv.notify_all();
		};

		auto captureException = [&](std::exception_ptr e) {
			{
				std::lock_guard lock(exceptionMutex);
				if (!threadException)
					threadException = std::move(e);
			}
			requestStop();
		};

		// Dedicated audio thread (#24) will remain separate and real-time outside
		// both JobSystem and this gameplay/render pipeline.
		RenderFrameSnapshot renderSnapshot;
		std::jthread		renderThread([&](std::stop_token) {
			   try
			   {
				   auto lastRenderTime = std::chrono::steady_clock::now();
				   int	renderedFrames = 0;

				   while (!stopRequested.load(std::memory_order_acquire))
				   {
					   const auto frameStart = std::chrono::steady_clock::now();
					   if (!framePipeline.Acquire(renderSnapshot))
						   break;

					   const auto  now = std::chrono::steady_clock::now();
					   const float rawRenderDt = std::chrono::duration<float>(now - lastRenderTime).count();
					   lastRenderTime = now;

					   Metrics::BeginRecording();
					   Metrics::SetFrameTime(rawRenderDt * 1000.0f);
					   Metrics::SetFps(rawRenderDt > 0.0f ? (1.0f / rawRenderDt) : 0.0f);

					   const bool rendered = m_renderer->RenderFrame(renderSnapshot);

					   if (!rendered)
					   {
						   std::this_thread::sleep_for(std::chrono::milliseconds(5));
						   continue;
					   }

					   Metrics::EndRecording();

					   if (maxFrames > 0 && ++renderedFrames >= maxFrames)
					   {
						   Logger::Log<INFO>("Rendered {} frames, exiting (--frames {})", renderedFrames, maxFrames);
						   requestStop();
						   break;
					   }

					   const auto elapsed = std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now() - frameStart);
					   const auto sleepDuration = RenderSettings::ComputeFrameSleepDuration(elapsed, renderSnapshot.settings.targetFps);
					   if (sleepDuration.count() > 0)
						   std::this_thread::sleep_for(sleepDuration);
				   }
			   }
			   catch (...)
			   {
				   captureException(std::current_exception());
			   }
		});

		RenderFrameSnapshot		gameplaySnapshot;
		WeatherPresetController weatherController;
		RenderSettingsData		gameplaySettings = RenderSettings::Get();
		std::jthread			gameplayThread([&](std::stop_token) {
			   try
			   {
				   auto		lastTime = std::chrono::steady_clock::now();
				   uint64_t frameNumber = 0;
#ifndef NDEBUG
				   auto	  lastSceneSnapshotTime = lastTime;
				   size_t lastSceneEntityCount = m_defaultScene->GetRegistry().storage<entt::entity>().free_list();
#endif

				   while (!stopRequested.load(std::memory_order_acquire))
				   {
					   const auto  currentTime = std::chrono::steady_clock::now();
					   const float rawDeltaTime = std::chrono::duration<float>(currentTime - lastTime).count();
					   lastTime = currentTime;
					   const float deltaTime = std::clamp(rawDeltaTime, 0.0f, 0.1f);

					   const auto [logicalWidth, logicalHeight] = m_platform->GetWindowLogicalSize();
					   if (logicalWidth > 0 && logicalHeight > 0)
					   {
						   gameplaySettings.windowLogicalWidth = static_cast<uint32_t>(logicalWidth);
						   gameplaySettings.windowLogicalHeight = static_cast<uint32_t>(logicalHeight);
					   }

#ifndef NDEBUG
					   bool appliedSceneCommands = false;
					   if (m_editor)
					   {
						   m_editor->ConsumePendingSettingsChanges(gameplaySettings);
						   appliedSceneCommands = m_editor->ConsumeAndApplySceneCommands(*m_defaultScene);
						   gameplaySettings.editorViewportHovered = m_editor->IsViewportHovered();
						   gameplaySettings.editorViewportFocused = m_editor->IsViewportFocused();
						   gameplaySettings.editorViewportActive = m_editor->HasViewportTexture();
					   }
#endif

					   const InputSnapshot inputSnapshot = LegacyInputManager::CaptureAndResetFrame();
					   {
						   LegacyInputManager::ScopedThreadSnapshot bindInput(inputSnapshot);
						   RenderSettings::ScopedThreadSnapshot		bindSettings(gameplaySettings);

						   m_application->OnUpdate(m_defaultScene.get(), deltaTime);
						   m_systemManager->Update(*m_defaultScene, deltaTime);
						   weatherController.Apply(gameplaySettings, deltaTime);
					   }

#ifndef NDEBUG
					   if (m_editor)
					   {
						   const size_t entityCount = m_defaultScene->GetRegistry().storage<entt::entity>().free_list();
						   if (appliedSceneCommands || entityCount != lastSceneEntityCount || (currentTime - lastSceneSnapshotTime) >= std::chrono::milliseconds(50))
						   {
							   m_editor->PublishSceneSnapshot(*m_defaultScene);
							   lastSceneSnapshotTime = currentTime;
							   lastSceneEntityCount = entityCount;
						   }
						   m_editor->PublishSettingsSnapshot(gameplaySettings);
					   }
#endif

					   ExtractRenderFrameSnapshot(*m_defaultScene, gameplaySettings, deltaTime, frameNumber++, gameplaySnapshot);
					   if (!framePipeline.Publish(gameplaySnapshot))
						   break;

					   {
						   std::lock_guard lock(mainMutex);
						   mainTickPending = true;
					   }
					   mainCv.notify_one();
				   }
			   }
			   catch (...)
			   {
				   captureException(std::current_exception());
			   }
		});

		// Main thread: SDL event pumping, window ownership, and ImGui UI build (Debug).
		bool tickReceived = true;
		auto lastUiBuildTime = std::chrono::steady_clock::now();
		while (!stopRequested.load(std::memory_order_acquire))
		{
			const bool hadEvents = m_platform->PollEvents();

			if (!m_platform->IsRunning() || LegacyInputManager::IsKeyPressed(EKey::Escape))
			{
				requestStop();
				break;
			}

#ifndef NDEBUG
			if (m_editor)
			{
				const auto now = std::chrono::steady_clock::now();
				if (hadEvents || tickReceived || (now - lastUiBuildTime) >= std::chrono::milliseconds(16))
				{
					m_editor->BuildUiFrame();
					lastUiBuildTime = now;
				}
			}
#else
			(void)hadEvents;
			(void)tickReceived;
			(void)lastUiBuildTime;
#endif

			std::unique_lock lock(mainMutex);
			mainCv.wait_for(lock, std::chrono::milliseconds(4), [&]() {
				return mainTickPending || stopRequested.load(std::memory_order_acquire);
			});
			tickReceived = mainTickPending;
			mainTickPending = false;
		}

		requestStop();
		if (gameplayThread.joinable())
			gameplayThread.join();
		if (renderThread.joinable())
			renderThread.join();

		RenderSettings::Get() = gameplaySettings;

		m_application->OnDisable();

		if (threadException)
			std::rethrow_exception(threadException);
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
