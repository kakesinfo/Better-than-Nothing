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

#include "ModelCache.hpp"

#include <Common/CacheManager.hpp>
#include <algorithm>
#include <bit>
#include <cctype>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <limits>
#include <set>
#include <sstream>
#include <type_traits>

namespace BetterThanNothing
{
	namespace
	{
		constexpr uint32_t kModelCacheMagic = 0x48434D42u; // "BMCH"
		constexpr uint32_t kModelCacheVersion = 1u;

		static_assert(std::is_trivially_copyable_v<VertexData>, "VertexData must be trivially copyable for binary model cache");

		struct BinaryWriter
		{
			std::vector<uint8_t>& out;

			void WriteBytes(const void* data, const size_t size)
			{
				if (size == 0)
					return;
				const auto* bytes = static_cast<const uint8_t*>(data);
				out.insert(out.end(), bytes, bytes + size);
			}

			template <typename T>
			void WritePod(const T& value)
			{
				static_assert(std::is_trivially_copyable_v<T>);
				WriteBytes(&value, sizeof(T));
			}

			void WriteString(const std::string& str)
			{
				const auto len = static_cast<uint32_t>(str.size());
				WritePod(len);
				WriteBytes(str.data(), len);
			}

			void WriteOptionalString(const std::optional<std::string>& opt)
			{
				const uint8_t hasValue = opt.has_value() ? 1u : 0u;
				WritePod(hasValue);
				if (opt.has_value())
					WriteString(*opt);
			}

			void WriteVector3(const Vector3& v)
			{
				const float values[3] = {v.GetX(), v.GetY(), v.GetZ()};
				WriteBytes(values, sizeof(values));
			}

			void WriteVector4(const Vector4& v)
			{
				const float values[4] = {v.GetX(), v.GetY(), v.GetZ(), v.GetW()};
				WriteBytes(values, sizeof(values));
			}

			void WriteMatrix4(const Matrix4& m)
			{
				WriteBytes(glm::value_ptr(m.Value()), sizeof(float) * 16u);
			}
		};

		struct BinaryReader
		{
			const uint8_t* data = nullptr;
			size_t		   size = 0;
			size_t		   offset = 0;

			[[nodiscard]] bool ReadBytes(void* dst, const size_t count)
			{
				if (count > size - offset)
					return false;
				if (count > 0)
					std::memcpy(dst, data + offset, count);
				offset += count;
				return true;
			}

			template <typename T>
			[[nodiscard]] bool ReadPod(T& out)
			{
				static_assert(std::is_trivially_copyable_v<T>);
				return ReadBytes(&out, sizeof(T));
			}

			[[nodiscard]] bool ReadString(std::string& out)
			{
				uint32_t len = 0;
				if (!ReadPod(len))
					return false;
				if (len > size - offset)
					return false;
				out.resize(len);
				return ReadBytes(out.data(), len);
			}

			[[nodiscard]] bool ReadOptionalString(std::optional<std::string>& out)
			{
				uint8_t hasValue = 0;
				if (!ReadPod(hasValue))
					return false;
				if (hasValue > 1u)
					return false;
				if (hasValue == 0u)
				{
					out.reset();
					return true;
				}
				std::string value;
				if (!ReadString(value))
					return false;
				out = std::move(value);
				return true;
			}

			[[nodiscard]] bool ReadVector3(Vector3& out)
			{
				float values[3]{};
				if (!ReadBytes(values, sizeof(values)))
					return false;
				out = Vector3(values[0], values[1], values[2]);
				return true;
			}

			[[nodiscard]] bool ReadVector4(Vector4& out)
			{
				float values[4]{};
				if (!ReadBytes(values, sizeof(values)))
					return false;
				out = Vector4(values[0], values[1], values[2], values[3]);
				return true;
			}

			[[nodiscard]] bool ReadMatrix4(Matrix4& out)
			{
				float values[16]{};
				if (!ReadBytes(values, sizeof(values)))
					return false;
				out = Matrix4::FromColumnMajor(values);
				return true;
			}
		};

		std::string ToLowerCopy(std::string value)
		{
			std::ranges::transform(value, value.begin(), [](const unsigned char c) { return static_cast<char>(std::tolower(c)); });
			return value;
		}

		std::set<std::string> CollectGltfBinDependencies(const std::filesystem::path& gltfPath)
		{
			std::set<std::string> deps;
			std::ifstream		  file(gltfPath, std::ios::binary);
			if (!file.is_open())
				return deps;

			std::ostringstream ss;
			ss << file.rdbuf();
			const std::string text = ss.str();

			const std::filesystem::path parentDir = gltfPath.parent_path();
			const std::string			key = "\"uri\"";
			size_t						pos = 0;

			while ((pos = text.find(key, pos)) != std::string::npos)
			{
				pos += key.size();
				while (pos < text.size() && std::isspace(static_cast<unsigned char>(text[pos])))
					++pos;
				if (pos >= text.size() || text[pos] != ':')
					continue;
				++pos;
				while (pos < text.size() && std::isspace(static_cast<unsigned char>(text[pos])))
					++pos;
				if (pos >= text.size() || text[pos] != '"')
					continue;
				++pos;
				const size_t endQuote = text.find('"', pos);
				if (endQuote == std::string::npos)
					break;
				const std::string uri = text.substr(pos, endQuote - pos);
				pos = endQuote + 1;

				if (uri.empty() || uri.starts_with("data:"))
					continue;

				const std::filesystem::path depPath = parentDir / uri;
				if (ToLowerCopy(depPath.extension().string()) != ".bin")
					continue;

				std::error_code ec;
				if (std::filesystem::exists(depPath, ec))
					deps.insert(std::filesystem::weakly_canonical(depPath, ec).string());
			}

			return deps;
		}

		std::set<std::string> CollectObjMtlDependencies(const std::filesystem::path& objPath)
		{
			std::set<std::string> deps;
			std::ifstream		  file(objPath, std::ios::binary);
			if (!file.is_open())
				return deps;

			const std::filesystem::path parentDir = objPath.parent_path();

			auto handleLine = [&](const char* lineStart, const size_t lineLen) {
				if (lineLen < 8 || std::memcmp(lineStart, "mtllib ", 7) != 0)
					return;
				size_t nameEnd = lineLen;
				while (nameEnd > 7 && std::isspace(static_cast<unsigned char>(lineStart[nameEnd - 1])))
					--nameEnd;
				if (nameEnd <= 7)
					return;

				const std::string			mtlName(lineStart + 7, nameEnd - 7);
				const std::filesystem::path mtlPath = parentDir / mtlName;
				std::error_code				ec;
				if (std::filesystem::exists(mtlPath, ec))
					deps.insert(std::filesystem::weakly_canonical(mtlPath, ec).string());
			};

			constexpr size_t  chunkSize = 262144u; // 256 KB
			constexpr size_t  maxCarrySize = 4096u;
			std::vector<char> buffer(chunkSize);
			std::string		  carry;
			bool			  discardUntilNewline = false;

			auto scanBuffer = [&](const char* data, const size_t len) {
				size_t pos = 0;
				while (pos < len)
				{
					if (discardUntilNewline)
					{
						const char* nl = static_cast<const char*>(std::memchr(data + pos, '\n', len - pos));
						if (!nl)
							return;
						pos = static_cast<size_t>(nl - data) + 1u;
						discardUntilNewline = false;
						continue;
					}

					if (!carry.empty())
					{
						const char* nl = static_cast<const char*>(std::memchr(data + pos, '\n', len - pos));
						if (!nl)
						{
							const size_t rem = len - pos;
							if (carry.size() + rem <= maxCarrySize)
								carry.append(data + pos, rem);
							else
							{
								carry.clear();
								discardUntilNewline = true;
							}
							return;
						}
						const size_t segLen = static_cast<size_t>(nl - (data + pos));
						if (carry.size() + segLen <= maxCarrySize)
						{
							carry.append(data + pos, segLen);
							handleLine(carry.data(), carry.size());
						}
						carry.clear();
						pos = static_cast<size_t>(nl - data) + 1u;
						continue;
					}

					const char* lineStart = data + pos;
					const size_t rem = len - pos;
					const char* nl = static_cast<const char*>(std::memchr(lineStart, '\n', rem));
					if (!nl)
					{
						// Partial line at end of chunk: only keep if it could start with "mtllib ".
						if (rem <= maxCarrySize && (rem < 7 || std::memcmp(lineStart, "mtllib ", 7) == 0))
						{
							const size_t prefixLen = std::min<size_t>(rem, 7);
							if (std::memcmp(lineStart, "mtllib ", prefixLen) == 0)
								carry.assign(lineStart, rem);
							else
								discardUntilNewline = true;
						}
						else
						{
							discardUntilNewline = true;
						}
						return;
					}

					const size_t lineLen = static_cast<size_t>(nl - lineStart);
					if (lineLen >= 8 && lineStart[0] == 'm' && std::memcmp(lineStart, "mtllib ", 7) == 0)
						handleLine(lineStart, lineLen);
					pos = static_cast<size_t>(nl - data) + 1u;
				}
			};

			while (file)
			{
				file.read(buffer.data(), static_cast<std::streamsize>(buffer.size()));
				const std::streamsize bytesRead = file.gcount();
				if (bytesRead <= 0)
					break;
				scanBuffer(buffer.data(), static_cast<size_t>(bytesRead));
			}

			if (!carry.empty())
				handleLine(carry.data(), carry.size());

			return deps;
		}
	}

	std::string ComputeModelCacheKey(const std::string& resolvedPath, const bool preTransform, const float lightIntensityScale)
	{
		const std::filesystem::path pathObj(resolvedPath);
		const std::string			ext = ToLowerCopy(pathObj.extension().string());

		uint64_t combinedHash = CacheManager::HashFile(pathObj);

		std::set<std::string> deps;
		if (ext == ".gltf")
			deps = CollectGltfBinDependencies(pathObj);
		else if (ext == ".obj")
			deps = CollectObjMtlDependencies(pathObj);

		for (const auto& depPath : deps)
		{
			combinedHash = CacheManager::CombineHashes({combinedHash, CacheManager::HashFile(depPath)});
		}

		const uint64_t paramHash = CacheManager::CombineHashes({
			CacheManager::HashString("model-cache"),
			static_cast<uint64_t>(kModelCacheVersion),
			static_cast<uint64_t>(sizeof(VertexData)),
			static_cast<uint64_t>(preTransform ? 1u : 0u),
			static_cast<uint64_t>(std::bit_cast<uint32_t>(lightIntensityScale)),
		});

		return CacheManager::FormatHash(CacheManager::CombineHashes({combinedHash, paramHash}));
	}

	bool SerializeImportedModel(const ImportedModel& model, std::vector<uint8_t>& outBytes)
	{
		outBytes.clear();

		// Pre-size buffer to avoid repeated reallocations on large meshes.
		size_t reserveBytes = 64u;
		for (const auto& mesh : model.meshes)
			reserveBytes += 64u + mesh.vertices.size() * sizeof(VertexData) + mesh.indices.size() * sizeof(uint32_t);
		outBytes.reserve(reserveBytes);

		BinaryWriter w{outBytes};
		w.WritePod(kModelCacheMagic);
		w.WritePod(kModelCacheVersion);
		w.WritePod(static_cast<uint32_t>(sizeof(VertexData)));

		// Materials
		const auto materialCount = static_cast<uint32_t>(model.materials.size());
		w.WritePod(materialCount);
		for (const ImportedMaterial& mat : model.materials)
		{
			w.WritePod(mat.id);
			w.WritePod(static_cast<uint8_t>(mat.alphaMode));
			w.WritePod(mat.alphaCutoff);
			w.WriteOptionalString(mat.diffuseTexturePath);
			w.WriteOptionalString(mat.normalTexturePath);
			w.WriteOptionalString(mat.metallicRoughnessTexturePath);
			w.WriteOptionalString(mat.occlusionTexturePath);
			w.WriteVector4(mat.baseColorFactor);
			w.WritePod(mat.metallicFactor);
			w.WritePod(mat.roughnessFactor);
			w.WriteVector3(mat.emissiveFactor);
			const uint8_t doubleSided = mat.doubleSided ? 1u : 0u;
			w.WritePod(doubleSided);
		}

		// Meshes
		const auto meshCount = static_cast<uint32_t>(model.meshes.size());
		w.WritePod(meshCount);
		for (const ImportedMesh& mesh : model.meshes)
		{
			w.WritePod(mesh.id);
			const uint8_t hasMat = mesh.materialId.has_value() ? 1u : 0u;
			w.WritePod(hasMat);
			if (mesh.materialId.has_value())
				w.WritePod(*mesh.materialId);
			w.WriteVector3(mesh.min);
			w.WriteVector3(mesh.max);

			const auto vertCount = static_cast<uint32_t>(mesh.vertices.size());
			w.WritePod(vertCount);
			w.WriteBytes(mesh.vertices.data(), static_cast<size_t>(vertCount) * sizeof(VertexData));

			const auto idxCount = static_cast<uint32_t>(mesh.indices.size());
			w.WritePod(idxCount);
			w.WriteBytes(mesh.indices.data(), static_cast<size_t>(idxCount) * sizeof(uint32_t));
		}

		// Nodes
		const auto nodeCount = static_cast<uint32_t>(model.nodes.size());
		w.WritePod(nodeCount);
		for (const ImportedNode& node : model.nodes)
		{
			w.WriteString(node.name);
			w.WriteMatrix4(node.transform);

			const auto nodeMeshCount = static_cast<uint32_t>(node.meshes.size());
			w.WritePod(nodeMeshCount);
			w.WriteBytes(node.meshes.data(), static_cast<size_t>(nodeMeshCount) * sizeof(ImportedId));

			const auto childCount = static_cast<uint32_t>(node.children.size());
			w.WritePod(childCount);
			w.WriteBytes(node.children.data(), static_cast<size_t>(childCount) * sizeof(ImportedId));

			const uint8_t hasLight = node.light.has_value() ? 1u : 0u;
			w.WritePod(hasLight);
			if (node.light.has_value())
			{
				const ImportedLight& l = *node.light;
				w.WritePod(static_cast<uint8_t>(l.type));
				w.WriteVector3(l.color);
				w.WritePod(l.luminousPowerLm);
				w.WritePod(l.illuminanceLux);
				w.WritePod(l.radius);
				w.WriteVector3(l.direction);
				w.WritePod(l.innerConeAngle);
				w.WritePod(l.outerConeAngle);
			}
		}

		// Root nodes
		const auto rootCount = static_cast<uint32_t>(model.rootNodes.size());
		w.WritePod(rootCount);
		w.WriteBytes(model.rootNodes.data(), static_cast<size_t>(rootCount) * sizeof(ImportedId));

		return true;
	}

	bool DeserializeImportedModel(const std::vector<uint8_t>& bytes, ImportedModel& outModel)
	{
		outModel = {};
		BinaryReader r{bytes.data(), bytes.size(), 0};

		uint32_t magic = 0;
		uint32_t version = 0;
		uint32_t vertexSize = 0;
		if (!r.ReadPod(magic) || !r.ReadPod(version) || !r.ReadPod(vertexSize))
			return false;
		if (magic != kModelCacheMagic || version != kModelCacheVersion || vertexSize != sizeof(VertexData))
			return false;

		// Materials
		uint32_t materialCount = 0;
		if (!r.ReadPod(materialCount) || materialCount > r.size - r.offset)
			return false;
		outModel.materials.resize(materialCount);
		for (uint32_t i = 0; i < materialCount; ++i)
		{
			ImportedMaterial& mat = outModel.materials[i];
			uint8_t			  alphaMode = 0;
			uint8_t			  doubleSided = 0;
			if (!r.ReadPod(mat.id) || !r.ReadPod(alphaMode) || !r.ReadPod(mat.alphaCutoff) ||
				!r.ReadOptionalString(mat.diffuseTexturePath) ||
				!r.ReadOptionalString(mat.normalTexturePath) ||
				!r.ReadOptionalString(mat.metallicRoughnessTexturePath) ||
				!r.ReadOptionalString(mat.occlusionTexturePath) ||
				!r.ReadVector4(mat.baseColorFactor) ||
				!r.ReadPod(mat.metallicFactor) ||
				!r.ReadPod(mat.roughnessFactor) ||
				!r.ReadVector3(mat.emissiveFactor) ||
				!r.ReadPod(doubleSided))
			{
				return false;
			}
			if (alphaMode > static_cast<uint8_t>(EImportedAlphaMode::Blend) || doubleSided > 1u)
				return false;
			mat.alphaMode = static_cast<EImportedAlphaMode>(alphaMode);
			mat.doubleSided = (doubleSided != 0u);
		}

		// Meshes
		uint32_t meshCount = 0;
		if (!r.ReadPod(meshCount) || meshCount > r.size - r.offset)
			return false;
		outModel.meshes.resize(meshCount);
		for (uint32_t i = 0; i < meshCount; ++i)
		{
			ImportedMesh& mesh = outModel.meshes[i];
			uint8_t		  hasMat = 0;
			if (!r.ReadPod(mesh.id) || !r.ReadPod(hasMat) || hasMat > 1u)
				return false;
			if (hasMat != 0u)
			{
				ImportedId matId = 0;
				if (!r.ReadPod(matId))
					return false;
				mesh.materialId = matId;
			}
			if (!r.ReadVector3(mesh.min) || !r.ReadVector3(mesh.max))
				return false;

			uint32_t vertCount = 0;
			if (!r.ReadPod(vertCount))
				return false;
			const size_t vertBytes = static_cast<size_t>(vertCount) * sizeof(VertexData);
			if (vertCount > (std::numeric_limits<size_t>::max() / sizeof(VertexData)) || vertBytes > r.size - r.offset)
				return false;
			mesh.vertices.resize(vertCount);
			if (!r.ReadBytes(mesh.vertices.data(), vertBytes))
				return false;

			uint32_t idxCount = 0;
			if (!r.ReadPod(idxCount))
				return false;
			const size_t idxBytes = static_cast<size_t>(idxCount) * sizeof(uint32_t);
			if (idxCount > (std::numeric_limits<size_t>::max() / sizeof(uint32_t)) || idxBytes > r.size - r.offset)
				return false;
			mesh.indices.resize(idxCount);
			if (!r.ReadBytes(mesh.indices.data(), idxBytes))
				return false;
		}

		// Nodes
		uint32_t nodeCount = 0;
		if (!r.ReadPod(nodeCount) || nodeCount > r.size - r.offset)
			return false;
		outModel.nodes.resize(nodeCount);
		for (uint32_t i = 0; i < nodeCount; ++i)
		{
			ImportedNode& node = outModel.nodes[i];
			if (!r.ReadString(node.name) || !r.ReadMatrix4(node.transform))
				return false;

			uint32_t nodeMeshCount = 0;
			if (!r.ReadPod(nodeMeshCount))
				return false;
			const size_t nodeMeshBytes = static_cast<size_t>(nodeMeshCount) * sizeof(ImportedId);
			if (nodeMeshCount > (std::numeric_limits<size_t>::max() / sizeof(ImportedId)) || nodeMeshBytes > r.size - r.offset)
				return false;
			node.meshes.resize(nodeMeshCount);
			if (!r.ReadBytes(node.meshes.data(), nodeMeshBytes))
				return false;

			uint32_t childCount = 0;
			if (!r.ReadPod(childCount))
				return false;
			const size_t childBytes = static_cast<size_t>(childCount) * sizeof(ImportedId);
			if (childCount > (std::numeric_limits<size_t>::max() / sizeof(ImportedId)) || childBytes > r.size - r.offset)
				return false;
			node.children.resize(childCount);
			if (!r.ReadBytes(node.children.data(), childBytes))
				return false;

			uint8_t hasLight = 0;
			if (!r.ReadPod(hasLight) || hasLight > 1u)
				return false;
			if (hasLight != 0u)
			{
				ImportedLight l{};
				uint8_t		  lightType = 0;
				if (!r.ReadPod(lightType) || lightType > static_cast<uint8_t>(EImportedLightType::Spot) ||
					!r.ReadVector3(l.color) ||
					!r.ReadPod(l.luminousPowerLm) ||
					!r.ReadPod(l.illuminanceLux) ||
					!r.ReadPod(l.radius) ||
					!r.ReadVector3(l.direction) ||
					!r.ReadPod(l.innerConeAngle) ||
					!r.ReadPod(l.outerConeAngle))
				{
					return false;
				}
				l.type = static_cast<EImportedLightType>(lightType);
				node.light = l;
			}
		}

		// Root nodes
		uint32_t rootCount = 0;
		if (!r.ReadPod(rootCount))
			return false;
		const size_t rootBytes = static_cast<size_t>(rootCount) * sizeof(ImportedId);
		if (rootCount > (std::numeric_limits<size_t>::max() / sizeof(ImportedId)) || rootBytes > r.size - r.offset)
			return false;
		outModel.rootNodes.resize(rootCount);
		if (!r.ReadBytes(outModel.rootNodes.data(), rootBytes))
			return false;

		return r.offset == r.size;
	}
}
