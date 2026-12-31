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

#include "Data/Graphics/GlobalUniformData.hpp"
#include "RenderingApi/Resources/AccelerationStructure.hpp"
#include "RenderingApi/Resources/Buffer.hpp"
#include "RenderingApi/Resources/DescriptorSet.hpp"
#include "RenderingApi/Resources/Sampler.hpp"
#include "RenderingApi/Resources/Texture.hpp"
#include "RenderingDevice/DescriptorSetUpdateRequest.hpp"
#include "RenderingDevice/Handle.hpp"
#include "RenderingDevice/RenderingDevice.hpp"
#include "RenderingDevice_Internals.hpp"
#include <Common/Logger.hpp>
#include <RenderingApi.hpp>

namespace BetterThanNothing
{
	bool RenderingDevice::Internal_CreateDescriptorSet(const std::string_view layoutType, RenderingApi::DescriptorSet* newDescriptorSet) const
	{
		const VkDescriptorSetLayout layout = GetDescriptorSetLayout(std::string(layoutType))->Handle();
		return m_self->descriptorAllocator->Allocate(layout, newDescriptorSet->value, newDescriptorSet->ownerPool);
	}

	Handle RenderingDevice::CreateDescriptorSet(const std::string_view layoutType)
	{
		const Handle handle = m_self->descriptors.Allocate();

		if (!Internal_CreateDescriptorSet(layoutType, m_self->descriptors.Get(handle)))
		{
			m_self->descriptors.Destroy(handle);
			throw std::runtime_error("Failed to allocate descriptor set");
		}

		return handle;
	}

	Handle RenderingDevice::CreateBindlessDescriptorSet(const std::string_view layoutType)
	{
		if (!m_self->device->IsBindlessTexturesSupported())
			throw std::runtime_error("Bindless textures are not supported on this device");

		if (!m_self->bindlessDescriptorPool)
		{
			const uint32_t maxTextures = std::max(1u, m_self->device->GetMaxBindlessTextures());
			m_self->bindlessDescriptorPool = RenderingApi::DescriptorPool::Builder(m_self->device.get())
												 .SetFlags(VK_DESCRIPTOR_POOL_CREATE_FREE_DESCRIPTOR_SET_BIT | VK_DESCRIPTOR_POOL_CREATE_UPDATE_AFTER_BIND_BIT)
												 .AddPoolSize(VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, maxTextures * 4u)
												 .AddPoolSize(VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 32u)
												 .Build();
		}

		const VkDescriptorSetLayout layout = GetDescriptorSetLayout(std::string(layoutType))->Handle();
		const Handle				handle = m_self->descriptors.Allocate();
		auto*						newSet = m_self->descriptors.Get(handle);

		VkDescriptorSetAllocateInfo allocInfo{};
		allocInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
		allocInfo.descriptorPool = m_self->bindlessDescriptorPool->Handle();
		allocInfo.descriptorSetCount = 1;
		allocInfo.pSetLayouts = &layout;

		if (vkAllocateDescriptorSets(m_self->device->Handle(), &allocInfo, &newSet->value) != VK_SUCCESS)
		{
			m_self->descriptors.Destroy(handle);
			throw std::runtime_error("Failed to allocate bindless descriptor set");
		}

		newSet->ownerPool = m_self->bindlessDescriptorPool->Handle();
		return handle;
	}

	Handle RenderingDevice::CreateTextureDescriptorSet(const Handle& textureHandle, const Handle& samplerHandle, const std::string_view layoutType)
	{
		const TextureBindingUpdate binding{.binding = 0, .textureHandle = textureHandle, .samplerHandle = samplerHandle};
		return CreateCombinedImageDescriptorSet(std::span<const TextureBindingUpdate>(&binding, 1), layoutType);
	}

	Handle RenderingDevice::CreateCombinedImageDescriptorSet(const std::span<const TextureBindingUpdate> bindings, const std::string_view layoutType)
	{
		const Handle					   handle = CreateDescriptorSet(layoutType);
		const RenderingApi::DescriptorSet* descriptor = GetDescriptorSet(handle);

		for (const auto& b : bindings)
		{
			const RenderingApi::Texture* texture = GetTexture(b.textureHandle);
			const RenderingApi::Sampler* sampler = GetSampler(b.samplerHandle);

			DescriptorSetUpdateRequest request{};
			request.imageInfo.imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
			request.imageInfo.imageView = texture->defaultView;
			request.imageInfo.sampler = sampler->value;

			request.write.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
			request.write.dstSet = descriptor->value;
			request.write.dstBinding = b.binding;
			request.write.dstArrayElement = 0;
			request.write.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
			request.write.descriptorCount = 1;
			request.write.pImageInfo = &request.imageInfo;

			RequestDescriptorSetUpdate(request);
		}

		return handle;
	}

	Handle RenderingDevice::CreateMaterialDescriptorSet(const std::span<const TextureBindingUpdate> textureBindings, const uint32_t uboBinding, const Handle& uboHandle, const size_t uboSize, const std::string_view layoutType)
	{
		const Handle					   handle = CreateDescriptorSet(layoutType);
		const RenderingApi::DescriptorSet* descriptor = GetDescriptorSet(handle);

		for (const auto& b : textureBindings)
		{
			const RenderingApi::Texture* texture = GetTexture(b.textureHandle);
			const RenderingApi::Sampler* sampler = GetSampler(b.samplerHandle);

			DescriptorSetUpdateRequest request{};
			request.imageInfo.imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
			request.imageInfo.imageView = texture->defaultView;
			request.imageInfo.sampler = sampler->value;

			request.write.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
			request.write.dstSet = descriptor->value;
			request.write.dstBinding = b.binding;
			request.write.dstArrayElement = 0;
			request.write.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
			request.write.descriptorCount = 1;
			request.write.pImageInfo = &request.imageInfo;

			RequestDescriptorSetUpdate(request);
		}

		const RenderingApi::Buffer* buffer = GetBuffer(uboHandle);
		DescriptorSetUpdateRequest	uboRequest{};
		uboRequest.bufferInfo = {};
		uboRequest.bufferInfo.buffer = buffer->value;
		uboRequest.bufferInfo.offset = 0;
		uboRequest.bufferInfo.range = uboSize;

		uboRequest.write = {};
		uboRequest.write.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
		uboRequest.write.dstSet = descriptor->value;
		uboRequest.write.dstBinding = uboBinding;
		uboRequest.write.dstArrayElement = 0;
		uboRequest.write.descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
		uboRequest.write.descriptorCount = 1;
		uboRequest.write.pBufferInfo = &uboRequest.bufferInfo;

		RequestDescriptorSetUpdate(uboRequest);

		return handle;
	}

	Handle RenderingDevice::CreateUniformBufferDescriptorSet(const Handle& uniformBufferHandle, const size_t size, const std::string_view layoutType)
	{
		const Handle handle = CreateDescriptorSet(layoutType);

		const RenderingApi::DescriptorSet* descriptor = GetDescriptorSet(handle);
		const RenderingApi::Buffer*		   buffer = GetBuffer(uniformBufferHandle);

		DescriptorSetUpdateRequest request{};

		request.bufferInfo = {};
		request.bufferInfo.buffer = buffer->value;
		request.bufferInfo.offset = 0;
		request.bufferInfo.range = size;

		request.write = {};
		request.write.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
		request.write.dstSet = descriptor->value;
		request.write.dstBinding = 0;
		request.write.dstArrayElement = 0;
		request.write.descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
		request.write.descriptorCount = 1;
		request.write.pBufferInfo = &request.bufferInfo;

		RequestDescriptorSetUpdate(request);

		return handle;
	}

	Handle RenderingDevice::CreateDynamicUniformBufferDescriptorSet(const Handle& uniformBufferHandle, const size_t range, const std::string_view layoutType)
	{
		const Handle handle = CreateDescriptorSet(layoutType);

		const RenderingApi::DescriptorSet* descriptor = GetDescriptorSet(handle);
		const RenderingApi::Buffer*		   buffer = GetBuffer(uniformBufferHandle);

		DescriptorSetUpdateRequest request{};

		request.bufferInfo = {};
		request.bufferInfo.buffer = buffer->value;
		request.bufferInfo.offset = 0;
		request.bufferInfo.range = range;

		request.write = {};
		request.write.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
		request.write.dstSet = descriptor->value;
		request.write.dstBinding = 0;
		request.write.dstArrayElement = 0;
		request.write.descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC;
		request.write.descriptorCount = 1;
		request.write.pBufferInfo = &request.bufferInfo;

		RequestDescriptorSetUpdate(request);

		return handle;
	}

	Handle RenderingDevice::CreateStorageBufferDescriptorSet(const Handle& storageBufferHandle, const size_t size, const std::string_view layoutType)
	{
		const Handle handle = CreateDescriptorSet(layoutType);

		const RenderingApi::DescriptorSet* descriptor = GetDescriptorSet(handle);
		const RenderingApi::Buffer*		   buffer = GetBuffer(storageBufferHandle);

		DescriptorSetUpdateRequest request{};

		request.bufferInfo = {};
		request.bufferInfo.buffer = buffer->value;
		request.bufferInfo.offset = 0;
		request.bufferInfo.range = size;

		request.write = {};
		request.write.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
		request.write.dstSet = descriptor->value;
		request.write.dstBinding = 0;
		request.write.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
		request.write.descriptorCount = 1;
		request.write.pBufferInfo = &request.bufferInfo;

		RequestDescriptorSetUpdate(request);

		return handle;
	}

	void RenderingDevice::RequestDescriptorSetUpdate(const DescriptorSetUpdateRequest& request)
	{
		std::lock_guard lock(m_self->descriptorsUpdateMutex);
		m_self->descriptorsUpdateRequests.push_back(request);
	}

	void RenderingDevice::UpdateDescriptorCombinedImage(const Handle& setHandle, const uint32_t binding, const Handle& textureHandle, const Handle& samplerHandle)
	{
		const RenderingApi::DescriptorSet* descSet = GetDescriptorSet(setHandle);
		const RenderingApi::Texture*	   texture = GetTexture(textureHandle);
		const RenderingApi::Sampler*	   sampler = GetSampler(samplerHandle);

		VkDescriptorImageInfo imageInfo{};
		imageInfo.imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
		imageInfo.imageView = texture->defaultView;
		imageInfo.sampler = sampler->value;

		VkWriteDescriptorSet write{};
		write.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
		write.dstSet = descSet->value;
		write.dstBinding = binding;
		write.dstArrayElement = 0;
		write.descriptorCount = 1;
		write.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
		write.pImageInfo = &imageInfo;

		vkUpdateDescriptorSets(m_self->device->Handle(), 1, &write, 0, nullptr);
	}

	void RenderingDevice::UpdateDescriptorCombinedImageArray(const Handle& setHandle, const uint32_t binding, const uint32_t startArrayElement, const std::span<const std::pair<Handle, Handle>> textureSamplerPairs)
	{
		if (textureSamplerPairs.empty())
			return;

		const RenderingApi::DescriptorSet* descSet = GetDescriptorSet(setHandle);

		std::vector<VkDescriptorImageInfo> imageInfos;
		imageInfos.reserve(textureSamplerPairs.size());
		for (const auto& [textureHandle, samplerHandle] : textureSamplerPairs)
		{
			const RenderingApi::Texture* texture = GetTexture(textureHandle);
			const RenderingApi::Sampler* sampler = GetSampler(samplerHandle);

			VkDescriptorImageInfo imageInfo{};
			imageInfo.imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
			imageInfo.imageView = texture->defaultView;
			imageInfo.sampler = sampler->value;
			imageInfos.push_back(imageInfo);
		}

		VkWriteDescriptorSet write{};
		write.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
		write.dstSet = descSet->value;
		write.dstBinding = binding;
		write.dstArrayElement = startArrayElement;
		write.descriptorCount = static_cast<uint32_t>(imageInfos.size());
		write.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
		write.pImageInfo = imageInfos.data();

		vkUpdateDescriptorSets(m_self->device->Handle(), 1, &write, 0, nullptr);
	}

	void RenderingDevice::UpdateDescriptorCombinedImageMip(const Handle& setHandle, const uint32_t binding, const Handle& textureHandle, const Handle& samplerHandle, const uint32_t mipLevel)
	{
		const RenderingApi::DescriptorSet* descSet = GetDescriptorSet(setHandle);
		const RenderingApi::Texture*	   texture = GetTexture(textureHandle);
		const RenderingApi::Sampler*	   sampler = GetSampler(samplerHandle);

		const VkImageView imageView = (texture->mipLevels > 1) ? texture->mipViews.at(mipLevel) : texture->defaultView;

		VkDescriptorImageInfo imageInfo{};
		imageInfo.imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
		imageInfo.imageView = imageView;
		imageInfo.sampler = sampler->value;

		VkWriteDescriptorSet write{};
		write.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
		write.dstSet = descSet->value;
		write.dstBinding = binding;
		write.dstArrayElement = 0;
		write.descriptorCount = 1;
		write.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
		write.pImageInfo = &imageInfo;

		vkUpdateDescriptorSets(m_self->device->Handle(), 1, &write, 0, nullptr);
	}

	void RenderingDevice::UpdateDescriptorStorageImage(const Handle& setHandle, const uint32_t binding, const Handle& textureHandle)
	{
		const RenderingApi::DescriptorSet* descSet = GetDescriptorSet(setHandle);
		const RenderingApi::Texture*	   texture = GetTexture(textureHandle);

		VkDescriptorImageInfo imageInfo{};
		imageInfo.imageLayout = VK_IMAGE_LAYOUT_GENERAL;
		imageInfo.imageView = texture->defaultView;
		imageInfo.sampler = VK_NULL_HANDLE;

		VkWriteDescriptorSet write{};
		write.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
		write.dstSet = descSet->value;
		write.dstBinding = binding;
		write.dstArrayElement = 0;
		write.descriptorCount = 1;
		write.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE;
		write.pImageInfo = &imageInfo;

		vkUpdateDescriptorSets(m_self->device->Handle(), 1, &write, 0, nullptr);
	}

	void RenderingDevice::UpdateDescriptorStorageImageMip(const Handle& setHandle, const uint32_t binding, const Handle& textureHandle, const uint32_t mipLevel)
	{
		const RenderingApi::DescriptorSet* descSet = GetDescriptorSet(setHandle);
		const RenderingApi::Texture*	   texture = GetTexture(textureHandle);

		const VkImageView imageView = (texture->mipLevels > 1) ? texture->mipViews.at(mipLevel) : texture->defaultView;

		VkDescriptorImageInfo imageInfo{};
		imageInfo.imageLayout = VK_IMAGE_LAYOUT_GENERAL;
		imageInfo.imageView = imageView;
		imageInfo.sampler = VK_NULL_HANDLE;

		VkWriteDescriptorSet write{};
		write.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
		write.dstSet = descSet->value;
		write.dstBinding = binding;
		write.dstArrayElement = 0;
		write.descriptorCount = 1;
		write.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE;
		write.pImageInfo = &imageInfo;

		vkUpdateDescriptorSets(m_self->device->Handle(), 1, &write, 0, nullptr);
	}

	void RenderingDevice::UpdateDescriptorUniformBuffer(const Handle& setHandle, const uint32_t binding, const Handle& bufferHandle, const size_t size)
	{
		const RenderingApi::DescriptorSet* descSet = GetDescriptorSet(setHandle);
		const RenderingApi::Buffer*		   buffer = GetBuffer(bufferHandle);

		VkDescriptorBufferInfo bufferInfo{};
		bufferInfo.buffer = buffer->value;
		bufferInfo.offset = 0;
		bufferInfo.range = size;

		VkWriteDescriptorSet write{};
		write.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
		write.dstSet = descSet->value;
		write.dstBinding = binding;
		write.dstArrayElement = 0;
		write.descriptorCount = 1;
		write.descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
		write.pBufferInfo = &bufferInfo;

		vkUpdateDescriptorSets(m_self->device->Handle(), 1, &write, 0, nullptr);
	}

	void RenderingDevice::UpdateDescriptorDynamicUniformBuffer(const Handle& setHandle, const uint32_t binding, const Handle& bufferHandle, const size_t range)
	{
		const RenderingApi::DescriptorSet* descSet = GetDescriptorSet(setHandle);
		const RenderingApi::Buffer*		   buffer = GetBuffer(bufferHandle);

		VkDescriptorBufferInfo bufferInfo{};
		bufferInfo.buffer = buffer->value;
		bufferInfo.offset = 0;
		bufferInfo.range = range;

		VkWriteDescriptorSet write{};
		write.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
		write.dstSet = descSet->value;
		write.dstBinding = binding;
		write.dstArrayElement = 0;
		write.descriptorCount = 1;
		write.descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC;
		write.pBufferInfo = &bufferInfo;

		vkUpdateDescriptorSets(m_self->device->Handle(), 1, &write, 0, nullptr);
	}

	void RenderingDevice::UpdateDescriptorStorageBuffer(const Handle& setHandle, const uint32_t binding, const Handle& bufferHandle, const size_t size)
	{
		const RenderingApi::DescriptorSet* descSet = GetDescriptorSet(setHandle);
		const RenderingApi::Buffer*		   buffer = GetBuffer(bufferHandle);

		VkDescriptorBufferInfo bufferInfo{};
		bufferInfo.buffer = buffer->value;
		bufferInfo.offset = 0;
		bufferInfo.range = size;

		VkWriteDescriptorSet write{};
		write.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
		write.dstSet = descSet->value;
		write.dstBinding = binding;
		write.dstArrayElement = 0;
		write.descriptorCount = 1;
		write.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
		write.pBufferInfo = &bufferInfo;

		vkUpdateDescriptorSets(m_self->device->Handle(), 1, &write, 0, nullptr);
	}

	void RenderingDevice::UpdateDescriptorAccelerationStructure(const Handle& setHandle, const uint32_t binding, const Handle& tlasHandle)
	{
		const RenderingApi::DescriptorSet* descSet = GetDescriptorSet(setHandle);

		// Write VK_NULL_HANDLE when the TLAS handle is invalid so the descriptor
		// is always considered "written" by validation layers. Shaders must gate
		// any actual ray-query tracing behind a flag that is only set when a
		// valid TLAS was bound, so the null descriptor is never dereferenced.
		VkAccelerationStructureKHR asHandle = VK_NULL_HANDLE;
		if (tlasHandle.IsValid() && m_self->accelerationStructures.Has(tlasHandle))
			asHandle = m_self->accelerationStructures.Get(tlasHandle)->handle;

		if (asHandle == VK_NULL_HANDLE && !m_self->device->IsNullDescriptorSupported())
			return;

		VkWriteDescriptorSetAccelerationStructureKHR asInfo{};
		asInfo.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET_ACCELERATION_STRUCTURE_KHR;
		asInfo.accelerationStructureCount = 1;
		asInfo.pAccelerationStructures = &asHandle;

		VkWriteDescriptorSet write{};
		write.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
		write.pNext = &asInfo;
		write.dstSet = descSet->value;
		write.dstBinding = binding;
		write.dstArrayElement = 0;
		write.descriptorCount = 1;
		write.descriptorType = VK_DESCRIPTOR_TYPE_ACCELERATION_STRUCTURE_KHR;

		vkUpdateDescriptorSets(m_self->device->Handle(), 1, &write, 0, nullptr);
	}

	void RenderingDevice::FlushDescriptorSetUpdateRequests()
	{
		std::vector<DescriptorSetUpdateRequest> localRequests;
		{
			std::lock_guard lock(m_self->descriptorsUpdateMutex);
			if (m_self->descriptorsUpdateRequests.empty())
				return;
			localRequests.swap(m_self->descriptorsUpdateRequests);
		}

		m_self->descriptorsWrites.clear();
		m_self->descriptorsWrites.reserve(localRequests.size());

		for (const auto& request : localRequests)
		{
			VkWriteDescriptorSet write = request.write;

			if (write.descriptorCount > 1)
				throw std::runtime_error("Cannot update more than one descriptor set at once");

			switch (write.descriptorType)
			{
				case VK_DESCRIPTOR_TYPE_SAMPLER:
				case VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER:
				case VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE:
				case VK_DESCRIPTOR_TYPE_STORAGE_IMAGE:
				case VK_DESCRIPTOR_TYPE_INPUT_ATTACHMENT:
					write.pImageInfo = &request.imageInfo;
					break;

				case VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER:
				case VK_DESCRIPTOR_TYPE_STORAGE_BUFFER:
				case VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC:
				case VK_DESCRIPTOR_TYPE_STORAGE_BUFFER_DYNAMIC:
					write.pBufferInfo = &request.bufferInfo;
					break;

				default:
					throw std::runtime_error("Invalid descriptor type!");
			}

			m_self->descriptorsWrites.push_back(write);
		}

		if (!m_self->descriptorsWrites.empty())
		{
			const auto					writesCount = static_cast<std::uint32_t>(m_self->descriptorsWrites.size());
			const VkWriteDescriptorSet* writesData = m_self->descriptorsWrites.data();

			vkUpdateDescriptorSets(m_self->device->Handle(), writesCount, writesData, 0, nullptr);
		}
	}

	void RenderingDevice::DestroyDescriptorSet(const Handle& handle)
	{
		if (!m_self->descriptors.Has(handle))
			throw std::runtime_error("Invalid descriptor set handle!");

		const RenderingApi::DescriptorSet* descriptor = m_self->descriptors.Get(handle);
		const VkDescriptorSet			   vkSet = descriptor->value;
		const VkDescriptorPool			   ownerPool = descriptor->ownerPool;
		m_self->descriptors.Destroy(handle);

		if (vkSet != VK_NULL_HANDLE)
		{
			{
				std::lock_guard lock(m_self->descriptorsUpdateMutex);
				std::erase_if(m_self->descriptorsUpdateRequests, [&](const DescriptorSetUpdateRequest& req) { return req.write.dstSet == vkSet; });
			}

			DescriptorAllocator* allocator = m_self->descriptorAllocator.get();
			Internal_EnqueueDeletion([allocator, ownerPool, vkSet]() {
				allocator->Free(ownerPool, vkSet);
			});
		}
	}

	RenderingApi::DescriptorSet* RenderingDevice::GetDescriptorSet(const Handle& handle)
	{
		if (!m_self->descriptors.Has(handle))
			throw std::runtime_error("Invalid descriptor set handle!");

		return m_self->descriptors.Get(handle);
	}
}
