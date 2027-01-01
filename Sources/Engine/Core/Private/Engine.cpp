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
#include <Common/StartupProgress.hpp>
#include <Core/Engine.hpp>
#include <Core/FixedTimestepClock.hpp>
#include <Core/FramePipeline.hpp>

#include "Platform/Platform.hpp"

#include <Core/IEngineApplication.hpp>
#include <Core/System/CameraControllerSystem.hpp>
#include <Editor/Editor.hpp>
#include <Editor/EditorLoadingSnapshot.hpp>
#include <Editor/InspectorPanel.hpp>
#include <Editor/LogPanel.hpp>
#include <Editor/PerfPanel.hpp>
#include <Editor/ScenePanel.hpp>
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
#include <Scene/SceneStateBackup.hpp>
#include <Scene/System/CameraSystem.hpp>
#include <Scene/System/SystemManager.hpp>
#include <Scene/System/TransformSystem.hpp>
#include <Scene/System/UpdateSystem.hpp>
#include <Scene/System/WindSystem.hpp>
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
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
		bool	explicitWindowSize = false;

		if (const auto w = cmdLine.GetInt("width"))
		{
			if (*w > 0)
			{
				windowWidth = *w;
				explicitWindowSize = true;
			}
			else
				Logger::Log<WARNING>("Invalid --width value {} (expected > 0), using default {}", *w, windowWidth);
		}
		if (const auto h = cmdLine.GetInt("height"))
		{
			if (*h > 0)
			{
				windowHeight = *h;
				explicitWindowSize = true;
			}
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
			.windowMaximized = !windowFullscreen && !explicitWindowSize,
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
		if (cmdLine.HasFlag("no-uber-buffers"))
			settings.enableUberGeometryBuffers = false;
		if (cmdLine.HasFlag("no-mdi"))
			settings.enableMultiDrawIndirect = false;
		if (cmdLine.HasFlag("no-instancing"))
			settings.enableInstancedRendering = false;
		if (cmdLine.HasFlag("no-gpu-culling"))
			settings.enableGPUCulling = false;
		if (cmdLine.HasFlag("validate-gpu-culling"))
			settings.validateGPUCulling = true;

		if (const auto targetFps = cmdLine.GetInt("target-fps"))
		{
			if (*targetFps >= 0)
				settings.targetFps = *targetFps;
			else
				Logger::Log<WARNING>("Invalid --target-fps value {} (expected >= 0), using default {}", *targetFps, settings.targetFps);
		}
		if (const auto fixedDt = cmdLine.GetFloat("fixed-dt"))
		{
			if (*fixedDt >= FixedTimestepClock::kMinFixedDeltaTime && *fixedDt <= FixedTimestepClock::kMaxFixedDeltaTime)
				settings.fixedDeltaTime = *fixedDt;
			else
				Logger::Log<WARNING>("Invalid --fixed-dt value {} (expected in [{}, {}]), using default {}",
					*fixedDt, FixedTimestepClock::kMinFixedDeltaTime, FixedTimestepClock::kMaxFixedDeltaTime, settings.fixedDeltaTime);
		}
		if (const auto maxFrameTime = cmdLine.GetFloat("max-frame-time"))
		{
			if (*maxFrameTime > 0.0f)
				settings.maxFrameTime = *maxFrameTime;
			else
				Logger::Log<WARNING>("Invalid --max-frame-time value {} (expected > 0), using default {}", *maxFrameTime, settings.maxFrameTime);
		}
		if (const auto maxSubsteps = cmdLine.GetInt("max-substeps"))
		{
			if (*maxSubsteps >= static_cast<int>(FixedTimestepClock::kMinSubsteps) && *maxSubsteps <= static_cast<int>(FixedTimestepClock::kMaxSubsteps))
				settings.maxSimulationSubsteps = *maxSubsteps;
			else
				Logger::Log<WARNING>("Invalid --max-substeps value {} (expected in [{}, {}]), using default {}",
					*maxSubsteps, FixedTimestepClock::kMinSubsteps, FixedTimestepClock::kMaxSubsteps, settings.maxSimulationSubsteps);
		}
		if (cmdLine.HasFlag("no-interpolation"))
			settings.enableRenderInterpolation = false;

		// --- Deterministic RNG master seed (issue #31) ---
		uint64_t	masterSeed = application ? application->GetDefaultMasterSeed() : kDefaultMasterSeed;
		bool		seedOverridden = false;
		const char* seedSource = (application && masterSeed != kDefaultMasterSeed) ? "application default" : "engine default";
		if (const auto cliSeed = cmdLine.GetUInt64("seed"))
		{
			masterSeed = *cliSeed;
			seedOverridden = true;
			seedSource = "CLI --seed";
		}
		m_randomContext = RandomContext(masterSeed, seedOverridden);
		settings.masterSeed = masterSeed;
		settings.masterSeedOverridden = seedOverridden;
		Logger::Log<INFO>("Active master seed: {} (source: {})", masterSeed, seedSource);

		settings.deterministicMode = cmdLine.HasFlag("deterministic");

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

		if (settings.deterministicMode)
		{
			m_jobSystem = std::make_unique<JobSystem>(1u);
			Logger::Log<INFO>("Deterministic mode enabled (--deterministic): job system forced to 1 worker");
		}
		else
		{
			m_jobSystem = std::make_unique<JobSystem>();
		}
		m_renderingDevice = RenderingDevice::Create({m_platform.get(), bufferingMode, enableValidation});
		m_resourceManager = ResourceManager::Create(m_renderingDevice.get(), m_jobSystem.get());

#ifndef NDEBUG
		m_editor = Editor::Create(m_platform.get(), m_renderingDevice.get());
		m_editor->AddPanel<ViewportPanel>(m_editor.get());
		m_editor->AddPanel<ScenePanel>();
		m_editor->AddPanel<InspectorPanel>();
		m_editor->AddPanel<WorldSettingsPanel>();
		m_editor->AddPanel<PerfPanel>();
		m_editor->AddPanel<LogPanel>();

		// Fast time-to-window (issue #66): show the editor UI immediately while
		// shaders, pipelines, and scene assets initialize asynchronously.
		m_renderer = Renderer::Create(m_renderingDevice.get(), m_resourceManager.get(), m_editor.get(), /*deferInit=*/true);
		m_platform->ShowWindow();
#else
		m_renderer = Renderer::Create(m_renderingDevice.get(), m_resourceManager.get(), m_editor.get(), /*deferInit=*/false);
#endif

		m_defaultScene = Scene::Create(m_resourceManager.get());

		// --- System layer: per-frame logic, run in registration order ---
		// Input/camera control first, then entity callbacks, then transform
		// propagation, then camera view state refresh (reads world matrices).
		m_systemManager = std::make_unique<SystemManager>();
		m_systemManager->AddSystem<CameraControllerSystem>();
		m_systemManager->AddSystem<UpdateSystem>();
		m_systemManager->AddSystem<WindSystem>();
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
		StartupProgressTracker startupProgress;
		std::atomic<bool>	   startupComplete{false};
		std::atomic<bool>	   onEnableCalled{false};

#ifndef NDEBUG
		if (m_editor)
		{
			m_editor->PublishSettingsSnapshot(RenderSettings::Get());
			m_editor->PublishLoadingSnapshot(EditorLoadingSnapshot{
				.active = true,
				.progress = 0.0f,
				.stepLabel = "Starting initialization...",
			});
			m_editor->BuildUiFrame();
		}
#else
		// Release builds keep synchronous startup before showing the window.
		m_application->SetCommandLine(&m_cmdLine);
		m_application->SetRandomContext(m_randomContext);
		onEnableCalled.store(true, std::memory_order_release);
		m_application->OnEnable(m_defaultScene.get());
		WindSystem::UpdateWind(m_defaultScene->GetRegistry(), 0.0f);
		TransformSystem::UpdateTransforms(m_defaultScene->GetRegistry());
		CameraSystem::UpdateCameras(m_defaultScene->GetRegistry());
		m_platform->ShowWindow();
		startupProgress.MarkFinished();
		startupComplete.store(true, std::memory_order_release);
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
#ifndef NDEBUG
				   // Phase 1 loading loop (issue #66): present cheap ImGui-only frames
				   // while shaders, pipelines, and scene assets initialize asynchronously.
				   while (!startupComplete.load(std::memory_order_acquire) && !stopRequested.load(std::memory_order_acquire))
				   {
					   const auto loadFrameStart = std::chrono::steady_clock::now();
					   const bool rendered = m_renderer->RenderLoadingFrame();
					   const auto elapsed = std::chrono::steady_clock::now() - loadFrameStart;
					   const auto targetPeriod = rendered ? std::chrono::milliseconds(16) : std::chrono::milliseconds(5);
					   if (elapsed < targetPeriod)
						   std::this_thread::sleep_for(targetPeriod - elapsed);
				   }
#endif

				   int	renderedFrames = 0;

				   // FPS and frame time measured over a rolling time window for
				   // stable display. Instantaneous 1/dt is too noisy (includes
				   // Acquire wait, vsync pacing, sleep). Counting frames over
				   // 500ms gives stable values. Frame time is derived as the
				   // average ms per frame over the same window.
				   auto			  fpsWindowStart = std::chrono::steady_clock::now();
				   int			  fpsFrameCount = 0;
				   constexpr auto kFpsWindow = std::chrono::milliseconds(500);

				   while (!stopRequested.load(std::memory_order_acquire))
				   {
					   const auto frameStart = std::chrono::steady_clock::now();
					   if (!framePipeline.Acquire(renderSnapshot))
						   break;

					   Metrics::BeginRecording();

					   const bool rendered = m_renderer->RenderFrame(renderSnapshot);

					   if (!rendered)
					   {
						   // Window minimized or frame skipped — reset the FPS window
						   // so the first frame after restore doesn't produce a spike.
						   fpsFrameCount = 0;
						   fpsWindowStart = std::chrono::steady_clock::now();
						   std::this_thread::sleep_for(std::chrono::milliseconds(5));
						   continue;
					   }

					   // Update FPS and frame time once per window elapsed.
					   // Must be BEFORE EndRecording() so the values are copied
					   // into s_lastFrameMetrics.
					   ++fpsFrameCount;
					   const auto now = std::chrono::steady_clock::now();
					   const auto windowElapsed = now - fpsWindowStart;
					   if (windowElapsed >= kFpsWindow)
					   {
						   const float windowSeconds = std::chrono::duration<float>(windowElapsed).count();
						   if (windowSeconds > 0.0f && fpsFrameCount > 0)
						   {
							   const float fps = static_cast<float>(fpsFrameCount) / windowSeconds;
							   Metrics::SetFps(fps);
							   // Average ms per frame over the window — consistent
							   // with the FPS value (frameTime = 1000 / fps).
							   Metrics::SetFrameTime((windowSeconds * 1000.0f) / static_cast<float>(fpsFrameCount));
						   }
						   fpsFrameCount = 0;
						   fpsWindowStart = now;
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
		FixedTimestepClock		simClock;
		float					lastFixedDeltaTime = gameplaySettings.fixedDeltaTime;
#ifndef NDEBUG
		EEditorMode		   lastEditorMode = EEditorMode::Edit;
		SceneStateBackup   prePlaySceneBackup;
		RenderSettingsData prePlaySettingsBackup{};
#endif
		std::jthread			gameplayThread([&](std::stop_token) {
			   try
			   {
#ifndef NDEBUG
				   // Phase 1 async initialization (issue #66): run deferred renderer init
				   // (shaders, pipelines, LUTs, render targets) and scene asset loading
				   // off the main thread while the editor UI remains responsive.
				   if (!startupComplete.load(std::memory_order_acquire))
				   {
					   struct ScopedProgressBinding
					   {
						   ResourceManager* rm = nullptr;
						   explicit ScopedProgressBinding(ResourceManager* r, StartupProgressTracker* p) : rm(r)
						   {
							   if (rm)
								   rm->SetStartupProgress(p);
						   }
						   ~ScopedProgressBinding()
						   {
							   if (rm)
								   rm->SetStartupProgress(nullptr);
						   }
					   };

					   RenderSettings::ScopedThreadSnapshot bindInitSettings(gameplaySettings);
					   ScopedProgressBinding				bindProgress(m_resourceManager.get(), &startupProgress);

					   m_renderer->InitializeDeferred(&startupProgress, &stopRequested);

					   if (!stopRequested.load(std::memory_order_acquire))
					   {
						   {
							   StartupProgressTracker::StageScope sceneStage(&startupProgress, "Loading scene assets...", 0.70f, 0.30f);
							   m_application->SetCommandLine(&m_cmdLine);
							   m_application->SetRandomContext(m_randomContext);
							   onEnableCalled.store(true, std::memory_order_release);
							   m_application->OnEnable(m_defaultScene.get());

							   startupProgress.SetStepLabel("Finalizing scene...");
							   startupProgress.AdvanceProgress(0.95f);
							   WindSystem::UpdateWind(m_defaultScene->GetRegistry(), 0.0f);
							   TransformSystem::UpdateTransforms(m_defaultScene->GetRegistry());
							   CameraSystem::UpdateCameras(m_defaultScene->GetRegistry());
						   }
						   m_renderingDevice->FlushPendingUploads();
						   startupProgress.MarkFinished();

						   // Phase 2 handoff: publish initial snapshots and clear loading overlay.
						   if (m_editor)
						   {
							   m_editor->ConsumePendingSettingsChanges(gameplaySettings);
							   m_editor->PublishSceneSnapshot(*m_defaultScene);
							   m_editor->PublishSettingsSnapshot(gameplaySettings);
							   m_editor->PublishLoadingSnapshot(EditorLoadingSnapshot{
								   .active = false,
								   .progress = 1.0f,
							   });
						   }

						   startupComplete.store(true, std::memory_order_release);
						   {
							   std::lock_guard lock(mainMutex);
							   mainTickPending = true;
						   }
						   mainCv.notify_one();
					   }
				   }
#endif

				   auto		lastTime = std::chrono::steady_clock::now();
				   uint64_t frameNumber = 0;
#ifndef NDEBUG
				   auto			lastSceneSnapshotTime = lastTime;
				   size_t		lastSceneEntityCount = m_defaultScene->GetRegistry().storage<entt::entity>().free_list();
				   entt::entity lastSelectedEntity = entt::null;
#endif

				   while (!stopRequested.load(std::memory_order_acquire))
				   {
					   const auto  currentTime = std::chrono::steady_clock::now();
					   const float rawDeltaTime = std::chrono::duration<float>(currentTime - lastTime).count();
					   lastTime = currentTime;

					   const auto [logicalWidth, logicalHeight] = m_platform->GetWindowLogicalSize();
					   if (logicalWidth > 0 && logicalHeight > 0)
					   {
						   gameplaySettings.windowLogicalWidth = static_cast<uint32_t>(logicalWidth);
						   gameplaySettings.windowLogicalHeight = static_cast<uint32_t>(logicalHeight);
					   }

#ifndef NDEBUG
					   bool appliedSceneCommands = false;
					   EEditorMode currentEditorMode = EEditorMode::Play;
					   if (m_editor)
					   {
						   m_editor->ConsumePendingSettingsChanges(gameplaySettings);
						   appliedSceneCommands = m_editor->ConsumeAndApplySceneCommands(*m_defaultScene);
						   currentEditorMode = m_editor->GetEditorMode();

						   if (currentEditorMode != lastEditorMode)
						   {
							   if (currentEditorMode == EEditorMode::Play)
							   {
								   prePlaySceneBackup.Capture(*m_defaultScene);
								   prePlaySettingsBackup = gameplaySettings;
								   simClock.Reset();
							   }
							   else
							   {
								   prePlaySceneBackup.Restore(*m_defaultScene);
								   // Restore weather / heightfield runtime fields modified during Play.
								   gameplaySettings.weatherPreset = prePlaySettingsBackup.weatherPreset;
								   gameplaySettings.atmosphereMieAnisotropy = prePlaySettingsBackup.atmosphereMieAnisotropy;
								   gameplaySettings.atmosphereDensityScale = prePlaySettingsBackup.atmosphereDensityScale;
								   gameplaySettings.atmosphereMultiScatteringFactor = prePlaySettingsBackup.atmosphereMultiScatteringFactor;
								   gameplaySettings.cloudCoverage = prePlaySettingsBackup.cloudCoverage;
								   gameplaySettings.cloudDensity = prePlaySettingsBackup.cloudDensity;
								   gameplaySettings.cloudLayerBottomM = prePlaySettingsBackup.cloudLayerBottomM;
								   gameplaySettings.cloudLayerTopM = prePlaySettingsBackup.cloudLayerTopM;
								   gameplaySettings.cloudAmbientIntensity = prePlaySettingsBackup.cloudAmbientIntensity;
								   gameplaySettings.cloudAmbientOcclusion = prePlaySettingsBackup.cloudAmbientOcclusion;
								   gameplaySettings.cloudCoverageContrast = prePlaySettingsBackup.cloudCoverageContrast;
								   gameplaySettings.cloudDetailStrength = prePlaySettingsBackup.cloudDetailStrength;
								   gameplaySettings.cloudShadowStrength = prePlaySettingsBackup.cloudShadowStrength;
								   gameplaySettings.skyLuminanceNits = prePlaySettingsBackup.skyLuminanceNits;
								   gameplaySettings.irradianceIntensity = prePlaySettingsBackup.irradianceIntensity;
								   gameplaySettings.enableWaterHeightfieldPrototype = prePlaySettingsBackup.enableWaterHeightfieldPrototype;
								   gameplaySettings.waterHeightfieldRightMouseActive = false;
								   gameplaySettings.waterHeightfieldRightMousePressed = false;
								   simClock.Reset();
								   m_editor->PublishSceneSnapshot(*m_defaultScene);
								   appliedSceneCommands = true;
							   }
							   lastEditorMode = currentEditorMode;
						   }

						   gameplaySettings.editorViewportHovered = m_editor->IsViewportHovered();
						   gameplaySettings.editorViewportFocused = m_editor->IsViewportFocused();
						   gameplaySettings.editorViewportActive = m_editor->HasViewportTexture();
						   gameplaySettings.editorViewportGizmoActive = m_editor->IsViewportOverlayConsumingMouse();
						   gameplaySettings.editorSimulationPaused = (currentEditorMode == EEditorMode::Edit);
					   }
					   const bool isEditMode = (currentEditorMode == EEditorMode::Edit);
#else
					   const bool isEditMode = false;
#endif

					   // Clear per-frame latched press edge once per iteration; Runtime::OnUpdate
					   // OR-latches new presses across any substeps run this iteration.
					   gameplaySettings.waterHeightfieldRightMousePressed = false;

					   if (std::abs(gameplaySettings.fixedDeltaTime - lastFixedDeltaTime) > 1e-7f)
					   {
						   simClock.Reset();
						   lastFixedDeltaTime = gameplaySettings.fixedDeltaTime;
					   }

					   const FixedTimestepConfig simConfig{
						   .fixedDeltaTime = gameplaySettings.fixedDeltaTime,
						   .maxFrameTime = gameplaySettings.maxFrameTime,
						   .maxSubsteps = static_cast<uint32_t>(std::max(gameplaySettings.maxSimulationSubsteps, 1)),
						   .enableInterpolation = gameplaySettings.enableRenderInterpolation,
					   };
					   const FixedTimestepStepResult step = simClock.Advance(rawDeltaTime, simConfig);

					   // Only capture/consume input when at least one simulation step executes,
					   // so edge triggers and mouse deltas are never dropped on 0-step frames.
					   // Clear edges/deltas after substep 0 so they are applied exactly once
					   // while held keys remain active across all catch-up substeps.
					   if (step.steps > 0u)
					   {
						   InputSnapshot stepInput = LegacyInputManager::CaptureAndResetFrame();
						   for (uint32_t substep = 0u; substep < step.steps; ++substep)
						   {
							   {
								   LegacyInputManager::ScopedThreadSnapshot bindInput(stepInput);
								   RenderSettings::ScopedThreadSnapshot		bindSettings(gameplaySettings);

								   if (isEditMode)
								   {
									   // Edit mode: no physics, gameplay, or animation updates — only free viewport camera navigation.
									   if (auto* camCtrl = m_systemManager->GetSystem<CameraControllerSystem>())
										   camCtrl->Update(*m_defaultScene, step.fixedDeltaTime);
									   TransformSystem::UpdateTransforms(m_defaultScene->GetRegistry());
									   CameraSystem::UpdateCameras(m_defaultScene->GetRegistry());
								   }
								   else
								   {
									   DirectionalLightComponent::BeginSimulationStep(m_defaultScene->GetRegistry());
									   m_application->OnUpdate(m_defaultScene.get(), step.fixedDeltaTime);
									   m_systemManager->Update(*m_defaultScene, step.fixedDeltaTime);
									   weatherController.Apply(gameplaySettings, step.fixedDeltaTime);
								   }
							   }
							   if (substep == 0u)
								   stepInput.ClearEdgesAndDeltas();
						   }
					   }
#ifndef NDEBUG
					   else if (appliedSceneCommands)
					   {
						   TransformSystem::UpdateTransforms(m_defaultScene->GetRegistry());
						   CameraSystem::UpdateCameras(m_defaultScene->GetRegistry());
					   }
#endif

#ifndef NDEBUG
					   if (m_editor)
					   {
						   const size_t		  entityCount = m_defaultScene->GetRegistry().storage<entt::entity>().free_list();
						   const entt::entity currentSelectedEntity = m_editor->GetSelectedEntity();
						   if (appliedSceneCommands || entityCount != lastSceneEntityCount ||
							   currentSelectedEntity != lastSelectedEntity ||
							   (currentTime - lastSceneSnapshotTime) >= std::chrono::milliseconds(50))
						   {
							   m_editor->PublishSceneSnapshot(*m_defaultScene);
							   lastSceneSnapshotTime = std::chrono::steady_clock::now();
							   lastSceneEntityCount = entityCount;
							   lastSelectedEntity = currentSelectedEntity;
						   }
						   m_editor->PublishSettingsSnapshot(gameplaySettings);
					   }
#endif

					   ExtractRenderFrameSnapshot(
						   *m_defaultScene,
						   gameplaySettings,
						   step.clampedFrameTime,
						   frameNumber++,
						   gameplaySnapshot,
						   step.alpha,
						   step.fixedDeltaTime,
						   step.steps,
						   simClock.GetTotalSteps());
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
		bool publishedLoadingComplete = false;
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
					if (!publishedLoadingComplete)
					{
						if (startupComplete.load(std::memory_order_acquire))
						{
							m_editor->PublishLoadingSnapshot(EditorLoadingSnapshot{
								.active = false,
								.progress = 1.0f,
							});
							publishedLoadingComplete = true;
						}
						else
						{
							const StartupProgressSample sample = startupProgress.Sample();
							m_editor->PublishLoadingSnapshot(EditorLoadingSnapshot{
								.active = sample.active,
								.progress = sample.progress,
								.completedUnits = sample.completedUnits,
								.totalUnits = sample.totalUnits,
								.stepLabel = sample.stepLabel,
								.detailLabel = sample.detailLabel,
							});
						}
					}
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

		if (onEnableCalled.load(std::memory_order_acquire))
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
