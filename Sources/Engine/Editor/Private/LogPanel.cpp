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

#include <Editor/LogPanel.hpp>

#include <Editor/UiTheme.hpp>
#include <imgui.h>

namespace BetterThanNothing
{
	LogPanel::LogPanel() : Panel("Log")
	{
		Logger::SetLogCallback([this](const LogEntry& entry) { OnLogEntry(entry); });
	}

	LogPanel::~LogPanel()
	{
		Logger::SetLogCallback(nullptr);
	}

	void LogPanel::OnLogEntry(const LogEntry& entry)
	{
		std::lock_guard lock(m_mutex);
		m_entries.push_back(entry);
		while (m_entries.size() > kMaxEntries)
			m_entries.pop_front();
	}

	void LogPanel::OnRender(Scene* scene)
	{
		(void)scene;

		const auto& palette = UiTheme::GetPalette();

		UiTheme::DrawWindowTopAccent();

		// --- Toolbar: level filters + clear ---
		ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(6.0f, 2.0f));
		ImGui::Checkbox("Debug", &m_showDebug);
		ImGui::SameLine();
		ImGui::Checkbox("Info", &m_showInfo);
		ImGui::SameLine();
		ImGui::Checkbox("Ok", &m_showSuccess);
		ImGui::SameLine();
		ImGui::Checkbox("Warn", &m_showWarning);
		ImGui::SameLine();
		ImGui::Checkbox("Error", &m_showError);
		ImGui::SameLine();
		ImGui::Checkbox("Auto-scroll", &m_autoScroll);
		ImGui::SameLine();
		if (ImGui::SmallButton("Clear"))
		{
			std::lock_guard lock(m_mutex);
			m_entries.clear();
		}
		ImGui::PopStyleVar();

		ImGui::Separator();

		// --- Snapshot entries under a short lock, then render without it ---
		// Holding m_mutex during ImGui rendering could deadlock if another
		// thread calls Logger::Log (which holds s_printMutex while invoking
		// our callback that takes m_mutex).
		std::deque<LogEntry> snapshot;
		{
			std::lock_guard lock(m_mutex);
			snapshot = m_entries;
		}

		// --- Log entries ---
		if (ImGui::BeginChild("##log_scroll", ImVec2(0.0f, 0.0f), ImGuiChildFlags_None, ImGuiWindowFlags_HorizontalScrollbar))
		{
			ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(4.0f, 1.0f));

			for (const auto& entry : snapshot)
			{
				// Level filter
				bool visible = false;
				switch (entry.level)
				{
					case DEBUG:
						visible = m_showDebug;
						break;
					case INFO:
						visible = m_showInfo;
						break;
					case SUCCESS:
						visible = m_showSuccess;
						break;
					case WARNING:
						visible = m_showWarning;
						break;
					case ERROR:
						visible = m_showError;
						break;
					default:
						visible = true;
						break;
				}
				if (!visible)
					continue;

				// Level color
				ImVec4		color = palette.TextSecondary;
				const char* levelTag = "     ";
				switch (entry.level)
				{
					case DEBUG:
						color = palette.TextMuted;
						levelTag = "DBG";
						break;
					case INFO:
						color = palette.TextPrimary;
						levelTag = "INF";
						break;
					case SUCCESS:
						color = palette.Success;
						levelTag = "OK ";
						break;
					case WARNING:
						color = palette.Amber;
						levelTag = "WRN";
						break;
					case ERROR:
						color = palette.Danger;
						levelTag = "ERR";
						break;
					default:
						break;
				}

				ImGui::PushStyleColor(ImGuiCol_Text, color);
				ImGui::TextUnformatted(levelTag);
				ImGui::PopStyleColor();
				ImGui::SameLine();
				ImGui::PushStyleColor(ImGuiCol_Text, palette.TextMuted);
				ImGui::TextUnformatted(entry.source.c_str());
				ImGui::PopStyleColor();
				ImGui::SameLine();
				ImGui::PushStyleColor(ImGuiCol_Text, color);
				ImGui::TextWrapped("%s", entry.message.c_str());
				ImGui::PopStyleColor();
			}

			if (m_autoScroll && ImGui::GetScrollY() >= ImGui::GetScrollMaxY())
				ImGui::SetScrollHereY(1.0f);

			ImGui::PopStyleVar();
		}
		ImGui::EndChild();
	}
}
