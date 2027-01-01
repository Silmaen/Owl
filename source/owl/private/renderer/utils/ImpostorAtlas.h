/**
 * @file ImpostorAtlas.h
 * @author Silmaen
 * @date 01/01/2027
 * Copyright (c) 2027 All rights reserved.
 * All modification must get authorization from the author.
 */

#pragma once

#include "core/Core.h"
#include "math/matrices.h"
#include "math/vectors.h"

#include <cstdint>
#include <vector>

namespace owl::renderer {
class Material;
class MeshResource;
class Renderer;
}// namespace owl::renderer

namespace owl::renderer::gpu {
class Framebuffer;
}// namespace owl::renderer::gpu

namespace owl::renderer::utils {

/**
 * @brief
 *  Pictures of a mesh taken once from a few directions, drawn far away in place of the mesh as one card.
 *
 * The cells hold an orthographic view of the base colours without light, from eight directions around the Y axis on
 * three rows of elevation. A card is one quad laid in the plane of its cell, turned with the object, lit by the scene
 * as a rounded volume. Every card of an atlas is an instance of `getCardMesh` with `getMaterial`: its model is given by
 * `getCardModel` and its cell by `getTile` (`MeshDrawParams::atlasTile`), so they all share one draw.
 * `scatter_culling.slang` chooses the cell and places the card with the same maths.
 */
class OWL_API ImpostorAtlas final {
public:
	/// Directions around the Y axis.
	static constexpr uint32_t g_columns = 8;
	/// Rows of elevation.
	static constexpr uint32_t g_rows = 3;

	/**
	 * @brief
	 *  How a submesh of the source is captured.
	 */
	struct Part {
		/// Its material, null to leave it out.
		shared<const Material> material;
		/// Its tint.
		math::vec4 tint{1.f, 1.f, 1.f, 1.f};
	};

	/**
	 * @brief
	 *  A cell of the atlas.
	 */
	struct Cell {
		/// Row (elevation, the lowest first).
		uint32_t row = 0;
		/// Column (azimuth, from Z towards X).
		uint32_t column = 0;
	};

	/**
	 * @brief
	 *  Prepare the atlas of a mesh, captured by `capture`.
	 * @param[in] iSource The mesh, kept alive with the atlas.
	 * @param[in] iParts How each of its submeshes is captured.
	 * @param[in] iCellSize Side of a cell, in texels.
	 * @param[in] iVertexEntityIds True when the vertices carry their entity id (`MeshDrawParams::vertexEntityIds`).
	 * @param[in] iLean How far the normals of the cards lean to the top of the mesh: what stands on a ground keeps the light
	 *  its top gets when the sun is behind it.
	 */
	ImpostorAtlas(shared<MeshResource> iSource, std::vector<Part> iParts, uint32_t iCellSize, bool iVertexEntityIds,
				  float iLean = 0.f);

	~ImpostorAtlas();

	ImpostorAtlas(const ImpostorAtlas&) = delete;

	ImpostorAtlas(ImpostorAtlas&&) = delete;

	auto operator=(const ImpostorAtlas&) -> ImpostorAtlas& = delete;

	auto operator=(ImpostorAtlas&&) -> ImpostorAtlas& = delete;

	/**
	 * @brief
	 *  Get how the submeshes of a mesh file are captured: with the materials of the file.
	 * @param[in] iMesh The mesh.
	 * @return One part per submesh.
	 */
	[[nodiscard]] static auto getFileParts(const MeshResource& iMesh) -> std::vector<Part>;

	/**
	 * @brief
	 *  Check whether a mesh can be drawn as cards: it has triangles and none of its materials blends.
	 * @param[in] iMesh The mesh.
	 * @return True when an atlas of it makes sense.
	 */
	[[nodiscard]] static auto canCapture(const MeshResource& iMesh) -> bool;

	/**
	 * @brief
	 *  Take the pictures, outside of any scene. The bound framebuffer is left unbound.
	 * @param[in,out] ioRenderer The engine renderer.
	 * @param[in] iProvisional True when draws may be skipped (pipelines still being made): the atlas stays to capture.
	 */
	void capture(Renderer& ioRenderer, bool iProvisional = false);

	/**
	 * @brief
	 *  Check whether the cards can be drawn.
	 * @return True once captured.
	 */
	[[nodiscard]] auto isCaptured() const -> bool { return m_captured; }

	/**
	 * @brief
	 *  Get the mesh of the pictures.
	 * @return The mesh.
	 */
	[[nodiscard]] auto getSource() const -> const shared<MeshResource>& { return m_source; }

	/**
	 * @brief
	 *  Get the quad every card is an instance of, its texture coordinates in the first cell.
	 * @return The mesh, null before the first capture.
	 */
	[[nodiscard]] auto getCardMesh() const -> const shared<MeshResource>& { return m_cardMesh; }

	/**
	 * @brief
	 *  Get the lit, alpha-masked material of the cards.
	 * @return The material, null before the first capture.
	 */
	[[nodiscard]] auto getMaterial() const -> const shared<const Material>& { return m_material; }

	/**
	 * @brief
	 *  Get the centre of the sphere around the mesh.
	 * @return The centre, in the frame of the mesh.
	 */
	[[nodiscard]] auto getCentre() const -> const math::vec3& { return m_centre; }

	/**
	 * @brief
	 *  Get the radius of the sphere around the mesh, half the side of a card.
	 * @return The radius.
	 */
	[[nodiscard]] auto getRadius() const -> float { return m_radius; }

	/**
	 * @brief
	 *  Find the cell captured from the nearest direction.
	 * @param[in] iDirection From the centre of the object to the eye, in the frame of the object, of any length.
	 * @return The cell.
	 */
	[[nodiscard]] static auto getCell(const math::vec3& iDirection) -> Cell;

	/**
	 * @brief
	 *  Get the value telling an instance its cell.
	 * @param[in] iCell The cell.
	 * @return The value of `MeshDrawParams::atlasTile`.
	 */
	[[nodiscard]] static constexpr auto getTile(const Cell& iCell) -> int32_t {
		return static_cast<int32_t>(iCell.column | (iCell.row << 16U));
	}

	/**
	 * @brief
	 *  Get the model matrix of the card of an object.
	 * @param[in] iModel The model matrix of the object.
	 * @param[in] iCell Its cell.
	 * @return The model matrix of `getCardMesh`.
	 */
	[[nodiscard]] auto getCardModel(const math::mat4& iModel, const Cell& iCell) const -> math::mat4;

private:
	/**
	 * @brief
	 *  Create the framebuffer, the quad and the material.
	 * @param[in,out] ioRenderer The engine renderer.
	 */
	void createTarget(Renderer& ioRenderer);

	/// The mesh of the pictures.
	shared<MeshResource> m_source;
	/// How each submesh is captured, with unlit copies of the materials.
	std::vector<Part> m_parts;
	/// Side of a cell, in texels.
	uint32_t m_cellSize;
	/// Whether the vertices carry their entity id.
	bool m_vertexEntityIds;
	/// How far the normals of the cards lean to the top of the mesh.
	float m_lean;
	/// Centre of the sphere around the mesh.
	math::vec3 m_centre{0.f, 0.f, 0.f};
	/// Radius of that sphere.
	float m_radius = 1.f;
	/// The pictures: colour, entity id and depth.
	shared<gpu::Framebuffer> m_framebuffer;
	/// Lit, masked material sampling the colour of the atlas.
	shared<const Material> m_material;
	/// The quad of the cards.
	shared<MeshResource> m_cardMesh;
	/// Whether the pictures are taken.
	bool m_captured = false;
};

}// namespace owl::renderer::utils
