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
#include "SkyAtmospherePass.hpp"
#include <Data/Graphics/WaterViewData.hpp>
#include <Renderer/RenderPass.hpp>

namespace BetterThanNothing
{
	// Renders the mirrored view into an independent half-resolution G-Buffer/HDR
	// set. It runs after the main sky LUT update and before main deferred lighting,
	// so both views share the current atmosphere without overwriting each other.
	class WaterReflectionPass final : public IRenderPass
	{
	public:
		[[nodiscard]] std::string_view GetName() const override { return "WaterReflectionPass"; }
		void Execute(RenderPassContext& ctx) override;

		[[nodiscard]] static Matrix4 ReflectWorld(float waterLevel) noexcept;
		[[nodiscard]] static Matrix4 MakeReflectedView(const Matrix4& view, float waterLevel) noexcept;
		[[nodiscard]] static Matrix4 MakeReflectionProjection(const Matrix4& projection) noexcept;
		[[nodiscard]] static Vector3 ReflectPosition(const Vector3& position, float waterLevel) noexcept;
		[[nodiscard]] static WaterClipData MakeClipPlane(float waterLevel, bool keepAboveWater) noexcept;

	private:
		GBufferPass			 m_gbufferPass;
		SkyAtmospherePass	 m_skyPass;
		DeferredLightingPass m_deferredPass;
		ForwardTransparentPass m_transparentPass;
	};
}
