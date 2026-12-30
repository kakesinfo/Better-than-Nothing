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

#include <Common/AssetPath.hpp>
#include <Common/CacheManager.hpp>
#include <Common/Logger.hpp>
#include <array>
#include <fstream>
#include <unordered_map>

namespace BetterThanNothing
{
	std::filesystem::path CacheManager::s_cacheRoot;
	std::mutex			  CacheManager::s_cacheConfigMutex;
	std::atomic<bool>	  CacheManager::s_enabled{true};

	namespace
	{
		// Cache file header: magic + key hash + data size
		struct CacheFileHeader
		{
			uint32_t magic;
			uint64_t keyHash;
			uint64_t dataSize;
		};

		constexpr uint32_t CACHE_FILE_MAGIC = 0x4E554842; // "BTHN" in little-endian

		std::mutex						 g_keyMutexesMutex;
		std::unordered_map<std::string, std::unique_ptr<std::mutex>> g_keyMutexes;
	}

	std::filesystem::path CacheManager::GetCacheRoot()
	{
		std::lock_guard lock(s_cacheConfigMutex);
		if (s_cacheRoot.empty())
		{
			const std::string projectRoot = AssetPath::GetProjectRoot();
			if (!projectRoot.empty())
				s_cacheRoot = std::filesystem::path(projectRoot) / "Cache";
			else
				s_cacheRoot = std::filesystem::current_path() / "Cache";
		}
		return s_cacheRoot;
	}

	void CacheManager::SetCacheRoot(const std::string& path)
	{
		std::lock_guard lock(s_cacheConfigMutex);
		s_cacheRoot = path.empty() ? std::filesystem::path() : std::filesystem::path(path);
	}

	void CacheManager::SetEnabled(const bool enabled)
	{
		s_enabled.store(enabled, std::memory_order_relaxed);
	}

	bool CacheManager::IsEnabled()
	{
		return s_enabled.load(std::memory_order_relaxed);
	}

	uint64_t CacheManager::HashData(const void* data, const size_t size)
	{
		// FNV-1a 64-bit hash
		constexpr uint64_t FNV_OFFSET = 14695981039346656037ULL;
		constexpr uint64_t FNV_PRIME  = 1099511628211ULL;

		uint64_t		  hash = FNV_OFFSET;
		const uint8_t* bytes = static_cast<const uint8_t*>(data);
		for (size_t i = 0; i < size; ++i)
		{
			hash ^= bytes[i];
			hash *= FNV_PRIME;
		}
		return hash;
	}

	uint64_t CacheManager::HashString(const std::string& str)
	{
		return HashData(str.data(), str.size());
	}

	uint64_t CacheManager::CombineHashes(std::initializer_list<uint64_t> hashes)
	{
		uint64_t result = 0;
		for (const uint64_t h : hashes)
		{
			// Boost-style hash combine
			result ^= h + 0x9e3779b9 + (result << 6) + (result >> 2);
		}
		return result;
	}

	uint64_t CacheManager::HashFile(const std::filesystem::path& path)
	{
		std::ifstream file(path, std::ios::binary);
		if (!file.is_open())
			return 0;

		constexpr uint64_t FNV_OFFSET = 14695981039346656037ULL;
		constexpr uint64_t FNV_PRIME = 1099511628211ULL;

		uint64_t					   hash = FNV_OFFSET;
		std::array<uint8_t, 65536>	   buffer{};
		uint64_t					   totalBytes = 0;

		while (file)
		{
			file.read(reinterpret_cast<char*>(buffer.data()), static_cast<std::streamsize>(buffer.size()));
			const std::streamsize bytesRead = file.gcount();
			if (bytesRead <= 0)
				break;

			totalBytes += static_cast<uint64_t>(bytesRead);
			for (std::streamsize i = 0; i < bytesRead; ++i)
			{
				hash ^= buffer[static_cast<size_t>(i)];
				hash *= FNV_PRIME;
			}
		}

		if (totalBytes == 0 || (file.bad()))
			return 0;

		return hash;
	}

	std::string CacheManager::FormatHash(const uint64_t hash)
	{
		char	   buffer[17];
		snprintf(buffer, sizeof(buffer), "%016llx", static_cast<unsigned long long>(hash));
		return std::string(buffer, 16);
	}

	std::filesystem::path CacheManager::GetCachePath(const std::string& category, const std::string& key, const std::string& extension)
	{
		std::filesystem::path path = GetCacheRoot() / category;
		std::string			  filename = key;
		if (!extension.empty())
		{
			if (extension[0] != '.')
				filename += '.';
			filename += extension;
		}
		return path / filename;
	}

	bool CacheManager::TryRead(const std::string& category, const std::string& key, const std::string& extension, std::vector<uint8_t>& outData)
	{
		if (!s_enabled)
			return false;

		const std::filesystem::path path = GetCachePath(category, key, extension);
		std::error_code			   ec;
		if (!std::filesystem::exists(path, ec))
			return false;

		std::ifstream file(path, std::ios::ate | std::ios::binary);
		if (!file.is_open())
			return false;

		const std::streampos endPos = file.tellg();
		if (endPos < static_cast<std::streampos>(sizeof(CacheFileHeader)))
		{
			Logger::Log<WARNING>("Cache entry truncated (too small): {}", path.string());
			return false;
		}

		const auto fileSize = static_cast<size_t>(endPos);
		file.seekg(0, std::ios::beg);

		CacheFileHeader header{};
		file.read(reinterpret_cast<char*>(&header), sizeof(header));
		if (!file)
		{
			Logger::Log<WARNING>("Cache entry unreadable header: {}", path.string());
			return false;
		}

		if (header.magic != CACHE_FILE_MAGIC)
		{
			Logger::Log<WARNING>("Cache entry invalid magic: {}", path.string());
			return false;
		}

		const uint64_t expectedKeyHash = HashString(category + "/" + key + extension);
		if (header.keyHash != expectedKeyHash)
		{
			Logger::Log<WARNING>("Cache entry key mismatch: {}", path.string());
			return false;
		}

		if (header.dataSize == 0 || header.dataSize > fileSize - sizeof(CacheFileHeader))
		{
			Logger::Log<WARNING>("Cache entry invalid data size: {}", path.string());
			return false;
		}

		outData.resize(static_cast<size_t>(header.dataSize));
		file.read(reinterpret_cast<char*>(outData.data()), static_cast<std::streamsize>(header.dataSize));
		if (!file)
		{
			Logger::Log<WARNING>("Cache entry truncated data: {}", path.string());
			outData.clear();
			return false;
		}

		return true;
	}

	bool CacheManager::TryWrite(const std::string& category, const std::string& key, const std::string& extension, const void* data, const size_t size)
	{
		if (!s_enabled || size == 0)
			return false;

		const std::filesystem::path path = GetCachePath(category, key, extension);
		std::error_code			   ec;
		std::filesystem::create_directories(path.parent_path(), ec);
		if (ec)
		{
			Logger::Log<WARNING>("Failed to create cache directory {}: {}", path.parent_path().string(), ec.message());
			return false;
		}

		// Write to a unique temporary file first, then atomically rename
		const std::filesystem::path tempPath = path.string() + ".tmp." + std::to_string(reinterpret_cast<uintptr_t>(&data));

		{
			std::ofstream file(tempPath, std::ios::binary | std::ios::trunc);
			if (!file.is_open())
			{
				Logger::Log<WARNING>("Failed to open cache temp file: {}", tempPath.string());
				return false;
			}

			CacheFileHeader header{};
			header.magic = CACHE_FILE_MAGIC;
			header.keyHash = HashString(category + "/" + key + extension);
			header.dataSize = size;

			file.write(reinterpret_cast<const char*>(&header), sizeof(header));
			file.write(reinterpret_cast<const char*>(data), static_cast<std::streamsize>(size));
			if (!file)
			{
				Logger::Log<WARNING>("Failed to write cache temp file: {}", tempPath.string());
				file.close();
				std::filesystem::remove(tempPath, ec);
				return false;
			}
		}

		// Atomic rename (overwrites existing on POSIX, may fail on Windows if target exists)
		std::filesystem::rename(tempPath, path, ec);
		if (ec)
		{
			// On Windows, rename fails if target exists; remove and retry
			std::filesystem::remove(path, ec);
			ec.clear();
			std::filesystem::rename(tempPath, path, ec);
			if (ec)
			{
				Logger::Log<WARNING>("Failed to rename cache file {} -> {}: {}", tempPath.string(), path.string(), ec.message());
				std::filesystem::remove(tempPath, ec);
				return false;
			}
		}

		return true;
	}

	void CacheManager::Invalidate(const std::string& category, const std::string& key, const std::string& extension)
	{
		const std::filesystem::path path = GetCachePath(category, key, extension);
		std::error_code			   ec;
		std::filesystem::remove(path, ec);
	}

	std::mutex& CacheManager::GetKeyMutex(const std::string& category, const std::string& key)
	{
		const std::string fullKey = category + "/" + key;
		std::lock_guard<std::mutex> lock(g_keyMutexesMutex);
		auto& mtx = g_keyMutexes[fullKey];
		if (!mtx)
			mtx = std::make_unique<std::mutex>();
		return *mtx;
	}
}
