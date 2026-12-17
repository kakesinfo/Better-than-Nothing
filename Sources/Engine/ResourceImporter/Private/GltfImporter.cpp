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

#define TINYGLTF_IMPLEMENTATION
#define TINYGLTF_NO_STB_IMAGE
#define TINYGLTF_NO_STB_IMAGE_WRITE
#define TINYGLTF_NO_EXTERNAL_IMAGE

#include <Common/AssetPath.hpp>
#include <Common/Logger.hpp>
#include <ResourceImporter/Importer.hpp>
#include <ResourceImporter/ResourceImporter_Types.hpp>
#include <algorithm>
#include <cctype>
#include <cstring>
#include <filesystem>
#include <functional>
#include <limits>
#include <map>
#include <meshoptimizer.h>
#include <tiny_gltf.h>

namespace BetterThanNothing
{
	static EImportedAlphaMode Internal_RetrieveAlphaMode(const std::string& value)
	{
		if (value == "OPAQUE" || value.empty())
			return EImportedAlphaMode::Opaque;
		if (value == "MASK")
			return EImportedAlphaMode::Mask;
		if (value == "BLEND")
			return EImportedAlphaMode::Blend;
		throw std::runtime_error("Unknown Alpha Mode value: " + value);
	}

	ImportedModel GltfImporter::Import(const ModelImportInfo& input)
	{
		ImportedModel importedModel;
		importedModel.path = input.path;

		tinygltf::Model	   gltfModel;
		tinygltf::TinyGLTF loader;
		std::string		   err;
		std::string		   warn;

		const std::string	  resolvedPath = AssetPath::Resolve(input.path);
		std::filesystem::path filePath(resolvedPath);
		std::string			  ext = filePath.extension().string();
		std::ranges::transform(ext, ext.begin(), [](const unsigned char c) { return static_cast<char>(std::tolower(c)); });

		const bool ret = (ext == ".glb") ? loader.LoadBinaryFromFile(&gltfModel, &err, &warn, resolvedPath)
										 : loader.LoadASCIIFromFile(&gltfModel, &err, &warn, resolvedPath);

		if (!warn.empty())
			Logger::Log<WARNING>("TinyGLTF warning: {}", warn);

		if (!err.empty())
			throw std::runtime_error("TinyGLTF error: " + err);

		if (!ret)
			throw std::runtime_error("Failed to parse glTF file: " + input.path);

		importedModel.materials.reserve(gltfModel.materials.size());
		for (size_t matIdx = 0; matIdx < gltfModel.materials.size(); ++matIdx)
		{
			const auto&		 gltfMat = gltfModel.materials[matIdx];
			ImportedMaterial mat{};
			mat.id = static_cast<uint32_t>(matIdx);
			mat.alphaMode = Internal_RetrieveAlphaMode(gltfMat.alphaMode);
			mat.alphaCutoff = static_cast<float>(gltfMat.alphaCutoff);

			if (gltfMat.pbrMetallicRoughness.baseColorFactor.size() == 4)
			{
				mat.baseColorFactor = Vector4(
					static_cast<float>(gltfMat.pbrMetallicRoughness.baseColorFactor[0]),
					static_cast<float>(gltfMat.pbrMetallicRoughness.baseColorFactor[1]),
					static_cast<float>(gltfMat.pbrMetallicRoughness.baseColorFactor[2]),
					static_cast<float>(gltfMat.pbrMetallicRoughness.baseColorFactor[3])
				);
			}
			mat.metallicFactor = static_cast<float>(gltfMat.pbrMetallicRoughness.metallicFactor);
			mat.roughnessFactor = static_cast<float>(gltfMat.pbrMetallicRoughness.roughnessFactor);

			std::string lowerName = gltfMat.name;
			std::ranges::transform(lowerName, lowerName.begin(), [](const unsigned char c) { return static_cast<char>(std::tolower(c)); });
			if (mat.alphaMode == EImportedAlphaMode::Blend &&
				(lowerName.find("leaf") != std::string::npos || lowerName.find("foliage") != std::string::npos || lowerName.find("leaves") != std::string::npos))
			{
				mat.alphaMode = EImportedAlphaMode::Mask;
				mat.alphaCutoff = 0.45f;
			}

			if (gltfMat.pbrMetallicRoughness.baseColorTexture.index >= 0)
			{
				const int texIndex = gltfMat.pbrMetallicRoughness.baseColorTexture.index;
				const int sourceIndex = gltfModel.textures[texIndex].source;
				if (sourceIndex >= 0 && static_cast<size_t>(sourceIndex) < gltfModel.images.size() && !gltfModel.images[sourceIndex].uri.empty())
					mat.diffuseTexturePath = (filePath.parent_path() / gltfModel.images[sourceIndex].uri).string();
			}

			if (gltfMat.normalTexture.index >= 0)
			{
				const int texIndex = gltfMat.normalTexture.index;
				const int sourceIndex = gltfModel.textures[texIndex].source;
				if (sourceIndex >= 0 && static_cast<size_t>(sourceIndex) < gltfModel.images.size() && !gltfModel.images[sourceIndex].uri.empty())
					mat.normalTexturePath = (filePath.parent_path() / gltfModel.images[sourceIndex].uri).string();
			}

			if (gltfMat.pbrMetallicRoughness.metallicRoughnessTexture.index >= 0)
			{
				const int texIndex = gltfMat.pbrMetallicRoughness.metallicRoughnessTexture.index;
				const int sourceIndex = gltfModel.textures[texIndex].source;
				if (sourceIndex >= 0 && static_cast<size_t>(sourceIndex) < gltfModel.images.size() && !gltfModel.images[sourceIndex].uri.empty())
					mat.metallicRoughnessTexturePath = (filePath.parent_path() / gltfModel.images[sourceIndex].uri).string();
			}

			importedModel.materials.push_back(std::move(mat));
		}

		auto computeNodeLocalTransform = [](const tinygltf::Node& gltfNode) -> Matrix4 {
			if (gltfNode.matrix.size() == 16)
			{
				float matData[16];
				for (int i = 0; i < 16; ++i)
					matData[i] = static_cast<float>(gltfNode.matrix[i]);
				return Matrix4::FromColumnMajor(matData);
			}

			Vector3 translation = Vector3::Zero;
			if (gltfNode.translation.size() == 3)
			{
				translation = Vector3{
					static_cast<float>(gltfNode.translation[0]),
					static_cast<float>(gltfNode.translation[1]),
					static_cast<float>(gltfNode.translation[2])
				};
			}

			Vector3 scale = Vector3::One;
			if (gltfNode.scale.size() == 3)
			{
				scale = Vector3{
					static_cast<float>(gltfNode.scale[0]),
					static_cast<float>(gltfNode.scale[1]),
					static_cast<float>(gltfNode.scale[2])
				};
			}

			Quaternion rotation = Quaternion::Identity;
			if (gltfNode.rotation.size() == 4)
			{
				rotation = Quaternion{
					static_cast<float>(gltfNode.rotation[3]),
					static_cast<float>(gltfNode.rotation[0]),
					static_cast<float>(gltfNode.rotation[1]),
					static_cast<float>(gltfNode.rotation[2])
				}.Normalized();
			}

			return Matrix4::TRS(translation, rotation, scale);
		};

		auto extractPrimitiveData = [&](const tinygltf::Primitive& primitive, std::vector<VertexData>& outVertices, std::vector<uint32_t>& outIndices) -> bool {
			if (!primitive.attributes.contains("POSITION"))
				return false;

			const tinygltf::Accessor&	posAccessor = gltfModel.accessors[primitive.attributes.at("POSITION")];
			const tinygltf::BufferView& posBufferView = gltfModel.bufferViews[posAccessor.bufferView];
			const tinygltf::Buffer&		posBuffer = gltfModel.buffers[posBufferView.buffer];

			const uint8_t* posPtr = posBuffer.data.data() + posBufferView.byteOffset + posAccessor.byteOffset;
			const size_t   posStride = posBufferView.byteStride == 0 ? sizeof(float) * 3 : posBufferView.byteStride;

			outVertices.reserve(posAccessor.count);
			for (size_t i = 0; i < posAccessor.count; ++i)
			{
				const auto* position = reinterpret_cast<const float*>(posPtr + (i * posStride));
				VertexData	vertex{};
				if (input.preTransform)
					vertex.position = {position[0], position[1], position[2]};
				else
					vertex.position = {position[0], position[2], -position[1]};
				vertex.color = {1.0f, 1.0f, 1.0f};
				vertex.normal = {0.0f, 1.0f, 0.0f};
				outVertices.push_back(vertex);
			}

			if (outVertices.empty())
				return false;

			if (primitive.attributes.contains("NORMAL"))
			{
				const tinygltf::Accessor&	normAccessor = gltfModel.accessors[primitive.attributes.at("NORMAL")];
				const tinygltf::BufferView& normBufferView = gltfModel.bufferViews[normAccessor.bufferView];
				const tinygltf::Buffer&		normBuffer = gltfModel.buffers[normBufferView.buffer];

				const uint8_t* normPtr = normBuffer.data.data() + normBufferView.byteOffset + normAccessor.byteOffset;
				const size_t   normStride = normBufferView.byteStride == 0 ? sizeof(float) * 3 : normBufferView.byteStride;

				const size_t count = std::min(normAccessor.count, outVertices.size());
				for (size_t i = 0; i < count; ++i)
				{
					const auto* normal = reinterpret_cast<const float*>(normPtr + (i * normStride));
					if (input.preTransform)
						outVertices[i].normal = {normal[0], normal[1], normal[2]};
					else
						outVertices[i].normal = {normal[0], normal[2], -normal[1]};
				}
			}

			if (primitive.attributes.contains("TEXCOORD_0"))
			{
				const tinygltf::Accessor&	texAccessor = gltfModel.accessors[primitive.attributes.at("TEXCOORD_0")];
				const tinygltf::BufferView& texBufferView = gltfModel.bufferViews[texAccessor.bufferView];
				const tinygltf::Buffer&		texBuffer = gltfModel.buffers[texBufferView.buffer];

				const uint8_t* texPtr = texBuffer.data.data() + texBufferView.byteOffset + texAccessor.byteOffset;
				const size_t   texStride = texBufferView.byteStride == 0 ? sizeof(float) * 2 : texBufferView.byteStride;

				const size_t count = std::min(texAccessor.count, outVertices.size());
				for (size_t i = 0; i < count; ++i)
				{
					const auto* texCoord = reinterpret_cast<const float*>(texPtr + (i * texStride));
					outVertices[i].uv = {texCoord[0], texCoord[1]};
				}
			}

			if (primitive.indices >= 0)
			{
				const tinygltf::Accessor&	indexAccessor = gltfModel.accessors[primitive.indices];
				const tinygltf::BufferView& indexBufferView = gltfModel.bufferViews[indexAccessor.bufferView];
				const tinygltf::Buffer&		indexBuffer = gltfModel.buffers[indexBufferView.buffer];

				const uint8_t* dataPtr = indexBuffer.data.data() + indexBufferView.byteOffset + indexAccessor.byteOffset;
				outIndices.reserve(indexAccessor.count);
				for (size_t i = 0; i < indexAccessor.count; ++i)
				{
					uint32_t index = 0;
					if (indexAccessor.componentType == TINYGLTF_COMPONENT_TYPE_UNSIGNED_BYTE)
						index = dataPtr[i];
					else if (indexAccessor.componentType == TINYGLTF_COMPONENT_TYPE_UNSIGNED_SHORT)
						index = reinterpret_cast<const uint16_t*>(dataPtr)[i];
					else if (indexAccessor.componentType == TINYGLTF_COMPONENT_TYPE_UNSIGNED_INT)
						index = reinterpret_cast<const uint32_t*>(dataPtr)[i];
					outIndices.push_back(index);
				}
			}
			else
			{
				outIndices.resize(outVertices.size());
				for (size_t i = 0; i < outVertices.size(); ++i)
					outIndices[i] = static_cast<uint32_t>(i);
			}

			return !outIndices.empty();
		};

		auto optimizeMesh = [](ImportedMesh& mesh) {
			const size_t vertexCountIn = mesh.vertices.size();
			const size_t indexCountIn = mesh.indices.size();

			std::vector<unsigned int> remap(vertexCountIn);
			const size_t			  uniqueVertexCount = meshopt_generateVertexRemap(
				remap.data(),
				mesh.indices.data(),
				indexCountIn,
				mesh.vertices.data(),
				vertexCountIn,
				sizeof(VertexData)
			);

			std::vector<VertexData> newVertices(uniqueVertexCount);
			std::vector<uint32_t>	newIndices(indexCountIn);

			meshopt_remapVertexBuffer(newVertices.data(), mesh.vertices.data(), vertexCountIn, sizeof(VertexData), remap.data());
			meshopt_remapIndexBuffer(newIndices.data(), mesh.indices.data(), indexCountIn, remap.data());

			meshopt_optimizeVertexCache(newIndices.data(), newIndices.data(), indexCountIn, uniqueVertexCount);
			meshopt_optimizeOverdraw(newIndices.data(), newIndices.data(), indexCountIn, &newVertices[0].position.x(), uniqueVertexCount, sizeof(VertexData), 1.05f);
			meshopt_optimizeVertexFetch(newVertices.data(), newIndices.data(), indexCountIn, newVertices.data(), uniqueVertexCount, sizeof(VertexData));

			Vector3 meshMin(std::numeric_limits<float>::max());
			Vector3 meshMax(std::numeric_limits<float>::lowest());
			for (const auto& vert : newVertices)
			{
				meshMin = Vector3::Min(meshMin, vert.position);
				meshMax = Vector3::Max(meshMax, vert.position);
			}

			mesh.min = meshMin;
			mesh.max = meshMax;
			mesh.vertices = std::move(newVertices);
			mesh.indices = std::move(newIndices);
		};

		if (input.preTransform)
		{
			std::vector<Matrix4> nodeLocalTransforms;
			nodeLocalTransforms.reserve(gltfModel.nodes.size());
			for (const auto& gltfNode : gltfModel.nodes)
				nodeLocalTransforms.push_back(computeNodeLocalTransform(gltfNode));

			std::vector<int> rootNodeIndices;
			if (!gltfModel.scenes.empty())
			{
				const int sceneIdx = gltfModel.defaultScene >= 0 ? gltfModel.defaultScene : 0;
				rootNodeIndices = gltfModel.scenes[sceneIdx].nodes;
			}
			else
			{
				for (size_t i = 0; i < gltfModel.nodes.size(); ++i)
					rootNodeIndices.push_back(static_cast<int>(i));
			}

			std::map<int64_t, ImportedMesh> mergedByMaterial;

			std::function<void(int, const Matrix4&)> traverseNode = [&](const int nodeIdx, const Matrix4& parentMat) {
				if (nodeIdx < 0 || static_cast<size_t>(nodeIdx) >= gltfModel.nodes.size())
					return;

				const auto&	  gltfNode = gltfModel.nodes[nodeIdx];
				const Matrix4 worldMat = parentMat * nodeLocalTransforms[nodeIdx];
				const glm::mat4 worldGlm = worldMat.Value();
				const glm::mat3 normalMat = glm::transpose(glm::inverse(glm::mat3(worldGlm)));
				const bool		flipWinding = glm::determinant(glm::mat3(worldGlm)) < 0.0f;

				if (gltfNode.mesh >= 0 && static_cast<size_t>(gltfNode.mesh) < gltfModel.meshes.size())
				{
					const auto& gltfMesh = gltfModel.meshes[gltfNode.mesh];
					for (const auto& primitive : gltfMesh.primitives)
					{
						if (primitive.mode != TINYGLTF_MODE_TRIANGLES)
							continue;

						std::vector<VertexData> primVerts;
						std::vector<uint32_t>	primIndices;
						if (!extractPrimitiveData(primitive, primVerts, primIndices))
							continue;

						const int64_t matKey = primitive.material >= 0 ? static_cast<int64_t>(primitive.material) : -1;
						ImportedMesh& target = mergedByMaterial[matKey];
						if (matKey >= 0 && !target.materialId.has_value())
							target.materialId = static_cast<ImportedId>(matKey);

						const auto baseVertex = static_cast<uint32_t>(target.vertices.size());
						target.vertices.reserve(target.vertices.size() + primVerts.size());
						for (auto v : primVerts)
						{
							const Vector4 tp = worldMat * Vector4(v.position.GetX(), v.position.GetY(), v.position.GetZ(), 1.0f);
							v.position = Vector3(tp.GetX(), tp.GetY(), tp.GetZ());

							glm::vec3 n = normalMat * v.normal.Value();
							const float nLen = glm::length(n);
							v.normal = nLen > 1e-6f ? Vector3(n / nLen) : Vector3(0.0f, 1.0f, 0.0f);

							target.vertices.push_back(v);
						}

						target.indices.reserve(target.indices.size() + primIndices.size());
						if (flipWinding)
						{
							for (size_t i = 0; i + 2 < primIndices.size(); i += 3)
							{
								target.indices.push_back(baseVertex + primIndices[i]);
								target.indices.push_back(baseVertex + primIndices[i + 2]);
								target.indices.push_back(baseVertex + primIndices[i + 1]);
							}
						}
						else
						{
							for (const uint32_t idx : primIndices)
								target.indices.push_back(baseVertex + idx);
						}
					}
				}

				for (const int childIdx : gltfNode.children)
					traverseNode(childIdx, worldMat);
			};

			for (const int rootIdx : rootNodeIndices)
				traverseNode(rootIdx, Matrix4::Identity);

			ImportedNode rootNode{};
			rootNode.name = filePath.stem().string();
			rootNode.transform = Matrix4::Identity;

			for (auto& [matKey, mergedMesh] : mergedByMaterial)
			{
				if (mergedMesh.vertices.empty() || mergedMesh.indices.empty())
					continue;
				optimizeMesh(mergedMesh);
				mergedMesh.id = static_cast<uint32_t>(importedModel.meshes.size());
				rootNode.meshes.push_back(mergedMesh.id);
				importedModel.meshes.push_back(std::move(mergedMesh));
			}

			importedModel.nodes.push_back(std::move(rootNode));
			importedModel.rootNodes.push_back(0);
			return importedModel;
		}

		// Map each glTF mesh index to the list of imported primitive mesh indices
		std::vector<std::vector<ImportedId>> meshPrimitiveMap(gltfModel.meshes.size());

		for (size_t gltfMeshIdx = 0; gltfMeshIdx < gltfModel.meshes.size(); ++gltfMeshIdx)
		{
			const auto& gltfMesh = gltfModel.meshes[gltfMeshIdx];
			for (const auto& primitive : gltfMesh.primitives)
			{
				if (primitive.mode != TINYGLTF_MODE_TRIANGLES)
					continue;

				ImportedMesh currentMesh{};
				currentMesh.id = static_cast<uint32_t>(importedModel.meshes.size());

				if (primitive.material >= 0)
					currentMesh.materialId = static_cast<ImportedId>(primitive.material);

				if (!extractPrimitiveData(primitive, currentMesh.vertices, currentMesh.indices))
					continue;

				optimizeMesh(currentMesh);

				meshPrimitiveMap[gltfMeshIdx].push_back(currentMesh.id);
				importedModel.meshes.push_back(std::move(currentMesh));
			}
		}

		importedModel.nodes.reserve(gltfModel.nodes.size());
		for (const auto& gltfNode : gltfModel.nodes)
		{
			ImportedNode node{};
			node.name = gltfNode.name;
			node.transform = computeNodeLocalTransform(gltfNode);

			if (gltfNode.mesh >= 0 && static_cast<size_t>(gltfNode.mesh) < meshPrimitiveMap.size())
				node.meshes = meshPrimitiveMap[gltfNode.mesh];

			node.children.reserve(gltfNode.children.size());
			for (const int childIdx : gltfNode.children)
			{
				if (childIdx >= 0)
					node.children.push_back(static_cast<ImportedId>(childIdx));
			}

			importedModel.nodes.push_back(std::move(node));
		}

		if (!gltfModel.scenes.empty())
		{
			const int sceneIdx = gltfModel.defaultScene >= 0 ? gltfModel.defaultScene : 0;
			for (const int rootNodeIdx : gltfModel.scenes[sceneIdx].nodes)
			{
				if (rootNodeIdx >= 0)
					importedModel.rootNodes.push_back(static_cast<ImportedId>(rootNodeIdx));
			}
		}
		else
		{
			for (size_t i = 0; i < importedModel.nodes.size(); ++i)
				importedModel.rootNodes.push_back(static_cast<ImportedId>(i));
		}

		return importedModel;
	}
}
