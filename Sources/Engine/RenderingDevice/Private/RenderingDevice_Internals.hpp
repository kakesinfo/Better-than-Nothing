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

#include "DeletionQueue.hpp"
#include "DescriptorAllocator.hpp"
#include "StagingBuffer.hpp"

#include <RenderingApi/Core/Allocator.hpp>
#include <RenderingApi/Core/CommandBuffer.hpp>
#include <RenderingApi/Core/CommandPool.hpp>
#include <RenderingApi/Core/DescriptorPool.hpp>
#include <RenderingApi/Core/DescriptorSetLayout.hpp>
#include <RenderingApi/Core/Device.hpp>
#include <RenderingApi/Core/Fence.hpp>
#include <RenderingApi/Core/Instance.hpp>
#include <RenderingApi/Core/PipelineLayout.hpp>
#include <RenderingApi/Core/Queue.hpp>
#include <RenderingApi/Core/Semaphore.hpp>
#include <RenderingApi/Core/Surface.hpp>
#include <RenderingApi/Core/SwapChain.hpp>
#include <RenderingApi/Resources/AccelerationStructure.hpp>
#include <RenderingApi/Resources/Buffer.hpp>
#include <RenderingApi/Resources/DescriptorSet.hpp>
#include <RenderingApi/Resources/Pipeline.hpp>
#include <RenderingApi/Resources/Sampler.hpp>
#include <RenderingApi/Resources/Shader.hpp>
#include <RenderingApi/Resources/Texture.hpp>
#include <RenderingDevice/DescriptorSetUpdateRequest.hpp>
#include <RenderingDevice/HandleRegistry.hpp>
#include <RenderingDevice/SamplerDescription.hpp>
#include <RenderingDevice/UberBufferAllocator.hpp>
#include <atomic>
#include <functional>
#include <mutex>
#include <string>
#include <string_view>
#include <vector>

namespace BetterThanNothing
{
	struct TransparentStringHash
	{
		using is_transparent = void;

		size_t operator()(const std::string_view sv) const noexcept
		{
			return std::hash<std::string_view>{}(sv);
		}
		size_t operator()(const std::string& s) const noexcept
		{
			return std::hash<std::string_view>{}(s);
		}
		size_t operator()(const char* s) const noexcept
		{
			return std::hash<std::string_view>{}(s);
		}
	};

	struct UploadSlice
	{
		std::unique_ptr<StagingBuffer>				 stagingBuffer;
		std::unique_ptr<RenderingApi::CommandBuffer> commandBuffer;
		std::unique_ptr<RenderingApi::Fence>		 fence;
		bool										 inFlight = false;
		bool										 recording = false;
	};

	struct UberVertexPool
	{
		uint32_t			stride = 0u;
		UberBufferAllocator allocator;
		std::vector<Handle> chunks;
	};

	struct RenderingDeviceInternals
	{
		static constexpr uint32_t kUploadRingSliceCount = 2;
		static constexpr uint64_t kUploadRingSliceSizeBytes = 32ull * 1024ull * 1024ull; // 32 MiB/slice = 64 MiB total
		static constexpr uint64_t kDefaultUberVertexChunkBytes = 64ull * 1024ull * 1024ull;
		static constexpr uint32_t kDefaultUberIndexChunkIndices = static_cast<uint32_t>((32u * 1024u * 1024u) / sizeof(uint32_t));

		std::unique_ptr<RenderingApi::Instance>		   instance;
		std::unique_ptr<RenderingApi::Surface>		   surface;
		std::unique_ptr<RenderingApi::Device>		   device;
		std::unique_ptr<RenderingApi::Queue>		   graphicsQueue;
		std::unique_ptr<RenderingApi::Queue>		   presentQueue;
		std::unique_ptr<RenderingApi::Allocator>	   allocator;
		std::unique_ptr<RenderingApi::CommandPool>	   commandPool;
		std::unique_ptr<RenderingApi::CommandPool>	   uploadCommandPool;
		std::unique_ptr<RenderingApi::SwapChain>	   swapChain;
		std::unique_ptr<DescriptorAllocator>		   descriptorAllocator;
		std::unique_ptr<RenderingApi::DescriptorPool>  bindlessDescriptorPool;
		mutable std::mutex							   queueSubmitMutex;
		mutable std::mutex							   deletionQueueMutex;
		mutable std::mutex							   descriptorsUpdateMutex;
		std::atomic<VkFormat>						   cachedSwapChainFormat{VK_FORMAT_UNDEFINED};
		std::atomic<uint32_t>						   cachedSwapChainWidth{0};
		std::atomic<uint32_t>						   cachedSwapChainHeight{0};

		std::vector<std::unique_ptr<RenderingApi::CommandBuffer>> commandBuffers;
		std::vector<std::unique_ptr<RenderingApi::Semaphore>>	  imageAvailableSemaphores;
		std::vector<std::unique_ptr<RenderingApi::Fence>>		  inFlightFences;
		std::vector<DeletionQueue>								  frameDeletionQueues;
		std::vector<VkImageLayout>								  swapChainImageLayouts;

		std::unordered_map<std::string, std::unique_ptr<RenderingApi::DescriptorSetLayout>>		 descriptorLayouts;
		std::vector<std::unique_ptr<RenderingApi::PipelineLayout>>								 pipelineLayoutStorage;
		std::unordered_map<std::string, uint32_t, TransparentStringHash, std::equal_to<>>		 pipelineLayoutLUT;

		std::vector<UploadSlice> uploadSlices;
		uint32_t				 activeUploadSlice = 0;
		uint32_t				 uploadBatchDepth = 0;
		bool					 shuttingDown = false;

		mutable std::mutex			uberGeometryMutex;
		std::vector<UberVertexPool> uberVertexPools;
		UberBufferAllocator			uberIndexAllocator{sizeof(uint32_t), kDefaultUberIndexChunkIndices};
		std::vector<Handle>			uberIndexChunks;
		uint32_t					standaloneMeshCount = 0u;
		double						meshBufferCreateMs = 0.0;
		bool						enableUberGeometryBuffers = true;

		HandleRegistry<RenderingApi::Buffer, HandleType::Buffer>			   buffers;
		HandleRegistry<RenderingApi::Texture, HandleType::Texture>			   textures;
		HandleRegistry<RenderingApi::Sampler, HandleType::Sampler>			   samplers;
		HandleRegistry<RenderingApi::DescriptorSet, HandleType::DescriptorSet> descriptors;
		HandleRegistry<RenderingApi::Shader, HandleType::Shader>			   shaders;
		HandleRegistry<RenderingApi::Pipeline, HandleType::Pipeline>						   pipelines;
		HandleRegistry<RenderingApi::AccelerationStructure, HandleType::AccelerationStructure> accelerationStructures;

		std::unordered_map<SamplerDescription, Handle, SamplerDescriptionHash, SamplerDescriptionEqual> samplersLUT;
		std::vector<DescriptorSetUpdateRequest>															descriptorsUpdateRequests;
		std::vector<VkWriteDescriptorSet>																descriptorsWrites;

		VkPipelineCache		 pipelineCache = VK_NULL_HANDLE;
		std::string			 pipelineCacheKeyName;
		std::vector<uint8_t> initialPipelineCacheData;
	};
}
