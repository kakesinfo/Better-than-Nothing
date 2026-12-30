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

#include "Renderer/System/GrassSystem.hpp"

#include <Data/Graphics/GlobalUniformData.hpp>
#include <Renderer/RenderFrameSnapshot.hpp>
#include <Scene/Scene.hpp>
#include <Scene/SceneObject_Components.hpp>

namespace BetterThanNothing
{
	const GrassFrameData& GrassSystem::Update(const RenderFrameSnapshot& snapshot)
	{
		GrassFrameData out{};
		out.enabled = snapshot.settings.enableProceduralGrass;
		out.windStrength = snapshot.settings.grassWindStrength;
		out.windSpeed = snapshot.settings.grassWindSpeed;
		out.fadeDistance = snapshot.settings.grassFadeDistance;

		if (out.enabled)
		{
			for (const RenderableSnapshot& item : snapshot.renderables)
			{
				if (item.meshId != InvalidResourceId && HasRenderableFlag(item.flags, RenderableFlags::GrassChunk))
					++out.chunkCount;
			}
		}

		m_frameData = out;
		return m_frameData;
	}

	const GrassFrameData& GrassSystem::Update(const Scene& scene, const RenderSettingsData& settings)
	{
		GrassFrameData out{};
		out.enabled = settings.enableProceduralGrass;
		out.windStrength = settings.grassWindStrength;
		out.windSpeed = settings.grassWindSpeed;
		out.fadeDistance = settings.grassFadeDistance;

		if (out.enabled)
		{
			const auto view = scene.GetView<GrassChunkComponent, MeshComponent>();
			for (auto [entity, grass, mesh] : view.each())
			{
				(void)entity;
				(void)grass;
				if (mesh.meshId != InvalidResourceId)
					++out.chunkCount;
			}
		}

		m_frameData = out;
		return m_frameData;
	}

	void GrassSystem::ApplyToGlobalUniforms(GlobalUniformData& uniforms) const noexcept
	{
		uniforms.grassWindStrength = m_frameData.windStrength;
		uniforms.grassWindSpeed = m_frameData.windSpeed;
		uniforms.grassFadeDistance = m_frameData.fadeDistance;
	}
}
