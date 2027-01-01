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

#include <Common/Metrics.hpp>
#include <Common/RenderSettings.hpp>

namespace BetterThanNothing
{
	enum class ESettingsSection : int
	{
		DebugView = 0,
		Performance,
		Simulation,
		PostProcessing,
		LightTiling,
		GPUCulling,
		Tessellation,
		RayTracedShadows,
		ScreenSpaceShadows,
		AmbientOcclusion,
		Count
	};

	// Render settings content renderer (issue #121).
	// Not a docked Panel anymore: rendered inside a modal dialog (File > Settings).
	// Exposes per-section content rendering for the dialog's right pane.
	class SettingsPanel
	{
	public:
		SettingsPanel();
		~SettingsPanel() = default;

		// Renders the content of a single section (no header, no selector).
		void RenderSectionContent(ESettingsSection section, RenderSettingsData& settings);

		// Returns the display name for a section.
		static const char* GetSectionName(ESettingsSection section);

		// Returns the total number of sections.
		static constexpr int GetSectionCount() { return static_cast<int>(ESettingsSection::Count); }

	private:
		float			  m_updateTimer = 0.0f;
		RenderMetricsData m_cachedMetrics{};
	};
}
