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

#pragma once

#include <array>
#include <atomic>
#include <concepts>
#include <deque>
#include <functional>
#include <memory>
#include <mutex>
#include <utility>
#include <vector>

#include <Common/RenderSettings.hpp>
#include <Editor/EditorLoadingSnapshot.hpp>
#include <Editor/EditorSceneSnapshot.hpp>
#include <Editor/Panel.hpp>
#include <Editor/SettingsPanel.hpp>
#include <RenderingDevice/Handle.hpp>
#include <imgui.h>

namespace BetterThanNothing
{
	class Platform;
	class RenderingDevice;
	class Scene;

	struct EditorInternals;

	class Editor
	{
	public:
		Editor(Platform* platform, RenderingDevice* renderingDevice);
		~Editor();

		static std::unique_ptr<Editor> Create(Platform* platform, RenderingDevice* renderingDevice);

		template <typename T, typename... Args>
		void AddPanel(Args&&... args)
			requires std::derived_from<T, Panel>
		{
			auto panel = std::make_unique<T>(std::forward<Args>(args)...);
			panel->SetEditor(this);
			m_panels.push_back(std::move(panel));
		}

		// Legacy single-threaded path (builds UI directly against live Scene).
		void RenderPanels(Scene* scene);

		// Multi-threaded path: Main thread calls BuildUiFrame() against the
		// latest published EditorSceneSnapshot and RenderSettingsData snapshot;
		// Render thread calls RenderDrawData() inside EditorPass.
		void BuildUiFrame();
		void RenderDrawData() const;

		// --- Thread-safe Scene snapshot & command queue (Main <-> Gameplay) ---
		void PublishSceneSnapshot(const Scene& scene);
		[[nodiscard]] const EditorSceneSnapshot* GetActiveUiSceneSnapshot() const noexcept
		{
			return m_uiSceneSnapshot.get();
		}
		void EnqueueSceneCommand(std::function<void(Scene&)> command);
		bool ConsumeAndApplySceneCommands(Scene& scene);

		// --- Thread-safe RenderSettings sync (Main <-> Gameplay) ---
		void PublishSettingsSnapshot(const RenderSettingsData& settings);
		void ConsumePendingSettingsChanges(RenderSettingsData& settings);

		// --- Thread-safe startup loading progress snapshot (Main -> UI) ---
		void PublishLoadingSnapshot(const EditorLoadingSnapshot& snapshot);
		[[nodiscard]] const EditorLoadingSnapshot& GetActiveUiLoadingSnapshot() const noexcept
		{
			return m_uiLoadingSnapshot;
		}

		// --- Viewport offscreen rendering (issue #60 C) ---
		void RegisterViewportTexture(const Handle& textureHandle, const Handle& samplerHandle, uint32_t width, uint32_t height);

		[[nodiscard]] std::pair<uint32_t, uint32_t> GetViewportTextureSize() const
		{
			return {m_viewportTextureWidth.load(std::memory_order_acquire), m_viewportTextureHeight.load(std::memory_order_acquire)};
		}

		[[nodiscard]] std::pair<uint32_t, uint32_t> GetRequestedViewportSize() const
		{
			return {m_requestedViewportWidth.load(std::memory_order_acquire), m_requestedViewportHeight.load(std::memory_order_acquire)};
		}

		[[nodiscard]] bool		  HasViewportTexture() const { return m_viewportTextureId.load(std::memory_order_acquire) != ImTextureID_Invalid; }
		[[nodiscard]] ImTextureID GetViewportTextureId() const { return m_viewportTextureId.load(std::memory_order_acquire); }

		// --- Viewport maximization (issue #121) ---
		// When maximizing: close all panels except Viewport (save their state).
		// When restoring: reopen panels that were open before maximizing.
		void ToggleViewportMaximized()
		{
			m_viewportMaximized = !m_viewportMaximized;

			if (m_viewportMaximized)
			{
				// Save current open state of all panels, then close all except Viewport
				m_panelsOpenBeforeMaximize.clear();
				for (const auto& panel : m_panels)
				{
					m_panelsOpenBeforeMaximize.push_back(panel->IsOpen());
					if (panel->GetName() != "Viewport")
						panel->SetOpen(false);
				}
			}
			else
			{
				// Restore panels that were open before maximizing
				for (size_t i = 0; i < m_panels.size() && i < m_panelsOpenBeforeMaximize.size(); ++i)
				{
					if (m_panels[i]->GetName() != "Viewport")
						m_panels[i]->SetOpen(m_panelsOpenBeforeMaximize[i]);
				}
				m_panelsOpenBeforeMaximize.clear();
			}

			m_dockLayoutDirty = true;
		}

		[[nodiscard]] bool IsViewportMaximized() const { return m_viewportMaximized; }

		// --- Shared FPS history (issue #121): used by ViewportPanel overlay + PerfPanel ---
		static constexpr int kFpsHistorySize = 120;

		void PushFpsSample(const float fps)
		{
			m_fpsHistory[m_fpsHistoryOffset] = fps;
			m_fpsHistoryOffset = (m_fpsHistoryOffset + 1) % kFpsHistorySize;
		}

		[[nodiscard]] const std::array<float, kFpsHistorySize>& GetFpsHistory() const { return m_fpsHistory; }
		[[nodiscard]] int										GetFpsHistoryOffset() const { return m_fpsHistoryOffset; }

		// --- Panel-internal reporting (called by ViewportPanel) ---
		void ReportViewportContentSize(const uint32_t width, const uint32_t height)
		{
			m_requestedViewportWidth.store(width, std::memory_order_release);
			m_requestedViewportHeight.store(height, std::memory_order_release);
		}

		void ReportViewportHoverState(const bool hovered, const bool focused)
		{
			m_viewportHovered.store(hovered, std::memory_order_release);
			m_viewportFocused.store(focused, std::memory_order_release);
		}

		[[nodiscard]] bool IsViewportHovered() const { return m_viewportHovered.load(std::memory_order_acquire); }
		[[nodiscard]] bool IsViewportFocused() const { return m_viewportFocused.load(std::memory_order_acquire); }

	private:
		void RenderPanelsUnlocked(Scene* scene);
		void BuildDefaultDockLayout(ImGuiID dockspaceId);
		void BuildMaximizedViewportLayout(ImGuiID dockspaceId);
		void RenderMainMenuBar();
		void RenderSettingsDialog();

		Platform*							m_platform;
		RenderingDevice*					m_renderingDevice;
		std::unique_ptr<EditorInternals>	m_internals;
		std::vector<std::unique_ptr<Panel>> m_panels;

		// Protects all ImGui context access across Main (events + BuildUiFrame)
		// and Render (RegisterViewportTexture + RenderDrawData).
		mutable std::mutex m_imguiContextMutex;
		std::atomic<bool>  m_hasRenderedUiFrame{false};

		// Scene snapshot (Gameplay -> Main) and command queue (Main -> Gameplay)
		mutable std::mutex						  m_sceneSnapshotMutex;
		std::shared_ptr<const EditorSceneSnapshot> m_publishedSceneSnapshot;
		std::shared_ptr<const EditorSceneSnapshot> m_uiSceneSnapshot;
		std::mutex								  m_sceneCommandMutex;
		std::deque<std::function<void(Scene&)>>	  m_sceneCommands;

		// RenderSettings snapshot (Gameplay -> Main) and pending edits (Main -> Gameplay)
		mutable std::mutex m_settingsMutex;
		RenderSettingsData m_gameplaySettings{};
		RenderSettingsData m_pendingEditorSettings{};
		bool			   m_hasGameplaySettings = false;
		bool			   m_hasPendingEditorSettings = false;
		EWeatherPreset	   m_pendingBaseWeatherPreset = EWeatherPreset::Custom;

		// Loading progress snapshot (issue #66)
		mutable std::mutex	  m_loadingSnapshotMutex;
		EditorLoadingSnapshot m_publishedLoadingSnapshot{};
		EditorLoadingSnapshot m_uiLoadingSnapshot{};

		// Viewport state (issue #60 C) — atomics for lock-free Main <-> Render <-> Gameplay reads
		std::atomic<ImTextureID> m_viewportTextureId{ImTextureID_Invalid};
		std::atomic<uint32_t>	 m_viewportTextureWidth{0};
		std::atomic<uint32_t>	 m_viewportTextureHeight{0};
		std::atomic<uint32_t>	 m_requestedViewportWidth{0};
		std::atomic<uint32_t>	 m_requestedViewportHeight{0};
		std::atomic<bool>		 m_viewportHovered{false};
		std::atomic<bool>		 m_viewportFocused{false};
		bool					 m_defaultLayoutBuilt = false;

		// Render settings dialog (issue #121): File > Settings opens a modal
		// with section list on the left, section content on the right.
		std::unique_ptr<SettingsPanel> m_settingsPanel;
		bool						   m_showSettingsDialog = false;
		bool						   m_openSettingsDialogRequest = false;
		ESettingsSection			   m_settingsDialogSection = ESettingsSection::PostProcessing;

		// Shared FPS history (issue #121): ViewportPanel overlay + PerfPanel
		std::array<float, kFpsHistorySize> m_fpsHistory{};
		int								   m_fpsHistoryOffset = 0;
		float							   m_fpsSampleTimer = 0.0f;

		// Viewport maximization (issue #121)
		bool			   m_viewportMaximized = false;
		bool			   m_dockLayoutDirty = false;
		std::vector<bool> m_panelsOpenBeforeMaximize;
	};
}
