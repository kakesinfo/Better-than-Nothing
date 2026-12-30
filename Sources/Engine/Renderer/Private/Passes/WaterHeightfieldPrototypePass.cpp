/*
 *	Better than Nothing
 *	Copyright (C) 2026 kakesinfo
 *
 *	This program is free software: you can redistribute it and/or modify
 *	it under the terms of the GNU General Public License as published by
 *	the Free Software Foundation, either version 3 of the License, or
 *	(at your option) any later version.
 */

#include "WaterHeightfieldPrototypePass.hpp"

#include <Common/Logger.hpp>
#include <Common/RenderSettings.hpp>
#include <RenderingDevice/Blueprint/PipelineLayoutBlueprint.hpp>
#include <RenderingDevice/RenderPassDescription.hpp>
#include <RenderingDevice/RenderingDevice.hpp>
#include <RenderingDevice/VertexLayout.hpp>
#include <ResourceManager/PipelineBlueprint.hpp>
#include <ResourceManager/ResourceManager.hpp>
#include <ResourceManager/ResourceManager_Types.hpp>
#include <algorithm>
#include <array>
#include <cstddef>
#include <exception>
#include <string>
#include <vector>

namespace BetterThanNothing
{
	namespace
	{
		constexpr const char* kLayoutName = "Water::HeightfieldPrototype";
		constexpr float		  kClickImpulseStrength = 1.5f;
		constexpr float		  kHoldImpulseStrengthPerSecond = 0.8f;

		struct GridVertex
		{
			float x;
			float z;
		};
	}

	WaterHeightfieldPrototypePass::~WaterHeightfieldPrototypePass()
	{
		DestroyResources();
	}

	bool WaterHeightfieldPrototypePass::EnsureResources(RenderPassContext& ctx)
	{
		try
		{
			const bool initialized = EnsureResourcesImpl(ctx);
			if (!initialized)
				DestroyResources();
			return initialized;
		}
		catch (const std::exception& error)
		{
			Logger::Log<WARNING>("Water heightfield initialization failed: {}", error.what());
			DestroyResources();
			return false;
		}
		catch (...)
		{
			Logger::Log<WARNING>("Water heightfield initialization failed with an unknown error");
			DestroyResources();
			return false;
		}
	}

	bool WaterHeightfieldPrototypePass::EnsureResourcesImpl(RenderPassContext& ctx)
	{
		if (m_resourcesInitialized)
			return true;
		if (!ctx.renderingDevice || !ctx.resourceManager)
			return false;

		RenderingDevice* device = ctx.renderingDevice;
		ResourceManager* resourceManager = ctx.resourceManager;
		// Vertex/index creation otherwise submits and waits once per buffer in
		// the middle of the frame. Batch all initialization uploads together.
		RenderingDevice::UploadBatchScope uploadBatch(device);
		m_renderingDevice = device;

		const std::array<DescriptorBindingDesc, 2> bindings = {{
			{.binding = 0, .type = DescriptorType::UniformBuffer, .count = 1, .stages = ShaderStageFlags::Vertex | ShaderStageFlags::Fragment},
			{.binding = 1, .type = DescriptorType::StorageBuffer, .count = 1, .stages = ShaderStageFlags::Vertex},
		}};
		if (!m_descriptorLayoutInitialized)
		{
			device->CreateDescriptorSetLayout(kLayoutName, bindings);
			m_descriptorLayoutInitialized = true;
		}
		if (!m_pipelineLayoutInitialized)
		{
			device->CreatePipelineLayout(kLayoutName, [&](PipelineLayoutBlueprint* blueprint) {
				blueprint->AddDescriptorSetLayout(kLayoutName);
			});
			m_pipelineLayoutInitialized = true;
		}

		const auto vertexShader = resourceManager->LoadShader("Shaders/water/heightfield_overlay.vert");
		const auto fragmentShader = resourceManager->LoadShader("Shaders/water/heightfield_overlay.frag");
		resourceManager->CreatePipeline(kLayoutName, [&](PipelineBlueprint* blueprint) {
			blueprint->SetVertexLayout(VertexLayout{VertexType::Float2})
				->AddShader(vertexShader)
				->AddShader(fragmentShader)
				->SetPipelineLayout(kLayoutName)
				->SetColorFormat(TextureFormat::Undefined)
				->SetDepthFormat(TextureFormat::Undefined)
				->SetUseMsaa(false)
				->SetDepthTest(false)
				->SetDepthWrite(false)
				->SetBlendEnable(true)
				->SetAlphaToCoverage(false)
				->SetCullMode(CullMode::None);
		});
		const PipelineResourceCache* pipeline = resourceManager->GetPipelineData(kLayoutName);
		if (!pipeline || !pipeline->pipeline.IsValid())
			return false;
		m_pipeline = pipeline->pipeline;
		m_pipelineLayout = pipeline->pipelineLayout.IsValid() ? pipeline->pipelineLayout : device->GetPipelineLayoutHandle(kLayoutName);

		std::vector<GridVertex> vertices;
		vertices.reserve(WaterHeightfieldSimulation::kValueCount);
		for (int z = 0; z < WaterHeightfieldSimulation::kVerticesPerSide; ++z)
			for (int x = 0; x < WaterHeightfieldSimulation::kVerticesPerSide; ++x)
				vertices.push_back({static_cast<float>(x), static_cast<float>(z)});

		std::vector<uint32_t> indices;
		indices.reserve(static_cast<std::size_t>(WaterHeightfieldSimulation::kCells) * WaterHeightfieldSimulation::kCells * 6);
		for (int z = 0; z < WaterHeightfieldSimulation::kCells; ++z)
		{
			for (int x = 0; x < WaterHeightfieldSimulation::kCells; ++x)
			{
				const uint32_t topLeft = static_cast<uint32_t>(z * WaterHeightfieldSimulation::kVerticesPerSide + x);
				const uint32_t topRight = topLeft + 1;
				const uint32_t bottomLeft = topLeft + WaterHeightfieldSimulation::kVerticesPerSide;
				const uint32_t bottomRight = bottomLeft + 1;
				indices.insert(indices.end(), {topLeft, bottomLeft, topRight, topRight, bottomLeft, bottomRight});
			}
		}
		m_vertexBuffer = device->CreateVertexBuffer(vertices.data(), vertices.size() * sizeof(GridVertex));
		m_indexBuffer = device->CreateIndexBuffer(indices.data(), indices.size() * sizeof(uint32_t));
		if (!m_vertexBuffer.IsValid() || !m_indexBuffer.IsValid())
			return false;
		m_indexCount = static_cast<uint32_t>(indices.size());

		const uint32_t frameCount = device->GetMaxFramesInFlight();
		if (frameCount == 0)
			return false;
		m_frames.resize(frameCount);
		for (FrameResources& frame : m_frames)
		{
			frame.uniformBuffer = device->CreateUniformBuffer(sizeof(WaterHeightfieldData));
			frame.heightBuffer = device->CreateStorageBuffer(WaterHeightfieldSimulation::kValueCount * sizeof(float));
			frame.descriptorSet = device->CreateDescriptorSet(kLayoutName);
			if (!frame.uniformBuffer.IsValid() || !frame.heightBuffer.IsValid() || !frame.descriptorSet.IsValid())
				return false;
			device->UpdateDescriptorUniformBuffer(frame.descriptorSet, 0, frame.uniformBuffer, sizeof(WaterHeightfieldData));
			device->UpdateDescriptorStorageBuffer(frame.descriptorSet, 1, frame.heightBuffer, WaterHeightfieldSimulation::kValueCount * sizeof(float));
		}

		m_resourcesInitialized = true;
		return true;
	}

	void WaterHeightfieldPrototypePass::Execute(RenderPassContext& ctx)
	{
		const auto& settings = RenderSettings::Get();
		if (!settings.enableWaterHeightfieldPrototype)
		{
			// Disabled frames do not touch the device, allocate resources, or record
			// commands. Clearing m_wasEnabled forces Reset before the next active
			// frame, so retaining this private history cannot leak into it.
			m_wasEnabled = false;
			return;
		}

		// Issue #60: when the editor viewport is active, the swapchain is
		// cleared by EditorPass after this pass runs, so rendering here would
		// be discarded. Skip the prototype overlay in editor mode — it writes
		// directly to the swapchain and has not been ported to the offscreen
		// viewport target yet.
		if (ctx.editorViewportActive)
			return;

		if (!ctx.renderingDevice || !ctx.resourceManager || ctx.viewportWidth == 0 || ctx.viewportHeight == 0 ||
			ctx.frameIndex >= ctx.renderingDevice->GetMaxFramesInFlight())
			return;
		if (!EnsureResources(ctx))
			return;

		const Vector2 cameraXZ(ctx.cameraPosition.GetX(), ctx.cameraPosition.GetZ());
		if (!m_wasEnabled || !m_simulation.IsInitialized())
			m_simulation.Reset(cameraXZ);
		else
			m_simulation.Reproject(cameraXZ);
		m_wasEnabled = true;

		const bool pointerActive = settings.waterHeightfieldRightMouseActive;
		const bool pointerPressed = settings.waterHeightfieldRightMousePressed;
		if (pointerPressed || pointerActive)
		{
			const float mouseX = pointerPressed ? settings.waterHeightfieldRightMousePressX : settings.waterHeightfieldMouseX;
			const float mouseY = pointerPressed ? settings.waterHeightfieldRightMousePressY : settings.waterHeightfieldMouseY;
			const Vector2 ndc = WaterHeightfieldMouseToNdc(mouseX, mouseY, settings.windowLogicalWidth, settings.windowLogicalHeight, ctx.viewportWidth, ctx.viewportHeight);
			Vector2 worldXZ{};
			if (TryIntersectWaterHeightfieldPlane(ctx.inverseViewProj, ndc, settings.waterLevel, worldXZ) &&
				WaterHeightfieldGridContains(m_simulation.GetOrigin(), m_simulation.GetCellSize(), WaterHeightfieldSimulation::kCells, worldXZ))
			{
				const float strength = pointerPressed ? kClickImpulseStrength : kHoldImpulseStrengthPerSecond * std::max(ctx.deltaTime, 0.0f);
				m_simulation.ApplyImpulse(worldXZ, strength);
			}
		}
		m_simulation.Step(ctx.deltaTime);

		FrameResources&		 frame = m_frames[ctx.frameIndex];
		WaterHeightfieldData data{};
		data.viewProj = ctx.unjitteredViewProj;
		data.grid = Vector4(m_simulation.GetOrigin().GetX(), m_simulation.GetOrigin().GetY(), m_simulation.GetCellSize(), static_cast<float>(WaterHeightfieldSimulation::kVerticesPerSide));
		data.water = Vector4(settings.waterLevel, ctx.elapsedTime, 1.0f, (pointerActive || pointerPressed) ? 1.0f : 0.0f);
		constexpr std::size_t heightBytes = WaterHeightfieldSimulation::kValueCount * sizeof(float);
		if (!ctx.renderingDevice->CopyDataToBuffer(frame.uniformBuffer, &data, sizeof(data)) ||
			!ctx.renderingDevice->CopyDataToBuffer(frame.heightBuffer, m_simulation.GetHeights().data(), heightBytes) ||
			!ctx.renderingDevice->FlushBuffer(frame.uniformBuffer, 0, sizeof(data)) || !ctx.renderingDevice->FlushBuffer(frame.heightBuffer, 0, heightBytes))
			return;

		DrawPacket packet{};
		packet.pipeline = m_pipeline;
		packet.pipelineLayout = m_pipelineLayout;
		packet.vertexBuffer = m_vertexBuffer;
		packet.indexBuffer = m_indexBuffer;
		packet.indexCount = m_indexCount;
		packet.descriptorSets[0] = frame.descriptorSet;
		packet.descriptorSetCount = 1;
		m_drawStream.Reset(1);
		m_drawStream.Draw(packet);

		ColorAttachmentDesc colorAttachment{};
		colorAttachment.useSwapChainImage = true;
		colorAttachment.swapChainImageIndex = ctx.swapChainImageIndex;
		colorAttachment.loadOp = LoadOp::Load;
		colorAttachment.storeOp = StoreOp::Store;
		RenderPassDescriptor passDesc{};
		passDesc.colorAttachments = {colorAttachment};
		passDesc.width = ctx.viewportWidth;
		passDesc.height = ctx.viewportHeight;

		ctx.renderingDevice->BeginRenderPass(passDesc);
		ctx.renderingDevice->ExecuteDrawStream(m_drawStream.Build());
		ctx.renderingDevice->EndRenderPass();
	}

	void WaterHeightfieldPrototypePass::DestroyResources() noexcept
	{
		if (!m_renderingDevice)
			return;
		auto destroySet = [&](Handle& handle) {
			if (!handle.IsValid())
				return;
			try
			{
				m_renderingDevice->DestroyDescriptorSet(handle);
			}
			catch (...)
			{}
			handle = {};
		};
		auto destroyBuffer = [&](Handle& handle) {
			if (!handle.IsValid())
				return;
			try
			{
				m_renderingDevice->DestroyBuffer(handle);
			}
			catch (...)
			{}
			handle = {};
		};
		for (FrameResources& frame : m_frames)
		{
			destroySet(frame.descriptorSet);
			destroyBuffer(frame.uniformBuffer);
			destroyBuffer(frame.heightBuffer);
		}
		destroyBuffer(m_vertexBuffer);
		destroyBuffer(m_indexBuffer);
		m_frames.clear();
		m_pipeline = {};
		m_indexCount = 0;
		m_resourcesInitialized = false;
		// Named layouts belong to the device and are reused on the next retry;
		// their initialization flags deliberately remain set.
		m_wasEnabled = false;
		m_renderingDevice = nullptr;
	}
}
