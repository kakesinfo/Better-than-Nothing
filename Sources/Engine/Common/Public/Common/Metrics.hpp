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

#include <atomic>
#include <cmath>
#include <cstdint>
#include <mutex>

namespace BetterThanNothing
{
	struct RenderMetricsData
	{
		uint32_t frameCount = 0;
		uint32_t drawCalls = 0;
		uint32_t culledDrawCalls = 0;
		uint32_t culledLights = 0;
		uint32_t pointLights = 0;
		uint32_t verticesRendered = 0;
		uint32_t vertexBufferBinds = 0;
		uint32_t indexBufferBinds = 0;
		uint64_t totalDrawCalls = 0;
		uint64_t totalVerticesRendered = 0;
		float	 frameTime = 0.0f;
		int		 fps = 0;
		int		 smoothedFps = 0; // EMA-smoothed FPS for stable UI display

		uint32_t gpuCullSubmitted = 0;
		uint32_t gpuCullFrustumCulled = 0;
		uint32_t gpuCullOcclusionCulled = 0;
		uint32_t gpuCullVisible = 0;
		uint32_t gpuCullValidationMismatches = 0;
		float	 gpuCullTimeMs = 0.0f;

		uint32_t cloudQualityPreset = 2u;
		uint32_t cloudShadowMapRes = 768u;
		uint32_t cloudMaxSteps = 64u;
		bool	 froxelAPActive = false;

		uint32_t tessBaseTriangles = 0;
		uint32_t tessSubdividedTriangles = 0;
		uint32_t tessTerrainChunks = 0;
		uint32_t tessWaterChunks = 0;

		uint32_t grassVisibleBlades = 0;
		uint32_t grassTotalCandidates = 0;

		float cameraX = 0.0f;
		float cameraY = 0.0f;
		float cameraZ = 0.0f;
	};

	class Metrics
	{
	public:
		static void AddDrawCall(uint32_t vertexCount)
		{
			s_drawCalls.fetch_add(1u, std::memory_order_relaxed);
			s_verticesRendered.fetch_add(vertexCount, std::memory_order_relaxed);
		}

		static void AddDrawCalls(const uint32_t count, const uint32_t vertexCount)
		{
			if (count == 0u && vertexCount == 0u)
				return;
			s_drawCalls.fetch_add(count, std::memory_order_relaxed);
			s_verticesRendered.fetch_add(vertexCount, std::memory_order_relaxed);
		}

		static void AddCulledDrawCall()
		{
			s_culledDrawCalls.fetch_add(1u, std::memory_order_relaxed);
		}

		static void AddCulledDrawCalls(const uint32_t count)
		{
			if (count == 0u)
				return;
			s_culledDrawCalls.fetch_add(count, std::memory_order_relaxed);
		}

		static void AddCulledLight()
		{
			s_culledLights.fetch_add(1u, std::memory_order_relaxed);
		}

		static void AddCulledLights(const uint32_t count)
		{
			if (count == 0u)
				return;
			s_culledLights.fetch_add(count, std::memory_order_relaxed);
		}

		static void AddBufferBinds(const uint32_t vertexBufferBinds, const uint32_t indexBufferBinds)
		{
			if (vertexBufferBinds == 0u && indexBufferBinds == 0u)
				return;
			s_vertexBufferBinds.fetch_add(vertexBufferBinds, std::memory_order_relaxed);
			s_indexBufferBinds.fetch_add(indexBufferBinds, std::memory_order_relaxed);
		}

		static void SetPointLightCount(const uint32_t count)
		{
			std::lock_guard lock(s_mutex);
			s_currentFrameMetrics.pointLights = count;
		}

		static void AddGpuCullDrawCounts(const uint32_t visibleCount, const uint32_t culledCount)
		{
			s_drawCalls.fetch_add(visibleCount, std::memory_order_relaxed);
			s_culledDrawCalls.fetch_add(culledCount, std::memory_order_relaxed);
		}

		static void SetGpuCullStats(const uint32_t submitted, const uint32_t frustumCulled, const uint32_t occlusionCulled, const uint32_t visible, const float timeMs, const uint32_t validationMismatches)
		{
			std::lock_guard lock(s_mutex);
			s_currentFrameMetrics.gpuCullSubmitted = submitted;
			s_currentFrameMetrics.gpuCullFrustumCulled = frustumCulled;
			s_currentFrameMetrics.gpuCullOcclusionCulled = occlusionCulled;
			s_currentFrameMetrics.gpuCullVisible = visible;
			s_currentFrameMetrics.gpuCullTimeMs = timeMs;
			s_currentFrameMetrics.gpuCullValidationMismatches = validationMismatches;
		}

		static void SetCloudStats(const uint32_t qualityPreset, const uint32_t shadowMapRes, const uint32_t maxSteps, const bool froxelAPActive)
		{
			std::lock_guard lock(s_mutex);
			s_currentFrameMetrics.cloudQualityPreset = qualityPreset;
			s_currentFrameMetrics.cloudShadowMapRes = shadowMapRes;
			s_currentFrameMetrics.cloudMaxSteps = maxSteps;
			s_currentFrameMetrics.froxelAPActive = froxelAPActive;
		}

		static void SetTessellationStats(const uint32_t baseTriangles, const uint32_t subdividedTriangles, const uint32_t terrainChunks, const uint32_t waterChunks)
		{
			std::lock_guard lock(s_mutex);
			s_currentFrameMetrics.tessBaseTriangles = baseTriangles;
			s_currentFrameMetrics.tessSubdividedTriangles = subdividedTriangles;
			s_currentFrameMetrics.tessTerrainChunks = terrainChunks;
			s_currentFrameMetrics.tessWaterChunks = waterChunks;
		}

		static void SetGrassStats(const uint32_t visibleBlades, const uint32_t totalCandidates)
		{
			std::lock_guard lock(s_mutex);
			s_currentFrameMetrics.grassVisibleBlades = visibleBlades;
			s_currentFrameMetrics.grassTotalCandidates = totalCandidates;
		}

		static void SetFrameTime(const float frameTime)
		{
			std::lock_guard lock(s_mutex);
			s_currentFrameMetrics.frameTime = frameTime;
		}

		static void SetFps(const float fps)
		{
			std::lock_guard lock(s_mutex);
			const int instantFps = std::isfinite(fps) ? static_cast<int>(std::round(fps)) : 0;
			s_currentFrameMetrics.fps = instantFps;

			// Exponential moving average for stable UI display.
			// alpha=0.90 gives ~10 frame time constant (~160ms at 60fps).
			// First call initializes directly to avoid ramping up from 0.
			constexpr float kAlpha = 0.90f;
			if (s_smoothedFps <= 0.0f)
				s_smoothedFps = static_cast<float>(instantFps);
			else
				s_smoothedFps = s_smoothedFps * kAlpha + static_cast<float>(instantFps) * (1.0f - kAlpha);
			s_currentFrameMetrics.smoothedFps = static_cast<int>(std::round(s_smoothedFps));
		}

		static void SetCameraCoordinates(const float x, const float y, const float z)
		{
			std::lock_guard lock(s_mutex);
			s_currentFrameMetrics.cameraX = x;
			s_currentFrameMetrics.cameraY = y;
			s_currentFrameMetrics.cameraZ = z;
		}

		static void BeginRecording()
		{
			s_drawCalls.store(0u, std::memory_order_relaxed);
			s_culledDrawCalls.store(0u, std::memory_order_relaxed);
			s_culledLights.store(0u, std::memory_order_relaxed);
			s_verticesRendered.store(0u, std::memory_order_relaxed);
			s_vertexBufferBinds.store(0u, std::memory_order_relaxed);
			s_indexBufferBinds.store(0u, std::memory_order_relaxed);

			std::lock_guard lock(s_mutex);
			s_currentFrameMetrics.drawCalls = 0;
			s_currentFrameMetrics.culledDrawCalls = 0;
			s_currentFrameMetrics.culledLights = 0;
			s_currentFrameMetrics.pointLights = 0;
			s_currentFrameMetrics.verticesRendered = 0;
			s_currentFrameMetrics.vertexBufferBinds = 0;
			s_currentFrameMetrics.indexBufferBinds = 0;
			s_currentFrameMetrics.frameTime = 0.0f;
			s_currentFrameMetrics.gpuCullSubmitted = 0;
			s_currentFrameMetrics.gpuCullFrustumCulled = 0;
			s_currentFrameMetrics.gpuCullOcclusionCulled = 0;
			s_currentFrameMetrics.gpuCullVisible = 0;
			s_currentFrameMetrics.gpuCullValidationMismatches = 0;
			s_currentFrameMetrics.gpuCullTimeMs = 0.0f;
			s_currentFrameMetrics.tessBaseTriangles = 0;
			s_currentFrameMetrics.tessSubdividedTriangles = 0;
			s_currentFrameMetrics.tessTerrainChunks = 0;
			s_currentFrameMetrics.tessWaterChunks = 0;
			s_currentFrameMetrics.grassVisibleBlades = 0;
			s_currentFrameMetrics.grassTotalCandidates = 0;
		}

		static void EndRecording()
		{
			std::lock_guard lock(s_mutex);
			s_currentFrameMetrics.drawCalls = s_drawCalls.load(std::memory_order_relaxed);
			s_currentFrameMetrics.culledDrawCalls = s_culledDrawCalls.load(std::memory_order_relaxed);
			s_currentFrameMetrics.culledLights = s_culledLights.load(std::memory_order_relaxed);
			s_currentFrameMetrics.verticesRendered = s_verticesRendered.load(std::memory_order_relaxed);
			s_currentFrameMetrics.vertexBufferBinds = s_vertexBufferBinds.load(std::memory_order_relaxed);
			s_currentFrameMetrics.indexBufferBinds = s_indexBufferBinds.load(std::memory_order_relaxed);

			s_currentFrameMetrics.frameCount++;
			s_currentFrameMetrics.totalDrawCalls += s_currentFrameMetrics.drawCalls;
			s_currentFrameMetrics.totalVerticesRendered += s_currentFrameMetrics.verticesRendered;

			s_lastFrameMetrics = s_currentFrameMetrics;
		}

		static RenderMetricsData GetLastFrameMetrics()
		{
			std::lock_guard lock(s_mutex);
			return s_lastFrameMetrics;
		}

	private:
		static std::atomic<uint32_t> s_drawCalls;
		static std::atomic<uint32_t> s_culledDrawCalls;
		static std::atomic<uint32_t> s_culledLights;
		static std::atomic<uint32_t> s_verticesRendered;
		static std::atomic<uint32_t> s_vertexBufferBinds;
		static std::atomic<uint32_t> s_indexBufferBinds;
		static RenderMetricsData	 s_currentFrameMetrics;
		static RenderMetricsData	 s_lastFrameMetrics;
		static std::mutex			 s_mutex;
		static float				 s_smoothedFps;
	};
}
