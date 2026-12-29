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

#include <Math/Matrix4.hpp>
#include <Math/Vector3.hpp>
#include <Renderer/RenderPass.hpp>
#include <cstdint>

namespace BetterThanNothing
{
	struct HiZCopyPushConstants
	{
		uint32_t dstWidth = 1;
		uint32_t dstHeight = 1;
	};

	struct HiZDownsamplePushConstants
	{
		uint32_t srcWidth = 1;
		uint32_t srcHeight = 1;
		uint32_t dstWidth = 1;
		uint32_t dstHeight = 1;
	};

	class HiZPass final : public IRenderPass
	{
	public:
		[[nodiscard]] std::string_view GetName() const override { return "HiZPass"; }
		void						   Execute(RenderPassContext& ctx) override;

		[[nodiscard]] static uint32_t ComputeMipLevels(uint32_t width, uint32_t height) noexcept;
		[[nodiscard]] static bool	  IsCameraCut(const Vector3& prevPos, const Vector3& currPos, const Matrix4& prevView, const Matrix4& currView) noexcept;
	};
}
