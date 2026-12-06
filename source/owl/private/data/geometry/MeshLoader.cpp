/**
 * @file MeshLoader.cpp
 * @author Silmaen
 * @date 26/10/2025
 * Copyright (c) 2025 All rights reserved.
 * All modification must get authorization from the author.
 */
#include "owlpch.h"

#include "GltfModel.h"
#include "GltfSkin.h"
#include "data/geometry/MeshLoader.h"
#include "data/geometry/MeshLod.h"
#include "data/geometry/MeshRange.h"
#include "data/geometry/StaticMesh.h"
#include "data/geometry/extradata/TriangleNormals.h"
#include "data/geometry/extradata/TriangleUVCoordinate.h"
#include "renderer/TextureDecoder.h"

#include <nlohmann/json.hpp>
#include <stb_image.h>
#include <ufbx.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <format>
#include <fstream>
#include <iterator>
#include <optional>
#include <span>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

using namespace owl::core;
using namespace owl::math;
using namespace owl::data::geometry;
using namespace owl::data::geometry::extradata;

namespace owl::data::geometry {

namespace {

using CornerUvs = std::vector<std::array<vec2, 3>>;
using CornerNormals = std::vector<std::array<vec3, 3>>;

// Attach the per-corner UVs and normals (one entry per triangle, or empty when the file has none) to the mesh.
void attachCornerData(StaticMesh& ioMesh, const CornerUvs& iUvs, const CornerNormals& iNormals) {
	if (!iUvs.empty())
		ioMesh.addTriangleExtraData<TriangleUVCoordinate>();
	if (!iNormals.empty())
		ioMesh.addTriangleExtraData<TriangleNormals>();
	size_t triIndex = 0;
	for (auto& [uv, normal]: MeshTriangleRange(ioMesh, meshrange::WriteUvCoords, meshrange::WriteTriangleNormals)) {
		for (uint8_t corner = 0; corner < 3; ++corner) {
			if (uv.hasValue() && triIndex < iUvs.size())
				uv.value()->setUvCoord(corner, iUvs[triIndex][corner]);
			if (normal.hasValue() && triIndex < iNormals.size())
				normal.value()->setNormal(corner, iNormals[triIndex][corner]);
		}
		++triIndex;
	}
}

void logCompleteness(const std::string& iLoader, const std::string& iName, const StaticMesh& iMesh, const bool iHasUv,
					 const bool iHasNormals) {
	OWL_CORE_DEBUG("MeshLoader: {} mesh '{}' loaded with {} vertices and {} triangles.", iLoader, iName,
				   iMesh.getVertexCount(), iMesh.getTriangleCount())
	OWL_CORE_DEBUG(
			"MeshLoader: {} mesh has {} UV coordinates and {} normals.", iLoader,
			!iHasUv || iMesh.isExtraDataDefinedOnAllTriangles<TriangleUVCoordinate>() ? "complete" : "incomplete",
			!iHasNormals || iMesh.isExtraDataDefinedOnAllTriangles<TriangleNormals>() ? "complete" : "incomplete")
}

// Decode an encoded image to RGBA8, bottom row first like every engine texture.
auto decodeImageBytes(const std::span<const uint8_t> iBytes, const std::string& iName) -> std::optional<MeshImage> {
	if (renderer::isKtx2(iBytes)) {
		const auto size = renderer::peekImageSize(iBytes);
		if (!size) {
			OWL_CORE_WARN("MeshLoader: Cannot read the cooked image '{}'.", iName)
			return std::nullopt;
		}
		return MeshImage{.size = *size, .pixels = {}, .name = iName, .cooked = {iBytes.begin(), iBytes.end()}};
	}
	int width = 0;
	int height = 0;
	int channels = 0;
	stbi_set_flip_vertically_on_load_thread(1);
	stbi_uc* pixels =
			stbi_load_from_memory(iBytes.data(), static_cast<int>(iBytes.size()), &width, &height, &channels, 4);
	stbi_set_flip_vertically_on_load_thread(0);
	if (pixels == nullptr) {
		OWL_CORE_WARN("MeshLoader: Cannot decode image '{}': {}.", iName, stbi_failure_reason())
		return std::nullopt;
	}
	const auto byteCount = static_cast<size_t>(width) * static_cast<size_t>(height) * 4u;
	MeshImage image;
	image.size = {static_cast<uint32_t>(width), static_cast<uint32_t>(height)};
	image.pixels.assign(pixels, pixels + byteCount);
	image.name = iName;
	stbi_image_free(pixels);
	return image;
}

// Bytes of a file next to a mesh file, through the reader (an asset pack) or from the disk; nothing when missing.
auto readSiblingFile(const std::filesystem::path& iBaseDirectory, const MeshFileReader& iReadFile,
					 const std::string& iRelative) -> std::optional<std::vector<uint8_t>> {
	std::string relative = iRelative;
	std::ranges::replace(relative, '\\', '/');
	const auto path = (iBaseDirectory / relative).generic_string();
	if (iReadFile)
		return iReadFile(path);
	std::ifstream file(path, std::ios::binary);
	if (!file)
		return std::nullopt;
	return std::vector<uint8_t>{std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()};
}

// Files next to an OBJ (its `.mtl`), read from the disk or through a mesh file reader.
struct ObjSiblings {
	// Folder the files are looked up in.
	std::filesystem::path baseDirectory;
	// Reader of the files, empty to read the disk.
	MeshFileReader readFile;
	// Whether a material file was opened.
	bool hasMaterialFile = false;
};

auto openObjSibling(void* iUser, ufbx_stream* oStream, const char* iPath, const size_t iPathLength,
					[[maybe_unused]] const ufbx_open_file_info* iInfo) -> bool {
	auto& siblings = *static_cast<ObjSiblings*>(iUser);
	const std::string relative{iPath, iPathLength};
	const auto bytes = readSiblingFile(siblings.baseDirectory, siblings.readFile, relative);
	if (!bytes) {
		OWL_CORE_WARN("MeshLoader: OBJ material file '{}' not found.", relative)
		return false;
	}
	ufbx_error error;
	if (!ufbx_open_memory(oStream, bytes->data(), bytes->size(), nullptr, &error)) {
		OWL_CORE_WARN("MeshLoader: Cannot read the OBJ material file '{}': {}.", relative, error.description.data)
		return false;
	}
	siblings.hasMaterialFile = true;
	return true;
}

auto findVec3(const ufbx_props& iProps, const char* iName, const ufbx_real iDefault) -> vec3 {
	const auto value = ufbx_find_vec3(&iProps, iName, ufbx_vec3{.x = iDefault, .y = iDefault, .z = iDefault});
	return vec3{static_cast<float>(value.x), static_cast<float>(value.y), static_cast<float>(value.z)};
}

// A `.mtl` key left out reads as a diffuse of 0.6, a dissolve of 1 and a shininess of 1.
auto convertObjMaterial(const ufbx_material& iSource, const std::filesystem::path& iBaseDirectory,
						const MeshFileReader& iReadFile) -> MeshMaterial {
	MeshMaterial material;
	material.name = iSource.name.data;
	const vec3 diffuse = findVec3(iSource.props, "Kd", 0.6);
	const auto dissolve = static_cast<float>(ufbx_find_real(&iSource.props, "d", 1.0));
	material.baseColorFactor = vec4{diffuse.x(), diffuse.y(), diffuse.z(), dissolve};
	if (dissolve < 1.f)
		material.alphaMode = MeshMaterial::AlphaMode::Blend;
	material.metallicFactor = 0.f;
	const auto shininess = static_cast<float>(ufbx_find_real(&iSource.props, "Ns", 1.0));
	material.roughnessFactor = shininess > 1.f ? std::sqrt(2.f / (shininess + 2.f)) : 0.5f;
	material.emissiveFactor = findVec3(iSource.props, "Ke", 0.0);
	if (const ufbx_texture* texture = iSource.fbx.diffuse_color.texture; texture != nullptr) {
		const std::string textureName = texture->relative_filename.data;
		if (const auto bytes = readSiblingFile(iBaseDirectory, iReadFile, textureName)) {
			if (auto image = decodeImageBytes(*bytes, textureName))
				material.baseColor = std::move(*image);
		} else {
			OWL_CORE_WARN("MeshLoader: Texture '{}' of material '{}' not found.", textureName, material.name)
		}
	}
	return material;
}

// A triangle of an OBJ mesh and the material slot it uses.
struct ObjFace {
	// The engine vertex index of each corner.
	std::array<uint32_t, 3> vertices{};
	// UV of each corner.
	std::array<vec2, 3> uvs{};
	// Normal of each corner.
	std::array<vec3, 3> normals{};
	// Position of the material in the converted list.
	uint32_t slot = 0;
};

// The triangles of one OBJ mesh, its positions appended to the engine mesh.
void collectObjFaces(const ufbx_mesh& iMesh, const bool iHasMaterials, const uint32_t iDefaultSlot, StaticMesh& ioMesh,
					 std::vector<ObjFace>& oFaces, bool& ioUsesDefault) {
	const auto vertexOffset = static_cast<uint32_t>(ioMesh.getVertexCount());
	for (size_t i = 0; i < iMesh.vertex_position.values.count; ++i) {
		const ufbx_vec3& pos = iMesh.vertex_position.values.data[i];
		ioMesh.addVertex(vec3{static_cast<float>(pos.x), static_cast<float>(pos.y), static_cast<float>(pos.z)});
	}
	const bool hasUv = iMesh.vertex_uv.exists;
	const bool hasNormals = iMesh.vertex_normal.exists && !iMesh.generated_normals;
	std::vector<uint32_t> corners(iMesh.max_face_triangles * 3);
	for (size_t faceIndex = 0; faceIndex < iMesh.faces.count; ++faceIndex) {
		uint32_t slot = iDefaultSlot;
		if (iHasMaterials && faceIndex < iMesh.face_material.count) {
			const uint32_t local = iMesh.face_material.data[faceIndex];
			if (local < iMesh.materials.count)
				slot = iMesh.materials.data[local]->typed_id;
		}
		ioUsesDefault = ioUsesDefault || slot == iDefaultSlot;
		const uint32_t triangles =
				ufbx_triangulate_face(corners.data(), corners.size(), &iMesh, iMesh.faces.data[faceIndex]);
		for (size_t t = 0; t < triangles; ++t) {
			ObjFace face{.slot = slot};
			for (size_t c = 0; c < 3; ++c) {
				const uint32_t corner = corners[t * 3 + c];
				face.vertices[c] = vertexOffset + iMesh.vertex_position.indices.data[corner];
				if (hasUv) {
					const ufbx_vec2& uv = iMesh.vertex_uv.values.data[iMesh.vertex_uv.indices.data[corner]];
					face.uvs[c] = vec2{static_cast<float>(uv.x), static_cast<float>(uv.y)};
				}
				if (hasNormals) {
					const ufbx_vec3& normal = iMesh.vertex_normal.values.data[iMesh.vertex_normal.indices.data[corner]];
					face.normals[c] = vec3{static_cast<float>(normal.x), static_cast<float>(normal.y),
										   static_cast<float>(normal.z)};
				}
			}
			oFaces.push_back(face);
		}
	}
}

auto buildObj(const ufbx_scene& iScene, const bool iHasMaterials, const std::string& iName,
			  const std::filesystem::path& iBaseDirectory, const MeshFileReader& iReadFile) -> LoadedMesh {
	LoadedMesh loaded;
	loaded.mesh = mkShared<StaticMesh>();
	auto& mesh = *loaded.mesh;
	bool hasUv = false;
	bool hasNormals = false;
	const auto defaultSlot = iHasMaterials ? static_cast<uint32_t>(iScene.materials.count) : 0u;
	bool usesDefault = !iHasMaterials || iScene.materials.count == 0;
	std::vector<ObjFace> faces;
	for (size_t meshIndex = 0; meshIndex < iScene.meshes.count; ++meshIndex) {
		const ufbx_mesh& source = *iScene.meshes.data[meshIndex];
		hasUv = hasUv || source.vertex_uv.exists;
		hasNormals = hasNormals || (source.vertex_normal.exists && !source.generated_normals);
		collectObjFaces(source, iHasMaterials, defaultSlot, mesh, faces, usesDefault);
	}
	// Faces are grouped by material so that every submesh covers a contiguous run of indices.
	std::ranges::stable_sort(faces, {}, &ObjFace::slot);
	mesh.reserveTriangles(faces.size());
	CornerUvs uvCoords;
	CornerNormals normals;
	uvCoords.reserve(hasUv ? faces.size() : 0);
	normals.reserve(hasNormals ? faces.size() : 0);
	for (const auto& face: faces) {
		if (hasUv)
			uvCoords.push_back(face.uvs);
		if (hasNormals)
			normals.push_back(face.normals);
		if (loaded.submeshes.empty() || loaded.submeshes.back().materialIndex != face.slot)
			loaded.submeshes.push_back({.firstIndex = static_cast<uint32_t>(mesh.getTriangleCount() * 3),
										.indexCount = 0,
										.materialIndex = face.slot});
		loaded.submeshes.back().indexCount += 3;
		mesh.addTriangle(face.vertices);
	}
	attachCornerData(mesh, uvCoords, normals);
	logCompleteness("OBJ", iName, mesh, hasUv, hasNormals);
	loaded.materials.clear();
	if (iHasMaterials) {
		for (size_t i = 0; i < iScene.materials.count; ++i)
			loaded.materials.push_back(convertObjMaterial(*iScene.materials.data[i], iBaseDirectory, iReadFile));
	}
	if (usesDefault)
		loaded.materials.emplace_back();
	return loaded;
}

// An OBJ read from its bytes, its `.mtl` and textures looked up next to it.
auto parseObj(const std::span<const uint8_t> iData, const std::string& iName,
			  const std::filesystem::path& iBaseDirectory, const MeshFileReader& iReadFile) -> LoadedMesh {
	ObjSiblings siblings{.baseDirectory = iBaseDirectory, .readFile = iReadFile, .hasMaterialFile = false};
	ufbx_load_opts opts{};
	opts.file_format = UFBX_FILE_FORMAT_OBJ;
	opts.load_external_files = true;
	opts.ignore_missing_external_files = true;
	opts.obj_merge_objects = true;
	opts.obj_merge_groups = true;
	opts.open_file_cb.fn = &openObjSibling;
	opts.open_file_cb.user = &siblings;
	ufbx_error error;
	ufbx_scene* scene = ufbx_load_memory(iData.data(), iData.size(), &opts, &error);
	if (scene == nullptr) {
		OWL_CORE_ERROR("MeshLoader: Failed to load OBJ '{}': {}.", iName, error.description.data)
		return {};
	}
	auto loaded = buildObj(*scene, siblings.hasMaterialFile, iName, iBaseDirectory, iReadFile);
	ufbx_free_scene(scene);
	return loaded;
}

// Float elements of an accessor, its byte stride honoured; empty when it is missing or not made of floats.
template<size_t N>
auto readFloats(const tg3_model& iModel, const int32_t iAccessor) -> std::vector<std::array<float, N>> {
	if (iAccessor < 0 || static_cast<size_t>(iAccessor) >= iModel.accessors_count)
		return {};
	const auto& accessor = iModel.accessors[static_cast<size_t>(iAccessor)];
	if (accessor.component_type != TG3_COMPONENT_TYPE_FLOAT || accessor.buffer_view < 0 ||
		static_cast<size_t>(accessor.buffer_view) >= iModel.buffer_views_count) {
		OWL_CORE_WARN("MeshLoader: glTF accessor {} is not made of floats, ignored.", iAccessor)
		return {};
	}
	const auto& view = iModel.buffer_views[static_cast<size_t>(accessor.buffer_view)];
	if (view.buffer < 0 || static_cast<size_t>(view.buffer) >= iModel.buffers_count)
		return {};
	const auto& data = iModel.buffers[static_cast<size_t>(view.buffer)].data;
	const auto buffer = gltf::items(data.data, data.count);
	const int32_t stride = tg3_accessor_byte_stride(&accessor, &view);
	const uint64_t offset = view.byte_offset + accessor.byte_offset;
	if (stride <= 0 || accessor.count == 0 ||
		offset + static_cast<uint64_t>(stride) * (accessor.count - 1) + N * sizeof(float) > buffer.size()) {
		OWL_CORE_WARN("MeshLoader: glTF accessor {} overflows its buffer, ignored.", iAccessor)
		return {};
	}
	const auto start = static_cast<size_t>(offset);
	const auto count = static_cast<size_t>(accessor.count);
	std::vector<std::array<float, N>> values(count);
	for (size_t i = 0; i < count; ++i)
		std::memcpy(values[i].data(), &buffer[start + i * static_cast<size_t>(stride)], N * sizeof(float));
	return values;
}

// Indices of a triangle primitive: read from its accessor, or 0..n-1 for a non-indexed one.
auto readIndices(const tg3_model& iModel, const tg3_primitive& iPrimitive, const size_t iVertexCount)
		-> std::optional<std::vector<uint32_t>> {
	std::vector<uint32_t> indices;
	if (iPrimitive.indices < 0) {
		indices.resize(iVertexCount);
		for (size_t i = 0; i < iVertexCount; ++i) indices[i] = static_cast<uint32_t>(i);
		return indices;
	}
	if (static_cast<size_t>(iPrimitive.indices) >= iModel.accessors_count)
		return std::nullopt;
	const auto& accessor = iModel.accessors[static_cast<size_t>(iPrimitive.indices)];
	if (accessor.buffer_view < 0 || static_cast<size_t>(accessor.buffer_view) >= iModel.buffer_views_count)
		return std::nullopt;
	const auto& view = iModel.buffer_views[static_cast<size_t>(accessor.buffer_view)];
	if (view.buffer < 0 || static_cast<size_t>(view.buffer) >= iModel.buffers_count)
		return std::nullopt;
	const auto& data = iModel.buffers[static_cast<size_t>(view.buffer)].data;
	const auto buffer = gltf::items(data.data, data.count);
	const uint64_t offset = view.byte_offset + accessor.byte_offset;
	const int32_t componentSize = tg3_component_size(accessor.component_type);
	if (componentSize <= 0 || offset + static_cast<uint64_t>(componentSize) * accessor.count > buffer.size())
		return std::nullopt;
	const auto count = static_cast<size_t>(accessor.count);
	indices.resize(count);
	const uint8_t* bytes = buffer.data() + static_cast<size_t>(offset);
	for (size_t i = 0; i < count; ++i) {
		switch (accessor.component_type) {
			case TG3_COMPONENT_TYPE_UNSIGNED_BYTE:
				indices[i] = bytes[i];
				break;
			case TG3_COMPONENT_TYPE_UNSIGNED_SHORT:
				{
					uint16_t value = 0;
					std::memcpy(&value, bytes + i * sizeof(uint16_t), sizeof(uint16_t));
					indices[i] = value;
					break;
				}
			case TG3_COMPONENT_TYPE_UNSIGNED_INT:
				std::memcpy(&indices[i], bytes + i * sizeof(uint32_t), sizeof(uint32_t));
				break;
			default:
				return std::nullopt;
		}
	}
	return indices;
}

// Bytes of a base64 `data:` URI; nothing when it is not base64 or malformed.
auto decodeDataUri(const std::string_view iUri) -> std::optional<std::vector<uint8_t>> {
	const auto comma = iUri.find(',');
	if (comma == std::string_view::npos || !iUri.substr(0, comma).ends_with(";base64"))
		return std::nullopt;
	const auto sextet = [](const char iChar) -> int {
		if (iChar >= 'A' && iChar <= 'Z')
			return iChar - 'A';
		if (iChar >= 'a' && iChar <= 'z')
			return iChar - 'a' + 26;
		if (iChar >= '0' && iChar <= '9')
			return iChar - '0' + 52;
		if (iChar == '+' || iChar == '-')
			return 62;
		if (iChar == '/' || iChar == '_')
			return 63;
		return -1;
	};
	std::vector<uint8_t> bytes;
	uint32_t accumulator = 0;
	int bits = 0;
	for (const char character: iUri.substr(comma + 1)) {
		if (character == '=')
			break;
		const int value = sextet(character);
		if (value < 0)
			return std::nullopt;
		accumulator = (accumulator << 6u) | static_cast<uint32_t>(value);
		bits += 6;
		if (bits >= 8) {
			bits -= 8;
			bytes.push_back(static_cast<uint8_t>((accumulator >> static_cast<uint32_t>(bits)) & 0xffu));
		}
	}
	return bytes;
}

// Encoded bytes of a glTF image: a buffer view, a `data:` URI or a file next to the glTF one.
auto readGltfImageBytes(const tg3_model& iModel, const tg3_image& iImage, const std::filesystem::path& iBaseDirectory,
						const MeshFileReader& iReadFile) -> std::optional<std::vector<uint8_t>> {
	if (iImage.buffer_view >= 0) {
		if (static_cast<size_t>(iImage.buffer_view) >= iModel.buffer_views_count)
			return std::nullopt;
		const auto& view = iModel.buffer_views[static_cast<size_t>(iImage.buffer_view)];
		if (view.buffer < 0 || static_cast<size_t>(view.buffer) >= iModel.buffers_count)
			return std::nullopt;
		const auto& data = iModel.buffers[static_cast<size_t>(view.buffer)].data;
		const auto buffer = gltf::items(data.data, data.count);
		if (view.byte_offset > buffer.size() || view.byte_length > buffer.size() - view.byte_offset)
			return std::nullopt;
		const auto bytes = buffer.subspan(static_cast<size_t>(view.byte_offset), static_cast<size_t>(view.byte_length));
		return std::vector<uint8_t>{bytes.begin(), bytes.end()};
	}
	const auto uri = gltf::text(iImage.uri);
	if (uri.empty())
		return std::nullopt;
	if (uri.starts_with("data:"))
		return decodeDataUri(uri);
	return readSiblingFile(iBaseDirectory, iReadFile, std::string{uri});
}

// Every image of a glTF file decoded, in the order of the file; an empty image for one that cannot be read.
auto decodeGltfImages(const tg3_model& iModel, const std::filesystem::path& iBaseDirectory,
					  const MeshFileReader& iReadFile) -> std::vector<MeshImage> {
	std::vector<MeshImage> images;
	for (const auto& source: gltf::items(iModel.images, iModel.images_count)) {
		const auto uri = gltf::text(source.uri);
		const std::string name{uri.empty() || uri.starts_with("data:") ? gltf::text(source.name) : uri};
		const auto bytes = readGltfImageBytes(iModel, source, iBaseDirectory, iReadFile);
		std::optional<MeshImage> image;
		if (bytes)
			image = decodeImageBytes(*bytes, name);
		else
			OWL_CORE_WARN("MeshLoader: glTF image '{}' could not be read, ignored.", name)
		images.push_back(image ? std::move(*image)
							   : MeshImage{.size = {0, 0}, .pixels = {}, .name = name, .cooked = {}});
	}
	return images;
}

// Image a glTF texture refers to; empty when the texture is absent or could not be decoded.
auto readGltfImage(const tg3_model& iModel, const std::vector<MeshImage>& iImages, const int32_t iTextureIndex)
		-> MeshImage {
	if (iTextureIndex < 0 || static_cast<size_t>(iTextureIndex) >= iModel.textures_count)
		return {};
	const int32_t source = iModel.textures[static_cast<size_t>(iTextureIndex)].source;
	if (source < 0 || static_cast<size_t>(source) >= iImages.size())
		return {};
	return iImages[static_cast<size_t>(source)];
}

auto extensionNumber(const tg3_value& iExtension, const std::string_view iKey, const float iDefault) -> float {
	const auto value = gltf::number(gltf::member(iExtension, iKey));
	return value ? static_cast<float>(*value) : iDefault;
}

auto extensionColor(const tg3_value& iExtension, const std::string_view iKey) -> vec3 {
	vec3 color{0.f, 0.f, 0.f};
	const auto* value = gltf::member(iExtension, iKey);
	if (value == nullptr || value->type != TG3_VALUE_ARRAY || value->array_count < 3)
		return color;
	const auto components = gltf::items(value->array_data, value->array_count);
	for (size_t i = 0; i < 3; ++i) color[i] = static_cast<float>(gltf::number(&components[i]).value_or(0.));
	return color;
}

auto convertGltfMaterial(const tg3_model& iModel, const std::vector<MeshImage>& iImages, const tg3_material& iSource)
		-> MeshMaterial {
	MeshMaterial material;
	material.name = std::string{gltf::text(iSource.name)};
	const auto& pbr = iSource.pbr_metallic_roughness;
	material.baseColorFactor =
			vec4{static_cast<float>(pbr.base_color_factor[0]), static_cast<float>(pbr.base_color_factor[1]),
				 static_cast<float>(pbr.base_color_factor[2]), static_cast<float>(pbr.base_color_factor[3])};
	material.metallicFactor = static_cast<float>(pbr.metallic_factor);
	material.roughnessFactor = static_cast<float>(pbr.roughness_factor);
	material.emissiveFactor =
			vec3{static_cast<float>(iSource.emissive_factor[0]), static_cast<float>(iSource.emissive_factor[1]),
				 static_cast<float>(iSource.emissive_factor[2])};
	material.normalScale = static_cast<float>(iSource.normal_texture.scale);
	material.occlusionStrength = static_cast<float>(iSource.occlusion_texture.strength);
	if (const auto alphaMode = gltf::text(iSource.alpha_mode); alphaMode == "MASK")
		material.alphaMode = MeshMaterial::AlphaMode::Mask;
	else if (alphaMode == "BLEND")
		material.alphaMode = MeshMaterial::AlphaMode::Blend;
	material.alphaCutoff = static_cast<float>(iSource.alpha_cutoff);
	material.doubleSided = iSource.double_sided != 0;
	if (const auto* found = gltf::extension(iSource.ext, "KHR_materials_emissive_strength"); found != nullptr)
		material.emissiveStrength = extensionNumber(*found, "emissiveStrength", 1.f);
	if (const auto* found = gltf::extension(iSource.ext, "KHR_materials_clearcoat"); found != nullptr) {
		material.clearcoat = extensionNumber(*found, "clearcoatFactor", 0.f);
		material.clearcoatRoughness = extensionNumber(*found, "clearcoatRoughnessFactor", 0.f);
	}
	if (const auto* found = gltf::extension(iSource.ext, "KHR_materials_sheen"); found != nullptr) {
		material.sheenColor = extensionColor(*found, "sheenColorFactor");
		material.sheenRoughness = extensionNumber(*found, "sheenRoughnessFactor", 0.f);
	}
	if (const auto* found = gltf::extension(iSource.ext, "KHR_materials_anisotropy"); found != nullptr) {
		material.anisotropy = extensionNumber(*found, "anisotropyStrength", 0.f);
		material.anisotropyRotation = extensionNumber(*found, "anisotropyRotation", 0.f);
	}
	material.baseColor = readGltfImage(iModel, iImages, pbr.base_color_texture.index);
	material.metallicRoughness = readGltfImage(iModel, iImages, pbr.metallic_roughness_texture.index);
	material.normal = readGltfImage(iModel, iImages, iSource.normal_texture.index);
	material.occlusion = readGltfImage(iModel, iImages, iSource.occlusion_texture.index);
	material.emissive = readGltfImage(iModel, iImages, iSource.emissive_texture.index);
	return material;
}

// Column-major 4x4 transform of a glTF node, as the file stores its `matrix`.
using NodeMatrix = std::array<double, 16>;

constexpr NodeMatrix g_identityMatrix{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};

auto multiply(const NodeMatrix& iA, const NodeMatrix& iB) -> NodeMatrix {
	NodeMatrix result{};
	for (size_t col = 0; col < 4; ++col)
		for (size_t row = 0; row < 4; ++row)
			for (size_t k = 0; k < 4; ++k) result[col * 4 + row] += iA[k * 4 + row] * iB[col * 4 + k];
	return result;
}

// Local transform of a node: its matrix, or translation * rotation * scale.
auto localMatrix(const tg3_node& iNode) -> NodeMatrix {
	if (iNode.has_matrix != 0) {
		NodeMatrix matrix{};
		std::ranges::copy(iNode.matrix, matrix.begin());
		return matrix;
	}
	const auto& t = iNode.translation;
	const double x = iNode.rotation[0];
	const double y = iNode.rotation[1];
	const double z = iNode.rotation[2];
	const double w = iNode.rotation[3];
	const double sx = iNode.scale[0];
	const double sy = iNode.scale[1];
	const double sz = iNode.scale[2];
	// clang-format off
	return {(1. - 2. * (y * y + z * z)) * sx, 2. * (x * y + z * w) * sx,        2. * (x * z - y * w) * sx,        0.,
			2. * (x * y - z * w) * sy,        (1. - 2. * (x * x + z * z)) * sy, 2. * (y * z + x * w) * sy,        0.,
			2. * (x * z + y * w) * sz,        2. * (y * z - x * w) * sz,        (1. - 2. * (x * x + y * y)) * sz, 0.,
			t[0],                             t[1],                             t[2],                             1.};
	// clang-format on
}

// A mesh of the file placed by the node chain leading to it.
struct MeshInstance {
	size_t mesh = 0;
	NodeMatrix transform = g_identityMatrix;
	// Skin of the node, -1 for a static mesh.
	int32_t skin = -1;
};

// NOLINTNEXTLINE(misc-no-recursion): the depth is bounded by the node count of the file.
void collectInstances(const tg3_model& iModel, const int32_t iNode, const NodeMatrix& iParent, const size_t iDepth,
					  std::vector<MeshInstance>& ioInstances) {
	if (iNode < 0 || static_cast<size_t>(iNode) >= iModel.nodes_count || iDepth > iModel.nodes_count)
		return;
	const auto& node = iModel.nodes[static_cast<size_t>(iNode)];
	const NodeMatrix transform = multiply(iParent, localMatrix(node));
	if (node.mesh >= 0 && static_cast<size_t>(node.mesh) < iModel.meshes_count)
		ioInstances.push_back({.mesh = static_cast<size_t>(node.mesh), .transform = transform, .skin = node.skin});
	for (const int32_t child: gltf::items(node.children, node.children_count))
		collectInstances(iModel, child, transform, iDepth + 1, ioInstances);
}

// Every mesh the default scene places, with its world transform; every mesh once without a scene.
auto meshInstances(const tg3_model& iModel) -> std::vector<MeshInstance> {
	std::vector<MeshInstance> instances;
	if (iModel.scenes_count > 0) {
		const auto sceneIndex =
				iModel.default_scene >= 0 && static_cast<size_t>(iModel.default_scene) < iModel.scenes_count
						? static_cast<size_t>(iModel.default_scene)
						: size_t{0};
		const auto& scene = iModel.scenes[sceneIndex];
		for (const int32_t root: gltf::items(scene.nodes, scene.nodes_count))
			collectInstances(iModel, root, g_identityMatrix, 0, instances);
	}
	if (instances.empty()) {
		for (size_t mesh = 0; mesh < iModel.meshes_count; ++mesh) instances.push_back({.mesh = mesh});
	}
	return instances;
}

auto transformPoint(const NodeMatrix& iM, const std::array<float, 3>& iP) -> vec3 {
	const auto at = [&iM, &iP](const size_t iRow) -> float {
		return static_cast<float>(iM[iRow] * static_cast<double>(iP[0]) + iM[4 + iRow] * static_cast<double>(iP[1]) +
								  iM[8 + iRow] * static_cast<double>(iP[2]) + iM[12 + iRow]);
	};
	return vec3{at(0), at(1), at(2)};
}

// Cofactor matrix of the upper 3x3 (the inverse transpose times the determinant): it carries the normals.
auto normalMatrix(const NodeMatrix& iM) -> std::array<double, 9> {
	const auto m = [&iM](const size_t iRow, const size_t iCol) -> double { return iM[iCol * 4 + iRow]; };
	std::array<double, 9> cofactor{};
	for (size_t row = 0; row < 3; ++row) {
		for (size_t col = 0; col < 3; ++col) {
			const size_t r0 = (row + 1) % 3;
			const size_t r1 = (row + 2) % 3;
			const size_t c0 = (col + 1) % 3;
			const size_t c1 = (col + 2) % 3;
			cofactor[row * 3 + col] = m(r0, c0) * m(r1, c1) - m(r0, c1) * m(r1, c0);
		}
	}
	return cofactor;
}

auto determinant(const NodeMatrix& iM) -> double {
	return iM[0] * (iM[5] * iM[10] - iM[9] * iM[6]) - iM[4] * (iM[1] * iM[10] - iM[9] * iM[2]) +
		   iM[8] * (iM[1] * iM[6] - iM[5] * iM[2]);
}

auto transformNormal(const std::array<double, 9>& iCofactor, const std::array<float, 3>& iN) -> vec3 {
	const auto at = [&iCofactor, &iN](const size_t iRow) -> double {
		return iCofactor[iRow * 3] * static_cast<double>(iN[0]) + iCofactor[iRow * 3 + 1] * static_cast<double>(iN[1]) +
			   iCofactor[iRow * 3 + 2] * static_cast<double>(iN[2]);
	};
	const double x = at(0);
	const double y = at(1);
	const double z = at(2);
	const double length = std::sqrt(x * x + y * y + z * z);
	if (length <= 0.)
		return vec3{0.f, 0.f, 0.f};
	return vec3{static_cast<float>(x / length), static_cast<float>(y / length), static_cast<float>(z / length)};
}

// State of a glTF file being turned into one mesh.
struct GltfBuild {
	LoadedMesh& loaded;
	const tg3_model& model;
	const std::string& name;
	CornerUvs uvCoords;
	CornerNormals normals;
	bool hasUv = false;
	bool hasNormals = false;
	std::optional<uint32_t> defaultSlot;
	const gltf::SkinImport& skinImport;
	// Joints and weights of every vertex added, zero weights for the static ones.
	std::vector<VertexSkin> skin;
	bool skinned = false;
};

auto materialSlot(GltfBuild& ioBuild, const tg3_primitive& iPrimitive) -> uint32_t {
	if (iPrimitive.material >= 0 && static_cast<size_t>(iPrimitive.material) < ioBuild.model.materials_count)
		return static_cast<uint32_t>(iPrimitive.material);
	if (!ioBuild.defaultSlot) {
		ioBuild.defaultSlot = static_cast<uint32_t>(ioBuild.loaded.materials.size());
		ioBuild.loaded.materials.emplace_back();
	}
	return *ioBuild.defaultSlot;
}

void appendPrimitive(GltfBuild& ioBuild, const tg3_primitive& iPrimitive, const NodeMatrix& iTransform,
					 const bool iSkinned) {
	const auto& model = ioBuild.model;
	if (iPrimitive.mode != TG3_MODE_TRIANGLES && iPrimitive.mode != -1) {
		OWL_CORE_WARN("MeshLoader: Primitive of mode {} in '{}' is not made of triangles, skipped.", iPrimitive.mode,
					  ioBuild.name)
		return;
	}
	const auto positions = readFloats<3>(model, gltf::attribute(iPrimitive, "POSITION"));
	if (positions.empty()) {
		OWL_CORE_WARN("MeshLoader: No POSITION attribute in a primitive of '{}', skipped.", ioBuild.name)
		return;
	}
	const auto uvs = readFloats<2>(model, gltf::attribute(iPrimitive, "TEXCOORD_0"));
	const auto vertexNormals = readFloats<3>(model, gltf::attribute(iPrimitive, "NORMAL"));
	const auto indices = readIndices(model, iPrimitive, positions.size());
	if (!indices) {
		OWL_CORE_WARN("MeshLoader: Unreadable indices in a primitive of '{}', skipped.", ioBuild.name)
		return;
	}
	ioBuild.hasUv = ioBuild.hasUv || !uvs.empty();
	ioBuild.hasNormals = ioBuild.hasNormals || !vertexNormals.empty();
	auto& mesh = *ioBuild.loaded.mesh;
	const size_t firstTriangle = mesh.getTriangleCount();
	const uint32_t slot = materialSlot(ioBuild, iPrimitive);
	const auto cofactor = normalMatrix(iTransform);
	// A mirroring transform turns the faces inside out: their corners are taken the other way round.
	const bool mirrored = determinant(iTransform) < 0.;
	const double normalSign = mirrored ? -1. : 1.;
	// Several primitives share the mesh: their indices start after the vertices of the previous ones.
	const auto base = static_cast<uint32_t>(mesh.getVertexCount());
	for (const auto& position: positions) mesh.addVertex(transformPoint(iTransform, position));
	if (iSkinned) {
		const auto skin = gltf::readPrimitiveSkin(model, iPrimitive, ioBuild.skinImport, positions.size());
		ioBuild.skin.insert(ioBuild.skin.end(), skin.begin(), skin.end());
		ioBuild.skinned = true;
	} else {
		ioBuild.skin.resize(ioBuild.skin.size() + positions.size());
	}
	for (size_t i = 0; i + 2 < indices->size(); i += 3) {
		std::array<uint32_t, 3> corners{};
		std::array<vec2, 3> faceUv{};
		std::array<vec3, 3> faceNormals{};
		bool valid = true;
		for (size_t j = 0; j < 3; ++j) {
			const uint32_t index = (*indices)[i + (mirrored ? 2 - j : j)];
			valid = valid && index < positions.size();
			corners[j] = base + index;
			// glTF puts v = 0 at the top of the image, the engine at the bottom.
			if (index < uvs.size())
				faceUv[j] = vec2{uvs[index][0], 1.f - uvs[index][1]};
			if (index < vertexNormals.size())
				faceNormals[j] = transformNormal(cofactor, vertexNormals[index]) * static_cast<float>(normalSign);
		}
		if (!valid) {
			OWL_CORE_WARN("MeshLoader: Triangle with an index out of range in '{}', skipped.", ioBuild.name)
			continue;
		}
		mesh.addTriangle(corners);
		ioBuild.uvCoords.push_back(faceUv);
		ioBuild.normals.push_back(faceNormals);
	}
	if (const auto added = mesh.getTriangleCount() - firstTriangle; added > 0)
		ioBuild.loaded.submeshes.push_back({.firstIndex = static_cast<uint32_t>(firstTriangle * 3),
											.indexCount = static_cast<uint32_t>(added * 3),
											.materialIndex = slot});
}

// A parsed glTF file and its images, decoded.
struct ParsedGltf {
	gltf::Model model;
	std::vector<MeshImage> images;
};

auto buildGltf(const ParsedGltf& iParsed, const std::string& iName) -> LoadedMesh {
	const tg3_model& model = *iParsed.model.get();
	LoadedMesh loaded;
	loaded.mesh = mkShared<StaticMesh>();
	const auto meshes = gltf::items(model.meshes, model.meshes_count);
	if (meshes.empty()) {
		OWL_CORE_ERROR("MeshLoader: No mesh found in '{}'.", iName)
		return loaded;
	}
	loaded.materials.clear();
	for (const auto& source: gltf::items(model.materials, model.materials_count))
		loaded.materials.push_back(convertGltfMaterial(model, iParsed.images, source));
	const auto instances = meshInstances(model);
	// Triangles point at their vertices: every vertex is reserved before the first triangle is added.
	size_t vertexCount = 0;
	for (const auto& instance: instances) {
		for (const auto& primitive:
			 gltf::items(meshes[instance.mesh].primitives, meshes[instance.mesh].primitives_count)) {
			if (const int32_t position = gltf::attribute(primitive, "POSITION");
				position >= 0 && static_cast<size_t>(position) < model.accessors_count)
				vertexCount += model.accessors[static_cast<size_t>(position)].count;
		}
	}
	loaded.mesh->reserveVertices(vertexCount);
	const auto skinImport = gltf::importSkin(model, iName);
	GltfBuild build{.loaded = loaded,
					.model = model,
					.name = iName,
					.uvCoords = {},
					.normals = {},
					.hasUv = false,
					.hasNormals = false,
					.defaultSlot = std::nullopt,
					.skinImport = skinImport,
					.skin = {},
					.skinned = false};
	build.skin.reserve(vertexCount);
	for (const auto& instance: instances) {
		// glTF ignores the transform of the node of a skinned mesh: its joints place it.
		const bool skinned = skinImport.isSkinned(instance.skin);
		if (instance.skin > 0 && !skinned)
			OWL_CORE_WARN("MeshLoader: Mesh of '{}' bound to skin {} drawn static (first skin only).", iName,
						  instance.skin)
		for (const auto& primitive:
			 gltf::items(meshes[instance.mesh].primitives, meshes[instance.mesh].primitives_count))
			appendPrimitive(build, primitive, skinned ? g_identityMatrix : instance.transform, skinned);
	}
	if (build.skinned) {
		loaded.skeleton = skinImport.skeleton;
		loaded.skin = std::move(build.skin);
		loaded.clips = gltf::importClips(model, skinImport, iName);
	}
	loaded.sockets = gltf::importSockets(model, skinImport);
	attachCornerData(*loaded.mesh, build.hasUv ? build.uvCoords : CornerUvs{},
					 build.hasNormals ? build.normals : CornerNormals{});
	logCompleteness("glTF", iName, *loaded.mesh, build.hasUv, build.hasNormals);
	if (loaded.materials.empty())
		loaded.materials.emplace_back();
	return loaded;
}

auto readFileBytes(const std::filesystem::path& iFilePath) -> std::optional<std::vector<uint8_t>> {
	std::ifstream file(iFilePath, std::ios::binary);
	if (!file) {
		OWL_CORE_ERROR("MeshLoader: Cannot open '{}'.", iFilePath.string())
		return std::nullopt;
	}
	return std::vector<uint8_t>{std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()};
}

// The external buffers of a `.gltf`, read through the mesh file reader (an asset pack) or from the disk.
struct GltfFiles {
	const MeshFileReader& reader;
};

auto readGltfFile(uint8_t** oData, uint64_t* oSize, const char* iPath, const uint32_t iPathLength, void* iUserData)
		-> int32_t {
	const auto* files = static_cast<const GltfFiles*>(iUserData);
	const std::string path{iPath, iPathLength};
	auto bytes = files->reader ? files->reader(path) : readFileBytes(path);
	if (!bytes)
		return 0;
	// NOLINTNEXTLINE(cppcoreguidelines-owning-memory): TinyGLTF hands the buffer back to freeGltfFile.
	auto* data = new uint8_t[std::max<size_t>(bytes->size(), 1)];
	std::ranges::copy(*bytes, data);
	*oData = data;
	*oSize = bytes->size();
	return 1;
}

// NOLINTNEXTLINE(readability-non-const-parameter): the signature of the C callback `tg3_fs_callbacks::free_file`.
void freeGltfFile(uint8_t* iData, [[maybe_unused]] const uint64_t iSize, [[maybe_unused]] void* iUserData) {
	// NOLINTNEXTLINE(cppcoreguidelines-owning-memory): the buffer readGltfFile allocated.
	delete[] iData;
}

auto parseGltf(const std::span<const uint8_t> iData, const bool iBinary, const std::string& iName,
			   const std::filesystem::path& iBaseDirectory, const MeshFileReader& iReadFile = {})
		-> std::optional<ParsedGltf> {
	GltfFiles files{.reader = iReadFile};
	tg3_parse_options options;
	tg3_parse_options_init(&options);
	options.fs.read_file = &readGltfFile;
	options.fs.free_file = &freeGltfFile;
	options.fs.user_data = &files;
	options.images_as_is = 1;
	tinygltf3::ErrorStack errors;
	ParsedGltf parsed;
	const auto baseDirectory = iBaseDirectory.generic_string();
	const auto parse = iBinary ? &tg3_parse_glb : &tg3_parse;
	const tg3_error_code code = parse(parsed.model.get(), errors.get(), iData.data(), iData.size(),
									  baseDirectory.c_str(), static_cast<uint32_t>(baseDirectory.size()), &options);
	std::string failure;
	for (uint32_t index = 0; index < errors.count(); ++index) {
		const auto* entry = errors.entry(index);
		const std::string_view message = entry->message != nullptr ? entry->message : "unknown error";
		if (entry->severity == TG3_SEVERITY_ERROR)
			failure += std::format("{}{}", failure.empty() ? "" : "; ", message);
		else
			OWL_CORE_WARN("MeshLoader: The glTF loader warns about '{}': {}.", iName, message)
	}
	if (code != TG3_OK) {
		OWL_CORE_ERROR("MeshLoader: Failed to load glTF '{}': {}.", iName, failure.empty() ? "parse error" : failure)
		return std::nullopt;
	}
	parsed.images = decodeGltfImages(*parsed.model.get(), iBaseDirectory, iReadFile);
	return parsed;
}

auto areLodsValid(const std::vector<MeshLodLevel>& iLods, const LoadedMesh& iMesh) -> bool {
	const size_t cornerCount = iMesh.mesh->getTriangleCount() * 3;
	const size_t submeshCount = std::max<size_t>(iMesh.submeshes.size(), 1);
	return std::ranges::all_of(iLods, [&](const MeshLodLevel& iLevel) -> bool {
		return iLevel.submeshCorners.size() == submeshCount &&
			   std::ranges::all_of(iLevel.submeshCorners, [cornerCount](const std::vector<uint32_t>& iCorners) -> bool {
				   return std::ranges::all_of(
						   iCorners, [cornerCount](const uint32_t iCorner) -> bool { return iCorner < cornerCount; });
			   });
	});
}


}// namespace

auto MeshLoader::isMeshAsset(const std::filesystem::path& iFilePath) -> bool {
	const auto extension = iFilePath.extension().string();
	return extension == ".obj" || extension == ".gltf" || extension == ".glb";
}

auto MeshLoader::loadMesh(const std::filesystem::path& iFilePath) -> LoadedMesh {
	if (!isMeshAsset(iFilePath)) {
		OWL_CORE_ERROR("MeshLoader: Unsupported mesh file '{}'.", iFilePath.string())
		return {};
	}
	const auto bytes = readFileBytes(iFilePath);
	if (!bytes)
		return {};
	return loadMeshFromMemory(*bytes, iFilePath.extension().string(), iFilePath.string(), iFilePath.parent_path());
}

namespace {

// A mesh read from the bytes of a source file (not a cooked container).
auto loadSourceMesh(const std::span<const uint8_t> iData, const std::string& iExtension, const std::string& iName,
					const std::filesystem::path& iBaseDirectory, const MeshFileReader& iReadFile) -> LoadedMesh {
	if (iExtension == ".gltf" || iExtension == ".glb") {
		const auto model = parseGltf(iData, iExtension == ".glb", iName, iBaseDirectory, iReadFile);
		if (!model)
			return {};
		return buildGltf(*model, iName);
	}
	if (iExtension == ".obj")
		return parseObj(iData, iName, iBaseDirectory, iReadFile);
	OWL_CORE_ERROR("MeshLoader: Unsupported mesh format '{}' for '{}'.", iExtension, iName)
	return {};
}

}// namespace

auto MeshLoader::loadMeshFromMemory(const std::span<const uint8_t> iData, const std::string& iExtension,
									const std::string& iName, const std::filesystem::path& iBaseDirectory,
									const MeshFileReader& iReadFile) -> LoadedMesh {
	if (isCookedMesh(iData)) {
		auto cooked = readCookedMesh(iData);
		if (!cooked) {
			OWL_CORE_ERROR("MeshLoader: Cannot read the cooked mesh '{}'.", iName)
			return {};
		}
		auto loaded = loadSourceMesh(cooked->source, iExtension, iName, iBaseDirectory, iReadFile);
		if (loaded.mesh && areLodsValid(cooked->lods, loaded))
			loaded.lods = std::move(cooked->lods);
		else if (loaded.mesh)
			OWL_CORE_WARN("MeshLoader: Levels of detail of '{}' do not match the mesh, ignored.", iName)
		return loaded;
	}
	return loadSourceMesh(iData, iExtension, iName, iBaseDirectory, iReadFile);
}

namespace {
// The JSON text of a `.gltf`, or of the first chunk of a `.glb` (12-byte header, then length, type and data).
auto gltfJsonText(const std::filesystem::path& iFilePath) -> std::optional<std::string> {
	std::ifstream file{iFilePath, std::ios::binary};
	if (!file)
		return std::nullopt;
	std::string bytes{std::istreambuf_iterator<char>{file}, std::istreambuf_iterator<char>{}};
	if (iFilePath.extension() == ".gltf")
		return bytes;
	constexpr size_t headerSize = 12;
	constexpr size_t chunkHeaderSize = 8;
	constexpr uint32_t jsonChunk = 0x4E4F534A;
	if (bytes.size() < headerSize + chunkHeaderSize || !bytes.starts_with("glTF"))
		return std::nullopt;
	const auto word = [&bytes](const size_t iOffset) -> uint32_t {
		uint32_t value = 0;
		std::memcpy(&value, bytes.data() + iOffset, sizeof(value));
		return value;
	};
	const uint32_t length = word(headerSize);
	if (word(headerSize + 4) != jsonChunk || headerSize + chunkHeaderSize + length > bytes.size())
		return std::nullopt;
	return bytes.substr(headerSize + chunkHeaderSize, length);
}
}// namespace

auto MeshLoader::getExternalFiles(const std::filesystem::path& iFilePath) -> std::vector<std::string> {
	if (iFilePath.extension() != ".gltf" && iFilePath.extension() != ".glb")
		return {};
	const auto text = gltfJsonText(iFilePath);
	if (!text)
		return {};
	std::vector<std::string> files;
	try {
		const auto document = nlohmann::json::parse(*text);
		for (const char* section: {"buffers", "images"}) {
			const auto found = document.find(section);
			if (found == document.end() || !found->is_array())
				continue;
			for (const auto& item: *found) {
				const auto uri = item.find("uri");
				if (uri == item.end() || !uri->is_string())
					continue;
				if (auto value = uri->get<std::string>(); !value.starts_with("data:"))
					files.push_back(std::move(value));
			}
		}
	} catch (const nlohmann::json::exception& iError) {
		OWL_CORE_WARN("MeshLoader: Cannot list the files of '{}': {}.", iFilePath.string(), iError.what())
		return {};
	}
	return files;
}

auto MeshLoader::loadObj(const std::filesystem::path& iFilePath) -> shared<StaticMesh> {
	const auto bytes = readFileBytes(iFilePath);
	if (!bytes) {
		OWL_CORE_ERROR("MeshLoader: Failed to load OBJ '{}': cannot read the file.", iFilePath.string())
		return mkShared<StaticMesh>();
	}
	auto loaded = parseObj(*bytes, iFilePath.string(), iFilePath.parent_path(), {});
	return loaded.mesh ? loaded.mesh : mkShared<StaticMesh>();
}

auto MeshLoader::loadFbx([[maybe_unused]] const std::filesystem::path& iFilePath) -> shared<StaticMesh> {
	shared<StaticMesh> mesh = mkShared<StaticMesh>();

	constexpr ufbx_load_opts opts = {};
	ufbx_error error;
	ufbx_scene* scene = ufbx_load_file(iFilePath.string().c_str(), &opts, &error);
	if (scene == nullptr) {
		OWL_CORE_ERROR("MeshLoader: Failed to load FBX '{}': {}.", iFilePath.string(), error.description.data)
		return mesh;
	}

	std::vector<std::array<vec2, 3>> uvCoords;
	std::vector<std::array<vec3, 3>> normals;
	bool hasUv = false;
	bool hasNormals = false;
	// Reserve space based on total counts across all meshes
	size_t totalVertices = 0;
	size_t totalFaces = 0;
	for (size_t i = 0; i < scene->meshes.count; ++i) {
		totalVertices += scene->meshes.data[i]->num_vertices;
		totalFaces += scene->meshes.data[i]->num_faces;
	}
	mesh->reserveVertices(totalVertices);
	mesh->reserveTriangles(totalFaces);
	uvCoords.reserve(totalFaces);
	normals.reserve(totalFaces);
	for (size_t meshIdx = 0; meshIdx < scene->meshes.count; ++meshIdx) {
		const ufbx_mesh* fbxMesh = scene->meshes.data[meshIdx];
		// Add vertices
		const size_t vertexOffset = mesh->getVertexCount();
		for (size_t i = 0; i < fbxMesh->num_vertices; ++i) {
			const ufbx_vec3& pos = fbxMesh->vertices.data[i];
			mesh->addVertex(vec3(static_cast<float>(pos.x), static_cast<float>(pos.y), static_cast<float>(pos.z)));
		}
		// Check for UVs and normals
		const bool meshHasUv = fbxMesh->uv_sets.count > 0;
		const bool meshHasNormals = fbxMesh->vertex_normal.exists && !fbxMesh->generated_normals;
		hasUv = hasUv || meshHasUv;
		hasNormals = hasNormals || meshHasNormals;
		// Process faces
		for (size_t faceIdx = 0; faceIdx < fbxMesh->num_faces; ++faceIdx) {
			const auto& [index_begin, num_indices] = fbxMesh->faces.data[faceIdx];
			if (num_indices != 3) {
				OWL_CORE_WARN_ONCE(
						"MeshLoader: FBX face with {} vertices found, only triangles are supported, face skipped.",
						num_indices)
				continue;
			}

			std::array<uint32_t, 3> vertexIndices{};
			std::array<vec2, 3> faceUv{};
			std::array<vec3, 3> faceNormals{};
			for (size_t cornerIdx = 0; cornerIdx < 3; ++cornerIdx) {
				const size_t index = index_begin + cornerIdx;
				vertexIndices[cornerIdx] = static_cast<uint32_t>(vertexOffset + fbxMesh->vertex_indices.data[index]);
				// UVs
				if (meshHasUv) {
					const ufbx_vertex_vec2& uvSet = fbxMesh->uv_sets.data[0].vertex_uv;
					const auto uvIndex = static_cast<size_t>(uvSet.indices.data[index]);
					const ufbx_vec2& uv = uvSet.values.data[uvIndex];
					faceUv[cornerIdx] = vec2(static_cast<float>(uv.x), static_cast<float>(uv.y));
				} else {
					faceUv[cornerIdx] = vec2(0.0f, 0.0f);
				}
				// Normals
				if (meshHasNormals) {
					const size_t normalIndex = fbxMesh->vertex_normal.indices.data[index];
					const ufbx_vec3& normal = fbxMesh->vertex_normal.values.data[normalIndex];
					faceNormals[cornerIdx] = vec3(static_cast<float>(normal.x), static_cast<float>(normal.y),
												  static_cast<float>(normal.z));
				} else {
					faceNormals[cornerIdx] = vec3(0.0f, 0.0f, 0.0f);
				}
			}
			if (hasUv)
				uvCoords.push_back(faceUv);
			if (hasNormals)
				normals.push_back(faceNormals);
			mesh->addTriangle(vertexIndices);
		}
	}

	ufbx_free_scene(scene);

	attachCornerData(*mesh, hasUv ? uvCoords : std::vector<std::array<vec2, 3>>{},
					 hasNormals ? normals : std::vector<std::array<vec3, 3>>{});

	OWL_CORE_DEBUG("MeshLoader: FBX mesh '{}' loaded with {} vertices and {} triangles.", iFilePath.string(),
				   mesh->getVertexCount(), mesh->getTriangleCount())
	OWL_CORE_DEBUG("MeshLoader: FBX mesh has {} UV coordinates and {} normals.",
				   !hasUv || mesh->isExtraDataDefinedOnAllTriangles<TriangleUVCoordinate>() ? "complete" : "incomplete",
				   !hasNormals || mesh->isExtraDataDefinedOnAllTriangles<TriangleNormals>() ? "complete" : "incomplete")
	OWL_CORE_DEBUG("MeshLoader: Other FBX mesh data are ignored.")
	return mesh;
}

auto MeshLoader::loadGltf(const std::filesystem::path& iFilePath) -> shared<StaticMesh> {
	const auto bytes = readFileBytes(iFilePath);
	if (!bytes)
		return mkShared<StaticMesh>();
	const auto model = parseGltf(*bytes, iFilePath.extension() == ".glb", iFilePath.string(), iFilePath.parent_path());
	if (!model)
		return mkShared<StaticMesh>();
	return buildGltf(*model, iFilePath.string()).mesh;
}

}// namespace owl::data::geometry
