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

#include "Renderer/RenderPass.hpp"

namespace BetterThanNothing
{
	// Composites the dedicated volumetric cloud target over hdrColor
	// (hdr = hdr * transmittance + inScatter). Inserted right after
	// DeferredLightingPass so clouds blend over the lit scene — including
	// scene geometry in aerial views (issue #63) — not just sky pixels.
	// Part of the issue #52 phase 1 foundations: the cloud raymarch lives in
	// its own pass/target instead of sky_render.comp.
	class CloudCompositePass final : public IRenderPass
	{
	public:
		[[nodiscard]] std::string_view GetName() const override { return "CloudCompositePass"; }
		void						   Execute(RenderPassContext& ctx) override;
	};
}
