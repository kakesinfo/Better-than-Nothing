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

#include "Panel.hpp"
#include <Common/Metrics.hpp>

namespace BetterThanNothing
{
	// Graphics/rendering settings panel (issue #60 split from DebugPanel):
	// vsync, TAA, bloom, RCAS, shadows, AO, SSS, tone mapping, etc.
	// Uses two-column layout (label left, control right).
	class SettingsPanel final : public Panel
	{
	public:
		explicit SettingsPanel();
		~SettingsPanel() override = default;

		void OnRender(Scene* scene) override;

	private:
		float			  m_updateTimer = 0.0f;
		RenderMetricsData m_cachedMetrics{};
	};
}
