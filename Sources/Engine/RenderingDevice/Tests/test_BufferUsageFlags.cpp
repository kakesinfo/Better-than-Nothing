#include <RenderingDevice/DrawStream.hpp>
#include <RenderingDevice/Types.hpp>
#include <gtest/gtest.h>
#include <vma/vk_mem_alloc.h>
#include <vulkan/vulkan.h>

using namespace BetterThanNothing;

TEST(BufferUsageFlagsTest, RayTracingFlagsMatchVulkanConstants)
{
	EXPECT_EQ(static_cast<uint32_t>(BufferUsageFlags::ShaderDeviceAddress), static_cast<uint32_t>(VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT));
	EXPECT_EQ(static_cast<uint32_t>(BufferUsageFlags::AccelerationStructureBuildInputReadOnly), static_cast<uint32_t>(VK_BUFFER_USAGE_ACCELERATION_STRUCTURE_BUILD_INPUT_READ_ONLY_BIT_KHR));
	EXPECT_EQ(static_cast<uint32_t>(BufferUsageFlags::AccelerationStructureStorage), static_cast<uint32_t>(VK_BUFFER_USAGE_ACCELERATION_STRUCTURE_STORAGE_BIT_KHR));
}

TEST(BufferUsageFlagsTest, BitwiseOrAndOperatorsWork)
{
	const BufferUsageFlags combined = BufferUsageFlags::Vertex | BufferUsageFlags::ShaderDeviceAddress | BufferUsageFlags::AccelerationStructureBuildInputReadOnly;
	EXPECT_TRUE(combined & BufferUsageFlags::Vertex);
	EXPECT_TRUE(combined & BufferUsageFlags::ShaderDeviceAddress);
	EXPECT_TRUE(combined & BufferUsageFlags::AccelerationStructureBuildInputReadOnly);
	EXPECT_FALSE(combined & BufferUsageFlags::Index);
}

TEST(BufferUsageFlagsTest, IndirectAndReadbackFlagsMatchVulkanAndVma)
{
	EXPECT_EQ(static_cast<uint32_t>(BufferUsageFlags::Indirect), static_cast<uint32_t>(VK_BUFFER_USAGE_INDIRECT_BUFFER_BIT));
	EXPECT_EQ(static_cast<uint32_t>(BufferAllocationFlags::HostAccessRandom), static_cast<uint32_t>(VMA_ALLOCATION_CREATE_HOST_ACCESS_RANDOM_BIT));
	static_assert(sizeof(DrawIndexedIndirectCommand) == sizeof(VkDrawIndexedIndirectCommand));
}

TEST(DrawStreamIndirectTest, SetAndClearIndirectBuffers)
{
	DrawStream stream;
	EXPECT_FALSE(stream.IsIndirectEnabled());

	Handle perObj{1u, 1u, 1u};
	Handle compacted{2u, 1u, 1u};
	Handle countBuf{3u, 1u, 1u};
	stream.SetIndirectBuffers(perObj, compacted, countBuf);
	EXPECT_TRUE(stream.IsIndirectEnabled());
	EXPECT_EQ(stream.GetIndirectBuffer(), perObj);
	EXPECT_EQ(stream.GetCompactedIndirectBuffer(), compacted);
	EXPECT_EQ(stream.GetCountBuffer(), countBuf);

	DrawStreamView view = stream.Build();
	EXPECT_TRUE(view.IsIndirectEnabled());
	EXPECT_EQ(view.GetIndirectBuffer(), perObj);

	stream.Reset(4u);
	EXPECT_FALSE(stream.IsIndirectEnabled());
	EXPECT_FALSE(stream.GetIndirectBuffer().IsValid());
}
