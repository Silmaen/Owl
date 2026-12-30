/**
 * @file RenderLayer.h
 * @author Silmaen
 * @date 30/04/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#pragma once

#include "core/Macros.h"
#include "math/vectors.h"
#include "renderer/Camera.h"
#include "renderer/PixelArt.h"

#include <string>

namespace owl::scene {

class Scene;
}// namespace owl::scene

/**
 * @brief
 *  Render-stack orchestration types.
 *
 * Defines the abstract `RenderLayer` interface (one rendering pass), the
 * `RenderLayerFactory` (string-keyed registry of layer constructors), the
 * `RenderStack` runtime container, plus the YAML configuration data
 * structures (`RendererStackEntry`, `RendererStackConfig`,
 * `EnabledRenderersConfig`) that describe how a project / scene composes
 * its layers. Concrete `RenderLayer` implementations live in the
 * `owl::renderer::draw::*` sub-namespaces.
 */
namespace owl::renderer {
class Renderer;

/**
 * @brief
 *  Where a world point lands in the viewport, as a render layer draws it.
 */
struct OWL_API ViewportPoint {
	/**
	 * @brief
	 *  Position in viewport pixels, from the top-left corner, Y down.
	 *
	 * Mirrored towards the side to turn to when the point is behind the camera.
	 */
	math::vec2 position{0.f, 0.f};
	/// Whether the point lies in front of the camera.
	bool ahead = true;
	/// Distance from the eye along the view axis, in world units (the clip w of a perspective projection).
	float depth = 0.f;
};

/**
 * @brief
 *  Project a world point through a view-projection matrix.
 * @param[in] iViewProjection The view-projection matrix, NDC Y up (as every camera builds it).
 * @param[in] iViewport The viewport size in pixels.
 * @param[in] iWorld The world point.
 * @return Its place in the viewport.
 */
[[nodiscard]] OWL_API auto projectToViewport(const math::mat4& iViewProjection, const math::vec2ui& iViewport,
											 const math::vec3& iWorld) -> ViewportPoint;

/**
 * @brief
 *  Abstract interface for a single renderer in a composable render stack.
 *
 * A `RenderLayer` represents one rendering pass in the project-level renderer stack
 * (e.g. `Renderer2D` for HUD, raycasting world, voxel terrain). Layers are ordered
 * back-to-front by the owning `RenderStack` and share the active framebuffer.
 *
 * Implementations are constructed by the `RenderLayerFactory` via a string type key
 * (e.g. `"Renderer2D"`) and given a runtime `name` that scenes / entities reference.
 *
 * Thread-safety: layers are always accessed from the main thread.
 */
class OWL_API RenderLayer {
public:
	RenderLayer(const RenderLayer&) = delete;

	RenderLayer(RenderLayer&&) = delete;

	auto operator=(const RenderLayer&) -> RenderLayer& = delete;

	auto operator=(RenderLayer&&) -> RenderLayer& = delete;

	RenderLayer() = default;

	/**
	 * @brief
	 *  Virtual destructor (out-of-line to anchor the vtable).
	 */
	virtual ~RenderLayer();

	/**
	 * @brief
	 *  Get the runtime instance name (e.g. `"world"`, `"hud"`).
	 *
	 * The name is the identifier scenes use in `EnabledRenderers` and entities use
	 * in `RendererTag`. It is unique within a stack.
	 * @return The layer instance name.
	 */
	[[nodiscard]] virtual auto getName() const -> const std::string& = 0;

	/**
	 * @brief
	 *  Get the static type key (e.g. `"Renderer2D"`).
	 *
	 * The type key is the factory registration key shared by every instance of this
	 * concrete layer class.
	 * @return The type key.
	 */
	[[nodiscard]] virtual auto getTypeKey() const -> const char* = 0;

	/**
	 * @brief
	 *  Open a frame for this layer.
	 * @param[in] iCamera The active camera for this layer.
	 * @param[in,out] ioRenderer The engine renderer the layer draws with.
	 */
	virtual void onBeginFrame(Renderer& ioRenderer, const Camera& iCamera) = 0;

	/**
	 * @brief
	 *  Render the contents of the scene that belong to this layer.
	 *
	 * Implementations iterate over entities tagged for this layer (or untagged
	 * entities if this is the first layer in the stack) and emit draw calls.
	 * @param[in,out] ioScene The scene to render.
	 * @param[in,out] ioRenderer The engine renderer the layer draws with.
	 */
	virtual void onRender(Renderer& ioRenderer, scene::Scene& ioScene) = 0;

	/**
	 * @brief
	 *  Close the frame for this layer (flush, present).
	 * @param[in,out] ioRenderer The engine renderer the layer draws with.
	 */
	virtual void onEndFrame(Renderer& ioRenderer) = 0;

	/**
	 * @brief
	 *  Apply a configuration block (project default + scene override merged).
	 *
	 * Called once per scene activation, before the first `onBeginFrame`. The YAML text
	 * is the merged result of the project's `DefaultConfig` and the scene's
	 * `Overrides` for this layer instance: a map, empty (`{}`) when neither
	 * provides anything. Text keeps the YAML library out of the public headers.
	 * @param[in] iConfig YAML text of the merged config map.
	 */
	virtual void applyConfig(const std::string& iConfig) = 0;

	/**
	 * @brief
	 *  Inform the layer of the active viewport size (in pixels).
	 *
	 * Called by the scene renderer right before each `onBeginFrame`, with
	 * the current scene viewport. Layers that don't care about pixel-space
	 * mapping (e.g. `Renderer2DLayer`) ignore it; layers that build a
	 * pixel-accurate ortho projection (e.g. `RendererRaycastLayer`) override
	 * this hook to capture the size. Default implementation is a no-op so
	 * a layer type overrides it only when it needs the size.
	 * @param[in] iViewport The viewport size in pixels.
	 */
	virtual void setViewport([[maybe_unused]] const math::vec2ui& iViewport) {}

	/**
	 * @brief
	 *  View-projection matrix the layer binds during its `onBeginFrame`.
	 *
	 * Used by `Scene::renderUI` to convert pixel coordinates into the same
	 * coordinate frame the layer's `Renderer2D` is currently submitting to,
	 * so a HUD overlay lands at the right screen pixels regardless of which
	 * layer hosts it. The default implementation returns the active scene
	 * camera's VP — appropriate for world-space layers. Layers that bind a
	 * pixel-space ortho (raycaster, screen-space `Renderer2DLayer`) override
	 * this hook to return the same ortho matrix they pass to
	 * `Renderer2D::beginScene`.
	 * @param[in] iCamera The active scene camera.
	 * @return The view-projection matrix bound by this layer.
	 */
	[[nodiscard]] virtual auto getEffectiveViewProjection(const Camera& iCamera) const -> math::mat4 {
		return iCamera.getViewProjection();
	}

	/**
	 * @brief
	 *  Where a world point of an entity routed to this layer lands in the viewport.
	 *
	 * Used by the HUD markers anchored to world entities. The default projects through `getEffectiveViewProjection`,
	 * built for the clip space of the active backend, which holds for every layer drawing world coordinates through a
	 * matrix; a layer with its own projection (the raycaster) overrides it.
	 * @param[in] iCamera The active scene camera.
	 * @param[in] iViewport The viewport size in pixels.
	 * @param[in] iWorld The world point.
	 * @return Its place in the viewport.
	 */
	[[nodiscard]] virtual auto projectToViewport(const Camera& iCamera, const math::vec2ui& iViewport,
												 const math::vec3& iWorld) const -> ViewportPoint {
		return renderer::projectToViewport(getEffectiveViewProjection(iCamera), iViewport, iWorld);
	}

	/**
	 * @brief
	 *  Whether `onRender` draws every entity routed to the layer.
	 *
	 * When true, the scene skips its generic 2D entity and UI passes for this layer (the isometric layer). The
	 * default is false: the scene still draws the 2D entities of the layer after `onRender`.
	 * @return True when the layer draws its entities itself.
	 */
	[[nodiscard]] virtual auto drawsOwnEntities() const -> bool { return false; }

	/**
	 * @brief
	 *  Whether the layer can draw the untagged entities (`RenderStack::getDefaultLayer`).
	 * @return False for a backdrop (a mesh layer in the `Perspective` projection), true otherwise.
	 */
	[[nodiscard]] virtual auto takesUntaggedEntities() const -> bool { return true; }

	/**
	 * @brief
	 *  Get how the layer is drawn as pixel art (a low-resolution image composited over the frame).
	 *
	 * The scene draws a layer whose settings are active into a target of `PixelArtSettings::getTargetSize` and its
	 * depth beside it, then composites both with `PixelArtPass`. The default is inactive (the mesh layer reads it from
	 * its configuration).
	 * @return The settings of the layer.
	 */
	[[nodiscard]] virtual auto getPixelArt() const -> PixelArtSettings { return {}; }
};

}// namespace owl::renderer
