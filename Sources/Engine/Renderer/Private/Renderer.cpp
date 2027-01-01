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
#include "Renderer/CloudNoiseGenerator.hpp"
#include "Renderer/LightSelection.hpp"
#include "Renderer/RenderSettings.hpp"
#include "Renderer/WaterTransparentRouting.hpp"

#include "Passes/AOPass.hpp"
#include "Passes/CloudCompositePass.hpp"
#include "Passes/DeferredLightingPass.hpp"
#include "Passes/EditorPass.hpp"
#include "Passes/FfxShadowDenoiser.hpp"
#include "Passes/ForwardOpaquePass.hpp"
#include "Passes/ForwardTransparentPass.hpp"
#include "Passes/GBufferPass.hpp"
#include "Passes/GpuCullPass.hpp"
#include "Passes/GrassComputePass.hpp"
#include "Passes/HiZPass.hpp"
#include "Passes/PostProcessPass.hpp"
#include "Passes/RTShadowPass.hpp"
#include "Passes/ScreenSpaceShadowPass.hpp"
#include "Passes/SkyAtmospherePass.hpp"
#include "Passes/WaterHeightfieldPrototypePass.hpp"
#include "Passes/WaterPass.hpp"
#include "Passes/WaterReflectionPass.hpp"
#include "Passes/WaterRefractionPass.hpp"

#include <Common/JobSystem.hpp>
#include <Common/Logger.hpp>
#include <Common/Metrics.hpp>
#include <Common/Random.hpp>
#include <Common/StartupProgress.hpp>
#include <RenderingDevice/RenderPassDescription.hpp>
#include <Data/Graphics/DynamicUniformData.hpp>
#include <Data/Graphics/GlobalUniformData.hpp>
#include <Data/Graphics/GrassGpuData.hpp>
#include <Data/Graphics/VertexData.hpp>
#include <Data/Graphics/WaterViewData.hpp>
#include <Editor/Editor.hpp>
#include <Renderer/System/GrassSystem.hpp>
#include <Renderer/System/LightSystem.hpp>
#include <Renderer/System/RenderSystem.hpp>
#include <Renderer/System/WaterSystem.hpp>
#include <RenderingDevice/Blueprint/PipelineLayoutBlueprint.hpp>
#include <RenderingDevice/BufferDescription.hpp>
#include <RenderingDevice/DrawStream.hpp>
#include <RenderingDevice/RenderingDevice.hpp>
#include <RenderingDevice/Types.hpp>
#include <RenderingDevice/VertexLayout.hpp>
#include <ResourceManager/PipelineBlueprint.hpp>
#include <unordered_set>
#include <ResourceManager/ResourceManager.hpp>
#include <ResourceManager/ResourceManager_Types.hpp>
#include <Scene/Scene.hpp>
#include <Scene/SceneObject.hpp>
#include <Scene/SceneObject_Components.hpp>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>

namespace BetterThanNothing
{
	constexpr uint32_t LIGHT_TILE_SIZE_PX = 16;
	// Tiles that exceed this fall back to the full light list (overflow flag in
	// light_cull.comp) instead of dropping lights.
	constexpr uint32_t MAX_LIGHTS_PER_TILE = 256;

	Renderer::Renderer(RenderingDevice* renderingDevice, ResourceManager* resourceManager, Editor* editor, const bool deferInit)
		: m_renderingDevice(renderingDevice), m_resourceManager(resourceManager), m_editor(editor)
	{
		m_rtSupported = m_renderingDevice->IsRayQuerySupported();
		RenderSettings::Get().rtSupported = m_rtSupported;
		m_tessellationSupported = m_renderingDevice->IsTessellationSupported();
		RenderSettings::Get().tessellationSupported = m_tessellationSupported;
		m_mdiSupported = m_renderingDevice->IsMultiDrawIndirectSupported();
		m_drawIndirectFirstInstanceSupported = m_renderingDevice->IsDrawIndirectFirstInstanceSupported();
		RenderSettings::Get().multiDrawIndirectSupported = m_mdiSupported;
		if (!m_rtSupported && RenderSettings::Get().aoMode == EAOMode::RTAO)
			RenderSettings::Get().aoMode = EAOMode::GTAO;

		const uint32_t maxFrames = m_renderingDevice->GetMaxFramesInFlight();
		m_tlasHandles.resize(maxFrames);
		m_tlasScratchBuffers.resize(maxFrames);
		m_tlasInstanceBuffers.resize(maxFrames);

		if (!deferInit)
			InitializeDeferred(nullptr, nullptr);
	}

	void Renderer::InitializeDeferred(StartupProgressTracker* progress, const std::atomic<bool>* cancelFlag)
	{
		if (m_initialized.load(std::memory_order_acquire))
			return;

		auto isCancelled = [&]() {
			return cancelFlag && cancelFlag->load(std::memory_order_acquire);
		};

		// Set 0: Global per-frame uniforms (camera + directional light + counts).
		// Binding 1 is a tiny per-view clip plane for offscreen water targets;
		// keeping it separate preserves the established GlobalUniformData layout.
		ShaderStageFlags globalStages = ShaderStageFlags::Vertex | ShaderStageFlags::Fragment | ShaderStageFlags::Compute;
		if (m_tessellationSupported)
			globalStages = globalStages | ShaderStageFlags::TessellationControl | ShaderStageFlags::TessellationEvaluation;
		const std::array<DescriptorBindingDesc, 2> globalBindings = {{
			{.binding = 0, .type = DescriptorType::UniformBufferDynamic, .count = 1, .stages = globalStages},
			{.binding = 1, .type = DescriptorType::UniformBufferDynamic, .count = 1, .stages = globalStages},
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
		const std::array<DescriptorBindingDesc, 5> forwardIblBindings = {{
			{.binding = 0, .type = DescriptorType::CombinedImageSampler, .count = 1, .stages = ShaderStageFlags::Fragment},
			{.binding = 1, .type = DescriptorType::CombinedImageSampler, .count = 1, .stages = ShaderStageFlags::Fragment},
			{.binding = 2, .type = DescriptorType::CombinedImageSampler, .count = 1, .stages = ShaderStageFlags::Fragment},
			{.binding = 3, .type = DescriptorType::CombinedImageSampler, .count = 1, .stages = ShaderStageFlags::Fragment},
			{.binding = 4, .type = DescriptorType::CombinedImageSampler, .count = 1, .stages = ShaderStageFlags::Fragment},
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

		// Preload/compile all engine shaders in parallel before pipeline creation.
		{
			std::vector<std::string_view> shaderPaths = {
				"Shaders/main/main.vert",
				"Shaders/main/main.frag",
				"Shaders/gbuffer/gbuffer.vert",
				"Shaders/gbuffer/gbuffer.frag",
				"Shaders/gbuffer/terrain_gbuffer.frag",
				"Shaders/gbuffer/grass_gbuffer.vert",
				"Shaders/gbuffer/grass_gbuffer.frag",
				"Shaders/grass/grass_simulate.comp",
				"Shaders/grass/grass_cull.comp",
				"Shaders/grass/grass_instanced.vert",
				"Shaders/deferred/deferred_lighting.comp",
				"Shaders/deferred/light_cull.comp",
				"Shaders/hiz/hi_z_copy.comp",
				"Shaders/hiz/hi_z_downsample.comp",
				"Shaders/hiz/gpu_cull.comp",
				"Shaders/postprocess/taa.comp",
				"Shaders/postprocess/rcas.comp",
				"Shaders/postprocess/bloom_prefilter.comp",
				"Shaders/postprocess/bloom_blur.comp",
				"Shaders/rtshadows/ffx_shadows_prepare.comp",
				"Shaders/rtshadows/ffx_shadows_tile_classification.comp",
				"Shaders/rtshadows/ffx_shadows_filter.comp",
				"Shaders/rtshadows/bend_sss.comp",
				"Shaders/ao/gtao.comp",
				"Shaders/ao/ao_denoise.comp",
				"Shaders/sky/brdf_lut.comp",
				"Shaders/sky/transmittance_lut.comp",
				"Shaders/sky/multiscattering_lut.comp",
				"Shaders/sky/skyview_lut.comp",
				"Shaders/sky/ground_irradiance_lut.comp",
				"Shaders/sky/irradiance_convolve.comp",
				"Shaders/sky/prefilter_env.comp",
				"Shaders/sky/sky_render.comp",
				"Shaders/clouds/cloud_raymarch.comp",
				"Shaders/clouds/cloud_reproject.comp",
				"Shaders/clouds/cloud_composite.comp",
				"Shaders/sky/aerial_perspective_froxels.comp",
				"Shaders/clouds/cloud_shadow_map.comp",
				"Shaders/clouds/cloud_shadow_blur.comp",
				"Shaders/clouds/cloud_water_reflection.comp",
				"Shaders/water/water.vert",
				"Shaders/water/water.frag",
				"Shaders/water/water_foam.frag",
				"Shaders/water/water_underwater.frag",
				"Shaders/postprocess/tonemap.vert",
				"Shaders/water/water_underwater_composite.frag",
				"Shaders/postprocess/tonemap.frag",
			};
			if (m_rtSupported)
			{
				shaderPaths.push_back("Shaders/rtshadows/rt_shadows.comp");
				shaderPaths.push_back("Shaders/ao/rtao.comp");
			}
			if (m_tessellationSupported)
			{
				shaderPaths.push_back("Shaders/gbuffer/terrain_tess.vert");
				shaderPaths.push_back("Shaders/gbuffer/terrain_tess.tesc");
				shaderPaths.push_back("Shaders/gbuffer/terrain_tess.tese");
				shaderPaths.push_back("Shaders/water/water_tess.vert");
				shaderPaths.push_back("Shaders/water/water_tess.tesc");
				shaderPaths.push_back("Shaders/water/water_tess.tese");
			}
			if (m_mdiSupported)
			{
				shaderPaths.push_back("Shaders/gbuffer/gbuffer_mdi.vert");
				shaderPaths.push_back("Shaders/gbuffer/gbuffer_mdi.frag");
				shaderPaths.push_back("Shaders/gbuffer/terrain_mdi.vert");
				if (m_tessellationSupported)
					shaderPaths.push_back("Shaders/gbuffer/terrain_tess_mdi.vert");
			}
			shaderPaths.push_back("Shaders/gbuffer/gbuffer_instanced.vert");
			m_resourceManager->PreloadShadersParallel(shaderPaths);
		}
		if (isCancelled())
			return;

		const auto vertShader = m_resourceManager->LoadShader("Shaders/main/main.vert");
		const auto fragShader = m_resourceManager->LoadShader("Shaders/main/main.frag");

		// Batch all startup graphics & compute pipeline creation into parallel
		// worker VkPipelineCaches merged into the persistent device cache.
		{
			ResourceManager::PipelineBatchScope pipelineBatch(m_resourceManager);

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

		const auto						 gbufferVert = m_resourceManager->LoadShader("Shaders/gbuffer/gbuffer.vert");
		const auto						 gbufferFrag = m_resourceManager->LoadShader("Shaders/gbuffer/gbuffer.frag");
		const std::vector<TextureFormat> gbufferFormats = {
			TextureFormat::R8G8B8A8_UNORM, TextureFormat::R16G16_SFLOAT,	   TextureFormat::R8G8B8A8_UNORM,
			TextureFormat::R16G16_SFLOAT,  TextureFormat::R16G16B16A16_SFLOAT,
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

		const std::array<DescriptorBindingDesc, 1> instanceDataBindings = {{
			{.binding = 0, .type = DescriptorType::StorageBuffer, .count = 1, .stages = ShaderStageFlags::Vertex},
		}};
		m_renderingDevice->CreateDescriptorSetLayout("InstanceData", instanceDataBindings);
		m_renderingDevice->CreatePipelineLayout("GBuffer::Instanced", [&](PipelineLayoutBlueprint* blueprint) {
			blueprint->AddDescriptorSetLayout("GlobalUniforms");
			blueprint->AddDescriptorSetLayout("Material");
			blueprint->AddDescriptorSetLayout("InstanceData");
		});
		const auto gbufferInstancedVert = m_resourceManager->LoadShader("Shaders/gbuffer/gbuffer_instanced.vert");
		m_resourceManager->CreatePipeline("GBuffer::OpaqueInstanced", [&](PipelineBlueprint* blueprint) {
			blueprint->SetVertexLayout(vertexLayout)
				->AddShader(gbufferInstancedVert)
				->AddShader(gbufferFrag)
				->SetPipelineLayout("GBuffer::Instanced")
				->SetColorFormats(gbufferFormats)
				->SetDepthFormat(TextureFormat::D32_SFLOAT)
				->SetUseMsaa(false)
				->SetBlendEnable(false)
				->SetAlphaToCoverage(false)
				->SetDepthTest(true)
				->SetDepthWrite(true)
				->SetCullMode(CullMode::Back);
		});
		m_resourceManager->CreatePipeline("GBuffer::OpaqueDoubleSidedInstanced", [&](PipelineBlueprint* blueprint) {
			blueprint->SetVertexLayout(vertexLayout)
				->AddShader(gbufferInstancedVert)
				->AddShader(gbufferFrag)
				->SetPipelineLayout("GBuffer::Instanced")
				->SetColorFormats(gbufferFormats)
				->SetDepthFormat(TextureFormat::D32_SFLOAT)
				->SetUseMsaa(false)
				->SetBlendEnable(false)
				->SetAlphaToCoverage(false)
				->SetDepthTest(true)
				->SetDepthWrite(true)
				->SetCullMode(CullMode::None);
		});
		m_resourceManager->CreatePipeline("GBuffer::MaskedInstanced", [&](PipelineBlueprint* blueprint) {
			blueprint->SetVertexLayout(vertexLayout)
				->AddShader(gbufferInstancedVert)
				->AddShader(gbufferFrag)
				->SetPipelineLayout("GBuffer::Instanced")
				->SetColorFormats(gbufferFormats)
				->SetDepthFormat(TextureFormat::D32_SFLOAT)
				->SetUseMsaa(false)
				->SetBlendEnable(false)
				->SetAlphaToCoverage(false)
				->SetDepthTest(true)
				->SetDepthWrite(true)
				->SetCullMode(CullMode::None);
		});

		if (m_mdiSupported)
		{
			const uint32_t maxBindlessTex = std::min(MAX_BINDLESS_TEXTURES, m_renderingDevice->GetMaxBindlessTextures());
			const std::array<DescriptorBindingDesc, 3> bindlessSceneBindings = {{
				{.binding = 0, .type = DescriptorType::StorageBuffer, .count = 1, .stages = ShaderStageFlags::Vertex | ShaderStageFlags::Fragment},
				{.binding = 1, .type = DescriptorType::StorageBuffer, .count = 1, .stages = ShaderStageFlags::Fragment},
				{
					.binding = 2,
					.type = DescriptorType::CombinedImageSampler,
					.count = maxBindlessTex,
					.stages = ShaderStageFlags::Fragment,
					.bindingFlags = DescriptorBindingFlags::PartiallyBound |
									DescriptorBindingFlags::UpdateAfterBind |
									DescriptorBindingFlags::UpdateUnusedWhilePending,
				},
			}};
			m_renderingDevice->CreateDescriptorSetLayout("BindlessScene", bindlessSceneBindings);
			m_renderingDevice->CreatePipelineLayout("GBuffer::MDI", [&](PipelineLayoutBlueprint* blueprint) {
				blueprint->AddDescriptorSetLayout("GlobalUniforms");
				blueprint->AddDescriptorSetLayout("BindlessScene");
			});

			const auto gbufferMdiVert = m_resourceManager->LoadShader("Shaders/gbuffer/gbuffer_mdi.vert");
			const auto gbufferMdiFrag = m_resourceManager->LoadShader("Shaders/gbuffer/gbuffer_mdi.frag");

			m_resourceManager->CreatePipeline("GBuffer::OpaqueMDI", [&](PipelineBlueprint* blueprint) {
				blueprint->SetVertexLayout(vertexLayout)
					->AddShader(gbufferMdiVert)
					->AddShader(gbufferMdiFrag)
					->SetPipelineLayout("GBuffer::MDI")
					->SetColorFormats(gbufferFormats)
					->SetDepthFormat(TextureFormat::D32_SFLOAT)
					->SetUseMsaa(false)
					->SetBlendEnable(false)
					->SetAlphaToCoverage(false)
					->SetDepthTest(true)
					->SetDepthWrite(true)
					->SetCullMode(CullMode::Back);
			});

			m_resourceManager->CreatePipeline("GBuffer::OpaqueDoubleSidedMDI", [&](PipelineBlueprint* blueprint) {
				blueprint->SetVertexLayout(vertexLayout)
					->AddShader(gbufferMdiVert)
					->AddShader(gbufferMdiFrag)
					->SetPipelineLayout("GBuffer::MDI")
					->SetColorFormats(gbufferFormats)
					->SetDepthFormat(TextureFormat::D32_SFLOAT)
					->SetUseMsaa(false)
					->SetBlendEnable(false)
					->SetAlphaToCoverage(false)
					->SetDepthTest(true)
					->SetDepthWrite(true)
					->SetCullMode(CullMode::None);
			});

			m_resourceManager->CreatePipeline("GBuffer::MaskedMDI", [&](PipelineBlueprint* blueprint) {
				blueprint->SetVertexLayout(vertexLayout)
					->AddShader(gbufferMdiVert)
					->AddShader(gbufferMdiFrag)
					->SetPipelineLayout("GBuffer::MDI")
					->SetColorFormats(gbufferFormats)
					->SetDepthFormat(TextureFormat::D32_SFLOAT)
					->SetUseMsaa(false)
					->SetBlendEnable(false)
					->SetAlphaToCoverage(false)
					->SetDepthTest(true)
					->SetDepthWrite(true)
					->SetCullMode(CullMode::None);
			});
		}

		std::array<DescriptorBindingDesc, 25> terrainBindings{};
		for (uint32_t b = 0; b < 24u; ++b)
			terrainBindings[b] = {.binding = b, .type = DescriptorType::CombinedImageSampler, .count = 1, .stages = ShaderStageFlags::Fragment};
		ShaderStageFlags heightfieldStages = ShaderStageFlags::Fragment;
		if (m_tessellationSupported)
			heightfieldStages = heightfieldStages | ShaderStageFlags::TessellationEvaluation;
		terrainBindings[24] = {.binding = 24, .type = DescriptorType::CombinedImageSampler, .count = 1, .stages = heightfieldStages};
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
		if (m_mdiSupported)
		{
			m_renderingDevice->CreatePipelineLayout("GBuffer::TerrainMDI", [&](PipelineLayoutBlueprint* blueprint) {
				blueprint->AddDescriptorSetLayout("GlobalUniforms");
				blueprint->AddDescriptorSetLayout("TerrainMaterial");
			});
			const auto terrainMdiVert = m_resourceManager->LoadShader("Shaders/gbuffer/terrain_mdi.vert");
			m_resourceManager->CreatePipeline("GBuffer::TerrainMDI", [&](PipelineBlueprint* blueprint) {
				blueprint->SetVertexLayout(vertexLayout)
					->AddShader(terrainMdiVert)
					->AddShader(terrainFrag)
					->SetPipelineLayout("GBuffer::TerrainMDI")
					->SetColorFormats(gbufferFormats)
					->SetDepthFormat(TextureFormat::D32_SFLOAT)
					->SetUseMsaa(false)
					->SetBlendEnable(false)
					->SetAlphaToCoverage(false)
					->SetDepthTest(true)
					->SetDepthWrite(true)
					->SetCullMode(CullMode::Back);
			});
		}
		if (m_tessellationSupported)
		{
			const auto terrainTessVert = m_resourceManager->LoadShader("Shaders/gbuffer/terrain_tess.vert");
			const auto terrainTessCtrl = m_resourceManager->LoadShader("Shaders/gbuffer/terrain_tess.tesc");
			const auto terrainTessEval = m_resourceManager->LoadShader("Shaders/gbuffer/terrain_tess.tese");
			m_resourceManager->CreatePipeline("GBuffer::TerrainTess", [&](PipelineBlueprint* blueprint) {
				blueprint->SetVertexLayout(vertexLayout)
					->AddShader(terrainTessVert)
					->AddShader(terrainTessCtrl)
					->AddShader(terrainTessEval)
					->AddShader(terrainFrag)
					->SetPipelineLayout("GBuffer::Terrain")
					->SetColorFormats(gbufferFormats)
					->SetDepthFormat(TextureFormat::D32_SFLOAT)
					->SetUseMsaa(false)
					->SetBlendEnable(false)
					->SetAlphaToCoverage(false)
					->SetDepthTest(true)
					->SetDepthWrite(true)
					->SetCullMode(CullMode::Back)
					->SetTopology(PrimitiveTopology::PatchList)
					->SetPatchControlPoints(3u);
			});
			if (m_mdiSupported)
			{
				const auto terrainTessMdiVert = m_resourceManager->LoadShader("Shaders/gbuffer/terrain_tess_mdi.vert");
				m_resourceManager->CreatePipeline("GBuffer::TerrainTessMDI", [&](PipelineBlueprint* blueprint) {
					blueprint->SetVertexLayout(vertexLayout)
						->AddShader(terrainTessMdiVert)
						->AddShader(terrainTessCtrl)
						->AddShader(terrainTessEval)
						->AddShader(terrainFrag)
						->SetPipelineLayout("GBuffer::TerrainMDI")
						->SetColorFormats(gbufferFormats)
						->SetDepthFormat(TextureFormat::D32_SFLOAT)
						->SetUseMsaa(false)
						->SetBlendEnable(false)
						->SetAlphaToCoverage(false)
						->SetDepthTest(true)
						->SetDepthWrite(true)
						->SetCullMode(CullMode::Back)
						->SetTopology(PrimitiveTopology::PatchList)
						->SetPatchControlPoints(3u);
				});
			}
		}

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

		// GPU-driven instanced & responsive grass pipelines (issue #57).
		const std::array<DescriptorBindingDesc, 10> grassComputeBindings = {{
			{.binding = 0, .type = DescriptorType::UniformBuffer, .count = 1, .stages = ShaderStageFlags::Compute},
			{.binding = 1, .type = DescriptorType::StorageBuffer, .count = 1, .stages = ShaderStageFlags::Compute},
			{.binding = 2, .type = DescriptorType::StorageBuffer, .count = 1, .stages = ShaderStageFlags::Compute},
			{.binding = 3, .type = DescriptorType::StorageBuffer, .count = 1, .stages = ShaderStageFlags::Compute},
			{.binding = 4, .type = DescriptorType::StorageBuffer, .count = 1, .stages = ShaderStageFlags::Compute},
			{.binding = 5, .type = DescriptorType::CombinedImageSampler, .count = 1, .stages = ShaderStageFlags::Compute},
			{.binding = 6, .type = DescriptorType::CombinedImageSampler, .count = 1, .stages = ShaderStageFlags::Compute},
			{.binding = 7, .type = DescriptorType::CombinedImageSampler, .count = 1, .stages = ShaderStageFlags::Compute},
			{.binding = 8, .type = DescriptorType::StorageBuffer, .count = 1, .stages = ShaderStageFlags::Compute},
			{.binding = 9, .type = DescriptorType::StorageBuffer, .count = 1, .stages = ShaderStageFlags::Compute},
		}};
		m_renderingDevice->CreateDescriptorSetLayout("Grass::Compute", grassComputeBindings);
		m_renderingDevice->CreatePipelineLayout("Grass::Compute", [&](PipelineLayoutBlueprint* blueprint) {
			blueprint->AddDescriptorSetLayout("Grass::Compute");
		});
		m_resourceManager->CreateComputePipeline("Grass::Simulate", m_resourceManager->LoadShader("Shaders/grass/grass_simulate.comp"), "Grass::Compute");
		m_resourceManager->CreateComputePipeline("Grass::Cull", m_resourceManager->LoadShader("Shaders/grass/grass_cull.comp"), "Grass::Compute");

		const std::array<DescriptorBindingDesc, 1> grassRenderBindings = {{
			{.binding = 0, .type = DescriptorType::StorageBuffer, .count = 1, .stages = ShaderStageFlags::Vertex},
		}};
		m_renderingDevice->CreateDescriptorSetLayout("Grass::Render", grassRenderBindings);
		m_renderingDevice->CreatePipelineLayout("GBuffer::GrassInstanced", [&](PipelineLayoutBlueprint* blueprint) {
			blueprint->AddDescriptorSetLayout("GlobalUniforms");
			blueprint->AddDescriptorSetLayout("Grass::Render");
		});
		const auto grassInstVert = m_resourceManager->LoadShader("Shaders/grass/grass_instanced.vert");
		m_resourceManager->CreatePipeline("GBuffer::GrassInstanced", [&](PipelineBlueprint* blueprint) {
			blueprint->SetVertexLayout(vertexLayout)
				->AddShader(grassInstVert)
				->AddShader(grassFrag)
				->SetPipelineLayout("GBuffer::GrassInstanced")
				->SetColorFormats(gbufferFormats)
				->SetDepthFormat(TextureFormat::D32_SFLOAT)
				->SetUseMsaa(false)
				->SetBlendEnable(false)
				->SetAlphaToCoverage(false)
				->SetDepthTest(true)
				->SetDepthWrite(true)
				->SetCullMode(CullMode::None);
		});

		const std::array<DescriptorBindingDesc, 24> deferredBindings = {{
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
			{.binding = 18, .type = DescriptorType::CombinedImageSampler, .count = 1, .stages = ShaderStageFlags::Compute},
			{.binding = 19, .type = DescriptorType::CombinedImageSampler, .count = 1, .stages = ShaderStageFlags::Compute},
			{.binding = 20, .type = DescriptorType::CombinedImageSampler, .count = 1, .stages = ShaderStageFlags::Compute},
			{.binding = 21, .type = DescriptorType::CombinedImageSampler, .count = 1, .stages = ShaderStageFlags::Compute},
			{.binding = 22, .type = DescriptorType::CombinedImageSampler, .count = 1, .stages = ShaderStageFlags::Compute},
			{.binding = 23, .type = DescriptorType::CombinedImageSampler, .count = 1, .stages = ShaderStageFlags::Compute},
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

		// Hi-Z pyramid copy + downsample pipelines (issue #70).
		const std::array<DescriptorBindingDesc, 2> hiZCopyBindings = {{
			{.binding = 0, .type = DescriptorType::CombinedImageSampler, .count = 1, .stages = ShaderStageFlags::Compute},
			{.binding = 1, .type = DescriptorType::StorageImage, .count = 1, .stages = ShaderStageFlags::Compute},
		}};
		m_renderingDevice->CreateDescriptorSetLayout("HiZ::Copy", hiZCopyBindings);
		m_renderingDevice->CreatePipelineLayout("HiZ::Copy", [&](PipelineLayoutBlueprint* blueprint) {
			blueprint->AddDescriptorSetLayout("HiZ::Copy");
			blueprint->AddPushConstant<HiZCopyPushConstants>(EShaderType::Compute);
		});
		m_resourceManager->CreateComputePipeline("HiZ::Copy", m_resourceManager->LoadShader("Shaders/hiz/hi_z_copy.comp"), "HiZ::Copy");

		const std::array<DescriptorBindingDesc, 2> hiZDownsampleBindings = {{
			{.binding = 0, .type = DescriptorType::StorageImage, .count = 1, .stages = ShaderStageFlags::Compute},
			{.binding = 1, .type = DescriptorType::StorageImage, .count = 1, .stages = ShaderStageFlags::Compute},
		}};
		m_renderingDevice->CreateDescriptorSetLayout("HiZ::Downsample", hiZDownsampleBindings);
		m_renderingDevice->CreatePipelineLayout("HiZ::Downsample", [&](PipelineLayoutBlueprint* blueprint) {
			blueprint->AddDescriptorSetLayout("HiZ::Downsample");
			blueprint->AddPushConstant<HiZDownsamplePushConstants>(EShaderType::Compute);
		});
		m_resourceManager->CreateComputePipeline("HiZ::Downsample", m_resourceManager->LoadShader("Shaders/hiz/hi_z_downsample.comp"), "HiZ::Downsample");

		// GPU-driven frustum + Hi-Z occlusion culling pipeline (issue #70 / #97 / #98).
		const std::array<DescriptorBindingDesc, 11> gpuCullBindings = {{
			{.binding = 0, .type = DescriptorType::UniformBuffer, .count = 1, .stages = ShaderStageFlags::Compute},
			{.binding = 1, .type = DescriptorType::StorageBuffer, .count = 1, .stages = ShaderStageFlags::Compute},
			{.binding = 2, .type = DescriptorType::StorageBuffer, .count = 1, .stages = ShaderStageFlags::Compute},
			{.binding = 3, .type = DescriptorType::StorageBuffer, .count = 1, .stages = ShaderStageFlags::Compute},
			{.binding = 4, .type = DescriptorType::StorageBuffer, .count = 1, .stages = ShaderStageFlags::Compute},
			{.binding = 5, .type = DescriptorType::StorageBuffer, .count = 1, .stages = ShaderStageFlags::Compute},
			{.binding = 6, .type = DescriptorType::CombinedImageSampler, .count = 1, .stages = ShaderStageFlags::Compute},
			{.binding = 7, .type = DescriptorType::StorageBuffer, .count = 1, .stages = ShaderStageFlags::Compute},
			{.binding = 8, .type = DescriptorType::StorageBuffer, .count = 1, .stages = ShaderStageFlags::Compute},
			{.binding = 9, .type = DescriptorType::StorageBuffer, .count = 1, .stages = ShaderStageFlags::Compute},
			{.binding = 10, .type = DescriptorType::StorageBuffer, .count = 1, .stages = ShaderStageFlags::Compute},
		}};
		m_renderingDevice->CreateDescriptorSetLayout("GpuCull", gpuCullBindings);
		m_renderingDevice->CreatePipelineLayout("GpuCull", [&](PipelineLayoutBlueprint* blueprint) {
			blueprint->AddDescriptorSetLayout("GpuCull");
		});
		m_resourceManager->CreateComputePipeline("GpuCull::Cull", m_resourceManager->LoadShader("Shaders/hiz/gpu_cull.comp"), "GpuCull");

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
			blueprint->AddPushConstant<TaaPushConstants>(EShaderType::Compute);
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
		m_resourceManager->CreateComputePipeline("PostProcess::RCAS", m_resourceManager->LoadShader("Shaders/postprocess/rcas.comp"), "PostProcess::RCAS");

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
		m_resourceManager->CreateComputePipeline("PostProcess::BloomPrefilter", m_resourceManager->LoadShader("Shaders/postprocess/bloom_prefilter.comp"), "PostProcess::Bloom");
		m_resourceManager->CreateComputePipeline("PostProcess::BloomBlur", m_resourceManager->LoadShader("Shaders/postprocess/bloom_blur.comp"), "PostProcess::Bloom");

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
		m_resourceManager->CreateComputePipeline("FfxShadows::Prepare", m_resourceManager->LoadShader("Shaders/rtshadows/ffx_shadows_prepare.comp"), "FfxShadows::Prepare");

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
		m_resourceManager->CreateComputePipeline("FfxShadows::TileClassification", m_resourceManager->LoadShader("Shaders/rtshadows/ffx_shadows_tile_classification.comp"), "FfxShadows::TileClassification");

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
		m_resourceManager->CreateComputePipeline("FfxShadows::Filter", m_resourceManager->LoadShader("Shaders/rtshadows/ffx_shadows_filter.comp"), "FfxShadows::Filter");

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

		const std::array<DescriptorBindingDesc, 3> multiScatBindings = {{
			{.binding = 0, .type = DescriptorType::CombinedImageSampler, .count = 1, .stages = ShaderStageFlags::Compute},
			{.binding = 1, .type = DescriptorType::StorageImage, .count = 1, .stages = ShaderStageFlags::Compute},
			{.binding = 2, .type = DescriptorType::CombinedImageSampler, .count = 1, .stages = ShaderStageFlags::Compute},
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

		// Ground-irradiance LUT (Bruneton E table, issue #43): 2 bindings —
		// 0=transmittanceLUT, 1=outGroundIrradianceLUT. First-order diffuse only
		// (no multiScatteringLUT input) so it can be computed BEFORE the MS LUT,
		// which then samples E for its ground-bounce term (acyclic order).
		const std::array<DescriptorBindingDesc, 2> groundIrradianceBindings = {{
			{.binding = 0, .type = DescriptorType::CombinedImageSampler, .count = 1, .stages = ShaderStageFlags::Compute},
			{.binding = 1, .type = DescriptorType::StorageImage, .count = 1, .stages = ShaderStageFlags::Compute},
		}};
		m_renderingDevice->CreateDescriptorSetLayout("Sky::GroundIrradianceLUT", groundIrradianceBindings);
		m_renderingDevice->CreatePipelineLayout("Sky::GroundIrradianceLUT", [&](PipelineLayoutBlueprint* blueprint) {
			blueprint->AddDescriptorSetLayout("GlobalUniforms");
			blueprint->AddDescriptorSetLayout("Sky::GroundIrradianceLUT");
		});
		m_resourceManager->CreateComputePipeline("Sky::GroundIrradianceLUT", m_resourceManager->LoadShader("Shaders/sky/ground_irradiance_lut.comp"), "Sky::GroundIrradianceLUT");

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

		// Sky render: 0=depth, 1=skyViewLUT, 2=transmittanceLUT,
		// 3=hdrColor (storage), 4=gbufferMotion (storage).
		// Volumetric clouds moved to the dedicated Clouds::Raymarch pipeline
		// (issue #52 phase 1 foundations, issue #63).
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

		// Dedicated volumetric cloud raymarch (issue #73 Phases 0, 2, 4):
		// 0=depth, 1=skyViewLUT, 2=transmittanceLUT, 3=cloudCoverageTex,
		// 4=cloudNoise3DTex, 5=cloudHalfTarget, 6=cloudHalfDepthTarget,
		// 7=hiZTex, 8=cloudHistoryRead, 9=PointLightBuffer,
		// 10=TileLightCountBuffer, 11=TileLightIndexBuffer.
		const std::array<DescriptorBindingDesc, 12> cloudRaymarchBindings = {{
			{.binding = 0, .type = DescriptorType::CombinedImageSampler, .count = 1, .stages = ShaderStageFlags::Compute},
			{.binding = 1, .type = DescriptorType::CombinedImageSampler, .count = 1, .stages = ShaderStageFlags::Compute},
			{.binding = 2, .type = DescriptorType::CombinedImageSampler, .count = 1, .stages = ShaderStageFlags::Compute},
			{.binding = 3, .type = DescriptorType::CombinedImageSampler, .count = 1, .stages = ShaderStageFlags::Compute},
			{.binding = 4, .type = DescriptorType::CombinedImageSampler, .count = 1, .stages = ShaderStageFlags::Compute},
			{.binding = 5, .type = DescriptorType::StorageImage, .count = 1, .stages = ShaderStageFlags::Compute},
			{.binding = 6, .type = DescriptorType::StorageImage, .count = 1, .stages = ShaderStageFlags::Compute},
			{.binding = 7, .type = DescriptorType::CombinedImageSampler, .count = 1, .stages = ShaderStageFlags::Compute},
			{.binding = 8, .type = DescriptorType::CombinedImageSampler, .count = 1, .stages = ShaderStageFlags::Compute},
			{.binding = 9, .type = DescriptorType::StorageBuffer, .count = 1, .stages = ShaderStageFlags::Compute},
			{.binding = 10, .type = DescriptorType::StorageBuffer, .count = 1, .stages = ShaderStageFlags::Compute},
			{.binding = 11, .type = DescriptorType::StorageBuffer, .count = 1, .stages = ShaderStageFlags::Compute},
		}};
		m_renderingDevice->CreateDescriptorSetLayout("Clouds::Raymarch", cloudRaymarchBindings);
		m_renderingDevice->CreatePipelineLayout("Clouds::Raymarch", [&](PipelineLayoutBlueprint* blueprint) {
			blueprint->AddDescriptorSetLayout("GlobalUniforms");
			blueprint->AddDescriptorSetLayout("Clouds::Raymarch");
		});
		m_resourceManager->CreateComputePipeline("Clouds::Raymarch", m_resourceManager->LoadShader("Shaders/clouds/cloud_raymarch.comp"), "Clouds::Raymarch");

		// Temporal reprojection for half-res volumetric clouds (issue #73 Phase 2).
		const std::array<DescriptorBindingDesc, 6> cloudReprojectBindings = {{
			{.binding = 0, .type = DescriptorType::CombinedImageSampler, .count = 1, .stages = ShaderStageFlags::Compute},
			{.binding = 1, .type = DescriptorType::CombinedImageSampler, .count = 1, .stages = ShaderStageFlags::Compute},
			{.binding = 2, .type = DescriptorType::CombinedImageSampler, .count = 1, .stages = ShaderStageFlags::Compute},
			{.binding = 3, .type = DescriptorType::CombinedImageSampler, .count = 1, .stages = ShaderStageFlags::Compute},
			{.binding = 4, .type = DescriptorType::StorageImage, .count = 1, .stages = ShaderStageFlags::Compute},
			{.binding = 5, .type = DescriptorType::StorageImage, .count = 1, .stages = ShaderStageFlags::Compute},
		}};
		m_renderingDevice->CreateDescriptorSetLayout("Clouds::Reproject", cloudReprojectBindings);
		m_renderingDevice->CreatePipelineLayout("Clouds::Reproject", [&](PipelineLayoutBlueprint* blueprint) {
			blueprint->AddDescriptorSetLayout("GlobalUniforms");
			blueprint->AddDescriptorSetLayout("Clouds::Reproject");
		});
		m_resourceManager->CreateComputePipeline("Clouds::Reproject", m_resourceManager->LoadShader("Shaders/clouds/cloud_reproject.comp"), "Clouds::Reproject");

		// Cloud composite into hdrColor after deferred lighting (issue #73 Phases 2, 5, 6).
		const std::array<DescriptorBindingDesc, 10> cloudCompositeBindings = {{
			{.binding = 0, .type = DescriptorType::CombinedImageSampler, .count = 1, .stages = ShaderStageFlags::Compute},
			{.binding = 1, .type = DescriptorType::StorageImage, .count = 1, .stages = ShaderStageFlags::Compute},
			{.binding = 2, .type = DescriptorType::CombinedImageSampler, .count = 1, .stages = ShaderStageFlags::Compute},
			{.binding = 3, .type = DescriptorType::CombinedImageSampler, .count = 1, .stages = ShaderStageFlags::Compute},
			{.binding = 4, .type = DescriptorType::StorageImage, .count = 1, .stages = ShaderStageFlags::Compute},
			{.binding = 5, .type = DescriptorType::CombinedImageSampler, .count = 1, .stages = ShaderStageFlags::Compute},
			{.binding = 6, .type = DescriptorType::CombinedImageSampler, .count = 1, .stages = ShaderStageFlags::Compute},
			{.binding = 7, .type = DescriptorType::CombinedImageSampler, .count = 1, .stages = ShaderStageFlags::Compute},
			{.binding = 8, .type = DescriptorType::CombinedImageSampler, .count = 1, .stages = ShaderStageFlags::Compute},
			{.binding = 9, .type = DescriptorType::CombinedImageSampler, .count = 1, .stages = ShaderStageFlags::Compute},
		}};
		m_renderingDevice->CreateDescriptorSetLayout("Clouds::Composite", cloudCompositeBindings);
		m_renderingDevice->CreatePipelineLayout("Clouds::Composite", [&](PipelineLayoutBlueprint* blueprint) {
			blueprint->AddDescriptorSetLayout("GlobalUniforms");
			blueprint->AddDescriptorSetLayout("Clouds::Composite");
		});
		m_resourceManager->CreateComputePipeline("Clouds::Composite", m_resourceManager->LoadShader("Shaders/clouds/cloud_composite.comp"), "Clouds::Composite");

		// Froxel volume aerial perspective (issue #62, #73 Phase 1).
		const std::array<DescriptorBindingDesc, 5> froxelAPBindings = {{
			{.binding = 0, .type = DescriptorType::CombinedImageSampler, .count = 1, .stages = ShaderStageFlags::Compute},
			{.binding = 1, .type = DescriptorType::CombinedImageSampler, .count = 1, .stages = ShaderStageFlags::Compute},
			{.binding = 2, .type = DescriptorType::CombinedImageSampler, .count = 1, .stages = ShaderStageFlags::Compute},
			{.binding = 3, .type = DescriptorType::StorageImage, .count = 1, .stages = ShaderStageFlags::Compute},
			{.binding = 4, .type = DescriptorType::CombinedImageSampler, .count = 1, .stages = ShaderStageFlags::Compute},
		}};
		m_renderingDevice->CreateDescriptorSetLayout("Sky::AerialPerspectiveFroxels", froxelAPBindings);
		m_renderingDevice->CreatePipelineLayout("Sky::AerialPerspectiveFroxels", [&](PipelineLayoutBlueprint* blueprint) {
			blueprint->AddDescriptorSetLayout("GlobalUniforms");
			blueprint->AddDescriptorSetLayout("Sky::AerialPerspectiveFroxels");
		});
		m_resourceManager->CreateComputePipeline("Sky::AerialPerspectiveFroxels", m_resourceManager->LoadShader("Shaders/sky/aerial_perspective_froxels.comp"), "Sky::AerialPerspectiveFroxels");

		// Raymarched cloud shadow map + blur mip chain (issue #65, #73 Phase 3).
		struct CloudShadowPushConstants
		{
			uint32_t mapSizeX;
			uint32_t mapSizeY;
			uint32_t sliceOffset;
			uint32_t sliceStride;
		};
		const std::array<DescriptorBindingDesc, 3> cloudShadowMapBindings = {{
			{.binding = 0, .type = DescriptorType::CombinedImageSampler, .count = 1, .stages = ShaderStageFlags::Compute},
			{.binding = 1, .type = DescriptorType::CombinedImageSampler, .count = 1, .stages = ShaderStageFlags::Compute},
			{.binding = 2, .type = DescriptorType::StorageImage, .count = 1, .stages = ShaderStageFlags::Compute},
		}};
		m_renderingDevice->CreateDescriptorSetLayout("Clouds::ShadowMap", cloudShadowMapBindings);
		m_renderingDevice->CreatePipelineLayout("Clouds::ShadowMap", [&](PipelineLayoutBlueprint* blueprint) {
			blueprint->AddDescriptorSetLayout("GlobalUniforms");
			blueprint->AddDescriptorSetLayout("Clouds::ShadowMap");
			blueprint->AddPushConstant<CloudShadowPushConstants>(EShaderType::Compute);
		});
		m_resourceManager->CreateComputePipeline("Clouds::ShadowMap", m_resourceManager->LoadShader("Shaders/clouds/cloud_shadow_map.comp"), "Clouds::ShadowMap");

		struct CloudShadowBlurPushConstants
		{
			uint32_t srcW;
			uint32_t srcH;
			uint32_t dstW;
			uint32_t dstH;
		};
		const std::array<DescriptorBindingDesc, 2> cloudShadowBlurBindings = {{
			{.binding = 0, .type = DescriptorType::StorageImage, .count = 1, .stages = ShaderStageFlags::Compute},
			{.binding = 1, .type = DescriptorType::StorageImage, .count = 1, .stages = ShaderStageFlags::Compute},
		}};
		m_renderingDevice->CreateDescriptorSetLayout("Clouds::ShadowBlur", cloudShadowBlurBindings);
		m_renderingDevice->CreatePipelineLayout("Clouds::ShadowBlur", [&](PipelineLayoutBlueprint* blueprint) {
			blueprint->AddDescriptorSetLayout("Clouds::ShadowBlur");
			blueprint->AddPushConstant<CloudShadowBlurPushConstants>(EShaderType::Compute);
		});
		m_resourceManager->CreateComputePipeline("Clouds::ShadowBlur", m_resourceManager->LoadShader("Shaders/clouds/cloud_shadow_blur.comp"), "Clouds::ShadowBlur");

		// Simplified cloud raymarch for water planar reflections (issue #73 Phase 5).
		const std::array<DescriptorBindingDesc, 8> cloudWaterReflBindings = {{
			{.binding = 0, .type = DescriptorType::CombinedImageSampler, .count = 1, .stages = ShaderStageFlags::Compute},
			{.binding = 1, .type = DescriptorType::CombinedImageSampler, .count = 1, .stages = ShaderStageFlags::Compute},
			{.binding = 2, .type = DescriptorType::CombinedImageSampler, .count = 1, .stages = ShaderStageFlags::Compute},
			{.binding = 3, .type = DescriptorType::CombinedImageSampler, .count = 1, .stages = ShaderStageFlags::Compute},
			{.binding = 4, .type = DescriptorType::CombinedImageSampler, .count = 1, .stages = ShaderStageFlags::Compute},
			{.binding = 5, .type = DescriptorType::CombinedImageSampler, .count = 1, .stages = ShaderStageFlags::Compute},
			{.binding = 6, .type = DescriptorType::StorageImage, .count = 1, .stages = ShaderStageFlags::Compute},
			{.binding = 7, .type = DescriptorType::StorageImage, .count = 1, .stages = ShaderStageFlags::Compute},
		}};
		m_renderingDevice->CreateDescriptorSetLayout("Clouds::WaterReflection", cloudWaterReflBindings);
		m_renderingDevice->CreatePipelineLayout("Clouds::WaterReflection", [&](PipelineLayoutBlueprint* blueprint) {
			blueprint->AddDescriptorSetLayout("GlobalUniforms");
			blueprint->AddDescriptorSetLayout("Clouds::WaterReflection");
		});
		m_resourceManager->CreateComputePipeline("Clouds::WaterReflection", m_resourceManager->LoadShader("Shaders/clouds/cloud_water_reflection.comp"), "Clouds::WaterReflection");

		// Animated Water Surface: 0=depth, 1=sceneColor, 2=transmittance,
		// 3=irradiance, 4=prefilteredEnv, 5=brdf, 6=planar reflection,
		// 7=per-frame water view data, 8=refraction color, 9=refraction depth,
		// 10=foam history, 11=current persistent foam state,
		// 12=photographic foam detail texture, 13=cloud shadow map,
		// 14=baked R32F terrain heightfield (for exact shoreline depth in water TES).
		ShaderStageFlags waterHeightfieldStages = ShaderStageFlags::Fragment;
		if (m_tessellationSupported)
			waterHeightfieldStages = waterHeightfieldStages | ShaderStageFlags::TessellationEvaluation;
		const std::array<DescriptorBindingDesc, 15> waterBindings = {{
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
			{.binding = 13, .type = DescriptorType::CombinedImageSampler, .count = 1, .stages = ShaderStageFlags::Fragment},
			{.binding = 14, .type = DescriptorType::CombinedImageSampler, .count = 1, .stages = waterHeightfieldStages},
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

		if (m_tessellationSupported)
		{
			const auto waterTessVert = m_resourceManager->LoadShader("Shaders/water/water_tess.vert");
			const auto waterTessCtrl = m_resourceManager->LoadShader("Shaders/water/water_tess.tesc");
			const auto waterTessEval = m_resourceManager->LoadShader("Shaders/water/water_tess.tese");
			m_resourceManager->CreatePipeline("Water::SurfaceTess", [&](PipelineBlueprint* blueprint) {
				blueprint->SetVertexLayout(vertexLayout)
					->AddShader(waterTessVert)
					->AddShader(waterTessCtrl)
					->AddShader(waterTessEval)
					->AddShader(waterFrag)
					->SetPipelineLayout("Water::Surface")
					->SetColorFormat(TextureFormat::R16G16B16A16_SFLOAT)
					->SetDepthFormat(TextureFormat::D32_SFLOAT)
					->SetUseMsaa(false)
					->SetBlendEnable(true)
					->SetAlphaToCoverage(false)
					->SetDepthTest(true)
					->SetDepthWrite(false)
					->SetCullMode(CullMode::None)
					->SetTopology(PrimitiveTopology::PatchList)
					->SetPatchControlPoints(3u);
			});
			m_resourceManager->CreatePipeline("Water::FoamTess", [&](PipelineBlueprint* blueprint) {
				blueprint->SetVertexLayout(vertexLayout)
					->AddShader(waterTessVert)
					->AddShader(waterTessCtrl)
					->AddShader(waterTessEval)
					->AddShader(waterFoamFrag)
					->SetPipelineLayout("Water::Surface")
					->SetColorFormat(TextureFormat::R16_SFLOAT)
					->SetDepthFormat(TextureFormat::D32_SFLOAT)
					->SetUseMsaa(false)
					->SetBlendEnable(false)
					->SetAlphaToCoverage(false)
					->SetDepthTest(true)
					->SetDepthWrite(false)
					->SetCullMode(CullMode::None)
					->SetTopology(PrimitiveTopology::PatchList)
					->SetPatchControlPoints(3u);
			});
			m_resourceManager->CreatePipeline("Water::UnderwaterTess", [&](PipelineBlueprint* blueprint) {
				blueprint->SetVertexLayout(vertexLayout)
					->AddShader(waterTessVert)
					->AddShader(waterTessCtrl)
					->AddShader(waterTessEval)
					->AddShader(waterUnderwaterFrag)
					->SetPipelineLayout("Water::Surface")
					->SetColorFormat(TextureFormat::R16G16B16A16_SFLOAT)
					->SetDepthFormat(TextureFormat::D32_SFLOAT)
					->SetUseMsaa(false)
					->SetBlendEnable(false)
					->SetAlphaToCoverage(false)
					->SetDepthTest(true)
					->SetDepthWrite(true)
					->SetCullMode(CullMode::None)
					->SetTopology(PrimitiveTopology::PatchList)
					->SetPatchControlPoints(3u);
			});
		}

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
		} // end PipelineBatchScope
		if (isCancelled())
			return;

		if (progress)
			progress->BeginStage("Initializing renderer resources...", 0.55f, 0.15f);

		// Draw streams and mesh/TLAS collection live in RenderSystem; per-frame
		// light, water and grass state live in their dedicated systems.
		m_renderSystem = std::make_unique<RenderSystem>(m_resourceManager, m_resourceManager ? m_resourceManager->GetJobSystem() : nullptr);
		m_lightSystem = std::make_unique<LightSystem>(m_resourceManager ? m_resourceManager->GetJobSystem() : nullptr);
		m_waterSystem = std::make_unique<WaterSystem>();
		m_grassSystem = std::make_unique<GrassSystem>();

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
		CreateInstanceBuffers();
		CreateGpuCullBuffers();
		CreateBindlessResources();
		CreateGrassGpuResources();
		if (progress)
		{
			progress->SetStepLabel("Generating atmosphere LUTs & cloud noise...");
			progress->AdvanceProgress(0.60f);
		}
		CreateAtmosphereLuts();
		CreateCloudTextures();
		EnsureCloudShadowMap(RenderSettings::Get().cloudShadowMapResolution);
		CreateFroxelAPTargets();
		CreateWaterReflectionCloudTargets();
		if (isCancelled())
		{
			if (progress)
				progress->EndStage();
			return;
		}
		if (progress)
		{
			progress->SetStepLabel("Creating render targets...");
			progress->AdvanceProgress(0.67f);
		}
		{
			const auto [swWidth, swHeight] = m_renderingDevice->GetSwapChainExtent();
			EnsureRenderTargets(swWidth, swHeight);
		}

		// Note: ForwardOpaquePass is not in the active pass list — all opaque
		// geometry renders through GBufferPass. It remains compatible with
		// ExecuteDrawStream indirect draws if re-enabled.
		AddPass(std::make_unique<GpuCullPass>());
		AddPass(std::make_unique<GrassComputePass>());
		AddPass(std::make_unique<GBufferPass>());
		AddPass(std::make_unique<HiZPass>());
		AddPass(std::make_unique<RTShadowPass>());
		AddPass(std::make_unique<ScreenSpaceShadowPass>());
		AddPass(std::make_unique<AOPass>());
		AddPass(std::make_unique<SkyAtmospherePass>());
		AddPass(std::make_unique<WaterReflectionPass>());
		AddPass(std::make_unique<WaterRefractionPass>());
		AddPass(std::make_unique<DeferredLightingPass>());
		// Composite the dedicated cloud target over hdrColor right after the
		// deferred lighting wrote the scene (issue #52 phase 1 foundations,
		// issue #63: clouds over geometry in aerial views).
		AddPass(std::make_unique<CloudCompositePass>());
		AddPass(std::make_unique<ForwardTransparentPass>(true));
		AddPass(std::make_unique<WaterPass>());
		AddPass(std::make_unique<ForwardTransparentPass>());
		AddPass(std::make_unique<PostProcessPass>());
		AddPass(std::make_unique<WaterHeightfieldPrototypePass>());
#ifndef NDEBUG
		if (m_editor)
			AddPass(std::make_unique<EditorPass>());
#endif

		if (progress)
			progress->EndStage();

		m_initialized.store(true, std::memory_order_release);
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
		DestroyWaterReflectionCloudTargets();
		DestroyFroxelAPTargets();
		DestroyCloudShadowMap();
		DestroyCloudTextures();
		DestroyRenderTargets();
		DestroyGrassGpuResources();
		DestroyBindlessResources();
		DestroyGpuCullBuffers();
		DestroyInstanceBuffers();

		if (m_globalDescriptorSet.IsValid())
			m_renderingDevice->DestroyDescriptorSet(m_globalDescriptorSet);
		if (m_globalUniformBuffer.IsValid())
			m_renderingDevice->DestroyBuffer(m_globalUniformBuffer);
		if (m_waterReflectionGlobalDescriptorSet.IsValid())
			m_renderingDevice->DestroyDescriptorSet(m_waterReflectionGlobalDescriptorSet);
		if (m_waterRefractionGlobalDescriptorSet.IsValid())
			m_renderingDevice->DestroyDescriptorSet(m_waterRefractionGlobalDescriptorSet);
		if (m_waterReflectionUniformBuffer.IsValid())
			m_renderingDevice->DestroyBuffer(m_waterReflectionUniformBuffer);
		if (m_waterRefractionUniformBuffer.IsValid())
			m_renderingDevice->DestroyBuffer(m_waterRefractionUniformBuffer);
		for (const Handle& handle : m_waterClipBuffers)
		{
			if (handle.IsValid())
				m_renderingDevice->DestroyBuffer(handle);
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
		for (const Handle& handle : m_cloudRaymarchDescriptorSets)
		{
			if (handle.IsValid())
				m_renderingDevice->DestroyDescriptorSet(handle);
		}
		for (const Handle& handle : m_cloudReprojectDescriptorSets)
		{
			if (handle.IsValid())
				m_renderingDevice->DestroyDescriptorSet(handle);
		}
		for (const Handle& handle : m_cloudCompositeDescriptorSets)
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

	std::unique_ptr<Renderer> Renderer::Create(RenderingDevice* renderingDevice, ResourceManager* resourceManager, Editor* editor, const bool deferInit)
	{
		return std::make_unique<Renderer>(renderingDevice, resourceManager, editor, deferInit);
	}

	bool Renderer::RenderLoadingFrame()
	{
#ifndef NDEBUG
		if (!m_renderingDevice || !m_editor)
			return false;

		const auto imageIndexOpt = m_renderingDevice->BeginLoadingFrame();
		if (!imageIndexOpt)
			return false;

		const uint32_t imageIndex = imageIndexOpt.value();

		const auto [swapWidth, swapHeight] = m_renderingDevice->GetSwapChainExtent();

		ColorAttachmentDesc colorAttachment{};
		colorAttachment.useSwapChainImage = true;
		colorAttachment.swapChainImageIndex = imageIndex;
		colorAttachment.loadOp = LoadOp::Clear;
		colorAttachment.storeOp = StoreOp::Store;
		colorAttachment.clearColor = {0.055f, 0.071f, 0.098f, 1.0f}; // #0E1219 — theme BgBase

		RenderPassDescriptor passDesc{};
		passDesc.colorAttachments = {colorAttachment};
		passDesc.width = swapWidth;
		passDesc.height = swapHeight;

		m_renderingDevice->BeginRenderPass(passDesc);
		m_editor->RenderDrawData();
		m_renderingDevice->EndRenderPass();

		m_renderingDevice->EndFrame(imageIndex);
		return true;
#else
		return false;
#endif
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

	Vector2 Renderer::ComputeTaaJitterNdc(const uint32_t frameIndex, const uint32_t width, const uint32_t height)
	{
		if (width == 0u || height == 0u)
			return Vector2::Zero;

		const uint32_t sampleIdx = (frameIndex % 16u) + 1u;
		const float	   jitterX = (Halton(sampleIdx, 2u) - 0.5f) * (2.0f / static_cast<float>(width));
		const float	   jitterY = (Halton(sampleIdx, 3u) - 0.5f) * (2.0f / static_cast<float>(height));
		return Vector2(jitterX, jitterY);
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

	SamplerDescription Renderer::MakeCloudCoverageSamplerDesc()
	{
		// Tileable 2D coverage map: bilinear filtering + Repeat wrap on both axes.
		SamplerDescription desc{};
		desc.magFilter = SamplerFilter::Linear;
		desc.minFilter = SamplerFilter::Linear;
		desc.mipmapMode = SamplerMipmapMode::Linear;
		desc.addressModeU = SamplerAddressMode::Repeat;
		desc.addressModeV = SamplerAddressMode::Repeat;
		desc.addressModeW = SamplerAddressMode::Repeat;
		desc.anisotropyEnable = false;
		return desc;
	}

	SamplerDescription Renderer::MakeCloudNoise3DSamplerDesc()
	{
		// Tileable 3D Perlin-Worley volume: hardware trilinear filtering +
		// Repeat wrap on all three axes (issue #51, item 2).
		SamplerDescription desc{};
		desc.magFilter = SamplerFilter::Linear;
		desc.minFilter = SamplerFilter::Linear;
		desc.mipmapMode = SamplerMipmapMode::Linear;
		desc.addressModeU = SamplerAddressMode::Repeat;
		desc.addressModeV = SamplerAddressMode::Repeat;
		desc.addressModeW = SamplerAddressMode::Repeat;
		desc.anisotropyEnable = false;
		return desc;
	}

	AtmosphereLutSpec Renderer::GetTransmittanceLutSpec()
	{
		return {256, 64, TextureFormat::R16G16B16A16_SFLOAT};
	}
	AtmosphereLutSpec Renderer::GetMultiScatteringLutSpec()
	{
		return {32, 32, TextureFormat::R16G16B16A16_SFLOAT};
	}
	AtmosphereLutSpec Renderer::GetSkyViewLutSpec()
	{
		return {192, 108, TextureFormat::R16G16B16A16_SFLOAT};
	}
	AtmosphereLutSpec Renderer::GetIrradianceLutSpec()
	{
		return {64, 32, TextureFormat::R16G16B16A16_SFLOAT};
	}
	AtmosphereLutSpec Renderer::GetGroundIrradianceLutSpec()
	{
		return {64, 1, TextureFormat::R16G16B16A16_SFLOAT};
	}
	AtmosphereLutSpec Renderer::GetPrefilteredEnvLutSpec()
	{
		return {128, 320, TextureFormat::R16G16B16A16_SFLOAT};
	}
	AtmosphereLutSpec Renderer::GetBrdfLutSpec()
	{
		return {256, 256, TextureFormat::R16G16_SFLOAT};
	}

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
		m_groundIrradianceLUT = createLut(GetGroundIrradianceLutSpec());
		m_prefilteredEnvLUT = createLut(GetPrefilteredEnvLutSpec());
		m_brdfLUT = createLut(GetBrdfLutSpec());

		m_skyBrdfDescriptorSet = m_renderingDevice->CreateDescriptorSet("Sky::BrdfLUT");
		m_renderingDevice->UpdateDescriptorStorageImage(m_skyBrdfDescriptorSet, 0, m_brdfLUT);

		m_skyTransmittanceDescriptorSet = m_renderingDevice->CreateDescriptorSet("Sky::TransmittanceLUT");
		m_renderingDevice->UpdateDescriptorStorageImage(m_skyTransmittanceDescriptorSet, 0, m_transmittanceLUT);

		m_skyMultiScatteringDescriptorSet = m_renderingDevice->CreateDescriptorSet("Sky::MultiScatteringLUT");
		m_renderingDevice->UpdateDescriptorCombinedImage(m_skyMultiScatteringDescriptorSet, 0, m_transmittanceLUT, m_linearClampSampler);
		m_renderingDevice->UpdateDescriptorStorageImage(m_skyMultiScatteringDescriptorSet, 1, m_multiScatteringLUT);
		m_renderingDevice->UpdateDescriptorCombinedImage(m_skyMultiScatteringDescriptorSet, 2, m_groundIrradianceLUT, m_linearClampSampler);

		m_skyViewDescriptorSet = m_renderingDevice->CreateDescriptorSet("Sky::SkyViewLUT");
		m_renderingDevice->UpdateDescriptorCombinedImage(m_skyViewDescriptorSet, 0, m_transmittanceLUT, m_linearClampSampler);
		m_renderingDevice->UpdateDescriptorCombinedImage(m_skyViewDescriptorSet, 1, m_multiScatteringLUT, m_linearClampSampler);
		m_renderingDevice->UpdateDescriptorStorageImage(m_skyViewDescriptorSet, 2, m_skyViewLUT);

		m_skyGroundIrradianceDescriptorSet = m_renderingDevice->CreateDescriptorSet("Sky::GroundIrradianceLUT");
		m_renderingDevice->UpdateDescriptorCombinedImage(m_skyGroundIrradianceDescriptorSet, 0, m_transmittanceLUT, m_linearClampSampler);
		m_renderingDevice->UpdateDescriptorStorageImage(m_skyGroundIrradianceDescriptorSet, 1, m_groundIrradianceLUT);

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
		destroySetIfValid(m_skyGroundIrradianceDescriptorSet);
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
		destroyIfValid(m_groundIrradianceLUT);
		destroyIfValid(m_prefilteredEnvLUT);
		destroyIfValid(m_brdfLUT);
	}

	void Renderer::CreateCloudTextures()
	{
		// Samplers: trilinear + Repeat wrap for both the 2D coverage map and
		// the 3D Perlin-Worley noise volume (issue #51).
		m_cloudCoverageSampler = m_renderingDevice->GetOrCreateTextureSampler(MakeCloudCoverageSamplerDesc());
		m_cloudNoise3DSampler = m_renderingDevice->GetOrCreateTextureSampler(MakeCloudNoise3DSamplerDesc());

		// Generate 2D coverage map and 3D Perlin-Worley noise volume in parallel on CPU.
		const uint64_t		 masterSeed = RenderSettings::Get().masterSeed;
		const uint32_t		 cloud3DSeed = DeriveSeed(masterSeed, RandomDomain::Rendering, 1u);
		const uint32_t		 cloudCoverageSeed = DeriveSeed(masterSeed, RandomDomain::Rendering, 2u);
		std::vector<uint8_t> coverageData;
		std::vector<uint8_t> noise3DData;
		JobSystem*			 jobSystem = m_resourceManager ? m_resourceManager->GetJobSystem() : nullptr;
		if (jobSystem)
		{
			JobCounter counter;
			jobSystem->Submit(
				[&]() { coverageData = CloudNoiseGenerator::GenerateCoverageMap(CloudNoiseGenerator::kCoverageSize, jobSystem, cloudCoverageSeed); },
				&counter);
			jobSystem->Submit(
				[&]() { noise3DData = CloudNoiseGenerator::Generate3DNoise(CloudNoiseGenerator::kNoise3DSize, jobSystem, cloud3DSeed); },
				&counter);
			jobSystem->Wait(counter);
		}
		else
		{
			coverageData = CloudNoiseGenerator::GenerateCoverageMap(CloudNoiseGenerator::kCoverageSize, nullptr, cloudCoverageSeed);
			noise3DData = CloudNoiseGenerator::Generate3DNoise(CloudNoiseGenerator::kNoise3DSize, nullptr, cloud3DSeed);
		}

		RenderingDevice::UploadBatchScope uploadBatch(m_renderingDevice);

		// 2D coverage / weather map (256×256 RGBA8, tileable FBM).
		// R = coverage, G = cloud-type bias, B = erosion bias.
		{
			TextureFromDataDescription desc{};
			desc.data = coverageData.data();
			desc.dataSize = coverageData.size();
			desc.width = CloudNoiseGenerator::kCoverageSize;
			desc.height = CloudNoiseGenerator::kCoverageSize;
			desc.depth = 1;
			desc.channels = 4;
			desc.format = TextureFormat::R8G8B8A8_UNORM;
			desc.generateMipmaps = false; // sampled with textureLod(..., 0.0)
			m_cloudCoverageTex = m_renderingDevice->CreateTextureFromData(desc);
		}

		// 3D Perlin-Worley noise volume (32³ RGBA8, tileable).
		// R = Perlin FBM, G = Worley low, B = Worley high, A = Worley billow.
		{
			TextureFromDataDescription desc{};
			desc.data = noise3DData.data();
			desc.dataSize = noise3DData.size();
			desc.width = CloudNoiseGenerator::kNoise3DSize;
			desc.height = CloudNoiseGenerator::kNoise3DSize;
			desc.depth = CloudNoiseGenerator::kNoise3DSize;
			desc.channels = 4;
			desc.format = TextureFormat::R8G8B8A8_UNORM;
			desc.generateMipmaps = false; // 3D textures skip blit-based mipmaps
			m_cloudNoise3DTex = m_renderingDevice->CreateTextureFromData(desc);
		}
	}

	void Renderer::DestroyCloudTextures()
	{
		auto destroyIfValid = [&](Handle& handle) {
			if (handle.IsValid())
			{
				m_renderingDevice->DestroyTexture(handle);
				handle = {};
			}
		};
		destroyIfValid(m_cloudCoverageTex);
		destroyIfValid(m_cloudNoise3DTex);
	}

	void Renderer::EnsureCloudShadowMap(const uint32_t resolution)
	{
		const uint32_t clampedRes = std::clamp(resolution, 128u, 2048u);
		if (m_cloudShadowMap.IsValid() && m_cloudShadowMapRes == clampedRes)
			return;

		DestroyCloudShadowMap();
		m_cloudShadowMapRes = clampedRes;
		m_cloudShadowMapMipLevels = 6u;

		TextureCreateInfo desc{};
		desc.width = clampedRes;
		desc.height = clampedRes;
		desc.depth = 1;
		desc.format = TextureFormat::R16_SFLOAT;
		desc.usage = TextureUsageFlags::Storage | TextureUsageFlags::Sampled;
		desc.mipLevels = static_cast<uint8_t>(m_cloudShadowMapMipLevels);
		m_cloudShadowMap = m_renderingDevice->CreateTexture(desc);

		m_cloudShadowMapDescriptorSet = m_renderingDevice->CreateDescriptorSet("Clouds::ShadowMap");
		m_renderingDevice->UpdateDescriptorCombinedImage(m_cloudShadowMapDescriptorSet, 0, m_cloudCoverageTex, m_cloudCoverageSampler);
		m_renderingDevice->UpdateDescriptorCombinedImage(m_cloudShadowMapDescriptorSet, 1, m_cloudNoise3DTex, m_cloudNoise3DSampler);
		m_renderingDevice->UpdateDescriptorStorageImageMip(m_cloudShadowMapDescriptorSet, 2, m_cloudShadowMap, 0u);

		for (uint32_t mip = 1u; mip < m_cloudShadowMapMipLevels && (mip - 1u) < m_cloudShadowBlurDescriptorSets.size(); ++mip)
		{
			const Handle set = m_renderingDevice->CreateDescriptorSet("Clouds::ShadowBlur");
			m_renderingDevice->UpdateDescriptorStorageImageMip(set, 0, m_cloudShadowMap, mip - 1u);
			m_renderingDevice->UpdateDescriptorStorageImageMip(set, 1, m_cloudShadowMap, mip);
			m_cloudShadowBlurDescriptorSets[mip - 1u] = set;
		}

		// Update ForwardIBL binding 4 with the new cloud shadow map.
		if (m_forwardIblDescriptorSet.IsValid())
			m_renderingDevice->UpdateDescriptorCombinedImage(m_forwardIblDescriptorSet, 4, m_cloudShadowMap, m_linearClampSampler);

		m_cloudShadowFullUpdate = true;
	}

	void Renderer::DestroyCloudShadowMap()
	{
		if (m_cloudShadowMapDescriptorSet.IsValid())
		{
			m_renderingDevice->DestroyDescriptorSet(m_cloudShadowMapDescriptorSet);
			m_cloudShadowMapDescriptorSet = {};
		}
		for (Handle& set : m_cloudShadowBlurDescriptorSets)
		{
			if (set.IsValid())
			{
				m_renderingDevice->DestroyDescriptorSet(set);
				set = {};
			}
		}
		if (m_cloudShadowMap.IsValid())
		{
			m_renderingDevice->DestroyTexture(m_cloudShadowMap);
			m_cloudShadowMap = {};
		}
		m_cloudShadowMapRes = 0;
	}

	void Renderer::CreateFroxelAPTargets()
	{
		DestroyFroxelAPTargets();
		TextureCreateInfo desc{};
		desc.width = 160u;
		desc.height = 90u;
		desc.depth = 32u;
		desc.format = TextureFormat::R16G16B16A16_SFLOAT;
		desc.usage = TextureUsageFlags::Storage | TextureUsageFlags::Sampled;
		desc.mipLevels = 1u;
		for (int i = 0; i < 2; ++i)
			m_apFroxelVolume[i] = m_renderingDevice->CreateTexture(desc);
		m_apFroxelDescriptorSets.resize(2);
		for (int i = 0; i < 2; ++i)
		{
			const Handle set = m_renderingDevice->CreateDescriptorSet("Sky::AerialPerspectiveFroxels");
			m_renderingDevice->UpdateDescriptorCombinedImage(set, 0, m_transmittanceLUT, m_linearClampSampler);
			m_renderingDevice->UpdateDescriptorCombinedImage(set, 1, m_multiScatteringLUT, m_linearClampSampler);
			m_renderingDevice->UpdateDescriptorCombinedImage(set, 2, m_apFroxelVolume[1 - i], m_linearClampSampler);
			m_renderingDevice->UpdateDescriptorStorageImage(set, 3, m_apFroxelVolume[i]);
			m_renderingDevice->UpdateDescriptorCombinedImage(set, 4, m_cloudShadowMap, m_linearClampSampler);
			m_apFroxelDescriptorSets[i] = set;
		}
	}

	void Renderer::DestroyFroxelAPTargets()
	{
		for (Handle& set : m_apFroxelDescriptorSets)
		{
			if (set.IsValid())
				m_renderingDevice->DestroyDescriptorSet(set);
		}
		m_apFroxelDescriptorSets.clear();
		for (int i = 0; i < 2; ++i)
		{
			if (m_apFroxelVolume[i].IsValid())
			{
				m_renderingDevice->DestroyTexture(m_apFroxelVolume[i]);
				m_apFroxelVolume[i] = {};
			}
		}
	}

	void Renderer::CreateWaterReflectionCloudTargets()
	{
		DestroyWaterReflectionCloudTargets();
		TextureCreateInfo desc{};
		desc.width = 512u;
		desc.height = 256u;
		desc.depth = 1u;
		desc.format = TextureFormat::R16G16B16A16_SFLOAT;
		desc.usage = TextureUsageFlags::Storage | TextureUsageFlags::Sampled;
		desc.mipLevels = 1u;
		for (int i = 0; i < 2; ++i)
			m_waterReflectionCloudTargets[i] = m_renderingDevice->CreateTexture(desc);
		m_waterReflectionCloudDescriptorSets.resize(2);
		for (int i = 0; i < 2; ++i)
			m_waterReflectionCloudDescriptorSets[i] = m_renderingDevice->CreateDescriptorSet("Clouds::WaterReflection");
	}

	void Renderer::DestroyWaterReflectionCloudTargets()
	{
		for (Handle& set : m_waterReflectionCloudDescriptorSets)
		{
			if (set.IsValid())
				m_renderingDevice->DestroyDescriptorSet(set);
		}
		m_waterReflectionCloudDescriptorSets.clear();
		for (int i = 0; i < 2; ++i)
		{
			if (m_waterReflectionCloudTargets[i].IsValid())
			{
				m_renderingDevice->DestroyTexture(m_waterReflectionCloudTargets[i]);
				m_waterReflectionCloudTargets[i] = {};
			}
		}
	}

	void Renderer::UpdateCloudShadowViewProj(const Vector3& cameraPos, const Vector3& sunDir, const float worldSizeM, const uint32_t resolution, Matrix4& outViewProj)
	{
		const float	  halfExtent = std::max(worldSizeM * 0.5f, 100.0f);
		const Vector3 safeSun = (Vector3::Dot(sunDir, sunDir) > 1e-6f) ? sunDir.Normalized() : Vector3(0.0f, 1.0f, 0.0f);
		const Vector3 upRef = (std::abs(safeSun.GetY()) < 0.95f) ? Vector3(0.0f, 1.0f, 0.0f) : Vector3(1.0f, 0.0f, 0.0f);
		const glm::vec3 center(cameraPos.GetX(), 0.0f, cameraPos.GetZ());
		const glm::vec3 eye = center + glm::vec3(safeSun.GetX(), safeSun.GetY(), safeSun.GetZ()) * 8000.0f;
		const glm::vec3 up(upRef.GetX(), upRef.GetY(), upRef.GetZ());
		const glm::mat4 view = glm::lookAt(eye, center, up);
		// Snap center in light space to texel increments to prevent crawling.
		const float		texelSize = worldSizeM / static_cast<float>(std::max(resolution, 1u));
		const glm::vec4 centerLS = view * glm::vec4(center, 1.0f);
		const float		snappedX = std::floor(centerLS.x / texelSize) * texelSize;
		const float		snappedY = std::floor(centerLS.y / texelSize) * texelSize;
		const glm::mat4 snapOffset = glm::translate(glm::mat4(1.0f), glm::vec3(snappedX - centerLS.x, snappedY - centerLS.y, 0.0f));
		const glm::mat4 ortho = glm::orthoRH_ZO(-halfExtent, halfExtent, -halfExtent, halfExtent, 100.0f, 16000.0f);
		outViewProj = Matrix4(ortho * snapOffset * view);
	}

	// Weather preset targets (issue #51, item 4). Each preset jointly drives
	// atmosphere (Mie anisotropy, density) and clouds (coverage, layer altitude,
	// ambient, coverage contrast). Values are lerped toward these targets each
	// frame when a preset is active.
	void Renderer::AddPass(std::unique_ptr<IRenderPass> pass)
	{
		m_passes.push_back(std::move(pass));
	}

	void Renderer::EnsureRenderTargets(const uint32_t width, const uint32_t height)
	{
		const uint64_t currentGen = m_renderingDevice->GetSwapChainGeneration();
		const bool	   dimensionsChanged = (width != m_renderWidth || height != m_renderHeight);
		if (!dimensionsChanged && currentGen == m_lastSwapChainGeneration && m_depthTarget.IsValid() && m_waterReflectionTargets.IsValid() &&
			m_waterRefractionTargets.IsValid() && m_waterUnderwaterColor.IsValid() && m_waterUnderwaterDepth.IsValid() && m_waterFoamCurrent.IsValid() &&
			m_waterFoamHistory.IsValid())
			return;

		// When render dimensions change (editor viewport resize), in-flight
		// command buffers may still reference the old targets and their
		// descriptor sets. Wait for the GPU to finish before destroying them
		// to avoid use-after-free validation errors. This stalls the pipeline
		// for one frame during resize, which is acceptable for a user-initiated
		// action.
		if (dimensionsChanged && m_depthTarget.IsValid())
			m_renderingDevice->WaitIdle();

		DestroyRenderTargets();

		if (width == 0 || height == 0)
			return;

		m_renderWidth = width;
		m_renderHeight = height;
		m_lastSwapChainGeneration = currentGen;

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
		// Dedicated cloud raymarch target (issue #52 phase 1 foundations,
		// issue #63): RGB = pre-exposed in-scatter, A = transmittance.
		m_cloudHalfWidth = std::max(1u, (width + 1u) / 2u);
		m_cloudHalfHeight = std::max(1u, (height + 1u) / 2u);
		{
			TextureCreateInfo halfDesc{};
			halfDesc.width = m_cloudHalfWidth;
			halfDesc.height = m_cloudHalfHeight;
			halfDesc.depth = 1u;
			halfDesc.format = TextureFormat::R16G16B16A16_SFLOAT;
			halfDesc.usage = TextureUsageFlags::Storage | TextureUsageFlags::Sampled;
			halfDesc.mipLevels = 1u;
			m_cloudHalfTarget = m_renderingDevice->CreateTexture(halfDesc);
			m_cloudHistory[0] = m_renderingDevice->CreateTexture(halfDesc);
			m_cloudHistory[1] = m_renderingDevice->CreateTexture(halfDesc);

			halfDesc.format = TextureFormat::R16G16_SFLOAT;
			m_cloudHalfDepthTarget = m_renderingDevice->CreateTexture(halfDesc);
			m_cloudHistoryDepth[0] = m_renderingDevice->CreateTexture(halfDesc);
			m_cloudHistoryDepth[1] = m_renderingDevice->CreateTexture(halfDesc);
		}
		m_cloudHistoryValid = false;
		m_waterSceneColorCopy = createTarget(TextureFormat::R16G16B16A16_SFLOAT, TextureUsageFlags::TransferDst | TextureUsageFlags::Sampled);
		m_waterDepthCopy = createTarget(TextureFormat::D32_SFLOAT, TextureUsageFlags::TransferDst | TextureUsageFlags::Sampled);
		m_waterUnderwaterColor = createTarget(TextureFormat::R16G16B16A16_SFLOAT, TextureUsageFlags::ColorAttachment | TextureUsageFlags::Sampled);
		m_waterUnderwaterDepth = createTarget(TextureFormat::D32_SFLOAT, TextureUsageFlags::DepthStencilAttachment);

		// Planar reflection uses an independent half-resolution G-Buffer/HDR set.
		// The main targets remain untouched while the mirrored view is rendered.
		const uint32_t waterWidth = std::max(1u, width / 2u);
		const uint32_t waterHeight = std::max(1u, height / 2u);
		auto		   createWaterTarget = [&](const TextureFormat format, const TextureUsageFlags usage) -> Handle {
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
		m_waterSystem->ResetHistory();

		m_taaHistory[0] = createTarget(TextureFormat::R16G16B16A16_SFLOAT, TextureUsageFlags::Storage | TextureUsageFlags::Sampled | TextureUsageFlags::TransferDst);
		m_taaHistory[1] = createTarget(TextureFormat::R16G16B16A16_SFLOAT, TextureUsageFlags::Storage | TextureUsageFlags::Sampled | TextureUsageFlags::TransferDst);
		m_rcasResolved = createTarget(TextureFormat::R16G16B16A16_SFLOAT, TextureUsageFlags::Storage | TextureUsageFlags::Sampled | TextureUsageFlags::TransferDst);
		const uint32_t	  tileCount = ComputeRTShadowTileCount(width, height);
		const size_t	  tileBufferSize = static_cast<size_t>(tileCount) * sizeof(uint32_t);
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
			m_aoDenoiser.scratch[i] = createTarget(TextureFormat::R16G16_SFLOAT, TextureUsageFlags::Storage | TextureUsageFlags::Sampled | TextureUsageFlags::TransferSrc);
		}
		m_aoDenoiser.history = createTarget(TextureFormat::R16G16_SFLOAT, TextureUsageFlags::TransferDst | TextureUsageFlags::Storage | TextureUsageFlags::Sampled);
		m_aoRaw = m_aoDenoiser.input;
		m_aoDenoised = m_aoDenoiser.output;
		m_resetShadowHistory = true;

		// Hi-Z pyramid (R32F, conservative max-depth mip chain for GPU occlusion culling).
		m_hiZWidth = width;
		m_hiZHeight = height;
		m_hiZMipLevels = std::min(HiZPass::ComputeMipLevels(width, height), RenderPassContext::kMaxHiZMipSets + 1u);
		m_hiZValid = false;
		{
			TextureCreateInfo hiZDesc{};
			hiZDesc.width = width;
			hiZDesc.height = height;
			hiZDesc.format = TextureFormat::R32_SFLOAT;
			hiZDesc.usage = TextureUsageFlags::Storage | TextureUsageFlags::Sampled;
			hiZDesc.useMsaa = false;
			hiZDesc.dedicated = true;
			hiZDesc.mipLevels = static_cast<uint8_t>(m_hiZMipLevels);
			m_hiZPyramid = m_renderingDevice->CreateTexture(hiZDesc);
		}
		if (!m_hiZCopyDescriptorSet.IsValid())
			m_hiZCopyDescriptorSet = m_renderingDevice->CreateDescriptorSet("HiZ::Copy");
		m_renderingDevice->UpdateDescriptorCombinedImage(m_hiZCopyDescriptorSet, 0, m_depthTarget, m_computeNearestSampler);
		m_renderingDevice->UpdateDescriptorStorageImageMip(m_hiZCopyDescriptorSet, 1, m_hiZPyramid, 0);

		const uint32_t downsampleSetCount = m_hiZMipLevels > 1u ? m_hiZMipLevels - 1u : 0u;
		while (m_hiZDownsampleDescriptorSets.size() < downsampleSetCount)
			m_hiZDownsampleDescriptorSets.push_back(m_renderingDevice->CreateDescriptorSet("HiZ::Downsample"));
		for (uint32_t i = 0; i < downsampleSetCount; ++i)
		{
			m_renderingDevice->UpdateDescriptorStorageImageMip(m_hiZDownsampleDescriptorSets[i], 0, m_hiZPyramid, i);
			m_renderingDevice->UpdateDescriptorStorageImageMip(m_hiZDownsampleDescriptorSets[i], 1, m_hiZPyramid, i + 1u);
		}

		const uint32_t frameCount = m_renderingDevice->GetMaxFramesInFlight();

		for (uint32_t v = 0; v < 3u; ++v)
		{
			for (uint32_t i = 0; i < frameCount && i < m_gpuCullViews[v].descriptorSets.size(); ++i)
			{
				if (m_gpuCullViews[v].descriptorSets[i].IsValid())
					m_renderingDevice->UpdateDescriptorCombinedImage(m_gpuCullViews[v].descriptorSets[i], 6, m_hiZPyramid, m_computeNearestSampler);
			}
		}

		for (uint32_t p = 0u; p < 2u; ++p)
		{
			for (uint32_t i = 0; i < frameCount && i < m_grassComputeDescriptorSets[p].size(); ++i)
			{
				if (m_grassComputeDescriptorSets[p][i].IsValid() && m_hiZPyramid.IsValid())
					m_renderingDevice->UpdateDescriptorCombinedImage(m_grassComputeDescriptorSets[p][i], 7, m_hiZPyramid, m_computeNearestSampler);
			}
		}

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
			m_renderingDevice->UpdateDescriptorCombinedImage(set, 18, m_multiScatteringLUT, m_linearClampSampler);
			m_renderingDevice->UpdateDescriptorCombinedImage(set, 19, m_cloudCoverageTex, m_cloudCoverageSampler);
			m_renderingDevice->UpdateDescriptorCombinedImage(set, 20, m_cloudNoise3DTex, m_cloudNoise3DSampler);
			m_renderingDevice->UpdateDescriptorCombinedImage(set, 21, m_hiZPyramid, m_computeNearestSampler);
			m_renderingDevice->UpdateDescriptorCombinedImage(set, 22, m_apFroxelVolume[i % 2], m_linearClampSampler);
			m_renderingDevice->UpdateDescriptorCombinedImage(set, 23, m_cloudShadowMap, m_linearClampSampler);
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
			m_renderingDevice->UpdateDescriptorCombinedImage(set, 18, m_multiScatteringLUT, m_linearClampSampler);
			m_renderingDevice->UpdateDescriptorCombinedImage(set, 19, m_cloudCoverageTex, m_cloudCoverageSampler);
			m_renderingDevice->UpdateDescriptorCombinedImage(set, 20, m_cloudNoise3DTex, m_cloudNoise3DSampler);
			m_renderingDevice->UpdateDescriptorCombinedImage(set, 21, m_hiZPyramid, m_computeNearestSampler);
			m_renderingDevice->UpdateDescriptorCombinedImage(set, 22, m_apFroxelVolume[i % 2], m_linearClampSampler);
			m_renderingDevice->UpdateDescriptorCombinedImage(set, 23, m_cloudShadowMap, m_linearClampSampler);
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
			m_renderingDevice->UpdateDescriptorCombinedImage(set, 18, m_multiScatteringLUT, m_linearClampSampler);
			m_renderingDevice->UpdateDescriptorCombinedImage(set, 19, m_cloudCoverageTex, m_cloudCoverageSampler);
			m_renderingDevice->UpdateDescriptorCombinedImage(set, 20, m_cloudNoise3DTex, m_cloudNoise3DSampler);
			m_renderingDevice->UpdateDescriptorCombinedImage(set, 21, m_hiZPyramid, m_computeNearestSampler);
			m_renderingDevice->UpdateDescriptorCombinedImage(set, 22, m_apFroxelVolume[i % 2], m_linearClampSampler);
			m_renderingDevice->UpdateDescriptorCombinedImage(set, 23, m_cloudShadowMap, m_linearClampSampler);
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

		// Dedicated half-res temporal cloud raymarch + reproject + composite (issue #73).
		if (m_cloudRaymarchDescriptorSets.size() != frameCount)
		{
			m_cloudRaymarchDescriptorSets.resize(frameCount);
			m_cloudReprojectDescriptorSets.resize(frameCount);
			m_cloudCompositeDescriptorSets.resize(frameCount);
			for (uint32_t i = 0; i < frameCount; ++i)
			{
				m_cloudRaymarchDescriptorSets[i] = m_renderingDevice->CreateDescriptorSet("Clouds::Raymarch");
				m_cloudReprojectDescriptorSets[i] = m_renderingDevice->CreateDescriptorSet("Clouds::Reproject");
				m_cloudCompositeDescriptorSets[i] = m_renderingDevice->CreateDescriptorSet("Clouds::Composite");
			}
		}
		for (uint32_t i = 0; i < frameCount; ++i)
		{
			const uint32_t readIdx = (i + 1u) % 2u;
			const uint32_t writeIdx = i % 2u;

			const Handle raymarchSet = m_cloudRaymarchDescriptorSets[i];
			m_renderingDevice->UpdateDescriptorCombinedImage(raymarchSet, 0, m_depthTarget, m_computeNearestSampler);
			m_renderingDevice->UpdateDescriptorCombinedImage(raymarchSet, 1, m_skyViewLUT, m_skyViewSampler);
			m_renderingDevice->UpdateDescriptorCombinedImage(raymarchSet, 2, m_transmittanceLUT, m_linearClampSampler);
			m_renderingDevice->UpdateDescriptorCombinedImage(raymarchSet, 3, m_cloudCoverageTex, m_cloudCoverageSampler);
			m_renderingDevice->UpdateDescriptorCombinedImage(raymarchSet, 4, m_cloudNoise3DTex, m_cloudNoise3DSampler);
			m_renderingDevice->UpdateDescriptorStorageImage(raymarchSet, 5, m_cloudHalfTarget);
			m_renderingDevice->UpdateDescriptorStorageImage(raymarchSet, 6, m_cloudHalfDepthTarget);
			m_renderingDevice->UpdateDescriptorCombinedImage(raymarchSet, 7, m_hiZPyramid, m_computeNearestSampler);
			m_renderingDevice->UpdateDescriptorCombinedImage(raymarchSet, 8, m_cloudHistory[readIdx], m_linearClampSampler);
			m_renderingDevice->UpdateDescriptorStorageBuffer(raymarchSet, 9, m_pointLightBuffer[i], MAX_LIGHT_CAPACITY * sizeof(LightData));
			m_renderingDevice->UpdateDescriptorStorageBuffer(raymarchSet, 10, m_tileLightCountBuffers[i], tileCountBufferSize);
			m_renderingDevice->UpdateDescriptorStorageBuffer(raymarchSet, 11, m_tileLightIndexBuffers[i], tileIndexBufferSize);

			const Handle reprojectSet = m_cloudReprojectDescriptorSets[i];
			m_renderingDevice->UpdateDescriptorCombinedImage(reprojectSet, 0, m_cloudHalfTarget, m_computeNearestSampler);
			m_renderingDevice->UpdateDescriptorCombinedImage(reprojectSet, 1, m_cloudHalfDepthTarget, m_computeNearestSampler);
			m_renderingDevice->UpdateDescriptorCombinedImage(reprojectSet, 2, m_cloudHistory[readIdx], m_linearClampSampler);
			m_renderingDevice->UpdateDescriptorCombinedImage(reprojectSet, 3, m_cloudHistoryDepth[readIdx], m_linearClampSampler);
			m_renderingDevice->UpdateDescriptorStorageImage(reprojectSet, 4, m_cloudHistory[writeIdx]);
			m_renderingDevice->UpdateDescriptorStorageImage(reprojectSet, 5, m_cloudHistoryDepth[writeIdx]);

			const Handle compositeSet = m_cloudCompositeDescriptorSets[i];
			m_renderingDevice->UpdateDescriptorCombinedImage(compositeSet, 0, m_cloudHistory[writeIdx], m_linearClampSampler);
			m_renderingDevice->UpdateDescriptorStorageImage(compositeSet, 1, m_hdrColor);
			m_renderingDevice->UpdateDescriptorCombinedImage(compositeSet, 2, m_cloudHistoryDepth[writeIdx], m_linearClampSampler);
			m_renderingDevice->UpdateDescriptorCombinedImage(compositeSet, 3, m_depthTarget, m_computeNearestSampler);
			m_renderingDevice->UpdateDescriptorStorageImage(compositeSet, 4, m_gbufferMotion);
			m_renderingDevice->UpdateDescriptorCombinedImage(compositeSet, 5, m_apFroxelVolume[writeIdx], m_linearClampSampler);
			m_renderingDevice->UpdateDescriptorCombinedImage(compositeSet, 6, m_cloudCoverageTex, m_cloudCoverageSampler);
			m_renderingDevice->UpdateDescriptorCombinedImage(compositeSet, 7, m_skyViewLUT, m_skyViewSampler);
			m_renderingDevice->UpdateDescriptorCombinedImage(compositeSet, 8, m_transmittanceLUT, m_linearClampSampler);
			m_renderingDevice->UpdateDescriptorCombinedImage(compositeSet, 9, m_cloudShadowMap, m_linearClampSampler);
		}

		// Water reflection cloud descriptor sets (issue #73 Phase 5).
		for (uint32_t i = 0; i < m_waterReflectionCloudDescriptorSets.size(); ++i)
		{
			const uint32_t readIdx = (i + 1u) % 2u;
			const uint32_t writeIdx = i % 2u;
			const Handle set = m_waterReflectionCloudDescriptorSets[i];
			m_renderingDevice->UpdateDescriptorCombinedImage(set, 0, reflectionTargets.depth, m_computeNearestSampler);
			m_renderingDevice->UpdateDescriptorCombinedImage(set, 1, m_skyViewLUT, m_skyViewSampler);
			m_renderingDevice->UpdateDescriptorCombinedImage(set, 2, m_transmittanceLUT, m_linearClampSampler);
			m_renderingDevice->UpdateDescriptorCombinedImage(set, 3, m_cloudCoverageTex, m_cloudCoverageSampler);
			m_renderingDevice->UpdateDescriptorCombinedImage(set, 4, m_cloudNoise3DTex, m_cloudNoise3DSampler);
			m_renderingDevice->UpdateDescriptorCombinedImage(set, 5, m_waterReflectionCloudTargets[readIdx], m_linearClampSampler);
			m_renderingDevice->UpdateDescriptorStorageImage(set, 6, m_waterReflectionCloudTargets[writeIdx]);
			m_renderingDevice->UpdateDescriptorStorageImage(set, 7, reflectionTargets.color);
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
			m_renderingDevice->UpdateDescriptorCombinedImage(set, 13, m_cloudShadowMap, m_linearClampSampler);

			ResourceId hfId = RenderSettings::Get().terrainHeightfieldTextureId;
			if (hfId == InvalidResourceId)
			{
				constexpr float zeroHeight = 0.0f;
				hfId = m_resourceManager->CreateFloatTexture("__builtin_zero_r32f__", &zeroHeight, 1u, 1u);
			}
			const TextureResourceCache* hfTex = m_resourceManager->GetTextureData(hfId);
			m_renderingDevice->UpdateDescriptorCombinedImage(set, 14, hfTex->textureHandle, hfTex->samplerHandle);
			m_boundWaterHeightfieldId = hfId;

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
		destroyIfValid(m_cloudHalfTarget);
		destroyIfValid(m_cloudHalfDepthTarget);
		destroyIfValid(m_cloudHistory[0]);
		destroyIfValid(m_cloudHistory[1]);
		destroyIfValid(m_cloudHistoryDepth[0]);
		destroyIfValid(m_cloudHistoryDepth[1]);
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
		// DestroyRenderTargets may run from ~Renderer() before InitializeDeferred() completes.
		if (m_waterSystem)
			m_waterSystem->InvalidateFoamHistory();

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

		destroyIfValid(m_hiZPyramid);
		m_hiZWidth = 0;
		m_hiZHeight = 0;
		m_hiZMipLevels = 1;
		m_hiZValid = false;

		DestroyLightTileBuffers();
		DestroyBloomTargets();
		DestroyEditorViewportTarget();
	}

	void Renderer::EnsureEditorViewportTarget(const uint32_t width, const uint32_t height)
	{
		if (width == 0 || height == 0)
		{
			DestroyEditorViewportTarget();
			return;
		}

		if (m_editorViewportTarget.IsValid() && m_editorViewportWidth == width && m_editorViewportHeight == height)
			return;

		DestroyEditorViewportTarget();

		TextureCreateInfo desc{};
		desc.width = width;
		desc.height = height;
		// TextureFormat::Undefined maps to the swapchain format, matching the
		// tonemap pipeline output so the blit is format-compatible.
		desc.format = TextureFormat::Undefined;
		desc.usage = TextureUsageFlags::ColorAttachment | TextureUsageFlags::Sampled;
		desc.useMsaa = false;
		desc.dedicated = true;
		desc.mipLevels = 1;
		m_editorViewportTarget = m_renderingDevice->CreateTexture(desc);
		m_editorViewportWidth = width;
		m_editorViewportHeight = height;
	}

	void Renderer::DestroyEditorViewportTarget()
	{
		if (m_editorViewportTarget.IsValid())
		{
			// The Editor holds an ImGui descriptor set referencing this texture's
			// image view. Wait for the GPU to finish all in-flight work before
			// destroying, so the image view is not destroyed while still referenced
			// by a descriptor set bound to an in-flight command buffer.
			// This is a debug-only path (editor viewport), infrequent (resize only).
			m_renderingDevice->WaitIdle();
			m_renderingDevice->DestroyTexture(m_editorViewportTarget);
			m_editorViewportTarget = {};
		}
		m_editorViewportWidth = 0;
		m_editorViewportHeight = 0;
	}

	bool Renderer::RenderFrame(const RenderFrameSnapshot& snapshot)
	{
		if (!m_initialized.load(std::memory_order_acquire) || !snapshot.camera.valid)
			return false;

		m_activeRenderSettings = snapshot.settings;
		RenderSettings::ScopedThreadSnapshot bindSettings(m_activeRenderSettings);

		// --- Determine editor viewport state BEFORE BeginFrame ---
		// We only need to know IF the editor viewport is active here;
		// the actual dimensions are read AFTER BeginFrame (see below).
		m_editorViewportActive = false;
#ifndef NDEBUG
		if (m_editor)
		{
			const auto [reqWidth, reqHeight] = m_editor->GetRequestedViewportSize();
			if (reqWidth > 0 && reqHeight > 0)
				m_editorViewportActive = true;
		}
#endif

		// Run CPU-side culling & snapshot prep BEFORE BeginFrame()'s GPU fence wait
		// so CPU frame preparation overlaps with GPU execution of the previous frame.
		const uint32_t	 preBeginFrameIndex = m_renderingDevice->GetCurrentFrameIndex();
		PreparedCpuFrame prepared{};
		if (m_renderWidth > 0 && m_renderHeight > 0)
			prepared = PrepareCpuFrame(snapshot, m_renderWidth, m_renderHeight, preBeginFrameIndex);

		// BeginFrame() MUST be called before reading the swapchain extent:
		// it recreates the swapchain on OS window resize, so an extent read
		// before BeginFrame would be stale (causing renderArea larger than
		// the swapchain image → Vulkan validation errors).
		// BeginFrame returns nullopt when the window is minimized, in which
		// case no fence is acquired and returning is safe.
		const auto imageIndexOpt = m_renderingDevice->BeginFrame();
		if (!imageIndexOpt)
			return false;

		const uint32_t imageIndex = imageIndexOpt.value();

		// --- Read active render dimensions (post-BeginFrame) ---
		uint32_t renderWidth = 0, renderHeight = 0;
		if (m_editorViewportActive)
		{
			const auto [reqWidth, reqHeight] = m_editor->GetRequestedViewportSize();
			renderWidth = reqWidth;
			renderHeight = reqHeight;
		}
		else
		{
			// Read the CURRENT swapchain extent (post-BeginFrame, post-recreate)
			const auto [swWidth, swHeight] = m_renderingDevice->GetSwapChainExtent();
			renderWidth = swWidth;
			renderHeight = swHeight;
		}

		if (renderWidth == 0 || renderHeight == 0)
		{
			// Unexpected after a successful BeginFrame, but ensure the frame
			// is properly ended to avoid leaking the fence.
			m_renderingDevice->EndFrame(imageIndex);
			return false;
		}

		// --- Resize debounce (issue #60) ---
		// During an interactive viewport drag, the requested size changes
		// every frame. Recreating all render targets each frame causes GPU
		// pipeline stalls (WaitIdle before DestroyRenderTargets). We only
		// apply size changes that have been stable for kResizeDebounceFrames
		// consecutive frames. Swapchain generation changes (OS window resize)
		// bypass the debounce — they must be applied immediately.
		const uint64_t currentGen = m_renderingDevice->GetSwapChainGeneration();
		const bool	   swapchainChanged = (currentGen != m_lastSwapChainGeneration);

		if (!swapchainChanged && m_editorViewportActive && (renderWidth != m_renderWidth || renderHeight != m_renderHeight))
		{
			if (renderWidth == m_pendingRenderWidth && renderHeight == m_pendingRenderHeight)
			{
				++m_resizeStableFrames;
			}
			else
			{
				m_pendingRenderWidth = renderWidth;
				m_pendingRenderHeight = renderHeight;
				m_resizeStableFrames = 1;
			}

			if (m_resizeStableFrames < kResizeDebounceFrames)
			{
				// Size still changing — keep rendering at the current
				// resolution this frame, apply the new size once stable.
				renderWidth = m_renderWidth;
				renderHeight = m_renderHeight;
			}
		}
		else
		{
			// Size matches current or swapchain changed — reset debounce
			m_pendingRenderWidth = renderWidth;
			m_pendingRenderHeight = renderHeight;
			m_resizeStableFrames = 0;
		}

		EnsureRenderTargets(renderWidth, renderHeight);

		// --- Editor viewport final output target (issue #60 C1, debug only) ---
		// The tonemap pass writes the final LDR image here instead of the
		// swapchain; EditorPass displays it inside the docked Viewport window.
#ifndef NDEBUG
		if (m_editorViewportActive)
			EnsureEditorViewportTarget(renderWidth, renderHeight);
		else
			DestroyEditorViewportTarget();
#else
		DestroyEditorViewportTarget();
#endif

		const uint32_t frameIndex = m_renderingDevice->GetCurrentFrameIndex();
		const uint32_t viewportWidth = renderWidth;
		const uint32_t viewportHeight = renderHeight;

		if (!prepared.valid || swapchainChanged || prepared.width != renderWidth || prepared.height != renderHeight || prepared.frameIndex != frameIndex)
			prepared = PrepareCpuFrame(snapshot, renderWidth, renderHeight, frameIndex);

		const auto gpuCullStartTime = std::chrono::steady_clock::now();
		const bool tlasValid = BuildAccelerationStructures(snapshot, frameIndex, prepared.tlasInstancesCollected);
		BuildDrawStreams(snapshot, frameIndex, tlasValid, prepared);

		const auto& settings = RenderSettings::Get();
		const bool	gpuCullActive = IsGpuCullActive(frameIndex);

		SyncInstanceDataBuffer(frameIndex);

		const WaterFrameData& waterFrame = m_waterSystem->GetFrameData();
		if (gpuCullActive)
		{
			if (m_renderSystem->ConsumeGpuObjectsDirty())
				std::fill(m_gpuCullObjectBufferDirty.begin(), m_gpuCullObjectBufferDirty.end(), true);

			const auto& gpuObjects = m_renderSystem->GetGpuObjects();
			const uint32_t objectCount = static_cast<uint32_t>(std::min<size_t>(gpuObjects.size(), MAX_GPU_CULL_OBJECTS));

			// Read back previous frame's stats from this frame slot (fence already waited in BeginFrame).
			if (m_gpuCullViews[0].statsBuffers.size() > frameIndex && m_gpuCullViews[0].statsBuffers[frameIndex].IsValid())
			{
				m_renderingDevice->InvalidateBuffer(m_gpuCullViews[0].statsBuffers[frameIndex], 0, sizeof(GpuCullStats));
				const auto* stats = static_cast<const GpuCullStats*>(m_renderingDevice->GetBufferData(m_gpuCullViews[0].statsBuffers[frameIndex]));
				if (stats != nullptr)
				{
					uint32_t mismatches = 0u;
					if (settings.validateGPUCulling &&
						frameIndex < m_gpuCullValidationSlots.size() &&
						!m_gpuCullValidationSlots[frameIndex].cpuVisible.empty() &&
						m_gpuCullViews[0].visibilityBuffers.size() > frameIndex && m_gpuCullViews[0].visibilityBuffers[frameIndex].IsValid())
					{
						const GpuCullValidationSlot& slot = m_gpuCullValidationSlots[frameIndex];
						if (slot.objectCount > 0u)
						{
							m_renderingDevice->InvalidateBuffer(m_gpuCullViews[0].visibilityBuffers[frameIndex], 0, static_cast<size_t>(slot.objectCount) * sizeof(uint32_t));
							const auto* vis = static_cast<const uint32_t*>(m_renderingDevice->GetBufferData(m_gpuCullViews[0].visibilityBuffers[frameIndex]));
							if (vis != nullptr)
							{
								mismatches = RenderSystem::CompareCpuVsGpuVisibility(
									slot.cpuVisible,
									std::span<const uint32_t>(vis, slot.objectCount),
									slot.hiZUsed
								);
							}
						}
					}
					const uint32_t cpuFrustumCulled = m_renderSystem->GetCpuFrustumCulledOpaque();
					const uint32_t totalSubmitted = cpuFrustumCulled + stats->totalSubmitted;
					const uint32_t totalFrustumCulled = cpuFrustumCulled + stats->frustumCulled;
					Metrics::SetGpuCullStats(totalSubmitted, totalFrustumCulled, stats->occlusionCulled, stats->visibleCount, m_lastGpuCullCpuTimeMs, mismatches);
					const uint32_t submittedDrawCalls = (m_mdiSupported && settings.enableMultiDrawIndirect && m_renderSystem->GetOpaqueStream())
															? static_cast<uint32_t>(m_renderSystem->GetOpaqueStream()->GetMdiBuckets().size() + m_renderSystem->GetOpaqueStream()->Size())
															: (settings.enableInstancedRendering && m_renderSystem->GetOpaqueStream())
																? static_cast<uint32_t>(m_renderSystem->GetOpaqueStream()->Size())
																: stats->visibleCount;
					Metrics::AddGpuCullDrawCounts(submittedDrawCalls, totalFrustumCulled + stats->occlusionCulled);
				}
			}

			if (objectCount > 0u && m_gpuCullObjectBufferDirty[frameIndex])
			{
				const size_t uploadBytes = static_cast<size_t>(objectCount) * sizeof(GpuCullObjectData);
				m_renderingDevice->CopyDataToBuffer(m_gpuCullObjectBuffers[frameIndex], gpuObjects.data(), uploadBytes);
				m_renderingDevice->FlushBuffer(m_gpuCullObjectBuffers[frameIndex], 0, uploadBytes);
				m_gpuCullObjectBufferDirty[frameIndex] = false;
			}

			if (m_mdiSupported && settings.enableMultiDrawIndirect)
				SyncBindlessResources(frameIndex);

			// Detect camera cut for temporal Hi-Z safety.
			// When Show Culled (Flat) is enabled, preserve the last valid Hi-Z
			// pyramid (do not rebuild it from the culled-only G-Buffer, which
			// would overwrite occluders with sky depth 1.0).
			const bool preserveHiZ = settings.freezeCulling || settings.debugShowCulled;
			const GlobalUniformData* currentGlobal = GetGlobalUniformBuffer(frameIndex);
			const bool cameraCut = !m_hasGpuCullPrevCamera ||
								   HiZPass::IsCameraCut(m_gpuCullPrevMainPos, m_denoiserCameraPosition, m_gpuCullPrevMainView, currentGlobal->view);
			const bool allowHiZ = settings.enableHiZOcclusion && m_hiZValid && !m_resetShadowHistory && (!cameraCut || preserveHiZ);

			if (frameIndex < m_gpuCullValidationSlots.size())
			{
				GpuCullValidationSlot& slot = m_gpuCullValidationSlots[frameIndex];
				if (settings.validateGPUCulling)
				{
					const auto& cpuVis = m_renderSystem->GetCpuFrustumVisible();
					slot.cpuVisible.assign(cpuVis.begin(), cpuVis.end());
					slot.hiZUsed = allowHiZ;
					slot.objectCount = objectCount;
				}
				else
				{
					slot.cpuVisible.clear();
					slot.hiZUsed = false;
					slot.objectCount = 0u;
				}
			}

			if (preserveHiZ && !m_gpuCullFrozen)
			{
				m_gpuCullFrozen = true;
				m_frozenViewProj = currentGlobal->viewProj;
				m_frozenPrevViewProj = currentGlobal->prevUnjitteredViewProj;
			}
			else if (!preserveHiZ)
			{
				m_gpuCullFrozen = false;
			}

			const Matrix4& mainCullVP = m_gpuCullFrozen ? m_frozenViewProj : currentGlobal->viewProj;
			const Matrix4& mainPrevVP = m_gpuCullFrozen ? m_frozenPrevViewProj : currentGlobal->prevUnjitteredViewProj;

			uint32_t mainFlags = GpuCullFlags::EnableFrustum;
			if (allowHiZ)
				mainFlags |= GpuCullFlags::EnableHiZ;
			if (settings.debugShowCulled)
				mainFlags |= GpuCullFlags::InvertForDebugCulled;
			if (settings.validateGPUCulling)
				mainFlags |= GpuCullFlags::RecordVisibilityMask;

			auto writeCullUbo = [&](const uint32_t viewIdx, const Matrix4& vp, const Matrix4& prevVp, const uint32_t viewBit, const uint32_t flags) {
				if (m_gpuCullViews[viewIdx].uniformBuffers.size() <= frameIndex || !m_gpuCullViews[viewIdx].uniformBuffers[frameIndex].IsValid())
					return;
				auto* ubo = static_cast<GpuCullUniformData*>(m_renderingDevice->GetBufferData(m_gpuCullViews[viewIdx].uniformBuffers[frameIndex]));
				ubo->viewProj = vp;
				ubo->prevViewProj = prevVp;
				ubo->objectCount = objectCount;
				ubo->viewBit = viewBit;
				ubo->hiZWidth = std::max(1u, m_hiZWidth);
				ubo->hiZHeight = std::max(1u, m_hiZHeight);
				ubo->hiZMipLevels = std::max(1u, m_hiZMipLevels);
				ubo->flags = flags;
				ubo->depthBias = settings.hiZDepthBias;
				ubo->nearPlane = 0.1f;
				m_renderingDevice->FlushBuffer(m_gpuCullViews[viewIdx].uniformBuffers[frameIndex], 0, sizeof(GpuCullUniformData));
			};

			writeCullUbo(0u, mainCullVP, mainPrevVP, GpuCullViewBits::Main, mainFlags);
			// Hi-Z pyramid belongs to the main view only; water reflection and refraction run frustum culling only.
			if (waterFrame.reflectionEnabled)
				writeCullUbo(1u, waterFrame.reflectionCullViewProj, waterFrame.reflectionCullViewProj, GpuCullViewBits::WaterReflection, GpuCullFlags::EnableFrustum);
			if (waterFrame.refractionEnabled)
				writeCullUbo(2u, mainCullVP, mainCullVP, GpuCullViewBits::WaterRefraction, GpuCullFlags::EnableFrustum);

			// Attach per-view indirect buffers to main, water reflection, and water refraction streams.
			auto attachIndirectBuffers = [&](DrawStream* stream, const uint32_t viewIdx) {
				if (!stream)
					return;
				const auto& vb = m_gpuCullViews[viewIdx];
				if (frameIndex >= vb.perObjectIndirectBuffers.size() ||
					frameIndex >= vb.compactedIndirectBuffers.size() ||
					frameIndex >= vb.countBuffers.size() ||
					frameIndex >= vb.instancedIndirectBuffers.size())
				{
					return;
				}
				stream->SetIndirectBuffers(
					vb.perObjectIndirectBuffers[frameIndex],
					vb.compactedIndirectBuffers[frameIndex],
					vb.countBuffers[frameIndex],
					vb.instancedIndirectBuffers[frameIndex]);
			};

			attachIndirectBuffers(m_renderSystem->GetOpaqueStream(), 0u);
			if (waterFrame.reflectionEnabled)
				attachIndirectBuffers(m_renderSystem->GetWaterReflectionStream(), 1u);
			if (waterFrame.refractionEnabled)
				attachIndirectBuffers(m_renderSystem->GetWaterRefractionStream(), 2u);

			// Propagate flat-color culled debug flag & Hi-Z debug mip to global uniforms.
			auto* mutableGlobal = GetGlobalUniformBuffer(frameIndex);
			if (settings.debugShowCulled)
				mutableGlobal->flags |= GlobalRenderFlags::DebugCulledFlatColor;
			else
				mutableGlobal->flags &= ~GlobalRenderFlags::DebugCulledFlatColor;
			mutableGlobal->hiZDebugMip = static_cast<uint32_t>(std::clamp(settings.hiZDebugMip, 0, static_cast<int>(std::max(1u, m_hiZMipLevels) - 1u)));

			m_gpuCullPrevMainView = currentGlobal->view;
			m_gpuCullPrevMainPos = m_denoiserCameraPosition;
			m_hasGpuCullPrevCamera = true;
			m_lastGpuCullCpuTimeMs = std::chrono::duration<float, std::milli>(std::chrono::steady_clock::now() - gpuCullStartTime).count();
		}
		else
		{
			auto* mutableGlobal = GetGlobalUniformBuffer(frameIndex);
			mutableGlobal->flags &= ~GlobalRenderFlags::DebugCulledFlatColor;
			mutableGlobal->hiZDebugMip = static_cast<uint32_t>(std::clamp(settings.hiZDebugMip, 0, static_cast<int>(std::max(1u, m_hiZMipLevels) - 1u)));
			m_hasGpuCullPrevCamera = false;
			m_gpuCullFrozen = false;
		}

		const size_t		  globalFlushOffset = static_cast<size_t>(frameIndex) * m_globalUniformAlignedStride;
		const size_t		  clipFlushOffset = static_cast<size_t>(frameIndex) * m_waterClipAlignedStride;
		if (m_globalUniformBuffer.IsValid() && m_globalUniformAlignedStride > 0u)
			m_renderingDevice->FlushBuffer(m_globalUniformBuffer, globalFlushOffset, m_globalUniformAlignedStride);
		if (waterFrame.reflectionEnabled && m_waterReflectionUniformBuffer.IsValid() && m_globalUniformAlignedStride > 0u)
			m_renderingDevice->FlushBuffer(m_waterReflectionUniformBuffer, globalFlushOffset, m_globalUniformAlignedStride);
		if (waterFrame.refractionEnabled && m_waterRefractionUniformBuffer.IsValid() && m_globalUniformAlignedStride > 0u)
			m_renderingDevice->FlushBuffer(m_waterRefractionUniformBuffer, globalFlushOffset, m_globalUniformAlignedStride);
		for (const Handle& clipHandle : m_waterClipBuffers)
		{
			if (clipHandle.IsValid() && m_waterClipAlignedStride > 0u)
				m_renderingDevice->FlushBuffer(clipHandle, clipFlushOffset, m_waterClipAlignedStride);
		}
		if (m_waterViewBuffers.size() > frameIndex && m_waterViewBuffers[frameIndex].IsValid())
			m_renderingDevice->FlushBuffer(m_waterViewBuffers[frameIndex], 0u, sizeof(WaterViewData));

		RenderPassContext ctx{};
		ctx.renderingDevice = m_renderingDevice;
		ctx.resourceManager = m_resourceManager;
		ctx.editor = m_editor;
		ctx.scene = nullptr;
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
		ctx.waterReflectionGlobalDescriptorSet = m_waterReflectionGlobalDescriptorSet;
		ctx.waterReflectionDeferredDescriptorSet = m_waterReflectionDeferredDescriptorSets.size() > frameIndex ? m_waterReflectionDeferredDescriptorSets[frameIndex] : Handle{};
		ctx.waterReflectionSkyDescriptorSet = m_waterReflectionSkyDescriptorSets.size() > frameIndex ? m_waterReflectionSkyDescriptorSets[frameIndex] : Handle{};
		ctx.waterReflectionViewProj = waterFrame.reflectionViewProj;
		ctx.waterReflectionProjection = waterFrame.reflectionProjection;
		ctx.waterReflectionInverseProjection = waterFrame.reflectionInverseProjection;
		ctx.waterReflectionInverseViewProj = waterFrame.reflectionInverseViewProj;
		ctx.waterReflectionCameraPosition = waterFrame.reflectionCameraPosition;
		ctx.waterReflectionStream = m_renderSystem->GetWaterReflectionStream();
		ctx.waterReflectionTransparentStream = m_renderSystem->GetWaterReflectionTransparentStream();
		ctx.waterReflectionEnabled = waterFrame.reflectionEnabled;
		ctx.waterRefractionTargets = m_waterRefractionTargets;
		ctx.waterRefractionGlobalDescriptorSet = m_waterRefractionGlobalDescriptorSet;
		ctx.waterRefractionDeferredDescriptorSet = m_waterRefractionDeferredDescriptorSets.size() > frameIndex ? m_waterRefractionDeferredDescriptorSets[frameIndex] : Handle{};
		ctx.waterRefractionStream = m_renderSystem->GetWaterRefractionStream();
		ctx.waterRefractionTransparentStream = m_renderSystem->GetWaterRefractionTransparentStream();
		ctx.waterRefractionEnabled = waterFrame.refractionEnabled;
		ctx.waterFoamCurrent = m_waterFoamCurrent;
		ctx.waterFoamHistory = m_waterFoamHistory;
		ctx.waterFoamTargetsNeedClear = m_waterFoamTargetsNeedClear;
		ctx.waterFoamStream = m_renderSystem->GetWaterFoamStream();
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
		ctx.groundIrradianceLUT = m_groundIrradianceLUT;
		ctx.prefilteredEnvLUT = m_prefilteredEnvLUT;
		ctx.brdfLUT = m_brdfLUT;
		ctx.globalDescriptorSet = m_globalDescriptorSet;
		ctx.globalDynamicOffsets[0] = static_cast<uint32_t>(static_cast<size_t>(frameIndex) * m_globalUniformAlignedStride);
		ctx.globalDynamicOffsets[1] = static_cast<uint32_t>(static_cast<size_t>(frameIndex) * m_waterClipAlignedStride);
		ctx.globalDynamicOffsetCount = 2u;
		ctx.deferredLightingDescriptorSet = m_deferredDescriptorSets[frameIndex];
		ctx.waterDescriptorSet = m_waterDescriptorSets.size() > frameIndex ? m_waterDescriptorSets[frameIndex] : Handle{};
		ctx.waterUnderwaterCompositeDescriptorSet = m_waterUnderwaterCompositeDescriptorSets.size() > frameIndex ? m_waterUnderwaterCompositeDescriptorSets[frameIndex] : Handle{};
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
		ctx.taaJitterOffsetUvX = m_taaJitterOffsetUvX;
		ctx.taaJitterOffsetUvY = m_taaJitterOffsetUvY;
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
		ctx.aoDenoiser.temporalDescriptorSet = m_aoDenoiseTemporalDescriptorSets.size() > frameIndex ? m_aoDenoiseTemporalDescriptorSets[frameIndex] : Handle{};
		for (uint32_t f = 0; f < 3; ++f)
		{
			ctx.aoDenoiser.filterDescriptorSets[f] = m_aoDenoiseFilterDescriptorSets[f].size() > frameIndex ? m_aoDenoiseFilterDescriptorSets[f][frameIndex] : Handle{};
		}
		ctx.sssDescriptorSet = m_sssDescriptorSets[frameIndex];
		ctx.rtaoDescriptorSet = m_rtaoDescriptorSets.size() > frameIndex ? m_rtaoDescriptorSets[frameIndex] : Handle{};
		ctx.gtaoDescriptorSet = m_gtaoDescriptorSets[frameIndex];
		ctx.skyBrdfDescriptorSet = m_skyBrdfDescriptorSet;
		ctx.skyTransmittanceDescriptorSet = m_skyTransmittanceDescriptorSet;
		ctx.skyMultiScatteringDescriptorSet = m_skyMultiScatteringDescriptorSet;
		ctx.skyViewDescriptorSet = m_skyViewDescriptorSet;
		ctx.skyIrradianceDescriptorSet = m_skyIrradianceDescriptorSet;
		ctx.skyGroundIrradianceDescriptorSet = m_skyGroundIrradianceDescriptorSet;
		ctx.skyPrefilterDescriptorSet = m_skyPrefilterDescriptorSet;
		ctx.skyRenderDescriptorSet = m_skyRenderDescriptorSets[frameIndex];
		ctx.cloudRaymarchDescriptorSet = m_cloudRaymarchDescriptorSets.size() > frameIndex ? m_cloudRaymarchDescriptorSets[frameIndex] : Handle{};
		ctx.cloudReprojectDescriptorSet = m_cloudReprojectDescriptorSets.size() > frameIndex ? m_cloudReprojectDescriptorSets[frameIndex] : Handle{};
		ctx.cloudCompositeDescriptorSet = m_cloudCompositeDescriptorSets.size() > frameIndex ? m_cloudCompositeDescriptorSets[frameIndex] : Handle{};

		const uint32_t cloudReadIdx = (frameIndex + 1u) % 2u;
		const uint32_t cloudWriteIdx = frameIndex % 2u;
		ctx.apFroxelRead = m_apFroxelVolume[cloudReadIdx];
		ctx.apFroxelWrite = m_apFroxelVolume[cloudWriteIdx];
		ctx.apFroxelDescriptorSet = m_apFroxelDescriptorSets.size() > cloudWriteIdx ? m_apFroxelDescriptorSets[cloudWriteIdx] : Handle{};

		ctx.cloudShadowMap = m_cloudShadowMap;
		ctx.cloudShadowMapRes = m_cloudShadowMapRes;
		ctx.cloudShadowMapMipLevels = m_cloudShadowMapMipLevels;
		ctx.cloudShadowMapDescriptorSet = m_cloudShadowMapDescriptorSet;
		ctx.cloudShadowBlurDescriptorSets = m_cloudShadowBlurDescriptorSets;
		ctx.cloudShadowFullUpdate = m_cloudShadowFullUpdate;

		ctx.cloudHalfTarget = m_cloudHalfTarget;
		ctx.cloudHalfDepthTarget = m_cloudHalfDepthTarget;
		ctx.cloudHistoryRead = m_cloudHistory[cloudReadIdx];
		ctx.cloudHistoryWrite = m_cloudHistory[cloudWriteIdx];
		ctx.cloudHistoryDepthRead = m_cloudHistoryDepth[cloudReadIdx];
		ctx.cloudHistoryDepthWrite = m_cloudHistoryDepth[cloudWriteIdx];
		ctx.cloudHalfWidth = m_cloudHalfWidth;
		ctx.cloudHalfHeight = m_cloudHalfHeight;

		ctx.waterReflectionCloudRead = m_waterReflectionCloudTargets[cloudReadIdx];
		ctx.waterReflectionCloudWrite = m_waterReflectionCloudTargets[cloudWriteIdx];
		ctx.waterReflectionCloudDescriptorSet = m_waterReflectionCloudDescriptorSets.size() > cloudWriteIdx ? m_waterReflectionCloudDescriptorSets[cloudWriteIdx] : Handle{};

		// Editor viewport offscreen target (issue #60 C4)
		ctx.editorViewportTarget = m_editorViewportTarget;
		ctx.editorViewportWidth = m_editorViewportWidth;
		ctx.editorViewportHeight = m_editorViewportHeight;
		ctx.editorViewportActive = m_editorViewportActive;
		ctx.unjitteredViewProj = m_prevUnjitteredViewProj;
		ctx.projection = m_denoiserProjection;
		ctx.inverseProjection = m_denoiserInverseProjection;
		ctx.inverseViewProj = m_denoiserInverseViewProj;
		ctx.previousView = m_denoiserPreviousView;
		ctx.cameraPosition = m_denoiserCameraPosition;
		ctx.waterCameraCoverage = GetWaterClipBuffer(0, frameIndex)->camera.GetX();
		ctx.resetShadowHistory = m_resetShadowHistory;
		ctx.lightDirection = m_lightDirection;
		ctx.opaqueStream = m_renderSystem->GetOpaqueStream();
		ctx.transparentStream = m_renderSystem->GetTransparentStream();
		ctx.transparentBeforeWaterStream = m_renderSystem->GetTransparentBeforeWaterStream();
		ctx.waterStream = m_renderSystem->GetWaterStream();
		ctx.waterUnderwaterStream = m_renderSystem->GetUnderwaterStream();

		ctx.hiZPyramid = m_hiZPyramid;
		ctx.hiZCopyDescriptorSet = m_hiZCopyDescriptorSet;
		ctx.hiZDownsampleDescriptorSetCount = static_cast<uint32_t>(std::min<size_t>(m_hiZDownsampleDescriptorSets.size(), RenderPassContext::kMaxHiZMipSets));
		for (uint32_t i = 0u; i < ctx.hiZDownsampleDescriptorSetCount; ++i)
			ctx.hiZDownsampleDescriptorSets[i] = m_hiZDownsampleDescriptorSets[i];
		ctx.hiZWidth = m_hiZWidth;
		ctx.hiZHeight = m_hiZHeight;
		ctx.hiZMipLevels = m_hiZMipLevels;
		ctx.gpuCullEnabled = gpuCullActive;
		ctx.freezeCulling = settings.freezeCulling || settings.debugShowCulled;
		ctx.gpuCullObjectCount = gpuCullActive ? static_cast<uint32_t>(std::min<size_t>(m_renderSystem->GetGpuObjects().size(), MAX_GPU_CULL_OBJECTS)) : 0u;
		ctx.instancedBatchCount = gpuCullActive ? m_renderSystem->GetInstancedBatchCount() : 0u;
		if (gpuCullActive)
		{
			auto setPassGpuCullView = [&](const uint32_t viewIdx, const bool enabled) {
				const auto& vb = m_gpuCullViews[viewIdx];
				if (!enabled ||
					frameIndex >= vb.descriptorSets.size() ||
					frameIndex >= vb.countBuffers.size() ||
					frameIndex >= vb.statsBuffers.size() ||
					frameIndex >= vb.instancedIndirectBuffers.size())
				{
					ctx.gpuCullViews[viewIdx].enabled = false;
					return;
				}
				ctx.gpuCullViews[viewIdx].descriptorSet = vb.descriptorSets[frameIndex];
				ctx.gpuCullViews[viewIdx].countBuffer = vb.countBuffers[frameIndex];
				ctx.gpuCullViews[viewIdx].statsBuffer = vb.statsBuffers[frameIndex];
				ctx.gpuCullViews[viewIdx].instancedIndirectBuffer = vb.instancedIndirectBuffers[frameIndex];
				ctx.gpuCullViews[viewIdx].enabled = true;
			};

			setPassGpuCullView(0u, true);
			setPassGpuCullView(1u, waterFrame.reflectionEnabled && ctx.gpuCullObjectCount > 0u);
			setPassGpuCullView(2u, waterFrame.refractionEnabled && ctx.gpuCullObjectCount > 0u);
		}

		// GPU-driven instanced & responsive grass (issue #57).
		const GrassFrameData& grassFrameData = m_grassSystem->GetFrameData();
		const bool			  grassHeightfieldReady = settings.terrainHeightfieldTextureId != InvalidResourceId;
		const bool			  grassDensityReady = settings.grassDensityMapTextureId != InvalidResourceId;
		const bool			  gpuGrassActive = m_grassGpuReady && grassFrameData.enabled && grassFrameData.enableGpuGrass &&
											 grassHeightfieldReady && grassDensityReady &&
											 m_grassUniformBuffers.size() > frameIndex && m_grassUniformBuffers[frameIndex].IsValid();
		if (gpuGrassActive)
		{
			const uint32_t frameCount = m_renderingDevice->GetMaxFramesInFlight();
			const bool	   needRebindHf = (m_grassBoundHeightfieldTexId != settings.terrainHeightfieldTextureId);
			const bool	   needRebindDm = (m_grassBoundDensityMapTexId != settings.grassDensityMapTextureId);
			if (needRebindHf || needRebindDm)
			{
				// M6: Wait for GPU idle before mutating descriptor sets that may be referenced in flight.
				m_renderingDevice->WaitIdle();
				if (needRebindHf)
				{
					if (const TextureResourceCache* hfTex = m_resourceManager->GetTextureData(settings.terrainHeightfieldTextureId))
					{
						for (uint32_t p = 0u; p < 2u; ++p)
							for (uint32_t i = 0u; i < frameCount && i < m_grassComputeDescriptorSets[p].size(); ++i)
								m_renderingDevice->UpdateDescriptorCombinedImage(m_grassComputeDescriptorSets[p][i], 5, hfTex->textureHandle, hfTex->samplerHandle);
						m_grassBoundHeightfieldTexId = settings.terrainHeightfieldTextureId;
					}
				}
				if (needRebindDm)
				{
					if (const TextureResourceCache* dmTex = m_resourceManager->GetTextureData(settings.grassDensityMapTextureId))
					{
						for (uint32_t p = 0u; p < 2u; ++p)
							for (uint32_t i = 0u; i < frameCount && i < m_grassComputeDescriptorSets[p].size(); ++i)
								m_renderingDevice->UpdateDescriptorCombinedImage(m_grassComputeDescriptorSets[p][i], 6, dmTex->textureHandle, dmTex->samplerHandle);
						m_grassBoundDensityMapTexId = settings.grassDensityMapTextureId;
					}
				}
			}

			// L13: Read back previous frame's visible blade count for Metrics telemetry (fence already waited).
			if (m_grassStatsBuffers.size() > frameIndex && m_grassStatsBuffers[frameIndex].IsValid())
			{
				m_renderingDevice->InvalidateBuffer(m_grassStatsBuffers[frameIndex], 0, sizeof(GrassCullStats));
				if (const auto* stats = static_cast<const GrassCullStats*>(m_renderingDevice->GetBufferData(m_grassStatsBuffers[frameIndex])))
					Metrics::SetGrassStats(stats->visibleBlades, GRASS_TOTAL_SIM_BLADES);
			}

			const GlobalUniformData* gUbo = GetGlobalUniformBuffer(frameIndex);
			// L16: Detect camera cuts so Hi-Z occlusion does not cull against stale depth after a teleport.
			const bool grassCameraCut = m_grassHasPrevCamera &&
										HiZPass::IsCameraCut(m_grassPrevMainPos, m_denoiserCameraPosition, m_grassPrevMainView, gUbo->view);

			if (auto* grassUbo = static_cast<GrassUniformData*>(m_renderingDevice->GetBufferData(m_grassUniformBuffers[frameIndex])))
			{
				grassUbo->viewProj = gUbo->viewProj;
				// L10: Use jittered previous-frame viewProj to match the jittered Hi-Z depth buffer.
				grassUbo->prevViewProj = m_grassHasPrevCamera ? m_grassPrevJitteredViewProj : gUbo->viewProj;
				grassUbo->cameraPosAndFadeDist = Vector4(m_denoiserCameraPosition.GetX(), m_denoiserCameraPosition.GetY(), m_denoiserCameraPosition.GetZ(), grassFrameData.fadeDistance);
				grassUbo->heightfieldBounds = Vector4(settings.terrainHeightfieldOriginX, settings.terrainHeightfieldOriginZ, settings.terrainHeightfieldExtentX, settings.terrainHeightfieldExtentZ);
				grassUbo->windParams = Vector4(gUbo->windGustParams.GetW(), gUbo->deltaTime, grassFrameData.windStrength, grassFrameData.windSpeed);
				grassUbo->cullParams = Vector4(grassFrameData.orientationCullThreshold, std::max(settings.hiZDepthBias, 0.002f), grassFrameData.densityScale, grassFrameData.collisionDecayRate);
				grassUbo->screenAndTileParams = Vector4(static_cast<float>(viewportWidth), static_cast<float>(viewportHeight), GRASS_TILE_SIZE_M, settings.waterLevel);
				grassUbo->tileOriginX = grassFrameData.tileOriginX;
				grassUbo->tileOriginZ = grassFrameData.tileOriginZ;
				grassUbo->tileGridDim = GRASS_TILE_GRID_DIM;
				grassUbo->bladesPerTile = GRASS_BLADES_PER_TILE;
				grassUbo->hiZWidth = m_hiZWidth;
				grassUbo->hiZHeight = m_hiZHeight;
				grassUbo->hiZMipLevels = m_hiZMipLevels;

				uint32_t gFlags = GrassGpuFlags::EnableFrustumCull;
				if (grassFrameData.enableOrientationCull)
					gFlags |= GrassGpuFlags::EnableOrientationCull;
				if (grassFrameData.enableDistanceCull)
					gFlags |= GrassGpuFlags::EnableDistanceCull;
				if (grassFrameData.enableOcclusionCull && m_hiZValid && !grassCameraCut && settings.enableHiZOcclusion && !ctx.freezeCulling)
					gFlags |= GrassGpuFlags::EnableOcclusionCull;
				if (grassFrameData.enableSimulation)
					gFlags |= GrassGpuFlags::EnableSimulation;
				if (grassFrameData.enableCollisions)
					gFlags |= GrassGpuFlags::EnableCollisions;
				if (m_grassSimNeedsReset)
					gFlags |= GrassGpuFlags::ResetAllTiles;
				grassUbo->flags = gFlags;
				grassUbo->colliderCount = std::min(grassFrameData.activeColliderCount, MAX_GRASS_COLLIDERS);
				grassUbo->bladeIndexCount = m_grassBladeIndexCount;
				grassUbo->distanceLevels = 8u;
				grassUbo->cameraNearPlane = 0.1f;
				for (uint32_t c = 0u; c < grassUbo->colliderCount; ++c)
					grassUbo->colliders[c] = grassFrameData.colliders[c];
				grassUbo->windDirectionAndSpeed = gUbo->windDirectionAndSpeed;
				grassUbo->windGustParams = gUbo->windGustParams;
				grassUbo->windTurbulenceParams = Vector4(
					gUbo->windTurbulenceParams.GetX(),
					gUbo->windTurbulenceParams.GetY(),
					gUbo->windTurbulenceParams.GetZ(),
					gUbo->windMultipliersAndFlags.GetW());
				m_renderingDevice->FlushBuffer(m_grassUniformBuffers[frameIndex], 0, sizeof(GrassUniformData));
				m_grassSimNeedsReset = false;
			}

			m_grassPrevJitteredViewProj = gUbo->viewProj;
			m_grassPrevMainView = gUbo->view;
			m_grassPrevMainPos = m_denoiserCameraPosition;
			m_grassHasPrevCamera = true;

			// H1: Select ping-pong compute descriptor set (read simParity, write 1 - simParity).
			const uint32_t simParity = m_grassSimPingPong;
			m_grassSimPingPong = 1u - m_grassSimPingPong;

			ctx.grassIndirectEnabled = true;
			ctx.grassComputeDescriptorSet = m_grassComputeDescriptorSets[simParity][frameIndex];
			ctx.grassRenderDescriptorSet = m_grassRenderDescriptorSets[frameIndex];
			ctx.grassIndirectBuffer = m_grassIndirectBuffers[frameIndex];
			ctx.grassStatsBuffer = m_grassStatsBuffers[frameIndex];
			ctx.grassBladeVertexBuffer = m_grassBladeVertexBuffer;
			ctx.grassBladeIndexBuffer = m_grassBladeIndexBuffer;
			ctx.grassBladeIndexCount = m_grassBladeIndexCount;
			ctx.grassBladeFirstIndex = m_grassBladeFirstIndex;
			ctx.grassBladeVertexOffset = m_grassBladeVertexOffset;
			ctx.grassTotalCandidateBlades = GRASS_TOTAL_SIM_BLADES;
		}

		for (const auto& pass : m_passes)
			pass->Execute(ctx);

		if (m_hiZPyramid.IsValid() && !ctx.freezeCulling)
			m_hiZValid = true;

		m_waterFoamTargetsNeedClear = ctx.waterFoamTargetsNeedClear;
		m_waterSystem->CommitFrame(ctx.cameraPosition, ctx.waterFoamWritten);

		if (m_depthTarget.IsValid() && m_prevDepthTarget.IsValid())
			m_renderingDevice->CopyTexture(m_depthTarget, m_prevDepthTarget);
		if (m_gbufferNormal.IsValid() && m_prevNormalTarget.IsValid())
			m_renderingDevice->CopyTexture(m_gbufferNormal, m_prevNormalTarget);

		m_temporalReadIndex = 1u - m_temporalReadIndex;
		m_resetShadowHistory = false;

		m_renderingDevice->EndFrame(imageIndex);
		return true;
	}

	bool Renderer::BuildAccelerationStructures(const RenderFrameSnapshot& snapshot, const uint32_t frameIndex, const bool tlasInstancesPrecollected)
	{
		const auto& settings = RenderSettings::Get();
		const bool needTlas = m_rtSupported && (settings.enableRTShadows || settings.aoMode == EAOMode::RTAO || settings.enableRTLightShadows);
		if (!needTlas)
			return false;

		if (!tlasInstancesPrecollected)
			m_renderSystem->CollectTlasInstances(snapshot);
		const auto& instances = m_renderSystem->GetTlasInstances();
		if (instances.empty())
			return false;

		// Batch all missing BLAS builds into a single GPU command buffer submission
		// with a shared scratch buffer (eliminates ~36+ frame-0 GPU stalls).
		// Release the ResourceManager ReadView BEFORE CreateBlasBatch so any
		// upload flush + fence wait never blocks writers.
		{
			std::vector<ResourceId>		   missingMeshIds;
			std::vector<BlasBuildRequest>  blasRequests;
			std::unordered_set<ResourceId> seenMissing;
			{
				const auto readView = m_resourceManager->AcquireReadView();
				for (const TlasInstanceInput& input : instances)
				{
					if (m_blasCache.contains(input.meshId) || !seenMissing.insert(input.meshId).second)
						continue;
					const MeshResourceCache* meshData = readView.FindMesh(input.meshId);
					if (!meshData)
						continue;
					missingMeshIds.push_back(input.meshId);
					blasRequests.push_back(BlasBuildRequest{
						meshData->vertexBuffer,
						meshData->vertexCount,
						sizeof(VertexData),
						meshData->indexBuffer,
						meshData->indexCount,
						meshData->vertexByteOffset,
						meshData->indexByteOffset,
					});
				}
			}
			if (!blasRequests.empty())
			{
				const std::vector<Handle> createdBlas = m_renderingDevice->CreateBlasBatch(blasRequests);
				for (size_t i = 0; i < missingMeshIds.size(); ++i)
					m_blasCache[missingMeshIds[i]] = createdBlas[i];
			}
		}

		m_tlasInstancesScratch.clear();
		for (const TlasInstanceInput& input : instances)
		{
			const auto it = m_blasCache.find(input.meshId);
			if (it == m_blasCache.end())
				continue;
			const Handle blasHandle = it->second;

			if (!blasHandle.IsValid())
				continue;

			const glm::mat4& m = input.worldMatrix.Value();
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

		m_renderingDevice->BuildOrUpdateTlas(m_tlasHandles[frameIndex], m_tlasScratchBuffers[frameIndex], m_tlasInstanceBuffers[frameIndex], m_tlasInstancesScratch);

		return m_tlasHandles[frameIndex].IsValid();
	}

	Renderer::PreparedCpuFrame Renderer::PrepareCpuFrame(const RenderFrameSnapshot& snapshot, const uint32_t renderWidth, const uint32_t renderHeight, const uint32_t frameIndex)
	{
		PreparedCpuFrame out{};
		out.valid = true;
		out.width = renderWidth;
		out.height = renderHeight;
		out.frameIndex = frameIndex;

		const float aspectRatio =
			(renderHeight > 0) ? static_cast<float>(renderWidth) / static_cast<float>(renderHeight) : m_renderingDevice->GetAspectRatio();

		const auto	nowWallTime = std::chrono::steady_clock::now();
		const float wallDt = std::max(0.0f, std::chrono::duration<float>(nowWallTime - m_lastRenderWallTime).count());
		m_lastRenderWallTime = nowWallTime;

		if (!snapshot.simulationPaused)
			m_accumulatedRenderTime += wallDt;

		out.elapsedTime = m_accumulatedRenderTime;
		// Render-clock delta drives visual/render-only effects (water heightfield, shaders),
		// independent of the fixed gameplay simulation timestep. Frozen when paused (Edit mode).
		if (snapshot.simulationPaused)
			out.deltaTime = 0.0f;
		else if (m_frameIndex > 0u && out.elapsedTime > m_lastFrameElapsedSeconds)
			out.deltaTime = std::clamp(out.elapsedTime - m_lastFrameElapsedSeconds, 0.001f, 0.1f);
		else if (snapshot.deltaTime > 0.0f && std::isfinite(snapshot.deltaTime))
			out.deltaTime = std::clamp(snapshot.deltaTime, 0.001f, 0.1f);
		else
			out.deltaTime = 1.0f / 60.0f;

		const auto&			  settings = RenderSettings::Get();
		const CameraSnapshot& camera = snapshot.camera;
		const float			  alpha = std::clamp(snapshot.interpolationAlpha, 0.0f, 1.0f);
		const CameraSnapshot::InterpolatedCamera interpCamera = camera.ComputeInterpolated(alpha);

		out.viewMatrix = interpCamera.viewMatrix;
		out.cameraPosition = interpCamera.worldPosition;
		out.projMatrix = camera.GetProjectionMatrix(aspectRatio);
		out.unjitteredViewProj = out.projMatrix * out.viewMatrix;

		// Per-frame renderer system scheduling order (after TransformSystem and
		// CameraSystem have run on the gameplay thread):
		//   1. LightSystem  — frustum-culls and selects punctual lights
		//   2. WaterSystem  — evaluates submersion, planar reflection/refraction views & clip planes
		//   3. GrassSystem  — gathers wind/fade uniforms and grass enable/chunk state
		//   4. RenderSystem — collects TLAS instances and builds draw streams using the above
		//
		// Lights are culled against the UNJITTERED frustum (meshes use the TAA-jittered
		// viewProj instead): jitter would make boundary lights pop frame-to-frame.
		m_lightSystem->Update(snapshot, out.unjitteredViewProj, out.cameraPosition);

		out.jitteredProj = out.projMatrix;
		if (settings.enableTAA && settings.debugView == EDebugViewMode::Final && renderWidth > 0 && renderHeight > 0)
		{
			const Vector2 jitterNdc = ComputeTaaJitterNdc(m_frameIndex, renderWidth, renderHeight);
			out.jitteredProj = Matrix4::Identity.Translate(jitterNdc.GetX(), jitterNdc.GetY(), 0.0f) * out.projMatrix;
			out.taaJitterOffsetUvX = jitterNdc.GetX() * 0.5f;
			out.taaJitterOffsetUvY = jitterNdc.GetY() * 0.5f;
		}
		out.viewProj = out.jitteredProj * out.viewMatrix;

		const float deviceMaxTess = m_tessellationSupported
			? std::max(1.0f, static_cast<float>(m_renderingDevice->GetMaxTessellationGenerationLevel()))
			: 1.0f;
		WaterViewContext waterCtx{};
		waterCtx.viewMatrix = out.viewMatrix;
		waterCtx.projMatrix = out.projMatrix;
		waterCtx.unjitteredViewProj = out.unjitteredViewProj;
		waterCtx.cameraPosition = out.cameraPosition;
		waterCtx.elapsedTime = out.elapsedTime;
		waterCtx.reflectionTargetsValid = m_waterReflectionTargets.IsValid() && m_waterReflectionGlobalDescriptorSet.IsValid();
		waterCtx.reflectionWidth = m_waterReflectionTargets.width;
		waterCtx.reflectionHeight = m_waterReflectionTargets.height;
		waterCtx.refractionTargetsValid = m_waterRefractionTargets.IsValid() && m_waterRefractionGlobalDescriptorSet.IsValid();
		waterCtx.refractionWidth = m_waterRefractionTargets.width;
		waterCtx.refractionHeight = m_waterRefractionTargets.height;
		waterCtx.deviceMaxTessellation = deviceMaxTess;
		const WaterFrameData& waterFrame = m_waterSystem->Update(snapshot, waterCtx);

		const GrassFrameData& grassFrame = m_grassSystem->Update(snapshot);

		const bool needTlas = m_rtSupported && (settings.enableRTShadows || settings.aoMode == EAOMode::RTAO || settings.enableRTLightShadows);
		if (needTlas)
		{
			m_renderSystem->CollectTlasInstances(snapshot);
			out.tlasInstancesCollected = true;
		}

		const Handle pointLightSetHandle = m_pointLightDescriptorSets.size() > frameIndex ? m_pointLightDescriptorSets[frameIndex] : Handle{};
		RenderViewContext viewContext{};
		viewContext.mainViewProj = m_gpuCullFrozen ? m_frozenViewProj : out.viewProj;
		viewContext.reflectionViewProj = waterFrame.reflectionCullViewProj;
		viewContext.reflectionEnabled = waterFrame.reflectionEnabled;
		viewContext.refractionEnabled = waterFrame.refractionEnabled;
		viewContext.grassEnabled = grassFrame.enabled;
		viewContext.gpuGrassActive = m_grassGpuReady && grassFrame.enabled && grassFrame.enableGpuGrass &&
									 settings.terrainHeightfieldTextureId != InvalidResourceId &&
									 settings.grassDensityMapTextureId != InvalidResourceId;
		const bool gpuCullActive = IsGpuCullActive(frameIndex);
		viewContext.gpuCullActive = gpuCullActive;
		viewContext.useMultiDrawIndirect = m_mdiSupported && settings.enableMultiDrawIndirect && gpuCullActive;
		viewContext.bindlessSceneDescriptorSet =
			(viewContext.useMultiDrawIndirect && m_bindlessDescriptorSets.size() > frameIndex && m_bindlessDescriptorSets[frameIndex].IsValid())
				? m_bindlessDescriptorSets[frameIndex]
				: Handle{};
		viewContext.enableInstancing = settings.enableInstancedRendering &&
									   m_cpuInstanceDescriptorSets.size() > frameIndex && m_cpuInstanceDescriptorSets[frameIndex].IsValid();
		viewContext.cpuInstanceDescriptorSet = viewContext.enableInstancing ? m_cpuInstanceDescriptorSets[frameIndex] : Handle{};
		viewContext.gpuInstanceDescriptorSet = (viewContext.enableInstancing && m_drawIndirectFirstInstanceSupported && gpuCullActive && frameIndex < m_gpuCullViews[0].gpuInstanceDescriptorSets.size()) ? m_gpuCullViews[0].gpuInstanceDescriptorSets[frameIndex] : Handle{};
		viewContext.reflectionGpuInstanceDescriptorSet = (viewContext.enableInstancing && m_drawIndirectFirstInstanceSupported && gpuCullActive && frameIndex < m_gpuCullViews[1].gpuInstanceDescriptorSets.size()) ? m_gpuCullViews[1].gpuInstanceDescriptorSets[frameIndex] : Handle{};
		viewContext.refractionGpuInstanceDescriptorSet = (viewContext.enableInstancing && m_drawIndirectFirstInstanceSupported && gpuCullActive && frameIndex < m_gpuCullViews[2].gpuInstanceDescriptorSets.size()) ? m_gpuCullViews[2].gpuInstanceDescriptorSets[frameIndex] : Handle{};
		viewContext.cameraPosition = out.cameraPosition;
		viewContext.reflectionCameraPosition = waterFrame.reflectionCameraPosition;
		viewContext.waterCameraCoverage = waterFrame.camera.coverage;
		viewContext.globalDescriptorSet = m_globalDescriptorSet;
		viewContext.reflectionGlobalDescriptorSet = waterFrame.reflectionEnabled ? m_waterReflectionGlobalDescriptorSet : Handle{};
		viewContext.refractionGlobalDescriptorSet = waterFrame.refractionEnabled ? m_waterRefractionGlobalDescriptorSet : Handle{};
		viewContext.globalDynamicOffsets[0] = static_cast<uint32_t>(static_cast<size_t>(frameIndex) * m_globalUniformAlignedStride);
		viewContext.globalDynamicOffsets[1] = static_cast<uint32_t>(static_cast<size_t>(frameIndex) * m_waterClipAlignedStride);
		viewContext.globalDynamicOffsetCount = 2u;
		viewContext.pointLightDescriptorSet = pointLightSetHandle;
		viewContext.waterDescriptorSet = m_waterDescriptorSets.size() > frameIndex ? m_waterDescriptorSets[frameIndex] : Handle{};
		viewContext.forwardIblDescriptorSet = m_forwardIblDescriptorSet;
		m_renderSystem->BuildDrawStreams(snapshot, viewContext);

		return out;
	}

	void Renderer::BuildDrawStreams(const RenderFrameSnapshot& snapshot, const uint32_t frameIndex, const bool tlasValid, const PreparedCpuFrame& prepared)
	{
		m_taaJitterOffsetUvX = prepared.taaJitterOffsetUvX;
		m_taaJitterOffsetUvY = prepared.taaJitterOffsetUvY;

		const float elapsedTime = prepared.elapsedTime;
		const float deltaTime = prepared.deltaTime;
		m_lastFrameElapsedSeconds = elapsedTime;

		const CameraSnapshot& camera = snapshot.camera;
		const float			  alpha = std::clamp(snapshot.interpolationAlpha, 0.0f, 1.0f);
		const Vector3		  dirLightDirection = snapshot.directionalLight.GetInterpolatedDirection(alpha);
		const Vector3		  dirLightColor = snapshot.directionalLight.color;
		const float			  dirLightIntensity = snapshot.directionalLight.illuminanceLux;

		const auto&	   settings = RenderSettings::Get();
		const uint32_t swapW = m_renderWidth;
		const uint32_t swapH = m_renderHeight;

		const Matrix4& viewMatrix = prepared.viewMatrix;
		const Matrix4& projMatrix = prepared.projMatrix;
		const Matrix4& unjitteredViewProj = prepared.unjitteredViewProj;

		const LightFrameData& lightFrame = m_lightSystem->GetFrameData();
		const uint32_t		  pointLightCount = lightFrame.Count();
		if (pointLightCount > 0)
			m_renderingDevice->CopyDataToBuffer(m_pointLightBuffer.at(frameIndex), lightFrame.lights.data(), pointLightCount * sizeof(LightData));
		Metrics::SetPointLightCount(pointLightCount);

		m_denoiserPreviousView = m_denoiserCurrentView;
		m_denoiserCurrentView = viewMatrix;
		m_denoiserProjection = projMatrix;
		m_denoiserInverseProjection = projMatrix.Inverted();
		m_denoiserInverseViewProj = unjitteredViewProj.Inverted();
		m_denoiserCameraPosition = prepared.cameraPosition;
		const Matrix4& jitteredProj = prepared.jitteredProj;
		const Matrix4& viewProj = prepared.viewProj;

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
		globalUniform->cameraPosition = prepared.cameraPosition;
		globalUniform->cameraExposure = camera.exposure;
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

		const bool sunMoved = (m_frameIndex > 0u) && (Vector3::Distance2(m_lightDirection, dirLightDirection) > 1e-6f);
		if (sunMoved)
			m_resetShadowHistory = true;

		uint32_t flags = 0u;
		if (m_rtSupported && settings.enableRTShadows && tlasValid)
			flags |= GlobalRenderFlags::RTShadowsEnabled;
		flags |= GlobalRenderFlags::ShadowDenoiserEnabled;
		if (settings.enableTAA)
			flags |= GlobalRenderFlags::TAAEnabled;
		// HistoryValid must be cleared when render targets were recreated
		// (viewport resize, swapchain change) or the sun moved — the TAA
		// history buffers contain stale/undefined data in those cases, and
		// reprojecting them causes ghosting and corruption.
		if (m_frameIndex > 0u && !m_resetShadowHistory)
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
		globalUniform->deltaTime = deltaTime;
		globalUniform->cloudCoverage = settings.cloudCoverage;
		globalUniform->cloudDensity = settings.cloudDensity;
		globalUniform->cloudSpeed = settings.cloudSpeed;
		globalUniform->cloudShadowStrength = settings.cloudShadowStrength;
		globalUniform->cloudLayerBottomM = settings.cloudLayerBottomM;
		globalUniform->cloudLayerTopM = settings.cloudLayerTopM;
		globalUniform->cloudCoverageMapScale = settings.cloudCoverageMapScale;
		globalUniform->cloudCoverageContrast = settings.cloudCoverageContrast;
		globalUniform->cloudNoiseScale = settings.cloudNoiseScale;
		globalUniform->cloudAmbientIntensity = settings.cloudAmbientIntensity;
		globalUniform->cloudAmbientOcclusion = settings.cloudAmbientOcclusion;
		globalUniform->cloudDetailStrength = settings.cloudDetailStrength;
		globalUniform->cloudPhaseG0 = settings.cloudPhaseG0;
		globalUniform->cloudPhaseG1 = settings.cloudPhaseG1;
		globalUniform->cloudPhaseBlend = settings.cloudPhaseBlend;
		globalUniform->cloudMultiScatterA = settings.cloudMultiScatterA;
		globalUniform->cloudMultiScatterB = settings.cloudMultiScatterB;
		globalUniform->cloudMultiScatterC = settings.cloudMultiScatterC;
		globalUniform->cloudShadowTapNearM = settings.cloudShadowTapNearM;
		globalUniform->cloudShadowTapFarM = settings.cloudShadowTapFarM;

		// Clouds & Atmosphere consolidated roadmap (issue #73).
		if (settings.cloudQualityPreset != m_lastCloudQualityPreset ||
			m_cloudShadowMapRes != settings.cloudShadowMapResolution)
		{
			m_lastCloudQualityPreset = settings.cloudQualityPreset;
			m_cloudHistoryValid = false;
			// Ensure no in-flight command buffers reference the old cloud shadow
			// map image view or descriptor sets before destroying/rebinding them.
			m_renderingDevice->WaitIdle();
			EnsureCloudShadowMap(settings.cloudShadowMapResolution);
			// Rebind updated shadow map in active descriptor sets.
			for (size_t i = 0; i < m_deferredDescriptorSets.size(); ++i)
				m_renderingDevice->UpdateDescriptorCombinedImage(m_deferredDescriptorSets[i], 23, m_cloudShadowMap, m_linearClampSampler);
			for (size_t i = 0; i < m_waterReflectionDeferredDescriptorSets.size(); ++i)
				m_renderingDevice->UpdateDescriptorCombinedImage(m_waterReflectionDeferredDescriptorSets[i], 23, m_cloudShadowMap, m_linearClampSampler);
			for (size_t i = 0; i < m_waterRefractionDeferredDescriptorSets.size(); ++i)
				m_renderingDevice->UpdateDescriptorCombinedImage(m_waterRefractionDeferredDescriptorSets[i], 23, m_cloudShadowMap, m_linearClampSampler);
			for (size_t i = 0; i < m_cloudCompositeDescriptorSets.size(); ++i)
				m_renderingDevice->UpdateDescriptorCombinedImage(m_cloudCompositeDescriptorSets[i], 9, m_cloudShadowMap, m_linearClampSampler);
			for (size_t i = 0; i < m_apFroxelDescriptorSets.size(); ++i)
				m_renderingDevice->UpdateDescriptorCombinedImage(m_apFroxelDescriptorSets[i], 4, m_cloudShadowMap, m_linearClampSampler);
			for (size_t i = 0; i < m_waterDescriptorSets.size(); ++i)
				m_renderingDevice->UpdateDescriptorCombinedImage(m_waterDescriptorSets[i], 13, m_cloudShadowMap, m_linearClampSampler);
		}
		if (settings.enableFroxelAP)
			flags |= GlobalRenderFlags::FroxelAPEnabled;
		if (settings.enableCloudShadowMap)
			flags |= GlobalRenderFlags::CloudShadowMapEnabled;
		if (settings.enableCloudCirrus)
			flags |= GlobalRenderFlags::CloudCirrusEnabled;
		if (settings.enableCloudLightShafts)
			flags |= GlobalRenderFlags::CloudLightShaftsEnabled;
		if (m_cloudHistoryValid && !m_resetShadowHistory)
			flags |= GlobalRenderFlags::CloudHistoryValid;
		if (m_tessellationSupported && settings.enableTessellation)
			flags |= GlobalRenderFlags::TessellationEnabled;
		globalUniform->flags = flags;

		const float deviceMaxTess = m_tessellationSupported
			? std::max(1.0f, static_cast<float>(m_renderingDevice->GetMaxTessellationGenerationLevel()))
			: 1.0f;
		globalUniform->terrainHeightfieldOriginX = settings.terrainHeightfieldOriginX;
		globalUniform->terrainHeightfieldOriginZ = settings.terrainHeightfieldOriginZ;
		globalUniform->terrainHeightfieldExtentX = std::max(settings.terrainHeightfieldExtentX, 1.0f);
		globalUniform->terrainHeightfieldExtentZ = std::max(settings.terrainHeightfieldExtentZ, 1.0f);
		globalUniform->tessMinDistance = std::max(settings.tessMinDistance, 0.0f);
		globalUniform->tessMaxDistance = std::max(settings.tessMaxDistance, globalUniform->tessMinDistance + 1.0f);
		globalUniform->tessMaxFactor = std::clamp(settings.tessMaxFactor, 1.0f, deviceMaxTess);

		// Apply WaterSystem and GrassSystem uniforms after the final globalUniform->flags
		// assignment so WaterFoamHistoryValid is never clobbered.
		const WaterFrameData& waterFrame = m_waterSystem->GetFrameData();
		m_waterSystem->ApplyToGlobalUniforms(*globalUniform);
		m_grassSystem->ApplyToGlobalUniforms(*globalUniform);

		// Unified scene wind block (issue #92).
		if (snapshot.wind.valid != m_prevWindValid)
		{
			// F10: reset history on wind valid-state transition to avoid reprojection teleports.
			m_hasPrevRenderedWindTime = false;
			m_hasPrevRenderedCloudWindOffset = false;
			m_prevWindValid = snapshot.wind.valid;
		}
		if (snapshot.wind.valid)
		{
			const float	  windAlpha = settings.enableRenderInterpolation ? snapshot.interpolationAlpha : 1.0f;
			const Vector3 windDir = snapshot.wind.GetInterpolatedDirection(windAlpha);
			const float	  windSpeed = snapshot.wind.GetInterpolatedSpeed(windAlpha);
			const Vector3 altWindDir = snapshot.wind.GetInterpolatedAltitudeDirection(windAlpha);
			const float	  altWindSpeed = snapshot.wind.GetInterpolatedAltitudeSpeed(windAlpha);
			const Vector3 currCloudOffset = snapshot.wind.GetInterpolatedCloudWindOffset(windAlpha);
			const Vector3 prevCloudOffset = m_hasPrevRenderedCloudWindOffset ? m_prevRenderedCloudWindOffset : snapshot.wind.prevCloudWindOffset;
			m_prevRenderedCloudWindOffset = currCloudOffset;
			m_hasPrevRenderedCloudWindOffset = true;
			const float	  windTime = snapshot.wind.GetInterpolatedWindTime(windAlpha);
			const float	  prevWindTime = m_hasPrevRenderedWindTime ? m_prevRenderedWindTime : snapshot.wind.prevWindTime;
			m_prevRenderedWindTime = windTime;
			m_hasPrevRenderedWindTime = true;

			globalUniform->windDirectionAndSpeed = Vector4(windDir.GetX(), windDir.GetY(), windDir.GetZ(), windSpeed);
			globalUniform->windGustParams = Vector4(snapshot.wind.gustStrength, snapshot.wind.gustFrequency, snapshot.wind.currentGustFactor, windTime);
			globalUniform->windTurbulenceParams = Vector4(snapshot.wind.turbulenceAmplitude, snapshot.wind.turbulenceScale, snapshot.wind.turbulenceTimeScale, prevWindTime);
			globalUniform->windMultipliersAndFlags = Vector4(
				snapshot.wind.grassMultiplier,
				snapshot.wind.cloudMultiplier,
				snapshot.wind.waterMultiplier,
				snapshot.wind.overrideEnabled ? 1.0f : 0.0f);
			globalUniform->altitudeWindDirectionAndSpeed = Vector4(altWindDir.GetX(), altWindDir.GetY(), altWindDir.GetZ(), altWindSpeed);
			globalUniform->cloudWindOffset = Vector4(currCloudOffset.GetX(), currCloudOffset.GetZ(), prevCloudOffset.GetX(), prevCloudOffset.GetZ());
		}
		else
		{
			const float	  prevWindTime = m_hasPrevRenderedWindTime ? m_prevRenderedWindTime : std::max(0.0f, elapsedTime - deltaTime);
			m_prevRenderedWindTime = elapsedTime;
			m_hasPrevRenderedWindTime = true;
			const Vector3 currCloudOffset(0.5030f * 27.0f * elapsedTime, 0.0f, 0.8643f * 27.0f * elapsedTime);
			const Vector3 prevCloudOffset = m_hasPrevRenderedCloudWindOffset ? m_prevRenderedCloudWindOffset : Vector3(0.5030f * 27.0f * prevWindTime, 0.0f, 0.8643f * 27.0f * prevWindTime);
			m_prevRenderedCloudWindOffset = currCloudOffset;
			m_hasPrevRenderedCloudWindOffset = true;
			globalUniform->windDirectionAndSpeed = Vector4(0.8211f, 0.0f, 0.5708f, 4.5f);
			globalUniform->windGustParams = Vector4(0.45f, 0.35f, 0.0f, elapsedTime);
			globalUniform->windTurbulenceParams = Vector4(0.35f, 0.08f, 0.45f, prevWindTime);
			globalUniform->windMultipliersAndFlags = Vector4(1.0f, 1.0f, 1.0f, 0.0f);
			globalUniform->altitudeWindDirectionAndSpeed = Vector4(0.5030f, 0.0f, 0.8643f, 27.0f);
			globalUniform->cloudWindOffset = Vector4(currCloudOffset.GetX(), currCloudOffset.GetZ(), prevCloudOffset.GetX(), prevCloudOffset.GetZ());
		}

		if (settings.terrainHeightfieldTextureId != InvalidResourceId &&
			settings.terrainHeightfieldTextureId != m_boundWaterHeightfieldId &&
			!m_waterDescriptorSets.empty())
		{
			m_renderingDevice->WaitIdle();
			const TextureResourceCache* hfTex = m_resourceManager->GetTextureData(settings.terrainHeightfieldTextureId);
			for (const Handle& waterSet : m_waterDescriptorSets)
				m_renderingDevice->UpdateDescriptorCombinedImage(waterSet, 14, hfTex->textureHandle, hfTex->samplerHandle);
			m_boundWaterHeightfieldId = settings.terrainHeightfieldTextureId;
		}

		globalUniform->cloudSilverIntensity = settings.cloudSilverIntensity;
		globalUniform->cloudSilverSpread = settings.cloudSilverSpread;
		globalUniform->cloudWindSkew = settings.cloudWindSkew;
		globalUniform->cloudAnvilBias = settings.cloudAnvilBias;
		globalUniform->cloudCirrusCoverage = settings.cloudCirrusCoverage;
		globalUniform->cloudCirrusScale = settings.cloudCirrusScale;
		globalUniform->cloudLightShaftIntensity = settings.cloudLightShaftIntensity;
		globalUniform->cloudTemporalBlend = settings.cloudTemporalBlend;
		globalUniform->cloudMaxSteps = settings.cloudMaxSteps;
		globalUniform->cloudQualityPreset = static_cast<uint32_t>(settings.cloudQualityPreset);
		globalUniform->cloudShadowMapWorldSizeM = settings.cloudShadowMapWorldSizeM;
		globalUniform->apFroxelMaxDistM = settings.apFroxelMaxDistM;
		UpdateCloudShadowViewProj(
			prepared.cameraPosition,
			Vector3(-dirLightDirection.GetX(), -dirLightDirection.GetY(), -dirLightDirection.GetZ()),
			settings.cloudShadowMapWorldSizeM,
			m_cloudShadowMapRes,
			globalUniform->cloudShadowViewProj
		);
		m_cloudShadowFullUpdate = sunMoved || m_resetShadowHistory || m_frameIndex < 2u;
		m_cloudHistoryValid = true;
		Metrics::SetCloudStats(
			static_cast<uint32_t>(settings.cloudQualityPreset),
			m_cloudShadowMapRes,
			settings.cloudMaxSteps,
			settings.enableFroxelAP
		);

		// Main view never clips geometry. Offscreen water views use independent
		// clip UBOs because all passes are recorded before the frame is submitted.
		*GetWaterClipBuffer(0, frameIndex) = waterFrame.clipData[0];
		*GetWaterClipBuffer(1, frameIndex) = waterFrame.clipData[1];
		*GetWaterClipBuffer(2, frameIndex) = waterFrame.clipData[2];

		if (waterFrame.reflectionEnabled)
			m_waterSystem->BuildReflectionUniforms(*globalUniform, *GetWaterReflectionUniformBuffer(frameIndex));
		if (waterFrame.refractionEnabled)
			m_waterSystem->BuildRefractionUniforms(*globalUniform, *GetWaterRefractionUniformBuffer(frameIndex));

		*GetWaterViewBuffer(frameIndex) = waterFrame.viewData;

		m_lightDirection = dirLightDirection;
		m_prevUnjitteredViewProj = unjitteredViewProj;
		m_renderSystem->CommitFrameHistory(snapshot);
		++m_frameIndex;

		Metrics::SetCameraCoordinates(prepared.cameraPosition.GetX(), prepared.cameraPosition.GetY(), prepared.cameraPosition.GetZ());

		// Bind the TLAS to the forward PointLights set for opt-in per-light RT
		// shadow rays. Always written: VK_NULL_HANDLE when the feature is off
		// or the TLAS is invalid, so validation layers see a written descriptor.
		// The shader gates tracing behind the RTLightShadowsEnabled flag.
		const Handle pointLightSetHandle = m_pointLightDescriptorSets[frameIndex];
		if (pointLightSetHandle.IsValid() && m_renderingDevice->IsRayQuerySupported())
		{
			const Handle tlasHandle = (tlasValid && settings.enableRTLightShadows) ? m_tlasHandles[frameIndex] : Handle{};
			m_renderingDevice->UpdateDescriptorAccelerationStructure(pointLightSetHandle, 3, tlasHandle);
		}
	}

	size_t Renderer::AlignUniformBufferStride(const size_t elementSize, const size_t minAlignment) noexcept
	{
		if (minAlignment <= 1u)
			return elementSize;
		return ((elementSize + minAlignment - 1u) / minAlignment) * minAlignment;
	}

	void Renderer::CreateGlobalUniformBuffers()
	{
		const uint32_t frameCount = m_renderingDevice->GetMaxFramesInFlight();
		const size_t   minAlignment = m_renderingDevice->GetMinUniformBufferOffsetAlignment();

		m_globalUniformAlignedStride = AlignUniformBufferStride(sizeof(GlobalUniformData), minAlignment);
		m_waterClipAlignedStride = AlignUniformBufferStride(sizeof(WaterClipData), minAlignment);

		const size_t globalBufferSize = static_cast<size_t>(frameCount) * m_globalUniformAlignedStride;
		const size_t clipBufferSize = static_cast<size_t>(frameCount) * m_waterClipAlignedStride;

		m_globalUniformBuffer = m_renderingDevice->CreateUniformBuffer(globalBufferSize);
		m_waterReflectionUniformBuffer = m_renderingDevice->CreateUniformBuffer(globalBufferSize);
		m_waterRefractionUniformBuffer = m_renderingDevice->CreateUniformBuffer(globalBufferSize);
		for (uint32_t i = 0; i < frameCount; ++i)
		{
			*GetGlobalUniformBuffer(i) = GlobalUniformData{};
			*GetWaterReflectionUniformBuffer(i) = GlobalUniformData{};
			*GetWaterRefractionUniformBuffer(i) = GlobalUniformData{};
		}
		m_renderingDevice->FlushBuffer(m_globalUniformBuffer, 0u, globalBufferSize);
		m_renderingDevice->FlushBuffer(m_waterReflectionUniformBuffer, 0u, globalBufferSize);
		m_renderingDevice->FlushBuffer(m_waterRefractionUniformBuffer, 0u, globalBufferSize);

		for (uint32_t view = 0; view < static_cast<uint32_t>(m_waterClipBuffers.size()); ++view)
		{
			m_waterClipBuffers[view] = m_renderingDevice->CreateUniformBuffer(clipBufferSize);
			for (uint32_t i = 0; i < frameCount; ++i)
				*GetWaterClipBuffer(view, i) = WaterClipData{};
			m_renderingDevice->FlushBuffer(m_waterClipBuffers[view], 0u, clipBufferSize);
		}

		m_waterViewBuffers.resize(frameCount);
		for (uint32_t i = 0; i < frameCount; i++)
		{
			m_waterViewBuffers[i] = m_renderingDevice->CreateUniformBuffer(sizeof(WaterViewData));
			*GetWaterViewBuffer(i) = WaterViewData{};
			m_renderingDevice->FlushBuffer(m_waterViewBuffers[i], 0u, sizeof(WaterViewData));
		}

		Logger::Log<SUCCESS>(
			"Vulkan dynamic global uniform buffers: ok (3 views x {} frames, globalStride={}B, clipStride={}B, minAlign={}B)",
			frameCount,
			m_globalUniformAlignedStride,
			m_waterClipAlignedStride,
			minAlignment);
	}

	void Renderer::CreateGlobalUniformDescriptorSets()
	{
		m_globalDescriptorSet = m_renderingDevice->CreateDynamicUniformBufferDescriptorSet(m_globalUniformBuffer, m_globalUniformAlignedStride, "GlobalUniforms");
		m_renderingDevice->UpdateDescriptorDynamicUniformBuffer(m_globalDescriptorSet, 1, m_waterClipBuffers[0], m_waterClipAlignedStride);

		m_waterReflectionGlobalDescriptorSet = m_renderingDevice->CreateDynamicUniformBufferDescriptorSet(m_waterReflectionUniformBuffer, m_globalUniformAlignedStride, "GlobalUniforms");
		m_renderingDevice->UpdateDescriptorDynamicUniformBuffer(m_waterReflectionGlobalDescriptorSet, 1, m_waterClipBuffers[1], m_waterClipAlignedStride);

		m_waterRefractionGlobalDescriptorSet = m_renderingDevice->CreateDynamicUniformBufferDescriptorSet(m_waterRefractionUniformBuffer, m_globalUniformAlignedStride, "GlobalUniforms");
		m_renderingDevice->UpdateDescriptorDynamicUniformBuffer(m_waterRefractionGlobalDescriptorSet, 1, m_waterClipBuffers[2], m_waterClipAlignedStride);

		Logger::Log<SUCCESS>("Vulkan global descriptor sets: ok (count: 3 dynamic sets)");
	}

	auto Renderer::GetGlobalUniformBuffer(const uint32_t frameIndex) const -> GlobalUniformData*
	{
		auto* base = static_cast<std::byte*>(m_renderingDevice->GetBufferData(m_globalUniformBuffer));
		return reinterpret_cast<GlobalUniformData*>(base + static_cast<size_t>(frameIndex) * m_globalUniformAlignedStride);
	}

	auto Renderer::GetWaterReflectionUniformBuffer(const uint32_t frameIndex) const -> GlobalUniformData*
	{
		auto* base = static_cast<std::byte*>(m_renderingDevice->GetBufferData(m_waterReflectionUniformBuffer));
		return reinterpret_cast<GlobalUniformData*>(base + static_cast<size_t>(frameIndex) * m_globalUniformAlignedStride);
	}

	auto Renderer::GetWaterRefractionUniformBuffer(const uint32_t frameIndex) const -> GlobalUniformData*
	{
		auto* base = static_cast<std::byte*>(m_renderingDevice->GetBufferData(m_waterRefractionUniformBuffer));
		return reinterpret_cast<GlobalUniformData*>(base + static_cast<size_t>(frameIndex) * m_globalUniformAlignedStride);
	}

	auto Renderer::GetWaterClipBuffer(const uint32_t viewIndex, const uint32_t frameIndex) const -> WaterClipData*
	{
		auto* base = static_cast<std::byte*>(m_renderingDevice->GetBufferData(m_waterClipBuffers.at(viewIndex)));
		return reinterpret_cast<WaterClipData*>(base + static_cast<size_t>(frameIndex) * m_waterClipAlignedStride);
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

	void Renderer::CreateInstanceBuffers()
	{
		DestroyInstanceBuffers();

		const uint32_t frameCount = m_renderingDevice->GetMaxFramesInFlight();
		m_instanceBufferCapacity = RenderSettings::Get().enableInstancedRendering ? 4096u : 1u;
		const size_t instanceBufSize = static_cast<size_t>(m_instanceBufferCapacity) * sizeof(InstanceData);

		m_instanceDataBuffers.resize(frameCount);
		m_instanceDataBufferDirty.assign(frameCount, true);
		m_cpuInstanceDescriptorSets.resize(frameCount);

		for (uint32_t i = 0; i < frameCount; ++i)
		{
			m_instanceDataBuffers[i] = m_renderingDevice->CreateStorageBuffer(instanceBufSize);

			m_cpuInstanceDescriptorSets[i] = m_renderingDevice->CreateDescriptorSet("InstanceData");
			m_renderingDevice->UpdateDescriptorStorageBuffer(m_cpuInstanceDescriptorSets[i], 0, m_instanceDataBuffers[i], instanceBufSize);
		}

		Logger::Log<SUCCESS>("Instance buffers: ok (frames: {}, initial capacity: {}, max: {})", frameCount, m_instanceBufferCapacity, MAX_INSTANCED_OBJECTS);
	}

	void Renderer::EnsureInstanceBufferCapacity(const uint32_t requiredInstances)
	{
		const uint32_t clampedRequired = std::min(requiredInstances, MAX_INSTANCED_OBJECTS);
		if (clampedRequired <= m_instanceBufferCapacity)
			return;

		uint32_t newCapacity = std::max(m_instanceBufferCapacity, 4096u);
		while (newCapacity < clampedRequired)
			newCapacity = (newCapacity > MAX_INSTANCED_OBJECTS / 2u) ? MAX_INSTANCED_OBJECTS : (newCapacity * 2u);

		m_renderingDevice->WaitIdle();

		const uint32_t frameCount = m_renderingDevice->GetMaxFramesInFlight();
		const size_t   instanceBufSize = static_cast<size_t>(newCapacity) * sizeof(InstanceData);
		for (uint32_t i = 0; i < frameCount; ++i)
		{
			if (m_instanceDataBuffers[i].IsValid())
				m_renderingDevice->DestroyBuffer(m_instanceDataBuffers[i]);

			m_instanceDataBuffers[i] = m_renderingDevice->CreateStorageBuffer(instanceBufSize);
			m_renderingDevice->UpdateDescriptorStorageBuffer(m_cpuInstanceDescriptorSets[i], 0, m_instanceDataBuffers[i], instanceBufSize);

			for (uint32_t v = 0; v < 3u; ++v)
			{
				auto& vb = m_gpuCullViews[v];
				if (i < vb.gpuVisibleInstanceBuffers.size())
				{
					if (vb.gpuVisibleInstanceBuffers[i].IsValid())
						m_renderingDevice->DestroyBuffer(vb.gpuVisibleInstanceBuffers[i]);
					vb.gpuVisibleInstanceBuffers[i] = m_renderingDevice->CreateDeviceStorageBuffer(instanceBufSize);

					if (i < vb.gpuInstanceDescriptorSets.size() && vb.gpuInstanceDescriptorSets[i].IsValid())
						m_renderingDevice->UpdateDescriptorStorageBuffer(vb.gpuInstanceDescriptorSets[i], 0, vb.gpuVisibleInstanceBuffers[i], instanceBufSize);

					if (i < vb.descriptorSets.size() && vb.descriptorSets[i].IsValid())
					{
						m_renderingDevice->UpdateDescriptorStorageBuffer(vb.descriptorSets[i], 9, m_instanceDataBuffers[i], instanceBufSize);
						m_renderingDevice->UpdateDescriptorStorageBuffer(vb.descriptorSets[i], 10, vb.gpuVisibleInstanceBuffers[i], instanceBufSize);
					}
				}
			}
		}

		m_instanceBufferCapacity = newCapacity;
		std::fill(m_instanceDataBufferDirty.begin(), m_instanceDataBufferDirty.end(), true);
		Logger::Log<INFO>("Instance buffers grown to {} instances ({} bytes per buffer)", newCapacity, instanceBufSize);
	}

	void Renderer::DestroyInstanceBuffers()
	{
		for (Handle& h : m_cpuInstanceDescriptorSets)
		{
			if (h.IsValid())
				m_renderingDevice->DestroyDescriptorSet(h);
		}
		for (Handle& h : m_instanceDataBuffers)
		{
			if (h.IsValid())
				m_renderingDevice->DestroyBuffer(h);
		}
		m_cpuInstanceDescriptorSets.clear();
		m_instanceDataBuffers.clear();
		m_instanceDataBufferDirty.clear();
		m_instanceBufferCapacity = 0u;
	}

	void Renderer::SyncInstanceDataBuffer(const uint32_t frameIndex)
	{
		if (m_renderSystem->ConsumeInstanceDataDirty())
			std::fill(m_instanceDataBufferDirty.begin(), m_instanceDataBufferDirty.end(), true);

		if (frameIndex >= m_instanceDataBuffers.size() || !m_instanceDataBuffers[frameIndex].IsValid())
			return;

		const auto& instanceData = m_renderSystem->GetInstanceData();
		if (instanceData.empty())
			return;

		const uint32_t uploadCount = static_cast<uint32_t>(std::min<size_t>(instanceData.size(), MAX_INSTANCED_OBJECTS));
		EnsureInstanceBufferCapacity(uploadCount);

		if (m_instanceDataBufferDirty[frameIndex])
		{
			const size_t uploadBytes = static_cast<size_t>(uploadCount) * sizeof(InstanceData);
			m_renderingDevice->CopyDataToBuffer(m_instanceDataBuffers[frameIndex], instanceData.data(), uploadBytes);
			m_renderingDevice->FlushBuffer(m_instanceDataBuffers[frameIndex], 0, uploadBytes);
			m_instanceDataBufferDirty[frameIndex] = false;
		}
	}

	void Renderer::CreateGpuCullBuffers()
	{
		DestroyGpuCullBuffers();

		const uint32_t frameCount = m_renderingDevice->GetMaxFramesInFlight();
		const size_t   objectBufSize = static_cast<size_t>(MAX_GPU_CULL_OBJECTS) * sizeof(GpuCullObjectData);
		const size_t   indirectBufSize = static_cast<size_t>(MAX_GPU_CULL_OBJECTS) * sizeof(DrawIndexedIndirectCommand);
		const size_t   instancedIndirectBufSize = static_cast<size_t>(MAX_INSTANCE_BATCHES) * sizeof(DrawIndexedIndirectCommand);
		const size_t   instanceBufSize = static_cast<size_t>(m_instanceBufferCapacity) * sizeof(InstanceData);
		const size_t   visBufSize = static_cast<size_t>(MAX_GPU_CULL_OBJECTS) * sizeof(uint32_t);

		m_gpuCullObjectBuffers.resize(frameCount);
		m_gpuCullObjectBufferDirty.assign(frameCount, true);
		m_gpuCullValidationSlots.resize(frameCount);
		for (GpuCullValidationSlot& slot : m_gpuCullValidationSlots)
		{
			slot.cpuVisible.clear();
			slot.hiZUsed = false;
			slot.objectCount = 0u;
		}
		for (uint32_t i = 0; i < frameCount; ++i)
			m_gpuCullObjectBuffers[i] = m_renderingDevice->CreateStorageBuffer(objectBufSize);

		for (uint32_t v = 0; v < 3u; ++v)
		{
			auto& vb = m_gpuCullViews[v];
			vb.uniformBuffers.resize(frameCount);
			vb.perObjectIndirectBuffers.resize(frameCount);
			vb.compactedIndirectBuffers.resize(frameCount);
			vb.countBuffers.resize(frameCount);
			vb.instancedIndirectBuffers.resize(frameCount);
			vb.gpuVisibleInstanceBuffers.resize(frameCount);
			vb.gpuInstanceDescriptorSets.resize(frameCount);
			vb.statsBuffers.resize(frameCount);
			vb.visibilityBuffers.resize(frameCount);
			vb.descriptorSets.resize(frameCount);

			for (uint32_t i = 0; i < frameCount; ++i)
			{
				vb.uniformBuffers[i] = m_renderingDevice->CreateUniformBuffer(sizeof(GpuCullUniformData));
				vb.perObjectIndirectBuffers[i] = m_renderingDevice->CreateIndirectBuffer(indirectBufSize);
				vb.compactedIndirectBuffers[i] = m_renderingDevice->CreateIndirectBuffer(indirectBufSize);
				vb.countBuffers[i] = m_renderingDevice->CreateIndirectBuffer(static_cast<size_t>(MAX_MDI_BUCKETS) * sizeof(uint32_t));
				vb.instancedIndirectBuffers[i] = m_renderingDevice->CreateIndirectBuffer(instancedIndirectBufSize);
				vb.gpuVisibleInstanceBuffers[i] = m_renderingDevice->CreateDeviceStorageBuffer(instanceBufSize);
				vb.gpuInstanceDescriptorSets[i] = m_renderingDevice->CreateDescriptorSet("InstanceData");
				m_renderingDevice->UpdateDescriptorStorageBuffer(vb.gpuInstanceDescriptorSets[i], 0, vb.gpuVisibleInstanceBuffers[i], instanceBufSize);
				vb.statsBuffers[i] = m_renderingDevice->CreateReadbackBuffer(sizeof(GpuCullStats));
				vb.visibilityBuffers[i] = m_renderingDevice->CreateReadbackBuffer(visBufSize);

				// Zero-initialize readback stats so frame 0 reads clean zeroes.
				if (void* ptr = m_renderingDevice->GetBufferData(vb.statsBuffers[i]))
					std::memset(ptr, 0, sizeof(GpuCullStats));

				vb.descriptorSets[i] = m_renderingDevice->CreateDescriptorSet("GpuCull");
				m_renderingDevice->UpdateDescriptorUniformBuffer(vb.descriptorSets[i], 0, vb.uniformBuffers[i], sizeof(GpuCullUniformData));
				m_renderingDevice->UpdateDescriptorStorageBuffer(vb.descriptorSets[i], 1, m_gpuCullObjectBuffers[i], objectBufSize);
				m_renderingDevice->UpdateDescriptorStorageBuffer(vb.descriptorSets[i], 2, vb.perObjectIndirectBuffers[i], indirectBufSize);
				m_renderingDevice->UpdateDescriptorStorageBuffer(vb.descriptorSets[i], 3, vb.compactedIndirectBuffers[i], indirectBufSize);
				m_renderingDevice->UpdateDescriptorStorageBuffer(vb.descriptorSets[i], 4, vb.countBuffers[i], static_cast<size_t>(MAX_MDI_BUCKETS) * sizeof(uint32_t));
				m_renderingDevice->UpdateDescriptorStorageBuffer(vb.descriptorSets[i], 5, vb.statsBuffers[i], sizeof(GpuCullStats));
				m_renderingDevice->UpdateDescriptorStorageBuffer(vb.descriptorSets[i], 7, vb.visibilityBuffers[i], visBufSize);
				m_renderingDevice->UpdateDescriptorStorageBuffer(vb.descriptorSets[i], 8, vb.instancedIndirectBuffers[i], instancedIndirectBufSize);
				m_renderingDevice->UpdateDescriptorStorageBuffer(vb.descriptorSets[i], 9, m_instanceDataBuffers[i], instanceBufSize);
				m_renderingDevice->UpdateDescriptorStorageBuffer(vb.descriptorSets[i], 10, vb.gpuVisibleInstanceBuffers[i], instanceBufSize);
			}
		}

		Logger::Log<SUCCESS>("GPU cull buffers: ok (frames: {}, max objects: {})", frameCount, MAX_GPU_CULL_OBJECTS);
	}

	void Renderer::DestroyGpuCullBuffers()
	{
		if (m_hiZCopyDescriptorSet.IsValid())
		{
			m_renderingDevice->DestroyDescriptorSet(m_hiZCopyDescriptorSet);
			m_hiZCopyDescriptorSet = {};
		}
		for (Handle& handle : m_hiZDownsampleDescriptorSets)
		{
			if (handle.IsValid())
				m_renderingDevice->DestroyDescriptorSet(handle);
		}
		m_hiZDownsampleDescriptorSets.clear();

		for (uint32_t v = 0; v < 3u; ++v)
		{
			auto& vb = m_gpuCullViews[v];
			for (Handle& h : vb.descriptorSets)
			{
				if (h.IsValid())
					m_renderingDevice->DestroyDescriptorSet(h);
			}
			for (Handle& h : vb.uniformBuffers)
			{
				if (h.IsValid())
					m_renderingDevice->DestroyBuffer(h);
			}
			for (Handle& h : vb.perObjectIndirectBuffers)
			{
				if (h.IsValid())
					m_renderingDevice->DestroyBuffer(h);
			}
			for (Handle& h : vb.compactedIndirectBuffers)
			{
				if (h.IsValid())
					m_renderingDevice->DestroyBuffer(h);
			}
			for (Handle& h : vb.countBuffers)
			{
				if (h.IsValid())
					m_renderingDevice->DestroyBuffer(h);
			}
			for (Handle& h : vb.instancedIndirectBuffers)
			{
				if (h.IsValid())
					m_renderingDevice->DestroyBuffer(h);
			}
			for (Handle& h : vb.gpuInstanceDescriptorSets)
			{
				if (h.IsValid())
					m_renderingDevice->DestroyDescriptorSet(h);
			}
			for (Handle& h : vb.gpuVisibleInstanceBuffers)
			{
				if (h.IsValid())
					m_renderingDevice->DestroyBuffer(h);
			}
			for (Handle& h : vb.statsBuffers)
			{
				if (h.IsValid())
					m_renderingDevice->DestroyBuffer(h);
			}
			for (Handle& h : vb.visibilityBuffers)
			{
				if (h.IsValid())
					m_renderingDevice->DestroyBuffer(h);
			}
			vb = {};
		}

		for (Handle& h : m_gpuCullObjectBuffers)
		{
			if (h.IsValid())
				m_renderingDevice->DestroyBuffer(h);
		}
		m_gpuCullObjectBuffers.clear();
		m_gpuCullObjectBufferDirty.clear();
		m_gpuCullValidationSlots.clear();
	}

	bool Renderer::IsGpuCullActive(const uint32_t frameIndex) const noexcept
	{
		return RenderSettings::Get().enableGPUCulling && m_hiZPyramid.IsValid() &&
			   frameIndex < m_gpuCullObjectBuffers.size() && m_gpuCullObjectBuffers[frameIndex].IsValid();
	}

	void Renderer::CreateBindlessResources()
	{
		DestroyBindlessResources();
		if (!m_mdiSupported)
		{
			Logger::Log<WARNING>("Multi-Draw Indirect / bindless textures not supported on this device; falling back to per-packet indirect draws.");
			return;
		}

		const uint32_t frameCount = m_renderingDevice->GetMaxFramesInFlight();
		const size_t   objectBufSize = static_cast<size_t>(MAX_GPU_CULL_OBJECTS) * sizeof(MdiObjectData);
		const size_t   materialBufSize = static_cast<size_t>(MAX_BINDLESS_MATERIALS) * sizeof(BindlessMaterialData);

		m_mdiObjectBuffers.resize(frameCount);
		m_mdiObjectBufferDirty.assign(frameCount, true);
		m_bindlessMaterialBuffers.resize(frameCount);
		m_syncedBindlessMaterialVersion.assign(frameCount, UINT64_MAX);
		m_syncedBindlessMaterialCount.assign(frameCount, 0u);
		m_syncedBindlessMaterialEpoch.assign(frameCount, UINT64_MAX);
		m_bindlessDescriptorSets.resize(frameCount);
		m_syncedBindlessTextureCount.assign(frameCount, 0u);
		m_syncedBindlessTextureVersion.assign(frameCount, UINT64_MAX);
		m_syncedBindlessTextureEpoch.assign(frameCount, UINT64_MAX);

		for (uint32_t i = 0u; i < frameCount; ++i)
		{
			m_mdiObjectBuffers[i] = m_renderingDevice->CreateStorageBuffer(objectBufSize);
			m_bindlessMaterialBuffers[i] = m_renderingDevice->CreateStorageBuffer(materialBufSize);
			m_bindlessDescriptorSets[i] = m_renderingDevice->CreateBindlessDescriptorSet("BindlessScene");
			m_renderingDevice->UpdateDescriptorStorageBuffer(m_bindlessDescriptorSets[i], 0, m_mdiObjectBuffers[i], objectBufSize);
			m_renderingDevice->UpdateDescriptorStorageBuffer(m_bindlessDescriptorSets[i], 1, m_bindlessMaterialBuffers[i], materialBufSize);
		}

		Logger::Log<SUCCESS>(
			"Bindless MDI resources: ok (frames: {}, max textures: {}, max materials: {})",
			frameCount,
			m_renderingDevice->GetMaxBindlessTextures(),
			MAX_BINDLESS_MATERIALS);
	}

	void Renderer::DestroyBindlessResources()
	{
		for (Handle& h : m_bindlessDescriptorSets)
		{
			if (h.IsValid())
				m_renderingDevice->DestroyDescriptorSet(h);
		}
		for (Handle& h : m_bindlessMaterialBuffers)
		{
			if (h.IsValid())
				m_renderingDevice->DestroyBuffer(h);
		}
		for (Handle& h : m_mdiObjectBuffers)
		{
			if (h.IsValid())
				m_renderingDevice->DestroyBuffer(h);
		}
		m_bindlessDescriptorSets.clear();
		m_bindlessMaterialBuffers.clear();
		m_mdiObjectBuffers.clear();
		m_mdiObjectBufferDirty.clear();
		m_syncedBindlessMaterialVersion.clear();
		m_syncedBindlessMaterialCount.clear();
		m_syncedBindlessMaterialEpoch.clear();
		m_syncedBindlessTextureCount.clear();
		m_syncedBindlessTextureVersion.clear();
		m_syncedBindlessTextureEpoch.clear();
	}

	void Renderer::SyncBindlessResources(const uint32_t frameIndex)
	{
		if (!m_mdiSupported || frameIndex >= m_bindlessDescriptorSets.size() || !m_bindlessDescriptorSets[frameIndex].IsValid())
			return;

		const uint64_t currentEpoch = m_resourceManager->GetBindlessEpoch();

		// Sync newly registered bindless textures for the CURRENT frame slot only
		// (never mutate descriptor sets that may be referenced by in-flight CBs).
		const uint64_t texVersion = m_resourceManager->GetBindlessTextureVersion();
		if (currentEpoch != m_syncedBindlessTextureEpoch[frameIndex] || texVersion != m_syncedBindlessTextureVersion[frameIndex])
		{
			if (currentEpoch != m_syncedBindlessTextureEpoch[frameIndex])
			{
				m_syncedBindlessTextureCount[frameIndex] = 0u;
				m_syncedBindlessTextureEpoch[frameIndex] = currentEpoch;
			}

			m_resourceManager->CopyBindlessTextures(m_bindlessTextureScratch);
			const uint32_t maxBindlessTex = std::min(MAX_BINDLESS_TEXTURES, m_renderingDevice->GetMaxBindlessTextures());
			const uint32_t texCount = static_cast<uint32_t>(std::min<size_t>(m_bindlessTextureScratch.size(), maxBindlessTex));

			if (texCount > m_syncedBindlessTextureCount[frameIndex])
			{
				const uint32_t start = m_syncedBindlessTextureCount[frameIndex];
				m_bindlessTexturePairsScratch.clear();
				m_bindlessTexturePairsScratch.reserve(texCount - start);
				for (uint32_t i = start; i < texCount; ++i)
					m_bindlessTexturePairsScratch.emplace_back(m_bindlessTextureScratch[i].textureHandle, m_bindlessTextureScratch[i].samplerHandle);

				m_renderingDevice->UpdateDescriptorCombinedImageArray(
					m_bindlessDescriptorSets[frameIndex],
					2u,
					start,
					m_bindlessTexturePairsScratch);
				m_syncedBindlessTextureCount[frameIndex] = texCount;
			}
			m_syncedBindlessTextureVersion[frameIndex] = texVersion;
		}

		// Sync bindless material SSBO delta for the current frame slot.
		const uint64_t matVersion = m_resourceManager->GetBindlessMaterialVersion();
		if (currentEpoch != m_syncedBindlessMaterialEpoch[frameIndex] || matVersion != m_syncedBindlessMaterialVersion[frameIndex])
		{
			if (currentEpoch != m_syncedBindlessMaterialEpoch[frameIndex])
			{
				m_syncedBindlessMaterialCount[frameIndex] = 0u;
				m_syncedBindlessMaterialEpoch[frameIndex] = currentEpoch;
			}

			m_resourceManager->CopyBindlessMaterials(m_bindlessMaterialScratch);
			const uint32_t matCount = static_cast<uint32_t>(std::min<size_t>(m_bindlessMaterialScratch.size(), MAX_BINDLESS_MATERIALS));
			const uint32_t prevCount = m_syncedBindlessMaterialCount[frameIndex];
			if (matCount > prevCount)
			{
				const size_t byteOffset = static_cast<size_t>(prevCount) * sizeof(BindlessMaterialData);
				const size_t deltaBytes = static_cast<size_t>(matCount - prevCount) * sizeof(BindlessMaterialData);
				if (void* mapped = m_renderingDevice->GetBufferData(m_bindlessMaterialBuffers[frameIndex]))
				{
					auto* dst = static_cast<std::byte*>(mapped) + byteOffset;
					std::memcpy(dst, m_bindlessMaterialScratch.data() + prevCount, deltaBytes);
					m_renderingDevice->FlushBuffer(m_bindlessMaterialBuffers[frameIndex], byteOffset, deltaBytes);
				}
				m_syncedBindlessMaterialCount[frameIndex] = matCount;
			}
			m_syncedBindlessMaterialVersion[frameIndex] = matVersion;
		}

		// Sync per-object MDI SSBO (model, prevModel, materialIndex) for the current frame slot.
		if (m_renderSystem->ConsumeMdiObjectsDirty())
			std::fill(m_mdiObjectBufferDirty.begin(), m_mdiObjectBufferDirty.end(), true);

		const auto& mdiObjects = m_renderSystem->GetMdiObjects();
		if (!mdiObjects.empty() && m_mdiObjectBufferDirty[frameIndex])
		{
			const size_t uploadCount = std::min<size_t>(mdiObjects.size(), MAX_GPU_CULL_OBJECTS);
			const size_t uploadBytes = uploadCount * sizeof(MdiObjectData);
			m_renderingDevice->CopyDataToBuffer(m_mdiObjectBuffers[frameIndex], mdiObjects.data(), uploadBytes);
			m_renderingDevice->FlushBuffer(m_mdiObjectBuffers[frameIndex], 0, uploadBytes);
			m_mdiObjectBufferDirty[frameIndex] = false;
		}
	}

	void Renderer::CreateGrassGpuResources()
	{
		DestroyGrassGpuResources();

		const uint32_t frameCount = m_renderingDevice->GetMaxFramesInFlight();

		// 1. Pregenerated reusable patch (Fan et al. §3.1, Morton-sorted, device-local).
		const uint32_t					   grassPatchSeed = DeriveSeed(RenderSettings::Get().masterSeed, RandomDomain::ProceduralGeneration, 3u);
		const std::vector<GrassPatchBlade> patch = GrassSystem::GeneratePregeneratedPatch(GRASS_PATCH_BLADE_COUNT, grassPatchSeed);
		const size_t					   patchBytes = patch.size() * sizeof(GrassPatchBlade);
		m_grassPatchBuffer = m_renderingDevice->CreateDeviceStorageBuffer(patchBytes);
		m_renderingDevice->StageDataToBuffer(m_grassPatchBuffer, patch.data(), patchBytes);

		// 2. Ping-pong persistent per-blade simulation state buffers (H1, device-local).
		const size_t simBytes = static_cast<size_t>(GRASS_TOTAL_SIM_BLADES) * sizeof(GrassBladeSimState);
		m_grassSimStateBuffers[0] = m_renderingDevice->CreateDeviceStorageBuffer(simBytes);
		m_grassSimStateBuffers[1] = m_renderingDevice->CreateDeviceStorageBuffer(simBytes);
		m_grassSimPingPong = 0u;

		// 3. Blade template vertex/index buffers (7 verts / 15 indices with central spine),
		// routed through ResourceManager so it shares the uber vertex/index buffers.
		// Reuse an existing mesh id across re-init cycles to avoid leaking bump space.
		const MeshResourceCache* bladeCache = nullptr;
		if (m_grassBladeMeshId != InvalidResourceId)
		{
			const auto readView = m_resourceManager->AcquireReadView();
			bladeCache = readView.FindMesh(m_grassBladeMeshId);
		}
		if (!bladeCache)
		{
			const MeshData bladeMesh = GrassSystem::GenerateBladeTemplateMesh();
			m_grassBladeMeshId = m_resourceManager->CreateMesh(bladeMesh);
			bladeCache = m_resourceManager->GetMeshData(m_grassBladeMeshId);
		}
		if (!bladeCache)
			throw std::runtime_error("Failed to create or retrieve grass blade template mesh");
		m_grassBladeVertexBuffer = bladeCache->vertexBuffer;
		m_grassBladeIndexBuffer = bladeCache->indexBuffer;
		m_grassBladeIndexCount = bladeCache->indexCount;
		m_grassBladeFirstIndex = bladeCache->firstIndex;
		m_grassBladeVertexOffset = bladeCache->vertexOffset;

		// Default fallback texture bound to heightfield/density/Hi-Z slots until terrain finishes loading.
		Handle fallbackTex{};
		if (const TextureResourceCache* def = m_resourceManager->GetTextureData(m_resourceManager->GetDefaultTexture()))
			fallbackTex = def->textureHandle;

		const size_t visibleBytes = static_cast<size_t>(GRASS_MAX_VISIBLE_BLADES) * sizeof(GrassVisibleBlade);

		m_grassUniformBuffers.resize(frameCount);
		m_grassVisibleBladeBuffers.resize(frameCount);
		m_grassIndirectBuffers.resize(frameCount);
		m_grassStatsBuffers.resize(frameCount);
		m_grassComputeDescriptorSets[0].resize(frameCount);
		m_grassComputeDescriptorSets[1].resize(frameCount);
		m_grassRenderDescriptorSets.resize(frameCount);

		for (uint32_t i = 0u; i < frameCount; ++i)
		{
			m_grassUniformBuffers[i] = m_renderingDevice->CreateUniformBuffer(sizeof(GrassUniformData));
			m_grassVisibleBladeBuffers[i] = m_renderingDevice->CreateDeviceStorageBuffer(visibleBytes);
			m_grassIndirectBuffers[i] = m_renderingDevice->CreateIndirectBuffer(sizeof(DrawIndexedIndirectCommand));
			m_grassStatsBuffers[i] = m_renderingDevice->CreateReadbackBuffer(sizeof(GrassCullStats));

			// Initialize indirect command header via staging buffer (buffer is GpuOnly).
			DrawIndexedIndirectCommand initCmd{};
			initCmd.indexCount = m_grassBladeIndexCount;
			initCmd.instanceCount = 0u;
			initCmd.firstIndex = m_grassBladeFirstIndex;
			initCmd.vertexOffset = m_grassBladeVertexOffset;
			initCmd.firstInstance = 0u;
			m_renderingDevice->StageDataToBuffer(m_grassIndirectBuffers[i], &initCmd, sizeof(initCmd));

			if (void* ptr = m_renderingDevice->GetBufferData(m_grassStatsBuffers[i]))
				std::memset(ptr, 0, sizeof(GrassCullStats));

			for (uint32_t p = 0u; p < 2u; ++p)
			{
				const Handle readSimBuf = m_grassSimStateBuffers[p];
				const Handle writeSimBuf = m_grassSimStateBuffers[1u - p];
				const Handle ds = m_renderingDevice->CreateDescriptorSet("Grass::Compute");
				m_renderingDevice->UpdateDescriptorUniformBuffer(ds, 0, m_grassUniformBuffers[i], sizeof(GrassUniformData));
				m_renderingDevice->UpdateDescriptorStorageBuffer(ds, 1, m_grassPatchBuffer, patchBytes);
				m_renderingDevice->UpdateDescriptorStorageBuffer(ds, 2, readSimBuf, simBytes);
				m_renderingDevice->UpdateDescriptorStorageBuffer(ds, 3, m_grassVisibleBladeBuffers[i], visibleBytes);
				m_renderingDevice->UpdateDescriptorStorageBuffer(ds, 4, m_grassIndirectBuffers[i], sizeof(DrawIndexedIndirectCommand));
				if (fallbackTex.IsValid())
				{
					m_renderingDevice->UpdateDescriptorCombinedImage(ds, 5, fallbackTex, m_linearClampSampler);
					m_renderingDevice->UpdateDescriptorCombinedImage(ds, 6, fallbackTex, m_linearClampSampler);
					m_renderingDevice->UpdateDescriptorCombinedImage(ds, 7, fallbackTex, m_computeNearestSampler);
				}
				m_renderingDevice->UpdateDescriptorStorageBuffer(ds, 8, m_grassStatsBuffers[i], sizeof(GrassCullStats));
				m_renderingDevice->UpdateDescriptorStorageBuffer(ds, 9, writeSimBuf, simBytes);
				m_grassComputeDescriptorSets[p][i] = ds;
			}

			m_grassRenderDescriptorSets[i] = m_renderingDevice->CreateDescriptorSet("Grass::Render");
			m_renderingDevice->UpdateDescriptorStorageBuffer(m_grassRenderDescriptorSets[i], 0, m_grassVisibleBladeBuffers[i], visibleBytes);
		}

		m_grassBoundHeightfieldTexId = InvalidResourceId;
		m_grassBoundDensityMapTexId = InvalidResourceId;
		m_grassHasPrevCamera = false;
		m_grassSimNeedsReset = true;
		m_grassGpuReady = true;
		Logger::Log<SUCCESS>("GPU grass resources: ok (patch: {}, active tiles: {}, candidate blades: {})",
			GRASS_PATCH_BLADE_COUNT, GRASS_TILE_COUNT, GRASS_TOTAL_SIM_BLADES);
	}

	void Renderer::DestroyGrassGpuResources()
	{
		m_grassGpuReady = false;
		m_grassBoundHeightfieldTexId = InvalidResourceId;
		m_grassBoundDensityMapTexId = InvalidResourceId;
		m_grassHasPrevCamera = false;

		for (uint32_t p = 0u; p < 2u; ++p)
		{
			for (Handle& h : m_grassComputeDescriptorSets[p])
			{
				if (h.IsValid())
					m_renderingDevice->DestroyDescriptorSet(h);
			}
			m_grassComputeDescriptorSets[p].clear();
		}
		for (Handle& h : m_grassRenderDescriptorSets)
		{
			if (h.IsValid())
				m_renderingDevice->DestroyDescriptorSet(h);
		}
		for (Handle& h : m_grassUniformBuffers)
		{
			if (h.IsValid())
				m_renderingDevice->DestroyBuffer(h);
		}
		for (Handle& h : m_grassVisibleBladeBuffers)
		{
			if (h.IsValid())
				m_renderingDevice->DestroyBuffer(h);
		}
		for (Handle& h : m_grassIndirectBuffers)
		{
			if (h.IsValid())
				m_renderingDevice->DestroyBuffer(h);
		}
		for (Handle& h : m_grassStatsBuffers)
		{
			if (h.IsValid())
				m_renderingDevice->DestroyBuffer(h);
		}

		m_grassRenderDescriptorSets.clear();
		m_grassUniformBuffers.clear();
		m_grassVisibleBladeBuffers.clear();
		m_grassIndirectBuffers.clear();
		m_grassStatsBuffers.clear();

		if (m_grassPatchBuffer.IsValid())
		{
			m_renderingDevice->DestroyBuffer(m_grassPatchBuffer);
			m_grassPatchBuffer = {};
		}
		for (Handle& h : m_grassSimStateBuffers)
		{
			if (h.IsValid())
			{
				m_renderingDevice->DestroyBuffer(h);
				h = {};
			}
		}
		// Blade VB/IB are owned by ResourceManager (may live in uber buffers).
		// Keep m_grassBladeMeshId so re-initializing grass reuses the allocation.
		m_grassBladeVertexBuffer = {};
		m_grassBladeIndexBuffer = {};
		m_grassBladeIndexCount = 0u;
		m_grassBladeFirstIndex = 0u;
		m_grassBladeVertexOffset = 0;
	}
}
