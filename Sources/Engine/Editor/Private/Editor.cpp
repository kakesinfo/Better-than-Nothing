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

		// ImGui viewport texture descriptor set cache (issue #60 C2).
		// ImGui_ImplVulkan_AddTexture allocates a descriptor set from the
		// pool on each call — calling it every frame would exhaust the pool
		// (maxSets=1000) within seconds. We only re-register when the
		// underlying viewport target handle changes (i.e. on resize).
		Handle			cachedViewportTarget{};
		VkDescriptorSet cachedDescriptorSet = VK_NULL_HANDLE;

		// Deferred descriptor set destruction. When the viewport target is
		// recreated (resize), the old ImGui descriptor set cannot be freed
		// immediately — it may still be referenced by command buffers from
		// in-flight frames. We queue retired sets and free them only after
		// maxFramesInFlight + 1 frames have elapsed.
		struct RetiredDescriptorSet
		{
			VkDescriptorSet set;
			uint64_t		retireFrame;
		};
		std::deque<RetiredDescriptorSet> retiredSets;
		uint64_t						 frameCounter = 0;
	};

	Editor::Editor(Platform* platform, RenderingDevice* renderingDevice) : m_platform(platform), m_renderingDevice(renderingDevice)
	{
		m_internals = std::make_unique<EditorInternals>();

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

		// Apply the "Obsidian & Portal Cyan" theme (issue #60 A1)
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
		// Note: Stencil format can be added if needed
		initInfo.PipelineInfoMain.MSAASamples = VK_SAMPLE_COUNT_1_BIT;
		initInfo.PipelineInfoMain.PipelineRenderingCreateInfo = m_internals->pipelineInfo;
		initInfo.PipelineInfoMain.RenderPass = VK_NULL_HANDLE;
		initInfo.UseDynamicRendering = true;

		if (!ImGui_ImplVulkan_Init(&initInfo))
			throw std::runtime_error("failed to initialize ImGui");

		m_platform->SetEventCallback([this](const SDL_Event& event) -> bool {
			ImGui_ImplSDL3_ProcessEvent(&event);

			const ImGuiIO& io = ImGui::GetIO();

			// Do not block mouse motion or button release when the user is already dragging the 3D viewport camera
			if (event.type == SDL_EVENT_MOUSE_BUTTON_DOWN && io.WantCaptureMouse)
			{
				// Issue #60 C5: when the viewport is hovered, let mouse button
				// events through so the camera controller can receive them.
				// Otherwise swallow them as before (clicking on panels must not
				// start a camera drag).
				if (!m_viewportHovered)
					return true;
			}
			if (event.type == SDL_EVENT_MOUSE_WHEEL && io.WantCaptureMouse)
			{
				if (!m_viewportHovered)
					return true;
			}

			// Always forward key releases so a key pressed in the viewport cannot
			// remain latched when it is released over an ImGui panel.
			const bool isCapturedKeyboardInput = (event.type == SDL_EVENT_KEY_DOWN || event.type == SDL_EVENT_TEXT_INPUT);
			if (isCapturedKeyboardInput && io.WantCaptureKeyboard)
			{
				// Issue #60 C5: let keyboard through when the viewport is focused
				// so WASD camera movement works while the viewport has focus.
				if (!m_viewportFocused)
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

		ImGui_ImplVulkan_Shutdown();
		ImGui_ImplSDL3_Shutdown();
		ImGui::DestroyContext();

		if (m_renderingDevice && m_internals && m_internals->imguiPool != VK_NULL_HANDLE)
			vkDestroyDescriptorPool(m_renderingDevice->GetDevice()->Handle(), m_internals->imguiPool, nullptr);
	}

	std::unique_ptr<Editor> Editor::Create(Platform* platform, RenderingDevice* renderingDevice)
	{
		return std::make_unique<Editor>(platform, renderingDevice);
	}

	void Editor::RegisterViewportTexture(const Handle& textureHandle, const Handle& samplerHandle, const uint32_t width, const uint32_t height)
	{
		// Invalid handles → clear the viewport texture
		if (!textureHandle.IsValid() || !samplerHandle.IsValid())
		{
			if (m_internals->cachedDescriptorSet != VK_NULL_HANDLE)
			{
				m_internals->retiredSets.push_back({m_internals->cachedDescriptorSet, m_internals->frameCounter});
				m_internals->cachedDescriptorSet = VK_NULL_HANDLE;
			}
			m_internals->cachedViewportTarget = {};
			m_viewportTextureId = ImTextureID_Invalid;
			m_viewportTextureWidth = 0;
			m_viewportTextureHeight = 0;
			return;
		}

		// Only re-register when the target handle changes (resize), not every
		// frame — AddTexture allocates a descriptor set from the pool on each
		// call and would exhaust it within seconds.
		if (textureHandle != m_internals->cachedViewportTarget)
		{
			// Retire the previous descriptor set — it cannot be freed
			// immediately as in-flight command buffers may still reference it.
			if (m_internals->cachedDescriptorSet != VK_NULL_HANDLE)
			{
				m_internals->retiredSets.push_back({m_internals->cachedDescriptorSet, m_internals->frameCounter});
				m_internals->cachedDescriptorSet = VK_NULL_HANDLE;
			}

			RenderingApi::Texture* texture = m_renderingDevice->GetTexture(textureHandle);
			RenderingApi::Sampler* sampler = m_renderingDevice->GetSampler(samplerHandle);

			if (texture && texture->defaultView != VK_NULL_HANDLE && sampler && sampler->value != VK_NULL_HANDLE)
			{
				m_internals->cachedDescriptorSet = ImGui_ImplVulkan_AddTexture(sampler->value, texture->defaultView, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
				m_internals->cachedViewportTarget = textureHandle;
			}
		}

		if (m_internals->cachedDescriptorSet != VK_NULL_HANDLE)
		{
			m_viewportTextureId = static_cast<ImTextureID>(reinterpret_cast<uintptr_t>(m_internals->cachedDescriptorSet));
			m_viewportTextureWidth = width;
			m_viewportTextureHeight = height;
		}
	}

	void Editor::ProcessRetiredDescriptorSets()
	{
		++m_internals->frameCounter;
		const uint64_t maxFramesInFlight = m_renderingDevice->GetMaxFramesInFlight();

		// Free retired descriptor sets that are old enough — the GPU has
		// guaranteed finished with them after maxFramesInFlight+1 frames.
		while (!m_internals->retiredSets.empty() && m_internals->frameCounter > m_internals->retiredSets.front().retireFrame + maxFramesInFlight + 1)
		{
			ImGui_ImplVulkan_RemoveTexture(m_internals->retiredSets.front().set);
			m_internals->retiredSets.pop_front();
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
		ImGui::DockBuilderDockWindow("Settings", dockRight);
		ImGui::DockBuilderDockWindow("World Settings", dockRight);
		ImGui::DockBuilderDockWindow("Performance Metrics", dockBottom);
		ImGui::DockBuilderDockWindow("Log", dockBottom);

		ImGui::DockBuilderFinish(dockspaceId);
		m_defaultLayoutBuilt = true;
	}

	void Editor::RenderMainMenuBar()
	{
		if (!ImGui::BeginMainMenuBar())
			return;

		const auto& palette = UiTheme::GetPalette();

		if (ImGui::BeginMenu("File"))
		{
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
				ImGui::MenuItem(panel->GetName().c_str(), nullptr, panel->GetOpenPtr());
			ImGui::EndMenu();
		}

		// Right-aligned FPS badge (reference: Barista renderMainMenuBar)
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

	void Editor::RenderPanels(Scene* scene)
	{
		ImGui_ImplVulkan_NewFrame();
		ImGui_ImplSDL3_NewFrame();
		ImGui::NewFrame();

		// Free retired ImGui descriptor sets whose GPU usage has completed
		ProcessRetiredDescriptorSets();

		// --- Top menu bar (issue #60, reference: Barista debug_overlay) ---
		RenderMainMenuBar();

		// --- Fullscreen dockspace (issue #60 B1) ---
		const ImGuiID dockspaceId = ImGui::GetID("EditorDockSpace");
		ImGui::DockSpaceOverViewport(dockspaceId, ImGui::GetMainViewport(), ImGuiDockNodeFlags_PassthruCentralNode);

		// Build the default layout on first run only (issue #60 B2).
		// User layouts persist via imgui.ini — only apply the built-in default
		// when the dockspace node has no split configuration (fresh start with
		// no saved layout). Do NOT call DockBuilderRemoveNode here: it would
		// destroy a layout loaded from imgui.ini.
		if (!m_defaultLayoutBuilt)
		{
			const ImGuiDockNode* node = ImGui::DockBuilderGetNode(dockspaceId);
			if (node == nullptr || node->ChildNodes[0] == nullptr)
				BuildDefaultDockLayout(dockspaceId);
			m_defaultLayoutBuilt = true;
		}

		// Reset per-frame viewport hover state; ViewportPanel re-reports it.
		m_viewportHovered = false;
		m_viewportFocused = false;

		for (const auto& panel : m_panels)
		{
			if (!panel->IsOpen())
				continue;

			if (ImGui::Begin(panel->GetName().c_str(), nullptr))
				panel->OnRender(scene);

			ImGui::End();
		}

		// Publish viewport input state for CameraControllerSystem (issue #60 C5)
		auto& settings = RenderSettings::Get();
		settings.editorViewportHovered = m_viewportHovered;
		settings.editorViewportFocused = m_viewportFocused;
		settings.editorViewportActive = HasViewportTexture();

		ImGui::Render();
	}

	void Editor::RenderDrawData() const
	{
		ImGui_ImplVulkan_RenderDrawData(ImGui::GetDrawData(), m_renderingDevice->GetCurrentCommandBuffer()->Handle());
	}
}
