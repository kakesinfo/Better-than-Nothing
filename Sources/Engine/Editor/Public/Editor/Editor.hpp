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

#include <concepts>
#include <memory>
#include <utility>
#include <vector>

#include <RenderingDevice/Handle.hpp>
#include <imgui.h>

namespace BetterThanNothing
{
	class Platform;
	class RenderingDevice;
	class Panel;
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
			m_panels.push_back(std::make_unique<T>(std::forward<Args>(args)...));
		}

		void RenderPanels(Scene* scene);
		void RenderDrawData() const;

		// --- Viewport offscreen rendering (issue #60 C) ---

		// Called by EditorPass each frame with the offscreen scene render
		// target and sampler handles. The Editor registers the texture with
		// the ImGui Vulkan backend internally (AddTexture/RemoveTexture),
		// caching the descriptor set and deferring destruction until the GPU
		// is done with in-flight frames. Pass invalid handles to clear.
		void RegisterViewportTexture(const Handle& textureHandle, const Handle& samplerHandle, uint32_t width, uint32_t height);

		// Size of the offscreen scene texture currently registered.
		[[nodiscard]] std::pair<uint32_t, uint32_t> GetViewportTextureSize() const
		{
			return {m_viewportTextureWidth, m_viewportTextureHeight};
		}

		// Size requested by the ViewportPanel during the last RenderPanels.
		// Read by the Renderer at the start of the next frame to resize the
		// offscreen target (1-frame delay is inherent to the ImGui layout pass).
		[[nodiscard]] std::pair<uint32_t, uint32_t> GetRequestedViewportSize() const
		{
			return {m_requestedViewportWidth, m_requestedViewportHeight};
		}

		// True when the offscreen viewport path is active this frame.
		[[nodiscard]] bool HasViewportTexture() const { return m_viewportTextureId != ImTextureID_Invalid; }

		// The ImGui texture ID of the offscreen scene render.
		[[nodiscard]] ImTextureID GetViewportTextureId() const { return m_viewportTextureId; }

		// --- Panel-internal reporting (called by ViewportPanel) ---

		void ReportViewportContentSize(uint32_t width, uint32_t height)
		{
			m_requestedViewportWidth = width;
			m_requestedViewportHeight = height;
		}

		void ReportViewportHoverState(bool hovered, bool focused)
		{
			m_viewportHovered = hovered;
			m_viewportFocused = focused;
		}

		[[nodiscard]] bool IsViewportHovered() const { return m_viewportHovered; }
		[[nodiscard]] bool IsViewportFocused() const { return m_viewportFocused; }

	private:
		void BuildDefaultDockLayout(ImGuiID dockspaceId);
		void RenderMainMenuBar();
		void ProcessRetiredDescriptorSets();

		Platform*							m_platform;
		RenderingDevice*					m_renderingDevice;
		std::unique_ptr<EditorInternals>	m_internals;
		std::vector<std::unique_ptr<Panel>> m_panels;

		// Viewport state (issue #60 C)
		ImTextureID m_viewportTextureId = ImTextureID_Invalid;
		uint32_t	m_viewportTextureWidth = 0;
		uint32_t	m_viewportTextureHeight = 0;
		uint32_t	m_requestedViewportWidth = 0;
		uint32_t	m_requestedViewportHeight = 0;
		bool		m_viewportHovered = false;
		bool		m_viewportFocused = false;
		bool		m_defaultLayoutBuilt = false;
	};
}
