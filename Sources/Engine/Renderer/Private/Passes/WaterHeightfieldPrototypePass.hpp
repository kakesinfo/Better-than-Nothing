/*
 *	Better than Nothing
 *	Copyright (C) 2026 kakesinfo
 *
 *	This program is free software: you can redistribute it and/or modify
 *	it under the terms of the GNU General Public License as published by
 *	the Free Software Foundation, either version 3 of the License, or
 *	(at your option) any later version.
 */

#pragma once

#include <Renderer/RenderPass.hpp>
#include <Renderer/WaterHeightfieldData.hpp>
#include <Renderer/WaterHeightfieldSimulation.hpp>
#include <vector>

namespace BetterThanNothing
{
	// Default-off visual prototype for the camera-centered interactive
	// heightfield. It intentionally does not alter water shading or physics.
	class WaterHeightfieldPrototypePass final : public IRenderPass
	{
	public:
		WaterHeightfieldPrototypePass() = default;
		~WaterHeightfieldPrototypePass() override;

		[[nodiscard]] std::string_view GetName() const override { return "WaterHeightfieldPrototypePass"; }
		void Execute(RenderPassContext& ctx) override;

		[[nodiscard]] bool HasResources() const noexcept { return m_resourcesInitialized; }

	private:
		struct FrameResources
		{
			Handle uniformBuffer{};
			Handle heightBuffer{};
			Handle descriptorSet{};
		};

		bool EnsureResources(RenderPassContext& ctx);
		bool EnsureResourcesImpl(RenderPassContext& ctx);
		void DestroyResources() noexcept;

		RenderingDevice* m_renderingDevice = nullptr;
		Handle m_pipeline{};
		Handle m_pipelineLayout{};
		Handle m_vertexBuffer{};
		Handle m_indexBuffer{};
		uint32_t m_indexCount = 0;
		std::vector<FrameResources> m_frames;
		bool m_resourcesInitialized = false;
		// Device-owned named layouts survive partial initialization retries.
		bool m_descriptorLayoutInitialized = false;
		bool m_pipelineLayoutInitialized = false;
		bool m_wasEnabled = false;
		WaterHeightfieldSimulation m_simulation{};
		DrawStream m_drawStream{};
	};
}
