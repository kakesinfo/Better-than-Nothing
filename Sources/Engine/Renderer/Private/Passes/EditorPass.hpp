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

#include <Renderer/RenderPass.hpp>
#include <vulkan/vulkan.h>

namespace BetterThanNothing
{
	class EditorPass final : public IRenderPass
	{
	public:
		[[nodiscard]] std::string_view GetName() const override { return "EditorPass"; }
		void						   Execute(RenderPassContext& ctx) override;

	private:
		// Cache the ImGui descriptor set for the viewport texture.
		// ImGui_ImplVulkan_AddTexture allocates a descriptor set from the
		// pool on each call — calling it every frame would exhaust the pool
		// (maxSets=1000) within seconds. We only re-register when the
		// underlying viewport target handle changes (i.e. on resize).
		Handle		  m_cachedViewportTarget{};
		VkDescriptorSet m_cachedDescriptorSet = VK_NULL_HANDLE;
	};
}
