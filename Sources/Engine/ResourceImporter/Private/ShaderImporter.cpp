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
#include <ResourceImporter/Importer.hpp>
#include <ResourceImporter/ResourceImporter_Types.hpp>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <glslang/Include/glslang_c_interface.h>
#include <glslang/Include/glslang_c_shader_types.h>
#include <glslang/Public/resource_limits_c.h>
#include <memory>
#include <set>
#include <string>
#include <unordered_map>
#include <vector>

namespace BetterThanNothing
{
	namespace
	{
		struct ShaderIncludeResult
		{
			glsl_include_result_t result{};
			std::string			  name;
			std::string			  data;
		};

		struct ShaderIncludeContext
		{
			std::filesystem::path mainPath;
			std::filesystem::path projectRoot;
			std::unordered_map<glsl_include_result_t*, std::unique_ptr<ShaderIncludeResult>> allocations;
			// Tracks all resolved include file paths for cache key computation
			std::set<std::string> includedFiles;
		};

		glsl_include_result_t* Internal_ReadShaderInclude(
			void* context,
			const char* headerName,
			const char* includerName,
			const size_t includeDepth)
		{
			if (!context || !headerName || includeDepth > 32u)
				return nullptr;

			auto& includeContext = *static_cast<ShaderIncludeContext*>(context);
			const std::filesystem::path header(headerName);
			std::filesystem::path		  resolvedPath;
			std::error_code				  ec;

			auto tryPath = [&](const std::filesystem::path& candidate) {
				if (resolvedPath.empty() && std::filesystem::is_regular_file(candidate, ec))
					resolvedPath = std::filesystem::weakly_canonical(candidate, ec);
			};

			if (header.is_absolute())
			{
				tryPath(header);
			}
			else
			{
				const std::filesystem::path includer = (includerName && *includerName)
					? std::filesystem::path(includerName)
					: includeContext.mainPath;
				tryPath(includer.parent_path() / header);
				tryPath(includeContext.projectRoot / header);
				tryPath(includeContext.projectRoot / "ThirdParty/fidelityfx/gpu" / header);
			}

			if (resolvedPath.empty())
				return nullptr;

			// Record this dependency for cache key computation
			includeContext.includedFiles.insert(resolvedPath.string());

			std::ifstream file(resolvedPath, std::ios::ate | std::ios::binary);
			if (!file.is_open())
				return nullptr;

			const std::streampos endPos = file.tellg();
			if (endPos < 0)
				return nullptr;

			auto output = std::make_unique<ShaderIncludeResult>();
			output->name = resolvedPath.string();
			output->data.resize(static_cast<size_t>(endPos));
			file.seekg(0, std::ios::beg);
			if (!output->data.empty())
				file.read(output->data.data(), static_cast<std::streamsize>(output->data.size()));
			if (!file)
				return nullptr;

			output->result.header_name = output->name.c_str();
			output->result.header_data = output->data.c_str();
			output->result.header_length = output->data.size();
			glsl_include_result_t* result = &output->result;
			includeContext.allocations.emplace(result, std::move(output));
			return result;
		}

		glsl_include_result_t* Internal_IncludeLocal(
			void* context,
			const char* headerName,
			const char* includerName,
			const size_t includeDepth)
		{
			return Internal_ReadShaderInclude(context, headerName, includerName, includeDepth);
		}

		glsl_include_result_t* Internal_IncludeSystem(
			void* context,
			const char* headerName,
			const char* includerName,
			const size_t includeDepth)
		{
			return Internal_ReadShaderInclude(context, headerName, includerName, includeDepth);
		}

		int Internal_FreeShaderInclude(void* context, glsl_include_result_t* result)
		{
			if (context && result)
			{
				auto& includeContext = *static_cast<ShaderIncludeContext*>(context);
				if (const auto it = includeContext.allocations.find(result); it != includeContext.allocations.end())
					includeContext.allocations.erase(it);
			}
			return 0;
		}
	}

	static EShaderType Internal_GetShaderType(const std::string& path)
	{
		const std::string ext = std::filesystem::path(path).extension().string();
		if (ext == ".vert")
			return EShaderType::Vertex;
		if (ext == ".tesc")
			return EShaderType::TessellationControl;
		if (ext == ".tese")
			return EShaderType::TessellationEvaluation;
		if (ext == ".frag")
			return EShaderType::Fragment;
		if (ext == ".geom")
			return EShaderType::Geometry;
		if (ext == ".comp")
			return EShaderType::Compute;
		throw std::runtime_error("Unknown shader type for: " + path);
	}

	static glslang_stage_t Internal_GetGlslangStage(const EShaderType type)
	{
		switch (type)
		{
			case EShaderType::Vertex:
				return GLSLANG_STAGE_VERTEX;
			case EShaderType::TessellationControl:
				return GLSLANG_STAGE_TESSCONTROL;
			case EShaderType::TessellationEvaluation:
				return GLSLANG_STAGE_TESSEVALUATION;
			case EShaderType::Fragment:
				return GLSLANG_STAGE_FRAGMENT;
			case EShaderType::Geometry:
				return GLSLANG_STAGE_GEOMETRY;
			case EShaderType::Compute:
				return GLSLANG_STAGE_COMPUTE;
			default:
				throw std::runtime_error("Invalid shader type");
		}
	}

	// Collects all #include dependencies by doing a preprocess-only pass.
	// Returns the set of resolved file paths (including the main shader file).
	static std::set<std::string> Internal_CollectDependencies(const std::string& resolvedPath, const std::string& source, const EShaderType shaderType)
	{
		ShaderIncludeContext includeContext{
			.mainPath = std::filesystem::path(resolvedPath),
			.projectRoot = std::filesystem::path(AssetPath::GetProjectRoot()),
		};

		const glslang_input_t glslInput = {
			.language = GLSLANG_SOURCE_GLSL,
			.stage = Internal_GetGlslangStage(shaderType),
			.client = GLSLANG_CLIENT_VULKAN,
			.client_version = GLSLANG_TARGET_VULKAN_1_3,
			.target_language = GLSLANG_TARGET_SPV,
			.target_language_version = GLSLANG_TARGET_SPV_1_6,
			.code = source.c_str(),
			.default_version = 450,
			.default_profile = GLSLANG_NO_PROFILE,
			.force_default_version_and_profile = false,
			.forward_compatible = false,
			.messages = GLSLANG_MSG_DEFAULT_BIT,
			.resource = glslang_default_resource(),
			.callbacks = {
				.include_system = Internal_IncludeSystem,
				.include_local = Internal_IncludeLocal,
				.free_include_result = Internal_FreeShaderInclude,
			},
			.callbacks_ctx = &includeContext,
		};

		using ShaderPtr = std::unique_ptr<glslang_shader_t, decltype(&glslang_shader_delete)>;
		const ShaderPtr shader(glslang_shader_create(&glslInput), glslang_shader_delete);
		if (!shader)
			return {resolvedPath};

		// Only preprocess to collect includes; ignore errors (full compile will report them)
		glslang_shader_preprocess(shader.get(), &glslInput);

		std::set<std::string> result = includeContext.includedFiles;
		result.insert(resolvedPath);
		return result;
	}

	// Computes the cache key from all source files and compilation parameters.
	static std::string Internal_ComputeCacheKey(const std::set<std::string>& dependencies, const EShaderType shaderType)
	{
		uint64_t combinedHash = 0;

		// Hash all dependency file contents (sorted for determinism)
		for (const auto& depPath : dependencies)
		{
			const uint64_t fileHash = CacheManager::HashFile(depPath);
			combinedHash = CacheManager::CombineHashes({combinedHash, fileHash});
		}

		// Include compilation parameters in the key
		const uint64_t stageHash = CacheManager::HashString(std::to_string(static_cast<uint32_t>(shaderType)));
		const uint64_t configHash = CacheManager::HashString("vulkan1.3|spv1.6|glsl450");
		combinedHash = CacheManager::CombineHashes({combinedHash, stageHash, configHash});

		return CacheManager::FormatHash(combinedHash);
	}

	ImportedShader ShaderImporter::Import(const std::string& input)
	{
		const std::string resolvedPath = AssetPath::Resolve(input);
		std::ifstream	  file(resolvedPath, std::ios::ate | std::ios::binary);

		if (!file.is_open())
			throw std::runtime_error("Failed to open shader file: " + resolvedPath);

		const std::streampos endPos = file.tellg();
		if (endPos < 0)
			throw std::runtime_error("Failed to determine shader file size: " + input);

		const auto	fileSize = static_cast<size_t>(endPos);
		std::string source(fileSize, '\0');

		if (fileSize > 0)
		{
			file.seekg(0, std::ios::beg);
			file.read(source.data(), static_cast<std::streamsize>(fileSize));
			if (!file)
				throw std::runtime_error("Failed to read shader file: " + input);
		}
		file.close();

		const EShaderType shaderType = Internal_GetShaderType(input);

		// === Cache lookup ===
		// Collect all #include dependencies to compute a content-based cache key
		const std::set<std::string> dependencies = Internal_CollectDependencies(resolvedPath, source, shaderType);
		const std::string		   cacheKey	   = Internal_ComputeCacheKey(dependencies, shaderType);

		// Synchronize on the cache key to avoid duplicate compilation in parallel loads
		std::mutex& keyMutex = CacheManager::GetKeyMutex("Shaders", cacheKey);
		std::lock_guard<std::mutex> keyLock(keyMutex);

		// Try to load from cache first
		if (CacheManager::IsEnabled())
		{
			std::vector<uint8_t> cachedData;
			if (CacheManager::TryRead("Shaders", cacheKey, "spv", cachedData))
			{
				// Validate: data size must be a multiple of sizeof(uint32_t)
				if (cachedData.size() % sizeof(uint32_t) == 0 && !cachedData.empty())
				{
					ImportedShader importedShader;
					importedShader.path = input;
					importedShader.type = shaderType;
					const size_t wordCount = cachedData.size() / sizeof(uint32_t);
					importedShader.spirv.resize(wordCount);
					std::memcpy(importedShader.spirv.data(), cachedData.data(), cachedData.size());

					Logger::Log<INFO>("Shader cache hit: {} (key: {})", input, cacheKey);
					return importedShader;
				}
				Logger::Log<WARNING>("Shader cache entry has invalid size, recompiling: {}", input);
			}
		}

		// === Cache miss: compile from source ===
		ShaderIncludeContext includeContext{
			.mainPath = std::filesystem::path(resolvedPath),
			.projectRoot = std::filesystem::path(AssetPath::GetProjectRoot()),
		};

		const glslang_input_t glslInput = {
			.language = GLSLANG_SOURCE_GLSL,
			.stage = Internal_GetGlslangStage(shaderType),
			.client = GLSLANG_CLIENT_VULKAN,
			.client_version = GLSLANG_TARGET_VULKAN_1_3,
			.target_language = GLSLANG_TARGET_SPV,
			.target_language_version = GLSLANG_TARGET_SPV_1_6,
			.code = source.c_str(),
			.default_version = 450,
			.default_profile = GLSLANG_NO_PROFILE,
			.force_default_version_and_profile = false,
			.forward_compatible = false,
			.messages = GLSLANG_MSG_DEFAULT_BIT,
			.resource = glslang_default_resource(),
			.callbacks = {
				.include_system = Internal_IncludeSystem,
				.include_local = Internal_IncludeLocal,
				.free_include_result = Internal_FreeShaderInclude,
			},
			.callbacks_ctx = &includeContext,
		};

		using ShaderPtr = std::unique_ptr<glslang_shader_t, decltype(&glslang_shader_delete)>;
		using ProgramPtr = std::unique_ptr<glslang_program_t, decltype(&glslang_program_delete)>;

		const ShaderPtr shader(glslang_shader_create(&glslInput), glslang_shader_delete);
		if (!shader)
			throw std::runtime_error("Failed to allocate glslang shader for: " + input);

		if (!glslang_shader_preprocess(shader.get(), &glslInput))
			throw std::runtime_error("Failed to preprocess shader (" + input + "): " + std::string(glslang_shader_get_info_log(shader.get())));

		if (!glslang_shader_parse(shader.get(), &glslInput))
			throw std::runtime_error("Failed to parse shader (" + input + "): " + std::string(glslang_shader_get_info_log(shader.get())));

		const ProgramPtr program(glslang_program_create(), glslang_program_delete);
		if (!program)
			throw std::runtime_error("Failed to allocate glslang program for: " + input);

		glslang_program_add_shader(program.get(), shader.get());

		if (!glslang_program_link(program.get(), GLSLANG_MSG_SPV_RULES_BIT | GLSLANG_MSG_VULKAN_RULES_BIT))
			throw std::runtime_error("Failed to link shader program (" + input + "): " + std::string(glslang_program_get_info_log(program.get())));

		glslang_program_SPIRV_generate(program.get(), glslInput.stage);

		if (const char* messages = glslang_program_SPIRV_get_messages(program.get()); messages && messages[0] != '\0')
			Logger::Log<WARNING>("Shader SPIR-V messages ({}): {}", input, messages);

		const size_t	 wordCount = glslang_program_SPIRV_get_size(program.get());
		const uint32_t* words	  = glslang_program_SPIRV_get_ptr(program.get());

		ImportedShader importedShader;
		importedShader.path = input;
		importedShader.type = shaderType;
		importedShader.spirv.assign(words, words + wordCount);

		// === Store in cache ===
		if (CacheManager::IsEnabled() && !importedShader.spirv.empty())
		{
			if (CacheManager::TryWrite("Shaders", cacheKey, "spv", importedShader.spirv.data(), importedShader.spirv.size() * sizeof(uint32_t)))
				Logger::Log<INFO>("Shader cached: {} (key: {})", input, cacheKey);
		}

		return importedShader;
	}
}
