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

#include "DescriptorSetUpdateRequest.hpp"
#include "Handle.hpp"
#include "HandleRegistry.hpp"
#include "RenderPassDescription.hpp"
#include "SamplerDescription.hpp"
#include "TextureDescription.hpp"
#include "Types.hpp"
#include "UberBufferAllocator.hpp"

#include <Common/EBufferingMode.hpp>
#include <atomic>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>

namespace BetterThanNothing
{
	struct ShaderDescription;
	struct RenderingDeviceInternals;
	class DrawStreamView;

	class Platform;
	class JobSystem;
	class JobCounter;

	namespace RenderingApi
	{
		class Instance;
		class Surface;
		class Device;
		class Queue;
		class Allocator;
		class SwapChain;
		class CommandPool;
		class CommandBuffer;
		class DescriptorPool;
		class DescriptorSetLayout;
		struct Buffer;
		struct Sampler;
		struct Texture;
		struct DescriptorSet;
		struct Pipeline;
		struct AccelerationStructure;
		class PipelineLayout;
	}

	class StagingBuffer;
	struct BufferDescription;
	struct TextureFromDataDescription;
	struct TextureCreateInfo;
	struct PipelineDescription;
	class PipelineLayoutBlueprint;

	struct RenderingDeviceCreateInfo
	{
		Platform*	   platform;
		EBufferingMode bufferingMode = EBufferingMode::Double;
		bool		   enableValidation = true;
	};

	struct TextureBindingUpdate
	{
		uint32_t binding = 0;
		Handle	 textureHandle{};
		Handle	 samplerHandle{};
	};

	struct TlasInstanceDesc
	{
		float	 transform[12] = {
			1.0f, 0.0f, 0.0f, 0.0f,
			0.0f, 1.0f, 0.0f, 0.0f,
			0.0f, 0.0f, 1.0f, 0.0f
		};
		Handle	 blasHandle{};
		uint32_t instanceCustomIndex = 0;
		uint8_t	 mask = 0xFF;
	};

	struct ComputePipelineCreateRequest
	{
		Handle		computeShader{};
		std::string layoutName;
	};

	struct BlasBuildRequest
	{
		Handle	 vertexBuffer{};
		uint32_t vertexCount = 0;
		uint32_t vertexStride = 0;
		Handle	 indexBuffer{};
		uint32_t indexCount = 0;
		uint64_t vertexByteOffset = 0;
		uint64_t indexByteOffset = 0;
	};

	struct GeometryBufferAllocation
	{
		Handle	 vertexBuffer{};
		uint32_t vertexCount = 0u;
		int32_t	 vertexOffset = 0;
		uint64_t vertexByteOffset = 0u;
		Handle	 indexBuffer{};
		uint32_t indexCount = 0u;
		uint32_t firstIndex = 0u;
		uint64_t indexByteOffset = 0u;
		bool	 usesUberBuffer = false;
	};

	struct UberGeometryStats
	{
		UberBufferAllocator::Stats vertex{};
		UberBufferAllocator::Stats index{};
		uint32_t				   standaloneMeshCount = 0u;
		double					   totalBufferCreateMs = 0.0;
	};

	class RenderingDevice
	{
	public:
		explicit RenderingDevice(const RenderingDeviceCreateInfo& createInfo);
		~RenderingDevice();

		RenderingDevice(const RenderingDevice&) = delete;
		RenderingDevice& operator=(const RenderingDevice&) = delete;
		RenderingDevice(RenderingDevice&&) = delete;
		RenderingDevice& operator=(RenderingDevice&&) = delete;

		[[nodiscard]] static std::unique_ptr<RenderingDevice> Create(const RenderingDeviceCreateInfo& createInfo);

		// Layouts
		void CreateDescriptorSetLayout(const std::string& name, DescriptorType type, ShaderStageFlags stageFlags);
		void CreateDescriptorSetLayout(const std::string& name, std::span<const DescriptorBindingDesc> bindings);
		[[nodiscard]] RenderingApi::DescriptorSetLayout* GetDescriptorSetLayout(const std::string& name) const;

		void CreatePipelineLayout(const std::string& name, const std::function<void(PipelineLayoutBlueprint*)>& callback);
		[[nodiscard]] RenderingApi::PipelineLayout* GetPipelineLayout(std::string_view name) const;
		[[nodiscard]] RenderingApi::PipelineLayout* GetPipelineLayout(const Handle& handle) const;
		[[nodiscard]] Handle						GetPipelineLayoutHandle(std::string_view name) const;

		// Upload batching (batches multiple buffer/texture uploads into minimal GPU submissions)
		void BeginUploadBatch();
		void EndUploadBatch();

		class UploadBatchScope
		{
		public:
			explicit UploadBatchScope(RenderingDevice* device) : m_device(device)
			{
				if (m_device)
					m_device->BeginUploadBatch();
			}
			~UploadBatchScope()
			{
				if (m_device)
					m_device->EndUploadBatch();
			}
			UploadBatchScope(const UploadBatchScope&) = delete;
			UploadBatchScope& operator=(const UploadBatchScope&) = delete;

		private:
			RenderingDevice* m_device = nullptr;
		};

		// Samplers
		Handle				   GetOrCreateTextureSampler(const SamplerDescription& desc);
		void				   DestroyTextureSampler(const Handle& handle);
		RenderingApi::Sampler* GetSampler(const Handle& handle);

		// Buffers
		Handle				  CreateBuffer(const BufferDescription& desc);
		Handle				  CreateUniformBuffer(size_t size);
		Handle				  CreateStorageBuffer(size_t size);
		Handle				  CreateDeviceStorageBuffer(size_t size);
		Handle				  CreateIndirectBuffer(size_t size);
		Handle				  CreateReadbackBuffer(size_t size);
		Handle				  CreateEmptyVertexBuffer(size_t size);
		Handle				  CreateEmptyIndexBuffer(size_t size);
		Handle				  CreateVertexBuffer(const void* data, size_t size);
		Handle				  CreateIndexBuffer(const void* data, size_t size);
		// Allocates vertex/index storage in the uber pools (or standalone buffers when
		// --no-uber-buffers is set). Thread-safe via internal mutex, but callers must
		// invoke in a deterministic order for same-seed repeatability.
		GeometryBufferAllocation AllocateGeometryBuffers(const void* vertexData, uint32_t vertexCount, uint32_t vertexStride, const uint32_t* indexData, uint32_t indexCount);
		void				  DestroyGeometryBuffers(const GeometryBufferAllocation& allocation);
		void				  ResetUberGeometryBuffers();
		[[nodiscard]] UberGeometryStats GetUberGeometryStats() const;
		bool				  StageDataToBuffer(const Handle& dstBufferHandle, const void* data, size_t size, uint64_t dstBaseOffset = 0);
		bool				  CopyDataToBuffer(const Handle& dstBufferHandle, const void* data, size_t size);
		bool				  FlushBuffer(const Handle& bufferHandle, size_t offset, size_t size);
		bool				  InvalidateBuffer(const Handle& bufferHandle, size_t offset, size_t size);
		void				  DestroyBuffer(const Handle& handle);
		RenderingApi::Buffer* GetBuffer(const Handle& handle);
		void*				  GetBufferData(const Handle& handle);

	private:
		bool Internal_CreateTextureImage(const TextureImageDescription& desc);
		bool Internal_CreateTextureImageView(const TextureImageViewDescription& desc);
		void Internal_UploadTextureAndGenerateMipmaps(const CopyDataToTextureImageDescription& desc, bool generateMipmaps);
		void Internal_BeginActiveUploadSlice();
		void Internal_SubmitActiveUploadSlice();
		void Internal_WaitAllUploadSlices();
		[[nodiscard]] bool Internal_HasPendingUploads() const;
		void Internal_EnsureUploadBuffer(uint64_t requiredStagingBytes, uint64_t alignment = 4);
		void Internal_FlushUploadBuffer();
		void Internal_SyncCachedSwapChainState();
		void Internal_EnqueueDeletion(std::function<void()>&& deletor);

	public:
		void FlushPendingUploads();
		// Textures & Render Targets
		Handle				   CreateTexture(const TextureCreateInfo& desc);
		Handle				   CreateTextureFromData(const TextureFromDataDescription& desc);
		Handle				   CreateColorAttachment(uint32_t width, uint32_t height, bool useMsaa = true);
		Handle				   CreateDepthAttachment(uint32_t width, uint32_t height, bool useMsaa = true);
		void				   DestroyTexture(const Handle& handle);
		RenderingApi::Texture* GetTexture(const Handle& handle);

	private:
		bool Internal_CreateDescriptorSet(std::string_view layoutType, RenderingApi::DescriptorSet* newDescriptorSet) const;

	public:
		// Descriptor Sets
		[[nodiscard]] Handle		 CreateDescriptorSet(std::string_view layoutType);
		[[nodiscard]] Handle		 CreateBindlessDescriptorSet(std::string_view layoutType);
		[[nodiscard]] Handle		 CreateUniformBufferDescriptorSet(const Handle& uniformBufferHandle, size_t size, std::string_view layoutType);
		[[nodiscard]] Handle		 CreateDynamicUniformBufferDescriptorSet(const Handle& uniformBufferHandle, size_t range, std::string_view layoutType);
		[[nodiscard]] Handle		 CreateStorageBufferDescriptorSet(const Handle& storageBufferHandle, size_t size, std::string_view layoutType);
		[[nodiscard]] Handle		 CreateTextureDescriptorSet(const Handle& textureHandle, const Handle& samplerHandle, std::string_view layoutType);
		[[nodiscard]] Handle		 CreateCombinedImageDescriptorSet(std::span<const TextureBindingUpdate> bindings, std::string_view layoutType);
		[[nodiscard]] Handle		 CreateMaterialDescriptorSet(std::span<const TextureBindingUpdate> textureBindings, uint32_t uboBinding, const Handle& uboHandle, size_t uboSize, std::string_view layoutType);
		void						 RequestDescriptorSetUpdate(const DescriptorSetUpdateRequest& request);
		void						 UpdateDescriptorCombinedImage(const Handle& setHandle, uint32_t binding, const Handle& textureHandle, const Handle& samplerHandle);
		void						 UpdateDescriptorCombinedImageArray(const Handle& setHandle, uint32_t binding, uint32_t startArrayElement, std::span<const std::pair<Handle, Handle>> textureSamplerPairs);
		void						 UpdateDescriptorCombinedImageMip(const Handle& setHandle, uint32_t binding, const Handle& textureHandle, const Handle& samplerHandle, uint32_t mipLevel);
		void						 UpdateDescriptorStorageImage(const Handle& setHandle, uint32_t binding, const Handle& textureHandle);
		void						 UpdateDescriptorStorageImageMip(const Handle& setHandle, uint32_t binding, const Handle& textureHandle, uint32_t mipLevel);
		void						 UpdateDescriptorUniformBuffer(const Handle& setHandle, uint32_t binding, const Handle& bufferHandle, size_t size);
		void						 UpdateDescriptorDynamicUniformBuffer(const Handle& setHandle, uint32_t binding, const Handle& bufferHandle, size_t range);
		void						 UpdateDescriptorStorageBuffer(const Handle& setHandle, uint32_t binding, const Handle& bufferHandle, size_t size);
		void						 UpdateDescriptorAccelerationStructure(const Handle& setHandle, uint32_t binding, const Handle& tlasHandle);
		void						 FlushDescriptorSetUpdateRequests();
		void						 DestroyDescriptorSet(const Handle& handle);
		RenderingApi::DescriptorSet* GetDescriptorSet(const Handle& handle);

		// Shaders & Pipelines
		[[nodiscard]] Handle				  CreateShader(const ShaderDescription& desc);
		void								  DestroyShader(const Handle& handle);
		[[nodiscard]] Handle				  CreatePipeline(const PipelineDescription& desc);
		[[nodiscard]] std::vector<Handle>	  CreatePipelinesBatch(std::span<const PipelineDescription> descs, JobSystem* jobSystem = nullptr, JobCounter* progressCounter = nullptr);
		[[nodiscard]] Handle				  CreateComputePipeline(const Handle& computeShader, std::string_view layoutName);
		[[nodiscard]] std::vector<Handle>	  CreateComputePipelinesBatch(std::span<const ComputePipelineCreateRequest> requests, JobSystem* jobSystem = nullptr, JobCounter* progressCounter = nullptr);
		void								  SavePipelineCache() const;
		[[nodiscard]] RenderingApi::Pipeline* GetPipeline(const Handle& handle);
		void								  DestroyPipeline(const Handle& handle);

	private:
		void					Internal_CreateCommandBuffers();
		void					Internal_CreateSyncObjects();
		std::optional<uint32_t> Internal_BeginFrame(bool isLoadingFrame);

	public:
		// Frame lifecycle & high-level command recording (Vulkan-free API for Renderer)
		std::optional<uint32_t> BeginFrame();
		std::optional<uint32_t> BeginLoadingFrame();
		void					EndFrame(uint32_t imageIndex);

		void TransitionTexture(const Handle& textureHandle, ImageLayout newLayout);
		void CopyTexture(const Handle& src, const Handle& dst);
		void TransitionSwapChainImage(uint32_t imageIndex, ImageLayout newLayout);
		void BeginRenderPass(const RenderPassDescriptor& desc);
		void EndRenderPass();
		void ExecuteDrawStream(const DrawStreamView& drawStream);
		// Dynamic offsets, when provided, apply only to the first set in the span (set 0 for graphics helpers, firstSet for compute).
		void DrawFullscreenTriangle(const Handle& pipeline, std::string_view layoutName, std::span<const Handle> descriptorSets, std::span<const uint32_t> set0DynamicOffsets = {});
		void DrawMeshIndexedIndirect(const Handle& pipeline, std::string_view layoutName, std::span<const Handle> descriptorSets, const Handle& vertexBuffer, const Handle& indexBuffer, const Handle& indirectBuffer, uint64_t offset, uint32_t drawCount, uint32_t stride, std::span<const uint32_t> set0DynamicOffsets = {});
		void DrawIndexedIndirect(const Handle& indirectBuffer, uint64_t offset, uint32_t drawCount, uint32_t stride);
		void DrawIndexedIndirectCount(const Handle& indirectBuffer, uint64_t offset, const Handle& countBuffer, uint64_t countOffset, uint32_t maxDrawCount, uint32_t stride);
		void FillBuffer(const Handle& dstBuffer, uint64_t offset, uint64_t size, uint32_t value);
		void BindComputePipeline(const Handle& pipeline);
		// Dynamic offsets, when provided, apply only to sets[0] (bound at firstSet).
		void BindComputeDescriptorSets(std::string_view layoutName, uint32_t firstSet, std::span<const Handle> sets, std::span<const uint32_t> firstSetDynamicOffsets = {});
		void Dispatch(uint32_t groupX, uint32_t groupY, uint32_t groupZ);
		void ComputeBarrier();
		void ComputeToFragmentBarrier();
		void ComputeToIndirectBarrier();
		void TransferToComputeBarrier();
		void PushComputeConstants(std::string_view layoutName, const void* data, uint32_t size);

		void WaitIdle() const;

		// Swapchain & device queries (engine-agnostic)
		[[nodiscard]] uint32_t					  GetCurrentFrameIndex() const;
		[[nodiscard]] uint32_t					  GetMaxFramesInFlight() const;
		[[nodiscard]] float						  GetAspectRatio() const;
		[[nodiscard]] std::pair<uint32_t, uint32_t> GetSwapChainExtent() const;
		[[nodiscard]] uint64_t					  GetSwapChainGeneration() const;
		[[nodiscard]] bool						  IsMsaaEnabled() const;
		[[nodiscard]] bool						  IsRayQuerySupported() const;
		[[nodiscard]] bool						  IsDrawIndirectCountSupported() const;
		[[nodiscard]] bool						  IsDrawIndirectFirstInstanceSupported() const;
		[[nodiscard]] bool						  IsMultiDrawIndirectSupported() const;
		[[nodiscard]] uint32_t					  GetMaxBindlessTextures() const;
		[[nodiscard]] uint32_t					  GetMaxDrawIndirectCount() const;
		[[nodiscard]] bool						  IsTessellationSupported() const;
		[[nodiscard]] uint32_t					  GetMaxTessellationGenerationLevel() const;
		[[nodiscard]] uint32_t					  GetMinUniformBufferOffsetAlignment() const;
		[[nodiscard]] bool						  IsFormatLinearFilterSupported(TextureFormat format) const;

		// Acceleration Structures (Hardware Ray Query)
		[[nodiscard]] Handle							   CreateBlas(const Handle& vertexBuffer, uint32_t vertexCount, uint32_t vertexStride, const Handle& indexBuffer, uint32_t indexCount);
		[[nodiscard]] std::vector<Handle>				   CreateBlasBatch(std::span<const BlasBuildRequest> requests);
		void											   BuildOrUpdateTlas(Handle& outTlasHandle, Handle& ioScratchBuffer, Handle& ioInstanceBuffer, std::span<const TlasInstanceDesc> instances);
		void											   DestroyAccelerationStructure(const Handle& handle);
		[[nodiscard]] RenderingApi::AccelerationStructure* GetAccelerationStructure(const Handle& handle);

		// Backend interop (used by Editor ImGui Vulkan backend)
		[[nodiscard]] RenderingApi::CommandBuffer* GetCurrentCommandBuffer() const;
		[[nodiscard]] RenderingApi::Instance*	   GetInstance() const;
		[[nodiscard]] RenderingApi::Device*		   GetDevice() const;
		[[nodiscard]] RenderingApi::Queue*		   GetGraphicsQueue() const;
		[[nodiscard]] RenderingApi::SwapChain*	   GetSwapChain() const;
		[[nodiscard]] std::mutex&				   GetQueueSubmitMutex() const;

	private:
		RenderingDeviceCreateInfo				  m_createInfo;
		std::unique_ptr<RenderingDeviceInternals> m_self;
		uint32_t								  m_maxFramesInFlight;
		std::atomic<uint32_t>					  m_currentFrameIndex{0};
	};
};
