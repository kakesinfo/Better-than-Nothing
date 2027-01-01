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

namespace BetterThanNothing
{
	enum class EWorldSettingsSection : int
	{
		Sun = 0,
		Atmosphere,
		WeatherPresets,
		VolumetricClouds,
		ProceduralGrass,
		Count
	};

	// World/environment settings panel (issue #60 split from DebugPanel):
	// sky, atmosphere, clouds, grass. Wind and Water are edited contextually
	// in the Scene panel inspector when selecting WindSystem/WaterSystem entities.
	// Uses two-column layout (label left, control right).
	class WorldSettingsPanel final : public Panel
	{
	public:
		explicit WorldSettingsPanel();
		~WorldSettingsPanel() override = default;

		void OnRender(Scene* scene) override;

	private:
		EWorldSettingsSection m_activeSection = EWorldSettingsSection::Sun;
	};
}
