/**
 * @file render.h
 * @author Silmaen
 * @date 12/30/24
 * Copyright (c) 2024 All rights reserved.
 * All modification must get authorization from the author.
 */

#pragma once

#include "scene/ScriptedComponents.h"
#include "scene/component/components.h"
#include <core/Core.h>
#include <core/UUID.h>

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <string>
#include <tuple>
#include <vector>

namespace owl::scene {
class Scene;
struct HudStyle;
}// namespace owl::scene

/**
 * @brief
 *  Namespace defining functions for draw components in GUI.
 */
namespace owl::gui::component {

/**
 * @brief
 *  Set the function the Open buttons of the inspector call to open an asset in its editor (a tilemap, a tileset, a
 *  script); the editor sets it, a game leaves it empty.
 * @param[in] iHandler Called with the path as stored in the component (relative to an asset folder).
 */
OWL_API void setOpenAssetHandler(std::function<void(const std::filesystem::path&)> iHandler);

/**
 * @brief
 *  Set the function that opens a script at a line (the editor sets it, a game leaves it empty).
 * @param[in] iHandler Called with the path as stored in the component and a one-based line.
 */
OWL_API void setOpenAssetAtLineHandler(std::function<void(const std::filesystem::path&, uint32_t)> iHandler);

/**
 * @brief
 *  Ask for a script to be opened at a line, or just opened when only `setOpenAssetHandler` is set.
 * @param[in] iPath The path as stored in the component.
 * @param[in] iLine One-based line to reveal.
 * @return True when a handler took the request.
 */
OWL_API auto openAssetAtLine(const std::filesystem::path& iPath, uint32_t iLine) -> bool;

/**
 * @brief
 *  Set the function the "Edit in Graph" button of a handler row calls: it opens the visual script of the inspected
 *  scene or HUD on the event of that handler, creating both when missing (the editor sets it, a game leaves it empty).
 * @param[in] iHandler Called with the name of the Lua function.
 */
OWL_API void setEditInGraphHandler(std::function<void(const std::string&)> iHandler);

/**
 * @brief
 *  Set the scene the inspector reads when it checks that a named Lua function exists (HUD, trigger and timer
 *  handlers); null when no scene is inspected.
 * @param[in] iScene The scene whose scripts define the handlers.
 */
OWL_API void setInspectedScene(const scene::Scene* iScene);

/**
 * @brief
 *  Ask for an asset to be opened in its editor.
 * @param[in] iPath The path as stored in the component.
 * @return True when a handler is set and the path is not empty.
 */
OWL_API auto openAsset(const std::filesystem::path& iPath) -> bool;
/**
 * @brief
 *  Render a Gui for editing the component.
 * @param ioComponent The component to edit.
 */
OWL_API void renderProps(scene::component::Transform& ioComponent);

/**
 * @brief
 *  Render a Gui for editing the component.
 * @param ioComponent The component to edit.
 */
OWL_API void renderProps(scene::component::Camera& ioComponent);

/**
 * @brief
 *  Render a Gui for editing the component.
 * @param ioComponent The component to edit.
 */
OWL_API void renderProps(scene::component::SpriteRenderer& ioComponent);

/**
 * @brief
 *  Render a Gui for editing the component.
 * @param ioComponent The component to edit.
 */
OWL_API void renderProps(scene::component::AnimatedSpriteRenderer& ioComponent);

/**
 * @brief
 *  Render a Gui for editing the component.
 * @param ioComponent The component to edit.
 */
OWL_API void renderProps(scene::component::CircleRenderer& ioComponent);

/**
 * @brief
 *  Render a Gui for editing the static mesh (file, tint, texture override, blending) and its loaded summary.
 * @param ioComponent The component to edit.
 */
OWL_API void renderProps(scene::component::MeshRenderer& ioComponent);

/**
 * @brief
 *  Render a Gui for editing the environment (HDRI, intensity, rotation, sky).
 * @param ioComponent The component to edit.
 */
OWL_API void renderProps(scene::component::Environment& ioComponent);

/**
 * @brief
 *  Render the fields of a material (surface, maps, emission, layers, toon, alpha), shared by the mesh slots and the
 *  material document.
 *
 * With `iShowOverrides`, every field gets an override box and `ioFields` tells which fields are overridden: the
 * others show the inherited value greyed and keep `ioValues` untouched.
 * @param[in,out] ioValues The values being edited.
 * @param[in,out] ioFields Mask of the `renderer::MaterialField` bits that are overridden (used with the boxes only).
 * @param[in] iShowOverrides True to show the override boxes.
 * @param[in] iInherited Values shown for the fields that are not overridden, null to show `ioValues`.
 * @return True when something changed.
 */
OWL_API auto renderMaterialFields(renderer::MaterialParameters& ioValues, uint32_t& ioFields, bool iShowOverrides,
								  const renderer::MaterialParameters* iInherited) -> bool;

/**
 * @brief
 *  Render a Gui for editing the light (kind, colour, intensity, range, spot cone, directional shadows).
 * @param ioComponent The component to edit.
 */
OWL_API void renderProps(scene::component::Light& ioComponent);

/**
 * @brief
 *  Render a Gui for editing the 2D light (kind, colour, intensity, radius, falloff, height, spot cone, shadows).
 * @param ioComponent The component to edit.
 */
OWL_API void renderProps(scene::component::Light2D& ioComponent);

/**
 * @brief
 *  Render a Gui for editing the component.
 * @param ioComponent The component to edit.
 */
OWL_API void renderProps(scene::component::Text& ioComponent);

/**
 * @brief
 *  Render a Gui for editing the component.
 * @param ioComponent The component to edit.
 */
OWL_API void renderProps(scene::component::PhysicBody& ioComponent);

/**
 * @brief
 *  Draw the properties of a physics joint.
 * @param[in,out] ioComponent The component.
 */
OWL_API void renderProps(scene::component::PhysicJoint& ioComponent);

/**
 * @brief
 *  Render the properties of a wheeled vehicle: the vehicle settings and the list of its wheels.
 * @param[in,out] ioComponent The component to edit.
 */
OWL_API void renderProps(scene::component::WheeledVehicle& ioComponent);

/**
 * @brief
 *  Render the properties of a character controller: its capsule, slope, step and walk and jump speeds.
 * @param[in,out] ioComponent The component to edit.
 */
OWL_API void renderProps(scene::component::CharacterController& ioComponent);

/**
 * @brief
 *  Render the properties of a fluid: its shape, density and size or radius.
 * @param[in,out] ioComponent The component to edit.
 */
OWL_API void renderProps(scene::component::Fluid& ioComponent);

/**
 * @brief
 *  Render the properties of a physics region: the authored region of the body.
 * @param[in,out] ioComponent The component to edit.
 */
OWL_API void renderProps(scene::component::PhysicsRegion& ioComponent);

/**
 * @brief
 *  Render the properties of a subspace membership: the subspace and the player the entity follows.
 * @param[in,out] ioComponent The component to edit.
 */
OWL_API void renderProps(scene::component::Subspace& ioComponent);

/**
 * @brief
 *  Render the properties of a reference frame: its origin in the universe and its size.
 * @param[in,out] ioComponent The component to edit.
 */
OWL_API void renderProps(scene::component::Frame& ioComponent);

/**
 * @brief
 *  Render a Gui for editing a decal: its image, tint and fades.
 * @param ioComponent The component to edit.
 */
OWL_API void renderProps(scene::component::Decal& ioComponent);

/**
 * @brief
 *  Render a Gui for editing how an assembly is drawn: the merge of its static parts.
 * @param ioComponent The component to edit.
 */
OWL_API void renderProps(scene::component::AssemblyDrawing& ioComponent);

/**
 * @brief
 *  Render a Gui for editing the forces of the air on a part: its coefficients and their curves.
 * @param[in,out] ioComponent The component to edit.
 */
OWL_API void renderProps(scene::component::AeroSurface& ioComponent);

/**
 * @brief
 *  Render a Gui for editing the heat of a part: its temperature, capacity, links and exchanges.
 * @param[in,out] ioComponent The component to edit.
 */
OWL_API void renderProps(scene::component::ThermalPart& ioComponent);

/**
 * @brief
 *  Render a Gui for editing the look heat and wear give a mesh: its glow, soot and frost.
 * @param[in,out] ioComponent The component to edit.
 */
OWL_API void renderProps(scene::component::PartLook& ioComponent);

/**
 * @brief
 *  Render a Gui for editing the glow of the air around a craft entering an atmosphere.
 * @param[in,out] ioComponent The component to edit.
 */
OWL_API void renderProps(scene::component::PlasmaGlow& ioComponent);

/**
 * @brief
 *  Render a Gui for editing a star: its reference distance, radius and temperature.
 * @param ioComponent The component to edit.
 */
OWL_API void renderProps(scene::component::Star& ioComponent);

/**
 * @brief
 *  Draw the properties of a volume of participating medium.
 * @param[in,out] ioComponent The component.
 */
OWL_API void renderProps(scene::component::Volume& ioComponent);

/**
 * @brief
 *  Render a Gui for editing the component.
 * @param ioComponent The component to edit.
 */
OWL_API void renderProps(scene::component::Player& ioComponent);

/**
 * @brief
 *  Render a Gui for editing the component.
 * @param ioComponent The component to edit.
 */
OWL_API void renderProps(scene::component::Trigger& ioComponent);

/**
 * @brief
 *  Render a Gui for editing the component.
 * @param ioComponent The component to edit.
 */
OWL_API void renderProps(scene::component::RaycastDoor& ioComponent);

/**
 * @brief
 *  Render a Gui for editing the component.
 * @param ioComponent The component to edit.
 */
OWL_API void renderProps(scene::component::RaycastPushWall& ioComponent);

/**
 * @brief
 *  Render a Gui for editing the component.
 * @param ioComponent The component to edit.
 */
OWL_API void renderProps(scene::component::EntityLink& ioComponent);

/**
 * @brief
 *  Render a Gui for editing the component.
 * @param ioComponent The component to edit.
 */
OWL_API void renderProps(scene::component::BackgroundTexture& ioComponent);

/**
 * @brief
 *  Render a Gui for editing the component.
 * @param ioComponent The component to edit.
 */
OWL_API void renderProps(scene::component::Visibility& ioComponent);

/**
 * @brief
 *  Render a Gui for editing the component.
 * @param ioComponent The component to edit.
 */
OWL_API void renderProps(scene::component::SoundSource& ioComponent);

/**
 * @brief
 *  Render a Gui for editing the component.
 * @param ioComponent The component to edit.
 */
OWL_API void renderProps(scene::component::SoundListener& ioComponent);

/**
 * @brief
 *  Render a Gui for editing the component.
 * @param ioComponent The component to edit.
 */
OWL_API void renderProps(scene::component::ReverbZone& ioComponent);

/**
 * @brief
 *  Render a Gui for editing the component.
 * @param ioComponent The component to edit.
 */
OWL_API void renderProps(scene::component::AdaptiveMusic& ioComponent);

/**
 * @brief
 *  Render a Gui for editing the component.
 * @param ioComponent The component to edit.
 */
OWL_API void renderProps(scene::component::LuaScript& ioComponent);

/**
 * @brief
 *  Render a Gui for editing a component declared by a mod: one row per field, each with its reset button.
 * @param ioComponent The component to edit.
 */
OWL_API void renderProps(scene::component::ScriptedComponent& ioComponent);

/**
 * @brief
 *  Render a Gui for editing the component.
 * @param ioComponent The component to edit.
 */
OWL_API void renderProps(scene::component::Canvas& ioComponent);

/**
 * @brief
 *  Render a Gui for editing the component; changing the unit of a size or offset number converts its value so the
 *  widget does not move on screen (from the HUD layout of the owner's scene).
 * @param ioComponent The component to edit.
 * @param[in] iOwner The entity holding the component.
 */
OWL_API void renderProps(scene::component::UiRect& ioComponent, const scene::Entity& iOwner);

/**
 * @brief
 *  Render a Gui for editing the component.
 * @param ioComponent The component to edit.
 */
OWL_API void renderProps(scene::component::UiText& ioComponent);

/**
 * @brief
 *  Render a Gui for editing the component.
 * @param ioComponent The component to edit.
 */
OWL_API void renderProps(scene::component::UiImage& ioComponent);

/**
 * @brief
 *  Render a Gui for editing the component.
 * @param ioComponent The component to edit.
 */
OWL_API void renderProps(scene::component::UiPanel& ioComponent);

/**
 * @brief
 *  Draw the properties of a style of a HUD theme, each behind the box telling whether the style sets it.
 * @param[in,out] ioStyle The style.
 * @return True when the style changed this frame.
 */
OWL_API auto renderProps(scene::HudStyle& ioStyle) -> bool;

/**
 * @brief
 *  Render a Gui for editing the component.
 * @param ioComponent The component to edit.
 */
OWL_API void renderProps(scene::component::UiButton& ioComponent);

/**
 * @brief
 *  Render a Gui for editing the component.
 * @param ioComponent The component to edit.
 */
OWL_API void renderProps(scene::component::UiSlider& ioComponent);

/**
 * @brief
 *  Render a Gui for editing the component.
 * @param ioComponent The component to edit.
 */
OWL_API void renderProps(scene::component::UiCheckbox& ioComponent);

/**
 * @brief
 *  Render a Gui for editing the component.
 * @param ioComponent The component to edit.
 */
OWL_API void renderProps(scene::component::UiDropdown& ioComponent);

/**
 * @brief
 *  Render a Gui for editing the component.
 * @param ioComponent The component to edit.
 */
OWL_API void renderProps(scene::component::UiProgressBar& ioComponent);

/**
 * @brief
 *  Render a Gui for editing the component.
 * @param ioComponent The component to edit.
 */
OWL_API void renderProps(scene::component::UiWindow& ioComponent);

/**
 * @brief
 *  Render a Gui for editing the component.
 * @param ioComponent The component to edit.
 */
OWL_API void renderProps(scene::component::UiLayout& ioComponent);

/**
 * @brief
 *  Render a Gui for editing the component.
 * @param ioComponent The component to edit.
 */
OWL_API void renderProps(scene::component::UiScrollView& ioComponent);

/**
 * @brief
 *  Render a Gui for editing the table: its columns, header, sort and callbacks.
 * @param ioComponent The component to edit.
 */
OWL_API void renderProps(scene::component::UiTable& ioComponent);

/**
 * @brief
 *  Render a Gui for editing the tree: its indent, arrow colour, nodes and callback.
 * @param ioComponent The component to edit.
 */
OWL_API void renderProps(scene::component::UiTree& ioComponent);

/**
 * @brief
 *  Render a Gui for editing the drag and drop settings of a widget.
 * @param ioComponent The component to edit.
 */
OWL_API void renderProps(scene::component::UiDragDrop& ioComponent);

/**
 * @brief
 *  Render a Gui for editing the plot: its lines, axes, grid, legend and colours.
 * @param ioComponent The component to edit.
 */
OWL_API void renderProps(scene::component::UiPlot& ioComponent);

/**
 * @brief
 *  Render a Gui for editing the line: its points, look, arrows and the widgets or entities its ends attach to.
 * @param ioComponent The component to edit.
 * @param iOwner The entity owning the component (its scene lists the widgets an end attaches to).
 */
OWL_API void renderProps(scene::component::UiLine& ioComponent, const scene::Entity& iOwner);

/**
 * @brief
 *  Render a Gui for editing the component: the model size, the rows, the colours and the callbacks.
 * @param ioComponent The component to edit.
 */
OWL_API void renderProps(scene::component::UiList& ioComponent);

/**
 * @brief
 *  Render a Gui for editing the component.
 * @param ioComponent The component to edit.
 */
OWL_API void renderProps(scene::component::UiTooltip& ioComponent);

/**
 * @brief
 *  Render a Gui for editing the component.
 * @param ioComponent The component to edit.
 */
OWL_API void renderProps(scene::component::UiToolCursor& ioComponent);

/**
 * @brief
 *  Render a Gui for editing the component.
 * @param ioComponent The component to edit.
 */
OWL_API void renderProps(scene::component::HudMarker& ioComponent);

/**
 * @brief
 *  Render a Gui for editing the component; the neighbours are picked among the UI entities of the owner's scene.
 * @param ioComponent The component to edit.
 * @param[in] iOwner The entity holding the component.
 */
OWL_API void renderProps(scene::component::UiFocus& ioComponent, const scene::Entity& iOwner);

/**
 * @brief
 *  Render a read-only Gui displaying the prefab link info.
 * @param ioComponent The component to display.
 */
OWL_API void renderProps(scene::component::PrefabLink& ioComponent);

/**
 * @brief
 *  Render a Gui for editing the component.
 * @param ioComponent The component to edit.
 */
OWL_API void renderProps(scene::component::Tilemap& ioComponent);

/**
 * @brief
 *  The switch of the navigation graph overlay of the viewport, drawn as the "Show graph" button of the Tilemap
 *  inspector.
 */
struct NavigationGraphSwitch {
	/// Whether the overlay is shown.
	std::function<bool()> isShown;
	/// Show or hide the overlay.
	std::function<void(bool)> setShown;
};

/**
 * @brief
 *  Give the Tilemap inspector the switch of the graph overlay (the button is hidden without it).
 * @param[in] iSwitch The switch, empty functions to remove it.
 */
OWL_API void setNavigationGraphSwitch(NavigationGraphSwitch iSwitch);

/**
 * @brief
 *  Render a Gui for editing an isometric object (sheet, building, tint).
 * @param ioComponent The component to edit.
 */
OWL_API void renderProps(scene::component::IsometricObject& ioComponent);

/**
 * @brief
 *  Render a Gui for editing the renderer tag (dropdown of stack layers).
 * @param ioComponent The component to edit.
 */
OWL_API void renderProps(scene::component::RendererTag& ioComponent);

/**
 * @brief
 *  Render a Gui for editing the voxel world (lighting, palette / chunk summary).
 * @param ioComponent The component to edit.
 */
OWL_API void renderProps(scene::component::VoxelWorld& ioComponent);

/**
 * @brief
 *  Render a Gui for editing the fly-camera controller (movement / look speeds).
 * @param ioComponent The component to edit.
 */
OWL_API void renderProps(scene::component::FlyCamera& ioComponent);

/**
 * @brief
 *  Render a Gui for editing the animator: playback, parameters, states and transitions of its machine.
 * @param ioComponent The component to edit.
 * @param iOwner The entity holding it (its mesh gives the clips).
 */
OWL_API void renderProps(scene::component::Animator& ioComponent, const scene::Entity& iOwner);

/**
 * @brief
 *  The socket picked in the inspector or the viewport, moved by the viewport gizmo of Owl Nest.
 */
struct OWL_API SocketSelection {
	/// Entity owning the socket, 0 for none.
	core::UUID entity{0};
	/// Name of the socket.
	std::string socket;

	/**
	 * @brief
	 *  Check if a socket of an entity is selected.
	 * @param[in] iEntity The entity.
	 * @param[in] iSocket Name of the socket.
	 * @return True when it is the selected one.
	 */
	[[nodiscard]] auto is(core::UUID iEntity, const std::string& iSocket) const -> bool {
		return entity == iEntity && entity != core::UUID{0} && socket == iSocket;
	}

	/**
	 * @brief
	 *  Forget the selection.
	 */
	void clear() {
		entity = core::UUID{0};
		socket.clear();
	}
};

/**
 * @brief
 *  Get the socket selection shared by the socket inspector and the viewport.
 * @return The selection.
 */
OWL_API auto getSocketSelection() -> SocketSelection&;

/**
 * @brief
 *  Render a Gui for editing the sockets of an entity.
 * @param ioComponent The component to edit.
 * @param iOwner The entity holding it (its mesh gives the bones).
 */
OWL_API void renderProps(scene::component::MeshSockets& ioComponent, const scene::Entity& iOwner);

/**
 * @brief
 *  Render a Gui for choosing the socket an entity is snapped on.
 * @param ioComponent The component to edit.
 * @param iOwner The entity holding it (its parent gives the sockets).
 */
OWL_API void renderProps(scene::component::SocketAttachment& ioComponent, const scene::Entity& iOwner);

/**
 * @brief
 *  Render a Gui for editing the component.
 * @param ioComponent The component to edit.
 */
OWL_API void renderProps(scene::component::LightFlicker& ioComponent);

/**
 * @brief
 *  Render a Gui for editing the component: emission, motion, look, trails and the preview controls.
 * @param ioComponent The component to edit.
 */
OWL_API void renderProps(scene::component::ParticleEmitter& ioComponent);

/**
 * @brief
 *  Render a Gui for editing the component.
 * @param ioComponent The component to edit.
 */
OWL_API void renderProps(scene::component::Trail& ioComponent);

/**
 * @brief
 *  Render the properties of a Polyline component: its look, then its points (add, remove, move them all, a ring).
 * @param[in,out] ioComponent The component.
 */
OWL_API void renderProps(scene::component::Polyline& ioComponent);

/**
 * @brief
 *  Render a Gui for editing the component: height graph, shape, detail and distance, colours and atmosphere.
 * @param ioComponent The component to edit.
 */
OWL_API void renderProps(scene::component::Planet& ioComponent);

/**
 * @brief
 *  Render the properties of a planet river: the bed carved along the spline and its liquid.
 * @param[in,out] ioComponent The component to edit.
 */
OWL_API void renderProps(scene::component::PlanetRiver& ioComponent);

/**
 * @brief
 *  Render the properties of a debris field: its mesh, its shape, its density and its orbit.
 * @param[in,out] ioComponent The component to edit.
 */
OWL_API void renderProps(scene::component::DebrisField& ioComponent);

/**
 * @brief
 *  Render a Gui for editing the component.
 * @param ioComponent The component to edit.
 */
OWL_API void renderProps(scene::component::StreamingSource& ioComponent);

/**
 * @brief
 *  Render a Gui for editing the component.
 * @param ioComponent The component to edit.
 */
OWL_API void renderProps(scene::component::Oscillator& ioComponent);

/**
 * @brief
 *  Render a Gui for editing the component.
 * @param ioComponent The component to edit.
 */
OWL_API void renderProps(scene::component::Replicated& ioComponent);

/**
 * @brief
 *  Render the properties of a Persistent component.
 * @param[in,out] ioComponent The component.
 */
OWL_API void renderProps(scene::component::Persistent& ioComponent);

/**
 * @brief
 *  Render a Gui for editing the component.
 * @param ioComponent The component to edit.
 */
OWL_API void renderProps(scene::component::Patrol& ioComponent);

/**
 * @brief
 *  Render a Gui for editing the component.
 * @param ioComponent The component to edit.
 */
OWL_API void renderProps(scene::component::Drift& ioComponent);

/**
 * @brief
 *  Render a Gui for editing a gravity source (type, strength, radius, range, direction).
 * @param[in,out] ioComponent The component to edit.
 */
OWL_API void renderProps(scene::component::GravitySource& ioComponent);

/**
 * @brief
 *  Render a Gui for editing a simulation level of detail (radius, hysteresis, coarse interval, model).
 * @param[in,out] ioComponent The component to edit.
 */
OWL_API void renderProps(scene::component::SimulationLod& ioComponent);

/**
 * @brief
 *  Draw the properties of an orbit.
 * @param[in,out] ioComponent The component.
 */
OWL_API void renderProps(scene::component::Orbit& ioComponent);

/**
 * @brief
 *  Draw the properties of an atmosphere.
 * @param[in,out] ioComponent The component.
 */
OWL_API void renderProps(scene::component::Atmosphere& ioComponent);

/**
 * @brief
 *  Draw the properties of a spin.
 * @param[in,out] ioComponent The component.
 */
OWL_API void renderProps(scene::component::Spin& ioComponent);

/**
 * @brief
 *  Render the properties of a world position component.
 * @param[in,out] ioComponent The component to render.
 */
OWL_API void renderProps(scene::component::WorldPosition& ioComponent);

/**
 * @brief
 *  Render a Gui for editing the component.
 * @param ioComponent The component to edit.
 */
OWL_API void renderProps(scene::component::FollowTarget& ioComponent);

/**
 * @brief
 *  The points of a spline picked in the inspector or the viewport, moved by the viewport gizmo of Owl Nest.
 */
struct OWL_API SplineSelection {
	/// What the viewport gizmo moves.
	enum struct Handle : uint8_t {
		Point,///< The selected points.
		TangentIn,///< The Bezier handle before the selected point.
		TangentOut,///< The Bezier handle after the selected point.
	};

	/// Entity owning the spline, 0 for none.
	core::UUID entity{0};
	/// Indices of the selected points, in increasing order.
	std::vector<size_t> points;
	/// What the gizmo moves.
	Handle handle{Handle::Point};

	/**
	 * @brief
	 *  Check if a point of a spline is selected.
	 * @param[in] iEntity The entity owning the spline.
	 * @param[in] iIndex Index of the point.
	 * @return True when it is one of the selected points.
	 */
	[[nodiscard]] auto contains(core::UUID iEntity, size_t iIndex) const -> bool;

	/**
	 * @brief
	 *  Select a point.
	 * @param[in] iEntity The entity owning the spline.
	 * @param[in] iIndex Index of the point.
	 * @param[in] iAdd Whether the point is toggled in the selection instead of replacing it.
	 * @param[in] iHandle What the gizmo moves.
	 */
	void select(core::UUID iEntity, size_t iIndex, bool iAdd = false, Handle iHandle = Handle::Point);

	/**
	 * @brief
	 *  Forget the selected points beyond a point count, or all of them when they belong to another entity.
	 * @param[in] iEntity The entity whose spline is shown.
	 * @param[in] iCount The number of points of its spline.
	 */
	void clamp(core::UUID iEntity, size_t iCount);

	/**
	 * @brief
	 *  Forget the selection.
	 */
	void clear() {
		entity = core::UUID{0};
		points.clear();
		handle = Handle::Point;
	}
};

/**
 * @brief
 *  Get the spline point selection shared by the spline inspector and the viewport.
 * @return The selection.
 */
OWL_API auto getSplineSelection() -> SplineSelection&;

/**
 * @brief
 *  Render a Gui for editing a spline: interpolation, closure, resolution, up axis, its points (the ones picked in the
 *  viewport highlighted) and its lanes.
 * @param ioComponent The component to edit.
 * @param iOwner The entity holding it (the point selection is per entity).
 */
OWL_API void renderProps(scene::component::Spline& ioComponent, const scene::Entity& iOwner);

/**
 * @brief
 *  Render a Gui for editing a spline follower: the spline entity, its lane, speed, start and end mode.
 * @param ioComponent The component to edit.
 */
OWL_API void renderProps(scene::component::SplineFollower& ioComponent);

/**
 * @brief
 *  The vertices of a walk area picked in the inspector or the viewport, moved by the viewport gizmo of Owl Nest.
 */
struct OWL_API WalkAreaSelection {
	/// A vertex of a ring of a polygon.
	struct OWL_API Vertex {
		/// Index of the polygon.
		size_t polygon = 0;
		/// 0 for the outline, `1 + n` for the hole `n`.
		size_t ring = 0;
		/// Index of the vertex in the ring.
		size_t index = 0;

		/**
		 * @brief
		 *  Order the vertices by polygon, ring then index.
		 * @param[in] iOther The other vertex.
		 * @return The order.
		 */
		auto operator<=>(const Vertex& iOther) const = default;
	};

	/// Entity owning the area, 0 for none.
	core::UUID entity{0};
	/// The selected vertices, in increasing order.
	std::vector<Vertex> vertices;

	/**
	 * @brief
	 *  Check if a vertex is selected.
	 * @param[in] iEntity The entity owning the area.
	 * @param[in] iVertex The vertex.
	 * @return True when it is one of the selected vertices.
	 */
	[[nodiscard]] auto contains(core::UUID iEntity, const Vertex& iVertex) const -> bool;

	/**
	 * @brief
	 *  Select a vertex.
	 * @param[in] iEntity The entity owning the area.
	 * @param[in] iVertex The vertex.
	 * @param[in] iAdd Whether the vertex is toggled in the selection instead of replacing it.
	 */
	void select(core::UUID iEntity, const Vertex& iVertex, bool iAdd = false);

	/**
	 * @brief
	 *  Forget the selected vertices the area no longer has, or all of them when they belong to another entity.
	 * @param[in] iEntity The entity whose area is shown.
	 * @param[in] iArea Its area.
	 */
	void clamp(core::UUID iEntity, const scene::component::WalkArea& iArea);

	/**
	 * @brief
	 *  Forget the selection.
	 */
	void clear() {
		entity = core::UUID{0};
		vertices.clear();
	}
};

/**
 * @brief
 *  Get the walk area vertex selection shared by the walk area inspector and the viewport.
 * @return The selection.
 */
OWL_API auto getWalkAreaSelection() -> WalkAreaSelection&;

/**
 * @brief
 *  Render a Gui for editing a walk area: the scale and the sort by depth, its floors, their holes and their vertices
 *  (the ones picked in the viewport highlighted).
 * @param ioComponent The component to edit.
 * @param iOwner The entity holding it (the vertex selection is per entity).
 */
OWL_API void renderProps(scene::component::WalkArea& ioComponent, const scene::Entity& iOwner);

/**
 * @brief
 *  Render a Gui for editing a walk agent: its area, speed, facing and animator parameter.
 * @param ioComponent The component to edit.
 */
OWL_API void renderProps(scene::component::WalkAgent& ioComponent);

/**
 * @brief
 *  Render a Gui for editing a walk-behind mask: its area and baseline.
 * @param ioComponent The component to edit.
 */
OWL_API void renderProps(scene::component::WalkBehind& ioComponent);

/**
 * @brief
 *  Render a Gui for editing a navigation mesh volume: its box, sources, agent and voxel settings, and its Bake button.
 * @param ioComponent The component to edit.
 * @param iOwner The entity holding it (the bake reads its scene).
 */
OWL_API void renderProps(scene::component::NavMeshVolume& ioComponent, const scene::Entity& iOwner);

/**
 * @brief
 *  Render a Gui for editing a navigation agent: its volume, speed, avoidance and animator parameter.
 * @param ioComponent The component to edit.
 */
OWL_API void renderProps(scene::component::NavAgent& ioComponent);

/**
 * @brief
 *  Render a Gui for editing a navigation obstacle: its cylinder.
 * @param ioComponent The component to edit.
 */
OWL_API void renderProps(scene::component::NavObstacle& ioComponent);

/**
 * @brief
 *  Render the properties of a BehaviourTreeAgent.
 * @param[in,out] ioComponent The component.
 */
OWL_API void renderProps(scene::component::BehaviourTreeAgent& ioComponent);

/**
 * @brief
 *  Render the properties of a SteeringAgent.
 * @param[in,out] ioComponent The component.
 */
OWL_API void renderProps(scene::component::SteeringAgent& ioComponent);

/**
 * @brief
 *  Render a Gui for editing a navigation link: its end point, direction and cost.
 * @param ioComponent The component to edit.
 */
OWL_API void renderProps(scene::component::NavLink& ioComponent);

/**
 * @brief
 *  Render a Gui for editing a sequence player: the `.owlseq` played, the driven camera and the playback options.
 * @param ioComponent The component to edit.
 */
OWL_API void renderProps(scene::component::SequencePlayer& ioComponent);

/**
 * @brief
 *  Render a Gui for editing the component.
 * @param ioComponent The component to edit.
 */
OWL_API void renderProps(scene::component::RenderTarget& ioComponent);

/**
 * @brief
 *  Render a Gui for editing the component.
 * @param ioComponent The component to edit.
 */
OWL_API void renderProps(scene::component::ProceduralSky& ioComponent);

/**
 * @brief
 *  Render a Gui for editing the component.
 * @param ioComponent The component to edit.
 */
OWL_API void renderProps(scene::component::DayNightCycle& ioComponent);

/**
 * @brief
 *  Render a Gui for editing the component.
 * @param ioComponent The component to edit.
 */
OWL_API void renderProps(scene::component::FirstPersonController& ioComponent);

/**
 * @brief
 *  Render the properties of a ship controller.
 * @param ioComponent The component to edit.
 */
OWL_API void renderProps(scene::component::ShipController& ioComponent);

/**
 * @brief
 *  Render a Gui for editing the voxel player (speeds, gravity, collision box).
 * @param ioComponent The component to edit.
 */
OWL_API void renderProps(scene::component::VoxelPlayer& ioComponent);

/**
 * @brief
 *  Render a Gui for editing a reflection probe (volume, parallax, resolution, realtime) with its Bake button.
 * @param ioComponent The component to edit.
 */
OWL_API void renderProps(scene::component::ReflectionProbe& ioComponent);

/**
 * @brief
 *  List of components that have a render function.
 */
using DrawableComponents = std::tuple<
		scene::component::Transform, scene::component::WorldPosition, scene::component::Camera,
		scene::component::SpriteRenderer, scene::component::AnimatedSpriteRenderer, scene::component::CircleRenderer,
		scene::component::MeshRenderer, scene::component::Animator, scene::component::MeshSockets,
		scene::component::SocketAttachment, scene::component::Light, scene::component::Star,
		scene::component::Environment, scene::component::Text, scene::component::Tilemap,
		scene::component::IsometricObject, scene::component::PhysicBody, scene::component::PhysicJoint,
		scene::component::WheeledVehicle, scene::component::CharacterController, scene::component::Fluid,
		scene::component::PhysicsRegion, scene::component::Subspace, scene::component::Frame, scene::component::Decal,
		scene::component::AssemblyDrawing, scene::component::AeroSurface, scene::component::ThermalPart,
		scene::component::PartLook, scene::component::PlasmaGlow, scene::component::Volume, scene::component::Player,
		scene::component::Trigger, scene::component::RaycastDoor, scene::component::RaycastPushWall,
		scene::component::EntityLink, scene::component::BackgroundTexture, scene::component::Visibility,
		scene::component::SoundSource, scene::component::SoundListener, scene::component::ReverbZone,
		scene::component::AdaptiveMusic, scene::component::LuaScript, scene::component::PrefabLink,
		scene::component::RendererTag, scene::component::VoxelWorld, scene::component::FlyCamera,
		scene::component::LightFlicker, scene::component::ParticleEmitter, scene::component::Trail,
		scene::component::Polyline, scene::component::Planet, scene::component::PlanetRiver,
		scene::component::DebrisField, scene::component::StreamingSource, scene::component::Oscillator,
		scene::component::Patrol, scene::component::Spline, scene::component::SplineFollower,
		scene::component::WalkArea, scene::component::WalkAgent, scene::component::WalkBehind,
		scene::component::NavMeshVolume, scene::component::NavAgent, scene::component::NavObstacle,
		scene::component::NavLink, scene::component::BehaviourTreeAgent, scene::component::SteeringAgent,
		scene::component::SequencePlayer, scene::component::Drift, scene::component::GravitySource,
		scene::component::Orbit, scene::component::Spin, scene::component::Atmosphere, scene::component::SimulationLod,
		scene::component::FollowTarget, scene::component::RenderTarget, scene::component::ProceduralSky,
		scene::component::DayNightCycle, scene::component::ReflectionProbe, scene::component::FirstPersonController,
		scene::component::ShipController, scene::component::Replicated, scene::component::Persistent,
		scene::component::VoxelPlayer, scene::component::HudMarker, scene::component::Canvas, scene::component::UiRect,
		scene::component::UiText, scene::component::UiImage, scene::component::UiPanel, scene::component::UiButton,
		scene::component::UiSlider, scene::component::UiCheckbox, scene::component::UiDropdown,
		scene::component::UiProgressBar, scene::component::UiWindow, scene::component::UiLayout,
		scene::component::UiTooltip, scene::component::UiToolCursor, scene::component::UiFocus,
		scene::component::UiScrollView, scene::component::UiList, scene::component::UiTable, scene::component::UiTree,
		scene::component::UiDragDrop, scene::component::UiPlot, scene::component::UiLine>;


}// namespace owl::gui::component
