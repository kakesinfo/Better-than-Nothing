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

#pragma once

#include <atomic>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <functional>
#include <mutex>
#include <string>
#include <vector>

namespace BetterThanNothing
{
	/// Persistent on-disk cache for generated assets (compiled shaders, decoded textures).
	/// Cache entries are keyed by a hash of their source content and generation parameters,
	/// so any change to the inputs invalidates the entry automatically.
	/// Files are written to a temporary location then atomically renamed to avoid
	/// partially-written entries on crash or concurrent access.
	class CacheManager
	{
	public:
		/// Returns the root cache directory (e.g. "<projectRoot>/Cache").
		[[nodiscard]] static std::filesystem::path GetCacheRoot();

		/// Overrides the cache root directory. Empty string restores the default.
		static void SetCacheRoot(const std::string& path);

		/// Enables or disables the persistent cache globally.
		static void SetEnabled(bool enabled);
		[[nodiscard]] static bool IsEnabled();

		/// Computes a 64-bit FNV-1a hash of the given data, used for cache keys.
		[[nodiscard]] static uint64_t HashData(const void* data, size_t size);
		[[nodiscard]] static uint64_t HashString(const std::string& str);

		/// Combines multiple hash values into one (order-sensitive).
		[[nodiscard]] static uint64_t CombineHashes(std::initializer_list<uint64_t> hashes);

		/// Reads a file's entire content and hashes it. Returns 0 on failure.
		/// When the cache is enabled, uses a persistent stat-indexed hash cache (size + mtime)
		/// with a racy-clean guard to avoid re-hashing unchanged large assets across startups.
		[[nodiscard]] static uint64_t HashFile(const std::filesystem::path& path);

		/// Persists any dirty entries of the stat-indexed file-hash cache to disk.
		/// Safe to call concurrently; no-op when clean or when the cache is disabled.
		static void FlushFileHashCache();

		/// Formats a 64-bit hash as a 16-character hex string for use in filenames.
		[[nodiscard]] static std::string FormatHash(uint64_t hash);

		/// Returns the full path for a cache entry of the given category (e.g. "Shaders", "Textures").
		[[nodiscard]] static std::filesystem::path GetCachePath(const std::string& category, const std::string& key, const std::string& extension);

		/// Attempts to read a cache entry. Returns true if the entry exists and was read successfully.
		/// Validates the entry against the expected key hash stored in the file header.
		[[nodiscard]] static bool TryRead(const std::string& category, const std::string& key, const std::string& extension, std::vector<uint8_t>& outData);

		/// Opens a cache entry, validates its header, and invokes `reader(stream, payloadSize)`
		/// with the stream positioned at payload byte 0. Allows zero-intermediate-copy reads.
		[[nodiscard]] static bool TryReadStream(const std::string& category, const std::string& key, const std::string& extension, const std::function<bool(std::ifstream&, size_t)>& reader);

		/// Writes a cache entry atomically (temp file + rename). Returns true on success.
		static bool TryWrite(const std::string& category, const std::string& key, const std::string& extension, const void* data, size_t size);

		/// Removes a cache entry if it exists.
		static void Invalidate(const std::string& category, const std::string& key, const std::string& extension);

		/// Returns a mutex for synchronizing access to a specific cache key (for parallel loads).
		[[nodiscard]] static std::mutex& GetKeyMutex(const std::string& category, const std::string& key);

	private:
		static std::filesystem::path s_cacheRoot;
		static std::mutex			 s_cacheConfigMutex;
		static std::atomic<bool>	 s_enabled;
	};
}
