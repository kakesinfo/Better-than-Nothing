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

	// Modal dialog for render settings (issue #121).
	// Opened via File > Settings. Shows a section list on the left and
	// the selected section's content on the right. Owns all dialog state
	// (visibility, selected section) so Editor stays lean.
	class SettingsDialog
	{
	public:
		SettingsDialog() = default;
		~SettingsDialog() = default;

		// Request the dialog to open on the next Render() call.
		void Open() { m_openRequest = true; }

		// Renders the modal dialog if visible. Call every frame within the
		// ImGui frame scope. Settings are read/written via the parameter.
		void Render(RenderSettingsData& settings);

		// Returns the display name for a section.
		static const char* GetSectionName(ESettingsSection section);

		// Returns the total number of sections.
		static constexpr int GetSectionCount() { return static_cast<int>(ESettingsSection::Count); }

	private:
		// Renders the content of a single section (no header, no selector).
		void RenderSectionContent(ESettingsSection section, RenderSettingsData& settings);

		bool			 m_visible = false;
		bool			 m_openRequest = false;
		ESettingsSection m_activeSection = ESettingsSection::PostProcessing;
	};
}
