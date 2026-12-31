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

#include <RenderingApi.hpp>

namespace BetterThanNothing::RenderingApi
{
	DescriptorSetLayout::DescriptorSetLayout(const DescriptorSetLayoutCreateInfo& createInfo) : m_createInfo(createInfo)
	{
		std::vector<VkDescriptorSetLayoutBinding> bindings = createInfo.bindings;
		if (bindings.empty())
		{
			VkDescriptorSetLayoutBinding defaultBinding{};
			defaultBinding.binding = 0;
			defaultBinding.descriptorType = createInfo.descriptorType;
			defaultBinding.descriptorCount = createInfo.descriptorCount;
			defaultBinding.stageFlags = createInfo.stageFlags;
			bindings.push_back(defaultBinding);
		}

		VkDescriptorSetLayoutBindingFlagsCreateInfo bindingFlagsInfo{};
		VkDescriptorSetLayoutCreateInfo				layoutInfo{};
		layoutInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
		layoutInfo.flags = createInfo.layoutFlags;
		layoutInfo.bindingCount = static_cast<uint32_t>(bindings.size());
		layoutInfo.pBindings = bindings.data();
		if (!createInfo.bindingFlags.empty())
		{
			bindingFlagsInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_BINDING_FLAGS_CREATE_INFO;
			bindingFlagsInfo.bindingCount = static_cast<uint32_t>(createInfo.bindingFlags.size());
			bindingFlagsInfo.pBindingFlags = createInfo.bindingFlags.data();
			layoutInfo.pNext = &bindingFlagsInfo;
		}

		if (vkCreateDescriptorSetLayout(createInfo.device->Handle(), &layoutInfo, nullptr, &m_layout) != VK_SUCCESS)
			throw std::runtime_error("Failed to create descriptor set layout!");
	}

	DescriptorSetLayout::~DescriptorSetLayout()
	{
		if (m_layout != VK_NULL_HANDLE)
			vkDestroyDescriptorSetLayout(m_createInfo.device->Handle(), m_layout, nullptr);
	}

	std::unique_ptr<DescriptorSetLayout> DescriptorSetLayout::Create(const DescriptorSetLayoutCreateInfo& createInfo)
	{
		return std::make_unique<DescriptorSetLayout>(createInfo);
	}

	VkDescriptorSetLayout DescriptorSetLayout::Handle() const
	{
		return m_layout;
	}
}
