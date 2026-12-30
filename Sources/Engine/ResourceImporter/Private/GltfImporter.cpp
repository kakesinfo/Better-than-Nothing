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
#include <Common/JobSystem.hpp>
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

	namespace
	{
		// glTF range 0 means infinite; the engine needs a finite cutoff radius.
		// 3 m suits small local lights (candles, lamps): tight warm pools, and few
		// lights per screen tile so the clustered cull stays effective.
		constexpr float kDefaultImportedLightRadius = 3.0f;
		constexpr float kFourPi = 12.566370614359172f;

		// Converts a glTF KHR_lights_punctual light definition to the engine's photometric
		// units. Returns nullopt for lights the engine cannot represent: zero-intensity
		// lights (they would contribute nothing).
		std::optional<ImportedLight> Internal_ConvertLightDefinition(const tinygltf::Light& gltfLight, const float intensityScale)
		{
			if (gltfLight.intensity <= 0.0)
				return std::nullopt;

			ImportedLight light{};
			if (gltfLight.color.size() >= 3)
			{
				light.color = Vector3(
					static_cast<float>(gltfLight.color[0]),
					static_cast<float>(gltfLight.color[1]),
					static_cast<float>(gltfLight.color[2])
				);
			}

			const float intensity = static_cast<float>(gltfLight.intensity) * intensityScale;
			if (gltfLight.type == "directional")
			{
				light.type = EImportedLightType::Directional;
				// glTF directional intensity is already expressed in lux.
				light.illuminanceLux = intensity;
			}
			else if (gltfLight.type == "point" || gltfLight.type == "spot")
			{
				light.type = gltfLight.type == "spot" ? EImportedLightType::Spot : EImportedLightType::Point;
				// glTF point/spot intensity is in candela; the engine stores the total
				// luminous flux in lumens (the deferred shader divides by 4PI). For spots
				// the cone attenuation shapes the beam on top of this flux.
				light.luminousPowerLm = intensity * kFourPi;
				// glTF range 0 means infinite; the engine needs a finite cutoff radius.
				light.radius = gltfLight.range > 0.0 ? static_cast<float>(gltfLight.range) : kDefaultImportedLightRadius;
				if (light.type == EImportedLightType::Spot)
				{
					// glTF stores the cone angles in radians (inner < outer).
					light.innerConeAngle = static_cast<float>(gltfLight.spot.innerConeAngle);
					light.outerConeAngle = static_cast<float>(gltfLight.spot.outerConeAngle);
				}
			}
			else
			{
				return std::nullopt;
			}

			return light;
		}

		// glTF punctual lights emit along the node's local -Z axis.
		Vector3 Internal_LightDirectionFromWorldMatrix(const Matrix4& worldMatrix)
		{
			const Vector4 dir = worldMatrix * Vector4(0.0f, 0.0f, -1.0f, 0.0f);
			const Vector3 direction(dir.GetX(), dir.GetY(), dir.GetZ());
			const float	  len = direction.Magnitude();
			return len > 1e-6f ? direction / len : Vector3(0.0f, -1.0f, 0.0f);
		}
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

		// KHR_lights_punctual: convert light definitions once; nodes reference them by index.
		std::vector<std::optional<ImportedLight>> convertedLights(gltfModel.lights.size());
		for (size_t lightIdx = 0; lightIdx < gltfModel.lights.size(); ++lightIdx)
		{
			const auto& gltfLight = gltfModel.lights[lightIdx];
			convertedLights[lightIdx] = Internal_ConvertLightDefinition(gltfLight, input.lightIntensityScale);
			if (convertedLights[lightIdx].has_value())
				continue;

			if (gltfLight.intensity <= 0.0)
				Logger::Log<WARNING>("glTF light '{}' has zero intensity and will be skipped", gltfLight.name);
			else
				Logger::Log<WARNING>("glTF light '{}' (type '{}') is not supported yet and will be skipped", gltfLight.name, gltfLight.type);
		}

		importedModel.materials.reserve(gltfModel.materials.size());
		for (size_t matIdx = 0; matIdx < gltfModel.materials.size(); ++matIdx)
		{
			const auto&		 gltfMat = gltfModel.materials[matIdx];
			ImportedMaterial mat{};
			mat.id = static_cast<uint32_t>(matIdx);
			mat.alphaMode = Internal_RetrieveAlphaMode(gltfMat.alphaMode);
			mat.alphaCutoff = static_cast<float>(gltfMat.alphaCutoff);
			mat.doubleSided = gltfMat.doubleSided;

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

			if (gltfMat.emissiveFactor.size() == 3)
			{
				mat.emissiveFactor = Vector3(
					static_cast<float>(gltfMat.emissiveFactor[0]),
					static_cast<float>(gltfMat.emissiveFactor[1]),
					static_cast<float>(gltfMat.emissiveFactor[2])
				);
			}

			// KHR_materials_emissive_strength: tinygltf does not parse this extension
			// natively, so read it from the raw extensions map and fold the strength into
			// emissiveFactor. Components may exceed 1.0 afterwards, which is fine: the
			// emissive gbuffer target is RGBA16F.
			if (const auto extIt = gltfMat.extensions.find("KHR_materials_emissive_strength");
				extIt != gltfMat.extensions.end())
			{
				const tinygltf::Value& ext = extIt->second;
				if (ext.IsObject() && ext.Has("emissiveStrength"))
				{
					const tinygltf::Value& strengthValue = ext.Get("emissiveStrength");
					if (strengthValue.IsNumber())
						mat.emissiveFactor = mat.emissiveFactor * static_cast<float>(strengthValue.GetNumberAsDouble());
				}
			}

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

			// glTF occlusionTexture: R channel holds the AO value per spec. Kept as a
			// separate texture (Option A architecture: glTF MR + separate AO, no packed MRAO).
			if (gltfMat.occlusionTexture.index >= 0)
			{
				const int texIndex = gltfMat.occlusionTexture.index;
				const int sourceIndex = gltfModel.textures[texIndex].source;
				if (sourceIndex >= 0 && static_cast<size_t>(sourceIndex) < gltfModel.images.size() && !gltfModel.images[sourceIndex].uri.empty())
					mat.occlusionTexturePath = (filePath.parent_path() / gltfModel.images[sourceIndex].uri).string();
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
		std::vector<ImportedNode>	   lightNodes;

			std::function<void(int, const Matrix4&)> traverseNode = [&](const int nodeIdx, const Matrix4& parentMat) {
				if (nodeIdx < 0 || static_cast<size_t>(nodeIdx) >= gltfModel.nodes.size())
					return;

				const auto&	  gltfNode = gltfModel.nodes[nodeIdx];
				const Matrix4 worldMat = parentMat * nodeLocalTransforms[nodeIdx];
				const glm::mat4 worldGlm = worldMat.Value();
				const glm::mat3 normalMat = glm::transpose(glm::inverse(glm::mat3(worldGlm)));
				const bool		flipWinding = glm::determinant(glm::mat3(worldGlm)) < 0.0f;

				if (gltfNode.light >= 0 && static_cast<size_t>(gltfNode.light) < convertedLights.size())
				{
					const auto& converted = convertedLights[static_cast<size_t>(gltfNode.light)];
					if (converted.has_value())
					{
						ImportedLight light = converted.value();
						if (light.type == EImportedLightType::Directional || light.type == EImportedLightType::Spot)
							light.direction = Internal_LightDirectionFromWorldMatrix(worldMat);

						ImportedNode lightNode{};
						lightNode.name = gltfNode.name.empty() ? ("light_" + std::to_string(nodeIdx)) : gltfNode.name;
						lightNode.transform = worldMat;
						lightNode.light = std::move(light);
						lightNodes.push_back(std::move(lightNode));
					}
				}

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
				mergedMesh.id = static_cast<uint32_t>(importedModel.meshes.size());
				rootNode.meshes.push_back(mergedMesh.id);
				importedModel.meshes.push_back(std::move(mergedMesh));
			}

			const auto meshCount = static_cast<uint32_t>(importedModel.meshes.size());
			if (input.jobSystem && meshCount > 1u)
			{
				input.jobSystem->ParallelFor(meshCount, [&](const uint32_t i) { optimizeMesh(importedModel.meshes[i]); });
			}
			else
			{
				for (uint32_t i = 0; i < meshCount; ++i)
					optimizeMesh(importedModel.meshes[i]);
			}

			importedModel.nodes.push_back(std::move(rootNode));

			// Light nodes carry an already world-space transform; parent them to the
			// identity root so Scene::LoadModel spawns them at the correct placement.
			for (auto& lightNode : lightNodes)
			{
				importedModel.nodes[0].children.push_back(static_cast<ImportedId>(importedModel.nodes.size()));
				importedModel.nodes.push_back(std::move(lightNode));
			}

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

				meshPrimitiveMap[gltfMeshIdx].push_back(currentMesh.id);
				importedModel.meshes.push_back(std::move(currentMesh));
			}
		}

		const auto meshCount = static_cast<uint32_t>(importedModel.meshes.size());
		if (input.jobSystem && meshCount > 1u)
		{
			input.jobSystem->ParallelFor(meshCount, [&](const uint32_t i) { optimizeMesh(importedModel.meshes[i]); });
		}
		else
		{
			for (uint32_t i = 0; i < meshCount; ++i)
				optimizeMesh(importedModel.meshes[i]);
		}

		// World transforms are only needed to resolve directional light directions
		// (point lights inherit their node transform at runtime).
		std::vector<Matrix4> nodeWorldTransforms;
		if (!convertedLights.empty())
		{
			nodeWorldTransforms.resize(gltfModel.nodes.size());
			std::vector<Matrix4> nodeLocalTransforms;
			nodeLocalTransforms.reserve(gltfModel.nodes.size());
			for (const auto& gltfNode : gltfModel.nodes)
				nodeLocalTransforms.push_back(computeNodeLocalTransform(gltfNode));

			std::vector<bool> visited(gltfModel.nodes.size(), false);
			std::function<void(int, const Matrix4&)> computeWorld = [&](const int nodeIdx, const Matrix4& parentMat) {
				if (nodeIdx < 0 || static_cast<size_t>(nodeIdx) >= gltfModel.nodes.size() || visited[nodeIdx])
					return;
				visited[nodeIdx] = true;
				const Matrix4 worldMat = parentMat * nodeLocalTransforms[nodeIdx];
				nodeWorldTransforms[nodeIdx] = worldMat;
				for (const int childIdx : gltfModel.nodes[nodeIdx].children)
					computeWorld(childIdx, worldMat);
			};

			if (!gltfModel.scenes.empty())
			{
				const int sceneIdx = gltfModel.defaultScene >= 0 ? gltfModel.defaultScene : 0;
				for (const int rootIdx : gltfModel.scenes[sceneIdx].nodes)
					computeWorld(rootIdx, Matrix4::Identity);
			}
			else
			{
				for (size_t i = 0; i < gltfModel.nodes.size(); ++i)
					computeWorld(static_cast<int>(i), Matrix4::Identity);
			}
		}

		importedModel.nodes.reserve(gltfModel.nodes.size());
		for (size_t nodeIdx = 0; nodeIdx < gltfModel.nodes.size(); ++nodeIdx)
		{
			const auto& gltfNode = gltfModel.nodes[nodeIdx];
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

			if (gltfNode.light >= 0 && static_cast<size_t>(gltfNode.light) < convertedLights.size())
			{
				const auto& converted = convertedLights[static_cast<size_t>(gltfNode.light)];
				if (converted.has_value())
				{
					ImportedLight light = converted.value();
					if (light.type == EImportedLightType::Directional && nodeIdx < nodeWorldTransforms.size())
						light.direction = Internal_LightDirectionFromWorldMatrix(nodeWorldTransforms[nodeIdx]);
					node.light = std::move(light);
				}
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
