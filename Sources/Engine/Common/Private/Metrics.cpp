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

#include <Common/Metrics.hpp>

namespace BetterThanNothing
{
	std::atomic<uint32_t> Metrics::s_drawCalls{0u};
	std::atomic<uint32_t> Metrics::s_culledDrawCalls{0u};
	std::atomic<uint32_t> Metrics::s_culledLights{0u};
	std::atomic<uint32_t> Metrics::s_verticesRendered{0u};
	std::atomic<uint32_t> Metrics::s_vertexBufferBinds{0u};
	std::atomic<uint32_t> Metrics::s_indexBufferBinds{0u};
	RenderMetricsData	  Metrics::s_currentFrameMetrics = {};
	RenderMetricsData	  Metrics::s_lastFrameMetrics = {};
	std::mutex			  Metrics::s_mutex = {};
	float				  Metrics::s_smoothedFps = 0.0f;
}
