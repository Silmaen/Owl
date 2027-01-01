/**
 * @file RendererMesh.h
 * @author Silmaen
 * @date 21/10/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#pragma once

#include "core/Core.h"
#include "math/matrices.h"
#include "math/vectors.h"
#include "renderer/Camera.h"
#include "renderer/MeshCache.h"
#include "renderer/PixelArt.h"
#include "renderer/Renderer3D.h"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <span>
#include <utility>

namespace owl::renderer::utils {
class ScatterCullingPass;
}// namespace owl::renderer::utils

namespace owl::renderer {
class Renderer;


/**
 * @brief
 *  Per-layer configuration of the static mesh renderer.
 */
struct MeshLayerConfig {
	/// World-space direction the sun light travels.
	math::vec3 sunDirection{-0.4f, -1.f, -0.6f};
	/// Illuminance of the sun, in lux, lighting a scene that has no light.
	float sunIlluminance = 100000.f;
	/// Linear colour of the constant sky lighting a scene without an environment.
	math::vec3 ambient{0.35f, 0.35f, 0.4f};
	/// Luminance of a white `ambient`, in cd/m².
	float ambientLuminance = 12000.f;
	/// Drop the opaque meshes hidden behind others: the scene draws a depth of the occluders first.
	bool occlusionCulling = false;
	/// Resolution of the occluder depth, relative to the frame (1 is exact; lower is cheaper, small gaps may hide).
	float occlusionScale = 1.f;
	/// Pixel-art look of the layer (low resolution, colour levels, outline); inactive by default.
	PixelArtSettings pixelArt{};
};

/**
 * @brief
 *  How `RendererMesh::drawPolyline` draws a line.
 */
struct OWL_API PolylineDrawSettings {
	/// Colour of the line, sRGB as authored, alpha in `w`.
	math::vec4 color{1.f, 1.f, 1.f, 1.f};
	/// Width of the line: world units, or pixels with `screenWidth`.
	float width = 0.1f;
	/// Whether `width` is in pixels.
	bool screenWidth = false;
	/// Height of the target in pixels, for a width in pixels.
	float viewportHeight = 0.f;
	/// Length of a dash, in the unit of `width`; 0 draws a solid line.
	float dashLength = 0.f;
	/// Length of the gap between two dashes, in the unit of `width`.
	float gapLength = 0.f;
	/// Luminance added to the colour, in nits.
	float emissive = 0.f;
	/// Whether the last point joins the first one.
	bool closed = false;
	/// Model matrix of points given relative to an entity; without one the points are world positions.
	std::optional<math::mat4> model;
	/// World position of the float space of the scene (its world origin), subtracted from world points.
	math::vec3d origin{0.0, 0.0, 0.0};
	/// Entity id written for the picking.
	int32_t entityId = -1;
};

/**
 * @brief
 *  Draws static meshes (`scene::component::MeshRenderer`) and world-space polylines on top of `Renderer3D`.
 *
 * Opaque meshes are grouped into instanced draws at `endScene`; polylines follow them; blended meshes come last,
 * sorted back-to-front by the distance of their bounding-box centre to the camera. Its GPU resources are the culling
 * pass of the opaque meshes and the polyline draw.
 */
class OWL_API RendererMesh final {
public:
	/**
	 * @brief
	 *  Create the renderer of an engine renderer, not initialised yet (`init`).
	 * @param[in,out] ioRenderer The engine renderer holding this one.
	 */
	explicit RendererMesh(Renderer& ioRenderer);

	~RendererMesh();

	RendererMesh(const RendererMesh&) = delete;

	RendererMesh(RendererMesh&&) = delete;

	auto operator=(const RendererMesh&) -> RendererMesh& = delete;

	auto operator=(RendererMesh&&) -> RendererMesh& = delete;

	/**
	 * @brief
	 *  Draw counters of the last `beginScene` / `endScene` pass, for diagnostics and headless tests.
	 */
	struct Statistics {
		/// Opaque meshes drawn.
		uint32_t opaqueDrawCount = 0;
		/// Blended meshes drawn.
		uint32_t transparentDrawCount = 0;
		/// Instanced draws of the opaque meshes (one per mesh, material and texture).
		uint32_t instancedBatchCount = 0;
		/// Opaque instances kept by the culling when it runs on the CPU (the GPU count is not read back).
		uint32_t visibleInstanceCount = 0;
		/// Levels of the occlusion pyramid the opaque meshes were tested against, 0 without occlusion.
		uint32_t occlusionLevelCount = 0;
		/// Skinned submeshes drawn.
		uint32_t skinnedDrawCount = 0;
		/// Submeshes drawn at a reduced level of detail.
		uint32_t lodDrawCount = 0;
		/// Submeshes drawn flat in depth (`MeshDrawParams::flatDepth`).
		uint32_t flatDrawCount = 0;
		/// Polylines queued by `drawPolyline`.
		uint32_t polylineCount = 0;
	};

	/**
	 * @brief
	 *  Create the culling pass of the opaque meshes (after `Renderer3D::init`).
	 */
	void init();

	/**
	 * @brief
	 *  Release the GPU resources of the layer (before `Renderer3D::shutdown`).
	 */
	void shutdown();

	/**
	 * @brief
	 *  Begin a frame: bind the camera and the lighting.
	 * @param[in] iCamera The camera of the frame.
	 * @param[in] iConfig The lighting of the layer.
	 */
	void beginScene(const Camera& iCamera, const MeshLayerConfig& iConfig);

	/**
	 * @brief
	 *  Draw the opaque meshes queued since `beginScene`, one culled instanced draw per mesh, material and texture, then
	 *  the blended ones back-to-front, and end the frame.
	 */
	void endScene();

	/**
	 * @brief
	 *  Queue a polyline for `endScene`, drawn after the opaque meshes and before the blended ones: a ribbon facing the
	 *  camera, depth tested without writing the depth. Nothing is queued in a shadow pass.
	 *
	 * The points are made relative to the camera in double precision (`PolylineDrawSettings::origin`), so a line far
	 * from the world origin keeps its shape; at most `g_maxPolylinePoints` of them are drawn.
	 * @param[in] iPoints The points: world positions, or positions relative to `PolylineDrawSettings::model`.
	 * @param[in] iSettings How the line is drawn.
	 */
	void drawPolyline(std::span<const math::vec3d> iPoints, const PolylineDrawSettings& iSettings);

	/// Most points of one polyline drawn by `drawPolyline`.
	static constexpr uint32_t g_maxPolylinePoints = 65536;

	/**
	 * @brief
	 *  Queue a mesh for `endScene`: opaque ones are grouped into instanced draws, blended ones sorted back-to-front.
	 * @param[in,out] ioMesh The mesh resource (its GPU mesh is uploaded by `MeshResource::getMesh` before the layers
	 *  draw).
	 * @param[in] iModel The model (object-to-world) matrix.
	 * @param[in] iTexture Texture of slot `1`; null samples the default white texture.
	 * @param[in] iParams Tint and entity id of the draw.
	 * @param[in] iTransparent True to draw with alpha blending, after the opaque meshes.
	 */
	void drawMesh(MeshResource& ioMesh, const math::mat4& iModel, const shared<gpu::Texture2D>& iTexture,
				  const MeshDrawParams& iParams, bool iTransparent);

	/**
	 * @brief
	 *  Queue one submesh with its material for `endScene`, instanced when opaque, sorted when the material blends.
	 * @param[in,out] ioMesh The mesh resource.
	 * @param[in] iSubmesh Index of the submesh.
	 * @param[in] iModel The model (object-to-world) matrix.
	 * @param[in] iParams Tint, entity id and material of the draw (the material must live until `endScene`).
	 */
	void drawSubmesh(MeshResource& ioMesh, size_t iSubmesh, const math::mat4& iModel, const MeshDrawParams& iParams);

	/**
	 * @brief
	 *  Queue one submesh at a level of detail, instanced when opaque, sorted when the material blends.
	 * @param[in,out] ioMesh The mesh resource.
	 * @param[in] iSubmesh Index of the submesh.
	 * @param[in] iLod Level of detail (`MeshResource::selectLod`), 0 for the full mesh.
	 * @param[in] iModel The model (object-to-world) matrix.
	 * @param[in] iParams Tint, entity id and material of the draw (the material must live until `endScene`).
	 */
	void drawSubmesh(MeshResource& ioMesh, size_t iSubmesh, size_t iLod, const math::mat4& iModel,
					 const MeshDrawParams& iParams);

	/**
	 * @brief
	 *  Queue many copies of one submesh with the same parameters, in one instanced draw when opaque.
	 * @param[in,out] ioMesh The mesh resource.
	 * @param[in] iSubmesh Index of the submesh.
	 * @param[in] iLod Level of detail (`MeshResource::selectLod`), 0 for the full mesh.
	 * @param[in] iModels The model (object-to-world) matrix of each copy.
	 * @param[in] iParams Tint, entity id and material of the copies (the material must live until `endScene`).
	 */
	void drawSubmeshCopies(MeshResource& ioMesh, size_t iSubmesh, size_t iLod, std::span<const math::mat4> iModels,
						   const MeshDrawParams& iParams);

	/**
	 * @brief
	 *  Queue many copies of one submesh, each with its tile of an atlas, in one instanced draw when opaque.
	 * @param[in,out] ioMesh The mesh resource.
	 * @param[in] iSubmesh Index of the submesh.
	 * @param[in] iLod Level of detail (`MeshResource::selectLod`), 0 for the full mesh.
	 * @param[in] iModels The model (object-to-world) matrix of each copy.
	 * @param[in] iTiles Tile of each copy (`MeshDrawParams::atlasTile`); a copy without one takes that of `iParams`.
	 * @param[in] iParams Tint, entity id and material of the copies (the material must live until `endScene`).
	 */
	void drawSubmeshCopies(MeshResource& ioMesh, size_t iSubmesh, size_t iLod, std::span<const math::mat4> iModels,
						   std::span<const int32_t> iTiles, const MeshDrawParams& iParams);

	/**
	 * @brief
	 *  Add a palette of skin matrices to the pass, for the skinned draws of one entity.
	 * @param[in] iMatrices The skin matrices (`data::animation::Skeleton::computeSkinMatrices`).
	 * @return The first matrix of the palette, given to `drawSkinnedSubmesh`.
	 */
	[[nodiscard]] auto pushSkin(std::span<const math::mat4> iMatrices) -> uint32_t;

	/**
	 * @brief
	 *  Queue one submesh of a skinned mesh, moved by a palette of the pass (never instanced).
	 * @param[in,out] ioMesh The mesh resource (`MeshResource::isSkinned`).
	 * @param[in] iSubmesh Index of the submesh.
	 * @param[in] iLod Level of detail, 0 for the full mesh.
	 * @param[in] iModel The model (object-to-world) matrix.
	 * @param[in] iFirstMatrix First matrix of the palette (`pushSkin`).
	 * @param[in] iParams Tint, entity id and material of the draw (the material must live until `endScene`).
	 */
	void drawSkinnedSubmesh(MeshResource& ioMesh, size_t iSubmesh, size_t iLod, const math::mat4& iModel,
							uint32_t iFirstMatrix, const MeshDrawParams& iParams);

	/**
	 * @brief
	 *  Build the occlusion pyramid the next passes with the same view-projection test their opaque meshes against.
	 * @param[in] iDepth Depth of the occluders (`RenderGraph::TargetFormat::Depth`), finished being drawn.
	 * @param[in] iSize Size of the depth, in texels.
	 * @param[in] iViewProjection View-projection the occluders were drawn with.
	 */
	void buildOcclusion(const shared<gpu::Texture2D>& iDepth, const math::vec2ui& iSize,
						const math::mat4& iViewProjection);

	/**
	 * @brief
	 *  Forget the occlusion pyramid (at the start of a frame).
	 */
	void clearOcclusion();

	/**
	 * @brief
	 *  Get the pass drawing the scattered objects of the planets at `endScene`, the scene queues them in (engine use).
	 * @return The pass, its queue emptied by `beginScene`.
	 */
	[[nodiscard]] auto getScatter() -> utils::ScatterCullingPass&;

	/**
	 * @brief
	 *  Run a callback in each `endScene`, once the opaque meshes are drawn, before the volumes and the blended meshes
	 *  (the scene renderer copies the depth they read there).
	 * @param[in] iCallback The callback, empty for none.
	 */
	void setAfterOpaque(std::function<void()> iCallback) { m_afterOpaque = std::move(iCallback); }

	/**
	 * @brief
	 *  Get the counters of the last pass.
	 * @return The counters.
	 */
	[[nodiscard]] auto getStatistics() -> Statistics;

private:
	/// State of the renderer.
	struct Data;
	/// The engine renderer holding this one.
	Renderer& m_renderer;
	/// The state (GPU resources, batches).
	uniq<Data> mp_data;
	/// Run by `endScene` between the opaque meshes and the volumes.
	std::function<void()> m_afterOpaque;
};

}// namespace owl::renderer
