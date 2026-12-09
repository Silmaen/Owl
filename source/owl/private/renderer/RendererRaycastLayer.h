/**
 * @file RendererRaycastLayer.h
 * @author Silmaen
 * @date 04/05/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#pragma once

#include "renderer/CameraOrtho.h"
#include "renderer/RenderLayer.h"
#include "renderer/RendererRaycast.h"
#include "scene/Tileset.h"

#include <string>

namespace owl::renderer {
class Renderer;

/**
 * @brief
 *  `RenderLayer` adapter for the `RendererRaycast` static facade.
 *
 * Registered with the `RenderLayerFactory` under the type key `"RendererRaycast"`
 * during `Renderer::initShaders`. Stores the per-instance configuration (FOV,
 * draw distance, sky / floor colours) and the viewport size needed to set up
 * the pixel-space ortho camera under which `Renderer2D` emits the wall stripes.
 *
 * The layer drives the begin/end of both `Renderer2D` (with an ortho camera so
 * wall stripes land at exact pixel coordinates) and the static `RendererRaycast`
 * facade. The actual `drawTilemapWalls` calls are emitted by `Scene::render`
 * when it recognises that the active layer is of type `"RendererRaycast"`.
 */
class OWL_API RendererRaycastLayer final : public RenderLayer {
public:
	RendererRaycastLayer(const RendererRaycastLayer&) = delete;

	RendererRaycastLayer(RendererRaycastLayer&&) = delete;

	auto operator=(const RendererRaycastLayer&) -> RendererRaycastLayer& = delete;

	auto operator=(RendererRaycastLayer&&) -> RendererRaycastLayer& = delete;

	/**
	 * @brief
	 *  Factory key used by `RenderLayerFactory::registerType`.
	 * @return Pointer to the type key, or `nullptr` when not available.
	 */
	static constexpr auto typeKey() -> const char* { return "RendererRaycast"; }

	/**
	 * @brief
	 *  Register this layer type with the factory (idempotent).
	 */
	static void registerWithFactory();

	/**
	 * @brief
	 *  Constructor.
	 * @param[in] iName The runtime instance name (e.g. `"world"`).
	 */
	explicit RendererRaycastLayer(std::string iName);

	~RendererRaycastLayer() override = default;

	/**
	 * @brief
	 *  Get the name.
	 * @return The name.
	 */
	[[nodiscard]] auto getName() const -> const std::string& override { return m_name; }

	/**
	 * @brief
	 *  Get the type key.
	 * @return The type key.
	 */
	[[nodiscard]] auto getTypeKey() const -> const char* override { return typeKey(); }

	/**
	 * @brief
	 *  Handle the begin frame event.
	 * @param[in] iCamera The camera providing the view/projection used for rendering.
	 */
	void onBeginFrame(Renderer& ioRenderer, const Camera& iCamera) override;

	/**
	 * @brief
	 *  Handle the render event: cast the walls of the tilemaps routed to this layer.
	 * @param[in,out] ioScene The scene being rendered (entities are queried in-place).
	 */
	void onRender(Renderer& ioRenderer, scene::Scene& ioScene) override;

	/**
	 * @brief
	 *  Handle the end frame event.
	 */
	void onEndFrame(Renderer& ioRenderer) override;

	/**
	 * @brief
	 *  Apply config.
	 * @param[in] iConfig YAML node describing the layer configuration.
	 */
	void applyConfig(const std::string& iConfig) override;

	/**
	 * @brief
	 *  Set the viewport.
	 * @param[in] iViewport Viewport size in pixels.
	 */
	void setViewport(const math::vec2ui& iViewport) override;

	/**
	 * @brief
	 *  Get the effective view projection.
	 * @param[in] iCamera The camera providing the view/projection used for rendering.
	 * @return The effective view-projection matrix used by this layer.
	 */
	[[nodiscard]] auto getEffectiveViewProjection(const Camera& iCamera) const -> math::mat4 override;

	/**
	 * @brief
	 *  Where a world point lands in the viewport, through the projection of the raycast sprites.
	 *
	 * X and Y are the map plane, Z the height above the horizon in cells (`RaycastSpriteData::worldZOffset`).
	 * @param[in] iCamera The active scene camera.
	 * @param[in] iViewport The viewport size in pixels.
	 * @param[in] iWorld The world point.
	 * @return Its place in the viewport.
	 */
	[[nodiscard]] auto projectToViewport(const Camera& iCamera, const math::vec2ui& iViewport,
										 const math::vec3& iWorld) const -> ViewportPoint override;

	/**
	 * @brief
	 *  Read-only access to the layer's current configuration.
	 *
	 * Used by `Scene::render` to drive the active `RendererRaycast::beginScene`
	 * that the dispatch falls into when the layer is active.
	 * @return The active configuration (FOV, draw distance, colours).
	 */
	[[nodiscard]] auto getConfig() const -> const RaycastConfig& { return m_config; }

	/**
	 * @brief
	 *  Read-only access to the viewport size last set on this layer.
	 * @return The viewport size in pixels.
	 */
	[[nodiscard]] auto getViewport() const -> const math::vec2ui& { return m_viewport; }

private:
	/// Runtime instance name (e.g. "world").
	std::string m_name;
	/// Active raycast configuration (rebuilt by `applyConfig`).
	RaycastConfig m_config;
	/// Viewport in pixels (latched by `setViewport`).
	math::vec2ui m_viewport{1280, 720};
	/// Resolved floor tileset — lazily loaded from `m_config.floorTilesetPath` on first `onBeginFrame`.
	shared<scene::Tileset> m_floorTileset;
	/// Resolved ceiling tileset.
	shared<scene::Tileset> m_ceilingTileset;
	/**
	 * @brief
	 *  Lazily load `m_floorTileset` / `m_ceilingTileset` and populate the runtime
	 *  texture / UV-rect fields on `m_config` so the renderer can sample them.
	 *  Safe to call every frame — only does work when the path is non-empty and
	 *  the cached tileset is still null.
	 * @param[in,out] ioRenderer The engine renderer loading the tileset textures.
	 */
	void resolveBackdropTilesets(Renderer& ioRenderer);
};

}// namespace owl::renderer
