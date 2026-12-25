/**
 * @file RendererMeshLayer.h
 * @author Silmaen
 * @date 21/10/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#pragma once

#include "renderer/RenderLayer.h"
#include "renderer/RendererMesh.h"

#include <cstdint>
#include <string>

namespace owl::renderer {
class Renderer;


/**
 * @brief
 *  Render-stack layer drawing static meshes through `RendererMesh`.
 *
 * Entities of this layer (a `RendererTag` matching the layer name, or untagged when it is the first layer) with a
 * `scene::component::MeshRenderer` are drawn in 3D: opaque ones first, then the blended ones back-to-front. With the
 * `Scene` projection (the default) it keeps the scene camera's view-projection, so it needs a perspective camera to look
 * 3D; with `Raycast` it draws through the camera of the raycast view (`Fov`, 75 degrees by default), hidden behind its
 * walls and sprites; with `Perspective` it draws an orthographic 2D camera in depth: the plane Z = 0 fills the same
 * screen rectangle, what lies below it shrinks with its depth (`Fov` the vertical field of view).
 */
class OWL_API RendererMeshLayer final : public RenderLayer {
public:
	/// Camera the meshes are drawn with.
	enum struct Projection : uint8_t {
		/// The scene camera.
		Scene,
		/// The perspective camera of the raycast view.
		Raycast,
		/// A perspective camera that shows the plane Z = 0 as the orthographic scene camera does.
		Perspective,
	};

	/**
	 * @brief
	 *  The factory type key for this layer.
	 * @return The type key string.
	 */
	static constexpr auto typeKey() -> const char* { return "RendererMesh"; }

	/**
	 * @brief
	 *  Register this layer type with the `RenderLayerFactory`.
	 */
	static void registerWithFactory();

	/**
	 * @brief
	 *  The perspective camera of the `Perspective` projection.
	 * @param[in] iCamera The scene camera, orthographic and looking down -Z.
	 * @param[in] iFovDegrees The vertical field of view, in degrees.
	 * @return A camera above the scene camera that frames the plane Z = 0 as it does, or the scene camera itself when
	 *  it is not orthographic.
	 */
	[[nodiscard]] static auto makePerspectiveCamera(const Camera& iCamera, float iFovDegrees) -> Camera;

	/**
	 * @brief
	 *  Construct the layer with its scene-unique instance name.
	 * @param[in] iName The instance name from the project stack.
	 */
	explicit RendererMeshLayer(std::string iName);

	/**
	 * @brief
	 *  Get the instance name.
	 * @return The instance name.
	 */
	[[nodiscard]] auto getName() const -> const std::string& override { return m_name; }

	/**
	 * @brief
	 *  Get the factory type key.
	 * @return The type key.
	 */
	[[nodiscard]] auto getTypeKey() const -> const char* override { return typeKey(); }

	/**
	 * @brief
	 *  Open a frame: bind the camera and lighting.
	 * @param[in] iCamera The active camera.
	 */
	void onBeginFrame(Renderer& ioRenderer, const Camera& iCamera) override;

	/**
	 * @brief
	 *  Render the layer (no-op; `Scene::render` dispatches the meshes).
	 * @param[in,out] ioScene The scene being rendered.
	 */
	void onRender(Renderer& ioRenderer, scene::Scene& ioScene) override;

	/**
	 * @brief
	 *  Close the frame: draw the blended meshes.
	 */
	void onEndFrame(Renderer& ioRenderer) override;

	/**
	 * @brief
	 *  Apply the merged YAML configuration: lighting, `Projection` (`Scene`, `Raycast` or `Perspective`,
	 *  case-insensitive) and `Fov`.
	 * @param[in] iConfig The merged config node.
	 */
	void applyConfig(const std::string& iConfig) override;

	/**
	 * @brief
	 *  The view-projection the meshes are drawn with.
	 * @param[in] iCamera The active camera.
	 * @return The camera's own one, the one of the raycast view or the one of the perspective camera.
	 */
	[[nodiscard]] auto getEffectiveViewProjection(const Camera& iCamera) const -> math::mat4 override;

	/**
	 * @brief
	 *  Whether the layer draws the untagged entities.
	 * @return False in the `Perspective` projection, a backdrop that only draws the entities tagged with it.
	 */
	[[nodiscard]] auto takesUntaggedEntities() const -> bool override {
		return m_projection != Projection::Perspective;
	}

	/**
	 * @brief
	 *  Get the camera the meshes are drawn with.
	 * @return The projection.
	 */
	[[nodiscard]] auto getProjection() const -> Projection { return m_projection; }

	/**
	 * @brief
	 *  Get the field of view: horizontal for the raycast projection, vertical for the perspective one.
	 * @return The angle, in degrees.
	 */
	[[nodiscard]] auto getFovDegrees() const -> float { return m_fovDegrees; }

	/**
	 * @brief
	 *  Get the layer configuration.
	 * @return The mesh layer configuration.
	 */
	[[nodiscard]] auto getConfig() const -> const MeshLayerConfig& { return m_config; }

	/**
	 * @brief
	 *  Get the pixel-art look of the layer (`PixelHeight`, `PixelColorLevels`, `PixelOutline`).
	 * @return The settings of the configuration.
	 */
	[[nodiscard]] auto getPixelArt() const -> PixelArtSettings override { return m_config.pixelArt; }

private:
	/// Instance name from the project stack.
	std::string m_name;
	/// Mesh rendering configuration (lighting).
	MeshLayerConfig m_config;
	/// Camera the meshes are drawn with.
	Projection m_projection = Projection::Scene;
	/// Field of view of the raycast (horizontal) or perspective (vertical) projection, in degrees.
	float m_fovDegrees = 75.f;
};

}// namespace owl::renderer
