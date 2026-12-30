/*
 *	Better than Nothing
 *	Copyright (C) 2026 kakesinfo
 *
 *	This program is free software: you can redistribute it and/or modify
 *	it under the terms of the GNU General Public License as published by
 *	the Free Software Foundation, either version 3 of the License, or
 *	(at your option) any later version.
 *
 *	This program is distributed in the hope that it will be useful,
 *	but WITHOUT ANY WARRANTY; without even the implied warranty of
 *	MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 *	GNU General Public License for more details.
 *
 *	You should have received a copy of the GNU General Public License
 *	along with this program.  If not, see <https://www.gnu.org/licenses/>.
 */

#define STB_IMAGE_IMPLEMENTATION

#include <Common/AssetPath.hpp>
#include <Common/CacheManager.hpp>
#include <Common/Logger.hpp>
#include <ResourceImporter/Bc7Ktx2Header.hpp>
#include <ResourceImporter/Importer.hpp>
#include <ResourceImporter/ResourceImporter_Types.hpp>
#include <algorithm>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <ktx.h>
#include <mutex>
#include <sstream>
#include <stb_image.h>
#include <vector>
#include <vulkan/vulkan.h>

extern "C" {
#include <bc7enc.h>
}

namespace BetterThanNothing
{
	namespace
	{
		constexpr uint32_t TEXTURE_CACHE_VERSION = 4; // Bumped: added colorSpace to cache key
		constexpr uint32_t BC7_BLOCK_SIZE = 16;		  // 16 bytes per 4x4 block
		constexpr uint32_t BC7_BLOCK_DIM = 4;		  // 4x4 pixels per block

		// Checks if the file extension indicates a KTX texture
		bool IsKtxExtension(const std::filesystem::path& path)
		{
			std::string ext = path.extension().string();
			std::ranges::transform(ext, ext.begin(), [](const unsigned char c) { return static_cast<char>(std::tolower(c)); });
			return ext == ".ktx" || ext == ".ktx2";
		}

		// Computes the cache key for a texture based on source content and import parameters
		std::string ComputeTextureCacheKey(const std::string& resolvedPath, const uint32_t maxDimension, const ETextureColorSpace colorSpace)
		{
			const uint64_t sourceHash = CacheManager::HashFile(resolvedPath);
			const uint64_t paramHash  = CacheManager::CombineHashes({
				CacheManager::HashString(std::to_string(maxDimension)),
				CacheManager::HashString(std::to_string(TEXTURE_CACHE_VERSION)),
				CacheManager::HashString(std::to_string(static_cast<uint8_t>(colorSpace))),
				CacheManager::HashString(colorSpace == ETextureColorSpace::SRGB ? "bc7-srgb" : "bc7-unorm")
			});
			const uint64_t combined = CacheManager::CombineHashes({sourceHash, paramHash});
			return CacheManager::FormatHash(combined);
		}

		// === BC7 Encoding ===

		// Encodes RGBA8 pixel data to BC7 compressed blocks using bc7enc.
		// Returns the compressed data in outBuffer. Returns true on success.
		bool EncodeToBC7(const uint8_t* rgbaData, const uint32_t width, const uint32_t height, std::vector<uint8_t>& outBuffer)
		{
			static std::once_flag s_bc7InitFlag;
			std::call_once(s_bc7InitFlag, bc7enc_compress_block_init);

			const uint32_t blocksX = (width + BC7_BLOCK_DIM - 1) / BC7_BLOCK_DIM;
			const uint32_t blocksY = (height + BC7_BLOCK_DIM - 1) / BC7_BLOCK_DIM;
			const size_t   totalBlocks = static_cast<size_t>(blocksX) * blocksY;

			outBuffer.resize(totalBlocks * BC7_BLOCK_SIZE);

			bc7enc_compress_block_params params;
			bc7enc_compress_block_params_init(&params);
			params.m_uber_level = 1;	// Fast encoding (0-4, higher = slower/better quality)
			params.m_max_partitions_mode = 16;

			// Process each 4x4 block
			for (uint32_t by = 0; by < blocksY; ++by)
			{
				for (uint32_t bx = 0; bx < blocksX; ++bx)
				{
					// Gather 4x4 pixels (with edge clamping for non-multiple-of-4 sizes)
					uint8_t blockPixels[BC7_BLOCK_DIM * BC7_BLOCK_DIM * 4];

					for (uint32_t py = 0; py < BC7_BLOCK_DIM; ++py)
					{
						for (uint32_t px = 0; px < BC7_BLOCK_DIM; ++px)
						{
							const uint32_t srcX = std::min(bx * BC7_BLOCK_DIM + px, width - 1);
							const uint32_t srcY = std::min(by * BC7_BLOCK_DIM + py, height - 1);
							const size_t  srcIdx = (static_cast<size_t>(srcY) * width + srcX) * 4;
							const size_t  dstIdx = (py * BC7_BLOCK_DIM + px) * 4;

							blockPixels[dstIdx + 0] = rgbaData[srcIdx + 0];
							blockPixels[dstIdx + 1] = rgbaData[srcIdx + 1];
							blockPixels[dstIdx + 2] = rgbaData[srcIdx + 2];
							blockPixels[dstIdx + 3] = rgbaData[srcIdx + 3];
						}
					}

					uint8_t* blockDst = outBuffer.data() + (static_cast<size_t>(by) * blocksX + bx) * BC7_BLOCK_SIZE;
					bc7enc_compress_block(blockDst, blockPixels, &params);
				}
			}

			return true;
		}

		// === KTX2 Container for BC7 ===

		// Creates a KTX2 file containing BC7 compressed data.
		bool CreateKtx2FromBC7(const std::vector<uint8_t>& bc7Data, const uint32_t width, const uint32_t height, const ETextureColorSpace colorSpace, std::vector<uint8_t>& outBuffer)
		{
			ktxTextureCreateInfo createInfo{};
			createInfo.vkFormat = (colorSpace == ETextureColorSpace::SRGB) ? VK_FORMAT_BC7_SRGB_BLOCK : VK_FORMAT_BC7_UNORM_BLOCK;
			createInfo.baseWidth = width;
			createInfo.baseHeight = height;
			createInfo.baseDepth = 1;
			createInfo.numDimensions = 2;
			createInfo.numLevels = 1;
			createInfo.numLayers = 1;
			createInfo.numFaces = 1;
			createInfo.isArray = KTX_FALSE;
			createInfo.generateMipmaps = KTX_FALSE;

			ktxTexture2* ktxTex = nullptr;
			KTX_error_code result = ktxTexture2_Create(&createInfo, KTX_TEXTURE_CREATE_ALLOC_STORAGE, &ktxTex);
			if (result != KTX_SUCCESS || !ktxTex)
			{
				Logger::Log<WARNING>("Failed to create KTX2 for BC7: {}", ktxErrorString(result));
				return false;
			}

			ktxTexture* baseTex = reinterpret_cast<ktxTexture*>(ktxTex);

			result = ktxTexture_SetImageFromMemory(baseTex, 0, 0, 0, bc7Data.data(), bc7Data.size());
			if (result != KTX_SUCCESS)
			{
				Logger::Log<WARNING>("Failed to set BC7 data in KTX2: {}", ktxErrorString(result));
				ktxTexture_Destroy(baseTex);
				return false;
			}

			ktx_size_t ktxDataSize = 0;
			ktx_uint8_t* ktxData = nullptr;
			result = ktxTexture_WriteToMemory(baseTex, &ktxData, &ktxDataSize);
			if (result != KTX_SUCCESS || !ktxData || ktxDataSize == 0)
			{
				Logger::Log<WARNING>("Failed to write KTX2 to memory: {}", ktxErrorString(result));
				ktxTexture_Destroy(baseTex);
				return false;
			}

			outBuffer.resize(ktxDataSize);
			std::memcpy(outBuffer.data(), ktxData, ktxDataSize);

			ktxTexture_Destroy(baseTex);
			free(ktxData);
			return true;
		}

		// Extracts BC7 data from a KTX2 file in memory.
		bool ExtractBC7FromKtx2(const std::vector<uint8_t>& ktx2Data, ImportedTexture& outTexture)
		{
			ktxTexture2* ktxTex = nullptr;
			const KTX_error_code result = ktxTexture2_CreateFromMemory(
				ktx2Data.data(), ktx2Data.size(),
				KTX_TEXTURE_CREATE_LOAD_IMAGE_DATA_BIT,
				&ktxTex
			);

			if (result != KTX_SUCCESS || !ktxTex)
			{
				Logger::Log<WARNING>("Failed to load KTX2 from memory: {}", ktxErrorString(result));
				return false;
			}

			ktxTexture* baseTex = reinterpret_cast<ktxTexture*>(ktxTex);

			outTexture.width = ktxTex->baseWidth;
			outTexture.height = ktxTex->baseHeight;
			outTexture.channels = 4;
			outTexture.format = EImportedTextureFormat::BC7;
			outTexture.isCompressed = true;
			outTexture.isSRGB = (ktxTex->vkFormat == VK_FORMAT_BC7_SRGB_BLOCK);

			const ktx_size_t imageSize = ktxTexture_GetImageSize(baseTex, 0);
			outTexture.size = static_cast<uint32_t>(imageSize);
			outTexture.data.resize(imageSize);

			ktx_size_t offset;
			const KTX_error_code offsetResult = ktxTexture_GetImageOffset(baseTex, 0, 0, 0, &offset);
			if (offsetResult != KTX_SUCCESS)
			{
				Logger::Log<WARNING>("Failed to get KTX2 image offset: {}", ktxErrorString(offsetResult));
				ktxTexture_Destroy(baseTex);
				return false;
			}

			std::memcpy(outTexture.data.data(), ktxTexture_GetData(baseTex) + offset, imageSize);
			ktxTexture_Destroy(baseTex);
			return true;
		}

		// Loads a KTX2 file that contains BC7 data directly (no transcode needed).
		bool LoadBC7Ktx2File(const std::string& path, ImportedTexture& outTexture)
		{
			ktxTexture2* ktxTex = nullptr;
			const KTX_error_code result = ktxTexture2_CreateFromNamedFile(
				path.c_str(),
				KTX_TEXTURE_CREATE_LOAD_IMAGE_DATA_BIT,
				&ktxTex
			);

			if (result != KTX_SUCCESS || !ktxTex)
			{
				Logger::Log<WARNING>("Failed to load KTX2 file: {}", ktxErrorString(result));
				return false;
			}

			// Check if it's already BC7
			if (ktxTex->vkFormat == VK_FORMAT_BC7_SRGB_BLOCK || ktxTex->vkFormat == VK_FORMAT_BC7_UNORM_BLOCK)
			{
				ktxTexture* baseTex = reinterpret_cast<ktxTexture*>(ktxTex);

				outTexture.width = ktxTex->baseWidth;
				outTexture.height = ktxTex->baseHeight;
				outTexture.channels = 4;
				outTexture.format = EImportedTextureFormat::BC7;
				outTexture.isCompressed = true;
				outTexture.isSRGB = (ktxTex->vkFormat == VK_FORMAT_BC7_SRGB_BLOCK);

				const ktx_size_t imageSize = ktxTexture_GetImageSize(baseTex, 0);
				outTexture.size = static_cast<uint32_t>(imageSize);
				outTexture.data.resize(imageSize);

				ktx_size_t offset;
				ktxTexture_GetImageOffset(baseTex, 0, 0, 0, &offset);
				std::memcpy(outTexture.data.data(), ktxTexture_GetData(baseTex) + offset, imageSize);

				ktxTexture_Destroy(baseTex);
				return true;
			}

			// Not BC7 - needs transcoding (Basis source). Transcode to RGBA8 for now.
			if (ktxTexture2_NeedsTranscoding(ktxTex))
			{
				const KTX_error_code transcodeResult = ktxTexture2_TranscodeBasis(ktxTex, KTX_TTF_RGBA32, 0);
				if (transcodeResult != KTX_SUCCESS)
				{
					Logger::Log<WARNING>("Failed to transcode KTX2: {}", ktxErrorString(transcodeResult));
					ktxTexture_Destroy(reinterpret_cast<ktxTexture*>(ktxTex));
					return false;
				}
			}

			ktxTexture* baseTex = reinterpret_cast<ktxTexture*>(ktxTex);
			outTexture.width = ktxTex->baseWidth;
			outTexture.height = ktxTex->baseHeight;
			outTexture.channels = 4;
			outTexture.format = EImportedTextureFormat::RGBA8;
			outTexture.isCompressed = false;

			const ktx_size_t imageSize = ktxTexture_GetImageSize(baseTex, 0);
			outTexture.size = static_cast<uint32_t>(imageSize);
			outTexture.data.resize(imageSize);

			ktx_size_t offset;
			ktxTexture_GetImageOffset(baseTex, 0, 0, 0, &offset);
			std::memcpy(outTexture.data.data(), ktxTexture_GetData(baseTex) + offset, imageSize);

			ktxTexture_Destroy(baseTex);
			return true;
		}
	}

	void DownsampleHalfRGBA(const uint8_t* src, const uint32_t srcW, const uint32_t srcH, std::vector<uint8_t>& dst, uint32_t& dstW, uint32_t& dstH)
	{
		dstW = std::max(1u, srcW / 2);
		dstH = std::max(1u, srcH / 2);
		dst.resize(static_cast<size_t>(dstW) * dstH * 4);

		for (uint32_t y = 0; y < dstH; ++y)
		{
			const uint32_t y0 = y * 2;
			const uint32_t y1 = std::min(y0 + 1, srcH - 1);
			for (uint32_t x = 0; x < dstW; ++x)
			{
				const uint32_t x0 = x * 2;
				const uint32_t x1 = std::min(x0 + 1, srcW - 1);

				const uint8_t* p00 = src + (static_cast<size_t>(y0) * srcW + x0) * 4;
				const uint8_t* p10 = src + (static_cast<size_t>(y0) * srcW + x1) * 4;
				const uint8_t* p01 = src + (static_cast<size_t>(y1) * srcW + x0) * 4;
				const uint8_t* p11 = src + (static_cast<size_t>(y1) * srcW + x1) * 4;

				uint8_t* out = dst.data() + (static_cast<size_t>(y) * dstW + x) * 4;
				for (int c = 0; c < 4; ++c)
				{
					const uint32_t sum = static_cast<uint32_t>(p00[c]) + p10[c] + p01[c] + p11[c];
					out[c] = static_cast<uint8_t>((sum + 2) >> 2);
				}
			}
		}
	}

	ImportedTexture TextureImporter::Import(const TextureImportInfo& input)
	{
		const std::string resolvedPath = AssetPath::Resolve(input.path);
		const std::filesystem::path pathObj(resolvedPath);
		const bool		  isKtxSource = IsKtxExtension(pathObj);

		ImportedTexture texture;

		// === Cache lookup ===
		const std::string cacheKey = ComputeTextureCacheKey(resolvedPath, input.maxDimension, input.colorSpace);
		std::mutex&		  keyMutex = CacheManager::GetKeyMutex("Textures", cacheKey);
		std::lock_guard<std::mutex> keyLock(keyMutex);

		if (CacheManager::IsEnabled())
		{
			bool cacheHit = false;
			bool usedFastPath = false;
			const bool opened = CacheManager::TryReadStream("Textures", cacheKey, "ktx2", [&](std::ifstream& file, const size_t payloadSize) -> bool {
				const std::streampos payloadStart = file.tellg();
				uint8_t				 headerBuf[104];
				if (payloadSize >= sizeof(headerBuf))
				{
					file.read(reinterpret_cast<char*>(headerBuf), static_cast<std::streamsize>(sizeof(headerBuf)));
					Bc7Ktx2HeaderInfo info{};
					if (file && ParseUncompressedBC7Ktx2Header(headerBuf, payloadSize, info))
					{
						file.seekg(payloadStart + static_cast<std::streamoff>(info.dataOffset), std::ios::beg);
						ImportedTexture fastTexture{};
						fastTexture.width = info.width;
						fastTexture.height = info.height;
						fastTexture.channels = 4;
						fastTexture.format = EImportedTextureFormat::BC7;
						fastTexture.isCompressed = true;
						fastTexture.isSRGB = info.isSRGB;
						fastTexture.size = static_cast<uint32_t>(info.dataSize);
						fastTexture.data.resize(static_cast<size_t>(info.dataSize));
						file.read(reinterpret_cast<char*>(fastTexture.data.data()), static_cast<std::streamsize>(info.dataSize));
						if (file)
						{
							texture = std::move(fastTexture);
							cacheHit = true;
							usedFastPath = true;
							return true;
						}
					}
				}

				// Fallback for non-fast-path KTX2 payloads (e.g. supercompressed or multi-level).
				file.clear();
				file.seekg(payloadStart, std::ios::beg);
				std::vector<uint8_t> cachedData(payloadSize);
				file.read(reinterpret_cast<char*>(cachedData.data()), static_cast<std::streamsize>(payloadSize));
				if (!file)
					return false;
				if (ExtractBC7FromKtx2(cachedData, texture))
				{
					cacheHit = true;
					return true;
				}
				return false;
			});

			if (cacheHit)
			{
				Logger::Log<INFO>("Texture cache hit (BC7{}): {} (key: {}, {}x{}, {} bytes)",
					usedFastPath ? ", direct" : "", resolvedPath, cacheKey, texture.width, texture.height, texture.size);
				return texture;
			}
			if (opened == false && std::filesystem::exists(CacheManager::GetCachePath("Textures", cacheKey, "ktx2")))
				Logger::Log<WARNING>("Texture cache entry invalid, redecoding: {}", resolvedPath);
		}

		// === Cache miss: load from source ===
		std::vector<uint8_t> rgbaData;
		uint32_t			 width = 0, height = 0;

		if (isKtxSource)
		{
			// Load KTX2 file - may already be BC7 or need transcode
			if (!LoadBC7Ktx2File(resolvedPath, texture))
				throw std::runtime_error("Failed to load KTX texture: " + resolvedPath);

			// If already BC7, return directly
			if (texture.isCompressed)
			{
				Logger::Log<INFO>("Loaded BC7 KTX2 directly: {} ({}x{})", resolvedPath, texture.width, texture.height);
				return texture;
			}

			// Was transcoded to RGBA8, continue to BC7 encoding below
			rgbaData = std::move(texture.data);
			width = texture.width;
			height = texture.height;
		}
		else
		{
			// Standard image loading via stb_image
			int w, h;
			uint8_t* pixels = stbi_load(resolvedPath.c_str(), &w, &h, nullptr, STBI_rgb_alpha);

			if (!pixels)
			{
				std::stringstream ss;
				ss << "Failed to load texture image from path: " << resolvedPath << " - " << stbi_failure_reason() << std::endl;
				throw std::runtime_error(ss.str());
			}

			width = static_cast<uint32_t>(w);
			height = static_cast<uint32_t>(h);
			const size_t rgbaSize = static_cast<size_t>(width) * height * 4;
			rgbaData.resize(rgbaSize);
			std::memcpy(rgbaData.data(), pixels, rgbaSize);
			stbi_image_free(pixels);

			// Apply downsampling if needed
			while (input.maxDimension > 0 && (width > input.maxDimension || height > input.maxDimension))
			{
				std::vector<uint8_t> downsampled;
				uint32_t nextW = 0, nextH = 0;
				DownsampleHalfRGBA(rgbaData.data(), width, height, downsampled, nextW, nextH);
				rgbaData = std::move(downsampled);
				width = nextW;
				height = nextH;
			}
		}

		// === Encode to BC7 ===
		std::vector<uint8_t> bc7Data;
		if (!EncodeToBC7(rgbaData.data(), width, height, bc7Data))
			throw std::runtime_error("Failed to encode texture to BC7: " + resolvedPath);

		texture.width = width;
		texture.height = height;
		texture.channels = 4;
		texture.size = static_cast<uint32_t>(bc7Data.size());
		texture.data = std::move(bc7Data);
		texture.format = EImportedTextureFormat::BC7;
		texture.isCompressed = true;
		texture.isSRGB = (input.colorSpace == ETextureColorSpace::SRGB);

		// === Store in cache as KTX2/BC7 ===
		if (CacheManager::IsEnabled() && !texture.data.empty())
		{
			std::vector<uint8_t> ktx2Data;
			if (CreateKtx2FromBC7(texture.data, width, height, input.colorSpace, ktx2Data))
			{
				if (CacheManager::TryWrite("Textures", cacheKey, "ktx2", ktx2Data.data(), ktx2Data.size()))
				{
					const size_t rawSize = static_cast<size_t>(width) * height * 4;
					const float compressionRatio = static_cast<float>(rawSize) / static_cast<float>(texture.size);
					Logger::Log<INFO>("Texture cached as BC7: {} (key: {}, {}x{}, ratio: {:.1f}:1)",
						resolvedPath, cacheKey, width, height, compressionRatio);
				}
			}
		}

		return texture;
	};
}
