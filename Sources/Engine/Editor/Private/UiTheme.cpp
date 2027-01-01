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

#include <Editor/UiTheme.hpp>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>

#if defined(__APPLE__)
#include <TargetConditionals.h>
#endif

namespace BetterThanNothing::UiTheme
{
	namespace
	{
		inline ImVec4 HexToImVec4(const char* hex, const float alpha = 1.0f)
		{
			// Parse "RRGGBB" hex string without sscanf
			auto hexDigit = [](const char c) -> uint32_t {
				if (c >= '0' && c <= '9')
					return static_cast<uint32_t>(c - '0');
				if (c >= 'a' && c <= 'f')
					return static_cast<uint32_t>(c - 'a' + 10);
				if (c >= 'A' && c <= 'F')
					return static_cast<uint32_t>(c - 'A' + 10);
				return 0;
			};
			const uint32_t r = (hexDigit(hex[0]) << 4) | hexDigit(hex[1]);
			const uint32_t g = (hexDigit(hex[2]) << 4) | hexDigit(hex[3]);
			const uint32_t b = (hexDigit(hex[4]) << 4) | hexDigit(hex[5]);
			return ImVec4(r / 255.0f, g / 255.0f, b / 255.0f, alpha);
		}

		constexpr ImU32 ImVec4ToU32(const ImVec4& v)
		{
			return IM_COL32(static_cast<int>(v.x * 255.0f), static_cast<int>(v.y * 255.0f), static_cast<int>(v.z * 255.0f), static_cast<int>(v.w * 255.0f));
		}

		Palette g_palette = {
			// Backgrounds
			HexToImVec4("0E1219"), // BgBase
			HexToImVec4("161C26"), // BgSurface
			HexToImVec4("1E2735"), // BgElevated
			HexToImVec4("283446"), // BgHover
			HexToImVec4("324157"), // BgActive
			// Accent
			HexToImVec4("38BDF8"), // Accent
			HexToImVec4("5AC8FA"), // AccentHover
			HexToImVec4("0EA5E9"), // AccentActive
			// Semantic
			HexToImVec4("F59E0B"),		  // Amber
			HexToImVec4("F59E0B", 0.16f), // AmberSoft
			HexToImVec4("22C55E"),		  // Success
			HexToImVec4("22C55E", 0.16f), // SuccessSoft
			HexToImVec4("EF4444"),		  // Danger
			HexToImVec4("EF4444", 0.16f), // DangerSoft
			// Text
			HexToImVec4("F1F5F9"), // TextPrimary
			HexToImVec4("94A3B8"), // TextSecondary
			HexToImVec4("64748B"), // TextMuted
			// Border
			HexToImVec4("283446"), // Border
		};

		ThemeFonts g_fonts{};

		float ClampDpiScale(const float scale)
		{
			return std::clamp(scale, 1.0f, 2.5f);
		}

		// Attempts to load the first available font from a list of candidate
		// file paths. Returns nullptr if none are found.
		// NOTE: ImGui's AddFontFromFileTTF asserts (instead of returning
		// nullptr) when the file does not exist, so we must check file
		// existence ourselves before calling it.
		ImFont* LoadFirstAvailableFont(ImGuiIO& io, const char* const* candidates, const int count, const float sizePixels, const ImFontConfig& config)
		{
			for (int i = 0; i < count; ++i)
			{
				// Check file existence first — AddFontFromFileTTF asserts on missing files
				if (FILE* f = std::fopen(candidates[i], "rb"))
				{
					std::fclose(f);
					if (ImFont* font = io.Fonts->AddFontFromFileTTF(candidates[i], sizePixels, &config))
						return font;
				}
			}
			return nullptr;
		}
	}

	const Palette& GetPalette()
	{
		return g_palette;
	}

	const ThemeFonts& GetFonts()
	{
		return g_fonts;
	}

	void ApplyTheme(const float dpiScale)
	{
		const float	   scale = ClampDpiScale(dpiScale);
		const Palette& p = g_palette;

		ImGuiStyle& style = ImGui::GetStyle();
		ImVec4*		colors = style.Colors;

		// --- Text ---
		colors[ImGuiCol_Text] = p.TextPrimary;
		colors[ImGuiCol_TextDisabled] = p.TextMuted;
		colors[ImGuiCol_TextSelectedBg] = ImVec4(p.Accent.x, p.Accent.y, p.Accent.z, 0.35f);

		// --- Windows ---
		colors[ImGuiCol_WindowBg] = p.BgBase;
		colors[ImGuiCol_ChildBg] = ImVec4(0.0f, 0.0f, 0.0f, 0.0f);
		colors[ImGuiCol_PopupBg] = p.BgSurface;
		colors[ImGuiCol_Border] = p.Border;
		colors[ImGuiCol_BorderShadow] = ImVec4(0.0f, 0.0f, 0.0f, 0.0f);

		// --- Frames ---
		colors[ImGuiCol_FrameBg] = p.BgElevated;
		colors[ImGuiCol_FrameBgHovered] = p.BgHover;
		colors[ImGuiCol_FrameBgActive] = p.BgActive;

		// --- Title bar ---
		colors[ImGuiCol_TitleBg] = p.BgBase;
		colors[ImGuiCol_TitleBgActive] = p.BgSurface;
		colors[ImGuiCol_TitleBgCollapsed] = p.BgBase;

		// --- Menu bar ---
		colors[ImGuiCol_MenuBarBg] = p.BgSurface;

		// --- Scrollbar ---
		colors[ImGuiCol_ScrollbarBg] = p.BgBase;
		colors[ImGuiCol_ScrollbarGrab] = p.BgElevated;
		colors[ImGuiCol_ScrollbarGrabHovered] = p.BgHover;
		colors[ImGuiCol_ScrollbarGrabActive] = p.BgActive;

		// --- Check / radio ---
		colors[ImGuiCol_CheckMark] = p.Accent;

		// --- Slider ---
		colors[ImGuiCol_SliderGrab] = p.Accent;
		colors[ImGuiCol_SliderGrabActive] = p.AccentActive;

		// --- Buttons ---
		colors[ImGuiCol_Button] = p.BgElevated;
		colors[ImGuiCol_ButtonHovered] = p.BgHover;
		colors[ImGuiCol_ButtonActive] = p.BgActive;

		// --- Headers (collapsing, tree, menu) ---
		colors[ImGuiCol_Header] = p.BgElevated;
		colors[ImGuiCol_HeaderHovered] = p.BgHover;
		colors[ImGuiCol_HeaderActive] = p.BgActive;

		// --- Separator ---
		colors[ImGuiCol_Separator] = p.Border;
		colors[ImGuiCol_SeparatorHovered] = p.Accent;
		colors[ImGuiCol_SeparatorActive] = p.AccentActive;

		// --- Resize grip ---
		colors[ImGuiCol_ResizeGrip] = ImVec4(p.Accent.x, p.Accent.y, p.Accent.z, 0.25f);
		colors[ImGuiCol_ResizeGripHovered] = ImVec4(p.Accent.x, p.Accent.y, p.Accent.z, 0.60f);
		colors[ImGuiCol_ResizeGripActive] = p.Accent;

		// --- Tabs ---
		colors[ImGuiCol_Tab] = p.BgSurface;
		colors[ImGuiCol_TabHovered] = p.BgHover;
		colors[ImGuiCol_TabSelected] = p.BgElevated;
		colors[ImGuiCol_TabDimmed] = p.BgSurface;
		colors[ImGuiCol_TabDimmedSelected] = p.BgElevated;
		colors[ImGuiCol_TabSelectedOverline] = p.Accent;
		colors[ImGuiCol_TabDimmedSelectedOverline] = ImVec4(p.Accent.x, p.Accent.y, p.Accent.z, 0.50f);

		// --- Docking ---
		colors[ImGuiCol_DockingPreview] = ImVec4(p.Accent.x, p.Accent.y, p.Accent.z, 0.40f);
		colors[ImGuiCol_DockingEmptyBg] = p.BgBase;

		// --- Tables ---
		colors[ImGuiCol_TableHeaderBg] = p.BgSurface;
		colors[ImGuiCol_TableBorderStrong] = p.Border;
		colors[ImGuiCol_TableBorderLight] = ImVec4(p.Border.x, p.Border.y, p.Border.z, 0.50f);
		colors[ImGuiCol_TableRowBg] = ImVec4(0.0f, 0.0f, 0.0f, 0.0f);
		colors[ImGuiCol_TableRowBgAlt] = ImVec4(p.BgSurface.x, p.BgSurface.y, p.BgSurface.z, 0.50f);

		// --- Plots ---
		colors[ImGuiCol_PlotLines] = p.Accent;
		colors[ImGuiCol_PlotLinesHovered] = p.AccentHover;
		colors[ImGuiCol_PlotHistogram] = p.Accent;
		colors[ImGuiCol_PlotHistogramHovered] = p.AccentHover;

		// --- Misc ---
		colors[ImGuiCol_DragDropTarget] = p.Accent;
		colors[ImGuiCol_NavCursor] = p.Accent;
		colors[ImGuiCol_NavWindowingHighlight] = ImVec4(p.Accent.x, p.Accent.y, p.Accent.z, 0.70f);
		colors[ImGuiCol_NavWindowingDimBg] = ImVec4(p.BgBase.x, p.BgBase.y, p.BgBase.z, 0.80f);
		colors[ImGuiCol_ModalWindowDimBg] = ImVec4(p.BgBase.x, p.BgBase.y, p.BgBase.z, 0.80f);

		// --- Style: zero rounding everywhere (sharp corners) ---
		style.WindowRounding = 0.0f;
		style.ChildRounding = 0.0f;
		style.FrameRounding = 0.0f;
		style.PopupRounding = 0.0f;
		style.ScrollbarRounding = 0.0f;
		style.GrabRounding = 0.0f;
		style.TabRounding = 0.0f;
		style.TabBarOverlineSize = 2.0f;

		// --- Style: 1px borders ---
		style.WindowBorderSize = 1.0f;
		style.ChildBorderSize = 1.0f;
		style.PopupBorderSize = 1.0f;
		style.FrameBorderSize = 1.0f;
		style.TabBorderSize = 0.0f;

		// --- Style: generous spacing ---
		style.WindowPadding = ImVec2(16.0f, 14.0f);
		style.FramePadding = ImVec2(8.0f, 4.0f);
		style.ItemSpacing = ImVec2(10.0f, 6.0f);
		style.ItemInnerSpacing = ImVec2(8.0f, 6.0f);
		style.IndentSpacing = 20.0f;
		style.ScrollbarSize = 10.0f;
		style.GrabMinSize = 8.0f;

		// --- Style: window appearance ---
		style.WindowMenuButtonPosition = ImGuiDir_None;
		style.WindowTitleAlign = ImVec2(0.0f, 0.5f);
		style.WindowMinSize = ImVec2(160.0f, 60.0f);

		// --- Style: anti-aliasing ---
		style.AntiAliasedLines = true;
		style.AntiAliasedLinesUseTex = true;
		style.AntiAliasedFill = true;

		// --- DPI scaling ---
		if (scale > 1.0f)
			style.ScaleAllSizes(scale);
	}

	void LoadFonts(const float dpiScale)
	{
		const float scale = ClampDpiScale(dpiScale);
		ImGuiIO&	io = ImGui::GetIO();
		io.Fonts->Clear();

		const float bodySize = 15.5f * scale;
		const float headingSize = 19.0f * scale;
		const float smallSize = 13.0f * scale;
		const float monoSize = 14.0f * scale;

		// Per-OS font fallback chains
#if defined(_WIN32)
		static const char* kBodyCandidates[] = {
			"C:\\Windows\\Fonts\\segoeui.ttf",
			"C:\\Windows\\Fonts\\arial.ttf",
		};
		static const char* kMonoCandidates[] = {
			"C:\\Windows\\Fonts\\consola.ttf",
			"C:\\Windows\\Fonts\\cour.ttf",
		};
#elif defined(__APPLE__)
		static const char* kBodyCandidates[] = {
			"/System/Library/Fonts/SFNS.ttf",
			"/System/Library/Fonts/Helvetica.ttc",
			"/Library/Fonts/Arial.ttf",
		};
		static const char* kMonoCandidates[] = {
			"/System/Library/Fonts/Menlo.ttc",
			"/System/Library/Fonts/Monaco.ttf",
			"/Library/Fonts/Courier New.ttf",
		};
#else
		// Linux: Inter -> Noto Sans -> DejaVu -> Liberation
		static const char* kBodyCandidates[] = {
			"/usr/share/fonts/Inter/Inter-Regular.ttf",
			"/usr/share/fonts/opentype/inter/Inter-Regular.otf",
			"/usr/share/fonts/truetype/inter-vf/Inter.var.ttf",
			"/usr/share/fonts/noto/NotoSans-Regular.ttf",
			"/usr/share/fonts/truetype/noto/NotoSans-Regular.ttf",
			"/usr/share/fonts/TTF/NotoSans-Regular.ttf",
			"/usr/share/fonts/TTF/DejaVuSans.ttf",
			"/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf",
			"/usr/share/fonts/liberation/LiberationSans-Regular.ttf",
			"/usr/share/fonts/truetype/liberation/LiberationSans-Regular.ttf",
			"/usr/share/fonts/TTF/LiberationSans-Regular.ttf",
			"/usr/share/fonts/TTF/OpenSans-Regular.ttf",
			"/usr/share/fonts/truetype/open-sans/OpenSans-Regular.ttf",
		};
		static const char* kMonoCandidates[] = {
			"/usr/share/fonts/truetype/jetbrains-mono/JetBrainsMono-Regular.ttf",
			"/usr/share/fonts/TTF/JetBrainsMono-Regular.ttf",
			"/usr/share/fonts/noto/NotoSansMono-Regular.ttf",
			"/usr/share/fonts/truetype/noto/NotoSansMono-Regular.ttf",
			"/usr/share/fonts/TTF/DejaVuSansMono.ttf",
			"/usr/share/fonts/truetype/dejavu/DejaVuSansMono.ttf",
			"/usr/share/fonts/liberation/LiberationMono-Regular.ttf",
			"/usr/share/fonts/truetype/liberation/LiberationMono-Regular.ttf",
			"/usr/share/fonts/TTF/LiberationMono-Regular.ttf",
			"/usr/share/fonts/TTF/Hack-Regular.ttf",
			"/usr/share/fonts/truetype/hack/Hack-Regular.ttf",
		};
#endif

		ImFontConfig config;
		config.OversampleH = 2;
		config.OversampleV = 2;

		// Body font (also becomes the default)
		g_fonts.Body = LoadFirstAvailableFont(io, kBodyCandidates, IM_ARRAYSIZE(kBodyCandidates), bodySize, config);
		if (!g_fonts.Body)
		{
			// Last resort: embed the default vector font
			config.SizePixels = bodySize;
			g_fonts.Body = io.Fonts->AddFontDefault(&config);
			io.FontDefault = g_fonts.Body;
		}
		else
		{
			io.FontDefault = g_fonts.Body;
		}

		// Heading font (same family, larger size)
		g_fonts.Heading = LoadFirstAvailableFont(io, kBodyCandidates, IM_ARRAYSIZE(kBodyCandidates), headingSize, config);
		if (!g_fonts.Heading)
			g_fonts.Heading = g_fonts.Body;

		// Small font (same family, smaller size)
		g_fonts.Small = LoadFirstAvailableFont(io, kBodyCandidates, IM_ARRAYSIZE(kBodyCandidates), smallSize, config);
		if (!g_fonts.Small)
			g_fonts.Small = g_fonts.Body;

		// Mono font
		g_fonts.Mono = LoadFirstAvailableFont(io, kMonoCandidates, IM_ARRAYSIZE(kMonoCandidates), monoSize, config);
		if (!g_fonts.Mono)
			g_fonts.Mono = g_fonts.Body;
	}

	// ---------------------------------------------------------------------------
	// Custom widgets
	// ---------------------------------------------------------------------------

	bool ToggleSwitch(const char* label, bool* value)
	{
		if (!value)
			return false;

		const Palette& p = g_palette;
		ImDrawList*	   drawList = ImGui::GetWindowDrawList();

		const float height = ImGui::GetFrameHeight() * 0.85f;
		const float width = height * 1.7f;
		const float radius = height * 0.5f;

		// PushID ensures each toggle has a unique ID. We use the value
		// pointer as the ID seed — it's unique per bound variable even
		// when multiple toggles share the same label.
		ImGui::PushID(value);
		ImGui::BeginGroup();

		const ImVec2 cursorPos = ImGui::GetCursorScreenPos();
		const ImVec2 toggleMin = cursorPos;
		const ImVec2 toggleMax = ImVec2(cursorPos.x + width, cursorPos.y + height);

		// Invisible button for interaction
		ImGui::InvisibleButton("##toggle", ImVec2(width, height));
		const bool hovered = ImGui::IsItemHovered();
		const bool clicked = ImGui::IsItemClicked();

		if (clicked)
			*value = !*value;

		const bool changed = clicked;

		// Track
		const ImU32 trackColor = *value ? (hovered ? ImVec4ToU32(p.AccentHover) : ImVec4ToU32(p.Accent)) : (hovered ? ImVec4ToU32(p.BgHover) : ImVec4ToU32(p.BgElevated));
		drawList->AddRectFilled(toggleMin, toggleMax, trackColor, radius);

		// Border
		const ImU32 borderColor = *value ? ImVec4ToU32(p.Accent) : ImVec4ToU32(p.Border);
		drawList->AddRect(toggleMin, toggleMax, borderColor, radius, 0, 1.0f);

		// Knob
		const float	 knobRadius = (height - 4.0f) * 0.5f;
		const float	 knobX = *value ? toggleMax.x - height * 0.5f : toggleMin.x + height * 0.5f;
		const ImVec2 knobCenter = ImVec2(knobX, cursorPos.y + height * 0.5f);
		drawList->AddCircleFilled(knobCenter, knobRadius, IM_COL32(255, 255, 255, 255));

		// Label
		if (label && label[0] != '#')
		{
			ImGui::SameLine();
			ImGui::TextUnformatted(label);
		}

		ImGui::EndGroup();
		ImGui::PopID();
		return changed;
	}

	bool PrimaryButton(const char* label, const ImVec2& size)
	{
		const Palette& p = g_palette;
		ImGui::PushStyleColor(ImGuiCol_Button, p.Accent);
		ImGui::PushStyleColor(ImGuiCol_ButtonHovered, p.AccentHover);
		ImGui::PushStyleColor(ImGuiCol_ButtonActive, p.AccentActive);
		ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.02f, 0.05f, 0.10f, 1.0f));
		const bool clicked = ImGui::Button(label, size);
		ImGui::PopStyleColor(4);
		return clicked;
	}

	bool SecondaryButton(const char* label, const ImVec2& size)
	{
		const Palette& p = g_palette;
		ImGui::PushStyleColor(ImGuiCol_Button, p.BgElevated);
		ImGui::PushStyleColor(ImGuiCol_ButtonHovered, p.BgHover);
		ImGui::PushStyleColor(ImGuiCol_ButtonActive, p.BgActive);
		ImGui::PushStyleColor(ImGuiCol_Border, p.Border);
		const bool clicked = ImGui::Button(label, size);
		ImGui::PopStyleColor(4);
		return clicked;
	}

	bool DangerGhostButton(const char* label, const ImVec2& size)
	{
		const Palette& p = g_palette;
		ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.0f, 0.0f, 0.0f, 0.0f));
		ImGui::PushStyleColor(ImGuiCol_ButtonHovered, p.DangerSoft);
		ImGui::PushStyleColor(ImGuiCol_ButtonActive, ImVec4(p.Danger.x, p.Danger.y, p.Danger.z, 0.30f));
		ImGui::PushStyleColor(ImGuiCol_Text, p.Danger);
		ImGui::PushStyleColor(ImGuiCol_Border, p.Danger);
		ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 1.0f);
		const bool clicked = ImGui::Button(label, size);
		ImGui::PopStyleVar(1);
		ImGui::PopStyleColor(5);
		return clicked;
	}

	void Badge(const char* label, const ImVec4& color)
	{
		const Palette& p = g_palette;
		ImDrawList*	   drawList = ImGui::GetWindowDrawList();
		const ImVec2   textSize = ImGui::CalcTextSize(label);
		const float	   paddingX = 8.0f;
		const float	   paddingY = 3.0f;
		const ImVec2   badgeSize = ImVec2(textSize.x + paddingX * 2.0f, textSize.y + paddingY * 2.0f);

		const ImVec2 pos = ImGui::GetCursorScreenPos();
		const ImVec2 badgeMax = ImVec2(pos.x + badgeSize.x, pos.y + badgeSize.y);

		// Soft background
		const ImVec4 bgColor = ImVec4(color.x, color.y, color.z, 0.16f);
		drawList->AddRectFilled(pos, badgeMax, ImVec4ToU32(bgColor), 3.0f);

		// Text
		drawList->AddText(ImVec2(pos.x + paddingX, pos.y + paddingY), ImVec4ToU32(color), label);

		// Advance cursor
		ImGui::Dummy(badgeSize);
		(void)p;
	}

	void BadgeAuto(const char* label, const float value, const float goodThreshold, const float warnThreshold, const bool higherIsBetter)
	{
		const Palette& p = g_palette;
		ImVec4		   color;
		if (higherIsBetter)
		{
			if (value >= goodThreshold)
				color = p.Success;
			else if (value >= warnThreshold)
				color = p.Amber;
			else
				color = p.Danger;
		}
		else
		{
			if (value <= goodThreshold)
				color = p.Success;
			else if (value <= warnThreshold)
				color = p.Amber;
			else
				color = p.Danger;
		}
		Badge(label, color);
	}

	void MetricCard(const char* label, const char* value, const ImVec4& accentColor, const ImVec2& size)
	{
		const Palette& p = g_palette;
		ImDrawList*	   drawList = ImGui::GetWindowDrawList();

		const ImVec2 cardSize = ImVec2(size.x > 0.0f ? size.x : 140.0f, size.y > 0.0f ? size.y : 64.0f);

		const ImVec2 pos = ImGui::GetCursorScreenPos();
		const ImVec2 cardMax = ImVec2(pos.x + cardSize.x, pos.y + cardSize.y);

		// Card background
		drawList->AddRectFilled(pos, cardMax, ImVec4ToU32(p.BgSurface), 0.0f);
		drawList->AddRect(pos, cardMax, ImVec4ToU32(p.Border), 0.0f, 0, 1.0f);

		// Left accent bar (3px)
		drawList->AddRectFilled(pos, ImVec2(pos.x + 3.0f, cardMax.y), ImVec4ToU32(accentColor));

		// Value (large, heading font)
		const ThemeFonts& fonts = g_fonts;
		if (fonts.Heading)
			ImGui::PushFont(fonts.Heading);
		const ImVec2 valueSize = ImGui::CalcTextSize(value);
		drawList->AddText(ImVec2(pos.x + 12.0f, pos.y + (cardSize.y - valueSize.y) * 0.5f - 6.0f), ImVec4ToU32(p.TextPrimary), value);
		if (fonts.Heading)
			ImGui::PopFont();

		// Label (small, muted)
		if (fonts.Small)
			ImGui::PushFont(fonts.Small);
		drawList->AddText(ImVec2(pos.x + 12.0f, pos.y + cardSize.y - 18.0f), ImVec4ToU32(p.TextMuted), label);
		if (fonts.Small)
			ImGui::PopFont();

		ImGui::Dummy(cardSize);
	}

	void ModernProgressBar(const float fraction, const ImVec2& size, const char* overlay)
	{
		const Palette& p = g_palette;
		ImDrawList*	   drawList = ImGui::GetWindowDrawList();

		const ImVec2 pos = ImGui::GetCursorScreenPos();
		const ImVec2 barSize = ImVec2(size.x < 0.0f ? ImGui::GetContentRegionAvail().x : size.x, size.y > 0.0f ? size.y : ImGui::GetFrameHeight());
		const ImVec2 barMax = ImVec2(pos.x + barSize.x, pos.y + barSize.y);

		// Track
		drawList->AddRectFilled(pos, barMax, ImVec4ToU32(p.BgElevated));
		drawList->AddRect(pos, barMax, ImVec4ToU32(p.Border), 0.0f, 0, 1.0f);

		// Fill with subtle gradient
		const float clampedFraction = std::clamp(fraction, 0.0f, 1.0f);
		if (clampedFraction > 0.0f)
		{
			const ImVec2 fillMax = ImVec2(pos.x + barSize.x * clampedFraction, barMax.y);
			drawList->AddRectFilledMultiColor(pos, fillMax, ImVec4ToU32(p.AccentActive), ImVec4ToU32(p.Accent), ImVec4ToU32(p.AccentHover), ImVec4ToU32(p.Accent));
		}

		// Percentage label
		char defaultOverlay[16];
		if (!overlay)
		{
			std::snprintf(defaultOverlay, sizeof(defaultOverlay), "%.0f%%", clampedFraction * 100.0f);
			overlay = defaultOverlay;
		}

		const ImVec2 textSize = ImGui::CalcTextSize(overlay);
		drawList->AddText(ImVec2(pos.x + (barSize.x - textSize.x) * 0.5f, pos.y + (barSize.y - textSize.y) * 0.5f), ImVec4ToU32(p.TextPrimary), overlay);

		ImGui::Dummy(barSize);
	}

	void SectionHeader(const char* label)
	{
		const Palette&	  p = g_palette;
		const ThemeFonts& fonts = g_fonts;

		if (fonts.Small)
			ImGui::PushFont(fonts.Small);

		ImGui::PushStyleColor(ImGuiCol_Text, p.TextMuted);
		ImGui::TextUnformatted(label);
		ImGui::PopStyleColor();

		if (fonts.Small)
			ImGui::PopFont();

		// 1px hairline
		const ImVec2 pos = ImGui::GetCursorScreenPos();
		const float	 width = ImGui::GetContentRegionAvail().x;
		ImGui::GetWindowDrawList()->AddLine(pos, ImVec2(pos.x + width, pos.y), ImVec4ToU32(p.Border), 1.0f);
		ImGui::Dummy(ImVec2(width, 4.0f));
	}

	bool BeginCard(const char* id, const ImVec2& size)
	{
		const Palette& p = g_palette;
		ImGui::PushStyleColor(ImGuiCol_ChildBg, p.BgSurface);
		ImGui::PushStyleColor(ImGuiCol_Border, p.Border);
		ImGui::PushStyleVar(ImGuiStyleVar_ChildBorderSize, 1.0f);
		ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(12.0f, 10.0f));
		const bool visible = ImGui::BeginChild(id, size, ImGuiChildFlags_Borders);
		// Note: style colors/vars are popped in EndCard()
		return visible;
	}

	void EndCard()
	{
		ImGui::EndChild();
		ImGui::PopStyleVar(2);
		ImGui::PopStyleColor(2);
	}

	void ErrorBanner(const char* title, const char* message, const char* details)
	{
		const Palette& p = g_palette;
		ImDrawList*	   drawList = ImGui::GetWindowDrawList();

		// Split draw channels so the background renders behind the content
		drawList->ChannelsSplit(2);
		drawList->ChannelsSetCurrent(1); // Content channel (foreground)

		ImGui::BeginGroup();

		const ImVec2 groupPos = ImGui::GetCursorScreenPos();

		// Title row with danger icon
		ImGui::PushStyleColor(ImGuiCol_Text, p.Danger);
		ImGui::TextUnformatted(title);
		ImGui::PopStyleColor();

		// Message
		ImGui::PushStyleColor(ImGuiCol_Text, p.TextSecondary);
		ImGui::TextWrapped("%s", message);
		ImGui::PopStyleColor();

		// Collapsible details (monospace)
		if (details && details[0] != '\0')
		{
			if (ImGui::TreeNodeEx("Details", ImGuiTreeNodeFlags_SpanAvailWidth))
			{
				if (g_fonts.Mono)
					ImGui::PushFont(g_fonts.Mono);
				ImGui::PushStyleColor(ImGuiCol_Text, p.TextMuted);
				ImGui::TextUnformatted(details);
				ImGui::PopStyleColor();
				if (g_fonts.Mono)
					ImGui::PopFont();
				ImGui::TreePop();
			}
		}

		ImGui::EndGroup();

		// Draw the red-tinted background on the background channel (behind content)
		drawList->ChannelsSetCurrent(0);
		const ImVec2 groupSize = ImGui::GetItemRectSize();
		const ImVec2 bgMin = ImVec2(groupPos.x - 8.0f, groupPos.y - 6.0f);
		const ImVec2 bgMax = ImVec2(groupPos.x + groupSize.x + 8.0f, groupPos.y + groupSize.y + 6.0f);
		drawList->AddRectFilled(bgMin, bgMax, ImVec4ToU32(p.DangerSoft));
		drawList->AddRect(bgMin, bgMax, ImVec4ToU32(p.Danger), 0.0f, 0, 1.0f);

		drawList->ChannelsMerge();
	}

	void DrawWindowTopAccent()
	{
		const Palette& p = g_palette;
		ImDrawList*	   drawList = ImGui::GetWindowDrawList();
		const ImVec2   winPos = ImGui::GetWindowPos();
		const ImVec2   winSize = ImGui::GetWindowSize();

		drawList->AddRectFilledMultiColor(ImVec2(winPos.x, winPos.y), ImVec2(winPos.x + winSize.x, winPos.y + 2.0f), ImVec4ToU32(p.AccentActive), ImVec4ToU32(p.Accent), ImVec4ToU32(p.Accent), ImVec4ToU32(p.AccentActive));
	}

	void DrawEntityIcon(ImDrawList* drawList, const ImVec2& pos, const float size, const EntityIcon icon, const ImVec4& color)
	{
		if (!drawList || size <= 0.0f)
			return;

		auto pt = [&](const float u, const float v) -> ImVec2 { return ImVec2(pos.x + u * size, pos.y + v * size); };

		const ImU32 col = ImVec4ToU32(color);
		const ImU32 colSoft = ImVec4ToU32(ImVec4(color.x, color.y, color.z, color.w * 0.28f));
		const ImU32 colMid = ImVec4ToU32(ImVec4(color.x, color.y, color.z, color.w * 0.50f));
		const float stroke = std::max(1.2f, size * 0.085f);

		switch (icon)
		{
			case EntityIcon::Camera:
				drawList->AddRectFilled(pt(0.08f, 0.28f), pt(0.64f, 0.76f), col, size * 0.12f);
				drawList->AddRectFilled(pt(0.18f, 0.18f), pt(0.46f, 0.28f), col, size * 0.04f);
				drawList->AddQuadFilled(pt(0.64f, 0.42f), pt(0.94f, 0.26f), pt(0.94f, 0.76f), pt(0.64f, 0.60f), col);
				break;

			case EntityIcon::DirectionalLight:
			{
				const ImVec2 center = pt(0.50f, 0.50f);
				drawList->AddCircleFilled(center, size * 0.21f, col, 16);
				constexpr float kPi = 3.14159265359f;
				for (int k = 0; k < 8; ++k)
				{
					const float angle = static_cast<float>(k) * (kPi * 0.25f);
					const float dx = std::cos(angle);
					const float dy = std::sin(angle);
					const ImVec2 p0(center.x + dx * size * 0.31f, center.y + dy * size * 0.31f);
					const ImVec2 p1(center.x + dx * size * 0.46f, center.y + dy * size * 0.46f);
					drawList->AddLine(p0, p1, col, stroke);
				}
				break;
			}

			case EntityIcon::PointLight:
				drawList->AddCircleFilled(pt(0.50f, 0.36f), size * 0.25f, col, 16);
				drawList->AddQuadFilled(pt(0.36f, 0.55f), pt(0.64f, 0.55f), pt(0.59f, 0.71f), pt(0.41f, 0.71f), col);
				drawList->AddLine(pt(0.38f, 0.80f), pt(0.62f, 0.80f), col, stroke);
				drawList->AddLine(pt(0.42f, 0.90f), pt(0.58f, 0.90f), col, stroke);
				break;

			case EntityIcon::SpotLight:
				drawList->AddQuadFilled(pt(0.10f, 0.26f), pt(0.26f, 0.10f), pt(0.44f, 0.28f), pt(0.28f, 0.44f), col);
				drawList->AddQuadFilled(pt(0.30f, 0.42f), pt(0.42f, 0.30f), pt(0.92f, 0.56f), pt(0.56f, 0.92f), colSoft);
				drawList->AddLine(pt(0.30f, 0.42f), pt(0.56f, 0.92f), col, stroke);
				drawList->AddLine(pt(0.42f, 0.30f), pt(0.92f, 0.56f), col, stroke);
				drawList->AddLine(pt(0.56f, 0.92f), pt(0.92f, 0.56f), col, stroke);
				break;

			case EntityIcon::Wind:
				drawList->AddBezierCubic(pt(0.10f, 0.26f), pt(0.34f, 0.14f), pt(0.56f, 0.38f), pt(0.78f, 0.24f), col, stroke);
				drawList->AddBezierCubic(pt(0.06f, 0.52f), pt(0.34f, 0.38f), pt(0.64f, 0.66f), pt(0.94f, 0.48f), col, stroke);
				drawList->AddBezierCubic(pt(0.16f, 0.78f), pt(0.40f, 0.68f), pt(0.60f, 0.88f), pt(0.80f, 0.74f), col, stroke);
				break;

			case EntityIcon::WaterSystem:
				drawList->AddCircleFilled(pt(0.50f, 0.63f), size * 0.28f, col, 16);
				drawList->AddTriangleFilled(pt(0.50f, 0.08f), pt(0.23f, 0.54f), pt(0.77f, 0.54f), col);
				break;

			case EntityIcon::TerrainChunk:
				drawList->AddTriangleFilled(pt(0.44f, 0.86f), pt(0.72f, 0.36f), pt(0.96f, 0.86f), colSoft);
				drawList->AddTriangle(pt(0.44f, 0.86f), pt(0.72f, 0.36f), pt(0.96f, 0.86f), col, stroke);
				drawList->AddTriangleFilled(pt(0.06f, 0.86f), pt(0.42f, 0.18f), pt(0.76f, 0.86f), col);
				break;

			case EntityIcon::GrassChunk:
				drawList->AddLine(pt(0.18f, 0.88f), pt(0.82f, 0.88f), col, stroke);
				drawList->AddBezierCubic(pt(0.36f, 0.86f), pt(0.30f, 0.60f), pt(0.22f, 0.46f), pt(0.14f, 0.32f), col, stroke * 1.15f);
				drawList->AddBezierCubic(pt(0.50f, 0.86f), pt(0.48f, 0.54f), pt(0.50f, 0.34f), pt(0.54f, 0.14f), col, stroke * 1.15f);
				drawList->AddBezierCubic(pt(0.64f, 0.86f), pt(0.70f, 0.60f), pt(0.78f, 0.46f), pt(0.86f, 0.34f), col, stroke * 1.15f);
				break;

			case EntityIcon::WaterChunk:
			{
				const float w = stroke * 1.15f;
				drawList->AddBezierCubic(pt(0.08f, 0.35f), pt(0.20f, 0.20f), pt(0.38f, 0.20f), pt(0.50f, 0.35f), col, w);
				drawList->AddBezierCubic(pt(0.50f, 0.35f), pt(0.62f, 0.50f), pt(0.80f, 0.50f), pt(0.92f, 0.35f), col, w);
				drawList->AddBezierCubic(pt(0.08f, 0.68f), pt(0.20f, 0.53f), pt(0.38f, 0.53f), pt(0.50f, 0.68f), col, w);
				drawList->AddBezierCubic(pt(0.50f, 0.68f), pt(0.62f, 0.83f), pt(0.80f, 0.83f), pt(0.92f, 0.68f), col, w);
				break;
			}

			case EntityIcon::Mesh:
			{
				const ImVec2 top = pt(0.50f, 0.08f);
				const ImVec2 tr = pt(0.88f, 0.29f);
				const ImVec2 br = pt(0.88f, 0.71f);
				const ImVec2 bot = pt(0.50f, 0.92f);
				const ImVec2 bl = pt(0.12f, 0.71f);
				const ImVec2 tl = pt(0.12f, 0.29f);
				const ImVec2 center = pt(0.50f, 0.50f);

				drawList->AddQuadFilled(top, tr, center, tl, colMid);
				drawList->AddQuadFilled(tl, center, bot, bl, colSoft);

				const ImVec2 poly[6] = {top, tr, br, bot, bl, tl};
				drawList->AddPolyline(poly, 6, col, ImDrawFlags_Closed, stroke);
				drawList->AddLine(center, tl, col, stroke);
				drawList->AddLine(center, tr, col, stroke);
				drawList->AddLine(center, bot, col, stroke);
				break;
			}

			case EntityIcon::Folder:
				drawList->AddRectFilled(pt(0.08f, 0.18f), pt(0.44f, 0.34f), col, size * 0.06f);
				drawList->AddRectFilled(pt(0.08f, 0.28f), pt(0.92f, 0.84f), colSoft, size * 0.08f);
				drawList->AddRect(pt(0.08f, 0.28f), pt(0.92f, 0.84f), col, size * 0.08f, 0, stroke);
				drawList->AddLine(pt(0.08f, 0.34f), pt(0.92f, 0.34f), col, stroke);
				break;

			case EntityIcon::Entity:
				drawList->AddQuad(pt(0.50f, 0.14f), pt(0.86f, 0.50f), pt(0.50f, 0.86f), pt(0.14f, 0.50f), col, stroke);
				drawList->AddCircleFilled(pt(0.50f, 0.50f), size * 0.11f, col, 12);
				break;
		}
	}

	// ---------------------------------------------------------------------------
	// Two-column layout helpers (label left, control right)
	// ---------------------------------------------------------------------------

	bool LabelToggle(const char* label, bool* value, const float labelWidth)
	{
		ImGui::PushID(value);
		ImGui::TextUnformatted(label);
		ImGui::SameLine(labelWidth);
		const bool changed = ToggleSwitch("##toggle", value);
		ImGui::PopID();
		return changed;
	}

	bool LabelSliderFloat(const char* label, float* value, const float min, const float max, const char* format, const float labelWidth, const ImGuiSliderFlags flags)
	{
		ImGui::PushID(value);
		ImGui::TextUnformatted(label);
		ImGui::SameLine(labelWidth);
		ImGui::SetNextItemWidth(-1.0f);
		const bool changed = ImGui::SliderFloat("##slider", value, min, max, format, flags);
		ImGui::PopID();
		return changed;
	}

	bool LabelSliderInt(const char* label, int* value, const int min, const int max, const char* format, const float labelWidth, const ImGuiSliderFlags flags)
	{
		ImGui::PushID(value);
		ImGui::TextUnformatted(label);
		ImGui::SameLine(labelWidth);
		ImGui::SetNextItemWidth(-1.0f);
		const bool changed = ImGui::SliderInt("##slider", value, min, max, format, flags);
		ImGui::PopID();
		return changed;
	}

	bool LabelCombo(const char* label, int* currentItem, const char* const items[], const int itemsCount, const float labelWidth)
	{
		ImGui::PushID(currentItem);
		ImGui::TextUnformatted(label);
		ImGui::SameLine(labelWidth);
		ImGui::SetNextItemWidth(-1.0f);
		const bool changed = ImGui::Combo("##combo", currentItem, items, itemsCount);
		ImGui::PopID();
		return changed;
	}

	bool LabelDragFloat(const char* label, float* value, const float speed, const float min, const float max, const char* format, const float labelWidth)
	{
		ImGui::PushID(value);
		ImGui::TextUnformatted(label);
		ImGui::SameLine(labelWidth);
		ImGui::SetNextItemWidth(-1.0f);
		const bool changed = ImGui::DragFloat("##drag", value, speed, min, max, format);
		ImGui::PopID();
		return changed;
	}
}
