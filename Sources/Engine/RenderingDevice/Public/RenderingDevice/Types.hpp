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

#include <cstdint>

namespace BetterThanNothing
{
	enum class DescriptorType : uint8_t
	{
		UniformBuffer,
		UniformBufferDynamic,
		StorageBuffer,
		CombinedImageSampler,
		StorageImage,
		AccelerationStructure
	};

	enum class ShaderStageFlags : uint32_t
	{
		None = 0,
		Vertex = 1u << 0,
		TessellationControl = 1u << 1,
		TessellationEvaluation = 1u << 2,
		Geometry = 1u << 3,
		Fragment = 1u << 4,
		Compute = 1u << 5,
		AllGraphics = Vertex | TessellationControl | TessellationEvaluation | Geometry | Fragment
	};

	inline ShaderStageFlags operator|(ShaderStageFlags a, ShaderStageFlags b)
	{
		return static_cast<ShaderStageFlags>(static_cast<uint32_t>(a) | static_cast<uint32_t>(b));
	}

	inline bool operator&(ShaderStageFlags a, ShaderStageFlags b)
	{
		return (static_cast<uint32_t>(a) & static_cast<uint32_t>(b)) != 0;
	}

	enum class DescriptorBindingFlags : uint32_t
	{
		None = 0,
		PartiallyBound = 1u << 0,
		UpdateAfterBind = 1u << 1,
		UpdateUnusedWhilePending = 1u << 2
	};

	inline DescriptorBindingFlags operator|(DescriptorBindingFlags a, DescriptorBindingFlags b)
	{
		return static_cast<DescriptorBindingFlags>(static_cast<uint32_t>(a) | static_cast<uint32_t>(b));
	}

	inline bool operator&(DescriptorBindingFlags a, DescriptorBindingFlags b)
	{
		return (static_cast<uint32_t>(a) & static_cast<uint32_t>(b)) != 0u;
	}

	struct DescriptorBindingDesc
	{
		uint32_t			   binding = 0;
		DescriptorType		   type = DescriptorType::UniformBuffer;
		uint32_t			   count = 1;
		ShaderStageFlags	   stages = ShaderStageFlags::AllGraphics;
		DescriptorBindingFlags bindingFlags = DescriptorBindingFlags::None;
	};

	enum class PrimitiveTopology : uint8_t
	{
		TriangleList = 0,
		PatchList = 1
	};

	enum class CullMode : uint8_t
	{
		None,
		Front,
		Back
	};

	enum class LoadOp : uint8_t
	{
		Load,
		Clear,
		DontCare
	};

	enum class StoreOp : uint8_t
	{
		Store,
		DontCare
	};

	enum class ImageLayout : uint8_t
	{
		Undefined,
		ColorAttachment,
		DepthStencilAttachment,
		ShaderReadOnly,
		TransferSrc,
		TransferDst,
		General,
		Present
	};

	enum class TextureFormat : uint8_t
	{
		Undefined = 0,
		R8G8B8A8_UNORM = 37,
		R8G8B8A8_SRGB = 43,
		B8G8R8A8_UNORM = 44,
		R16_SFLOAT = 76,
		R16G16_SFLOAT = 83,
		R16G16B16A16_SFLOAT = 97,
		R32_SFLOAT = 100,
		D32_SFLOAT = 126,
		D24_UNORM_S8_UINT = 129,
		D32_SFLOAT_S8_UINT = 130,
		BC7_UNORM = 145,	// VK_FORMAT_BC7_UNORM_BLOCK
		BC7_SRGB = 146,		// VK_FORMAT_BC7_SRGB_BLOCK
	};

	enum class TextureUsageFlags : uint32_t
	{
		None = 0,
		TransferSrc = 1 << 0,
		TransferDst = 1 << 1,
		Sampled = 1 << 2,
		Storage = 1 << 3,
		ColorAttachment = 1 << 4,
		DepthStencilAttachment = 1 << 5,
		TransientAttachment = 1 << 6
	};

	inline TextureUsageFlags operator|(TextureUsageFlags a, TextureUsageFlags b)
	{
		return static_cast<TextureUsageFlags>(static_cast<uint32_t>(a) | static_cast<uint32_t>(b));
	}

	inline bool operator&(TextureUsageFlags a, TextureUsageFlags b)
	{
		return (static_cast<uint32_t>(a) & static_cast<uint32_t>(b)) != 0;
	}

	enum class SamplerFilter : uint8_t
	{
		Nearest,
		Linear
	};

	enum class SamplerAddressMode : uint8_t
	{
		Repeat,
		ClampToEdge,
		ClampToBorder,
		MirrorRepeat
	};

	enum class SamplerMipmapMode : uint8_t
	{
		Nearest,
		Linear
	};

	enum class CompareOp : uint8_t
	{
		Never = 0,
		Less = 1,
		Equal = 2,
		LessOrEqual = 3,
		Greater = 4,
		NotEqual = 5,
		GreaterOrEqual = 6,
		Always = 7
	};

	enum class BorderColor : uint8_t
	{
		FloatTransparentBlack = 0,
		IntTransparentBlack = 1,
		FloatOpaqueBlack = 2,
		IntOpaqueBlack = 3,
		FloatOpaqueWhite = 4,
		IntOpaqueWhite = 5,
	};

	enum class BufferMemoryUsage : uint32_t
	{
		None = 0,
		GpuOnly,
		CpuOnly,
		CpuToGpu,
		GpuToCpu,
		CpuCopy,
		Auto
	};

	enum class BufferUsageFlags : uint32_t
	{
		None = 0,
		TransferSrc = 0x00000001,
		TransferDst = 0x00000002,
		Uniform = 0x00000010,
		Storage = 0x00000020,
		Index = 0x00000040,
		Vertex = 0x00000080,
		Indirect = 0x00000100,
		ShaderDeviceAddress = 0x00020000,
		AccelerationStructureBuildInputReadOnly = 0x00080000,
		AccelerationStructureStorage = 0x00100000,
	};

	enum class BufferAllocationFlags : uint32_t
	{
		None = 0,
		Mapped = 0x00000004,					// VMA_ALLOCATION_CREATE_MAPPED_BIT
		Dedicated = 0x00000001,					// VMA_ALLOCATION_CREATE_DEDICATED_MEMORY_BIT
		HostAccessSequentialWrite = 0x00000400, // VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT
		HostAccessRandom = 0x00000800,			// VMA_ALLOCATION_CREATE_HOST_ACCESS_RANDOM_BIT
	};

	inline BufferUsageFlags operator|(BufferUsageFlags a, BufferUsageFlags b)
	{
		return static_cast<BufferUsageFlags>(static_cast<uint32_t>(a) | static_cast<uint32_t>(b));
	}

	inline bool operator&(BufferUsageFlags a, BufferUsageFlags b)
	{
		return (static_cast<uint32_t>(a) & static_cast<uint32_t>(b)) != 0;
	}

	inline BufferAllocationFlags operator|(BufferAllocationFlags a, BufferAllocationFlags b)
	{
		return static_cast<BufferAllocationFlags>(static_cast<uint32_t>(a) | static_cast<uint32_t>(b));
	}

	inline bool operator&(BufferAllocationFlags a, BufferAllocationFlags b)
	{
		return (static_cast<uint32_t>(a) & static_cast<uint32_t>(b)) != 0;
	}

}
