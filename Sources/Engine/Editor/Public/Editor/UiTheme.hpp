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

#include <cstdint>
#include <imgui.h>
#include <string>

namespace BetterThanNothing::UiTheme
{
	// ---------------------------------------------------------------------------
	// Palette — "Obsidian & Portal Cyan"
	// ---------------------------------------------------------------------------

	struct Palette
	{
		// Backgrounds
		ImVec4 BgBase;	   // #0E1219 — dark navy, app background
		ImVec4 BgSurface;  // #161C26 — slightly lighter navy, cards / panels
		ImVec4 BgElevated; // #1E2735 — frames, buttons, inputs
		ImVec4 BgHover;	   // #283446 — hover state
		ImVec4 BgActive;   // #324157 — active / pressed state

		// Accent
		ImVec4 Accent;		 // #38BDF8 — portal cyan, primary accent
		ImVec4 AccentHover;	 // #5AC8FA
		ImVec4 AccentActive; // #0EA5E9

		// Semantic
		ImVec4 Amber;		// #F59E0B
		ImVec4 AmberSoft;	// 16% alpha variant
		ImVec4 Success;		// #22C55E
		ImVec4 SuccessSoft; // 16% alpha variant
		ImVec4 Danger;		// #EF4444
		ImVec4 DangerSoft;	// 16% alpha variant

		// Text
		ImVec4 TextPrimary;	  // #F1F5F9
		ImVec4 TextSecondary; // #94A3B8
		ImVec4 TextMuted;	  // #64748B

		// Border
		ImVec4 Border; // subtle 1px border color
	};

	[[nodiscard]] const Palette& GetPalette();

	// ---------------------------------------------------------------------------
	// Fonts
	// ---------------------------------------------------------------------------

	struct ThemeFonts
	{
		ImFont* Body = nullptr;	   // 15.5px — default UI text
		ImFont* Heading = nullptr; // 19px   — section titles
		ImFont* Small = nullptr;   // 13px   — captions, labels
		ImFont* Mono = nullptr;	   // 14px   — code, metrics
	};

	[[nodiscard]] const ThemeFonts& GetFonts();

	// ---------------------------------------------------------------------------
	// Theme application
	// ---------------------------------------------------------------------------

	// Applies the full "Obsidian & Portal Cyan" style to the current ImGui context.
	// Call once after ImGui::CreateContext().
	// dpiScale is clamped to [1.0, 2.5].
	void ApplyTheme(float dpiScale = 1.0f);

	// Loads the theme fonts into the ImGui font atlas.
	// Must be called before the backend creates its font texture
	// (i.e. after ApplyTheme, before the first NewFrame).
	void LoadFonts(float dpiScale = 1.0f);

	// ---------------------------------------------------------------------------
	// Custom widgets
	// ---------------------------------------------------------------------------

	// Pill-shaped toggle switch. Returns true when the value changed.
	bool ToggleSwitch(const char* label, bool* value);

	// Cyan call-to-action button.
	bool PrimaryButton(const char* label, const ImVec2& size = ImVec2(0, 0));

	// Elevated dark button.
	bool SecondaryButton(const char* label, const ImVec2& size = ImVec2(0, 0));

	// Red ghost button (transparent bg, red text/border).
	bool DangerGhostButton(const char* label, const ImVec2& size = ImVec2(0, 0));

	// Small status pill with colored background.
	void Badge(const char* label, const ImVec4& color);

	// Badge with automatic green/amber/red color based on thresholds.
	void BadgeAuto(const char* label, float value, float goodThreshold, float warnThreshold, bool higherIsBetter = true);

	// KPI card with a left accent bar, big value and small label.
	void MetricCard(const char* label, const char* value, const ImVec4& accentColor, const ImVec2& size = ImVec2(0, 0));

	// Sharp dark progress bar with cyan gradient fill and percentage label.
	void ModernProgressBar(float fraction, const ImVec2& size = ImVec2(-1, 0), const char* overlay = nullptr);

	// Small muted uppercase label followed by a 1px hairline separator.
	void SectionHeader(const char* label);

	// Bordered BgSurface child card. Always call EndCard() after BeginCard().
	bool BeginCard(const char* id, const ImVec2& size = ImVec2(0, 0));
	void EndCard();

	// Red-tinted alert card with a title, message and optional collapsible
	// monospace detail section (e.g. a stack trace).
	void ErrorBanner(const char* title, const char* message, const char* details = nullptr);

	// Draws a 2px gradient accent line along the top edge of the current window.
	void DrawWindowTopAccent();

	// ---------------------------------------------------------------------------
	// Entity hierarchy icons (vector, DPI-aware)
	// ---------------------------------------------------------------------------

	enum class EntityIcon : uint8_t
	{
		Camera,
		DirectionalLight,
		PointLight,
		SpotLight,
		Wind,
		WaterSystem,
		TerrainChunk,
		GrassChunk,
		WaterChunk,
		Mesh,
		Folder,
		Entity,
	};

	void DrawEntityIcon(ImDrawList* drawList, const ImVec2& pos, float size, EntityIcon icon, const ImVec4& color);

	// ---------------------------------------------------------------------------
	// Two-column layout helpers (label left, control right)
	// ---------------------------------------------------------------------------

	// Renders a label on the left column and a toggle switch on the right.
	bool LabelToggle(const char* label, bool* value, float labelWidth = 180.0f);

	// Renders a label on the left column and a slider on the right.
	bool LabelSliderFloat(const char* label, float* value, float min, float max, const char* format = "%.2f", float labelWidth = 180.0f, ImGuiSliderFlags flags = 0);
	bool LabelSliderInt(const char* label, int* value, int min, int max, const char* format = "%d", float labelWidth = 180.0f, ImGuiSliderFlags flags = 0);

	// Renders a label on the left column and a combo box on the right.
	bool LabelCombo(const char* label, int* currentItem, const char* const items[], int itemsCount, float labelWidth = 180.0f);

	// Renders a label on the left column and a drag float on the right.
	bool LabelDragFloat(const char* label, float* value, float speed = 1.0f, float min = 0.0f, float max = 0.0f, const char* format = "%.2f", float labelWidth = 180.0f);
}
