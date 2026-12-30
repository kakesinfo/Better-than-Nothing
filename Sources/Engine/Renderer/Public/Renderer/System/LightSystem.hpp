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

#pragma once

#include <Data/Graphics/LightData.hpp>
#include <Math/Matrix4.hpp>
#include <Math/Vector3.hpp>

#include <cstdint>
#include <unordered_set>
#include <vector>

namespace BetterThanNothing
{
	class JobSystem;
	class Scene;
	struct RenderFrameSnapshot;

	// GPU light buffer capacity ceiling; the actual uploaded count is the live
	// RenderSettings::maxPointLights value (nearest-to-camera selection).
	constexpr uint32_t MAX_LIGHT_CAPACITY = 16384;

	// The frame's punctual lights, ready for GPU upload: frustum-culled and
	// capped to the nearest maxPointLights lights (with hysteresis against
	// popping). Points and spots share the LightData buffer.
	struct LightFrameData
	{
		std::vector<LightData> lights;

		[[nodiscard]] uint32_t Count() const { return static_cast<uint32_t>(lights.size()); }
	};

	// Collects the frame's punctual lights: conservative frustum culling against
	// the unjittered view-projection, then nearest-N selection with hysteresis.
	// Produces a LightFrameData that the Renderer uploads to the GPU light buffer;
	// the Renderer keeps only the buffer write. Scheduled by the Renderer inside
	// RenderFrame because the cull frustum derives from the swap-chain aspect
	// ratio, which is GPU-frame context owned by the Renderer.
	class LightSystem
	{
	public:
		static constexpr uint32_t kParallelThreshold = 1024u;

		explicit LightSystem(JobSystem* jobSystem = nullptr) : m_jobSystem(jobSystem) {}

		void								SetJobSystem(JobSystem* jobSystem) noexcept { m_jobSystem = jobSystem; }
		const LightFrameData&				Update(const Scene& scene, const Matrix4& unjitteredViewProj, const Vector3& cameraPosition);
		const LightFrameData&				Update(const RenderFrameSnapshot& snapshot, const Matrix4& unjitteredViewProj, const Vector3& cameraPosition);
		[[nodiscard]] const LightFrameData& GetFrameData() const { return m_frameData; }

	private:
		struct LightChunkResult
		{
			std::vector<LightData> lights;
			std::vector<uint32_t>  entityIds;
			uint32_t			   culledCount = 0u;
		};

		const LightFrameData& FinalizeSelection(const Vector3& cameraPosition);

		JobSystem*					  m_jobSystem = nullptr;
		LightFrameData				  m_frameData;
		std::vector<LightData>		  m_collectedScratch;
		std::vector<uint32_t>		  m_entityIdsScratch;
		std::vector<uint32_t>		  m_selectionScratch;
		std::vector<LightData>		  m_selectedScratch;
		std::vector<LightChunkResult> m_chunkScratch;
		std::unordered_set<uint32_t>  m_prevSelectedEntities;
		bool						  m_warnedLightLimit = false;
	};
}
