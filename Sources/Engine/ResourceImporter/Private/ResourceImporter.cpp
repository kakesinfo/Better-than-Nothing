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

#include "ModelCache.hpp"

#include <Common/AssetPath.hpp>
#include <Common/CacheManager.hpp>
#include <Common/Logger.hpp>
#include <ResourceImporter/Importer.hpp>
#include <ResourceImporter/ResourceImporter.hpp>
#include <ResourceImporter/ResourceImporter_Types.hpp>
#include <algorithm>
#include <cctype>
#include <filesystem>
#include <glslang/Include/glslang_c_interface.h>
#include <mutex>

namespace BetterThanNothing
{
	ResourceImporter::ResourceImporter()
	{
		glslang_initialize_process();
		m_textureImporter = std::make_unique<TextureImporter>();
		m_objImporter = std::make_unique<ObjImporter>();
		m_gltfImporter = std::make_unique<GltfImporter>();
		m_shaderImporter = std::make_unique<ShaderImporter>();
	}

	ResourceImporter::~ResourceImporter()
	{
		glslang_finalize_process();
	}

	ImportedTexture ResourceImporter::ImportTexture(const std::string& input, const uint32_t maxDimension, const ETextureColorSpace colorSpace) const
	{
		return m_textureImporter->Import({input, maxDimension, colorSpace});
	}

	ImportedModel ResourceImporter::ImportModel(const std::string& path, const bool preTransform, const float lightIntensityScale, JobSystem* jobSystem) const
	{
		const std::string resolvedPath = AssetPath::Resolve(path);
		std::string		  ext = std::filesystem::path(resolvedPath).extension().string();
		std::ranges::transform(ext, ext.begin(), [](const unsigned char c) { return static_cast<char>(std::tolower(c)); });

		if (ext != ".obj" && ext != ".gltf" && ext != ".glb")
			throw std::runtime_error("Unsupported model file type: " + path);

		auto runImport = [&]() -> ImportedModel {
			if (ext == ".obj")
				return m_objImporter->Import({resolvedPath, preTransform, lightIntensityScale, jobSystem});
			return m_gltfImporter->Import({resolvedPath, preTransform, lightIntensityScale, jobSystem});
		};

		if (!CacheManager::IsEnabled())
			return runImport();

		const std::string cacheKey = ComputeModelCacheKey(resolvedPath, preTransform, lightIntensityScale);
		std::mutex&		  keyMutex = CacheManager::GetKeyMutex("Models", cacheKey);
		std::lock_guard	  keyLock(keyMutex);

		std::vector<uint8_t> cachedBytes;
		if (CacheManager::TryRead("Models", cacheKey, "bmesh", cachedBytes))
		{
			ImportedModel cachedModel;
			if (DeserializeImportedModel(cachedBytes, cachedModel))
			{
				cachedModel.path = path;
				Logger::Log<INFO>("Model cache hit: {} (key: {}, {} submeshes, {} nodes)",
					resolvedPath, cacheKey, cachedModel.meshes.size(), cachedModel.nodes.size());
				return cachedModel;
			}
			Logger::Log<WARNING>("Model cache entry invalid, reimporting: {}", resolvedPath);
		}

		ImportedModel model = runImport();
		model.path = path;

		std::vector<uint8_t> serialized;
		if (SerializeImportedModel(model, serialized))
		{
			CacheManager::TryWrite("Models", cacheKey, "bmesh", serialized.data(), serialized.size());
		}

		return model;
	}

	ImportedShader ResourceImporter::ImportShader(const std::string& path) const
	{
		return m_shaderImporter->Import(path);
	}
}
