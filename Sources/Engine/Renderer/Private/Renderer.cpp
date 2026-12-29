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

#include "Renderer/Renderer.hpp"
#include "Renderer/RenderSettings.hpp"
#include "Renderer/LightSelection.hpp"
#include "Renderer/WaterCoverage.hpp"
#include "Renderer/WaterTransparentRouting.hpp"

#include "Passes/DeferredLightingPass.hpp"
#include "Passes/FfxShadowDenoiser.hpp"
#include "Passes/AOPass.hpp"
#include "Passes/EditorPass.hpp"
#include "Passes/ForwardOpaquePass.hpp"
#include "Passes/ForwardTransparentPass.hpp"
#include "Passes/GBufferPass.hpp"
#include "Passes/PostProcessPass.hpp"
#include "Passes/RTShadowPass.hpp"
#include "Passes/ScreenSpaceShadowPass.hpp"
#include "Passes/SkyAtmospherePass.hpp"
#include "Passes/WaterPass.hpp"
#include "Passes/WaterHeightfieldPrototypePass.hpp"
#include "Passes/WaterReflectionPass.hpp"
#include "Passes/WaterRefractionPass.hpp"

#include <Common/Logger.hpp>
#include <Common/Metrics.hpp>
#include <Data/Graphics/DynamicUniformData.hpp>
#include <Data/Graphics/GlobalUniformData.hpp>
#include <Data/Graphics/VertexData.hpp>
#include <Math/Frustum.hpp>
#include <RenderingDevice/Blueprint/PipelineLayoutBlueprint.hpp>
#include <RenderingDevice/BufferDescription.hpp>
#include <RenderingDevice/DrawStream.hpp>
#include <RenderingDevice/RenderingDevice.hpp>
#include <RenderingDevice/Types.hpp>
#include <RenderingDevice/VertexLayout.hpp>
#include <ResourceManager/PipelineBlueprint.hpp>
#include <ResourceManager/ResourceManager.hpp>
#include <ResourceManager/ResourceManager_Types.hpp>
#include <Scene/Scene.hpp>
#include <Scene/SceneObject.hpp>
#include <Scene/SceneObject_Components.hpp>
#include <algorithm>
#include <array>

namespace BetterThanNothing
{
	// GPU buffer capacity ceiling; the actual uploaded count is the live
	// RenderSettings::maxPointLights value (nearest-to-camera selection) on the
	// tiled path, or every frustum-passing light on the light BVH path.
	constexpr uint32_t MAX_LIGHT_CAPACITY = 16384;
	constexpr uint32_t LIGHT_TILE_SIZE_PX = 16;
	// Tiles that exceed this fall back to the full light list (overflow flag in
	// light_cull.comp) instead of dropping lights.
	constexpr uint32_t MAX_LIGHTS_PER_TILE = 256;
	// Nearest-N selection hysteresis: a light selected by the previous upload has
	// its distance sort key scaled by this factor, so lights hovering around the
	// cap boundary do not pop in and out between frames.
	constexpr float LIGHT_SELECTION_HYSTERESIS_KEEP = 0.5f;

	Renderer::Renderer(RenderingDevice* renderingDevice, ResourceManager* resourceManager, Editor* editor)
		: m_renderingDevice(renderingDevice), m_resourceManager(resourceManager), m_editor(editor)
	{
		m_rtSupported = m_renderingDevice->IsRayQuerySupported();
		RenderSettings::Get().rtSupported = m_rtSupported;
		if (!m_rtSupported && RenderSettings::Get().aoMode == EAOMode::RTAO)
			RenderSettings::Get().aoMode = EAOMode::GTAO;

		const uint32_t maxFrames = m_renderingDevice->GetMaxFramesInFlight();
		m_tlasHandles.resize(maxFrames);
		m_tlasScratchBuffers.resize(maxFrames);
		m_tlasInstanceBuffers.resize(maxFrames);

		// Set 0: Global per-frame uniforms (camera + directional light + counts).
		// Binding 1 is a tiny per-view clip plane for offscreen water targets;
		// keeping it separate preserves the established GlobalUniformData layout.
		const std::array<DescriptorBindingDesc, 2> globalBindings = {{
			{.binding = 0, .type = DescriptorType::UniformBuffer, .count = 1, .stages = ShaderStageFlags::Vertex | ShaderStageFlags::Fragment | ShaderStageFlags::Compute},
			{.binding = 1, .type = DescriptorType::UniformBuffer, .count = 1, .stages = ShaderStageFlags::Vertex | ShaderStageFlags::Fragment | ShaderStageFlags::Compute},
		}};
		m_renderingDevice->CreateDescriptorSetLayout("GlobalUniforms", globalBindings);

		// Set 1: Material textures + UBO (0 = albedo, 1 = normal, 2 = metallicRoughness,
		// 3 = occlusion/AO, 4 = MaterialUniformData)
		const std::array<DescriptorBindingDesc, 5> materialBindings = {{
			{.binding = 0, .type = DescriptorType::CombinedImageSampler, .count = 1, .stages = ShaderStageFlags::Fragment},
			{.binding = 1, .type = DescriptorType::CombinedImageSampler, .count = 1, .stages = ShaderStageFlags::Fragment},
			{.binding = 2, .type = DescriptorType::CombinedImageSampler, .count = 1, .stages = ShaderStageFlags::Fragment},
			{.binding = 3, .type = DescriptorType::CombinedImageSampler, .count = 1, .stages = ShaderStageFlags::Fragment},
			{.binding = 4, .type = DescriptorType::UniformBuffer, .count = 1, .stages = ShaderStageFlags::Fragment},
		}};
		m_renderingDevice->CreateDescriptorSetLayout("Material", materialBindings);

		// Set 2: light SSBO (binding 0) + the per-tile light lists built by the
		// cull compute pass (bindings 1/2), so forward passes can use the same
		// culled lists as the deferred lighting pass. Binding 3 is the TLAS for
		// opt-in per-light ray-traced shadow rays (RT Light Shadows setting).
		const std::array<DescriptorBindingDesc, 4> pointLightBindings = {{
			{.binding = 0, .type = DescriptorType::StorageBuffer, .count = 1, .stages = ShaderStageFlags::Fragment},
			{.binding = 1, .type = DescriptorType::StorageBuffer, .count = 1, .stages = ShaderStageFlags::Fragment},
			{.binding = 2, .type = DescriptorType::StorageBuffer, .count = 1, .stages = ShaderStageFlags::Fragment},
			{.binding = 3, .type = DescriptorType::AccelerationStructure, .count = 1, .stages = ShaderStageFlags::Fragment},
		}};
		m_renderingDevice->CreateDescriptorSetLayout("PointLights", pointLightBindings);

		// Set 3: atmosphere and split-sum IBL for forward PBR materials
		const std::array<DescriptorBindingDesc, 4> forwardIblBindings = {{
			{.binding = 0, .type = DescriptorType::CombinedImageSampler, .count = 1, .stages = ShaderStageFlags::Fragment},
			{.binding = 1, .type = DescriptorType::CombinedImageSampler, .count = 1, .stages = ShaderStageFlags::Fragment},
			{.binding = 2, .type = DescriptorType::CombinedImageSampler, .count = 1, .stages = ShaderStageFlags::Fragment},
			{.binding = 3, .type = DescriptorType::CombinedImageSampler, .count = 1, .stages = ShaderStageFlags::Fragment},
		}};
		m_renderingDevice->CreateDescriptorSetLayout("ForwardIBL", forwardIblBindings);

		m_renderingDevice->CreatePipelineLayout("Forward", [&](PipelineLayoutBlueprint* blueprint) {
			blueprint->AddDescriptorSetLayout("GlobalUniforms");
			blueprint->AddDescriptorSetLayout("Material");
			blueprint->AddDescriptorSetLayout("PointLights");
			blueprint->AddPushConstant<DynamicUniformData>(EShaderType::Vertex);
		});
		m_renderingDevice->CreatePipelineLayout("Forward::PBR", [&](PipelineLayoutBlueprint* blueprint) {
			blueprint->AddDescriptorSetLayout("GlobalUniforms");
			blueprint->AddDescriptorSetLayout("Material");
			blueprint->AddDescriptorSetLayout("PointLights");
			blueprint->AddDescriptorSetLayout("ForwardIBL");
			blueprint->AddPushConstant<DynamicUniformData>(EShaderType::Vertex);
		});

		const VertexLayout vertexLayout = {VertexType::Float3, VertexType::Float3, VertexType::Float2, VertexType::Float3};

		const auto vertShader = m_resourceManager->LoadShader("Shaders/main/main.vert");
		const auto fragShader = m_resourceManager->LoadShader("Shaders/main/main.frag");

		m_resourceManager->CreatePipeline("Forward::Opaque", [&](PipelineBlueprint* blueprint) {
			blueprint->SetVertexLayout(vertexLayout)
				->AddShader(vertShader)
				->AddShader(fragShader)
				->SetPipelineLayout("Forward::PBR")
				->SetDepthTest(true)
				->SetDepthWrite(true)
				->SetBlendEnable(false)
				->SetAlphaToCoverage(true);
		});

		m_resourceManager->CreatePipeline("Forward::Transparent", [&](PipelineBlueprint* blueprint) {
			blueprint->SetVertexLayout(vertexLayout)
				->AddShader(vertShader)
				->AddShader(fragShader)
				->SetPipelineLayout("Forward::PBR")
				->SetColorFormat(TextureFormat::R16G16B16A16_SFLOAT)
				->SetDepthFormat(TextureFormat::D32_SFLOAT)
				->SetUseMsaa(false)
				->SetDepthTest(true)
				->SetDepthWrite(false)
				->SetBlendEnable(true)
				->SetAlphaToCoverage(false);
		});

		// Double-sided variant of the forward transparent pipeline (glTF doubleSided).
		m_resourceManager->CreatePipeline("Forward::TransparentDoubleSided", [&](PipelineBlueprint* blueprint) {
			blueprint->SetVertexLayout(vertexLayout)
				->AddShader(vertShader)
				->AddShader(fragShader)
				->SetPipelineLayout("Forward::PBR")
				->SetColorFormat(TextureFormat::R16G16B16A16_SFLOAT)
				->SetDepthFormat(TextureFormat::D32_SFLOAT)
				->SetUseMsaa(false)
				->SetDepthTest(true)
				->SetDepthWrite(false)
				->SetBlendEnable(true)
				->SetAlphaToCoverage(false)
				->SetCullMode(CullMode::None);
		});

		const auto gbufferVert = m_resourceManager->LoadShader("Shaders/gbuffer/gbuffer.vert");
		const auto gbufferFrag = m_resourceManager->LoadShader("Shaders/gbuffer/gbuffer.frag");
		const std::vector<TextureFormat> gbufferFormats = {
			TextureFormat::R8G8B8A8_UNORM,
			TextureFormat::R16G16_SFLOAT,
			TextureFormat::R8G8B8A8_UNORM,
			TextureFormat::R16G16_SFLOAT,
			TextureFormat::R16G16B16A16_SFLOAT,
		};

		m_resourceManager->CreatePipeline("GBuffer::Opaque", [&](PipelineBlueprint* blueprint) {
			blueprint->SetVertexLayout(vertexLayout)
				->AddShader(gbufferVert)
				->AddShader(gbufferFrag)
				->SetPipelineLayout("Forward")
				->SetColorFormats(gbufferFormats)
				->SetDepthFormat(TextureFormat::D32_SFLOAT)
				->SetUseMsaa(false)
				->SetBlendEnable(false)
				->SetAlphaToCoverage(false)
				->SetDepthTest(true)
				->SetDepthWrite(true)
				->SetCullMode(CullMode::Back);
		});

		// Double-sided variant of the opaque gbuffer pipeline (glTF doubleSided materials,
		// e.g. the candle flames): same shaders and formats, but no back-face culling.
		m_resourceManager->CreatePipeline("GBuffer::OpaqueDoubleSided", [&](PipelineBlueprint* blueprint) {
			blueprint->SetVertexLayout(vertexLayout)
				->AddShader(gbufferVert)
				->AddShader(gbufferFrag)
				->SetPipelineLayout("Forward")
				->SetColorFormats(gbufferFormats)
				->SetDepthFormat(TextureFormat::D32_SFLOAT)
				->SetUseMsaa(false)
				->SetBlendEnable(false)
				->SetAlphaToCoverage(false)
				->SetDepthTest(true)
				->SetDepthWrite(true)
				->SetCullMode(CullMode::None);
		});

		m_resourceManager->CreatePipeline("GBuffer::Masked", [&](PipelineBlueprint* blueprint) {
			blueprint->SetVertexLayout(vertexLayout)
				->AddShader(gbufferVert)
				->AddShader(gbufferFrag)
				->SetPipelineLayout("Forward")
				->SetColorFormats(gbufferFormats)
				->SetDepthFormat(TextureFormat::D32_SFLOAT)
				->SetUseMsaa(false)
				->SetBlendEnable(false)
				->SetAlphaToCoverage(false)
				->SetDepthTest(true)
				->SetDepthWrite(true)
				->SetCullMode(CullMode::None);
		});

		std::array<DescriptorBindingDesc, 24> terrainBindings{};
		for (uint32_t b = 0; b < 24u; ++b)
			terrainBindings[b] = {.binding = b, .type = DescriptorType::CombinedImageSampler, .count = 1, .stages = ShaderStageFlags::Fragment};
		m_renderingDevice->CreateDescriptorSetLayout("TerrainMaterial", terrainBindings);
		m_renderingDevice->CreatePipelineLayout("GBuffer::Terrain", [&](PipelineLayoutBlueprint* blueprint) {
			blueprint->AddDescriptorSetLayout("GlobalUniforms");
			blueprint->AddDescriptorSetLayout("TerrainMaterial");
			blueprint->AddPushConstant<DynamicUniformData>(EShaderType::Vertex);
		});
		const auto terrainFrag = m_resourceManager->LoadShader("Shaders/gbuffer/terrain_gbuffer.frag");
		m_resourceManager->CreatePipeline("GBuffer::Terrain", [&](PipelineBlueprint* blueprint) {
			blueprint->SetVertexLayout(vertexLayout)
				->AddShader(gbufferVert)
				->AddShader(terrainFrag)
				->SetPipelineLayout("GBuffer::Terrain")
				->SetColorFormats(gbufferFormats)
				->SetDepthFormat(TextureFormat::D32_SFLOAT)
				->SetUseMsaa(false)
				->SetBlendEnable(false)
				->SetAlphaToCoverage(false)
				->SetDepthTest(true)
				->SetDepthWrite(true)
				->SetCullMode(CullMode::Back);
		});

		m_renderingDevice->CreatePipelineLayout("GBuffer::Grass", [&](PipelineLayoutBlueprint* blueprint) {
			blueprint->AddDescriptorSetLayout("GlobalUniforms");
			blueprint->AddPushConstant<DynamicUniformData>(EShaderType::Vertex);
		});
		const auto grassVert = m_resourceManager->LoadShader("Shaders/gbuffer/grass_gbuffer.vert");
		const auto grassFrag = m_resourceManager->LoadShader("Shaders/gbuffer/grass_gbuffer.frag");
		m_resourceManager->CreatePipeline("GBuffer::Grass", [&](PipelineBlueprint* blueprint) {
			blueprint->SetVertexLayout(vertexLayout)
				->AddShader(grassVert)
				->AddShader(grassFrag)
				->SetPipelineLayout("GBuffer::Grass")
				->SetColorFormats(gbufferFormats)
				->SetDepthFormat(TextureFormat::D32_SFLOAT)
				->SetUseMsaa(false)
				->SetBlendEnable(false)
				->SetAlphaToCoverage(false)
				->SetDepthTest(true)
				->SetDepthWrite(true)
				->SetCullMode(CullMode::None);
		});

		const std::array<DescriptorBindingDesc, 18> deferredBindings = {{
			{.binding = 0, .type = DescriptorType::CombinedImageSampler, .count = 1, .stages = ShaderStageFlags::Compute},
			{.binding = 1, .type = DescriptorType::CombinedImageSampler, .count = 1, .stages = ShaderStageFlags::Compute},
			{.binding = 2, .type = DescriptorType::CombinedImageSampler, .count = 1, .stages = ShaderStageFlags::Compute},
			{.binding = 3, .type = DescriptorType::CombinedImageSampler, .count = 1, .stages = ShaderStageFlags::Compute},
			{.binding = 4, .type = DescriptorType::CombinedImageSampler, .count = 1, .stages = ShaderStageFlags::Compute},
			{.binding = 5, .type = DescriptorType::StorageBuffer, .count = 1, .stages = ShaderStageFlags::Compute},
			{.binding = 6, .type = DescriptorType::StorageImage, .count = 1, .stages = ShaderStageFlags::Compute},
			{.binding = 7, .type = DescriptorType::CombinedImageSampler, .count = 1, .stages = ShaderStageFlags::Compute},
			{.binding = 8, .type = DescriptorType::CombinedImageSampler, .count = 1, .stages = ShaderStageFlags::Compute},
			{.binding = 9, .type = DescriptorType::CombinedImageSampler, .count = 1, .stages = ShaderStageFlags::Compute},
			{.binding = 10, .type = DescriptorType::CombinedImageSampler, .count = 1, .stages = ShaderStageFlags::Compute},
			{.binding = 11, .type = DescriptorType::CombinedImageSampler, .count = 1, .stages = ShaderStageFlags::Compute},
			{.binding = 12, .type = DescriptorType::CombinedImageSampler, .count = 1, .stages = ShaderStageFlags::Compute},
			{.binding = 13, .type = DescriptorType::CombinedImageSampler, .count = 1, .stages = ShaderStageFlags::Compute},
			{.binding = 14, .type = DescriptorType::StorageBuffer, .count = 1, .stages = ShaderStageFlags::Compute},
			{.binding = 15, .type = DescriptorType::StorageBuffer, .count = 1, .stages = ShaderStageFlags::Compute},
			{.binding = 16, .type = DescriptorType::CombinedImageSampler, .count = 1, .stages = ShaderStageFlags::Compute},
			{.binding = 17, .type = DescriptorType::AccelerationStructure, .count = 1, .stages = ShaderStageFlags::Compute},
		}};
		m_renderingDevice->CreateDescriptorSetLayout("DeferredLighting", deferredBindings);

		m_renderingDevice->CreatePipelineLayout("DeferredLighting", [&](PipelineLayoutBlueprint* blueprint) {
			blueprint->AddDescriptorSetLayout("GlobalUniforms");
			blueprint->AddDescriptorSetLayout("DeferredLighting");
		});

		const auto deferredComp = m_resourceManager->LoadShader("Shaders/deferred/deferred_lighting.comp");
		m_resourceManager->CreateComputePipeline("Deferred::Lighting", deferredComp, "DeferredLighting");

		const auto lightCullComp = m_resourceManager->LoadShader("Shaders/deferred/light_cull.comp");
		m_resourceManager->CreateComputePipeline("Deferred::LightCull", lightCullComp, "DeferredLighting");

		SamplerDescription computeSamplerDesc{};
		computeSamplerDesc.magFilter = SamplerFilter::Nearest;
		computeSamplerDesc.minFilter = SamplerFilter::Nearest;
		computeSamplerDesc.addressModeU = SamplerAddressMode::ClampToEdge;
		computeSamplerDesc.addressModeV = SamplerAddressMode::ClampToEdge;
		computeSamplerDesc.addressModeW = SamplerAddressMode::ClampToEdge;
		m_computeNearestSampler = m_renderingDevice->GetOrCreateTextureSampler(computeSamplerDesc);

		SamplerDescription linearClampDesc{};
		linearClampDesc.magFilter = SamplerFilter::Linear;
		linearClampDesc.minFilter = SamplerFilter::Linear;
		linearClampDesc.addressModeU = SamplerAddressMode::ClampToEdge;
		linearClampDesc.addressModeV = SamplerAddressMode::ClampToEdge;
		linearClampDesc.addressModeW = SamplerAddressMode::ClampToEdge;
		m_linearClampSampler = m_renderingDevice->GetOrCreateTextureSampler(linearClampDesc);

		SamplerDescription foamSamplerDesc{};
		foamSamplerDesc.magFilter = SamplerFilter::Linear;
		foamSamplerDesc.minFilter = SamplerFilter::Linear;
		foamSamplerDesc.mipmapMode = SamplerMipmapMode::Linear;
		foamSamplerDesc.addressModeU = SamplerAddressMode::Repeat;
		foamSamplerDesc.addressModeV = SamplerAddressMode::Repeat;
		foamSamplerDesc.addressModeW = SamplerAddressMode::Repeat;
		m_waterFoamSampler = m_renderingDevice->GetOrCreateTextureSampler(foamSamplerDesc);

		m_pointBorderWhiteSampler = m_renderingDevice->GetOrCreateTextureSampler(MakePointBorderWhiteSamplerDesc());

		const std::array<DescriptorBindingDesc, 5> taaBindings = {{
			{.binding = 0, .type = DescriptorType::CombinedImageSampler, .count = 1, .stages = ShaderStageFlags::Compute},
			{.binding = 1, .type = DescriptorType::CombinedImageSampler, .count = 1, .stages = ShaderStageFlags::Compute},
			{.binding = 2, .type = DescriptorType::CombinedImageSampler, .count = 1, .stages = ShaderStageFlags::Compute},
			{.binding = 3, .type = DescriptorType::CombinedImageSampler, .count = 1, .stages = ShaderStageFlags::Compute},
			{.binding = 4, .type = DescriptorType::StorageImage, .count = 1, .stages = ShaderStageFlags::Compute},
		}};
		m_renderingDevice->CreateDescriptorSetLayout("PostProcess::TAA", taaBindings);
		m_renderingDevice->CreatePipelineLayout("PostProcess::TAA", [&](PipelineLayoutBlueprint* blueprint) {
			blueprint->AddDescriptorSetLayout("GlobalUniforms");
			blueprint->AddDescriptorSetLayout("PostProcess::TAA");
		});
		const auto taaComp = m_resourceManager->LoadShader("Shaders/postprocess/taa.comp");
		m_resourceManager->CreateComputePipeline("PostProcess::TAA", taaComp, "PostProcess::TAA");

		const std::array<DescriptorBindingDesc, 2> rcasBindings = {{
			{.binding = 0, .type = DescriptorType::CombinedImageSampler, .count = 1, .stages = ShaderStageFlags::Compute},
			{.binding = 1, .type = DescriptorType::StorageImage, .count = 1, .stages = ShaderStageFlags::Compute},
		}};
		m_renderingDevice->CreateDescriptorSetLayout("PostProcess::RCAS", rcasBindings);
		m_renderingDevice->CreatePipelineLayout("PostProcess::RCAS", [&](PipelineLayoutBlueprint* blueprint) {
			blueprint->AddDescriptorSetLayout("PostProcess::RCAS");
			blueprint->AddPushConstant<RcasPushConstants>(EShaderType::Compute);
		});
		m_resourceManager->CreateComputePipeline(
			"PostProcess::RCAS",
			m_resourceManager->LoadShader("Shaders/postprocess/rcas.comp"),
			"PostProcess::RCAS"
		);

		// Bloom: half-res prefilter + separable blur, added in the tonemap shader.
		const std::array<DescriptorBindingDesc, 2> bloomBindings = {{
			{.binding = 0, .type = DescriptorType::CombinedImageSampler, .count = 1, .stages = ShaderStageFlags::Compute},
			{.binding = 1, .type = DescriptorType::StorageImage, .count = 1, .stages = ShaderStageFlags::Compute},
		}};
		m_renderingDevice->CreateDescriptorSetLayout("PostProcess::Bloom", bloomBindings);
		m_renderingDevice->CreatePipelineLayout("PostProcess::Bloom", [&](PipelineLayoutBlueprint* blueprint) {
			blueprint->AddDescriptorSetLayout("PostProcess::Bloom");
			blueprint->AddPushConstant<BloomPushConstants>(EShaderType::Compute);
		});
		m_resourceManager->CreateComputePipeline(
			"PostProcess::BloomPrefilter",
			m_resourceManager->LoadShader("Shaders/postprocess/bloom_prefilter.comp"),
			"PostProcess::Bloom"
		);
		m_resourceManager->CreateComputePipeline(
			"PostProcess::BloomBlur",
			m_resourceManager->LoadShader("Shaders/postprocess/bloom_blur.comp"),
			"PostProcess::Bloom"
		);

		// RT Shadow Trace
		if (m_renderingDevice->IsRayQuerySupported())
		{
			const std::array<DescriptorBindingDesc, 4> rtShadowTraceBindings = {{
				{.binding = 0, .type = DescriptorType::CombinedImageSampler, .count = 1, .stages = ShaderStageFlags::Compute},
				{.binding = 1, .type = DescriptorType::CombinedImageSampler, .count = 1, .stages = ShaderStageFlags::Compute},
				{.binding = 2, .type = DescriptorType::AccelerationStructure, .count = 1, .stages = ShaderStageFlags::Compute},
				{.binding = 3, .type = DescriptorType::StorageImage, .count = 1, .stages = ShaderStageFlags::Compute},
			}};
			m_renderingDevice->CreateDescriptorSetLayout("RTShadow::Trace", rtShadowTraceBindings);
			m_renderingDevice->CreatePipelineLayout("RTShadow::Trace", [&](PipelineLayoutBlueprint* blueprint) {
				blueprint->AddDescriptorSetLayout("GlobalUniforms");
				blueprint->AddDescriptorSetLayout("RTShadow::Trace");
				blueprint->AddPushConstant<RTShadowPushConstants>(EShaderType::Compute);
			});
			const auto rtShadowTraceComp = m_resourceManager->LoadShader("Shaders/rtshadows/rt_shadows.comp");
			m_resourceManager->CreateComputePipeline("RTShadow::Trace", rtShadowTraceComp, "RTShadow::Trace");
		}

		// Official AMD FidelityFX Shadow Denoiser (SDK 1.1.4 GPU algorithms).
		const std::array<DescriptorBindingDesc, 7> ffxPrepareBindings = {{
			{.binding = 0, .type = DescriptorType::CombinedImageSampler, .count = 1, .stages = ShaderStageFlags::Compute},
			{.binding = 1, .type = DescriptorType::StorageBuffer, .count = 1, .stages = ShaderStageFlags::Compute},
			{.binding = 2, .type = DescriptorType::StorageImage, .count = 1, .stages = ShaderStageFlags::Compute},
			{.binding = 3, .type = DescriptorType::StorageImage, .count = 1, .stages = ShaderStageFlags::Compute},
			{.binding = 4, .type = DescriptorType::StorageImage, .count = 1, .stages = ShaderStageFlags::Compute},
			{.binding = 5, .type = DescriptorType::StorageImage, .count = 1, .stages = ShaderStageFlags::Compute},
			{.binding = 6, .type = DescriptorType::StorageImage, .count = 1, .stages = ShaderStageFlags::Compute},
		}};
		m_renderingDevice->CreateDescriptorSetLayout("FfxShadows::Prepare", ffxPrepareBindings);
		m_renderingDevice->CreatePipelineLayout("FfxShadows::Prepare", [&](PipelineLayoutBlueprint* blueprint) {
			blueprint->AddDescriptorSetLayout("FfxShadows::Prepare");
			blueprint->AddPushConstant<FfxShadowsPreparePushConstants>(EShaderType::Compute);
		});
		m_resourceManager->CreateComputePipeline(
			"FfxShadows::Prepare",
			m_resourceManager->LoadShader("Shaders/rtshadows/ffx_shadows_prepare.comp"),
			"FfxShadows::Prepare");

		const std::array<DescriptorBindingDesc, 10> ffxClassifyBindings = {{
			{.binding = 0, .type = DescriptorType::CombinedImageSampler, .count = 1, .stages = ShaderStageFlags::Compute},
			{.binding = 1, .type = DescriptorType::CombinedImageSampler, .count = 1, .stages = ShaderStageFlags::Compute},
			{.binding = 2, .type = DescriptorType::CombinedImageSampler, .count = 1, .stages = ShaderStageFlags::Compute},
			{.binding = 3, .type = DescriptorType::CombinedImageSampler, .count = 1, .stages = ShaderStageFlags::Compute},
			{.binding = 4, .type = DescriptorType::CombinedImageSampler, .count = 1, .stages = ShaderStageFlags::Compute},
			{.binding = 5, .type = DescriptorType::CombinedImageSampler, .count = 1, .stages = ShaderStageFlags::Compute},
			{.binding = 6, .type = DescriptorType::StorageBuffer, .count = 1, .stages = ShaderStageFlags::Compute},
			{.binding = 7, .type = DescriptorType::StorageBuffer, .count = 1, .stages = ShaderStageFlags::Compute},
			{.binding = 8, .type = DescriptorType::StorageImage, .count = 1, .stages = ShaderStageFlags::Compute},
			{.binding = 9, .type = DescriptorType::StorageImage, .count = 1, .stages = ShaderStageFlags::Compute},
		}};
		m_renderingDevice->CreateDescriptorSetLayout("FfxShadows::TileClassification", ffxClassifyBindings);
		m_renderingDevice->CreatePipelineLayout("FfxShadows::TileClassification", [&](PipelineLayoutBlueprint* blueprint) {
			blueprint->AddDescriptorSetLayout("FfxShadows::TileClassification");
			blueprint->AddPushConstant<FfxShadowsTilePushConstants>(EShaderType::Compute);
		});
		m_resourceManager->CreateComputePipeline(
			"FfxShadows::TileClassification",
			m_resourceManager->LoadShader("Shaders/rtshadows/ffx_shadows_tile_classification.comp"),
			"FfxShadows::TileClassification");

		const std::array<DescriptorBindingDesc, 5> ffxFilterBindings = {{
			{.binding = 0, .type = DescriptorType::CombinedImageSampler, .count = 1, .stages = ShaderStageFlags::Compute},
			{.binding = 1, .type = DescriptorType::CombinedImageSampler, .count = 1, .stages = ShaderStageFlags::Compute},
			{.binding = 2, .type = DescriptorType::CombinedImageSampler, .count = 1, .stages = ShaderStageFlags::Compute},
			{.binding = 3, .type = DescriptorType::StorageBuffer, .count = 1, .stages = ShaderStageFlags::Compute},
			{.binding = 4, .type = DescriptorType::StorageImage, .count = 1, .stages = ShaderStageFlags::Compute},
		}};
		m_renderingDevice->CreateDescriptorSetLayout("FfxShadows::Filter", ffxFilterBindings);
		m_renderingDevice->CreatePipelineLayout("FfxShadows::Filter", [&](PipelineLayoutBlueprint* blueprint) {
			blueprint->AddDescriptorSetLayout("FfxShadows::Filter");
			blueprint->AddPushConstant<FfxShadowsFilterPushConstants>(EShaderType::Compute);
		});
		m_resourceManager->CreateComputePipeline(
			"FfxShadows::Filter",
			m_resourceManager->LoadShader("Shaders/rtshadows/ffx_shadows_filter.comp"),
			"FfxShadows::Filter");

		// Bend Studio Screen-Space Shadows
		const std::array<DescriptorBindingDesc, 2> sssBindings = {{
			{.binding = 0, .type = DescriptorType::CombinedImageSampler, .count = 1, .stages = ShaderStageFlags::Compute},
			{.binding = 1, .type = DescriptorType::StorageImage, .count = 1, .stages = ShaderStageFlags::Compute},
		}};
		m_renderingDevice->CreateDescriptorSetLayout("SSS::Bend", sssBindings);
		m_renderingDevice->CreatePipelineLayout("SSS::Bend", [&](PipelineLayoutBlueprint* blueprint) {
			blueprint->AddDescriptorSetLayout("SSS::Bend");
			blueprint->AddPushConstant<BendSSSPushConstants>(EShaderType::Compute);
		});
		const auto bendSssComp = m_resourceManager->LoadShader("Shaders/rtshadows/bend_sss.comp");
		m_resourceManager->CreateComputePipeline("SSS::Bend", bendSssComp, "SSS::Bend");

		// Ambient Occlusion (RTAO and GTAO, both followed by the common AMD denoiser)
		if (m_renderingDevice->IsRayQuerySupported())
		{
			const std::array<DescriptorBindingDesc, 5> rtaoBindings = {{
				{.binding = 0, .type = DescriptorType::CombinedImageSampler, .count = 1, .stages = ShaderStageFlags::Compute},
				{.binding = 1, .type = DescriptorType::CombinedImageSampler, .count = 1, .stages = ShaderStageFlags::Compute},
				{.binding = 2, .type = DescriptorType::AccelerationStructure, .count = 1, .stages = ShaderStageFlags::Compute},
				{.binding = 3, .type = DescriptorType::StorageImage, .count = 1, .stages = ShaderStageFlags::Compute},
				{.binding = 4, .type = DescriptorType::CombinedImageSampler, .count = 1, .stages = ShaderStageFlags::Compute},
			}};
			m_renderingDevice->CreateDescriptorSetLayout("AO::RTAO", rtaoBindings);
			m_renderingDevice->CreatePipelineLayout("AO::RTAO", [&](PipelineLayoutBlueprint* blueprint) {
				blueprint->AddDescriptorSetLayout("GlobalUniforms");
				blueprint->AddDescriptorSetLayout("AO::RTAO");
				blueprint->AddPushConstant<AOPushConstants>(EShaderType::Compute);
			});
			const auto rtaoComp = m_resourceManager->LoadShader("Shaders/ao/rtao.comp");
			m_resourceManager->CreateComputePipeline("AO::RTAO", rtaoComp, "AO::RTAO");
		}

		const std::array<DescriptorBindingDesc, 4> gtaoBindings = {{
			{.binding = 0, .type = DescriptorType::CombinedImageSampler, .count = 1, .stages = ShaderStageFlags::Compute},
			{.binding = 1, .type = DescriptorType::CombinedImageSampler, .count = 1, .stages = ShaderStageFlags::Compute},
			{.binding = 2, .type = DescriptorType::StorageImage, .count = 1, .stages = ShaderStageFlags::Compute},
			{.binding = 3, .type = DescriptorType::CombinedImageSampler, .count = 1, .stages = ShaderStageFlags::Compute},
		}};
		m_renderingDevice->CreateDescriptorSetLayout("AO::GTAO", gtaoBindings);
		m_renderingDevice->CreatePipelineLayout("AO::GTAO", [&](PipelineLayoutBlueprint* blueprint) {
			blueprint->AddDescriptorSetLayout("GlobalUniforms");
			blueprint->AddDescriptorSetLayout("AO::GTAO");
			blueprint->AddPushConstant<AOPushConstants>(EShaderType::Compute);
		});
		const auto gtaoComp = m_resourceManager->LoadShader("Shaders/ao/gtao.comp");
		m_resourceManager->CreateComputePipeline("AO::GTAO", gtaoComp, "AO::GTAO");

		// Continuous AO denoiser (mean+variance temporal reprojection followed by
		// variance-guided A-Trous steps 1/2/4). Replaces the Bernoulli conversion
		// that previously fed the AMD shadow denoiser with binary AO samples.
		const std::array<DescriptorBindingDesc, 8> aoDenoiseBindings = {{
			{.binding = 0, .type = DescriptorType::CombinedImageSampler, .count = 1, .stages = ShaderStageFlags::Compute},
			{.binding = 1, .type = DescriptorType::CombinedImageSampler, .count = 1, .stages = ShaderStageFlags::Compute},
			{.binding = 2, .type = DescriptorType::CombinedImageSampler, .count = 1, .stages = ShaderStageFlags::Compute},
			{.binding = 3, .type = DescriptorType::CombinedImageSampler, .count = 1, .stages = ShaderStageFlags::Compute},
			{.binding = 4, .type = DescriptorType::CombinedImageSampler, .count = 1, .stages = ShaderStageFlags::Compute},
			{.binding = 5, .type = DescriptorType::CombinedImageSampler, .count = 1, .stages = ShaderStageFlags::Compute},
			{.binding = 6, .type = DescriptorType::CombinedImageSampler, .count = 1, .stages = ShaderStageFlags::Compute},
			{.binding = 7, .type = DescriptorType::StorageImage, .count = 1, .stages = ShaderStageFlags::Compute},
		}};
		m_renderingDevice->CreateDescriptorSetLayout("AO::Denoise", aoDenoiseBindings);
		m_renderingDevice->CreatePipelineLayout("AO::Denoise", [&](PipelineLayoutBlueprint* blueprint) {
			blueprint->AddDescriptorSetLayout("GlobalUniforms");
			blueprint->AddDescriptorSetLayout("AO::Denoise");
			blueprint->AddPushConstant<AODenoisePushConstants>(EShaderType::Compute);
		});
		const auto aoDenoiseComp = m_resourceManager->LoadShader("Shaders/ao/ao_denoise.comp");
		m_resourceManager->CreateComputePipeline("AO::Denoise", aoDenoiseComp, "AO::Denoise");

		// Hillaire Sky & IBL LUTs + Sky Render (matching test/full-pass)
		m_renderingDevice->CreateDescriptorSetLayout("Sky::BrdfLUT", DescriptorType::StorageImage, ShaderStageFlags::Compute);
		m_renderingDevice->CreatePipelineLayout("Sky::BrdfLUT", [&](PipelineLayoutBlueprint* blueprint) {
			blueprint->AddDescriptorSetLayout("Sky::BrdfLUT");
		});
		m_resourceManager->CreateComputePipeline("Sky::BrdfLUT", m_resourceManager->LoadShader("Shaders/sky/brdf_lut.comp"), "Sky::BrdfLUT");

		m_renderingDevice->CreateDescriptorSetLayout("Sky::TransmittanceLUT", DescriptorType::StorageImage, ShaderStageFlags::Compute);
		m_renderingDevice->CreatePipelineLayout("Sky::TransmittanceLUT", [&](PipelineLayoutBlueprint* blueprint) {
			blueprint->AddDescriptorSetLayout("GlobalUniforms");
			blueprint->AddDescriptorSetLayout("Sky::TransmittanceLUT");
		});
		m_resourceManager->CreateComputePipeline("Sky::TransmittanceLUT", m_resourceManager->LoadShader("Shaders/sky/transmittance_lut.comp"), "Sky::TransmittanceLUT");

		const std::array<DescriptorBindingDesc, 2> multiScatBindings = {{
			{.binding = 0, .type = DescriptorType::CombinedImageSampler, .count = 1, .stages = ShaderStageFlags::Compute},
			{.binding = 1, .type = DescriptorType::StorageImage, .count = 1, .stages = ShaderStageFlags::Compute},
		}};
		m_renderingDevice->CreateDescriptorSetLayout("Sky::MultiScatteringLUT", multiScatBindings);
		m_renderingDevice->CreatePipelineLayout("Sky::MultiScatteringLUT", [&](PipelineLayoutBlueprint* blueprint) {
			blueprint->AddDescriptorSetLayout("GlobalUniforms");
			blueprint->AddDescriptorSetLayout("Sky::MultiScatteringLUT");
		});
		m_resourceManager->CreateComputePipeline("Sky::MultiScatteringLUT", m_resourceManager->LoadShader("Shaders/sky/multiscattering_lut.comp"), "Sky::MultiScatteringLUT");

		const std::array<DescriptorBindingDesc, 3> skyViewBindings = {{
			{.binding = 0, .type = DescriptorType::CombinedImageSampler, .count = 1, .stages = ShaderStageFlags::Compute},
			{.binding = 1, .type = DescriptorType::CombinedImageSampler, .count = 1, .stages = ShaderStageFlags::Compute},
			{.binding = 2, .type = DescriptorType::StorageImage, .count = 1, .stages = ShaderStageFlags::Compute},
		}};
		m_renderingDevice->CreateDescriptorSetLayout("Sky::SkyViewLUT", skyViewBindings);
		m_renderingDevice->CreatePipelineLayout("Sky::SkyViewLUT", [&](PipelineLayoutBlueprint* blueprint) {
			blueprint->AddDescriptorSetLayout("GlobalUniforms");
			blueprint->AddDescriptorSetLayout("Sky::SkyViewLUT");
		});
		m_resourceManager->CreateComputePipeline("Sky::SkyViewLUT", m_resourceManager->LoadShader("Shaders/sky/skyview_lut.comp"), "Sky::SkyViewLUT");

		const std::array<DescriptorBindingDesc, 2> iblConvolveBindings = {{
			{.binding = 0, .type = DescriptorType::CombinedImageSampler, .count = 1, .stages = ShaderStageFlags::Compute},
			{.binding = 1, .type = DescriptorType::StorageImage, .count = 1, .stages = ShaderStageFlags::Compute},
		}};
		m_renderingDevice->CreateDescriptorSetLayout("Sky::IrradianceConvolve", iblConvolveBindings);
		m_renderingDevice->CreatePipelineLayout("Sky::IrradianceConvolve", [&](PipelineLayoutBlueprint* blueprint) {
			blueprint->AddDescriptorSetLayout("GlobalUniforms");
			blueprint->AddDescriptorSetLayout("Sky::IrradianceConvolve");
		});
		m_resourceManager->CreateComputePipeline("Sky::IrradianceConvolve", m_resourceManager->LoadShader("Shaders/sky/irradiance_convolve.comp"), "Sky::IrradianceConvolve");

		m_renderingDevice->CreateDescriptorSetLayout("Sky::PrefilterEnv", iblConvolveBindings);
		m_renderingDevice->CreatePipelineLayout("Sky::PrefilterEnv", [&](PipelineLayoutBlueprint* blueprint) {
			blueprint->AddDescriptorSetLayout("GlobalUniforms");
			blueprint->AddDescriptorSetLayout("Sky::PrefilterEnv");
		});
		m_resourceManager->CreateComputePipeline("Sky::PrefilterEnv", m_resourceManager->LoadShader("Shaders/sky/prefilter_env.comp"), "Sky::PrefilterEnv");

		const std::array<DescriptorBindingDesc, 5> skyRenderBindings = {{
			{.binding = 0, .type = DescriptorType::CombinedImageSampler, .count = 1, .stages = ShaderStageFlags::Compute},
			{.binding = 1, .type = DescriptorType::CombinedImageSampler, .count = 1, .stages = ShaderStageFlags::Compute},
			{.binding = 2, .type = DescriptorType::CombinedImageSampler, .count = 1, .stages = ShaderStageFlags::Compute},
			{.binding = 3, .type = DescriptorType::StorageImage, .count = 1, .stages = ShaderStageFlags::Compute},
			{.binding = 4, .type = DescriptorType::StorageImage, .count = 1, .stages = ShaderStageFlags::Compute},
		}};
		m_renderingDevice->CreateDescriptorSetLayout("Sky::Render", skyRenderBindings);
		m_renderingDevice->CreatePipelineLayout("Sky::Render", [&](PipelineLayoutBlueprint* blueprint) {
			blueprint->AddDescriptorSetLayout("GlobalUniforms");
			blueprint->AddDescriptorSetLayout("Sky::Render");
		});
		m_resourceManager->CreateComputePipeline("Sky::Render", m_resourceManager->LoadShader("Shaders/sky/sky_render.comp"), "Sky::Render");

		// Animated Water Surface: 0=depth, 1=sceneColor, 2=transmittance,
		// 3=irradiance, 4=prefilteredEnv, 5=brdf, 6=planar reflection,
		// 7=per-frame water view data, 8=refraction color, 9=refraction depth,
		// 10=foam history, 11=current persistent foam state,
		// 12=photographic foam detail texture.
		const std::array<DescriptorBindingDesc, 13> waterBindings = {{
			{.binding = 0, .type = DescriptorType::CombinedImageSampler, .count = 1, .stages = ShaderStageFlags::Fragment},
			{.binding = 1, .type = DescriptorType::CombinedImageSampler, .count = 1, .stages = ShaderStageFlags::Fragment},
			{.binding = 2, .type = DescriptorType::CombinedImageSampler, .count = 1, .stages = ShaderStageFlags::Fragment},
			{.binding = 3, .type = DescriptorType::CombinedImageSampler, .count = 1, .stages = ShaderStageFlags::Fragment},
			{.binding = 4, .type = DescriptorType::CombinedImageSampler, .count = 1, .stages = ShaderStageFlags::Fragment},
			{.binding = 5, .type = DescriptorType::CombinedImageSampler, .count = 1, .stages = ShaderStageFlags::Fragment},
			{.binding = 6, .type = DescriptorType::CombinedImageSampler, .count = 1, .stages = ShaderStageFlags::Fragment},
			{.binding = 7, .type = DescriptorType::UniformBuffer, .count = 1, .stages = ShaderStageFlags::Fragment},
			{.binding = 8, .type = DescriptorType::CombinedImageSampler, .count = 1, .stages = ShaderStageFlags::Fragment},
			{.binding = 9, .type = DescriptorType::CombinedImageSampler, .count = 1, .stages = ShaderStageFlags::Fragment},
			{.binding = 10, .type = DescriptorType::CombinedImageSampler, .count = 1, .stages = ShaderStageFlags::Fragment},
			{.binding = 11, .type = DescriptorType::CombinedImageSampler, .count = 1, .stages = ShaderStageFlags::Fragment},
			{.binding = 12, .type = DescriptorType::CombinedImageSampler, .count = 1, .stages = ShaderStageFlags::Fragment},
		}};
		m_renderingDevice->CreateDescriptorSetLayout("Water::Surface", waterBindings);
		m_renderingDevice->CreatePipelineLayout("Water::Surface", [&](PipelineLayoutBlueprint* blueprint) {
			blueprint->AddDescriptorSetLayout("GlobalUniforms");
			blueprint->AddDescriptorSetLayout("Water::Surface");
			blueprint->AddPushConstant<DynamicUniformData>(EShaderType::Vertex);
		});

		const std::array<DescriptorBindingDesc, 2> underwaterCompositeBindings = {{
			{.binding = 0, .type = DescriptorType::CombinedImageSampler, .count = 1, .stages = ShaderStageFlags::Fragment},
			{.binding = 1, .type = DescriptorType::CombinedImageSampler, .count = 1, .stages = ShaderStageFlags::Fragment},
		}};
		m_renderingDevice->CreateDescriptorSetLayout("Water::UnderwaterComposite", underwaterCompositeBindings);
		m_renderingDevice->CreatePipelineLayout("Water::UnderwaterComposite", [&](PipelineLayoutBlueprint* blueprint) {
			blueprint->AddDescriptorSetLayout("GlobalUniforms");
			blueprint->AddDescriptorSetLayout("Water::UnderwaterComposite");
		});

		const auto waterVert = m_resourceManager->LoadShader("Shaders/water/water.vert");
		const auto waterFrag = m_resourceManager->LoadShader("Shaders/water/water.frag");
		m_resourceManager->CreatePipeline("Water::Surface", [&](PipelineBlueprint* blueprint) {
			blueprint->SetVertexLayout(vertexLayout)
				->AddShader(waterVert)
				->AddShader(waterFrag)
				->SetPipelineLayout("Water::Surface")
				->SetColorFormat(TextureFormat::R16G16B16A16_SFLOAT)
				->SetDepthFormat(TextureFormat::D32_SFLOAT)
				->SetUseMsaa(false)
				->SetBlendEnable(true)
				->SetAlphaToCoverage(false)
				->SetDepthTest(true)
				->SetDepthWrite(false)
				->SetCullMode(CullMode::None);
		});

		// Persistent foam state pass. It shares the surface vertex layout and
		// descriptor layout but writes one R16F channel with blending disabled:
		// the fragment shader explicitly combines new foam and decayed history.
		const auto waterFoamFrag = m_resourceManager->LoadShader("Shaders/water/water_foam.frag");
		m_resourceManager->CreatePipeline("Water::Foam", [&](PipelineBlueprint* blueprint) {
			blueprint->SetVertexLayout(vertexLayout)
				->AddShader(waterVert)
				->AddShader(waterFoamFrag)
				->SetPipelineLayout("Water::Surface")
				->SetColorFormat(TextureFormat::R16_SFLOAT)
				->SetDepthFormat(TextureFormat::D32_SFLOAT)
				->SetUseMsaa(false)
				->SetBlendEnable(false)
				->SetAlphaToCoverage(false)
				->SetDepthTest(true)
				->SetDepthWrite(false)
				->SetCullMode(CullMode::None);
		});

		// Underwater surface uses the same water mesh, vertex layout, push constants
		// and descriptors as the above-water pass. It resolves overlapping wave
		// triangles into a dedicated color/depth target without blending; a single
		// fullscreen composite applies camera coverage exactly once afterwards.
		const auto waterUnderwaterFrag = m_resourceManager->LoadShader("Shaders/water/water_underwater.frag");
		m_resourceManager->CreatePipeline("Water::Underwater", [&](PipelineBlueprint* blueprint) {
			blueprint->SetVertexLayout(vertexLayout)
				->AddShader(waterVert)
				->AddShader(waterUnderwaterFrag)
				->SetPipelineLayout("Water::Surface")
				->SetColorFormat(TextureFormat::R16G16B16A16_SFLOAT)
				->SetDepthFormat(TextureFormat::D32_SFLOAT)
				->SetUseMsaa(false)
				->SetBlendEnable(false)
				->SetAlphaToCoverage(false)
				->SetDepthTest(true)
				->SetDepthWrite(true)
				->SetCullMode(CullMode::None);
		});

		const auto underwaterCompositeVert = m_resourceManager->LoadShader("Shaders/postprocess/tonemap.vert");
		const auto underwaterCompositeFrag = m_resourceManager->LoadShader("Shaders/water/water_underwater_composite.frag");
		m_resourceManager->CreatePipeline("Water::UnderwaterComposite", [&](PipelineBlueprint* blueprint) {
			blueprint->SetVertexLayout(VertexLayout{})
				->AddShader(underwaterCompositeVert)
				->AddShader(underwaterCompositeFrag)
				->SetPipelineLayout("Water::UnderwaterComposite")
				->SetColorFormat(TextureFormat::R16G16B16A16_SFLOAT)
				->SetDepthFormat(TextureFormat::Undefined)
				->SetUseMsaa(false)
				->SetBlendEnable(true)
				->SetAlphaToCoverage(false)
				->SetDepthTest(false)
				->SetDepthWrite(false)
				->SetCullMode(CullMode::None);
		});

		const std::array<DescriptorBindingDesc, 3> tonemapBindings = {{
			{.binding = 0, .type = DescriptorType::CombinedImageSampler, .count = 1, .stages = ShaderStageFlags::Fragment},
			{.binding = 1, .type = DescriptorType::CombinedImageSampler, .count = 1, .stages = ShaderStageFlags::Fragment},
			{.binding = 2, .type = DescriptorType::CombinedImageSampler, .count = 1, .stages = ShaderStageFlags::Fragment},
		}};
		m_renderingDevice->CreateDescriptorSetLayout("PostProcess::ToneMap", tonemapBindings);
		m_renderingDevice->CreatePipelineLayout("PostProcess::ToneMap", [&](PipelineLayoutBlueprint* blueprint) {
			blueprint->AddDescriptorSetLayout("GlobalUniforms");
			blueprint->AddDescriptorSetLayout("PostProcess::ToneMap");
		});
		const auto tonemapVert = m_resourceManager->LoadShader("Shaders/postprocess/tonemap.vert");
		const auto tonemapFrag = m_resourceManager->LoadShader("Shaders/postprocess/tonemap.frag");
		m_resourceManager->CreatePipeline("PostProcess::ToneMap", [&](PipelineBlueprint* blueprint) {
			blueprint->SetVertexLayout(VertexLayout{})
				->AddShader(tonemapVert)
				->AddShader(tonemapFrag)
				->SetPipelineLayout("PostProcess::ToneMap")
				->SetColorFormat(TextureFormat::Undefined)
				->SetDepthFormat(TextureFormat::Undefined)
				->SetUseMsaa(false)
				->SetDepthTest(false)
				->SetDepthWrite(false)
				->SetBlendEnable(false)
				->SetAlphaToCoverage(false)
				->SetCullMode(CullMode::None);
		});

		m_opaqueDrawStream = std::make_unique<DrawStream>();
		m_transparentDrawStream = std::make_unique<DrawStream>();
		m_transparentBeforeWaterDrawStream = std::make_unique<DrawStream>();
		m_waterDrawStream = std::make_unique<DrawStream>();
		m_underwaterDrawStream = std::make_unique<DrawStream>();
		m_waterReflectionDrawStream = std::make_unique<DrawStream>();
		m_waterReflectionTransparentDrawStream = std::make_unique<DrawStream>();
		m_waterRefractionDrawStream = std::make_unique<DrawStream>();
		m_waterRefractionTransparentDrawStream = std::make_unique<DrawStream>();
		m_waterFoamDrawStream = std::make_unique<DrawStream>();

		m_waterFoamTextureId = m_resourceManager->LoadTexture("Assets/Textures/Water/foam_photo.png", 1024, false);
		if (const TextureResourceCache* foamTexture = m_resourceManager->GetTextureData(m_waterFoamTextureId))
			m_waterFoamTexture = foamTexture->textureHandle;
		if (!m_waterFoamTexture.IsValid())
		{
			const ResourceId fallbackId = m_resourceManager->GetDefaultTexture();
			if (const TextureResourceCache* fallback = m_resourceManager->GetTextureData(fallbackId))
				m_waterFoamTexture = fallback->textureHandle;
		}

		CreateGlobalUniformBuffers();
		CreateGlobalUniformDescriptorSets();
		CreatePointLightBuffers();
		CreatePointLightDescriptorSets();
		CreateAtmosphereLuts();
		EnsureRenderTargets();

		AddPass(std::make_unique<GBufferPass>());
		AddPass(std::make_unique<RTShadowPass>());
		AddPass(std::make_unique<ScreenSpaceShadowPass>());
		AddPass(std::make_unique<AOPass>());
		AddPass(std::make_unique<SkyAtmospherePass>());
		AddPass(std::make_unique<WaterReflectionPass>());
		AddPass(std::make_unique<WaterRefractionPass>());
		AddPass(std::make_unique<DeferredLightingPass>());
		AddPass(std::make_unique<ForwardTransparentPass>(true));
		AddPass(std::make_unique<WaterPass>());
		AddPass(std::make_unique<ForwardTransparentPass>());
		AddPass(std::make_unique<PostProcessPass>());
		AddPass(std::make_unique<WaterHeightfieldPrototypePass>());
#ifndef NDEBUG
		if (m_editor)
			AddPass(std::make_unique<EditorPass>());
#endif

		Logger::Log<SUCCESS>("Renderer: initialized successfully ({} passes)", m_passes.size());
	}

	Renderer::~Renderer()
	{
		if (!m_renderingDevice)
			return;

		m_renderingDevice->WaitIdle();

		for (const auto& [meshId, blasHandle] : m_blasCache)
		{
			if (blasHandle.IsValid())
				m_renderingDevice->DestroyAccelerationStructure(blasHandle);
		}
		m_blasCache.clear();

		for (const Handle& handle : m_tlasHandles)
		{
			if (handle.IsValid())
				m_renderingDevice->DestroyAccelerationStructure(handle);
		}
		for (const Handle& handle : m_tlasScratchBuffers)
		{
			if (handle.IsValid())
				m_renderingDevice->DestroyBuffer(handle);
		}
		for (const Handle& handle : m_tlasInstanceBuffers)
		{
			if (handle.IsValid())
				m_renderingDevice->DestroyBuffer(handle);
		}

		DestroyAtmosphereLuts();
		DestroyRenderTargets();

		for (const Handle& handle : m_globalDescriptorSets)
		{
			if (handle.IsValid())
				m_renderingDevice->DestroyDescriptorSet(handle);
		}
		for (const Handle& handle : m_globalUniformBuffer)
		{
			if (handle.IsValid())
				m_renderingDevice->DestroyBuffer(handle);
		}
		for (const Handle& handle : m_waterReflectionGlobalDescriptorSets)
		{
			if (handle.IsValid())
				m_renderingDevice->DestroyDescriptorSet(handle);
		}
		for (const Handle& handle : m_waterRefractionGlobalDescriptorSets)
		{
			if (handle.IsValid())
				m_renderingDevice->DestroyDescriptorSet(handle);
		}
		for (const Handle& handle : m_waterReflectionUniformBuffers)
		{
			if (handle.IsValid())
				m_renderingDevice->DestroyBuffer(handle);
		}
		for (const Handle& handle : m_waterRefractionUniformBuffers)
		{
			if (handle.IsValid())
				m_renderingDevice->DestroyBuffer(handle);
		}
		for (const auto& clipBuffers : m_waterClipBuffers)
		{
			for (const Handle& handle : clipBuffers)
			{
				if (handle.IsValid())
					m_renderingDevice->DestroyBuffer(handle);
			}
		}
		for (const Handle& handle : m_waterViewBuffers)
		{
			if (handle.IsValid())
				m_renderingDevice->DestroyBuffer(handle);
		}
		for (const Handle& handle : m_pointLightDescriptorSets)
		{
			if (handle.IsValid())
				m_renderingDevice->DestroyDescriptorSet(handle);
		}
		for (const Handle& handle : m_pointLightBuffer)
		{
			if (handle.IsValid())
				m_renderingDevice->DestroyBuffer(handle);
		}
		for (const Handle& handle : m_deferredDescriptorSets)
		{
			if (handle.IsValid())
				m_renderingDevice->DestroyDescriptorSet(handle);
		}
		for (const Handle& handle : m_waterReflectionDeferredDescriptorSets)
		{
			if (handle.IsValid())
				m_renderingDevice->DestroyDescriptorSet(handle);
		}
		for (const Handle& handle : m_waterReflectionSkyDescriptorSets)
		{
			if (handle.IsValid())
				m_renderingDevice->DestroyDescriptorSet(handle);
		}
		for (const Handle& handle : m_waterRefractionDeferredDescriptorSets)
		{
			if (handle.IsValid())
				m_renderingDevice->DestroyDescriptorSet(handle);
		}
		for (const Handle& handle : m_bloomPrefilterDescriptorSets)
		{
			if (handle.IsValid())
				m_renderingDevice->DestroyDescriptorSet(handle);
		}
		for (const Handle& handle : m_bloomBlurHDescriptorSets)
		{
			if (handle.IsValid())
				m_renderingDevice->DestroyDescriptorSet(handle);
		}
		for (const Handle& handle : m_bloomBlurVDescriptorSets)
		{
			if (handle.IsValid())
				m_renderingDevice->DestroyDescriptorSet(handle);
		}
		if (m_computeNearestSampler.IsValid())
			m_renderingDevice->DestroyTextureSampler(m_computeNearestSampler);
		if (m_linearClampSampler.IsValid())
			m_renderingDevice->DestroyTextureSampler(m_linearClampSampler);
		if (m_waterFoamSampler.IsValid())
			m_renderingDevice->DestroyTextureSampler(m_waterFoamSampler);
		if (m_pointBorderWhiteSampler.IsValid())
			m_renderingDevice->DestroyTextureSampler(m_pointBorderWhiteSampler);
		if (m_skyViewSampler.IsValid())
			m_renderingDevice->DestroyTextureSampler(m_skyViewSampler);
		for (uint32_t p = 0; p < 2; ++p)
		{
			for (const Handle& handle : m_taaDescriptorSets[p])
			{
				if (handle.IsValid())
					m_renderingDevice->DestroyDescriptorSet(handle);
			}
			for (const Handle& handle : m_tonemapDescriptorSets[p])
			{
				if (handle.IsValid())
					m_renderingDevice->DestroyDescriptorSet(handle);
			}
			for (const Handle& handle : m_rcasDescriptorSets[p])
			{
				if (handle.IsValid())
					m_renderingDevice->DestroyDescriptorSet(handle);
			}
		}
		for (const Handle& handle : m_rtShadowTraceDescriptorSets)
		{
			if (handle.IsValid())
				m_renderingDevice->DestroyDescriptorSet(handle);
		}
		auto destroyDenoiserDescriptors = [&](FfxShadowDescriptorSets& descriptors) {
			auto destroySets = [&](std::vector<Handle>& sets) {
				for (const Handle& handle : sets)
				{
					if (handle.IsValid())
						m_renderingDevice->DestroyDescriptorSet(handle);
				}
				sets.clear();
			};
			destroySets(descriptors.prepare);
			for (uint32_t p = 0; p < 2; ++p)
				destroySets(descriptors.classify[p]);
			for (uint32_t f = 0; f < 3; ++f)
				destroySets(descriptors.filter[f]);
		};
		destroyDenoiserDescriptors(m_rtShadowDescriptors);
		auto destroyAoDenoiseSets = [&](std::vector<Handle>& sets) {
			for (const Handle& handle : sets)
			{
				if (handle.IsValid())
					m_renderingDevice->DestroyDescriptorSet(handle);
			}
			sets.clear();
		};
		destroyAoDenoiseSets(m_aoDenoiseTemporalDescriptorSets);
		for (uint32_t f = 0; f < 3; ++f)
			destroyAoDenoiseSets(m_aoDenoiseFilterDescriptorSets[f]);
		for (const Handle& handle : m_sssDescriptorSets)
		{
			if (handle.IsValid())
				m_renderingDevice->DestroyDescriptorSet(handle);
		}
		for (const Handle& handle : m_rtaoDescriptorSets)
		{
			if (handle.IsValid())
				m_renderingDevice->DestroyDescriptorSet(handle);
		}
		for (const Handle& handle : m_gtaoDescriptorSets)
		{
			if (handle.IsValid())
				m_renderingDevice->DestroyDescriptorSet(handle);
		}
		for (const Handle& handle : m_skyRenderDescriptorSets)
		{
			if (handle.IsValid())
				m_renderingDevice->DestroyDescriptorSet(handle);
		}
		for (const Handle& handle : m_waterDescriptorSets)
		{
			if (handle.IsValid())
				m_renderingDevice->DestroyDescriptorSet(handle);
		}
		for (const Handle& handle : m_waterUnderwaterCompositeDescriptorSets)
		{
			if (handle.IsValid())
				m_renderingDevice->DestroyDescriptorSet(handle);
		}
	}

	std::unique_ptr<Renderer> Renderer::Create(RenderingDevice* renderingDevice, ResourceManager* resourceManager, Editor* editor)
	{
		return std::make_unique<Renderer>(renderingDevice, resourceManager, editor);
	}

	float Renderer::Halton(uint32_t index, const uint32_t base)
	{
		float f = 1.0f;
		float r = 0.0f;
		while (index > 0)
		{
			f /= static_cast<float>(base);
			r += f * static_cast<float>(index % base);
			index /= base;
		}
		return r;
	}

	uint32_t Renderer::ComputeRTShadowTileCount(const uint32_t width, const uint32_t height)
	{
		const uint32_t tilesX = (width + 7u) / 8u;
		const uint32_t tilesY = (height + 3u) / 4u;
		return tilesX * tilesY;
	}

	SamplerDescription Renderer::MakePointBorderWhiteSamplerDesc()
	{
		SamplerDescription desc{};
		desc.magFilter = SamplerFilter::Nearest;
		desc.minFilter = SamplerFilter::Nearest;
		desc.mipmapMode = SamplerMipmapMode::Nearest;
		desc.addressModeU = SamplerAddressMode::ClampToBorder;
		desc.addressModeV = SamplerAddressMode::ClampToBorder;
		desc.addressModeW = SamplerAddressMode::ClampToBorder;
		desc.anisotropyEnable = false;
		desc.borderColor = BorderColor::FloatOpaqueWhite;
		return desc;
	}

	SamplerDescription Renderer::MakeSkyViewSamplerDesc()
	{
		SamplerDescription desc{};
		desc.magFilter = SamplerFilter::Linear;
		desc.minFilter = SamplerFilter::Linear;
		desc.mipmapMode = SamplerMipmapMode::Linear;
		desc.addressModeU = SamplerAddressMode::Repeat;
		desc.addressModeV = SamplerAddressMode::ClampToEdge;
		desc.addressModeW = SamplerAddressMode::ClampToEdge;
		desc.anisotropyEnable = false;
		return desc;
	}

	AtmosphereLutSpec Renderer::GetTransmittanceLutSpec() { return {256, 64, TextureFormat::R16G16B16A16_SFLOAT}; }
	AtmosphereLutSpec Renderer::GetMultiScatteringLutSpec() { return {32, 32, TextureFormat::R16G16B16A16_SFLOAT}; }
	AtmosphereLutSpec Renderer::GetSkyViewLutSpec() { return {192, 108, TextureFormat::R16G16B16A16_SFLOAT}; }
	AtmosphereLutSpec Renderer::GetIrradianceLutSpec() { return {64, 32, TextureFormat::R16G16B16A16_SFLOAT}; }
	AtmosphereLutSpec Renderer::GetPrefilteredEnvLutSpec() { return {128, 320, TextureFormat::R16G16B16A16_SFLOAT}; }
	AtmosphereLutSpec Renderer::GetBrdfLutSpec() { return {256, 256, TextureFormat::R16G16_SFLOAT}; }

	void Renderer::CreateAtmosphereLuts()
	{
		m_skyViewSampler = m_renderingDevice->GetOrCreateTextureSampler(MakeSkyViewSamplerDesc());

		auto createLut = [&](const AtmosphereLutSpec& spec) -> Handle {
			TextureCreateInfo desc{};
			desc.width = spec.width;
			desc.height = spec.height;
			desc.format = spec.format;
			desc.usage = TextureUsageFlags::Storage | TextureUsageFlags::Sampled;
			desc.useMsaa = false;
			desc.dedicated = true;
			desc.mipLevels = 1;
			return m_renderingDevice->CreateTexture(desc);
		};

		m_transmittanceLUT = createLut(GetTransmittanceLutSpec());
		m_multiScatteringLUT = createLut(GetMultiScatteringLutSpec());
		m_skyViewLUT = createLut(GetSkyViewLutSpec());
		m_irradianceLUT = createLut(GetIrradianceLutSpec());
		m_prefilteredEnvLUT = createLut(GetPrefilteredEnvLutSpec());
		m_brdfLUT = createLut(GetBrdfLutSpec());

		m_skyBrdfDescriptorSet = m_renderingDevice->CreateDescriptorSet("Sky::BrdfLUT");
		m_renderingDevice->UpdateDescriptorStorageImage(m_skyBrdfDescriptorSet, 0, m_brdfLUT);

		m_skyTransmittanceDescriptorSet = m_renderingDevice->CreateDescriptorSet("Sky::TransmittanceLUT");
		m_renderingDevice->UpdateDescriptorStorageImage(m_skyTransmittanceDescriptorSet, 0, m_transmittanceLUT);

		m_skyMultiScatteringDescriptorSet = m_renderingDevice->CreateDescriptorSet("Sky::MultiScatteringLUT");
		m_renderingDevice->UpdateDescriptorCombinedImage(m_skyMultiScatteringDescriptorSet, 0, m_transmittanceLUT, m_linearClampSampler);
		m_renderingDevice->UpdateDescriptorStorageImage(m_skyMultiScatteringDescriptorSet, 1, m_multiScatteringLUT);

		m_skyViewDescriptorSet = m_renderingDevice->CreateDescriptorSet("Sky::SkyViewLUT");
		m_renderingDevice->UpdateDescriptorCombinedImage(m_skyViewDescriptorSet, 0, m_transmittanceLUT, m_linearClampSampler);
		m_renderingDevice->UpdateDescriptorCombinedImage(m_skyViewDescriptorSet, 1, m_multiScatteringLUT, m_linearClampSampler);
		m_renderingDevice->UpdateDescriptorStorageImage(m_skyViewDescriptorSet, 2, m_skyViewLUT);

		m_skyIrradianceDescriptorSet = m_renderingDevice->CreateDescriptorSet("Sky::IrradianceConvolve");
		m_renderingDevice->UpdateDescriptorCombinedImage(m_skyIrradianceDescriptorSet, 0, m_skyViewLUT, m_skyViewSampler);
		m_renderingDevice->UpdateDescriptorStorageImage(m_skyIrradianceDescriptorSet, 1, m_irradianceLUT);

		m_skyPrefilterDescriptorSet = m_renderingDevice->CreateDescriptorSet("Sky::PrefilterEnv");
		m_renderingDevice->UpdateDescriptorCombinedImage(m_skyPrefilterDescriptorSet, 0, m_skyViewLUT, m_skyViewSampler);
		m_renderingDevice->UpdateDescriptorStorageImage(m_skyPrefilterDescriptorSet, 1, m_prefilteredEnvLUT);

		m_forwardIblDescriptorSet = m_renderingDevice->CreateDescriptorSet("ForwardIBL");
		m_renderingDevice->UpdateDescriptorCombinedImage(m_forwardIblDescriptorSet, 0, m_transmittanceLUT, m_linearClampSampler);
		m_renderingDevice->UpdateDescriptorCombinedImage(m_forwardIblDescriptorSet, 1, m_irradianceLUT, m_skyViewSampler);
		m_renderingDevice->UpdateDescriptorCombinedImage(m_forwardIblDescriptorSet, 2, m_prefilteredEnvLUT, m_skyViewSampler);
		m_renderingDevice->UpdateDescriptorCombinedImage(m_forwardIblDescriptorSet, 3, m_brdfLUT, m_linearClampSampler);
	}

	void Renderer::DestroyAtmosphereLuts()
	{
		auto destroySetIfValid = [&](Handle& handle) {
			if (handle.IsValid())
			{
				m_renderingDevice->DestroyDescriptorSet(handle);
				handle = {};
			}
		};
		destroySetIfValid(m_skyBrdfDescriptorSet);
		destroySetIfValid(m_skyTransmittanceDescriptorSet);
		destroySetIfValid(m_skyMultiScatteringDescriptorSet);
		destroySetIfValid(m_skyViewDescriptorSet);
		destroySetIfValid(m_skyIrradianceDescriptorSet);
		destroySetIfValid(m_skyPrefilterDescriptorSet);
		destroySetIfValid(m_forwardIblDescriptorSet);
		auto destroyIfValid = [&](Handle& handle) {
			if (handle.IsValid())
			{
				m_renderingDevice->DestroyTexture(handle);
				handle = {};
			}
		};

		destroyIfValid(m_transmittanceLUT);
		destroyIfValid(m_multiScatteringLUT);
		destroyIfValid(m_skyViewLUT);
		destroyIfValid(m_irradianceLUT);
		destroyIfValid(m_prefilteredEnvLUT);
		destroyIfValid(m_brdfLUT);
	}

	void Renderer::AddPass(std::unique_ptr<IRenderPass> pass)
	{
		m_passes.push_back(std::move(pass));
	}

	void Renderer::EnsureRenderTargets()
	{
		const uint64_t currentGen = m_renderingDevice->GetSwapChainGeneration();
		if (currentGen == m_lastSwapChainGeneration && m_depthTarget.IsValid() && m_waterReflectionTargets.IsValid() && m_waterRefractionTargets.IsValid() &&
			m_waterUnderwaterColor.IsValid() && m_waterUnderwaterDepth.IsValid() && m_waterFoamCurrent.IsValid() && m_waterFoamHistory.IsValid())
			return;

		DestroyRenderTargets();

		const auto [width, height] = m_renderingDevice->GetSwapChainExtent();
		if (width == 0 || height == 0)
			return;

		const bool useMsaa = m_renderingDevice->IsMsaaEnabled();
		if (useMsaa)
			m_colorTarget = m_renderingDevice->CreateColorAttachment(width, height, true);

		auto createTarget = [&](const TextureFormat format, const TextureUsageFlags usage) -> Handle {
			TextureCreateInfo desc{};
			desc.width = width;
			desc.height = height;
			desc.format = format;
			desc.usage = usage;
			desc.useMsaa = false;
			desc.dedicated = true;
			desc.mipLevels = 1;
			return m_renderingDevice->CreateTexture(desc);
		};

		m_depthTarget = createTarget(TextureFormat::D32_SFLOAT, TextureUsageFlags::DepthStencilAttachment | TextureUsageFlags::Sampled | TextureUsageFlags::TransferSrc);
		m_gbufferAlbedo = createTarget(TextureFormat::R8G8B8A8_UNORM, TextureUsageFlags::ColorAttachment | TextureUsageFlags::Sampled);
		m_gbufferNormal = createTarget(TextureFormat::R16G16_SFLOAT, TextureUsageFlags::ColorAttachment | TextureUsageFlags::Sampled | TextureUsageFlags::TransferSrc);
		m_gbufferMaterial = createTarget(TextureFormat::R8G8B8A8_UNORM, TextureUsageFlags::ColorAttachment | TextureUsageFlags::Sampled);
		m_gbufferMotion = createTarget(TextureFormat::R16G16_SFLOAT, TextureUsageFlags::ColorAttachment | TextureUsageFlags::Storage | TextureUsageFlags::Sampled);
		m_gbufferEmissive = createTarget(TextureFormat::R16G16B16A16_SFLOAT, TextureUsageFlags::ColorAttachment | TextureUsageFlags::Sampled);
		m_prevDepthTarget = createTarget(TextureFormat::D32_SFLOAT, TextureUsageFlags::TransferDst | TextureUsageFlags::Sampled);
		m_prevNormalTarget = createTarget(TextureFormat::R16G16_SFLOAT, TextureUsageFlags::TransferDst | TextureUsageFlags::Sampled);
		m_hdrColor = createTarget(TextureFormat::R16G16B16A16_SFLOAT, TextureUsageFlags::ColorAttachment | TextureUsageFlags::Storage | TextureUsageFlags::Sampled | TextureUsageFlags::TransferSrc);
		m_waterSceneColorCopy = createTarget(TextureFormat::R16G16B16A16_SFLOAT, TextureUsageFlags::TransferDst | TextureUsageFlags::Sampled);
		m_waterDepthCopy = createTarget(TextureFormat::D32_SFLOAT, TextureUsageFlags::TransferDst | TextureUsageFlags::Sampled);
		m_waterUnderwaterColor = createTarget(TextureFormat::R16G16B16A16_SFLOAT, TextureUsageFlags::ColorAttachment | TextureUsageFlags::Sampled);
		m_waterUnderwaterDepth = createTarget(TextureFormat::D32_SFLOAT, TextureUsageFlags::DepthStencilAttachment);

		// Planar reflection uses an independent half-resolution G-Buffer/HDR set.
		// The main targets remain untouched while the mirrored view is rendered.
		const uint32_t waterWidth = std::max(1u, width / 2u);
		const uint32_t waterHeight = std::max(1u, height / 2u);
		auto createWaterTarget = [&](const TextureFormat format, const TextureUsageFlags usage) -> Handle {
			TextureCreateInfo desc{};
			desc.width = waterWidth;
			desc.height = waterHeight;
			desc.format = format;
			desc.usage = usage;
			desc.useMsaa = false;
			desc.dedicated = true;
			desc.mipLevels = 1;
			return m_renderingDevice->CreateTexture(desc);
		};
		auto& reflectionTargets = m_waterReflectionTargets;
		reflectionTargets.width = waterWidth;
		reflectionTargets.height = waterHeight;
		reflectionTargets.depth = createWaterTarget(TextureFormat::D32_SFLOAT, TextureUsageFlags::DepthStencilAttachment | TextureUsageFlags::Sampled);
		reflectionTargets.gbufferAlbedo = createWaterTarget(TextureFormat::R8G8B8A8_UNORM, TextureUsageFlags::ColorAttachment | TextureUsageFlags::Sampled);
		reflectionTargets.gbufferNormal = createWaterTarget(TextureFormat::R16G16_SFLOAT, TextureUsageFlags::ColorAttachment | TextureUsageFlags::Sampled);
		reflectionTargets.gbufferMaterial = createWaterTarget(TextureFormat::R8G8B8A8_UNORM, TextureUsageFlags::ColorAttachment | TextureUsageFlags::Sampled);
		reflectionTargets.gbufferMotion = createWaterTarget(TextureFormat::R16G16_SFLOAT, TextureUsageFlags::ColorAttachment | TextureUsageFlags::Storage | TextureUsageFlags::Sampled);
		reflectionTargets.gbufferEmissive = createWaterTarget(TextureFormat::R16G16B16A16_SFLOAT, TextureUsageFlags::ColorAttachment | TextureUsageFlags::Sampled);
		reflectionTargets.color = createWaterTarget(TextureFormat::R16G16B16A16_SFLOAT, TextureUsageFlags::ColorAttachment | TextureUsageFlags::Storage | TextureUsageFlags::Sampled | TextureUsageFlags::TransferSrc);

		auto& refractionTargets = m_waterRefractionTargets;
		refractionTargets.width = waterWidth;
		refractionTargets.height = waterHeight;
		refractionTargets.depth = createWaterTarget(TextureFormat::D32_SFLOAT, TextureUsageFlags::DepthStencilAttachment | TextureUsageFlags::Sampled);
		refractionTargets.gbufferAlbedo = createWaterTarget(TextureFormat::R8G8B8A8_UNORM, TextureUsageFlags::ColorAttachment | TextureUsageFlags::Sampled);
		refractionTargets.gbufferNormal = createWaterTarget(TextureFormat::R16G16_SFLOAT, TextureUsageFlags::ColorAttachment | TextureUsageFlags::Sampled);
		refractionTargets.gbufferMaterial = createWaterTarget(TextureFormat::R8G8B8A8_UNORM, TextureUsageFlags::ColorAttachment | TextureUsageFlags::Sampled);
		refractionTargets.gbufferMotion = createWaterTarget(TextureFormat::R16G16_SFLOAT, TextureUsageFlags::ColorAttachment | TextureUsageFlags::Storage | TextureUsageFlags::Sampled);
		refractionTargets.gbufferEmissive = createWaterTarget(TextureFormat::R16G16B16A16_SFLOAT, TextureUsageFlags::ColorAttachment | TextureUsageFlags::Sampled);
		refractionTargets.color = createWaterTarget(TextureFormat::R16G16B16A16_SFLOAT, TextureUsageFlags::ColorAttachment | TextureUsageFlags::Storage | TextureUsageFlags::Sampled | TextureUsageFlags::TransferSrc);

		const TextureUsageFlags foamUsage = TextureUsageFlags::ColorAttachment | TextureUsageFlags::Sampled | TextureUsageFlags::TransferSrc | TextureUsageFlags::TransferDst;
		m_waterFoamCurrent = createTarget(TextureFormat::R16_SFLOAT, foamUsage);
		m_waterFoamHistory = createTarget(TextureFormat::R16_SFLOAT, foamUsage);
		m_waterFoamTargetsNeedClear = true;
		m_waterFoamHistoryValid = false;
		m_hasPreviousCameraPosition = false;

		m_taaHistory[0] = createTarget(TextureFormat::R16G16B16A16_SFLOAT, TextureUsageFlags::Storage | TextureUsageFlags::Sampled | TextureUsageFlags::TransferDst);
		m_taaHistory[1] = createTarget(TextureFormat::R16G16B16A16_SFLOAT, TextureUsageFlags::Storage | TextureUsageFlags::Sampled | TextureUsageFlags::TransferDst);
		m_rcasResolved = createTarget(TextureFormat::R16G16B16A16_SFLOAT, TextureUsageFlags::Storage | TextureUsageFlags::Sampled | TextureUsageFlags::TransferDst);
		const uint32_t tileCount = ComputeRTShadowTileCount(width, height);
		const size_t   tileBufferSize = static_cast<size_t>(tileCount) * sizeof(uint32_t);
		BufferDescription tileBufDesc{};
		tileBufDesc.size = tileBufferSize;
		tileBufDesc.bufferUsage = BufferUsageFlags::Storage;
		tileBufDesc.memoryUsage = BufferMemoryUsage::GpuOnly;

		auto createDenoiserTargets = [&](FfxShadowDenoiserResources& resources, const TextureFormat inputFormat) {
			resources.input = createTarget(inputFormat, TextureUsageFlags::Storage | TextureUsageFlags::Sampled);
			resources.output = createTarget(TextureFormat::R16G16_SFLOAT, TextureUsageFlags::Storage | TextureUsageFlags::Sampled);
			for (uint32_t i = 0; i < 2; ++i)
			{
				resources.scratch[i] = createTarget(TextureFormat::R16G16_SFLOAT, TextureUsageFlags::Storage | TextureUsageFlags::Sampled);
				resources.moments[i] = createTarget(TextureFormat::R16G16B16A16_SFLOAT, TextureUsageFlags::Storage | TextureUsageFlags::Sampled);
			}
			resources.tileMaskBuffer = m_renderingDevice->CreateBuffer(tileBufDesc);
			resources.tileMetaBuffer = m_renderingDevice->CreateBuffer(tileBufDesc);
		};
		createDenoiserTargets(m_rtShadowDenoiser, TextureFormat::R16G16_SFLOAT);
		m_sssOutput = createTarget(TextureFormat::R16_SFLOAT, TextureUsageFlags::Storage | TextureUsageFlags::Sampled);

		// AO runs a continuous mean+variance denoiser instead of the AMD shadow
		// denoiser: raw R16F input, RG16F ping-pong scratch (scratch[1] is also
		// the history copy source) and final output, plus an RG16F history.
		m_aoDenoiser.input = createTarget(TextureFormat::R16_SFLOAT, TextureUsageFlags::Storage | TextureUsageFlags::Sampled);
		m_aoDenoiser.output = createTarget(TextureFormat::R16G16_SFLOAT, TextureUsageFlags::Storage | TextureUsageFlags::Sampled);
		for (uint32_t i = 0; i < 2; ++i)
		{
			m_aoDenoiser.scratch[i] = createTarget(
				TextureFormat::R16G16_SFLOAT,
				TextureUsageFlags::Storage | TextureUsageFlags::Sampled | TextureUsageFlags::TransferSrc);
		}
		m_aoDenoiser.history = createTarget(
			TextureFormat::R16G16_SFLOAT,
			TextureUsageFlags::TransferDst | TextureUsageFlags::Storage | TextureUsageFlags::Sampled);
		m_aoRaw = m_aoDenoiser.input;
		m_aoDenoised = m_aoDenoiser.output;
		m_resetShadowHistory = true;

		const uint32_t frameCount = m_renderingDevice->GetMaxFramesInFlight();

		// Light tiling: per-tile light lists, rebuilt every frame by the cull pass.
		m_lightTileCountX = (width + LIGHT_TILE_SIZE_PX - 1) / LIGHT_TILE_SIZE_PX;
		m_lightTileCountY = (height + LIGHT_TILE_SIZE_PX - 1) / LIGHT_TILE_SIZE_PX;
		CreateLightTileBuffers();
		CreateBloomTargets(width, height);

		const size_t lightTileCount = static_cast<size_t>(m_lightTileCountX) * m_lightTileCountY;
		const size_t tileCountBufferSize = lightTileCount * sizeof(uint32_t);
		const size_t tileIndexBufferSize = lightTileCount * MAX_LIGHTS_PER_TILE * sizeof(uint32_t);

		if (m_deferredDescriptorSets.size() != frameCount)
		{
			m_deferredDescriptorSets.resize(frameCount);
			for (uint32_t i = 0; i < frameCount; ++i)
				m_deferredDescriptorSets[i] = m_renderingDevice->CreateDescriptorSet("DeferredLighting");
		}
		for (uint32_t i = 0; i < frameCount; ++i)
		{
			const Handle set = m_deferredDescriptorSets[i];
			m_renderingDevice->UpdateDescriptorCombinedImage(set, 0, m_gbufferAlbedo, m_computeNearestSampler);
			m_renderingDevice->UpdateDescriptorCombinedImage(set, 1, m_gbufferNormal, m_computeNearestSampler);
			m_renderingDevice->UpdateDescriptorCombinedImage(set, 2, m_gbufferMaterial, m_computeNearestSampler);
			m_renderingDevice->UpdateDescriptorCombinedImage(set, 3, m_gbufferMotion, m_computeNearestSampler);
			m_renderingDevice->UpdateDescriptorCombinedImage(set, 4, m_depthTarget, m_computeNearestSampler);
			m_renderingDevice->UpdateDescriptorStorageBuffer(set, 5, m_pointLightBuffer[i], MAX_LIGHT_CAPACITY * sizeof(LightData));
			m_renderingDevice->UpdateDescriptorStorageBuffer(set, 14, m_tileLightCountBuffers[i], tileCountBufferSize);
			m_renderingDevice->UpdateDescriptorStorageBuffer(set, 15, m_tileLightIndexBuffers[i], tileIndexBufferSize);
			m_renderingDevice->UpdateDescriptorCombinedImage(set, 16, m_gbufferEmissive, m_computeNearestSampler);
			m_renderingDevice->UpdateDescriptorStorageImage(set, 6, m_hdrColor);
			m_renderingDevice->UpdateDescriptorCombinedImage(set, 7, m_rtShadowDenoiser.output, m_computeNearestSampler);
			m_renderingDevice->UpdateDescriptorCombinedImage(set, 8, m_sssOutput, m_computeNearestSampler);
			m_renderingDevice->UpdateDescriptorCombinedImage(set, 9, m_aoDenoised, m_computeNearestSampler);
			m_renderingDevice->UpdateDescriptorCombinedImage(set, 10, m_transmittanceLUT, m_linearClampSampler);
			m_renderingDevice->UpdateDescriptorCombinedImage(set, 11, m_irradianceLUT, m_skyViewSampler);
			m_renderingDevice->UpdateDescriptorCombinedImage(set, 12, m_prefilteredEnvLUT, m_skyViewSampler);
			m_renderingDevice->UpdateDescriptorCombinedImage(set, 13, m_brdfLUT, m_linearClampSampler);
		}

		if (m_waterReflectionDeferredDescriptorSets.size() != frameCount)
		{
			m_waterReflectionDeferredDescriptorSets.resize(frameCount);
			m_waterReflectionSkyDescriptorSets.resize(frameCount);
			for (uint32_t i = 0; i < frameCount; ++i)
			{
				m_waterReflectionDeferredDescriptorSets[i] = m_renderingDevice->CreateDescriptorSet("DeferredLighting");
				m_waterReflectionSkyDescriptorSets[i] = m_renderingDevice->CreateDescriptorSet("Sky::Render");
			}
		}
		for (uint32_t i = 0; i < frameCount; ++i)
		{
			const Handle set = m_waterReflectionDeferredDescriptorSets[i];
			m_renderingDevice->UpdateDescriptorCombinedImage(set, 0, reflectionTargets.gbufferAlbedo, m_computeNearestSampler);
			m_renderingDevice->UpdateDescriptorCombinedImage(set, 1, reflectionTargets.gbufferNormal, m_computeNearestSampler);
			m_renderingDevice->UpdateDescriptorCombinedImage(set, 2, reflectionTargets.gbufferMaterial, m_computeNearestSampler);
			m_renderingDevice->UpdateDescriptorCombinedImage(set, 3, reflectionTargets.gbufferMotion, m_computeNearestSampler);
			m_renderingDevice->UpdateDescriptorCombinedImage(set, 4, reflectionTargets.depth, m_computeNearestSampler);
			m_renderingDevice->UpdateDescriptorStorageBuffer(set, 5, m_pointLightBuffer[i], MAX_LIGHT_CAPACITY * sizeof(LightData));
			m_renderingDevice->UpdateDescriptorStorageImage(set, 6, reflectionTargets.color);
			m_renderingDevice->UpdateDescriptorCombinedImage(set, 7, m_rtShadowDenoiser.output, m_computeNearestSampler);
			m_renderingDevice->UpdateDescriptorCombinedImage(set, 8, m_sssOutput, m_computeNearestSampler);
			m_renderingDevice->UpdateDescriptorCombinedImage(set, 9, m_aoDenoised, m_computeNearestSampler);
			m_renderingDevice->UpdateDescriptorCombinedImage(set, 10, m_transmittanceLUT, m_linearClampSampler);
			m_renderingDevice->UpdateDescriptorCombinedImage(set, 11, m_irradianceLUT, m_skyViewSampler);
			m_renderingDevice->UpdateDescriptorCombinedImage(set, 12, m_prefilteredEnvLUT, m_skyViewSampler);
			m_renderingDevice->UpdateDescriptorCombinedImage(set, 13, m_brdfLUT, m_linearClampSampler);
			m_renderingDevice->UpdateDescriptorStorageBuffer(set, 14, m_tileLightCountBuffers[i], tileCountBufferSize);
			m_renderingDevice->UpdateDescriptorStorageBuffer(set, 15, m_tileLightIndexBuffers[i], tileIndexBufferSize);
			m_renderingDevice->UpdateDescriptorCombinedImage(set, 16, reflectionTargets.gbufferEmissive, m_computeNearestSampler);

			const Handle skySet = m_waterReflectionSkyDescriptorSets[i];
			m_renderingDevice->UpdateDescriptorCombinedImage(skySet, 0, reflectionTargets.depth, m_computeNearestSampler);
			m_renderingDevice->UpdateDescriptorCombinedImage(skySet, 1, m_skyViewLUT, m_skyViewSampler);
			m_renderingDevice->UpdateDescriptorCombinedImage(skySet, 2, m_transmittanceLUT, m_linearClampSampler);
			m_renderingDevice->UpdateDescriptorStorageImage(skySet, 3, reflectionTargets.color);
			m_renderingDevice->UpdateDescriptorStorageImage(skySet, 4, reflectionTargets.gbufferMotion);
		}

		if (m_waterRefractionDeferredDescriptorSets.size() != frameCount)
		{
			m_waterRefractionDeferredDescriptorSets.resize(frameCount);
			for (uint32_t i = 0; i < frameCount; ++i)
				m_waterRefractionDeferredDescriptorSets[i] = m_renderingDevice->CreateDescriptorSet("DeferredLighting");
		}
		for (uint32_t i = 0; i < frameCount; ++i)
		{
			const Handle set = m_waterRefractionDeferredDescriptorSets[i];
			m_renderingDevice->UpdateDescriptorCombinedImage(set, 0, refractionTargets.gbufferAlbedo, m_computeNearestSampler);
			m_renderingDevice->UpdateDescriptorCombinedImage(set, 1, refractionTargets.gbufferNormal, m_computeNearestSampler);
			m_renderingDevice->UpdateDescriptorCombinedImage(set, 2, refractionTargets.gbufferMaterial, m_computeNearestSampler);
			m_renderingDevice->UpdateDescriptorCombinedImage(set, 3, refractionTargets.gbufferMotion, m_computeNearestSampler);
			m_renderingDevice->UpdateDescriptorCombinedImage(set, 4, refractionTargets.depth, m_computeNearestSampler);
			m_renderingDevice->UpdateDescriptorStorageBuffer(set, 5, m_pointLightBuffer[i], MAX_LIGHT_CAPACITY * sizeof(LightData));
			m_renderingDevice->UpdateDescriptorStorageImage(set, 6, refractionTargets.color);
			m_renderingDevice->UpdateDescriptorCombinedImage(set, 7, m_rtShadowDenoiser.output, m_computeNearestSampler);
			m_renderingDevice->UpdateDescriptorCombinedImage(set, 8, m_sssOutput, m_computeNearestSampler);
			m_renderingDevice->UpdateDescriptorCombinedImage(set, 9, m_aoDenoised, m_computeNearestSampler);
			m_renderingDevice->UpdateDescriptorCombinedImage(set, 10, m_transmittanceLUT, m_linearClampSampler);
			m_renderingDevice->UpdateDescriptorCombinedImage(set, 11, m_irradianceLUT, m_skyViewSampler);
			m_renderingDevice->UpdateDescriptorCombinedImage(set, 12, m_prefilteredEnvLUT, m_skyViewSampler);
			m_renderingDevice->UpdateDescriptorCombinedImage(set, 13, m_brdfLUT, m_linearClampSampler);
			m_renderingDevice->UpdateDescriptorStorageBuffer(set, 14, m_tileLightCountBuffers[i], tileCountBufferSize);
			m_renderingDevice->UpdateDescriptorStorageBuffer(set, 15, m_tileLightIndexBuffers[i], tileIndexBufferSize);
			m_renderingDevice->UpdateDescriptorCombinedImage(set, 16, refractionTargets.gbufferEmissive, m_computeNearestSampler);
		}

		// Forward passes consume the same per-tile light lists through the PointLights
		// set (bindings 1/2); write them whenever the tile buffers are (re)created.
		for (uint32_t i = 0; i < frameCount && i < m_pointLightDescriptorSets.size(); ++i)
		{
			const Handle set = m_pointLightDescriptorSets[i];
			m_renderingDevice->UpdateDescriptorStorageBuffer(set, 1, m_tileLightCountBuffers[i], tileCountBufferSize);
			m_renderingDevice->UpdateDescriptorStorageBuffer(set, 2, m_tileLightIndexBuffers[i], tileIndexBufferSize);
		}

		for (uint32_t p = 0; p < 2; ++p)
		{
			if (m_taaDescriptorSets[p].size() != frameCount)
			{
				m_taaDescriptorSets[p].resize(frameCount);
				m_tonemapDescriptorSets[p].resize(frameCount);
				m_rcasDescriptorSets[p].resize(frameCount);
				for (uint32_t i = 0; i < frameCount; ++i)
				{
					m_taaDescriptorSets[p][i] = m_renderingDevice->CreateDescriptorSet("PostProcess::TAA");
					m_tonemapDescriptorSets[p][i] = m_renderingDevice->CreateDescriptorSet("PostProcess::ToneMap");
					m_rcasDescriptorSets[p][i] = m_renderingDevice->CreateDescriptorSet("PostProcess::RCAS");
				}
			}
			const uint32_t readIdx = p;
			const uint32_t writeIdx = 1u - p;
			for (uint32_t i = 0; i < frameCount; ++i)
			{
				const Handle taaSet = m_taaDescriptorSets[p][i];
				m_renderingDevice->UpdateDescriptorCombinedImage(taaSet, 0, m_hdrColor, m_linearClampSampler);
				m_renderingDevice->UpdateDescriptorCombinedImage(taaSet, 1, m_taaHistory[readIdx], m_linearClampSampler);
				m_renderingDevice->UpdateDescriptorCombinedImage(taaSet, 2, m_gbufferMotion, m_computeNearestSampler);
				m_renderingDevice->UpdateDescriptorCombinedImage(taaSet, 3, m_depthTarget, m_computeNearestSampler);
				m_renderingDevice->UpdateDescriptorStorageImage(taaSet, 4, m_taaHistory[writeIdx]);

				m_renderingDevice->UpdateDescriptorCombinedImage(m_tonemapDescriptorSets[p][i], 0, m_taaHistory[writeIdx], m_linearClampSampler);
				if (m_bloomTargetsA.size() > i)
					m_renderingDevice->UpdateDescriptorCombinedImage(m_tonemapDescriptorSets[p][i], 1, m_bloomTargetsA[i], m_linearClampSampler);
				// Scene depth for the underwater forward-scatter blur / veiling glare in tonemap.
				m_renderingDevice->UpdateDescriptorCombinedImage(m_tonemapDescriptorSets[p][i], 2, m_depthTarget, m_computeNearestSampler);

				const Handle rcasSet = m_rcasDescriptorSets[p][i];
				m_renderingDevice->UpdateDescriptorCombinedImage(rcasSet, 0, m_taaHistory[writeIdx], m_linearClampSampler);
				m_renderingDevice->UpdateDescriptorStorageImage(rcasSet, 1, m_rcasResolved);
			}
		}

		if (m_renderingDevice->IsRayQuerySupported())
		{
			if (m_rtShadowTraceDescriptorSets.size() != frameCount)
			{
				m_rtShadowTraceDescriptorSets.resize(frameCount);
				for (uint32_t i = 0; i < frameCount; ++i)
					m_rtShadowTraceDescriptorSets[i] = m_renderingDevice->CreateDescriptorSet("RTShadow::Trace");
			}
			for (uint32_t i = 0; i < frameCount; ++i)
			{
				const Handle set = m_rtShadowTraceDescriptorSets[i];
				m_renderingDevice->UpdateDescriptorCombinedImage(set, 0, m_depthTarget, m_computeNearestSampler);
				m_renderingDevice->UpdateDescriptorCombinedImage(set, 1, m_gbufferNormal, m_computeNearestSampler);
				m_renderingDevice->UpdateDescriptorStorageImage(set, 3, m_rtShadowDenoiser.input);
			}
		}

		auto ensureDenoiserDescriptors = [&](FfxShadowDenoiserResources& resources, FfxShadowDescriptorSets& descriptors) {
			auto recreateSets = [&](std::vector<Handle>& sets, const std::string_view layoutName) {
				if (sets.size() == frameCount)
					return;
				for (const Handle& set : sets)
				{
					if (set.IsValid())
						m_renderingDevice->DestroyDescriptorSet(set);
				}
				sets.clear();
				sets.resize(frameCount);
				for (Handle& set : sets)
					set = m_renderingDevice->CreateDescriptorSet(layoutName);
			};

			recreateSets(descriptors.prepare, "FfxShadows::Prepare");
			for (uint32_t i = 0; i < frameCount; ++i)
			{
				const Handle set = descriptors.prepare[i];
				m_renderingDevice->UpdateDescriptorCombinedImage(set, 0, resources.input, m_computeNearestSampler);
				m_renderingDevice->UpdateDescriptorStorageBuffer(set, 1, resources.tileMaskBuffer, tileBufferSize);
				m_renderingDevice->UpdateDescriptorStorageImage(set, 2, resources.scratch[0]);
				m_renderingDevice->UpdateDescriptorStorageImage(set, 3, resources.scratch[1]);
				m_renderingDevice->UpdateDescriptorStorageImage(set, 4, resources.moments[0]);
				m_renderingDevice->UpdateDescriptorStorageImage(set, 5, resources.moments[1]);
				m_renderingDevice->UpdateDescriptorStorageImage(set, 6, resources.output);
			}

			for (uint32_t p = 0; p < 2; ++p)
			{
				recreateSets(descriptors.classify[p], "FfxShadows::TileClassification");
				for (uint32_t i = 0; i < frameCount; ++i)
				{
					const Handle set = descriptors.classify[p][i];
					m_renderingDevice->UpdateDescriptorCombinedImage(set, 0, m_depthTarget, m_computeNearestSampler);
					m_renderingDevice->UpdateDescriptorCombinedImage(set, 1, m_gbufferMotion, m_computeNearestSampler);
					m_renderingDevice->UpdateDescriptorCombinedImage(set, 2, m_gbufferNormal, m_computeNearestSampler);
					m_renderingDevice->UpdateDescriptorCombinedImage(set, 3, resources.scratch[1], m_linearClampSampler);
					m_renderingDevice->UpdateDescriptorCombinedImage(set, 4, m_prevDepthTarget, m_computeNearestSampler);
					m_renderingDevice->UpdateDescriptorCombinedImage(set, 5, resources.moments[p], m_computeNearestSampler);
					m_renderingDevice->UpdateDescriptorStorageBuffer(set, 6, resources.tileMaskBuffer, tileBufferSize);
					m_renderingDevice->UpdateDescriptorStorageBuffer(set, 7, resources.tileMetaBuffer, tileBufferSize);
					m_renderingDevice->UpdateDescriptorStorageImage(set, 8, resources.scratch[0]);
					m_renderingDevice->UpdateDescriptorStorageImage(set, 9, resources.moments[1u - p]);
				}
			}

			const std::array<Handle, 3> filterInputs = {resources.scratch[0], resources.scratch[1], resources.scratch[0]};
			const std::array<Handle, 3> filterOutputs = {resources.scratch[1], resources.scratch[0], resources.output};
			for (uint32_t f = 0; f < 3; ++f)
			{
				recreateSets(descriptors.filter[f], "FfxShadows::Filter");
				for (uint32_t i = 0; i < frameCount; ++i)
				{
					const Handle set = descriptors.filter[f][i];
					m_renderingDevice->UpdateDescriptorCombinedImage(set, 0, m_depthTarget, m_computeNearestSampler);
					m_renderingDevice->UpdateDescriptorCombinedImage(set, 1, m_gbufferNormal, m_computeNearestSampler);
					m_renderingDevice->UpdateDescriptorCombinedImage(set, 2, filterInputs[f], m_computeNearestSampler);
					m_renderingDevice->UpdateDescriptorStorageBuffer(set, 3, resources.tileMetaBuffer, tileBufferSize);
					m_renderingDevice->UpdateDescriptorStorageImage(set, 4, filterOutputs[f]);
				}
			}
		};
		ensureDenoiserDescriptors(m_rtShadowDenoiser, m_rtShadowDescriptors);

		// AO continuous denoiser sets: one temporal set plus one set per A-Trous
		// step, per frame in flight. Descriptor updates are immediate, so each
		// dispatch recorded in the same command buffer needs its own set.
		auto recreateAoDenoiseSets = [&](std::vector<Handle>& sets) {
			if (sets.size() == frameCount)
				return;
			for (const Handle& set : sets)
			{
				if (set.IsValid())
					m_renderingDevice->DestroyDescriptorSet(set);
			}
			sets.clear();
			sets.resize(frameCount);
			for (Handle& set : sets)
				set = m_renderingDevice->CreateDescriptorSet("AO::Denoise");
		};
		auto updateAoDenoiseSet = [&](const Handle& set, const Handle& source, const Handle& destination) {
			m_renderingDevice->UpdateDescriptorCombinedImage(set, 0, source, m_computeNearestSampler);
			m_renderingDevice->UpdateDescriptorCombinedImage(set, 1, m_aoDenoiser.history, m_linearClampSampler);
			m_renderingDevice->UpdateDescriptorCombinedImage(set, 2, m_depthTarget, m_computeNearestSampler);
			m_renderingDevice->UpdateDescriptorCombinedImage(set, 3, m_prevDepthTarget, m_computeNearestSampler);
			m_renderingDevice->UpdateDescriptorCombinedImage(set, 4, m_gbufferNormal, m_computeNearestSampler);
			m_renderingDevice->UpdateDescriptorCombinedImage(set, 5, m_prevNormalTarget, m_computeNearestSampler);
			m_renderingDevice->UpdateDescriptorCombinedImage(set, 6, m_gbufferMotion, m_computeNearestSampler);
			m_renderingDevice->UpdateDescriptorStorageImage(set, 7, destination);
		};

		recreateAoDenoiseSets(m_aoDenoiseTemporalDescriptorSets);
		for (uint32_t f = 0; f < 3; ++f)
			recreateAoDenoiseSets(m_aoDenoiseFilterDescriptorSets[f]);

		for (uint32_t i = 0; i < frameCount; ++i)
			updateAoDenoiseSet(m_aoDenoiseTemporalDescriptorSets[i], m_aoRaw, m_aoDenoiser.scratch[0]);

		const std::array<Handle, 3> aoFilterSources = {m_aoDenoiser.scratch[0], m_aoDenoiser.scratch[1], m_aoDenoiser.scratch[0]};
		const std::array<Handle, 3> aoFilterDestinations = {m_aoDenoiser.scratch[1], m_aoDenoiser.scratch[0], m_aoDenoiser.output};
		for (uint32_t f = 0; f < 3; ++f)
		{
			for (uint32_t i = 0; i < frameCount; ++i)
				updateAoDenoiseSet(m_aoDenoiseFilterDescriptorSets[f][i], aoFilterSources[f], aoFilterDestinations[f]);
		}

		if (m_sssDescriptorSets.size() != frameCount)
		{
			m_sssDescriptorSets.resize(frameCount);
			for (uint32_t i = 0; i < frameCount; ++i)
				m_sssDescriptorSets[i] = m_renderingDevice->CreateDescriptorSet("SSS::Bend");
		}
		for (uint32_t i = 0; i < frameCount; ++i)
		{
			const Handle set = m_sssDescriptorSets[i];
			m_renderingDevice->UpdateDescriptorCombinedImage(set, 0, m_depthTarget, m_pointBorderWhiteSampler);
			m_renderingDevice->UpdateDescriptorStorageImage(set, 1, m_sssOutput);
		}

		if (m_renderingDevice->IsRayQuerySupported())
		{
			if (m_rtaoDescriptorSets.size() != frameCount)
			{
				m_rtaoDescriptorSets.resize(frameCount);
				for (uint32_t i = 0; i < frameCount; ++i)
					m_rtaoDescriptorSets[i] = m_renderingDevice->CreateDescriptorSet("AO::RTAO");
			}
			for (uint32_t i = 0; i < frameCount; ++i)
			{
				const Handle rtaoSet = m_rtaoDescriptorSets[i];
				m_renderingDevice->UpdateDescriptorCombinedImage(rtaoSet, 0, m_depthTarget, m_computeNearestSampler);
				m_renderingDevice->UpdateDescriptorCombinedImage(rtaoSet, 1, m_gbufferNormal, m_computeNearestSampler);
				m_renderingDevice->UpdateDescriptorStorageImage(rtaoSet, 3, m_aoRaw);
				m_renderingDevice->UpdateDescriptorCombinedImage(rtaoSet, 4, m_gbufferMaterial, m_computeNearestSampler);
			}
		}

		if (m_gtaoDescriptorSets.size() != frameCount)
		{
			m_gtaoDescriptorSets.resize(frameCount);
			for (uint32_t i = 0; i < frameCount; ++i)
				m_gtaoDescriptorSets[i] = m_renderingDevice->CreateDescriptorSet("AO::GTAO");
		}
		for (uint32_t i = 0; i < frameCount; ++i)
		{
			const Handle gtaoSet = m_gtaoDescriptorSets[i];
			m_renderingDevice->UpdateDescriptorCombinedImage(gtaoSet, 0, m_depthTarget, m_computeNearestSampler);
			m_renderingDevice->UpdateDescriptorCombinedImage(gtaoSet, 1, m_gbufferNormal, m_computeNearestSampler);
			m_renderingDevice->UpdateDescriptorStorageImage(gtaoSet, 2, m_aoRaw);
			m_renderingDevice->UpdateDescriptorCombinedImage(gtaoSet, 3, m_gbufferMaterial, m_computeNearestSampler);
		}

		if (m_skyRenderDescriptorSets.size() != frameCount)
		{
			m_skyRenderDescriptorSets.resize(frameCount);
			for (uint32_t i = 0; i < frameCount; ++i)
				m_skyRenderDescriptorSets[i] = m_renderingDevice->CreateDescriptorSet("Sky::Render");
		}
		for (uint32_t i = 0; i < frameCount; ++i)
		{
			const Handle set = m_skyRenderDescriptorSets[i];
			m_renderingDevice->UpdateDescriptorCombinedImage(set, 0, m_depthTarget, m_computeNearestSampler);
			m_renderingDevice->UpdateDescriptorCombinedImage(set, 1, m_skyViewLUT, m_skyViewSampler);
			m_renderingDevice->UpdateDescriptorCombinedImage(set, 2, m_transmittanceLUT, m_linearClampSampler);
			m_renderingDevice->UpdateDescriptorStorageImage(set, 3, m_hdrColor);
			m_renderingDevice->UpdateDescriptorStorageImage(set, 4, m_gbufferMotion);
		}

		if (m_waterDescriptorSets.size() != frameCount)
		{
			m_waterDescriptorSets.resize(frameCount);
			for (uint32_t i = 0; i < frameCount; ++i)
				m_waterDescriptorSets[i] = m_renderingDevice->CreateDescriptorSet("Water::Surface");
		}
		if (m_waterUnderwaterCompositeDescriptorSets.size() != frameCount)
		{
			m_waterUnderwaterCompositeDescriptorSets.resize(frameCount);
			for (uint32_t i = 0; i < frameCount; ++i)
				m_waterUnderwaterCompositeDescriptorSets[i] = m_renderingDevice->CreateDescriptorSet("Water::UnderwaterComposite");
		}
		for (uint32_t i = 0; i < frameCount; ++i)
		{
			const Handle set = m_waterDescriptorSets[i];
			m_renderingDevice->UpdateDescriptorCombinedImage(set, 0, m_waterDepthCopy, m_computeNearestSampler);
			m_renderingDevice->UpdateDescriptorCombinedImage(set, 1, m_waterSceneColorCopy, m_linearClampSampler);
			m_renderingDevice->UpdateDescriptorCombinedImage(set, 2, m_transmittanceLUT, m_linearClampSampler);
			m_renderingDevice->UpdateDescriptorCombinedImage(set, 3, m_irradianceLUT, m_skyViewSampler);
			m_renderingDevice->UpdateDescriptorCombinedImage(set, 4, m_prefilteredEnvLUT, m_skyViewSampler);
			m_renderingDevice->UpdateDescriptorCombinedImage(set, 5, m_brdfLUT, m_linearClampSampler);
			m_renderingDevice->UpdateDescriptorCombinedImage(set, 6, reflectionTargets.color, m_linearClampSampler);
			m_renderingDevice->UpdateDescriptorUniformBuffer(set, 7, m_waterViewBuffers[i], sizeof(WaterViewData));
			m_renderingDevice->UpdateDescriptorCombinedImage(set, 8, refractionTargets.color, m_linearClampSampler);
			m_renderingDevice->UpdateDescriptorCombinedImage(set, 9, refractionTargets.depth, m_computeNearestSampler);
			m_renderingDevice->UpdateDescriptorCombinedImage(set, 10, m_waterFoamHistory, m_linearClampSampler);
			m_renderingDevice->UpdateDescriptorCombinedImage(set, 11, m_waterFoamCurrent, m_linearClampSampler);
			m_renderingDevice->UpdateDescriptorCombinedImage(set, 12, m_waterFoamTexture, m_waterFoamSampler);

			const Handle compositeSet = m_waterUnderwaterCompositeDescriptorSets[i];
			m_renderingDevice->UpdateDescriptorCombinedImage(compositeSet, 0, m_waterSceneColorCopy, m_linearClampSampler);
			m_renderingDevice->UpdateDescriptorCombinedImage(compositeSet, 1, m_waterUnderwaterColor, m_linearClampSampler);
		}

		m_lastSwapChainGeneration = currentGen;
	}

	void Renderer::DestroyRenderTargets()
	{
		auto destroyIfValid = [&](Handle& handle) {
			if (handle.IsValid())
			{
				m_renderingDevice->DestroyTexture(handle);
				handle = {};
			}
		};

		destroyIfValid(m_colorTarget);
		destroyIfValid(m_depthTarget);
		destroyIfValid(m_gbufferAlbedo);
		destroyIfValid(m_gbufferNormal);
		destroyIfValid(m_gbufferMaterial);
		destroyIfValid(m_gbufferMotion);
		destroyIfValid(m_gbufferEmissive);
		destroyIfValid(m_prevDepthTarget);
		destroyIfValid(m_prevNormalTarget);
		destroyIfValid(m_hdrColor);
		destroyIfValid(m_waterSceneColorCopy);
		destroyIfValid(m_waterDepthCopy);
		destroyIfValid(m_waterUnderwaterColor);
		destroyIfValid(m_waterUnderwaterDepth);
		destroyIfValid(m_taaHistory[0]);
		destroyIfValid(m_taaHistory[1]);
		destroyIfValid(m_rcasResolved);

		auto destroyWaterTargets = [&](WaterOffscreenTargets& targets) {
			destroyIfValid(targets.color);
			destroyIfValid(targets.depth);
			destroyIfValid(targets.gbufferAlbedo);
			destroyIfValid(targets.gbufferNormal);
			destroyIfValid(targets.gbufferMaterial);
			destroyIfValid(targets.gbufferMotion);
			destroyIfValid(targets.gbufferEmissive);
			targets = {};
		};
		destroyWaterTargets(m_waterReflectionTargets);
		destroyWaterTargets(m_waterRefractionTargets);
		destroyIfValid(m_waterFoamCurrent);
		destroyIfValid(m_waterFoamHistory);
		m_waterFoamHistoryValid = false;

		auto destroyBufferIfValid = [&](Handle& handle) {
			if (handle.IsValid())
			{
				m_renderingDevice->DestroyBuffer(handle);
				handle = {};
			}
		};
		auto destroyDenoiserTargets = [&](FfxShadowDenoiserResources& resources) {
			destroyIfValid(resources.input);
			destroyIfValid(resources.output);
			for (uint32_t i = 0; i < 2; ++i)
			{
				destroyIfValid(resources.scratch[i]);
				destroyIfValid(resources.moments[i]);
			}
			destroyBufferIfValid(resources.tileMaskBuffer);
			destroyBufferIfValid(resources.tileMetaBuffer);
			resources = {};
		};
		destroyDenoiserTargets(m_rtShadowDenoiser);
		destroyIfValid(m_sssOutput);
		destroyIfValid(m_aoDenoiser.input);
		destroyIfValid(m_aoDenoiser.output);
		for (uint32_t i = 0; i < 2; ++i)
			destroyIfValid(m_aoDenoiser.scratch[i]);
		destroyIfValid(m_aoDenoiser.history);
		m_aoDenoiser = {};
		m_aoRaw = {};
		m_aoDenoised = {};

		DestroyLightTileBuffers();
		DestroyBloomTargets();
	}

	void Renderer::RenderFrame(Scene* scene)
	{
		if (!scene || !scene->HasCamera())
			return;

		const auto imageIndexOpt = m_renderingDevice->BeginFrame();
		if (!imageIndexOpt)
			return;

		EnsureRenderTargets();

		const uint32_t imageIndex = imageIndexOpt.value();
		const uint32_t frameIndex = m_renderingDevice->GetCurrentFrameIndex();
		const auto [viewportWidth, viewportHeight] = m_renderingDevice->GetSwapChainExtent();

		const bool tlasValid = BuildAccelerationStructures(scene, frameIndex);
		BuildDrawStreams(scene, frameIndex, tlasValid);

		RenderPassContext ctx{};
		ctx.renderingDevice = m_renderingDevice;
		ctx.resourceManager = m_resourceManager;
		ctx.editor = m_editor;
		ctx.scene = scene;
		ctx.frameIndex = frameIndex;
		ctx.temporalFrameIndex = m_frameIndex > 0u ? m_frameIndex - 1u : 0u;
		ctx.swapChainImageIndex = imageIndex;
		ctx.viewportWidth = viewportWidth;
		ctx.viewportHeight = viewportHeight;
		const GlobalUniformData* frameUniforms = GetGlobalUniformBuffer(frameIndex);
		ctx.deltaTime = frameUniforms->deltaTime;
		ctx.elapsedTime = frameUniforms->time;
		ctx.useMsaa = m_renderingDevice->IsMsaaEnabled();
		ctx.topLevelAS = tlasValid ? m_tlasHandles[frameIndex] : Handle{};
		ctx.colorTarget = m_colorTarget;
		ctx.depthTarget = m_depthTarget;
		ctx.gbufferAlbedo = m_gbufferAlbedo;
		ctx.gbufferNormal = m_gbufferNormal;
		ctx.gbufferMaterial = m_gbufferMaterial;
		ctx.gbufferMotion = m_gbufferMotion;
		ctx.gbufferEmissive = m_gbufferEmissive;
		ctx.prevDepthTarget = m_prevDepthTarget;
		const uint32_t readIdx = m_temporalReadIndex;
		const uint32_t writeIdx = 1u - readIdx;

		ctx.prevNormalTarget = m_prevNormalTarget;
		ctx.hdrColor = m_hdrColor;
		ctx.waterSceneColorCopy = m_waterSceneColorCopy;
		ctx.waterDepthCopy = m_waterDepthCopy;
		ctx.waterUnderwaterColor = m_waterUnderwaterColor;
		ctx.waterUnderwaterDepth = m_waterUnderwaterDepth;
		ctx.waterReflectionTargets = m_waterReflectionTargets;
		ctx.waterReflectionGlobalDescriptorSet = m_waterReflectionGlobalDescriptorSets.size() > frameIndex ? m_waterReflectionGlobalDescriptorSets[frameIndex] : Handle{};
		ctx.waterReflectionDeferredDescriptorSet = m_waterReflectionDeferredDescriptorSets.size() > frameIndex ? m_waterReflectionDeferredDescriptorSets[frameIndex] : Handle{};
		ctx.waterReflectionSkyDescriptorSet = m_waterReflectionSkyDescriptorSets.size() > frameIndex ? m_waterReflectionSkyDescriptorSets[frameIndex] : Handle{};
		ctx.waterReflectionViewProj = m_waterReflectionViewProj;
		ctx.waterReflectionProjection = m_waterReflectionProjection;
		ctx.waterReflectionInverseProjection = m_waterReflectionInverseProjection;
		ctx.waterReflectionInverseViewProj = m_waterReflectionInverseViewProj;
		ctx.waterReflectionCameraPosition = m_waterReflectionCameraPosition;
		ctx.waterReflectionStream = m_waterReflectionDrawStream.get();
		ctx.waterReflectionTransparentStream = m_waterReflectionTransparentDrawStream.get();
		ctx.waterReflectionEnabled = m_waterReflectionEnabled;
		ctx.waterRefractionTargets = m_waterRefractionTargets;
		ctx.waterRefractionGlobalDescriptorSet = m_waterRefractionGlobalDescriptorSets.size() > frameIndex ? m_waterRefractionGlobalDescriptorSets[frameIndex] : Handle{};
		ctx.waterRefractionDeferredDescriptorSet = m_waterRefractionDeferredDescriptorSets.size() > frameIndex ? m_waterRefractionDeferredDescriptorSets[frameIndex] : Handle{};
		ctx.waterRefractionStream = m_waterRefractionDrawStream.get();
		ctx.waterRefractionTransparentStream = m_waterRefractionTransparentDrawStream.get();
		ctx.waterRefractionEnabled = m_waterRefractionEnabled;
		ctx.waterFoamCurrent = m_waterFoamCurrent;
		ctx.waterFoamHistory = m_waterFoamHistory;
		ctx.waterFoamTargetsNeedClear = m_waterFoamTargetsNeedClear;
		ctx.waterFoamStream = m_waterFoamDrawStream.get();
		ctx.taaHistoryRead = m_taaHistory[readIdx];
		ctx.taaResolved = m_taaHistory[writeIdx];
		ctx.rtShadowDenoiser = m_rtShadowDenoiser;
		ctx.sssOutput = m_sssOutput;
		ctx.aoDenoiser = m_aoDenoiser;
		ctx.aoRaw = m_aoRaw;
		ctx.aoDenoised = m_aoDenoised;
		ctx.transmittanceLUT = m_transmittanceLUT;
		ctx.multiScatteringLUT = m_multiScatteringLUT;
		ctx.skyViewLUT = m_skyViewLUT;
		ctx.irradianceLUT = m_irradianceLUT;
		ctx.prefilteredEnvLUT = m_prefilteredEnvLUT;
		ctx.brdfLUT = m_brdfLUT;
		ctx.globalDescriptorSet = m_globalDescriptorSets[frameIndex];
		ctx.deferredLightingDescriptorSet = m_deferredDescriptorSets[frameIndex];
		ctx.waterDescriptorSet = m_waterDescriptorSets.size() > frameIndex ? m_waterDescriptorSets[frameIndex] : Handle{};
		ctx.waterUnderwaterCompositeDescriptorSet = m_waterUnderwaterCompositeDescriptorSets.size() > frameIndex
			? m_waterUnderwaterCompositeDescriptorSets[frameIndex]
			: Handle{};
		ctx.lightTilingEnabled = RenderSettings::Get().enableLightTiling;
		ctx.tileLightCountBuffer = m_tileLightCountBuffers.size() > frameIndex ? m_tileLightCountBuffers[frameIndex] : Handle{};
		ctx.lightTileCountX = m_lightTileCountX;
		ctx.lightTileCountY = m_lightTileCountY;
		ctx.bloomTargetA = m_bloomTargetsA.size() > frameIndex ? m_bloomTargetsA[frameIndex] : Handle{};
		ctx.bloomTargetB = m_bloomTargetsB.size() > frameIndex ? m_bloomTargetsB[frameIndex] : Handle{};
		ctx.bloomPrefilterDescriptorSet = m_bloomPrefilterDescriptorSets.size() > frameIndex ? m_bloomPrefilterDescriptorSets[frameIndex] : Handle{};
		ctx.bloomBlurHDescriptorSet = m_bloomBlurHDescriptorSets.size() > frameIndex ? m_bloomBlurHDescriptorSets[frameIndex] : Handle{};
		ctx.bloomBlurVDescriptorSet = m_bloomBlurVDescriptorSets.size() > frameIndex ? m_bloomBlurVDescriptorSets[frameIndex] : Handle{};
		ctx.taaDescriptorSet = m_taaDescriptorSets[readIdx][frameIndex];
		ctx.tonemapDescriptorSet = m_tonemapDescriptorSets[readIdx][frameIndex];
		ctx.rcasResolved = m_rcasResolved;
		ctx.rcasDescriptorSet = m_rcasDescriptorSets[readIdx][frameIndex];
		ctx.linearClampSampler = m_linearClampSampler;
		ctx.rtShadowTraceDescriptorSet = m_rtShadowTraceDescriptorSets.size() > frameIndex ? m_rtShadowTraceDescriptorSets[frameIndex] : Handle{};

		auto assignDenoiserDescriptors = [&](FfxShadowDenoiserResources& resources, const FfxShadowDescriptorSets& descriptors) {
			resources.prepareDescriptorSet = descriptors.prepare.size() > frameIndex ? descriptors.prepare[frameIndex] : Handle{};
			for (uint32_t p = 0; p < 2; ++p)
				resources.classifyDescriptorSets[p] = descriptors.classify[p].size() > frameIndex ? descriptors.classify[p][frameIndex] : Handle{};
			for (uint32_t f = 0; f < 3; ++f)
				resources.filterDescriptorSets[f] = descriptors.filter[f].size() > frameIndex ? descriptors.filter[f][frameIndex] : Handle{};
		};
		assignDenoiserDescriptors(ctx.rtShadowDenoiser, m_rtShadowDescriptors);
		ctx.aoDenoiser.temporalDescriptorSet =
			m_aoDenoiseTemporalDescriptorSets.size() > frameIndex ? m_aoDenoiseTemporalDescriptorSets[frameIndex] : Handle{};
		for (uint32_t f = 0; f < 3; ++f)
		{
			ctx.aoDenoiser.filterDescriptorSets[f] = m_aoDenoiseFilterDescriptorSets[f].size() > frameIndex
				? m_aoDenoiseFilterDescriptorSets[f][frameIndex]
				: Handle{};
		}
		ctx.sssDescriptorSet = m_sssDescriptorSets[frameIndex];
		ctx.rtaoDescriptorSet = m_rtaoDescriptorSets.size() > frameIndex ? m_rtaoDescriptorSets[frameIndex] : Handle{};
		ctx.gtaoDescriptorSet = m_gtaoDescriptorSets[frameIndex];
		ctx.skyBrdfDescriptorSet = m_skyBrdfDescriptorSet;
		ctx.skyTransmittanceDescriptorSet = m_skyTransmittanceDescriptorSet;
		ctx.skyMultiScatteringDescriptorSet = m_skyMultiScatteringDescriptorSet;
		ctx.skyViewDescriptorSet = m_skyViewDescriptorSet;
		ctx.skyIrradianceDescriptorSet = m_skyIrradianceDescriptorSet;
		ctx.skyPrefilterDescriptorSet = m_skyPrefilterDescriptorSet;
		ctx.skyRenderDescriptorSet = m_skyRenderDescriptorSets[frameIndex];
		ctx.unjitteredViewProj = m_prevUnjitteredViewProj;
		ctx.projection = m_denoiserProjection;
		ctx.inverseProjection = m_denoiserInverseProjection;
		ctx.inverseViewProj = m_denoiserInverseViewProj;
		ctx.previousView = m_denoiserPreviousView;
		ctx.cameraPosition = m_denoiserCameraPosition;
		ctx.waterCameraCoverage = GetWaterClipBuffer(0, frameIndex)->camera.GetX();
		ctx.resetShadowHistory = m_resetShadowHistory;
		ctx.lightDirection = m_lightDirection;
		ctx.opaqueStream = m_opaqueDrawStream.get();
		ctx.transparentStream = m_transparentDrawStream.get();
		ctx.transparentBeforeWaterStream = m_transparentBeforeWaterDrawStream.get();
		ctx.waterStream = m_waterDrawStream.get();
		ctx.waterUnderwaterStream = m_underwaterDrawStream.get();

		for (const auto& pass : m_passes)
			pass->Execute(ctx);

		m_waterFoamTargetsNeedClear = ctx.waterFoamTargetsNeedClear;
		if (ctx.waterFoamWritten)
			m_waterFoamHistoryValid = true;
		m_previousCameraPosition = ctx.cameraPosition;
		m_hasPreviousCameraPosition = true;

		if (m_depthTarget.IsValid() && m_prevDepthTarget.IsValid())
			m_renderingDevice->CopyTexture(m_depthTarget, m_prevDepthTarget);
		if (m_gbufferNormal.IsValid() && m_prevNormalTarget.IsValid())
			m_renderingDevice->CopyTexture(m_gbufferNormal, m_prevNormalTarget);

		m_temporalReadIndex = 1u - m_temporalReadIndex;
		m_resetShadowHistory = false;

		m_renderingDevice->EndFrame(imageIndex);
	}

	bool Renderer::BuildAccelerationStructures(Scene* scene, const uint32_t frameIndex)
	{
		const auto& settings = RenderSettings::Get();
		const bool	needTlas = m_rtSupported && (settings.enableRTShadows || settings.aoMode == EAOMode::RTAO || settings.enableRTLightShadows);
		if (!needTlas)
			return false;

		m_tlasInstancesScratch.clear();

		const auto& registry = scene->GetRegistry();
		const auto	meshView = scene->GetView<TransformComponent, MeshComponent>();
		for (auto [entity, transform, meshComp] : meshView.each())
		{
			if (meshComp.meshId == InvalidResourceId)
				continue;

			const bool isGrass = registry.all_of<GrassChunkComponent>(entity);
			if (!ShouldIncludeInAccelerationStructure(isGrass) || registry.all_of<WaterChunkComponent>(entity))
				continue;

			if (meshComp.materialId != InvalidResourceId)
			{
				const MaterialResourceCache* material = m_resourceManager->GetMaterialData(meshComp.materialId);
				if (material && material->alphaMode == EAlphaMode::Blend)
					continue;
			}

			const MeshResourceCache* meshData = m_resourceManager->GetMeshData(meshComp.meshId);
			if (!meshData || !meshData->vertexBuffer.IsValid() || !meshData->indexBuffer.IsValid() || meshData->indexCount == 0)
				continue;

			// Skip very heavy meshes (e.g. the 19.5M-triangle merged candle mesh): building
			// and storing their BLAS dominates the RT cost without visible benefit.
			if (settings.excludeHeavyMeshesFromRT &&
				meshData->indexCount / 3u > static_cast<uint32_t>(std::max(settings.rtHeavyMeshTriangleThreshold, 0)))
				continue;

			Handle blasHandle{};
			if (const auto it = m_blasCache.find(meshComp.meshId); it != m_blasCache.end())
			{
				blasHandle = it->second;
			}
			else
			{
				blasHandle = m_renderingDevice->CreateBlas(
					meshData->vertexBuffer,
					meshData->vertexCount,
					sizeof(VertexData),
					meshData->indexBuffer,
					meshData->indexCount
				);
				m_blasCache[meshComp.meshId] = blasHandle;
			}

			if (!blasHandle.IsValid())
				continue;

			const glm::mat4& m = transform.worldMatrix.Value();
			TlasInstanceDesc inst{};
			inst.blasHandle = blasHandle;
			inst.instanceCustomIndex = static_cast<uint32_t>(m_tlasInstancesScratch.size());
			inst.mask = 0xFF;
			inst.transform[0] = m[0][0];
			inst.transform[1] = m[1][0];
			inst.transform[2] = m[2][0];
			inst.transform[3] = m[3][0];
			inst.transform[4] = m[0][1];
			inst.transform[5] = m[1][1];
			inst.transform[6] = m[2][1];
			inst.transform[7] = m[3][1];
			inst.transform[8] = m[0][2];
			inst.transform[9] = m[1][2];
			inst.transform[10] = m[2][2];
			inst.transform[11] = m[3][2];
			m_tlasInstancesScratch.push_back(inst);
		}

		if (m_tlasInstancesScratch.empty())
			return false;

		m_renderingDevice->BuildOrUpdateTlas(
			m_tlasHandles[frameIndex],
			m_tlasScratchBuffers[frameIndex],
			m_tlasInstanceBuffers[frameIndex],
			m_tlasInstancesScratch
		);

		return m_tlasHandles[frameIndex].IsValid();
	}

	void Renderer::BuildDrawStreams(Scene* scene, const uint32_t frameIndex, const bool tlasValid)
	{
		const float	  aspectRatio = m_renderingDevice->GetAspectRatio();
		// The camera is a scene entity; CameraSystem caches its view state every frame.
		const SceneObject	   cameraObject = scene->GetCamera();
		const CameraComponent* camera = &cameraObject.GetComponent<CameraComponent>();

		Vector3 dirLightDirection = Vector3(0.0f, -1.0f, 0.0f);
		Vector3 dirLightColor = Vector3::One;
		float	dirLightIntensity = 0.0f;
		if (const auto dirLightView = scene->GetView<DirectionalLightComponent>(); dirLightView.begin() != dirLightView.end())
		{
			const auto& dirLight = dirLightView.get<DirectionalLightComponent>(*dirLightView.begin());
			dirLightDirection = dirLight.direction;
			dirLightColor = dirLight.color;
			dirLightIntensity = dirLight.illuminanceLux;
		}

		const auto&	   settings = RenderSettings::Get();
		const auto [swapW, swapH] = m_renderingDevice->GetSwapChainExtent();

		const Matrix4& viewMatrix = camera->viewMatrix;
		const Matrix4  projMatrix = camera->GetProjectionMatrix(aspectRatio);
		const Matrix4  unjitteredViewProj = projMatrix * viewMatrix;

		// Lights are culled against the UNJITTERED frustum (meshes use the TAA-jittered
		// viewProj instead): jitter would make boundary lights pop frame-to-frame.
		const Frustum  lightCullFrustum = Frustum::FromViewProjection(unjitteredViewProj);
		const uint32_t pointLightCount = UploadLights(scene, frameIndex, lightCullFrustum, camera->worldPosition);
		Metrics::SetPointLightCount(pointLightCount);

		m_denoiserPreviousView = m_denoiserCurrentView;
		m_denoiserCurrentView = viewMatrix;
		m_denoiserProjection = projMatrix;
		m_denoiserInverseProjection = projMatrix.Inverted();
		m_denoiserInverseViewProj = unjitteredViewProj.Inverted();
		m_denoiserCameraPosition = camera->worldPosition;
		Matrix4		   jitteredProj = projMatrix;
		if (settings.enableTAA && settings.debugView == EDebugViewMode::Final && swapW > 0 && swapH > 0)
		{
			const uint32_t sampleIdx = (m_frameIndex % 16u) + 1u;
			const float	   jitterX = (Halton(sampleIdx, 2u) - 0.5f) * (2.0f / static_cast<float>(swapW));
			const float	   jitterY = (Halton(sampleIdx, 3u) - 0.5f) * (2.0f / static_cast<float>(swapH));
			jitteredProj = Matrix4::Identity.Translate(jitterX, jitterY, 0.0f) * projMatrix;
		}
		const Matrix4 viewProj = jitteredProj * viewMatrix;
		const Frustum frustum = Frustum::FromViewProjection(viewProj);

		const auto globalUniform = GetGlobalUniformBuffer(frameIndex);
		globalUniform->view = viewMatrix;
		globalUniform->projection = jitteredProj;
		globalUniform->viewProj = viewProj;
		globalUniform->invViewProj = viewProj.Inverted();
		globalUniform->unjitteredViewProj = unjitteredViewProj;
		globalUniform->prevUnjitteredViewProj = m_frameIndex == 0 ? unjitteredViewProj : m_prevUnjitteredViewProj;
		globalUniform->lightDirection = dirLightDirection;
		globalUniform->sunAngularRadius = settings.sunAngularRadius;
		globalUniform->lightColor = dirLightColor;
		globalUniform->sunIlluminanceLux = dirLightIntensity;
		globalUniform->cameraPosition = camera->worldPosition;
		globalUniform->cameraExposure = camera->GetExposure();
		globalUniform->pointLightCount = pointLightCount;
		globalUniform->tileCountX = m_lightTileCountX;
		globalUniform->tileCountY = m_lightTileCountY;
		globalUniform->maxLightsPerTile = MAX_LIGHTS_PER_TILE;
		globalUniform->tileSizePx = LIGHT_TILE_SIZE_PX;
		globalUniform->emissiveIntensity = settings.emissiveIntensity;
		globalUniform->bloomIntensity = settings.bloomIntensity;
		globalUniform->frameIndex = m_frameIndex;
		globalUniform->screenWidth = swapW;
		globalUniform->screenHeight = swapH;
		globalUniform->debugView = static_cast<uint32_t>(settings.debugView);
		globalUniform->toneMapMode = static_cast<uint32_t>(settings.toneMapMode);

		const float elapsedTime = std::chrono::duration<float>(std::chrono::steady_clock::now() - m_startTime).count();
		const float deltaTime = (m_frameIndex > 0 && elapsedTime > m_lastFrameElapsedSeconds)
									? std::clamp(elapsedTime - m_lastFrameElapsedSeconds, 0.001f, 0.1f)
									: (1.0f / 60.0f);
		m_lastFrameElapsedSeconds = elapsedTime;

		const WaterSystemComponent* waterSystem = nullptr;
		const auto waterSystemView = scene->GetView<WaterSystemComponent>();
		if (waterSystemView.begin() != waterSystemView.end())
			waterSystem = &waterSystemView.get<WaterSystemComponent>(*waterSystemView.begin());
		const WaterCameraEvaluation waterCamera = EvaluateWaterCameraCoverage(
			camera->worldPosition, elapsedTime, settings.waterLevel, settings.waterWaveScale,
			settings.waterSubmersionBlendWidth, waterSystem);
		if (waterCamera.coverage > 0.001f)
			m_waterFoamHistoryValid = false; // never accumulate half-submerged foam

		const bool sunMoved = (m_frameIndex > 0u) && (Vector3::Distance2(m_lightDirection, dirLightDirection) > 1e-6f);
		if (sunMoved)
			m_resetShadowHistory = true;
		if (m_hasPreviousCameraPosition && Vector3::Distance2(m_previousCameraPosition, camera->worldPosition) > 100.0f)
			m_waterFoamHistoryValid = false; // camera cut/teleport: do not reproject stale foam

		uint32_t flags = 0u;
		if (m_rtSupported && settings.enableRTShadows && tlasValid)
			flags |= GlobalRenderFlags::RTShadowsEnabled;
		flags |= GlobalRenderFlags::ShadowDenoiserEnabled;
		if (settings.enableTAA)
			flags |= GlobalRenderFlags::TAAEnabled;
		if (m_frameIndex > 0u)
			flags |= GlobalRenderFlags::HistoryValid;
		if (settings.aoMode != EAOMode::Off)
			flags |= GlobalRenderFlags::AOEnabled;
		if (settings.enableScreenSpaceShadows)
			flags |= GlobalRenderFlags::BendSSSEnabled;
		if (settings.enableClouds)
			flags |= GlobalRenderFlags::VolumetricCloudsEnabled;
		if (sunMoved)
			flags |= GlobalRenderFlags::SunMoved;
		// Only enable tiling when this frame's tile buffers are alive (they are
		// destroyed while the window is minimized).
		if (settings.enableLightTiling && m_tileLightCountBuffers.size() > frameIndex && m_tileLightCountBuffers[frameIndex].IsValid())
			flags |= GlobalRenderFlags::LightTilingEnabled;
		if (settings.enableBloom && m_bloomTargetsA.size() > frameIndex && m_bloomTargetsA[frameIndex].IsValid())
			flags |= GlobalRenderFlags::BloomEnabled;
		if (m_waterFoamHistoryValid)
			flags |= GlobalRenderFlags::WaterFoamHistoryValid;
		if (m_rtSupported && settings.enableRTLightShadows && tlasValid)
			flags |= GlobalRenderFlags::RTLightShadowsEnabled;

		globalUniform->flags = flags;
		globalUniform->taaBlendFactor = settings.taaBlendFactor;
		globalUniform->skyLuminanceNits = settings.skyLuminanceNits;
		globalUniform->atmosphereAltitudeKm = settings.atmosphereAltitudeKm;
		globalUniform->atmosphereMieAnisotropy = settings.atmosphereMieAnisotropy;
		globalUniform->atmosphereMultiScatteringFactor = settings.atmosphereMultiScatteringFactor;
		globalUniform->atmosphereDensityScale = settings.atmosphereDensityScale;
		globalUniform->aoRadius = settings.aoRadius;
		globalUniform->aoPower = settings.aoStrength;
		globalUniform->irradianceIntensity = settings.irradianceIntensity;
		globalUniform->time = elapsedTime;
		globalUniform->waterLevel = settings.waterLevel;
		globalUniform->waterWaveScale = settings.waterWaveScale;
		globalUniform->waterFoamIntensity = settings.waterFoamIntensity;
		globalUniform->waterCausticsIntensity = settings.waterCausticsIntensity;
		globalUniform->waterFlowStrength = settings.waterFlowStrength;
		globalUniform->waterDetailNormalStrength = settings.waterDetailNormalStrength;
		globalUniform->waterSSRStrength = settings.waterSSRStrength;
		globalUniform->waterUnderwaterFogDensity = settings.waterUnderwaterFogDensity;
		globalUniform->waterSpecularAAStrength = settings.waterSpecularAAStrength;
		globalUniform->waterMurkiness = settings.waterMurkiness;
		globalUniform->waterWindSpeed = settings.waterWindSpeed;
		globalUniform->waterFoamPersistence = settings.waterFoamPersistence;
		globalUniform->waterFoamLifetime = settings.waterFoamLifetime;
		globalUniform->grassWindStrength = settings.grassWindStrength;
		globalUniform->grassWindSpeed = settings.grassWindSpeed;
		globalUniform->grassFadeDistance = settings.grassFadeDistance;
		globalUniform->deltaTime = deltaTime;
		globalUniform->cloudCoverage = settings.cloudCoverage;
		globalUniform->cloudDensity = settings.cloudDensity;
		globalUniform->cloudSpeed = settings.cloudSpeed;
		globalUniform->cloudShadowStrength = settings.cloudShadowStrength;

		// Main view never clips geometry. Offscreen water views use independent
		// clip UBOs because all passes are recorded before the frame is submitted.
		*GetWaterClipBuffer(0, frameIndex) = WaterClipData{};
		*GetWaterClipBuffer(1, frameIndex) = WaterClipData{};
		*GetWaterClipBuffer(2, frameIndex) = WaterClipData{};

		const bool waterDebugAllowed = settings.debugView == EDebugViewMode::Final || settings.debugView == EDebugViewMode::CloudTransmittance;
		m_waterReflectionEnabled = waterDebugAllowed && settings.enableWaterPlanarReflection && settings.waterPlanarReflectionStrength > 0.001f &&
			waterCamera.coverage < 0.999f && m_waterReflectionTargets.IsValid() && m_waterReflectionGlobalDescriptorSets.size() > frameIndex;
		Frustum waterReflectionFrustum = Frustum::FromViewProjection(unjitteredViewProj);
		WaterViewData waterView{};
		waterView.params = Vector4(0.0f, 0.0f, static_cast<float>(std::max(1u, m_waterRefractionTargets.width)),
			static_cast<float>(std::max(1u, m_waterRefractionTargets.height)));
		if (m_waterReflectionEnabled)
		{
			// Reflect the world across y=waterLevel, then mirror the camera view.
			// The mirrored view reverses winding; flipping clip X restores it.
			// Water sampling uses this exact same matrix, so the flip only changes
			// the target parametrization and not the reflected result.
			const Matrix4 reflectWorld = WaterReflectionPass::ReflectWorld(settings.waterLevel);
			const Matrix4 reflectedView = WaterReflectionPass::MakeReflectedView(viewMatrix, settings.waterLevel);
			m_waterReflectionProjection = WaterReflectionPass::MakeReflectionProjection(projMatrix);
			m_waterReflectionViewProj = m_waterReflectionProjection * reflectedView;
			m_waterReflectionInverseProjection = m_waterReflectionProjection.Inverted();
			m_waterReflectionInverseViewProj = m_waterReflectionViewProj.Inverted();
			m_waterReflectionCameraPosition = WaterReflectionPass::ReflectPosition(camera->worldPosition, settings.waterLevel);
			waterReflectionFrustum = Frustum::FromViewProjection(projMatrix * reflectedView);

			const auto reflectionUniform = GetWaterReflectionUniformBuffer(frameIndex);
			*reflectionUniform = *globalUniform;
			reflectionUniform->view = reflectedView;
			reflectionUniform->projection = m_waterReflectionProjection;
			reflectionUniform->viewProj = m_waterReflectionViewProj;
			reflectionUniform->invViewProj = m_waterReflectionInverseViewProj;
			reflectionUniform->unjitteredViewProj = m_waterReflectionViewProj;
			reflectionUniform->prevUnjitteredViewProj = m_waterReflectionViewProj;
			reflectionUniform->cameraPosition = m_waterReflectionCameraPosition;
			reflectionUniform->screenWidth = m_waterReflectionTargets.width;
			reflectionUniform->screenHeight = m_waterReflectionTargets.height;
			reflectionUniform->tileCountX = (m_waterReflectionTargets.width + LIGHT_TILE_SIZE_PX - 1u) / LIGHT_TILE_SIZE_PX;
			reflectionUniform->tileCountY = (m_waterReflectionTargets.height + LIGHT_TILE_SIZE_PX - 1u) / LIGHT_TILE_SIZE_PX;
			reflectionUniform->debugView = static_cast<uint32_t>(EDebugViewMode::Final);
			reflectionUniform->flags &= ~(GlobalRenderFlags::RTShadowsEnabled | GlobalRenderFlags::ShadowDenoiserEnabled |
				GlobalRenderFlags::TAAEnabled | GlobalRenderFlags::HistoryValid | GlobalRenderFlags::AOEnabled |
				GlobalRenderFlags::BendSSSEnabled | GlobalRenderFlags::VolumetricCloudsEnabled | GlobalRenderFlags::SunMoved |
				GlobalRenderFlags::BloomEnabled | GlobalRenderFlags::LightTilingEnabled | GlobalRenderFlags::RTLightShadowsEnabled);

			*GetWaterClipBuffer(1, frameIndex) = WaterReflectionPass::MakeClipPlane(settings.waterLevel, true);

			waterView.reflectionViewProj = m_waterReflectionViewProj;
			waterView.params.SetX(settings.waterPlanarReflectionStrength);
		}
		else
		{
			m_waterReflectionViewProj = Matrix4::Identity;
			m_waterReflectionProjection = Matrix4::Identity;
			m_waterReflectionInverseProjection = Matrix4::Identity;
			m_waterReflectionInverseViewProj = Matrix4::Identity;
			m_waterReflectionCameraPosition = camera->worldPosition;
		}

		m_waterRefractionEnabled = waterDebugAllowed && settings.enableWaterRefractionTarget && settings.waterRefractionTargetStrength > 0.001f &&
			waterCamera.coverage < 0.999f && m_waterRefractionTargets.IsValid() && m_waterRefractionGlobalDescriptorSets.size() > frameIndex;
		if (m_waterRefractionEnabled)
		{
			// Same camera as the main view, but independent uniforms allow the
			// offscreen resolution and disabled history/RT flags to differ.
			const auto refractionUniform = GetWaterRefractionUniformBuffer(frameIndex);
			*refractionUniform = *globalUniform;
			refractionUniform->screenWidth = m_waterRefractionTargets.width;
			refractionUniform->screenHeight = m_waterRefractionTargets.height;
			refractionUniform->tileCountX = (m_waterRefractionTargets.width + LIGHT_TILE_SIZE_PX - 1u) / LIGHT_TILE_SIZE_PX;
			refractionUniform->tileCountY = (m_waterRefractionTargets.height + LIGHT_TILE_SIZE_PX - 1u) / LIGHT_TILE_SIZE_PX;
			refractionUniform->debugView = static_cast<uint32_t>(EDebugViewMode::Final);
			refractionUniform->flags &= ~(GlobalRenderFlags::RTShadowsEnabled | GlobalRenderFlags::ShadowDenoiserEnabled |
				GlobalRenderFlags::TAAEnabled | GlobalRenderFlags::HistoryValid | GlobalRenderFlags::AOEnabled |
				GlobalRenderFlags::BendSSSEnabled | GlobalRenderFlags::VolumetricCloudsEnabled | GlobalRenderFlags::SunMoved |
				GlobalRenderFlags::BloomEnabled | GlobalRenderFlags::LightTilingEnabled | GlobalRenderFlags::RTLightShadowsEnabled);
			*GetWaterClipBuffer(2, frameIndex) = WaterReflectionPass::MakeClipPlane(settings.waterLevel, false);
			waterView.params.SetY(settings.waterRefractionTargetStrength);
		}
		auto uploadWaterClip = [&](const uint32_t viewIndex, const bool useMainCamera) {
			WaterClipData* clip = GetWaterClipBuffer(viewIndex, frameIndex);
			clip->bodyCount = waterSystem != nullptr
				? static_cast<uint32_t>(std::min(waterSystem->bodies.size(), static_cast<std::size_t>(MAX_WATER_BODIES)))
				: 0u;
			clip->submersionBlendWidth = settings.waterSubmersionBlendWidth;
			clip->camera = useMainCamera
				? Vector4(waterCamera.coverage, static_cast<float>(waterCamera.bodyIndex + 1), waterCamera.staticDepth, waterCamera.surfaceY)
				: Vector4(0.0f, 0.0f, 0.0f, settings.waterLevel);
			if (waterSystem == nullptr)
				return;
			for (uint32_t i = 0; i < clip->bodyCount; ++i)
			{
				const WaterBodyDescriptor& body = waterSystem->bodies[i];
				clip->bodies[i].ellipse = Vector4(body.centerX, body.centerZ,
					1.0f / std::max(body.radiusX, 1e-3f), 1.0f / std::max(body.radiusZ, 1e-3f));
				clip->bodies[i].params = Vector4(body.waterLevel, std::max(body.depth, 0.05f),
					body.blendMargin, std::max(body.outerRadius, 1.001f));
			}
		};
		uploadWaterClip(0u, true);
		uploadWaterClip(1u, false); // reflected view: no main-camera underwater fog
		uploadWaterClip(2u, false); // refraction view: avoid fogging the target twice

		*GetWaterViewBuffer(frameIndex) = waterView;

		m_lightDirection = dirLightDirection;
		m_prevUnjitteredViewProj = unjitteredViewProj;
		++m_frameIndex;

		Metrics::SetCameraCoordinates(camera->worldPosition.GetX(), camera->worldPosition.GetY(), camera->worldPosition.GetZ());

		const auto meshView = scene->GetView<TransformComponent, MeshComponent>();
		const auto estimatedCount = static_cast<uint32_t>(meshView.size_hint());
		m_opaqueDrawStream->Reset(estimatedCount);
		m_transparentDrawStream->Reset(estimatedCount / 4);
		m_transparentBeforeWaterDrawStream->Reset(estimatedCount / 4);
		m_waterDrawStream->Reset(estimatedCount / 8);
		m_underwaterDrawStream->Reset(estimatedCount / 8);
		m_waterReflectionDrawStream->Reset(estimatedCount);
		m_waterReflectionTransparentDrawStream->Reset(estimatedCount / 4);
		m_waterRefractionDrawStream->Reset(estimatedCount);
		m_waterRefractionTransparentDrawStream->Reset(estimatedCount / 4);
		m_waterFoamDrawStream->Reset(estimatedCount / 8);

		const Handle  globalSetHandle = m_globalDescriptorSets[frameIndex];
		const Handle  reflectionGlobalSetHandle = m_waterReflectionEnabled ? m_waterReflectionGlobalDescriptorSets[frameIndex] : Handle{};
		const Handle  refractionGlobalSetHandle = m_waterRefractionEnabled ? m_waterRefractionGlobalDescriptorSets[frameIndex] : Handle{};
		const Handle  pointLightSetHandle = m_pointLightDescriptorSets[frameIndex];
		const Vector3 cameraPos = camera->worldPosition;

		// Bind the TLAS to the forward PointLights set for opt-in per-light RT
		// shadow rays. Always written: VK_NULL_HANDLE when the feature is off
		// or the TLAS is invalid, so validation layers see a written descriptor.
		// The shader gates tracing behind the RTLightShadowsEnabled flag.
		if (pointLightSetHandle.IsValid() && m_renderingDevice->IsRayQuerySupported())
		{
			const Handle tlasHandle = (tlasValid && settings.enableRTLightShadows) ? m_tlasHandles[frameIndex] : Handle{};
			m_renderingDevice->UpdateDescriptorAccelerationStructure(pointLightSetHandle, 3, tlasHandle);
		}

		for (auto [entity, transform, meshComp] : meshView.each())
		{
			if (meshComp.meshId == InvalidResourceId)
				continue;

			const MeshResourceCache* meshData = m_resourceManager->GetMeshData(meshComp.meshId);
			if (!meshData)
				continue;

			// Cull the main and mirrored views independently: geometry behind the
			// main camera can still be visible in a lake reflection.
			const bool inMainView = frustum.IntersectsLocalAABB(meshData->boundsMin, meshData->boundsMax, transform.worldMatrix);
			const bool inReflectionView = m_waterReflectionEnabled &&
				waterReflectionFrustum.IntersectsLocalAABB(meshData->boundsMin, meshData->boundsMax, transform.worldMatrix);
			if (!inMainView && !inReflectionView)
			{
				Metrics::AddCulledDrawCall();
				continue;
			}

			if (scene->GetRegistry().all_of<WaterChunkComponent>(entity))
			{
				const PipelineResourceCache* waterPipe = m_resourceManager->GetPipelineData("Water::Surface");
				if (!waterPipe)
					continue;
				DrawPacket					 packet{};
				packet.pipeline = waterPipe->pipeline;
				packet.pipelineLayoutName = waterPipe->layoutName;
				packet.vertexBuffer = meshData->vertexBuffer;
				packet.indexBuffer = meshData->indexBuffer;
				packet.indexCount = meshData->indexCount;
				packet.descriptorSets[0] = globalSetHandle;
				packet.descriptorSets[1] = m_waterDescriptorSets[frameIndex];
				packet.descriptorSetCount = 2;
				packet.SetPushConstant(DynamicUniformData{transform.worldMatrix, transform.prevWorldMatrix}, ShaderStageFlags::Vertex);
				packet.distanceToCamera = Vector3::Distance2(cameraPos, transform.GetWorldPosition());
				if (inMainView)
				{
					m_waterDrawStream->Draw(packet);
					const PipelineResourceCache* underwaterPipe = m_resourceManager->GetPipelineData("Water::Underwater");
					if (underwaterPipe)
					{
						DrawPacket underwaterPacket = packet;
						underwaterPacket.pipeline = underwaterPipe->pipeline;
						underwaterPacket.pipelineLayoutName = underwaterPipe->layoutName;
						m_underwaterDrawStream->Draw(underwaterPacket);
					}
					const PipelineResourceCache* foamPipe = m_resourceManager->GetPipelineData("Water::Foam");
					if (foamPipe)
					{
						DrawPacket foamPacket = packet;
						foamPacket.pipeline = foamPipe->pipeline;
						foamPacket.pipelineLayoutName = foamPipe->layoutName;
						m_waterFoamDrawStream->Draw(foamPacket);
					}
				}
				continue;
			}

			if (scene->GetRegistry().all_of<GrassChunkComponent>(entity))
			{
				if (!settings.enableProceduralGrass)
					continue;
				const PipelineResourceCache* grassPipe = m_resourceManager->GetPipelineData("GBuffer::Grass");
				DrawPacket					 packet{};
				packet.pipeline = grassPipe->pipeline;
				packet.pipelineLayoutName = grassPipe->layoutName;
				packet.vertexBuffer = meshData->vertexBuffer;
				packet.indexBuffer = meshData->indexBuffer;
				packet.indexCount = meshData->indexCount;
				packet.descriptorSets[0] = globalSetHandle;
				packet.descriptorSetCount = 1;
				packet.SetPushConstant(DynamicUniformData{transform.worldMatrix, transform.prevWorldMatrix}, ShaderStageFlags::Vertex);
				packet.distanceToCamera = Vector3::Distance2(cameraPos, transform.GetWorldPosition());
				if (inMainView)
					m_opaqueDrawStream->Draw(packet);
				if (inReflectionView)
				{
					DrawPacket reflectionPacket = packet;
					reflectionPacket.descriptorSets[0] = reflectionGlobalSetHandle;
					reflectionPacket.distanceToCamera = Vector3::Distance2(m_waterReflectionCameraPosition, transform.GetWorldPosition());
					m_waterReflectionDrawStream->Draw(reflectionPacket);
				}
				if (inMainView && m_waterRefractionEnabled)
				{
					DrawPacket refractionPacket = packet;
					refractionPacket.descriptorSets[0] = refractionGlobalSetHandle;
					m_waterRefractionDrawStream->Draw(refractionPacket);
				}
				continue;
			}

			// Resolve Material (lazy fallback to default material if entity only set textureId)
			ResourceId materialId = meshComp.materialId;
			if (materialId == InvalidResourceId)
			{
				MaterialCreateInfo fallbackMat{};
				fallbackMat.diffuseTextureId = meshComp.textureId;
				materialId = m_resourceManager->CreateMaterial(fallbackMat);
				meshComp.materialId = materialId;
			}

			const MaterialResourceCache* material = m_resourceManager->GetMaterialData(materialId);
			const PipelineResourceCache* pipeline = m_resourceManager->GetPipelineData(material->pipelineName);

			const float distance = Vector3::Distance2(cameraPos, transform.GetWorldPosition());
			const bool	isTransparent = (material->alphaMode == EAlphaMode::Blend);

			DrawPacket packet{};
			packet.pipeline = pipeline->pipeline;
			packet.pipelineLayoutName = pipeline->layoutName;
			packet.vertexBuffer = meshData->vertexBuffer;
			packet.indexBuffer = meshData->indexBuffer;
			packet.indexCount = meshData->indexCount;
			packet.descriptorSets[0] = globalSetHandle;
			packet.descriptorSets[1] = material->descriptorSetHandle;
			if (pipeline->layoutName == "GBuffer::Terrain")
			{
				packet.descriptorSetCount = 2;
			}
			else if (pipeline->layoutName == "Forward::PBR")
			{
				packet.descriptorSets[2] = pointLightSetHandle;
				packet.descriptorSets[3] = m_forwardIblDescriptorSet;
				packet.descriptorSetCount = 4;
			}
			else
			{
				packet.descriptorSets[2] = pointLightSetHandle;
				packet.descriptorSetCount = 3;
			}
			packet.SetPushConstant(DynamicUniformData{transform.worldMatrix, transform.prevWorldMatrix}, ShaderStageFlags::Vertex);
			packet.distanceToCamera = distance;
			packet.sortBackToFront = isTransparent;

			if (isTransparent)
			{
				if (inMainView)
				{
					const WaterBoundsY bounds = ComputeWorldBoundsY(meshData->boundsMin, meshData->boundsMax, transform.worldMatrix);
					const bool cameraAboveWater = waterCamera.coverage < 0.5f;
					if (ShouldRenderTransparentBeforeWater(bounds, cameraAboveWater, settings.waterLevel))
						m_transparentBeforeWaterDrawStream->Draw(packet);
					else
						m_transparentDrawStream->Draw(packet);
				}
				if (inReflectionView)
				{
					DrawPacket reflectionPacket = packet;
					reflectionPacket.descriptorSets[0] = reflectionGlobalSetHandle;
					reflectionPacket.distanceToCamera = Vector3::Distance2(m_waterReflectionCameraPosition, transform.GetWorldPosition());
					reflectionPacket.sortBackToFront = true;
					m_waterReflectionTransparentDrawStream->Draw(reflectionPacket);
				}
				if (inMainView && m_waterRefractionEnabled)
				{
					DrawPacket refractionPacket = packet;
					refractionPacket.descriptorSets[0] = refractionGlobalSetHandle;
					refractionPacket.sortBackToFront = true;
					m_waterRefractionTransparentDrawStream->Draw(refractionPacket);
				}
			}
			else
			{
				if (inMainView)
					m_opaqueDrawStream->Draw(packet);
				if (inReflectionView)
				{
					DrawPacket reflectionPacket = packet;
					reflectionPacket.descriptorSets[0] = reflectionGlobalSetHandle;
					reflectionPacket.distanceToCamera = Vector3::Distance2(m_waterReflectionCameraPosition, transform.GetWorldPosition());
					reflectionPacket.sortBackToFront = false;
					m_waterReflectionDrawStream->Draw(reflectionPacket);
				}
				if (inMainView && m_waterRefractionEnabled)
				{
					DrawPacket refractionPacket = packet;
					refractionPacket.descriptorSets[0] = refractionGlobalSetHandle;
					refractionPacket.sortBackToFront = false;
					m_waterRefractionDrawStream->Draw(refractionPacket);
				}
			}

			if (inMainView)
				Metrics::AddDrawCall(meshData->vertexCount);
		}
	}

	// Uploads the frame's punctual lights (points AND spots share the LightData
	// buffer) and returns the uploaded count. Frustum-culls against the unjittered
	// frustum, then caps the upload to the nearest maxPointLights lights (with
	// hysteresis against popping). The cull compute pass builds the per-tile lists
	// consumed by the deferred and forward shaders from this buffer.
	uint32_t Renderer::UploadLights(const Scene* scene, const uint32_t frameIndex, const Frustum& cullFrustum, const Vector3& cameraPosition) const
	{
		m_pointLightsScratch.clear();
		m_pointLightEntitiesScratch.clear();

		// Conservative margin: a light slightly outside the frustum can still illuminate
		// visible pixels near the screen edges; culling it would cause popping.
		constexpr float kCullRadiusMargin = 1.5f;

		const auto lightView = scene->GetView<TransformComponent, PointLightComponent>();
		for (auto [entity, transform, light] : lightView.each())
		{
			const Vector3 position = transform.GetWorldPosition();

			if (!cullFrustum.IntersectsSphere(position, light.radius * kCullRadiusMargin))
			{
				Metrics::AddCulledLight();
				continue;
			}

			LightData data{};
			data.position = position;
			data.radius = light.radius;
			data.color = light.color;
			data.luminousPowerLm = light.luminousPowerLm;
			data.type = ELightType::Point;
			m_pointLightsScratch.push_back(data);
			m_pointLightEntitiesScratch.push_back(static_cast<uint32_t>(entity));
		}

		// Spot lights share the same upload buffer as point lights: LightData carries
		// the cone parameters and the shaders branch on LightData::type. The cull is
		// the same conservative sphere test (the cone only shapes the beam at shading).
		const auto spotView = scene->GetView<TransformComponent, SpotLightComponent>();
		for (auto [entity, transform, light] : spotView.each())
		{
			const Vector3 position = transform.GetWorldPosition();

			if (!cullFrustum.IntersectsSphere(position, light.radius * kCullRadiusMargin))
			{
				Metrics::AddCulledLight();
				continue;
			}

			// Emission direction = the node's world -Z axis (glTF convention), so
			// rotating the node rotates the beam.
			const glm::mat4& worldMat = transform.worldMatrix.Value();
			const glm::vec3  dirGlm = glm::vec3(worldMat * glm::vec4(0.0f, 0.0f, -1.0f, 0.0f));
			const float	  dirLen = glm::length(dirGlm);

			LightData data{};
			data.position = position;
			data.radius = light.radius;
			data.color = light.color;
			data.luminousPowerLm = light.luminousPowerLm;
			data.direction = dirLen > 1e-6f ? Vector3(dirGlm / dirLen) : Vector3(0.0f, -1.0f, 0.0f);
			data.cosInnerCone = std::cos(light.innerConeAngle);
			data.cosOuterCone = std::cos(light.outerConeAngle);
			data.type = ELightType::Spot;
			m_pointLightsScratch.push_back(data);
			m_pointLightEntitiesScratch.push_back(static_cast<uint32_t>(entity));
		}

		// Cap the upload to the lights NEAREST the camera: with thousands of candles,
		// keeping the first N in entity order would light an arbitrary region of the
		// scene while the visible area stays dark. The cap is a live render setting.
		const uint32_t maxLights = std::clamp(static_cast<uint32_t>(std::max(RenderSettings::Get().maxPointLights, 1)), 1u, MAX_LIGHT_CAPACITY);
		const uint32_t collectedCount = static_cast<uint32_t>(m_pointLightsScratch.size());

		const std::vector<LightData>* selectedLights = &m_pointLightsScratch;
		const LightData*			  uploadData = m_pointLightsScratch.data();
		uint32_t					  count = collectedCount;

		if (collectedCount > maxLights)
		{
			// Hysteresis: lights selected by the previous upload get a distance bonus,
			// so a light hovering around the cap boundary stays in the set instead of
			// flickering (see LightSelection.hpp).
			m_pointLightSelectionScratch = SelectNearestLightIndices(
				m_pointLightsScratch,
				m_pointLightEntitiesScratch,
				cameraPosition,
				maxLights,
				LIGHT_SELECTION_HYSTERESIS_KEEP,
				m_prevSelectedLightEntities);

			m_pointLightsSelectedScratch.clear();
			m_pointLightsSelectedScratch.reserve(maxLights);
			for (const uint32_t index : m_pointLightSelectionScratch)
				m_pointLightsSelectedScratch.push_back(m_pointLightsScratch[index]);
			uploadData = m_pointLightsSelectedScratch.data();
			selectedLights = &m_pointLightsSelectedScratch;
			count = maxLights;

			if (!m_warnedLightLimit)
			{
				Logger::Log<WARNING>("Point light count exceeds the upload cap ({}); only the nearest lights are uploaded", maxLights);
				m_warnedLightLimit = true;
			}
		}
		else
		{
			// Everything fits: refresh the hysteresis set with the full selection.
			m_prevSelectedLightEntities.clear();
			for (const uint32_t entityId : m_pointLightEntitiesScratch)
				m_prevSelectedLightEntities.insert(entityId);
		}

		if (count > 0)
		{
			const auto handle = m_pointLightBuffer.at(frameIndex);
			m_renderingDevice->CopyDataToBuffer(handle, uploadData, count * sizeof(LightData));
		}

		return count;
	}

	void Renderer::CreateGlobalUniformBuffers()
	{
		const uint32_t frameCount = m_renderingDevice->GetMaxFramesInFlight();

		m_globalUniformBuffer.resize(frameCount);
		m_waterReflectionUniformBuffers.resize(frameCount);
		m_waterRefractionUniformBuffers.resize(frameCount);
		m_waterViewBuffers.resize(frameCount);
		for (auto& clipBuffers : m_waterClipBuffers)
			clipBuffers.resize(frameCount);

		for (uint32_t i = 0; i < frameCount; i++)
		{
			m_globalUniformBuffer[i] = m_renderingDevice->CreateUniformBuffer(sizeof(GlobalUniformData));
			m_waterReflectionUniformBuffers[i] = m_renderingDevice->CreateUniformBuffer(sizeof(GlobalUniformData));
			m_waterRefractionUniformBuffers[i] = m_renderingDevice->CreateUniformBuffer(sizeof(GlobalUniformData));
			m_waterViewBuffers[i] = m_renderingDevice->CreateUniformBuffer(sizeof(WaterViewData));
			*GetWaterViewBuffer(i) = WaterViewData{};

			for (uint32_t view = 0; view < static_cast<uint32_t>(m_waterClipBuffers.size()); ++view)
			{
				m_waterClipBuffers[view][i] = m_renderingDevice->CreateUniformBuffer(sizeof(WaterClipData));
				*GetWaterClipBuffer(view, i) = WaterClipData{};
			}
		}
	}

	void Renderer::CreateGlobalUniformDescriptorSets()
	{
		const auto frameCount = m_renderingDevice->GetMaxFramesInFlight();

		m_globalDescriptorSets.resize(frameCount);
		m_waterReflectionGlobalDescriptorSets.resize(frameCount);
		m_waterRefractionGlobalDescriptorSets.resize(frameCount);
		for (size_t i = 0; i < frameCount; i++)
		{
			constexpr auto size = sizeof(GlobalUniformData);
			m_globalDescriptorSets[i] = m_renderingDevice->CreateUniformBufferDescriptorSet(m_globalUniformBuffer.at(i), size, "GlobalUniforms");
			m_renderingDevice->UpdateDescriptorUniformBuffer(m_globalDescriptorSets[i], 1, m_waterClipBuffers[0][i], sizeof(WaterClipData));

			m_waterReflectionGlobalDescriptorSets[i] =
				m_renderingDevice->CreateUniformBufferDescriptorSet(m_waterReflectionUniformBuffers.at(i), size, "GlobalUniforms");
			m_renderingDevice->UpdateDescriptorUniformBuffer(m_waterReflectionGlobalDescriptorSets[i], 1, m_waterClipBuffers[1][i], sizeof(WaterClipData));

			m_waterRefractionGlobalDescriptorSets[i] =
				m_renderingDevice->CreateUniformBufferDescriptorSet(m_waterRefractionUniformBuffers.at(i), size, "GlobalUniforms");
			m_renderingDevice->UpdateDescriptorUniformBuffer(m_waterRefractionGlobalDescriptorSets[i], 1, m_waterClipBuffers[2][i], sizeof(WaterClipData));
		}

		Logger::Log<SUCCESS>("Vulkan global descriptor sets: ok (count: {})", m_globalDescriptorSets.size());
	}

	auto Renderer::GetGlobalUniformBuffer(const uint32_t frameIndex) const -> GlobalUniformData*
	{
		const auto handle = m_globalUniformBuffer.at(frameIndex);
		return static_cast<GlobalUniformData*>(m_renderingDevice->GetBufferData(handle));
	}

	auto Renderer::GetWaterReflectionUniformBuffer(const uint32_t frameIndex) const -> GlobalUniformData*
	{
		return static_cast<GlobalUniformData*>(m_renderingDevice->GetBufferData(m_waterReflectionUniformBuffers.at(frameIndex)));
	}

	auto Renderer::GetWaterRefractionUniformBuffer(const uint32_t frameIndex) const -> GlobalUniformData*
	{
		return static_cast<GlobalUniformData*>(m_renderingDevice->GetBufferData(m_waterRefractionUniformBuffers.at(frameIndex)));
	}

	auto Renderer::GetWaterClipBuffer(const uint32_t viewIndex, const uint32_t frameIndex) const -> WaterClipData*
	{
		return static_cast<WaterClipData*>(m_renderingDevice->GetBufferData(m_waterClipBuffers.at(viewIndex).at(frameIndex)));
	}

	auto Renderer::GetWaterViewBuffer(const uint32_t frameIndex) const -> WaterViewData*
	{
		return static_cast<WaterViewData*>(m_renderingDevice->GetBufferData(m_waterViewBuffers.at(frameIndex)));
	}

	void Renderer::CreateBloomTargets(const uint32_t width, const uint32_t height)
	{
		DestroyBloomTargets();

		const uint32_t frameCount = m_renderingDevice->GetMaxFramesInFlight();
		const uint32_t halfW = std::max(1u, width / 2u);
		const uint32_t halfH = std::max(1u, height / 2u);

		auto createBloomTarget = [&]() -> Handle {
			TextureCreateInfo desc{};
			desc.width = halfW;
			desc.height = halfH;
			desc.format = TextureFormat::R16G16B16A16_SFLOAT;
			desc.usage = TextureUsageFlags::Storage | TextureUsageFlags::Sampled;
			desc.useMsaa = false;
			desc.dedicated = true;
			desc.mipLevels = 1;
			return m_renderingDevice->CreateTexture(desc);
		};

		m_bloomTargetsA.resize(frameCount);
		m_bloomTargetsB.resize(frameCount);
		for (uint32_t i = 0; i < frameCount; ++i)
		{
			m_bloomTargetsA[i] = createBloomTarget();
			m_bloomTargetsB[i] = createBloomTarget();
		}

		// One descriptor set per blur step; fixed bindings point at this frame's
		// targets (the prefilter's source is updated per frame in PostProcessPass).
		if (m_bloomPrefilterDescriptorSets.size() != frameCount)
		{
			m_bloomPrefilterDescriptorSets.resize(frameCount);
			m_bloomBlurHDescriptorSets.resize(frameCount);
			m_bloomBlurVDescriptorSets.resize(frameCount);
			for (uint32_t i = 0; i < frameCount; ++i)
			{
				m_bloomPrefilterDescriptorSets[i] = m_renderingDevice->CreateDescriptorSet("PostProcess::Bloom");
				m_bloomBlurHDescriptorSets[i] = m_renderingDevice->CreateDescriptorSet("PostProcess::Bloom");
				m_bloomBlurVDescriptorSets[i] = m_renderingDevice->CreateDescriptorSet("PostProcess::Bloom");
			}
		}
		for (uint32_t i = 0; i < frameCount; ++i)
		{
			m_renderingDevice->UpdateDescriptorStorageImage(m_bloomPrefilterDescriptorSets[i], 1, m_bloomTargetsA[i]);

			m_renderingDevice->UpdateDescriptorCombinedImage(m_bloomBlurHDescriptorSets[i], 0, m_bloomTargetsA[i], m_linearClampSampler);
			m_renderingDevice->UpdateDescriptorStorageImage(m_bloomBlurHDescriptorSets[i], 1, m_bloomTargetsB[i]);

			m_renderingDevice->UpdateDescriptorCombinedImage(m_bloomBlurVDescriptorSets[i], 0, m_bloomTargetsB[i], m_linearClampSampler);
			m_renderingDevice->UpdateDescriptorStorageImage(m_bloomBlurVDescriptorSets[i], 1, m_bloomTargetsA[i]);
		}
	}

	void Renderer::DestroyBloomTargets()
	{
		for (Handle& handle : m_bloomTargetsA)
		{
			if (handle.IsValid())
				m_renderingDevice->DestroyTexture(handle);
			handle = {};
		}
		m_bloomTargetsA.clear();
		for (Handle& handle : m_bloomTargetsB)
		{
			if (handle.IsValid())
				m_renderingDevice->DestroyTexture(handle);
			handle = {};
		}
		m_bloomTargetsB.clear();
	}

	void Renderer::CreateLightTileBuffers()
	{
		DestroyLightTileBuffers();

		const uint32_t frameCount = m_renderingDevice->GetMaxFramesInFlight();
		const size_t   tileCount = static_cast<size_t>(m_lightTileCountX) * m_lightTileCountY;
		const size_t   countBufferSize = tileCount * sizeof(uint32_t);
		const size_t   indexBufferSize = tileCount * MAX_LIGHTS_PER_TILE * sizeof(uint32_t);

		m_tileLightCountBuffers.resize(frameCount);
		m_tileLightIndexBuffers.resize(frameCount);
		for (uint32_t i = 0; i < frameCount; ++i)
		{
			m_tileLightCountBuffers[i] = m_renderingDevice->CreateStorageBuffer(countBufferSize);
			m_tileLightIndexBuffers[i] = m_renderingDevice->CreateStorageBuffer(indexBufferSize);
		}
	}

	void Renderer::DestroyLightTileBuffers()
	{
		for (Handle& handle : m_tileLightCountBuffers)
		{
			if (handle.IsValid())
				m_renderingDevice->DestroyBuffer(handle);
			handle = {};
		}
		m_tileLightCountBuffers.clear();
		for (Handle& handle : m_tileLightIndexBuffers)
		{
			if (handle.IsValid())
				m_renderingDevice->DestroyBuffer(handle);
			handle = {};
		}
		m_tileLightIndexBuffers.clear();
	}

	void Renderer::CreatePointLightBuffers()
	{
		const uint32_t	   count = m_renderingDevice->GetMaxFramesInFlight();
		constexpr uint32_t bufferSize = MAX_LIGHT_CAPACITY * sizeof(LightData);

		m_pointLightBuffer.resize(count);
		for (uint32_t i = 0; i < count; i++)
			m_pointLightBuffer[i] = m_renderingDevice->CreateStorageBuffer(bufferSize);

		Logger::Log<SUCCESS>("Point light buffers: ok (count: {})", count);
	}

	void Renderer::CreatePointLightDescriptorSets()
	{
		const auto frameCount = m_renderingDevice->GetMaxFramesInFlight();

		m_pointLightDescriptorSets.resize(frameCount);
		for (size_t i = 0; i < frameCount; i++)
		{
			const auto	   handle = m_pointLightBuffer.at(i);
			constexpr auto size = MAX_LIGHT_CAPACITY * sizeof(LightData);

			m_pointLightDescriptorSets[i] = m_renderingDevice->CreateDescriptorSet("PointLights");
			// Bindings 1/2 (per-tile light lists) are written in EnsureRenderTargets
			// once the tile buffers exist.
			m_renderingDevice->UpdateDescriptorStorageBuffer(m_pointLightDescriptorSets[i], 0, handle, size);
		}

		Logger::Log<SUCCESS>("Point light descriptor sets: ok (count: {})", m_pointLightDescriptorSets.size());
	}
}
