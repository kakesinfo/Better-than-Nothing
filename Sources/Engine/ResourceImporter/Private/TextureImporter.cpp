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
#include <ResourceImporter/Importer.hpp>
#include <ResourceImporter/ResourceImporter_Types.hpp>
#include <algorithm>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <ktx.h>
#include <sstream>
#include <stb_image.h>
#include <vector>

namespace BetterThanNothing
{
	namespace
	{
		constexpr uint32_t TEXTURE_CACHE_VERSION = 2; // Bumped: now stores KTX2 instead of raw RGBA

		// Checks if the file extension indicates a KTX texture
		bool IsKtxExtension(const std::filesystem::path& path)
		{
			std::string ext = path.extension().string();
			std::ranges::transform(ext, ext.begin(), [](const unsigned char c) { return static_cast<char>(std::tolower(c)); });
			return ext == ".ktx" || ext == ".ktx2";
		}

		// Computes the cache key for a texture based on source content and import parameters
		std::string ComputeTextureCacheKey(const std::string& resolvedPath, const uint32_t maxDimension)
		{
			const uint64_t sourceHash = CacheManager::HashFile(resolvedPath);
			const uint64_t paramHash  = CacheManager::CombineHashes({
				CacheManager::HashString(std::to_string(maxDimension)),
				CacheManager::HashString(std::to_string(TEXTURE_CACHE_VERSION)),
				CacheManager::HashString("ktx2-basis-etc1s")
			});
			const uint64_t combined = CacheManager::CombineHashes({sourceHash, paramHash});
			return CacheManager::FormatHash(combined);
		}

		// === KTX Helper Functions ===

		// Transcodes a KTX2 texture to RGBA8 and extracts the image data.
		// Returns true on success, false on failure.
		bool TranscodeKtxToRGBA(ktxTexture2* ktxTexture, ImportedTexture& outTexture)
		{
			if (ktxTexture2_NeedsTranscoding(ktxTexture))
			{
				const KTX_error_code result = ktxTexture2_TranscodeBasis(ktxTexture, KTX_TF_RGBA32, 0);
				if (result != KTX_SUCCESS)
				{
					Logger::Log<WARNING>("Failed to transcode KTX2 texture: {}", ktxErrorString(result));
					return false;
				}
			}

			outTexture.width = ktxTexture->baseWidth;
			outTexture.height = ktxTexture->baseHeight;
			outTexture.channels = 4;
			outTexture.size = outTexture.width * outTexture.height * outTexture.channels;

			const ktx_size_t imageSize = ktxTexture_GetImageSize(ktxTexture(ktxTexture), 0);
			if (imageSize != outTexture.size)
			{
				// Size mismatch - may happen with different formats, try to copy what we can
				outTexture.size = static_cast<uint32_t>(imageSize);
			}

			outTexture.data.resize(outTexture.size);
			ktx_size_t offset;
			const KTX_error_code result = ktxTexture_GetImageOffset(ktxTexture(ktxTexture), 0, 0, 0, &offset);
			if (result != KTX_SUCCESS)
			{
				Logger::Log<WARNING>("Failed to get KTX image offset: {}", ktxErrorString(result));
				return false;
			}

			std::memcpy(outTexture.data.data(), ktxTexture_GetData(ktxTexture(ktxTexture)) + offset, outTexture.size);
			return true;
		}

		// Loads a KTX/KTX2 file and transcodes to RGBA8.
		bool LoadKtxTexture(const std::string& path, ImportedTexture& outTexture)
		{
			ktxTexture2* ktxTexture = nullptr;
			KTX_error_code result = ktxTexture2_CreateFromNamedFile(
				path.c_str(),
				KTX_TEXTURE_CREATE_LOAD_IMAGE_DATA_BIT,
				&ktxTexture
			);

			if (result != KTX_SUCCESS || !ktxTexture)
			{
				Logger::Log<WARNING>("Failed to load KTX texture from {}: {}", path, ktxErrorString(result));
				return false;
			}

			const bool success = TranscodeKtxToRGBA(ktxTexture, outTexture);
			ktxTexture_Destroy(ktxTexture(ktxTexture));
			return success;
		}

		// Creates a KTX2 texture from RGBA8 data and compresses it with Basis Universal (ETC1S).
		// Returns the KTX2 file data in outBuffer. Returns true on success.
		bool CreateCompressedKtx2(const ImportedTexture& texture, std::vector<uint8_t>& outBuffer, const bool useUastc = false)
		{
			ktxTextureCreateInfo createInfo{};
			createInfo.vkFormat = VK_FORMAT_R8G8B8A8_SRGB;
			createInfo.baseWidth = texture.width;
			createInfo.baseHeight = texture.height;
			createInfo.baseDepth = 1;
			createInfo.numDimensions = 2;
			createInfo.numLevels = 1;
			createInfo.numLayers = 1;
			createInfo.numFaces = 1;
			createInfo.isArray = KTX_FALSE;
			createInfo.generateMipmaps = KTX_FALSE;

			ktxTexture2* ktxTexture = nullptr;
			KTX_error_code result = ktxTexture2_Create(
				&createInfo,
				KTX_TEXTURE_CREATE_ALLOC_STORAGE,
				&ktxTexture
			);

			if (result != KTX_SUCCESS || !ktxTexture)
			{
				Logger::Log<WARNING>("Failed to create KTX2 texture: {}", ktxErrorString(result));
				return false;
			}

			// Copy RGBA data into the KTX texture
			result = ktxTexture_SetImageFromMemory(
				ktxTexture(ktxTexture),
				0, // level
				0, // layer
				0, // faceSlice
				texture.data.data(),
				texture.size
			);

			if (result != KTX_SUCCESS)
			{
				Logger::Log<WARNING>("Failed to set KTX image data: {}", ktxErrorString(result));
				ktxTexture_Destroy(ktxTexture(ktxTexture));
				return false;
			}

			// Compress with Basis Universal
			if (useUastc)
			{
				ktxBasisParams params{};
				params.structSize = sizeof(ktxBasisParams);
				params.threadCount = 0; // Auto-detect
				params.compressionLevel = KTX_ETC1S_DEFAULT_COMPRESSION_LEVEL;
				params.qualityLevel = KTX_BASIS_DEFAULT_QUALITY_LEVEL;
				params.uastc = KTX_TRUE;
				params.uastcFlags = KTX_PACK_UASTC_LEVEL_DEFAULT;
				params.uastcRdoThreshold = 1.0f;

				result = ktxTexture2_CompressBasisEx(ktxTexture, &params);
			}
			else
			{
				// ETC1S: smaller files, faster encoding
				ktxBasisParams params{};
				params.structSize = sizeof(ktxBasisParams);
				params.threadCount = 0;
				params.compressionLevel = KTX_ETC1S_DEFAULT_COMPRESSION_LEVEL;
				params.qualityLevel = KTX_BASIS_DEFAULT_QUALITY_LEVEL;
				params.uastc = KTX_FALSE;

				result = ktxTexture2_CompressBasisEx(ktxTexture, &params);
			}

			if (result != KTX_SUCCESS)
			{
				Logger::Log<WARNING>("Failed to compress KTX2 with Basis: {}", ktxErrorString(result));
				ktxTexture_Destroy(ktxTexture(ktxTexture));
				return false;
			}

			// Write to memory
			ktx_size_t ktxDataSize = 0;
			ktx_uint8_t* ktxData = nullptr;
			result = ktxTexture_WriteToMemory(
				ktxTexture(ktxTexture),
				&ktxData,
				&ktxDataSize
			);

			if (result != KTX_SUCCESS || !ktxData || ktxDataSize == 0)
			{
				Logger::Log<WARNING>("Failed to write KTX2 to memory: {}", ktxErrorString(result));
				ktxTexture_Destroy(ktxTexture(ktxTexture));
				return false;
			}

			outBuffer.resize(ktxDataSize);
			std::memcpy(outBuffer.data(), ktxData, ktxDataSize);

			ktxTexture_Destroy(ktxTexture(ktxTexture));
			free(ktxData);
			return true;
		}

		// Reads a KTX2 file from a memory buffer and transcodes to RGBA8.
		bool LoadKtx2FromMemory(const std::vector<uint8_t>& buffer, ImportedTexture& outTexture)
		{
			ktxTexture2* ktxTexture = nullptr;
			const KTX_error_code result = ktxTexture2_CreateFromMemory(
				buffer.data(),
				buffer.size(),
				KTX_TEXTURE_CREATE_LOAD_IMAGE_DATA_BIT,
				&ktxTexture
			);

			if (result != KTX_SUCCESS || !ktxTexture)
			{
				Logger::Log<WARNING>("Failed to create KTX2 from memory: {}", ktxErrorString(result));
				return false;
			}

			const bool success = TranscodeKtxToRGBA(ktxTexture, outTexture);
			ktxTexture_Destroy(ktxTexture(ktxTexture));
			return success;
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
		const std::string cacheKey = ComputeTextureCacheKey(resolvedPath, input.maxDimension);
		std::mutex&		  keyMutex = CacheManager::GetKeyMutex("Textures", cacheKey);
		std::lock_guard<std::mutex> keyLock(keyMutex);

		if (CacheManager::IsEnabled())
		{
			std::vector<uint8_t> cachedData;
			if (CacheManager::TryRead("Textures", cacheKey, "ktx2", cachedData))
			{
				// Cache stores KTX2-compressed data, transcode to RGBA8
				if (LoadKtx2FromMemory(cachedData, texture))
				{
					Logger::Log<INFO>("Texture cache hit (KTX2): {} (key: {})", resolvedPath, cacheKey);
					return texture;
				}
				Logger::Log<WARNING>("Texture cache entry invalid KTX2, redecoding: {}", resolvedPath);
			}
		}

		// === Cache miss: load from source ===
		if (isKtxSource)
		{
			// Direct KTX/KTX2 file loading
			if (!LoadKtxTexture(resolvedPath, texture))
			{
				std::stringstream ss;
				ss << "Failed to load KTX texture from path: " << resolvedPath;
				throw std::runtime_error(ss.str());
			}
			Logger::Log<INFO>("Loaded KTX texture directly: {} ({}x{})", resolvedPath, texture.width, texture.height);
		}
		else
		{
			// Standard image loading via stb_image
			int width, height;
			uint8_t* pixels = stbi_load(resolvedPath.c_str(), &width, &height, nullptr, STBI_rgb_alpha);

			if (!pixels)
			{
				std::stringstream ss;
				ss << "Failed to load texture image from path: " << resolvedPath << " - " << stbi_failure_reason() << std::endl;
				throw std::runtime_error(ss.str());
			}

			texture.width = static_cast<uint32_t>(width);
			texture.height = static_cast<uint32_t>(height);
			texture.channels = STBI_rgb_alpha;
			texture.size = texture.width * texture.height * texture.channels;

			texture.data.resize(texture.size);
			std::memcpy(texture.data.data(), pixels, texture.size);

			stbi_image_free(pixels);

			// Apply downsampling if needed
			while (input.maxDimension > 0 && (texture.width > input.maxDimension || texture.height > input.maxDimension))
			{
				std::vector<uint8_t> downsampled;
				uint32_t			 nextW = 0;
				uint32_t			 nextH = 0;
				DownsampleHalfRGBA(texture.data.data(), texture.width, texture.height, downsampled, nextW, nextH);
				texture.data = std::move(downsampled);
				texture.width = nextW;
				texture.height = nextH;
				texture.size = static_cast<uint32_t>(texture.data.size());
			}
		}

		// === Store in cache as compressed KTX2 ===
		if (CacheManager::IsEnabled() && !texture.data.empty())
		{
			std::vector<uint8_t> ktx2Data;
			// Use ETC1S for cache (smaller files, good quality for most textures)
			if (CreateCompressedKtx2(texture, ktx2Data, false))
			{
				if (CacheManager::TryWrite("Textures", cacheKey, "ktx2", ktx2Data.data(), ktx2Data.size()))
				{
					const float compressionRatio = static_cast<float>(texture.size) / static_cast<float>(ktx2Data.size());
					Logger::Log<INFO>("Texture cached as KTX2 (ETC1S): {} (key: {}, {}x{}, ratio: {:.1f}:1)",
						resolvedPath, cacheKey, texture.width, texture.height, compressionRatio);
				}
			}
			else
			{
				Logger::Log<WARNING>("Failed to compress texture for cache: {}", resolvedPath);
			}
		}

		return texture;
	};
}
