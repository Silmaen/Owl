/**
 * @file ImpostorAtlas.cpp
 * @author Silmaen
 * @date 01/01/2027
 * Copyright (c) 2027 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "owlpch.h"

#include "ImpostorAtlas.h"

#include "data/geometry/MeshLoader.h"
#include "math/matrixCreation.h"
#include "renderer/Camera.h"
#include "renderer/Material.h"
#include "renderer/MeshCache.h"
#include "renderer/Renderer.h"
#include "renderer/RendererMesh.h"
#include "renderer/gpu/Framebuffer.h"
#include "renderer/gpu/RenderDevice.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <numbers>
#include <tuple>
#include <utility>
#include <vector>

namespace owl::renderer::utils {

namespace {
// Elevation of the upper row of directions, the lower one its opposite: `CARD_ELEVATION` in scatter_culling.slang.
constexpr float g_elevation = 0.7f;
constexpr std::array g_elevations{-g_elevation, 0.f, g_elevation};
constexpr float g_cardRoughness = 0.8f;
// How far the normals of a card lean outward at its corners: it is shaded as a rounded volume, not a flat sheet.
constexpr float g_cardBulge = 0.7f;
static_assert(g_elevations.size() == ImpostorAtlas::g_rows, "One elevation per row.");

// The frame a cell is captured in, in the frame of the mesh: right, up, and the direction to the eye.
auto cellFrame(const ImpostorAtlas::Cell& iCell) -> std::array<math::vec3, 3> {
	constexpr float step = 2.f * std::numbers::pi_v<float> / static_cast<float>(ImpostorAtlas::g_columns);
	const float azimuth = step * static_cast<float>(iCell.column);
	const float elevation = g_elevations[iCell.row];
	const math::vec3 back{std::sin(azimuth) * std::cos(elevation), std::sin(elevation),
						  std::cos(azimuth) * std::cos(elevation)};
	const math::vec3 right = (math::vec3{0.f, 1.f, 0.f} ^ back).normalized();
	return {right, back ^ right, back};
}

auto frameMatrix(const std::array<math::vec3, 3>& iAxes, const float iScale, const math::vec3& iOrigin) -> math::mat4 {
	math::mat4 matrix = math::identity<float, 4>();
	for (size_t row = 0; row < 3; ++row) {
		for (size_t column = 0; column < 3; ++column) matrix(row, column) = iAxes[column][row] * iScale;
		matrix(row, 3) = iOrigin[row];
	}
	return matrix;
}

// Puts the clip space of a capture into the rectangle of its cell.
auto cellViewport(const ImpostorAtlas::Cell& iCell) -> math::mat4 {
	constexpr auto columns = static_cast<float>(ImpostorAtlas::g_columns);
	constexpr auto rows = static_cast<float>(ImpostorAtlas::g_rows);
	math::mat4 remap = math::identity<float, 4>();
	remap(0, 0) = 1.f / columns;
	remap(1, 1) = 1.f / rows;
	remap(0, 3) = (2.f * static_cast<float>(iCell.column) + 1.f) / columns - 1.f;
	remap(1, 3) = (2.f * static_cast<float>(iCell.row) + 1.f) / rows - 1.f;
	return remap;
}

// The unit quad of the cards facing Z; the tile rect is the first cell, the rows going from `iUvHigh` to `iUvLow`.
auto cardGeometry(const math::vec2& iUvLow, const math::vec2& iUvHigh, const float iLean) -> MeshGeometry {
	MeshGeometry geometry;
	geometry.boundsMin = {-1.f, -1.f, 0.f};
	geometry.boundsMax = {1.f, 1.f, 0.f};
	const math::vec4 tile{0.f, iUvHigh.y(), 1.f / static_cast<float>(ImpostorAtlas::g_columns),
						  (iUvLow.y() - iUvHigh.y()) / static_cast<float>(ImpostorAtlas::g_rows)};
	for (const auto& [s, t]: {std::pair{-1.f, -1.f}, std::pair{1.f, -1.f}, std::pair{1.f, 1.f}, std::pair{-1.f, 1.f}}) {
		Mesh3DVertex vertex;
		vertex.position = {s, t, 0.f};
		vertex.normal = math::vec3{s * g_cardBulge, t * g_cardBulge + iLean, 1.f}.normalized();
		vertex.uv = {(s + 1.f) * 0.5f, (t + 1.f) * 0.5f};
		vertex.textureIndex = 1;
		vertex.tileRect = tile;
		geometry.vertices.push_back(vertex);
	}
	geometry.indices = {0, 1, 2, 0, 2, 3};
	return geometry;
}
}// namespace

ImpostorAtlas::ImpostorAtlas(shared<MeshResource> iSource, std::vector<Part> iParts, const uint32_t iCellSize,
							 const bool iVertexEntityIds, const float iLean)
	: m_source{std::move(iSource)}, m_parts{std::move(iParts)}, m_cellSize{iCellSize},
	  m_vertexEntityIds{iVertexEntityIds}, m_lean{iLean} {
	// Captured without light: the lights of the scene shade the cards.
	MaterialOverrides unlit;
	unlit.values.shadingModel = ShadingModel::Unlit;
	unlit.set(MaterialField::ShadingModel);
	unlit.set(MaterialField::Emissive);
	for (auto& part: m_parts)
		if (part.material)
			part.material = mkShared<const Material>(part.material->withOverrides(unlit));
	const auto& geometry = m_source->getGeometry();
	m_centre = (geometry.boundsMin + geometry.boundsMax) * 0.5f;
	m_radius = std::max((geometry.boundsMax - geometry.boundsMin).norm() * 0.5f, 1e-3f);
}

ImpostorAtlas::~ImpostorAtlas() = default;

auto ImpostorAtlas::getFileParts(const MeshResource& iMesh) -> std::vector<Part> {
	std::vector<Part> parts;
	parts.reserve(iMesh.getSubmeshes().size());
	for (size_t submesh = 0; submesh < iMesh.getSubmeshes().size(); ++submesh)
		parts.push_back({.material = iMesh.getFileMaterial(submesh)});
	return parts;
}

auto ImpostorAtlas::canCapture(const MeshResource& iMesh) -> bool {
	for (size_t submesh = 0; submesh < iMesh.getSubmeshes().size(); ++submesh)
		if (const auto& material = iMesh.getFileMaterial(submesh); material && material->isBlended())
			return false;
	return !iMesh.getGeometry().isEmpty();
}

void ImpostorAtlas::createTarget(Renderer& ioRenderer) {
	using Attachment = gpu::AttachmentSpecification;
	m_framebuffer = gpu::Framebuffer::create(
			ioRenderer.getDevice(),
			{.size = {g_columns * m_cellSize, g_rows * m_cellSize},
			 .attachments = {{.format = Attachment::Format::Surface, .tiling = Attachment::Tiling::Optimal},
							 {.format = Attachment::Format::RedInteger, .tiling = Attachment::Tiling::Optimal},
							 {.format = Attachment::Format::Depth32F, .tiling = Attachment::Tiling::Optimal}},
			 .samples = 1,
			 .swapChainTarget = false,
			 .debugName = "impostor_atlas"});
	MaterialParameters parameters;
	parameters.roughness = g_cardRoughness;
	parameters.alphaMode = AlphaMode::Mask;
	parameters.doubleSided = true;
	m_material = mkShared<const Material>(
			Material{parameters}.withTexture(MaterialMap::BaseColor, m_framebuffer->getAttachmentTexture(0)));
	m_cardMesh =
			mkShared<MeshResource>(ioRenderer, MeshCache::runtimePath("impostor_card"), data::geometry::LoadedMesh{});
	m_cardMesh->setGeometry(cardGeometry(m_framebuffer->getLowerData(), m_framebuffer->getUpperData(), m_lean));
	std::ignore = m_cardMesh->getSubmeshMesh(0, false);
}

void ImpostorAtlas::capture(Renderer& ioRenderer, const bool iProvisional) {
	OWL_PROFILE_FUNCTION()

	if (!m_framebuffer)
		createTarget(ioRenderer);
	auto& mesh = ioRenderer.getMesh();
	m_framebuffer->bind();
	ioRenderer.getDevice().setClearColor({0.f, 0.f, 0.f, 0.f});
	ioRenderer.getDevice().clear();
	m_framebuffer->clearAttachment(1, -1);
	const math::mat4 projection = math::orthoReversedZ(-m_radius, m_radius, -m_radius, m_radius, 0.f, 4.f * m_radius);
	for (uint32_t row = 0; row < g_rows; ++row) {
		for (uint32_t column = 0; column < g_columns; ++column) {
			const Cell cell{.row = row, .column = column};
			const auto axes = cellFrame(cell);
			Camera camera{cellViewport(cell) * projection};
			camera.setTransform(frameMatrix(axes, 1.f, m_centre + axes[2] * (2.f * m_radius)));
			mesh.beginScene(camera, {});
			const auto count = std::min(m_source->getSubmeshes().size(), m_parts.size());
			for (size_t index = 0; index < count; ++index)
				if (const auto& part = m_parts[index]; part.material)
					mesh.drawSubmesh(
							*m_source, index, 0, math::identity<float, 4>(),
							{.tint = part.tint, .material = part.material.get(), .vertexEntityIds = m_vertexEntityIds});
			mesh.endScene();
		}
	}
	m_framebuffer->unbind();
	m_captured = !iProvisional;
}

auto ImpostorAtlas::getCell(const math::vec3& iDirection) -> Cell {
	constexpr auto columns = static_cast<int>(g_columns);
	constexpr float step = 2.f * std::numbers::pi_v<float> / static_cast<float>(columns);
	const float azimuth = std::atan2(iDirection.x(), iDirection.z());
	const int turns = static_cast<int>(std::floor(azimuth / step + 0.5f));
	const auto column = static_cast<uint32_t>((turns + columns) % columns);
	const float height = iDirection.y() / std::max(iDirection.norm(), 1e-6f);
	// Half way between two rows.
	const float between = std::sin(g_elevation * 0.5f);
	if (height > between)
		return {.row = 2, .column = column};
	return {.row = height < -between ? 0U : 1U, .column = column};
}

auto ImpostorAtlas::getCardModel(const math::mat4& iModel, const Cell& iCell) const -> math::mat4 {
	return iModel * frameMatrix(cellFrame(iCell), m_radius, m_centre);
}

}// namespace owl::renderer::utils
