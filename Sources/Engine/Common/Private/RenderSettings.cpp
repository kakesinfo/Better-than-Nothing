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

#include <Common/RenderSettings.hpp>

#include <algorithm>
#include <cmath>
#include <iterator>

namespace BetterThanNothing
{
	namespace
	{
		RenderSettingsData				s_globalSettings{};
		thread_local RenderSettingsData* t_threadSettings = nullptr;

		struct WeatherPresetTargets
		{
			float atmosphereMieAnisotropy;
			float atmosphereDensityScale;
			float atmosphereMultiScatteringFactor;
			float cloudCoverage;
			float cloudDensity;
			float cloudLayerBottomM;
			float cloudLayerTopM;
			float cloudAmbientIntensity;
			float cloudAmbientOcclusion;
			float cloudCoverageContrast;
			float cloudDetailStrength;
			float cloudShadowStrength;
			float skyLuminanceNits;
			float irradianceIntensity;
		};

		constexpr WeatherPresetTargets kWeatherPresets[] = {
			// Custom (unused — manual control)
			{0.80f, 1.00f, 1.00f, 0.52f, 1.00f, 1350.0f, 3450.0f, 1.00f, 0.80f, 1.00f, 0.28f, 0.65f, 4000.0f, 1.00f},
			// Clear: crisp blue sky, few small clouds, high sun
			{0.80f, 0.85f, 1.00f, 0.15f, 0.80f, 1800.0f, 3200.0f, 1.10f, 0.60f, 0.80f, 0.22f, 0.40f, 4500.0f, 1.10f},
			// Partly Cloudy: classic cumulus fields
			{0.80f, 1.00f, 1.00f, 0.52f, 1.00f, 1350.0f, 3450.0f, 1.00f, 0.80f, 1.00f, 0.28f, 0.65f, 4000.0f, 1.00f},
			// Overcast: thick uniform grey cover, low layer
			{0.60f, 1.40f, 1.20f, 0.92f, 1.60f, 800.0f, 2400.0f, 0.70f, 1.20f, 0.60f, 0.35f, 0.85f, 2500.0f, 0.80f},
			// Rain: dark low clouds, high density, strong shadows
			{0.50f, 1.80f, 1.40f, 0.95f, 2.00f, 500.0f, 2000.0f, 0.50f, 1.50f, 0.40f, 0.40f, 0.95f, 1800.0f, 0.60f},
			// Fog: very high atmospheric density, no clouds visible, muted light
			{0.30f, 3.00f, 1.50f, 0.00f, 1.00f, 1350.0f, 3450.0f, 0.80f, 0.50f, 1.00f, 0.28f, 0.00f, 3000.0f, 0.70f},
		};
	}

	RenderSettingsData& RenderSettings::Get() noexcept
	{
		return t_threadSettings ? *t_threadSettings : s_globalSettings;
	}

	RenderSettings::ScopedThreadSnapshot::ScopedThreadSnapshot(RenderSettingsData& snapshot) noexcept : m_previous(t_threadSettings)
	{
		t_threadSettings = &snapshot;
	}

	RenderSettings::ScopedThreadSnapshot::~ScopedThreadSnapshot() noexcept
	{
		t_threadSettings = m_previous;
	}

	void WeatherPresetController::Apply(RenderSettingsData& settings, const float deltaTime)
	{
		const auto preset = settings.weatherPreset;
		if (preset == EWeatherPreset::Custom)
		{
			m_transitionActive = false;
			m_lastPreset = EWeatherPreset::Custom;
			return;
		}

		const int idx = static_cast<int>(preset);
		if (idx < 0 || idx >= static_cast<int>(std::size(kWeatherPresets)))
			return;

		const auto& target = kWeatherPresets[idx];

		if (!m_transitionActive && m_lastPreset == preset)
			return;

		const float speed = std::max(settings.weatherTransitionSpeed, 0.01f);
		const float blend = 1.0f - std::exp(-speed * deltaTime);

		auto lerpTo = [blend](float& current, const float targetValue) { current += (targetValue - current) * blend; };

		lerpTo(settings.atmosphereMieAnisotropy, target.atmosphereMieAnisotropy);
		lerpTo(settings.atmosphereDensityScale, target.atmosphereDensityScale);
		lerpTo(settings.atmosphereMultiScatteringFactor, target.atmosphereMultiScatteringFactor);
		lerpTo(settings.cloudCoverage, target.cloudCoverage);
		lerpTo(settings.cloudDensity, target.cloudDensity);
		lerpTo(settings.cloudLayerBottomM, target.cloudLayerBottomM);
		lerpTo(settings.cloudLayerTopM, target.cloudLayerTopM);
		lerpTo(settings.cloudAmbientIntensity, target.cloudAmbientIntensity);
		lerpTo(settings.cloudAmbientOcclusion, target.cloudAmbientOcclusion);
		lerpTo(settings.cloudCoverageContrast, target.cloudCoverageContrast);
		lerpTo(settings.cloudDetailStrength, target.cloudDetailStrength);
		lerpTo(settings.cloudShadowStrength, target.cloudShadowStrength);
		lerpTo(settings.skyLuminanceNits, target.skyLuminanceNits);
		lerpTo(settings.irradianceIntensity, target.irradianceIntensity);

		const bool converged =
			std::abs(settings.atmosphereMieAnisotropy - target.atmosphereMieAnisotropy) < 1e-4f &&
			std::abs(settings.atmosphereDensityScale - target.atmosphereDensityScale) < 1e-4f &&
			std::abs(settings.atmosphereMultiScatteringFactor - target.atmosphereMultiScatteringFactor) < 1e-4f &&
			std::abs(settings.cloudCoverage - target.cloudCoverage) < 1e-4f &&
			std::abs(settings.cloudDensity - target.cloudDensity) < 1e-4f &&
			std::abs(settings.cloudLayerBottomM - target.cloudLayerBottomM) < 0.01f &&
			std::abs(settings.cloudLayerTopM - target.cloudLayerTopM) < 0.01f &&
			std::abs(settings.cloudAmbientIntensity - target.cloudAmbientIntensity) < 1e-4f &&
			std::abs(settings.cloudAmbientOcclusion - target.cloudAmbientOcclusion) < 1e-4f &&
			std::abs(settings.cloudCoverageContrast - target.cloudCoverageContrast) < 1e-4f &&
			std::abs(settings.cloudDetailStrength - target.cloudDetailStrength) < 1e-4f &&
			std::abs(settings.cloudShadowStrength - target.cloudShadowStrength) < 1e-4f &&
			std::abs(settings.skyLuminanceNits - target.skyLuminanceNits) < 1e-2f &&
			std::abs(settings.irradianceIntensity - target.irradianceIntensity) < 1e-4f;

		if (converged)
		{
			settings.atmosphereMieAnisotropy = target.atmosphereMieAnisotropy;
			settings.atmosphereDensityScale = target.atmosphereDensityScale;
			settings.atmosphereMultiScatteringFactor = target.atmosphereMultiScatteringFactor;
			settings.cloudCoverage = target.cloudCoverage;
			settings.cloudDensity = target.cloudDensity;
			settings.cloudLayerBottomM = target.cloudLayerBottomM;
			settings.cloudLayerTopM = target.cloudLayerTopM;
			settings.cloudAmbientIntensity = target.cloudAmbientIntensity;
			settings.cloudAmbientOcclusion = target.cloudAmbientOcclusion;
			settings.cloudCoverageContrast = target.cloudCoverageContrast;
			settings.cloudDetailStrength = target.cloudDetailStrength;
			settings.cloudShadowStrength = target.cloudShadowStrength;
			settings.skyLuminanceNits = target.skyLuminanceNits;
			settings.irradianceIntensity = target.irradianceIntensity;
			m_transitionActive = false;
		}
		else
		{
			m_transitionActive = true;
		}
		m_lastPreset = preset;
	}
}
