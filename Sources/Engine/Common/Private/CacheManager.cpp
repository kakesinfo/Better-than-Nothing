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
#include <chrono>
#include <cstring>
#include <fstream>
#include <shared_mutex>
#include <unordered_map>
#include <vector>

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
		constexpr uint32_t FILE_HASH_INDEX_MAGIC = 0x48494642u; // "BFIH" in little-endian
		constexpr uint32_t FILE_HASH_INDEX_VERSION = 1u;
		constexpr uint32_t MAX_FILE_HASH_ENTRIES = 1000000u;
		constexpr uint32_t MAX_FILE_HASH_PATH_LEN = 65536u;
		constexpr auto	   RACY_CLEAN_WINDOW = std::chrono::seconds(2);

		struct FileHashIndexHeader
		{
			uint32_t magic;
			uint32_t version;
			uint32_t entryCount;
			uint32_t reserved;
		};

		struct FileHashEntry
		{
			uint64_t fileSize = 0;
			int64_t	 mtimeNs = 0;
			uint64_t contentHash = 0;
		};

		struct FileHashIndex
		{
			std::shared_mutex							   mutex;
			std::filesystem::path						   loadedRoot;
			bool										   loaded = false;
			bool										   dirty = false;
			std::unordered_map<std::string, FileHashEntry> entries;
		};

		FileHashIndex& GetFileHashIndex()
		{
			static FileHashIndex s_index;
			return s_index;
		}

		std::atomic<uint64_t> g_tempFileSeq{0};

		void LoadFileHashIndexUnlocked(FileHashIndex& index, const std::filesystem::path& cacheRoot)
		{
			index.entries.clear();
			index.dirty = false;
			index.loadedRoot = cacheRoot;
			index.loaded = true;

			const std::filesystem::path indexPath = cacheRoot / "file_hashes.bin";
			std::error_code				ec;
			if (!std::filesystem::exists(indexPath, ec))
				return;

			std::ifstream file(indexPath, std::ios::binary | std::ios::ate);
			if (!file.is_open())
				return;

			const std::streampos endPos = file.tellg();
			if (endPos < static_cast<std::streampos>(sizeof(FileHashIndexHeader)))
				return;

			const auto totalSize = static_cast<size_t>(endPos);
			file.seekg(0, std::ios::beg);

			FileHashIndexHeader header{};
			if (!file.read(reinterpret_cast<char*>(&header), sizeof(header)))
				return;

			if (header.magic != FILE_HASH_INDEX_MAGIC || header.version != FILE_HASH_INDEX_VERSION || header.entryCount > MAX_FILE_HASH_ENTRIES)
				return;

			std::unordered_map<std::string, FileHashEntry> parsed;
			parsed.reserve(header.entryCount);

			size_t offset = sizeof(FileHashIndexHeader);
			for (uint32_t i = 0; i < header.entryCount; ++i)
			{
				if (totalSize - offset < sizeof(uint32_t))
					return;

				uint32_t pathLen = 0;
				if (!file.read(reinterpret_cast<char*>(&pathLen), sizeof(pathLen)))
					return;
				offset += sizeof(uint32_t);

				if (pathLen == 0 || pathLen > MAX_FILE_HASH_PATH_LEN || totalSize - offset < pathLen + sizeof(uint64_t) + sizeof(int64_t) + sizeof(uint64_t))
					return;

				std::string pathKey(pathLen, '\0');
				if (!file.read(pathKey.data(), static_cast<std::streamsize>(pathLen)))
					return;
				offset += pathLen;

				FileHashEntry entry{};
				if (!file.read(reinterpret_cast<char*>(&entry.fileSize), sizeof(entry.fileSize)) ||
					!file.read(reinterpret_cast<char*>(&entry.mtimeNs), sizeof(entry.mtimeNs)) ||
					!file.read(reinterpret_cast<char*>(&entry.contentHash), sizeof(entry.contentHash)))
					return;
				offset += sizeof(entry.fileSize) + sizeof(entry.mtimeNs) + sizeof(entry.contentHash);

				parsed[std::move(pathKey)] = entry;
			}

			if (offset != totalSize)
				return;

			index.entries = std::move(parsed);
		}

		uint64_t ComputeFileHashRaw(const std::filesystem::path& path, const uint64_t knownSize)
		{
			std::ifstream file(path, std::ios::binary);
			if (!file.is_open())
				return 0;

			constexpr uint64_t FNV_OFFSET = 14695981039346656037ULL;
			constexpr uint64_t FNV_PRIME = 1099511628211ULL;

			uint64_t hash = FNV_OFFSET;
			uint64_t totalBytes = 0;

			auto hashChunk = [&](const uint8_t* ptr, const std::streamsize count) {
				const uint8_t* end = ptr + count;
				while (ptr < end)
				{
					hash ^= *ptr++;
					hash *= FNV_PRIME;
				}
			};

			if (knownSize > 0 && knownSize <= 16384u)
			{
				uint8_t stackBuf[16384];
				while (file)
				{
					file.read(reinterpret_cast<char*>(stackBuf), static_cast<std::streamsize>(sizeof(stackBuf)));
					const std::streamsize bytesRead = file.gcount();
					if (bytesRead <= 0)
						break;
					totalBytes += static_cast<uint64_t>(bytesRead);
					hashChunk(stackBuf, bytesRead);
				}
			}
			else
			{
				constexpr size_t	 heapBufSize = 262144u; // 256 KB
				std::vector<uint8_t> heapBuf(heapBufSize);
				while (file)
				{
					file.read(reinterpret_cast<char*>(heapBuf.data()), static_cast<std::streamsize>(heapBuf.size()));
					const std::streamsize bytesRead = file.gcount();
					if (bytesRead <= 0)
						break;
					totalBytes += static_cast<uint64_t>(bytesRead);
					hashChunk(heapBuf.data(), bytesRead);
				}
			}

			if (totalBytes == 0 || file.bad())
				return 0;

			return hash;
		}

		std::mutex													 g_keyMutexesMutex;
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
		{
			std::lock_guard lock(s_cacheConfigMutex);
			s_cacheRoot = path.empty() ? std::filesystem::path() : std::filesystem::path(path);
		}
		FileHashIndex& index = GetFileHashIndex();
		std::unique_lock lock(index.mutex);
		index.loaded = false;
		index.dirty = false;
		index.loadedRoot.clear();
		index.entries.clear();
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
		bool				  eligibleForCache = false;
		uint64_t			  fileSize = 0;
		int64_t				  mtimeNs = 0;
		std::string			  pathKey;
		std::filesystem::path cacheRoot;

		if (IsEnabled())
		{
			std::error_code ec;
			const uint64_t	sz = std::filesystem::file_size(path, ec);
			if (!ec && sz > 0)
			{
				const auto ftime = std::filesystem::last_write_time(path, ec);
				if (!ec)
				{
					const auto now = std::filesystem::file_time_type::clock::now();
					// Racy-clean guard: skip stat cache if file was modified within the last 2 seconds.
					if (now >= ftime && (now - ftime) >= RACY_CLEAN_WINDOW)
					{
						eligibleForCache = true;
						fileSize = sz;
						mtimeNs = std::chrono::duration_cast<std::chrono::nanoseconds>(ftime.time_since_epoch()).count();
						pathKey = path.lexically_normal().generic_string();
						// Lock-order rule: always fetch GetCacheRoot() BEFORE acquiring FileHashIndex::mutex.
						cacheRoot = GetCacheRoot();

						FileHashIndex& index = GetFileHashIndex();
						bool		   needLoad = false;
						{
							std::shared_lock lock(index.mutex);
							if (index.loaded && index.loadedRoot == cacheRoot)
							{
								if (const auto it = index.entries.find(pathKey); it != index.entries.end())
								{
									if (it->second.fileSize == fileSize && it->second.mtimeNs == mtimeNs && it->second.contentHash != 0)
										return it->second.contentHash;
								}
							}
							else
							{
								needLoad = true;
							}
						}

						if (needLoad)
						{
							std::unique_lock lock(index.mutex);
							if (!index.loaded || index.loadedRoot != cacheRoot)
								LoadFileHashIndexUnlocked(index, cacheRoot);

							if (const auto it = index.entries.find(pathKey); it != index.entries.end())
							{
								if (it->second.fileSize == fileSize && it->second.mtimeNs == mtimeNs && it->second.contentHash != 0)
									return it->second.contentHash;
							}
						}
					}
				}
			}
		}

		const uint64_t hash = ComputeFileHashRaw(path, fileSize);

		if (eligibleForCache && hash != 0)
		{
			FileHashIndex&	 index = GetFileHashIndex();
			std::unique_lock lock(index.mutex);
			if (index.loaded && index.loadedRoot == cacheRoot)
			{
				auto& entry = index.entries[pathKey];
				if (entry.fileSize != fileSize || entry.mtimeNs != mtimeNs || entry.contentHash != hash)
				{
					entry = FileHashEntry{fileSize, mtimeNs, hash};
					index.dirty = true;
				}
			}
		}

		return hash;
	}

	void CacheManager::FlushFileHashCache()
	{
		if (!IsEnabled())
			return;

		std::filesystem::path targetDir;
		std::vector<uint8_t>  buffer;

		{
			FileHashIndex&	 index = GetFileHashIndex();
			std::unique_lock lock(index.mutex);
			if (!index.loaded || !index.dirty || index.loadedRoot.empty())
				return;

			targetDir = index.loadedRoot;
			const auto entryCount = static_cast<uint32_t>(index.entries.size());

			size_t reserveBytes = sizeof(FileHashIndexHeader);
			for (const auto& [key, entry] : index.entries)
			{
				(void)entry;
				reserveBytes += sizeof(uint32_t) + key.size() + sizeof(uint64_t) + sizeof(int64_t) + sizeof(uint64_t);
			}
			buffer.reserve(reserveBytes);

			auto appendBytes = [&](const void* src, const size_t count) {
				const auto* bytes = static_cast<const uint8_t*>(src);
				buffer.insert(buffer.end(), bytes, bytes + count);
			};

			FileHashIndexHeader header{FILE_HASH_INDEX_MAGIC, FILE_HASH_INDEX_VERSION, entryCount, 0u};
			appendBytes(&header, sizeof(header));

			for (const auto& [key, entry] : index.entries)
			{
				const auto pathLen = static_cast<uint32_t>(key.size());
				appendBytes(&pathLen, sizeof(pathLen));
				appendBytes(key.data(), pathLen);
				appendBytes(&entry.fileSize, sizeof(entry.fileSize));
				appendBytes(&entry.mtimeNs, sizeof(entry.mtimeNs));
				appendBytes(&entry.contentHash, sizeof(entry.contentHash));
			}

			index.dirty = false;
		}

		std::error_code ec;
		std::filesystem::create_directories(targetDir, ec);
		if (ec)
		{
			Logger::Log<WARNING>("Failed to create cache directory {}: {}", targetDir.string(), ec.message());
			return;
		}

		const std::filesystem::path finalPath = targetDir / "file_hashes.bin";
		const std::filesystem::path tempPath =
			finalPath.string() + ".tmp." + std::to_string(g_tempFileSeq.fetch_add(1u, std::memory_order_relaxed));

		{
			std::ofstream file(tempPath, std::ios::binary | std::ios::trunc);
			if (!file.is_open())
				return;
			file.write(reinterpret_cast<const char*>(buffer.data()), static_cast<std::streamsize>(buffer.size()));
			if (!file)
			{
				file.close();
				std::filesystem::remove(tempPath, ec);
				return;
			}
		}

		std::filesystem::rename(tempPath, finalPath, ec);
		if (ec)
		{
			std::filesystem::remove(finalPath, ec);
			ec.clear();
			std::filesystem::rename(tempPath, finalPath, ec);
			if (ec)
			{
				Logger::Log<WARNING>("Failed to rename file hash index {} -> {}: {}", tempPath.string(), finalPath.string(), ec.message());
				std::filesystem::remove(tempPath, ec);
			}
		}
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

	bool CacheManager::TryReadStream(const std::string& category, const std::string& key, const std::string& extension, const std::function<bool(std::ifstream&, size_t)>& reader)
	{
		if (!s_enabled || !reader)
			return false;

		const std::filesystem::path path = GetCachePath(category, key, extension);
		std::error_code			   ec;
		if (!std::filesystem::exists(path, ec))
			return false;

		std::ifstream file(path, std::ios::binary | std::ios::ate);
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

		return reader(file, static_cast<size_t>(header.dataSize));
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
		const std::filesystem::path tempPath =
			path.string() + ".tmp." + std::to_string(g_tempFileSeq.fetch_add(1u, std::memory_order_relaxed));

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
