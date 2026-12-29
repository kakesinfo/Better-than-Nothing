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

#include "DeferredLightingPass.hpp"
#include "ForwardTransparentPass.hpp"
#include "GBufferPass.hpp"
#include <Renderer/RenderPass.hpp>

namespace BetterThanNothing
{
	// Renders only submerged geometry from the main camera into an independent
	// target. The opposite water clip plane removes everything above the surface;
	// unlike reflection, this view deliberately has no sky pass.
	class WaterRefractionPass final : public IRenderPass
	{
	public:
		[[nodiscard]] std::string_view GetName() const override { return "WaterRefractionPass"; }
		void Execute(RenderPassContext& ctx) override;

	private:
		GBufferPass			 m_gbufferPass;
		DeferredLightingPass m_deferredPass;
		ForwardTransparentPass m_transparentPass;
	};
}
