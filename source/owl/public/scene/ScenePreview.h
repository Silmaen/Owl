/**
 * @file ScenePreview.h
 * @author Silmaen
 * @date 21/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#pragma once

#include "core/Core.h"
#include "math/vectors.h"

#include <filesystem>
#include <string>

namespace owl::scene {

class Entity;
class Scene;

/**
 * @brief
 *  What a preview shows and how it is framed.
 */
struct OWL_API PreviewSettings {
	/// Asset path of a mesh (`.glb`, `.gltf`, `.obj`) or of a prefab (`.owlprefab`).
	std::filesystem::path source;
	/// Name of the render target the image is drawn into; a `UiImage` shows it through its `renderTarget`.
	std::string targetName;
	/// Size of the image, in pixels.
	math::vec2ui size{128, 128};
	/// Rotation of the object round the horizontal axis, in radians (negative looks from above).
	float pitch{-0.4f};
	/// Rotation of the object round the vertical axis, in radians; changing it turns the object in place.
	float yaw{0.6f};
	/// Vertical field of view of the camera, in radians; the camera backs off until the object fills it.
	float fieldOfView{0.6f};
};

/**
 * @brief
 *  Show a mesh or a prefab as an image: a thumbnail of an item, a unit, a building.
 *
 * The object is placed in a small rig of entities far from the world (a pivot, a camera carrying a `RenderTarget`
 * and a light), framed to fill the view. The rigs sit side by side along X, each in the first free place. The next
 * `Scene::onRenderRuntime` draws it into `Scene::getRenderTarget` of `targetName`. The image is drawn on request
 * (`RenderTarget::Update::OnRequest`): it keeps its picture until a new rig or a turn asks for one, unless the source
 * moves by itself (an animator, a sprite animation, a particle emitter, a script), then it is drawn each frame.
 * Calling it again with the same source and size only turns the pivot (`yaw`, `pitch`) and asks for a new image when
 * one of them changed; a new source or size builds the rig again. The scene needs the renderer layer that draws
 * meshes, as the world does.
 * @param[in,out] ioScene The scene holding the rig.
 * @param[in] iSettings The source, the target and the framing.
 * @return False when the source cannot be read (a mesh is checked with the mesh cache of the engine context) or the target has no name.
 */
OWL_API auto renderPreview(Scene& ioScene, const PreviewSettings& iSettings) -> bool;

/**
 * @brief
 *  Whether an entity changes by itself each frame: an animator, a sprite animation, a particle emitter, a script, a
 *  spin, an oscillation, an orbit, a drift, a flicker, a sequence or a trail. A preview of such an entity is drawn
 *  each frame.
 * @param[in] iEntity The entity, its own components only.
 * @return True when one of those components is on it.
 */
OWL_API auto changesByItself(const Entity& iEntity) -> bool;

/**
 * @brief
 *  Remove the rig of a preview and its image.
 * @param[in,out] ioScene The scene holding the rig.
 * @param[in] iTargetName Name given to `renderPreview`.
 * @return True when there was one.
 */
OWL_API auto removePreview(Scene& ioScene, const std::string& iTargetName) -> bool;

/**
 * @brief
 *  Show the source a `UiImage` names (`previewSource`) in the image: its target gets the name `preview_<uuid>` and the rig
 *  is built in the world scene.
 * @param[in,out] ioWorld The scene drawing the image: the one holding the rig.
 * @param[in] iImage The entity holding the `UiImage`, of the world or of its HUD asset.
 * @return The name of the render target, empty when the image names no source or the preview failed.
 */
OWL_API auto updateImagePreview(Scene& ioWorld, const Entity& iImage) -> std::string;

/**
 * @brief
 *  Build the preview of every `UiImage` of a scene and of its HUD asset that names a `previewSource`; called when
 *  the scene starts to play.
 * @param[in,out] ioWorld The scene starting.
 */
OWL_API void startImagePreviews(Scene& ioWorld);

/**
 * @brief
 *  Whether a scene holds the rig of a preview.
 * @param[in,out] ioScene The scene.
 * @param[in] iTargetName Name given to `renderPreview`.
 * @return True when the rig exists.
 */
[[nodiscard]] OWL_API auto hasPreview(Scene& ioScene, const std::string& iTargetName) -> bool;

}// namespace owl::scene
