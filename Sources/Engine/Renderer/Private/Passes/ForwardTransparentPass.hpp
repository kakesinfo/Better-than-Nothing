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

#include <Renderer/RenderPass.hpp>

namespace BetterThanNothing
{
	class ForwardTransparentPass final : public IRenderPass
	{
	public:
		explicit ForwardTransparentPass(const bool beforeWater = false) noexcept : m_beforeWater(beforeWater) {}

		[[nodiscard]] std::string_view GetName() const override {
			return m_beforeWater ? "ForwardTransparentBeforeWaterPass" : "ForwardTransparentPass";
		}
		void Execute(RenderPassContext& ctx) override;

	private:
		bool m_beforeWater = false;
	};
}
