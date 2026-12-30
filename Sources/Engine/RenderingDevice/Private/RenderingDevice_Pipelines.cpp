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

#include "RenderingDevice/Handle.hpp"
#include "RenderingDevice/PipelineDescription.hpp"
#include "RenderingDevice/RenderingDevice.hpp"
#include "RenderingDevice_FormatUtils.hpp"
#include "RenderingDevice_Internals.hpp"

#include <Common/CacheManager.hpp>
#include <Common/JobSystem.hpp>
#include <Common/Logger.hpp>
#include <algorithm>
#include <exception>
#include <vector>

namespace BetterThanNothing
{
	static VkShaderStageFlagBits Internal_GetShaderStage(const EShaderType type)
	{
		switch (type)
		{
			case EShaderType::Vertex:
				return VK_SHADER_STAGE_VERTEX_BIT;
			case EShaderType::TessellationControl:
				return VK_SHADER_STAGE_TESSELLATION_CONTROL_BIT;
			case EShaderType::TessellationEvaluation:
				return VK_SHADER_STAGE_TESSELLATION_EVALUATION_BIT;
			case EShaderType::Geometry:
				return VK_SHADER_STAGE_GEOMETRY_BIT;
			case EShaderType::Fragment:
				return VK_SHADER_STAGE_FRAGMENT_BIT;
			default:
				throw std::runtime_error("Invalid shader type");
		}
	}

	static VkFormat Internal_GetVulkanFormat(const VertexType& type)
	{
		switch (type)
		{
			case VertexType::Float:
				return VK_FORMAT_R32_SFLOAT;
			case VertexType::Float2:
				return VK_FORMAT_R32G32_SFLOAT;
			case VertexType::Float3:
				return VK_FORMAT_R32G32B32_SFLOAT;
			case VertexType::Float4:
				return VK_FORMAT_R32G32B32A32_SFLOAT;
			default:
				throw std::runtime_error("Invalid vertex type");
		}
	}

	static std::vector<VkVertexInputBindingDescription> Internal_GetVertexBindingDescription(const VertexLayout& layout)
	{
		if (layout.GetAttributes().empty())
			return {};

		VkVertexInputBindingDescription bindingDescription{};
		bindingDescription.binding = 0;
		bindingDescription.stride = layout.GetStride();
		bindingDescription.inputRate = VK_VERTEX_INPUT_RATE_VERTEX;

		return { bindingDescription };
	}

	static std::vector<VkVertexInputAttributeDescription> Internal_GetVertexAttributeDescriptions(const VertexLayout& layout)
	{
		const auto attributes = layout.GetAttributes();

		std::vector<VkVertexInputAttributeDescription> attributeDescriptions;
		attributeDescriptions.reserve(attributes.size());

		for (const auto& attribute : attributes)
		{
			VkVertexInputAttributeDescription vertexAttribute{};
			vertexAttribute.binding = 0;
			vertexAttribute.location = attribute.location;
			vertexAttribute.offset = attribute.offset;
			vertexAttribute.format = Internal_GetVulkanFormat(attribute.type);

			attributeDescriptions.push_back(vertexAttribute);
		}

		return attributeDescriptions;
	}

	static VkCullModeFlags Internal_ToVkCullMode(const CullMode mode)
	{
		switch (mode)
		{
			case CullMode::None:
				return VK_CULL_MODE_NONE;
			case CullMode::Front:
				return VK_CULL_MODE_FRONT_BIT;
			case CullMode::Back:
				return VK_CULL_MODE_BACK_BIT;
		}
		return VK_CULL_MODE_BACK_BIT;
	}

	std::vector<VkFormat> ResolvePipelineColorFormats(const PipelineDescription& desc, const VkFormat fallbackFormat)
	{
		std::vector<VkFormat> colorAttachmentFormats;
		if (!desc.colorFormats.empty())
		{
			colorAttachmentFormats.reserve(desc.colorFormats.size());
			for (const TextureFormat fmt : desc.colorFormats)
				colorAttachmentFormats.push_back(ToVkFormat(fmt, fallbackFormat));
		}
		else
		{
			colorAttachmentFormats.push_back(ToVkFormat(desc.colorFormat, fallbackFormat));
		}
		return colorAttachmentFormats;
	}

	struct PreparedGraphicsPipeline
	{
		std::vector<VkPipelineShaderStageCreateInfo>	   shaderStages;
		std::vector<VkVertexInputBindingDescription>	   vertexBindings;
		std::vector<VkVertexInputAttributeDescription>	   vertexAttributes;
		std::vector<VkFormat>							   colorAttachmentFormats;
		std::vector<VkPipelineColorBlendAttachmentState>   blendAttachments;
		VkPipelineVertexInputStateCreateInfo			   vertexInputInfo{};
		VkPipelineInputAssemblyStateCreateInfo			   inputAssembly{};
		VkPipelineTessellationStateCreateInfo			   tessellationState{};
		VkPipelineDynamicStateCreateInfo				   dynamicState{};
		VkPipelineViewportStateCreateInfo				   viewportState{};
		VkPipelineRasterizationStateCreateInfo			   rasterizer{};
		VkPipelineMultisampleStateCreateInfo			   multisampling{};
		VkPipelineRenderingCreateInfo					   pipelineRenderingInfo{};
		VkPipelineColorBlendStateCreateInfo				   colorBlending{};
		VkPipelineDepthStencilStateCreateInfo			   depthStencil{};
		VkGraphicsPipelineCreateInfo					   createInfo{};
	};

	static const std::array<VkDynamicState, 2> kPipelineDynamicStates = {VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR};

	static void BuildGraphicsPipelineCreateInfo(
		PreparedGraphicsPipeline& out,
		const PipelineDescription& desc,
		const std::span<const VkShaderModule> shaderModules,
		const std::span<const EShaderType> shaderTypes,
		const VkPipelineLayout layout,
		const VkSampleCountFlagBits maxMsaaSamples,
		const VkFormat swapChainFormat,
		const VkFormat deviceDepthFormat
	)
	{
		out.shaderStages.resize(shaderModules.size());
		for (size_t i = 0; i < shaderModules.size(); ++i)
		{
			VkPipelineShaderStageCreateInfo stage{};
			stage.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
			stage.stage = Internal_GetShaderStage(shaderTypes[i]);
			stage.module = shaderModules[i];
			stage.pName = "main";
			out.shaderStages[i] = stage;
		}

		out.vertexBindings = Internal_GetVertexBindingDescription(desc.vertexLayout);
		out.vertexAttributes = Internal_GetVertexAttributeDescriptions(desc.vertexLayout);

		out.vertexInputInfo = {};
		out.vertexInputInfo.sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO;
		out.vertexInputInfo.vertexBindingDescriptionCount = static_cast<uint32_t>(out.vertexBindings.size());
		out.vertexInputInfo.pVertexBindingDescriptions = out.vertexBindings.data();
		out.vertexInputInfo.vertexAttributeDescriptionCount = static_cast<uint32_t>(out.vertexAttributes.size());
		out.vertexInputInfo.pVertexAttributeDescriptions = out.vertexAttributes.data();

		out.inputAssembly = {};
		out.inputAssembly.sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO;
		out.inputAssembly.topology = (desc.topology == PrimitiveTopology::PatchList)
			? VK_PRIMITIVE_TOPOLOGY_PATCH_LIST
			: VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
		out.inputAssembly.primitiveRestartEnable = VK_FALSE;

		out.tessellationState = {};
		out.tessellationState.sType = VK_STRUCTURE_TYPE_PIPELINE_TESSELLATION_STATE_CREATE_INFO;
		out.tessellationState.patchControlPoints = desc.patchControlPoints;

		out.dynamicState = {};
		out.dynamicState.sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO;
		out.dynamicState.dynamicStateCount = static_cast<uint32_t>(kPipelineDynamicStates.size());
		out.dynamicState.pDynamicStates = kPipelineDynamicStates.data();

		out.viewportState = {};
		out.viewportState.sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO;
		out.viewportState.viewportCount = 1;
		out.viewportState.pViewports = nullptr;
		out.viewportState.scissorCount = 1;
		out.viewportState.pScissors = nullptr;

		out.rasterizer = {};
		out.rasterizer.sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO;
		out.rasterizer.depthClampEnable = VK_FALSE;
		out.rasterizer.rasterizerDiscardEnable = VK_FALSE;
		out.rasterizer.polygonMode = desc.wireframe ? VK_POLYGON_MODE_LINE : VK_POLYGON_MODE_FILL;
		out.rasterizer.lineWidth = 1.0f;
		out.rasterizer.cullMode = Internal_ToVkCullMode(desc.cullMode);
		out.rasterizer.frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE;
		out.rasterizer.depthBiasEnable = VK_FALSE;

		out.multisampling = {};
		out.multisampling.sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO;
		out.multisampling.rasterizationSamples = desc.useMsaa ? maxMsaaSamples : VK_SAMPLE_COUNT_1_BIT;
		out.multisampling.sampleShadingEnable = out.multisampling.rasterizationSamples > VK_SAMPLE_COUNT_1_BIT ? VK_TRUE : VK_FALSE;
		out.multisampling.alphaToCoverageEnable = (desc.alphaToCoverage && out.multisampling.rasterizationSamples > VK_SAMPLE_COUNT_1_BIT) ? VK_TRUE : VK_FALSE;
		out.multisampling.minSampleShading = 1.0f;

		out.colorAttachmentFormats = ResolvePipelineColorFormats(desc, swapChainFormat);
		const VkFormat depthAttachmentFormat = desc.depthFormat == TextureFormat::Undefined
			? VK_FORMAT_UNDEFINED
			: ToVkFormat(desc.depthFormat, deviceDepthFormat);

		out.pipelineRenderingInfo = {};
		out.pipelineRenderingInfo.sType = VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO;
		out.pipelineRenderingInfo.colorAttachmentCount = static_cast<uint32_t>(out.colorAttachmentFormats.size());
		out.pipelineRenderingInfo.pColorAttachmentFormats = out.colorAttachmentFormats.data();
		out.pipelineRenderingInfo.depthAttachmentFormat = depthAttachmentFormat;
		out.pipelineRenderingInfo.stencilAttachmentFormat = VK_FORMAT_UNDEFINED;

		VkPipelineColorBlendAttachmentState colorBlendState{};
		colorBlendState.colorWriteMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT | VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT;
		colorBlendState.blendEnable = desc.blendEnable ? VK_TRUE : VK_FALSE;
		colorBlendState.srcColorBlendFactor = VK_BLEND_FACTOR_SRC_ALPHA;
		colorBlendState.dstColorBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
		colorBlendState.colorBlendOp = VK_BLEND_OP_ADD;
		colorBlendState.srcAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
		colorBlendState.dstAlphaBlendFactor = VK_BLEND_FACTOR_ZERO;
		colorBlendState.alphaBlendOp = VK_BLEND_OP_ADD;
		out.blendAttachments.assign(out.colorAttachmentFormats.size(), colorBlendState);

		out.colorBlending = {};
		out.colorBlending.sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO;
		out.colorBlending.logicOpEnable = VK_FALSE;
		out.colorBlending.logicOp = VK_LOGIC_OP_COPY;
		out.colorBlending.attachmentCount = static_cast<uint32_t>(out.blendAttachments.size());
		out.colorBlending.pAttachments = out.blendAttachments.data();

		out.depthStencil = {};
		out.depthStencil.sType = VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO;
		out.depthStencil.depthTestEnable = desc.depthTest ? VK_TRUE : VK_FALSE;
		out.depthStencil.depthWriteEnable = desc.depthWrite ? VK_TRUE : VK_FALSE;
		out.depthStencil.depthCompareOp = VK_COMPARE_OP_LESS;
		out.depthStencil.depthBoundsTestEnable = VK_FALSE;
		out.depthStencil.minDepthBounds = 0.0f;
		out.depthStencil.maxDepthBounds = 1.0f;
		out.depthStencil.stencilTestEnable = VK_FALSE;

		out.createInfo = {};
		out.createInfo.sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO;
		out.createInfo.stageCount = static_cast<uint32_t>(out.shaderStages.size());
		out.createInfo.pStages = out.shaderStages.data();
		out.createInfo.pVertexInputState = &out.vertexInputInfo;
		out.createInfo.pInputAssemblyState = &out.inputAssembly;
		out.createInfo.pTessellationState = (desc.patchControlPoints > 0u) ? &out.tessellationState : nullptr;
		out.createInfo.pViewportState = &out.viewportState;
		out.createInfo.pRasterizationState = &out.rasterizer;
		out.createInfo.pMultisampleState = &out.multisampling;
		out.createInfo.pDepthStencilState = &out.depthStencil;
		out.createInfo.pColorBlendState = &out.colorBlending;
		out.createInfo.pDynamicState = &out.dynamicState;
		out.createInfo.layout = layout;
		out.createInfo.pNext = &out.pipelineRenderingInfo;
		out.createInfo.renderPass = VK_NULL_HANDLE;
		out.createInfo.subpass = 0;
	}

	static bool Internal_CreatePipeline(RenderingApi::Pipeline* dstPipeline, const PipelineDescription& desc, RenderingDeviceInternals* self)
	{
		const auto layoutIt = self->pipelineLayoutLUT.find(desc.layoutName);
		if (layoutIt == self->pipelineLayoutLUT.end())
			return false;

		std::vector<VkShaderModule> modules;
		std::vector<EShaderType>	types;
		modules.reserve(desc.shaders.size());
		types.reserve(desc.shaders.size());
		for (const auto shaderHandle : desc.shaders)
		{
			const auto* shader = self->shaders.Get(shaderHandle);
			modules.push_back(shader->module);
			types.push_back(shader->type);
		}

		PreparedGraphicsPipeline prepared{};
		BuildGraphicsPipelineCreateInfo(
			prepared,
			desc,
			modules,
			types,
			self->pipelineLayoutStorage[layoutIt->second]->Handle(),
			self->device->GetMaxMsaaSamples(),
			self->cachedSwapChainFormat.load(std::memory_order_acquire),
			self->device->FindDepthFormat()
		);

		return vkCreateGraphicsPipelines(self->device->Handle(), self->pipelineCache, 1, &prepared.createInfo, nullptr, &dstPipeline->pipeline) == VK_SUCCESS;
	}

	Handle RenderingDevice::CreatePipeline(const PipelineDescription& desc)
	{
		const auto handle = m_self->pipelines.Allocate();

		if (!Internal_CreatePipeline(m_self->pipelines.Get(handle), desc, m_self.get()))
		{
			m_self->pipelines.Destroy(handle);
			throw std::runtime_error("Failed to create pipeline");
		}

		return handle;
	}

	std::vector<Handle> RenderingDevice::CreatePipelinesBatch(const std::span<const PipelineDescription> descs, JobSystem* jobSystem, JobCounter* progressCounter)
	{
		const size_t count = descs.size();
		if (count == 0)
			return {};

		// Pre-resolve shader modules, layouts, and handles on the calling thread.
		struct ResolvedInputs
		{
			std::vector<VkShaderModule> modules;
			std::vector<EShaderType>	types;
			VkPipelineLayout			layout = VK_NULL_HANDLE;
		};

		std::vector<ResolvedInputs> resolved(count);
		for (size_t i = 0; i < count; ++i)
		{
			const auto layoutIt = m_self->pipelineLayoutLUT.find(descs[i].layoutName);
			if (layoutIt == m_self->pipelineLayoutLUT.end())
				throw std::runtime_error("Pipeline layout does not exist: " + descs[i].layoutName);

			resolved[i].layout = m_self->pipelineLayoutStorage[layoutIt->second]->Handle();
			resolved[i].modules.reserve(descs[i].shaders.size());
			resolved[i].types.reserve(descs[i].shaders.size());
			for (const auto shaderHandle : descs[i].shaders)
			{
				const auto* shader = m_self->shaders.Get(shaderHandle);
				resolved[i].modules.push_back(shader->module);
				resolved[i].types.push_back(shader->type);
			}
		}

		// Allocate pool handles only after every layout and shader validated.
		std::vector<Handle> handles(count);
		for (size_t i = 0; i < count; ++i)
			handles[i] = m_self->pipelines.Allocate();

		const VkDevice				vkDevice = m_self->device->Handle();
		const VkSampleCountFlagBits maxMsaa = m_self->device->GetMaxMsaaSamples();
		const VkFormat				swapFmt = m_self->cachedSwapChainFormat.load(std::memory_order_acquire);
		const VkFormat				depthFmt = m_self->device->FindDepthFormat();

		std::vector<VkPipeline> created(count, VK_NULL_HANDLE);
		std::atomic<bool>		anyFailed{false};
		std::exception_ptr		firstException = nullptr;

		if (jobSystem && jobSystem->GetWorkerCount() > 0 && count >= 4u)
		{
			const size_t numChunks = std::min<size_t>(static_cast<size_t>(jobSystem->GetWorkerCount()) + 1u, count);
			const size_t chunkSize = (count + numChunks - 1u) / numChunks;

			std::vector<VkPipelineCache>	workerCaches(numChunks, VK_NULL_HANDLE);
			std::vector<std::exception_ptr> workerExceptions(numChunks);
			for (size_t c = 0; c < numChunks; ++c)
			{
				VkPipelineCacheCreateInfo cacheInfo{};
				cacheInfo.sType = VK_STRUCTURE_TYPE_PIPELINE_CACHE_CREATE_INFO;
				cacheInfo.initialDataSize = m_self->initialPipelineCacheData.size();
				cacheInfo.pInitialData = m_self->initialPipelineCacheData.empty() ? nullptr : m_self->initialPipelineCacheData.data();
				if (vkCreatePipelineCache(vkDevice, &cacheInfo, nullptr, &workerCaches[c]) != VK_SUCCESS)
					workerCaches[c] = VK_NULL_HANDLE;
			}

			jobSystem->ParallelFor(
				static_cast<uint32_t>(numChunks),
				[&](const uint32_t chunkIdx) {
					try
					{
						const size_t begin = static_cast<size_t>(chunkIdx) * chunkSize;
						if (begin >= count)
							return;
						const size_t end = std::min(begin + chunkSize, count);
						const size_t sliceCount = end - begin;

						std::vector<PreparedGraphicsPipeline>	  prepared(sliceCount);
						std::vector<VkGraphicsPipelineCreateInfo> createInfos(sliceCount);
						for (size_t k = 0; k < sliceCount; ++k)
						{
							const size_t idx = begin + k;
							BuildGraphicsPipelineCreateInfo(prepared[k], descs[idx], resolved[idx].modules, resolved[idx].types, resolved[idx].layout, maxMsaa, swapFmt, depthFmt);
							createInfos[k] = prepared[k].createInfo;
						}

						if (vkCreateGraphicsPipelines(vkDevice, workerCaches[chunkIdx], static_cast<uint32_t>(sliceCount), createInfos.data(), nullptr, created.data() + begin) != VK_SUCCESS)
							anyFailed.store(true, std::memory_order_relaxed);
					}
					catch (...)
					{
						workerExceptions[chunkIdx] = std::current_exception();
						anyFailed.store(true, std::memory_order_relaxed);
					}
					if (progressCounter)
					{
						const size_t begin = static_cast<size_t>(chunkIdx) * chunkSize;
						if (begin < count)
						{
							const size_t sliceCount = std::min(begin + chunkSize, count) - begin;
							for (size_t k = 0; k < sliceCount; ++k)
								progressCounter->Done();
						}
					}
				},
				1u
			);

			for (const auto& ex : workerExceptions)
			{
				if (ex)
				{
					firstException = ex;
					break;
				}
			}

			if (m_self->pipelineCache != VK_NULL_HANDLE)
			{
				std::vector<VkPipelineCache> validCaches;
				validCaches.reserve(workerCaches.size());
				for (VkPipelineCache c : workerCaches)
				{
					if (c != VK_NULL_HANDLE)
						validCaches.push_back(c);
				}
				if (!validCaches.empty())
				{
					const VkResult mergeRes = vkMergePipelineCaches(vkDevice, m_self->pipelineCache, static_cast<uint32_t>(validCaches.size()), validCaches.data());
					if (mergeRes != VK_SUCCESS)
						Logger::Log<WARNING>("vkMergePipelineCaches failed for graphics batch (VkResult={})", static_cast<int>(mergeRes));
				}
			}
			for (VkPipelineCache c : workerCaches)
			{
				if (c != VK_NULL_HANDLE)
					vkDestroyPipelineCache(vkDevice, c, nullptr);
			}
		}
		else
		{
			try
			{
				std::vector<PreparedGraphicsPipeline>	  prepared(count);
				std::vector<VkGraphicsPipelineCreateInfo> createInfos(count);
				for (size_t i = 0; i < count; ++i)
				{
					BuildGraphicsPipelineCreateInfo(prepared[i], descs[i], resolved[i].modules, resolved[i].types, resolved[i].layout, maxMsaa, swapFmt, depthFmt);
					createInfos[i] = prepared[i].createInfo;
				}
				if (vkCreateGraphicsPipelines(vkDevice, m_self->pipelineCache, static_cast<uint32_t>(count), createInfos.data(), nullptr, created.data()) != VK_SUCCESS)
					anyFailed.store(true, std::memory_order_relaxed);
			}
			catch (...)
			{
				firstException = std::current_exception();
				anyFailed.store(true, std::memory_order_relaxed);
			}
			if (progressCounter)
			{
				for (size_t i = 0; i < count; ++i)
					progressCounter->Done();
			}
		}

		bool hasNullPipeline = false;
		for (const VkPipeline p : created)
		{
			if (p == VK_NULL_HANDLE)
			{
				hasNullPipeline = true;
				break;
			}
		}

		if (anyFailed.load(std::memory_order_relaxed) || hasNullPipeline)
		{
			for (size_t i = 0; i < count; ++i)
			{
				if (created[i] != VK_NULL_HANDLE)
					vkDestroyPipeline(vkDevice, created[i], nullptr);
				m_self->pipelines.Destroy(handles[i]);
			}
			if (firstException)
				std::rethrow_exception(firstException);
			throw std::runtime_error("Failed to create graphics pipeline batch");
		}

		for (size_t i = 0; i < count; ++i)
			m_self->pipelines.Get(handles[i])->pipeline = created[i];

		return handles;
	}

	Handle RenderingDevice::CreateComputePipeline(const Handle& computeShader, const std::string_view layoutName)
	{
		const auto layoutIt = m_self->pipelineLayoutLUT.find(layoutName);
		if (layoutIt == m_self->pipelineLayoutLUT.end())
			throw std::runtime_error("Pipeline layout does not exist: " + std::string(layoutName));

		const auto* shader = m_self->shaders.Get(computeShader);

		VkComputePipelineCreateInfo pipelineInfo{};
		pipelineInfo.sType = VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO;
		pipelineInfo.stage.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
		pipelineInfo.stage.stage = VK_SHADER_STAGE_COMPUTE_BIT;
		pipelineInfo.stage.module = shader->module;
		pipelineInfo.stage.pName = "main";
		pipelineInfo.layout = m_self->pipelineLayoutStorage[layoutIt->second]->Handle();

		const Handle handle = m_self->pipelines.Allocate();
		if (vkCreateComputePipelines(m_self->device->Handle(), m_self->pipelineCache, 1, &pipelineInfo, nullptr, &m_self->pipelines.Get(handle)->pipeline) != VK_SUCCESS)
		{
			m_self->pipelines.Destroy(handle);
			throw std::runtime_error("Failed to create compute pipeline");
		}

		return handle;
	}

	std::vector<Handle> RenderingDevice::CreateComputePipelinesBatch(const std::span<const ComputePipelineCreateRequest> requests, JobSystem* jobSystem, JobCounter* progressCounter)
	{
		const size_t count = requests.size();
		if (count == 0)
			return {};

		std::vector<VkComputePipelineCreateInfo> createInfos(count);
		for (size_t i = 0; i < count; ++i)
		{
			const auto layoutIt = m_self->pipelineLayoutLUT.find(requests[i].layoutName);
			if (layoutIt == m_self->pipelineLayoutLUT.end())
				throw std::runtime_error("Pipeline layout does not exist: " + requests[i].layoutName);

			const auto* shader = m_self->shaders.Get(requests[i].computeShader);
			VkComputePipelineCreateInfo info{};
			info.sType = VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO;
			info.stage.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
			info.stage.stage = VK_SHADER_STAGE_COMPUTE_BIT;
			info.stage.module = shader->module;
			info.stage.pName = "main";
			info.layout = m_self->pipelineLayoutStorage[layoutIt->second]->Handle();
			createInfos[i] = info;
		}

		// Allocate pool handles only after every layout and shader validated.
		std::vector<Handle> handles(count);
		for (size_t i = 0; i < count; ++i)
			handles[i] = m_self->pipelines.Allocate();

		const VkDevice			vkDevice = m_self->device->Handle();
		std::vector<VkPipeline> created(count, VK_NULL_HANDLE);
		std::atomic<bool>		anyFailed{false};
		std::exception_ptr		firstException = nullptr;

		if (jobSystem && jobSystem->GetWorkerCount() > 0 && count >= 4u)
		{
			const size_t numChunks = std::min<size_t>(static_cast<size_t>(jobSystem->GetWorkerCount()) + 1u, count);
			const size_t chunkSize = (count + numChunks - 1u) / numChunks;

			std::vector<VkPipelineCache>	workerCaches(numChunks, VK_NULL_HANDLE);
			std::vector<std::exception_ptr> workerExceptions(numChunks);
			for (size_t c = 0; c < numChunks; ++c)
			{
				VkPipelineCacheCreateInfo cacheInfo{};
				cacheInfo.sType = VK_STRUCTURE_TYPE_PIPELINE_CACHE_CREATE_INFO;
				cacheInfo.initialDataSize = m_self->initialPipelineCacheData.size();
				cacheInfo.pInitialData = m_self->initialPipelineCacheData.empty() ? nullptr : m_self->initialPipelineCacheData.data();
				if (vkCreatePipelineCache(vkDevice, &cacheInfo, nullptr, &workerCaches[c]) != VK_SUCCESS)
					workerCaches[c] = VK_NULL_HANDLE;
			}

			jobSystem->ParallelFor(
				static_cast<uint32_t>(numChunks),
				[&](const uint32_t chunkIdx) {
					try
					{
						const size_t begin = static_cast<size_t>(chunkIdx) * chunkSize;
						if (begin >= count)
							return;
						const size_t end = std::min(begin + chunkSize, count);
						const size_t sliceCount = end - begin;
						if (vkCreateComputePipelines(vkDevice, workerCaches[chunkIdx], static_cast<uint32_t>(sliceCount), createInfos.data() + begin, nullptr, created.data() + begin) != VK_SUCCESS)
							anyFailed.store(true, std::memory_order_relaxed);
					}
					catch (...)
					{
						workerExceptions[chunkIdx] = std::current_exception();
						anyFailed.store(true, std::memory_order_relaxed);
					}
					if (progressCounter)
					{
						const size_t begin = static_cast<size_t>(chunkIdx) * chunkSize;
						if (begin < count)
						{
							const size_t sliceCount = std::min(begin + chunkSize, count) - begin;
							for (size_t k = 0; k < sliceCount; ++k)
								progressCounter->Done();
						}
					}
				},
				1u
			);

			for (const auto& ex : workerExceptions)
			{
				if (ex)
				{
					firstException = ex;
					break;
				}
			}

			if (m_self->pipelineCache != VK_NULL_HANDLE)
			{
				std::vector<VkPipelineCache> validCaches;
				validCaches.reserve(workerCaches.size());
				for (VkPipelineCache c : workerCaches)
				{
					if (c != VK_NULL_HANDLE)
						validCaches.push_back(c);
				}
				if (!validCaches.empty())
				{
					const VkResult mergeRes = vkMergePipelineCaches(vkDevice, m_self->pipelineCache, static_cast<uint32_t>(validCaches.size()), validCaches.data());
					if (mergeRes != VK_SUCCESS)
						Logger::Log<WARNING>("vkMergePipelineCaches failed for compute batch (VkResult={})", static_cast<int>(mergeRes));
				}
			}
			for (VkPipelineCache c : workerCaches)
			{
				if (c != VK_NULL_HANDLE)
					vkDestroyPipelineCache(vkDevice, c, nullptr);
			}
		}
		else
		{
			if (vkCreateComputePipelines(vkDevice, m_self->pipelineCache, static_cast<uint32_t>(count), createInfos.data(), nullptr, created.data()) != VK_SUCCESS)
				anyFailed.store(true, std::memory_order_relaxed);
			if (progressCounter)
			{
				for (size_t i = 0; i < count; ++i)
					progressCounter->Done();
			}
		}

		bool hasNullPipeline = false;
		for (const VkPipeline p : created)
		{
			if (p == VK_NULL_HANDLE)
			{
				hasNullPipeline = true;
				break;
			}
		}

		if (anyFailed.load(std::memory_order_relaxed) || hasNullPipeline)
		{
			for (size_t i = 0; i < count; ++i)
			{
				if (created[i] != VK_NULL_HANDLE)
					vkDestroyPipeline(vkDevice, created[i], nullptr);
				m_self->pipelines.Destroy(handles[i]);
			}
			if (firstException)
				std::rethrow_exception(firstException);
			throw std::runtime_error("Failed to create compute pipeline batch");
		}

		for (size_t i = 0; i < count; ++i)
			m_self->pipelines.Get(handles[i])->pipeline = created[i];

		return handles;
	}

	// Note: vkGetPipelineCacheData requires external synchronization on pipelineCache.
	// Only call this when no other thread is creating pipelines with the device cache.
	void RenderingDevice::SavePipelineCache() const
	{
		if (!CacheManager::IsEnabled() || m_self->pipelineCache == VK_NULL_HANDLE || m_self->pipelineCacheKeyName.empty())
			return;

		size_t		   dataSize = 0;
		const VkDevice vkDevice = m_self->device->Handle();
		if (vkGetPipelineCacheData(vkDevice, m_self->pipelineCache, &dataSize, nullptr) != VK_SUCCESS || dataSize == 0)
			return;

		std::vector<uint8_t> data(dataSize);
		if (vkGetPipelineCacheData(vkDevice, m_self->pipelineCache, &dataSize, data.data()) != VK_SUCCESS || dataSize == 0)
			return;

		if (CacheManager::TryWrite("Pipelines", m_self->pipelineCacheKeyName, "bin", data.data(), dataSize))
			Logger::Log<INFO>("Saved VkPipelineCache ({} bytes, key: {})", dataSize, m_self->pipelineCacheKeyName);
	}

	RenderingApi::Pipeline* RenderingDevice::GetPipeline(const Handle& handle)
	{
		if (!m_self->pipelines.Has(handle))
			throw std::runtime_error("Invalid pipeline handle!");

		return m_self->pipelines.Get(handle);
	}

	void RenderingDevice::DestroyPipeline(const Handle& handle)
	{
		if (!m_self->pipelines.Has(handle))
			throw std::runtime_error("Invalid pipeline handle!");

		const RenderingApi::Pipeline* pipeline = m_self->pipelines.Get(handle);
		const VkPipeline			  vkPipeline = pipeline->pipeline;
		m_self->pipelines.Destroy(handle);

		RenderingApi::Device* device = m_self->device.get();
		Internal_EnqueueDeletion([device, vkPipeline]() {
			if (vkPipeline != VK_NULL_HANDLE)
				vkDestroyPipeline(device->Handle(), vkPipeline, nullptr);
		});
	}
}
