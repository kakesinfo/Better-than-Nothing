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
		uint64_t totalDrawCalls = 0;
		uint64_t totalVerticesRendered = 0;
		float	 frameTime = 0.0f;
		int		 fps = 0;

		float cameraX = 0.0f;
		float cameraY = 0.0f;
		float cameraZ = 0.0f;
	};

	class Metrics
	{
	public:
		static void AddDrawCall(uint32_t vertexCount)
		{
			s_currentFrameMetrics.drawCalls++;
			s_currentFrameMetrics.verticesRendered += vertexCount;
		}

		static void AddCulledDrawCall()
		{
			s_currentFrameMetrics.culledDrawCalls++;
		}

		static void AddCulledLight()
		{
			s_currentFrameMetrics.culledLights++;
		}

		static void SetPointLightCount(const uint32_t count)
		{
			s_currentFrameMetrics.pointLights = count;
		}

		static void SetFrameTime(const float frameTime) { s_currentFrameMetrics.frameTime = frameTime; }

		static void SetFps(const float fps)
		{
			s_currentFrameMetrics.fps = std::isfinite(fps) ? static_cast<int>(std::round(fps)) : 0;
		}

		static void SetCameraCoordinates(const float x, const float y, const float z)
		{
			s_currentFrameMetrics.cameraX = x;
			s_currentFrameMetrics.cameraY = y;
			s_currentFrameMetrics.cameraZ = z;
		}

		static void BeginRecording()
		{
			s_currentFrameMetrics.drawCalls = 0;
			s_currentFrameMetrics.culledDrawCalls = 0;
			s_currentFrameMetrics.culledLights = 0;
			s_currentFrameMetrics.pointLights = 0;
			s_currentFrameMetrics.verticesRendered = 0;
			s_currentFrameMetrics.frameTime = 0.0f;
		}

		static void EndRecording()
		{
			s_currentFrameMetrics.frameCount++;
			s_currentFrameMetrics.totalDrawCalls += s_currentFrameMetrics.drawCalls;
			s_currentFrameMetrics.totalVerticesRendered += s_currentFrameMetrics.verticesRendered;

			std::lock_guard lock(s_mutex);
			s_lastFrameMetrics = s_currentFrameMetrics;
		}

		static RenderMetricsData GetLastFrameMetrics()
		{
			std::lock_guard lock(s_mutex);
			return s_lastFrameMetrics;
		}

	private:
		static RenderMetricsData s_currentFrameMetrics;
		static RenderMetricsData s_lastFrameMetrics;
		static std::mutex		 s_mutex;
	};
}
