/*
 *	Better than Nothing
 *	Copyright (C) 2026 kakesinfo
 *
 *	This program is free software: you can redistribute it and/or modify
 *	it under the terms of the GNU General Public License as published by
 * 	the Free Software Foundation, either version 3 of the License, or
 *	(at your option) any later version.
 *
 *	This program is distributed in the hope that it will be useful,
 *	but WITHOUT ANY WARRANTY; without even the implied warranty of
 *	MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 *	GNU General Public License for more details.
 *
 *	You should have received a copy of the GNU General Public License
 * 	along with this program.  If not, see <https://www.gnu.org/licenses/>.
 */

#include "Renderer/System/LightSystem.hpp"

#include "Renderer/RenderFrameSnapshot.hpp"
#include <Common/Logger.hpp>
#include <Common/Metrics.hpp>
#include <Common/RenderSettings.hpp>
#include <Math/Frustum.hpp>
#include <Renderer/LightSelection.hpp>
#include <Scene/Scene.hpp>
#include <Scene/SceneObject_Components.hpp>

#include <algorithm>
#include <cmath>

namespace BetterThanNothing
{
	namespace
	{
		// Hysteresis keep factor for the nearest-N selection: lights selected by
		// the previous upload get their distance sort key scaled by this value.
		constexpr float LIGHT_SELECTION_HYSTERESIS_KEEP = 0.5f;
		// Conservative margin: a light slightly outside the frustum can still illuminate
		// visible pixels near the screen edges; culling it would cause popping.
		constexpr float kCullRadiusMargin = 1.5f;
	}

	const LightFrameData& LightSystem::FinalizeSelection(const Vector3& cameraPosition)
	{
		const uint32_t maxLights = std::clamp(static_cast<uint32_t>(std::max(RenderSettings::Get().maxPointLights, 1)), 1u, MAX_LIGHT_CAPACITY);
		const uint32_t collectedCount = static_cast<uint32_t>(m_collectedScratch.size());

		if (collectedCount > maxLights)
		{
			m_selectionScratch = SelectNearestLightIndices(m_collectedScratch, m_entityIdsScratch, cameraPosition, maxLights, LIGHT_SELECTION_HYSTERESIS_KEEP, m_prevSelectedEntities);

			m_selectedScratch.clear();
			m_selectedScratch.reserve(maxLights);
			for (const uint32_t index : m_selectionScratch)
				m_selectedScratch.push_back(m_collectedScratch[index]);

			m_frameData.lights.swap(m_selectedScratch);

			if (!m_warnedLightLimit)
			{
				Logger::Log<WARNING>("Point light count exceeds the upload cap ({}); only the nearest lights are uploaded", maxLights);
				m_warnedLightLimit = true;
			}
		}
		else
		{
			m_prevSelectedEntities.clear();
			for (const uint32_t entityId : m_entityIdsScratch)
				m_prevSelectedEntities.insert(entityId);

			m_frameData.lights.swap(m_collectedScratch);
		}

		return m_frameData;
	}

	const LightFrameData& LightSystem::Update(const Scene& scene, const Matrix4& unjitteredViewProj, const Vector3& cameraPosition)
	{
		m_collectedScratch.clear();
		m_entityIdsScratch.clear();

		const Frustum cullFrustum = Frustum::FromViewProjection(unjitteredViewProj);

		const auto lightView = scene.GetView<TransformComponent, PointLightComponent>();
		for (auto [entity, transform, light] : lightView.each())
		{
			const Vector3 position = transform.GetWorldPosition();

			if (!cullFrustum.IntersectsSphere(position, light.radius * kCullRadiusMargin))
			{
				Metrics::AddCulledLight();
				continue;
			}

			LightData data{};
			data.position = position;
			data.radius = light.radius;
			data.color = light.color;
			data.luminousPowerLm = light.luminousPowerLm;
			data.type = ELightType::Point;
			m_collectedScratch.push_back(data);
			m_entityIdsScratch.push_back(static_cast<uint32_t>(entity));
		}

		const auto spotView = scene.GetView<TransformComponent, SpotLightComponent>();
		for (auto [entity, transform, light] : spotView.each())
		{
			const Vector3 position = transform.GetWorldPosition();

			if (!cullFrustum.IntersectsSphere(position, light.radius * kCullRadiusMargin))
			{
				Metrics::AddCulledLight();
				continue;
			}

			const glm::mat4& worldMat = transform.worldMatrix.Value();
			const glm::vec3	 dirGlm = glm::vec3(worldMat * glm::vec4(0.0f, 0.0f, -1.0f, 0.0f));
			const float		 dirLen = glm::length(dirGlm);

			LightData data{};
			data.position = position;
			data.radius = light.radius;
			data.color = light.color;
			data.luminousPowerLm = light.luminousPowerLm;
			data.direction = dirLen > 1e-6f ? Vector3(dirGlm / dirLen) : Vector3(0.0f, -1.0f, 0.0f);
			data.cosInnerCone = std::cos(light.innerConeAngle);
			data.cosOuterCone = std::cos(light.outerConeAngle);
			data.type = ELightType::Spot;
			m_collectedScratch.push_back(data);
			m_entityIdsScratch.push_back(static_cast<uint32_t>(entity));
		}

		return FinalizeSelection(cameraPosition);
	}

	const LightFrameData& LightSystem::Update(const RenderFrameSnapshot& snapshot, const Matrix4& unjitteredViewProj, const Vector3& cameraPosition)
	{
		m_collectedScratch.clear();
		m_entityIdsScratch.clear();

		const Frustum cullFrustum = Frustum::FromViewProjection(unjitteredViewProj);

		for (const PointLightSnapshot& light : snapshot.pointLights)
		{
			if (!cullFrustum.IntersectsSphere(light.position, light.radius * kCullRadiusMargin))
			{
				Metrics::AddCulledLight();
				continue;
			}

			LightData data{};
			data.position = light.position;
			data.radius = light.radius;
			data.color = light.color;
			data.luminousPowerLm = light.luminousPowerLm;
			data.type = ELightType::Point;
			m_collectedScratch.push_back(data);
			m_entityIdsScratch.push_back(light.entityId);
		}

		for (const SpotLightSnapshot& light : snapshot.spotLights)
		{
			if (!cullFrustum.IntersectsSphere(light.position, light.radius * kCullRadiusMargin))
			{
				Metrics::AddCulledLight();
				continue;
			}

			LightData data{};
			data.position = light.position;
			data.radius = light.radius;
			data.color = light.color;
			data.luminousPowerLm = light.luminousPowerLm;
			data.direction = light.direction;
			data.cosInnerCone = light.cosInnerCone;
			data.cosOuterCone = light.cosOuterCone;
			data.type = ELightType::Spot;
			m_collectedScratch.push_back(data);
			m_entityIdsScratch.push_back(light.entityId);
		}

		return FinalizeSelection(cameraPosition);
	}
}
