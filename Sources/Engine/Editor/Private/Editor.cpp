/*
 *	Better than Nothing
 *	Copyright (C) 2026 kakesinfo
 *
 *	This program is free software: you can redistribute it and/or modify
 *	it under the terms of the GNU General Public License as published by
 *	the Free Software Foundation, either version 3 of the License, or
 *	(at your option) any later version.
 *
 *	This program is distributed in the hope that it will be useful,
 *	but WITHOUT ANY WARRANTY; without even the implied warranty of
 *	MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 *	GNU General Public License for more details.
 *
 *	You should have received a copy of the GNU General Public License
 *	along with this program.  If not, see <https://www.gnu.org/licenses/>.
 */

#define IMGUI_IMPL_VULKAN_HAS_DYNAMIC_RENDERING

#include <Editor/Editor.hpp>

#include "Editor/Panel.hpp"
#include "Editor/UiTheme.hpp"
#include "Platform/Platform.hpp"
#include "RenderingApi/Core/CommandBuffer.hpp"
#include <Common/Metrics.hpp>
#include <Common/RenderSettings.hpp>
#include <RenderingApi/Core/Device.hpp>
#include <RenderingApi/Core/Instance.hpp>
#include <RenderingApi/Core/Queue.hpp>
#include <RenderingApi/Core/SwapChain.hpp>
#include <RenderingApi/Resources/Sampler.hpp>
#include <RenderingApi/Resources/Texture.hpp>
#include <RenderingDevice/RenderingDevice.hpp>

#include <SDL3/SDL.h>
#include <cstdio>
#include <cstring>
#include <deque>
#include <imgui.h>
#include <imgui_impl_sdl3.h>
#include <imgui_impl_vulkan.h>
#include <imgui_internal.h>
#include <vulkan/vulkan.h>

namespace BetterThanNothing
{
	struct EditorInternals
	{
		VkDescriptorPool				 imguiPool = VK_NULL_HANDLE;
		VkPipelineRenderingCreateInfoKHR pipelineInfo = {};
		std::vector<VkFormat>			 formats;

		Handle			cachedViewportTarget{};
		Handle			cachedSamplerHandle{};
		VkDescriptorSet cachedDescriptorSet = VK_NULL_HANDLE;
	};

	Editor::Editor(Platform* platform, RenderingDevice* renderingDevice) : m_platform(platform), m_renderingDevice(renderingDevice)
	{
		m_internals = std::make_unique<EditorInternals>();
		m_settingsPanel = std::make_unique<SettingsPanel>();

		const VkDescriptorPoolSize pool_sizes[] = {{VK_DESCRIPTOR_TYPE_SAMPLER, 1000}, {VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1000}, {VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, 1000}, {VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 1000}, {VK_DESCRIPTOR_TYPE_UNIFORM_TEXEL_BUFFER, 1000}, {VK_DESCRIPTOR_TYPE_STORAGE_TEXEL_BUFFER, 1000}, {VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 1000}, {VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1000}, {VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC, 1000}, {VK_DESCRIPTOR_TYPE_STORAGE_BUFFER_DYNAMIC, 1000}, {VK_DESCRIPTOR_TYPE_INPUT_ATTACHMENT, 1000}};

		VkDescriptorPoolCreateInfo pool_info = {};
		pool_info.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
		pool_info.flags = VK_DESCRIPTOR_POOL_CREATE_FREE_DESCRIPTOR_SET_BIT;
		pool_info.maxSets = 1000;
		pool_info.poolSizeCount = static_cast<uint32_t>(std::size(pool_sizes));
		pool_info.pPoolSizes = pool_sizes;

		if (vkCreateDescriptorPool(renderingDevice->GetDevice()->Handle(), &pool_info, nullptr, &m_internals->imguiPool) != VK_SUCCESS)
			throw std::runtime_error("failed to create ImGui descriptor pool!");

		IMGUI_CHECKVERSION();
		ImGui::CreateContext();

		UiTheme::ApplyTheme(1.0f);
		UiTheme::LoadFonts(1.0f);

		ImGuiIO& io = ImGui::GetIO();
		io.ConfigFlags |= ImGuiConfigFlags_DockingEnable;

		ImGui_ImplSDL3_InitForVulkan(static_cast<SDL_Window*>(m_platform->GetWindow()));

		m_internals->formats = {renderingDevice->GetSwapChain()->GetImageFormat()};

		m_internals->pipelineInfo.sType = VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO;
		m_internals->pipelineInfo.colorAttachmentCount = static_cast<uint32_t>(m_internals->formats.size());
		m_internals->pipelineInfo.pColorAttachmentFormats = m_internals->formats.data();
		m_internals->pipelineInfo.depthAttachmentFormat = VK_FORMAT_UNDEFINED;

		ImGui_ImplVulkan_InitInfo initInfo = {};
		initInfo.ApiVersion = renderingDevice->GetInstance()->GetApiVersion();
		initInfo.Instance = renderingDevice->GetInstance()->Handle();
		initInfo.PhysicalDevice = renderingDevice->GetDevice()->PhysicalHandle();
		initInfo.Device = renderingDevice->GetDevice()->Handle();
		initInfo.Queue = renderingDevice->GetGraphicsQueue()->Handle();
		initInfo.DescriptorPool = m_internals->imguiPool;
		initInfo.MinImageCount = renderingDevice->GetSwapChain()->GetImageCount();
		initInfo.ImageCount = renderingDevice->GetSwapChain()->GetImageCount();
		initInfo.PipelineInfoMain.MSAASamples = VK_SAMPLE_COUNT_1_BIT;
		initInfo.PipelineInfoMain.PipelineRenderingCreateInfo = m_internals->pipelineInfo;
		initInfo.PipelineInfoMain.RenderPass = VK_NULL_HANDLE;
		initInfo.UseDynamicRendering = true;

		if (!ImGui_ImplVulkan_Init(&initInfo))
			throw std::runtime_error("failed to initialize ImGui");

		m_platform->SetEventCallback([this](const SDL_Event& event) -> bool {
			bool wantCaptureMouse = false;
			bool wantCaptureKeyboard = false;
			{
				std::lock_guard lock(m_imguiContextMutex);
				ImGui_ImplSDL3_ProcessEvent(&event);
				const ImGuiIO& io = ImGui::GetIO();
				wantCaptureMouse = io.WantCaptureMouse;
				wantCaptureKeyboard = io.WantCaptureKeyboard;
			}

			if (event.type == SDL_EVENT_MOUSE_BUTTON_DOWN && wantCaptureMouse)
			{
				if (!m_viewportHovered.load(std::memory_order_acquire))
					return true;
			}
			if (event.type == SDL_EVENT_MOUSE_WHEEL && wantCaptureMouse)
			{
				if (!m_viewportHovered.load(std::memory_order_acquire))
					return true;
			}

			const bool isCapturedKeyboardInput = (event.type == SDL_EVENT_KEY_DOWN || event.type == SDL_EVENT_TEXT_INPUT);
			if (isCapturedKeyboardInput && wantCaptureKeyboard)
			{
				if (!m_viewportFocused.load(std::memory_order_acquire))
					return true;
			}

			return false;
		});
	}

	Editor::~Editor()
	{
		if (m_platform)
			m_platform->ClearEventCallback();

		if (m_renderingDevice)
			m_renderingDevice->WaitIdle();

		{
			std::lock_guard lock(m_imguiContextMutex);
			ImGui_ImplVulkan_Shutdown();
			ImGui_ImplSDL3_Shutdown();
			ImGui::DestroyContext();
		}

		if (m_renderingDevice && m_internals && m_internals->imguiPool != VK_NULL_HANDLE)
			vkDestroyDescriptorPool(m_renderingDevice->GetDevice()->Handle(), m_internals->imguiPool, nullptr);
	}

	std::unique_ptr<Editor> Editor::Create(Platform* platform, RenderingDevice* renderingDevice)
	{
		return std::make_unique<Editor>(platform, renderingDevice);
	}

	void Editor::PublishSceneSnapshot(const Scene& scene)
	{
		auto next = std::make_shared<EditorSceneSnapshot>();
		ExtractEditorSceneSnapshot(scene, *next);
		std::lock_guard lock(m_sceneSnapshotMutex);
		m_publishedSceneSnapshot = std::move(next);
	}

	void Editor::EnqueueSceneCommand(std::function<void(Scene&)> command)
	{
		if (!command)
			return;
		std::lock_guard lock(m_sceneCommandMutex);
		m_sceneCommands.push_back(std::move(command));
	}

	bool Editor::ConsumeAndApplySceneCommands(Scene& scene)
	{
		std::deque<std::function<void(Scene&)>> localCommands;
		{
			std::lock_guard lock(m_sceneCommandMutex);
			if (m_sceneCommands.empty())
				return false;
			localCommands.swap(m_sceneCommands);
		}

		for (auto& cmd : localCommands)
		{
			if (cmd)
				cmd(scene);
		}
		return true;
	}

	void Editor::PublishSettingsSnapshot(const RenderSettingsData& settings)
	{
		std::lock_guard lock(m_settingsMutex);
		m_gameplaySettings = settings;
		m_hasGameplaySettings = true;
	}

	void Editor::PublishLoadingSnapshot(const EditorLoadingSnapshot& snapshot)
	{
		std::lock_guard lock(m_loadingSnapshotMutex);
		m_publishedLoadingSnapshot = snapshot;
	}

	void Editor::ConsumePendingSettingsChanges(RenderSettingsData& settings)
	{
		RenderSettingsData pending{};
		EWeatherPreset	   basePreset = EWeatherPreset::Custom;
		{
			std::lock_guard lock(m_settingsMutex);
			if (!m_hasPendingEditorSettings)
				return;
			pending = m_pendingEditorSettings;
			basePreset = m_pendingBaseWeatherPreset;
			m_hasPendingEditorSettings = false;
		}

		// Preserve gameplay-owned runtime fields so editor snapshots never clobber them.
		const uint32_t savedLogicalW = settings.windowLogicalWidth;
		const uint32_t savedLogicalH = settings.windowLogicalHeight;
		const bool	   savedHeightfieldEnabled = settings.enableWaterHeightfieldPrototype;
		const bool	   savedHfRightActive = settings.waterHeightfieldRightMouseActive;
		const bool	   savedHfRightPressed = settings.waterHeightfieldRightMousePressed;
		const float	   savedHfMouseX = settings.waterHeightfieldMouseX;
		const float	   savedHfMouseY = settings.waterHeightfieldMouseY;
		const float	   savedHfPressX = settings.waterHeightfieldRightMousePressX;
		const float	   savedHfPressY = settings.waterHeightfieldRightMousePressY;
		const bool	   savedViewportHovered = settings.editorViewportHovered;
		const bool	   savedViewportFocused = settings.editorViewportFocused;
		const bool	   savedViewportActive = settings.editorViewportActive;
		const float	   savedTerrainHfOriginX = settings.terrainHeightfieldOriginX;
		const float	   savedTerrainHfOriginZ = settings.terrainHeightfieldOriginZ;
		const float	   savedTerrainHfExtentX = settings.terrainHeightfieldExtentX;
		const float	   savedTerrainHfExtentZ = settings.terrainHeightfieldExtentZ;
		const ResourceId savedTerrainHfTexId = settings.terrainHeightfieldTextureId;
		const ResourceId savedGrassDensityTexId = settings.grassDensityMapTextureId;
		const bool	   savedRtSupported = settings.rtSupported;
		const bool	   savedTessSupported = settings.tessellationSupported;

		// Preserve active weather transition values if the user didn't change the preset.
		const bool preserveWeatherLerp = (pending.weatherPreset == basePreset && pending.weatherPreset != EWeatherPreset::Custom);
		const float savedMie = settings.atmosphereMieAnisotropy;
		const float savedDensity = settings.atmosphereDensityScale;
		const float savedMS = settings.atmosphereMultiScatteringFactor;
		const float savedCloudCov = settings.cloudCoverage;
		const float savedCloudDens = settings.cloudDensity;
		const float savedCloudBot = settings.cloudLayerBottomM;
		const float savedCloudTop = settings.cloudLayerTopM;
		const float savedCloudAmbI = settings.cloudAmbientIntensity;
		const float savedCloudAmbO = settings.cloudAmbientOcclusion;
		const float savedCloudCovC = settings.cloudCoverageContrast;
		const float savedCloudDet = settings.cloudDetailStrength;
		const float savedCloudShad = settings.cloudShadowStrength;
		const float savedSkyLum = settings.skyLuminanceNits;
		const float savedIrr = settings.irradianceIntensity;

		settings = pending;

		settings.windowLogicalWidth = savedLogicalW;
		settings.windowLogicalHeight = savedLogicalH;
		settings.enableWaterHeightfieldPrototype = savedHeightfieldEnabled;
		settings.waterHeightfieldRightMouseActive = savedHfRightActive;
		settings.waterHeightfieldRightMousePressed = savedHfRightPressed;
		settings.waterHeightfieldMouseX = savedHfMouseX;
		settings.waterHeightfieldMouseY = savedHfMouseY;
		settings.waterHeightfieldRightMousePressX = savedHfPressX;
		settings.waterHeightfieldRightMousePressY = savedHfPressY;
		settings.editorViewportHovered = savedViewportHovered;
		settings.editorViewportFocused = savedViewportFocused;
		settings.editorViewportActive = savedViewportActive;
		settings.terrainHeightfieldOriginX = savedTerrainHfOriginX;
		settings.terrainHeightfieldOriginZ = savedTerrainHfOriginZ;
		settings.terrainHeightfieldExtentX = savedTerrainHfExtentX;
		settings.terrainHeightfieldExtentZ = savedTerrainHfExtentZ;
		settings.terrainHeightfieldTextureId = savedTerrainHfTexId;
		settings.grassDensityMapTextureId = savedGrassDensityTexId;
		settings.rtSupported = savedRtSupported;
		settings.tessellationSupported = savedTessSupported;

		if (preserveWeatherLerp)
		{
			settings.atmosphereMieAnisotropy = savedMie;
			settings.atmosphereDensityScale = savedDensity;
			settings.atmosphereMultiScatteringFactor = savedMS;
			settings.cloudCoverage = savedCloudCov;
			settings.cloudDensity = savedCloudDens;
			settings.cloudLayerBottomM = savedCloudBot;
			settings.cloudLayerTopM = savedCloudTop;
			settings.cloudAmbientIntensity = savedCloudAmbI;
			settings.cloudAmbientOcclusion = savedCloudAmbO;
			settings.cloudCoverageContrast = savedCloudCovC;
			settings.cloudDetailStrength = savedCloudDet;
			settings.cloudShadowStrength = savedCloudShad;
			settings.skyLuminanceNits = savedSkyLum;
			settings.irradianceIntensity = savedIrr;
		}
	}

	void Editor::RegisterViewportTexture(const Handle& textureHandle, const Handle& samplerHandle, const uint32_t width, const uint32_t height)
	{
		std::lock_guard lock(m_imguiContextMutex);

		if (!textureHandle.IsValid() || !samplerHandle.IsValid())
		{
			m_internals->cachedViewportTarget = {};
			m_internals->cachedSamplerHandle = {};
			m_viewportTextureId.store(ImTextureID_Invalid, std::memory_order_release);
			m_viewportTextureWidth.store(0, std::memory_order_release);
			m_viewportTextureHeight.store(0, std::memory_order_release);
			return;
		}

		if (textureHandle != m_internals->cachedViewportTarget || samplerHandle != m_internals->cachedSamplerHandle)
		{
			RenderingApi::Texture* texture = m_renderingDevice->GetTexture(textureHandle);
			RenderingApi::Sampler* sampler = m_renderingDevice->GetSampler(samplerHandle);

			// Guard: if the lookup fails, invalidate the viewport texture instead of
			// publishing a descriptor set that may reference a destroyed image view.
			if (!texture || texture->defaultView == VK_NULL_HANDLE || !sampler || sampler->value == VK_NULL_HANDLE)
			{
				m_internals->cachedViewportTarget = {};
				m_internals->cachedSamplerHandle = {};
				m_viewportTextureId.store(ImTextureID_Invalid, std::memory_order_release);
				m_viewportTextureWidth.store(0, std::memory_order_release);
				m_viewportTextureHeight.store(0, std::memory_order_release);
				return;
			}

			if (m_internals->cachedDescriptorSet == VK_NULL_HANDLE)
			{
				// First time: create the descriptor set via ImGui backend.
				m_internals->cachedDescriptorSet = ImGui_ImplVulkan_AddTexture(sampler->value, texture->defaultView, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
			}
			else
			{
				// Texture or sampler changed: update the EXISTING descriptor set in
				// place via vkUpdateDescriptorSets. This avoids the create/destroy
				// cycle that caused VUID-vkFreeDescriptorSets and
				// VUID-vkDestroyImageView validation errors. The descriptor set is
				// never freed until Editor destruction (pool teardown).
				// Precondition: the Renderer calls WaitIdle() in
				// DestroyEditorViewportTarget() before the old texture is destroyed,
				// so the GPU is idle when we update the descriptor.
				VkDescriptorImageInfo descImage{};
				descImage.sampler = sampler->value;
				descImage.imageView = texture->defaultView;
				descImage.imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;

				VkWriteDescriptorSet writeDesc{};
				writeDesc.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
				writeDesc.dstSet = m_internals->cachedDescriptorSet;
				writeDesc.dstBinding = 0;
				writeDesc.dstArrayElement = 0;
				writeDesc.descriptorCount = 1;
				writeDesc.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
				writeDesc.pImageInfo = &descImage;

				VkDevice device = m_renderingDevice->GetDevice()->Handle();
				vkUpdateDescriptorSets(device, 1, &writeDesc, 0, nullptr);
			}
			m_internals->cachedViewportTarget = textureHandle;
			m_internals->cachedSamplerHandle = samplerHandle;
		}

		if (m_internals->cachedDescriptorSet != VK_NULL_HANDLE)
		{
			m_viewportTextureId.store(static_cast<ImTextureID>(reinterpret_cast<uintptr_t>(m_internals->cachedDescriptorSet)), std::memory_order_release);
			m_viewportTextureWidth.store(width, std::memory_order_release);
			m_viewportTextureHeight.store(height, std::memory_order_release);
		}
	}

	void Editor::BuildDefaultDockLayout(const ImGuiID dockspaceId)
	{
		ImGui::DockBuilderRemoveNode(dockspaceId);
		ImGui::DockBuilderAddNode(dockspaceId, ImGuiDockNodeFlags_DockSpace);
		ImGui::DockBuilderSetNodeSize(dockspaceId, ImGui::GetMainViewport()->Size);

		ImGuiID dockLeft = 0, dockRight = 0, dockBottom = 0, dockCenter = 0;
		ImGui::DockBuilderSplitNode(dockspaceId, ImGuiDir_Left, 0.22f, &dockLeft, &dockCenter);
		ImGui::DockBuilderSplitNode(dockCenter, ImGuiDir_Right, 0.28f, &dockRight, &dockCenter);
		ImGui::DockBuilderSplitNode(dockCenter, ImGuiDir_Down, 0.25f, &dockBottom, &dockCenter);

		ImGui::DockBuilderDockWindow("Viewport", dockCenter);
		ImGui::DockBuilderDockWindow("Scene Panel", dockLeft);
		ImGui::DockBuilderDockWindow("World Settings", dockRight);
		ImGui::DockBuilderDockWindow("Performance Metrics", dockBottom);
		ImGui::DockBuilderDockWindow("Log", dockBottom);

		ImGui::DockBuilderFinish(dockspaceId);
		m_defaultLayoutBuilt = true;
	}

	void Editor::BuildMaximizedViewportLayout(const ImGuiID dockspaceId)
	{
		ImGui::DockBuilderRemoveNode(dockspaceId);
		ImGui::DockBuilderAddNode(dockspaceId, ImGuiDockNodeFlags_DockSpace);
		ImGui::DockBuilderSetNodeSize(dockspaceId, ImGui::GetMainViewport()->Size);

		// Dock only the viewport, filling the entire space.
		// Other panels are closed via SetOpen(false) in ToggleViewportMaximized()
		// and remain accessible via the View menu.
		ImGui::DockBuilderDockWindow("Viewport", dockspaceId);
		ImGui::DockBuilderFinish(dockspaceId);
	}

	void Editor::ToggleViewportMaximized()
	{
		m_viewportMaximized = !m_viewportMaximized;

		if (m_viewportMaximized)
		{
			// Save current open state of all panels (keyed by pointer, not position),
			// then close all except the Viewport.
			m_panelsOpenBeforeMaximize.clear();
			for (const auto& panel : m_panels)
			{
				m_panelsOpenBeforeMaximize[panel.get()] = panel->IsOpen();
				if (!panel->IsViewportPanel())
					panel->SetOpen(false);
			}
		}
		else
		{
			// Restore panels that were open before maximizing.
			for (const auto& panel : m_panels)
			{
				if (panel->IsViewportPanel())
					continue;
				const auto it = m_panelsOpenBeforeMaximize.find(panel.get());
				if (it != m_panelsOpenBeforeMaximize.end())
					panel->SetOpen(it->second);
			}
			m_panelsOpenBeforeMaximize.clear();
		}

		m_dockLayoutDirty = true;
	}

	void Editor::OnPanelToggled(Panel* panel, const bool isOpen)
	{
		// If the viewport is maximized and the user opens a non-viewport panel
		// via the View menu, exit maximized mode so the panel docks properly
		// instead of floating outside the dock space.
		if (m_viewportMaximized && isOpen && panel && !panel->IsViewportPanel())
		{
			m_viewportMaximized = false;
			m_panelsOpenBeforeMaximize.clear();
			m_dockLayoutDirty = true;
		}

		// If the Viewport panel is closed, reset the requested size so the
		// Renderer stops rendering the offscreen target for nothing.
		if (panel && panel->IsViewportPanel() && !isOpen)
		{
			m_requestedViewportWidth.store(0, std::memory_order_release);
			m_requestedViewportHeight.store(0, std::memory_order_release);
		}
	}

	void Editor::RenderMainMenuBar()
	{
		if (!ImGui::BeginMainMenuBar())
			return;

		const auto& palette = UiTheme::GetPalette();

		if (ImGui::BeginMenu("File"))
		{
			if (ImGui::MenuItem("Settings..."))
				m_openSettingsDialogRequest = true;
			ImGui::Separator();
			if (ImGui::MenuItem("Exit", "Esc"))
			{
				SDL_Event quitEvent{};
				quitEvent.type = SDL_EVENT_QUIT;
				SDL_PushEvent(&quitEvent);
			}
			ImGui::EndMenu();
		}

		if (ImGui::BeginMenu("View"))
		{
			for (const auto& panel : m_panels)
			{
				if (ImGui::MenuItem(panel->GetName().c_str(), nullptr, panel->GetOpenPtr()))
					OnPanelToggled(panel.get(), panel->IsOpen());
			}
			ImGui::EndMenu();
		}

		const auto& metrics = Metrics::GetLastFrameMetrics();
		char		fpsText[24];
		std::snprintf(fpsText, sizeof(fpsText), "%d FPS", metrics.fps);

		const ImVec4 fpsColor = metrics.fps >= 55 ? palette.Success : metrics.fps >= 30 ? palette.Amber : palette.Danger;

		if (const UiTheme::ThemeFonts& fonts = UiTheme::GetFonts(); fonts.Small)
			ImGui::PushFont(fonts.Small);

		const float badgeW = ImGui::CalcTextSize(fpsText).x + 16.0f;
		const float barW = ImGui::GetWindowWidth();
		ImGui::SetCursorPosX(std::max(ImGui::GetCursorPosX() + 12.0f, barW - badgeW - 10.0f));

		UiTheme::Badge(fpsText, fpsColor);

		if (UiTheme::GetFonts().Small)
			ImGui::PopFont();

		ImGui::EndMainMenuBar();
	}

	void Editor::RenderSettingsDialog()
	{
		// OpenPopup must be called exactly once when the dialog is triggered,
		// not every frame. The menu item sets m_openSettingsDialogRequest.
		if (m_openSettingsDialogRequest)
		{
			ImGui::OpenPopup("Render Settings");
			m_openSettingsDialogRequest = false;
			m_showSettingsDialog = true;
		}

		if (!m_showSettingsDialog)
			return;

		const auto& palette = UiTheme::GetPalette();
		auto&		settings = RenderSettings::Get();

		const ImVec2 center = ImGui::GetMainViewport()->GetCenter();
		ImGui::SetNextWindowPos(center, ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
		ImGui::SetNextWindowSize(ImVec2(700.0f, 500.0f), ImGuiCond_Appearing);

		bool popupOpen = true;
		if (ImGui::BeginPopupModal("Render Settings", &popupOpen, ImGuiWindowFlags_NoResize))
		{
			UiTheme::DrawWindowTopAccent();

			// Reserve space at the bottom for the footer (separator + Close button).
			const float footerHeight = ImGui::GetFrameHeightWithSpacing() + ImGui::GetStyle().ItemSpacing.y * 3.0f;

			// --- Left pane: section list ---
			constexpr float kLeftPaneWidth = 180.0f;
			if (ImGui::BeginChild("##SectionList", ImVec2(kLeftPaneWidth, -footerHeight), ImGuiChildFlags_Borders))
			{
				UiTheme::SectionHeader("SECTIONS");
				for (int i = 0; i < SettingsPanel::GetSectionCount(); ++i)
				{
					const auto			  section = static_cast<ESettingsSection>(i);
					const char*			  name = SettingsPanel::GetSectionName(section);
					const bool			  isSelected = (m_settingsDialogSection == section);
					if (isSelected)
						ImGui::PushStyleColor(ImGuiCol_Text, palette.Accent);
					if (ImGui::Selectable(name, isSelected))
						m_settingsDialogSection = section;
					if (isSelected)
						ImGui::PopStyleColor();
				}
			}
			ImGui::EndChild();

			ImGui::SameLine();

			// --- Right pane: section content ---
			if (ImGui::BeginChild("##SectionContent", ImVec2(0.0f, -footerHeight), ImGuiChildFlags_Borders))
			{
				UiTheme::SectionHeader(SettingsPanel::GetSectionName(m_settingsDialogSection));
				ImGui::Spacing();
				m_settingsPanel->RenderSectionContent(m_settingsDialogSection, settings);
			}
			ImGui::EndChild();

			ImGui::Separator();
			if (UiTheme::PrimaryButton("Close"))
			{
				popupOpen = false;
				ImGui::CloseCurrentPopup();
			}

			ImGui::EndPopup();
		}

		if (!popupOpen)
			m_showSettingsDialog = false;
	}

	void Editor::RenderPanelsUnlocked(Scene* scene)
	{
		ImGui_ImplVulkan_NewFrame();
		ImGui_ImplSDL3_NewFrame();
		ImGui::NewFrame();

		RenderMainMenuBar();

		// Push FPS sample to shared history (issue #121).
		// Throttled to ~10 Hz: BuildUiFrame is called on every SDL event,
		// not once per rendered frame, so unthrottled sampling would fill
		// the ring buffer with duplicate values during mouse movement.
		m_fpsSampleTimer += ImGui::GetIO().DeltaTime;
		if (m_fpsSampleTimer >= 0.1f)
		{
			m_fpsSampleTimer = 0.0f;
			const auto& metrics = Metrics::GetLastFrameMetrics();
			PushFpsSample(static_cast<float>(metrics.fps));
		}

		const ImGuiID dockspaceId = ImGui::GetID("EditorDockSpace");
		ImGui::DockSpaceOverViewport(dockspaceId, ImGui::GetMainViewport(), ImGuiDockNodeFlags_PassthruCentralNode);

		if (m_dockLayoutDirty)
		{
			if (m_viewportMaximized)
				BuildMaximizedViewportLayout(dockspaceId);
			else
				BuildDefaultDockLayout(dockspaceId);
			m_dockLayoutDirty = false;
		}
		else if (!m_defaultLayoutBuilt)
		{
			const ImGuiDockNode* node = ImGui::DockBuilderGetNode(dockspaceId);
			if (node == nullptr || node->ChildNodes[0] == nullptr)
				BuildDefaultDockLayout(dockspaceId);
			m_defaultLayoutBuilt = true;
		}

		bool hovered = false;
		bool focused = false;
		m_viewportHovered.store(false, std::memory_order_release);
		m_viewportFocused.store(false, std::memory_order_release);

		for (const auto& panel : m_panels)
		{
			if (!panel->IsOpen())
				continue;

			if (ImGui::Begin(panel->GetName().c_str(), nullptr))
				panel->OnRender(scene);

			ImGui::End();
		}

		RenderSettingsDialog();

		if (scene != nullptr)
		{
			hovered = m_viewportHovered.load(std::memory_order_acquire);
			focused = m_viewportFocused.load(std::memory_order_acquire);

			auto& settings = RenderSettings::Get();
			settings.editorViewportHovered = hovered;
			settings.editorViewportFocused = focused;
			settings.editorViewportActive = HasViewportTexture();
		}

		ImGui::Render();
		m_hasRenderedUiFrame.store(true, std::memory_order_release);
	}

	void Editor::RenderPanels(Scene* scene)
	{
		std::lock_guard lock(m_imguiContextMutex);
		m_uiSceneSnapshot.reset();
		RenderPanelsUnlocked(scene);
	}

	void Editor::BuildUiFrame()
	{
		{
			std::lock_guard lock(m_sceneSnapshotMutex);
			m_uiSceneSnapshot = m_publishedSceneSnapshot;
		}
		{
			std::lock_guard lock(m_loadingSnapshotMutex);
			m_uiLoadingSnapshot = m_publishedLoadingSnapshot;
		}

		RenderSettingsData baseSettings{};
		bool			   hasBase = false;
		{
			std::lock_guard lock(m_settingsMutex);
			if (m_hasPendingEditorSettings)
			{
				baseSettings = m_pendingEditorSettings;
				hasBase = true;
			}
			else if (m_hasGameplaySettings)
			{
				baseSettings = m_gameplaySettings;
				hasBase = true;
			}
		}

		RenderSettingsData editedSettings = hasBase ? baseSettings : RenderSettingsData{};
		{
			RenderSettings::ScopedThreadSnapshot bindSettings(editedSettings);
			std::lock_guard						 lock(m_imguiContextMutex);
			RenderPanelsUnlocked(nullptr);
		}

		if (hasBase && std::memcmp(&editedSettings, &baseSettings, sizeof(RenderSettingsData)) != 0)
		{
			std::lock_guard lock(m_settingsMutex);
			if (!m_hasPendingEditorSettings)
				m_pendingBaseWeatherPreset = baseSettings.weatherPreset;
			m_pendingEditorSettings = editedSettings;
			m_hasPendingEditorSettings = true;
		}
	}

	void Editor::RenderDrawData() const
	{
		std::lock_guard lock(m_imguiContextMutex);

		if (!m_hasRenderedUiFrame.load(std::memory_order_acquire))
			return;

		ImDrawData* drawData = ImGui::GetDrawData();
		if (!drawData)
			return;

		// ImGui 1.92+ performs lazy font/texture uploads via vkQueueSubmit + vkQueueWaitIdle
		// inside RenderDrawData(); synchronize with RenderingDevice's queue mutex so
		// async asset uploads never collide on the shared graphics queue.
		std::lock_guard queueLock(m_renderingDevice->GetQueueSubmitMutex());
		ImGui_ImplVulkan_RenderDrawData(drawData, m_renderingDevice->GetCurrentCommandBuffer()->Handle());
	}
}
