/**
 * @file renderNavigation.cpp
 * @author Silmaen
 * @date 06/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "owlpch.h"

#include "renderHelpers.h"

#include "app/Application.h"
#include "app/EngineContext.h"
#include "gui/FontPreviewCache.h"
#include "gui/IconFont.h"
#include "gui/UiLayer.h"
#include "gui/component/render.h"
#include "gui/utils.h"
#include "gui/widgets/AssetField.h"
#include "gui/widgets/Badge.h"
#include "gui/widgets/Combo.h"
#include "gui/widgets/CurveEditor.h"
#include "gui/widgets/GradientEditor.h"
#include "gui/widgets/IconButton.h"
#include "gui/widgets/ImageTile.h"
#include "gui/widgets/PropertyGrid.h"
#include "gui/widgets/SectionHeader.h"
#include "gui/widgets/Toggle.h"
#include "input/ActionMap.h"
#include "renderer/MaterialLibrary.h"
#include "renderer/MeshCache.h"
#include "renderer/Renderer.h"
#include "renderer/RendererParticles.h"
#include "scene/ComponentRegistry.h"
#include "scene/HudTheme.h"
#include "scene/RegistryAccess.h"
#include "scene/TilemapAsset.h"
#include "scene/Tileset.h"
#include "scene/ai/BehaviourTreeInstance.h"
#include "scene/ai/BehaviourTreeLibrary.h"
#include "scene/nav/NavBake.h"
#include "scene/ui/HudLayout.h"
#include "script/ScriptEngine.h"
#include "script/visual/VisualScript.h"
#include "sound/AudioEffects.h"
#include "sound/Bus.h"
#include "sound/SoundCue.h"
#include "sound/SoundHelper.h"
#include "sound/SoundSystem.h"

#include <imgui_internal.h>
#include <imgui_stdlib.h>

#include <algorithm>
#include <array>
#include <bit>
#include <cctype>
#include <cfloat>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <format>
#include <functional>
#include <initializer_list>
#include <numbers>
#include <optional>
#include <ranges>
#include <span>
#include <string>
#include <string_view>
#include <system_error>
#include <type_traits>
#include <unordered_map>
#include <utility>
#include <variant>

using namespace owl::scene;
using namespace owl::scene::component;

namespace owl::gui::component {

using namespace detail;

namespace {
// A square ring of a side around a point.
auto squareRing(const math::vec2& iCenter, const float iHalf) -> std::vector<math::vec2> {
	return {iCenter + math::vec2{-iHalf, -iHalf}, iCenter + math::vec2{iHalf, -iHalf},
			iCenter + math::vec2{iHalf, iHalf}, iCenter + math::vec2{-iHalf, iHalf}};
}

auto ringCenter(const std::vector<math::vec2>& iRing) -> math::vec2 {
	math::vec2 sum{0.f, 0.f};
	for (const auto& point: iRing) sum = sum + point;
	return iRing.empty() ? sum : sum * (1.f / static_cast<float>(iRing.size()));
}

// The vertices of a ring, one row each (its select button, then its X and Y); returns true when one changed.
auto renderWalkRing(std::vector<math::vec2>& ioRing, const core::UUID iOwner, const size_t iPolygon, const size_t iRing)
		-> bool {
	auto& selection = getWalkAreaSelection();
	bool changed = false;
	std::optional<size_t> removed;
	for (size_t index = 0; index < ioRing.size(); ++index) {
		ImGui::PushID(static_cast<int>(index));
		const WalkAreaSelection::Vertex vertex{.polygon = iPolygon, .ring = iRing, .index = index};
		const bool picked = selection.contains(iOwner, vertex);
		changed |= prop::row(std::format("Vertex {}", index).c_str(), [&](const char* iId) -> bool {
			const float side = ImGui::GetFrameHeight() + ImGui::GetStyle().ItemSpacing.x;
			if (widgets::iconButton("##pick", {.glyph = icon::circleDot,
											   .tooltip = "Select the vertex",
											   .description = "Ctrl adds it to the selection; the viewport gizmo "
															  "moves the selected vertices.",
											   .selected = picked}))
				selection.select(iOwner, vertex, ImGui::GetIO().KeyCtrl || ImGui::GetIO().KeyShift);
			ImGui::SameLine();
			std::array values{ioRing[index].x(), ioRing[index].y()};
			const bool edited =
					widgets::vectorField(iId, values, 0.05f, "%.2f", ImGui::GetContentRegionAvail().x - side);
			if (edited)
				ioRing[index] = {values[0], values[1]};
			ImGui::SameLine();
			if (removeButton("Delete the vertex"))
				removed = index;
			return edited;
		});
		ImGui::PopID();
	}
	if (removed && ioRing.size() > 3) {
		eraseAt(ioRing, removed);
		selection.clear();
		changed = true;
	}
	return changed;
}

void renderWalkPolygons(WalkArea& ioComponent, const scene::Entity& iOwner) {
	auto& selection = getWalkAreaSelection();
	const core::UUID owner = iOwner ? iOwner.getUUID() : core::UUID{0};
	selection.clamp(owner, ioComponent);
	std::optional<size_t> removedPolygon;
	for (size_t polygon = 0; polygon < ioComponent.polygons.size(); ++polygon) {
		auto& floor = ioComponent.polygons[polygon];
		ImGui::PushID(static_cast<int>(polygon));
		if (widgets::subHeader(std::format("Floor {}", polygon).c_str(), true)) {
			std::ignore = renderWalkRing(floor.outline, owner, polygon, 0);
			std::optional<size_t> removedHole;
			for (size_t hole = 0; hole < floor.holes.size(); ++hole) {
				ImGui::PushID(static_cast<int>(hole + 1));
				std::ignore = prop::row(std::format("Hole {}", hole).c_str(), [&](const char*) -> bool {
					if (widgets::button("##deleteHole", {.glyph = icon::trash2,
														 .label = "Delete Hole",
														 .tooltip = "Delete the hole",
														 .description = "The floor is walkable there again."}))
						removedHole = hole;
					return false;
				});
				std::ignore = renderWalkRing(floor.holes[hole], owner, polygon, hole + 1);
				ImGui::PopID();
			}
			if (removedHole) {
				eraseAt(floor.holes, removedHole);
				selection.clear();
			}
			std::ignore = prop::row("##floorActions", [&](const char*) -> bool {
				if (widgets::button("##addHole", {.glyph = icon::plus,
												  .label = "Add Hole",
												  .tooltip = "Cut a hole in the floor",
												  .description = "A small square in the middle of the floor; drag its "
																 "vertices in the viewport (Alt + click inside a "
																 "floor adds one there)."}))
					floor.holes.push_back(squareRing(ringCenter(floor.outline), 0.5f));
				ImGui::SameLine();
				if (widgets::button("##deleteFloor", {.glyph = icon::trash2,
													  .label = "Delete Floor",
													  .tooltip = "Delete the floor and its holes"}))
					removedPolygon = polygon;
				return false;
			});
		}
		ImGui::PopID();
	}
	if (removedPolygon) {
		eraseAt(ioComponent.polygons, removedPolygon);
		selection.clear();
	}
	if (widgets::button("##addFloor",
						{
								.glyph = icon::plus,
								.label = "Add Floor",
								.tooltip = "Add a floor",
								.description = "A square of 4 by 4 units; Alt + click outside the floors in "
											   "the viewport adds one there.",
						})) {
		const math::vec2 center = ioComponent.polygons.empty()
										  ? math::vec2{0.f, 0.f}
										  : ringCenter(ioComponent.polygons.back().outline) + math::vec2{5.f, 0.f};
		ioComponent.polygons.push_back({.outline = squareRing(center, 2.f), .holes = {}});
	}
	fieldTooltip("In the viewport: click a vertex, Ctrl+click adds it to the selection, Shift+click on an edge inserts "
				 "a vertex, Alt+click adds a hole inside a floor or a floor outside, Delete removes the selected "
				 "vertices.");
}

auto statusName(const scene::ai::NodeStatus iStatus) -> const char* {
	switch (iStatus) {
		case scene::ai::NodeStatus::Idle:
			return "Idle";
		case scene::ai::NodeStatus::Running:
			return "Running";
		case scene::ai::NodeStatus::Success:
			return "Success";
		case scene::ai::NodeStatus::Failure:
			return "Failure";
	}
	return "";
}

// An editor of a blackboard value of any kind; true when it changed.
auto blackboardValueField(const char* iLabel, scene::ai::BlackboardValue& ioValue) -> bool {
	using scene::ai::BlackboardType;
	switch (scene::ai::getBlackboardType(ioValue)) {
		case BlackboardType::Bool:
			return prop::Checkbox(iLabel, &std::get<bool>(ioValue));
		case BlackboardType::Number:
			{
				auto number = static_cast<float>(std::get<double>(ioValue));
				if (!prop::DragFloat(iLabel, &number, 0.05f, -1e9f, 1e9f, "%.3f"))
					return false;
				ioValue = static_cast<double>(number);
				return true;
			}
		case BlackboardType::String:
			return prop::InputText(iLabel, &std::get<std::string>(ioValue));
		case BlackboardType::Entity:
			{
				auto target = static_cast<uint64_t>(std::get<core::UUID>(ioValue));
				return prop::row(iLabel, [&](const char*) -> bool {
					if (!scriptEntityPicker(target, ImGui::GetContentRegionAvail().x))
						return false;
					ioValue = core::UUID{target};
					return true;
				});
			}
		case BlackboardType::Vector:
			{
				const auto before = std::get<math::vec3>(ioValue);
				drawVec3Control(iLabel, std::get<math::vec3>(ioValue));
				return (std::get<math::vec3>(ioValue) - before).normSq() > 0.f;
			}
	}
	return false;
}

// The Lua functions the leaves of a tree call, each with the script that defines it: the entity's, else the scene's.
void treeFunctionRows(const BehaviourTreeAgent& iComponent, const scene::ai::BehaviourTree& iTree) {
	std::vector<std::string> names;
	for (const auto& node: iTree.nodes)
		if (node.type == "action.lua" || node.type == "condition.lua")
			if (auto name = scene::ai::BehaviourTree::getValue(node, "function");
				!name.empty() && !std::ranges::contains(names, name))
				names.push_back(std::move(name));
	const Scene* scene = inspectedScene();
	if (names.empty() || scene == nullptr)
		return;
	std::string entityScript;
	for (const auto view = scene->view<BehaviourTreeAgent>(); const auto handle: view)
		if (&view.get<BehaviourTreeAgent>(handle) == &iComponent &&
			scene::RegistryAccess::get(*scene).all_of<LuaScript>(handle))
			entityScript = scene::RegistryAccess::get(*scene).get<LuaScript>(handle).scriptPath;
	ImGui::SeparatorText("Lua Functions");
	for (const auto& name: names) {
		ImGui::PushID(name.c_str());
		bool found = false;
		for (const std::string* path:
			 {static_cast<const std::string*>(&entityScript), &scene->getSceneScript().scriptPath}) {
			if (path->empty())
				continue;
			if (const auto* function = findFunction(scriptFunctionsOf(*path), name); function != nullptr) {
				ImGui::TextDisabled("%s: %s, line %u", name.c_str(), path->c_str(), function->line);
				ImGui::SameLine();
				openFunctionButton("##open", *path, function->line);
				found = true;
				break;
			}
		}
		if (!found)
			widgets::notice(
					std::format("Neither the script of this entity nor the scene script defines {}.", name).c_str());
		ImGui::PopID();
	}
}
}// namespace

auto WalkAreaSelection::contains(const core::UUID iEntity, const Vertex& iVertex) const -> bool {
	return entity == iEntity && entity != core::UUID{0} && std::ranges::binary_search(vertices, iVertex);
}

void WalkAreaSelection::select(const core::UUID iEntity, const Vertex& iVertex, const bool iAdd) {
	if (entity != iEntity || !iAdd) {
		entity = iEntity;
		vertices.clear();
	}
	if (const auto found = std::ranges::lower_bound(vertices, iVertex); found != vertices.end() && *found == iVertex) {
		if (iAdd)
			vertices.erase(found);
	} else {
		vertices.insert(found, iVertex);
	}
}

void WalkAreaSelection::clamp(const core::UUID iEntity, const WalkArea& iArea) {
	if (entity != iEntity) {
		clear();
		return;
	}
	std::erase_if(vertices, [&iArea](const Vertex& iVertex) -> bool {
		const auto* ring = iArea.getRing(iVertex.polygon, iVertex.ring);
		return ring == nullptr || iVertex.index >= ring->size();
	});
}

auto getWalkAreaSelection() -> WalkAreaSelection& {
	static WalkAreaSelection s_selection;
	return s_selection;
}

void renderProps(WalkArea& ioComponent, const scene::Entity& iOwner) {
	const WalkArea defaults;
	resetCheckbox("Scale By Depth", ioComponent.depthScale, defaults.depthScale);
	fieldTooltip("Shrink the agents as they walk up the plane (away from the viewer).");
	if (ioComponent.depthScale) {
		resetFloat("Near Height", ioComponent.nearY, defaults.nearY, 0.05f, -1.e4f, 1.e4f, "%.2f");
		fieldTooltip("Height on the plane (y, in the space of the entity) of the near scale.");
		resetFloat("Near Scale", ioComponent.nearScale, defaults.nearScale, 0.01f, 0.01f, 100.f, "%.2f");
		fieldTooltip("Scale of an agent at the near height.");
		resetFloat("Far Height", ioComponent.farY, defaults.farY, 0.05f, -1.e4f, 1.e4f, "%.2f");
		fieldTooltip("Height on the plane of the far scale.");
		resetFloat("Far Scale", ioComponent.farScale, defaults.farScale, 0.01f, 0.01f, 100.f, "%.2f");
		fieldTooltip("Scale of an agent at the far height; the scale goes on linearly beyond both heights.");
	}
	resetCheckbox("Sort By Depth", ioComponent.depthSort, defaults.depthSort);
	fieldTooltip("Set the Z of the agents and of the Walk Behind masks from their height on the plane: what is lower "
				 "on the plane is drawn in front.");
	if (ioComponent.depthSort) {
		resetFloat("Depth Per Unit", ioComponent.depthPerUnit, defaults.depthPerUnit, 0.005f, 0.f, 100.f, "%.3f");
		fieldTooltip("Z gained for each unit walked down the plane, from the near height.");
	}
	const auto& mesh = ioComponent.getMesh();
	ImGui::TextDisabled("%zu triangles, area %.2f", mesh.getTriangles().size(), static_cast<double>(mesh.getArea()));
	if (widgets::subHeader("Floors", true))
		renderWalkPolygons(ioComponent, iOwner);
}

void renderProps(WalkAgent& ioComponent) {
	const WalkAgent defaults;
	auto area = static_cast<uint64_t>(ioComponent.area);
	prop::row("Area", [&](const char*) -> bool {
		if (scriptEntityPicker(area, ImGui::GetContentRegionAvail().x)) {
			ioComponent.area = core::UUID{area};
			return true;
		}
		return false;
	});
	fieldTooltip("Entity holding the Walk Area the agent walks on.");
	resetFloat("Speed", ioComponent.speed, defaults.speed, 0.05f, 0.f, 1000.f, "%.2f");
	fieldTooltip("Walking speed, in world units per second at a scale of 1.");
	resetCheckbox("Scale Speed", ioComponent.scaleSpeed, defaults.scaleSpeed);
	fieldTooltip("Walk slower far away, as the agent is scaled by depth.");
	enumCombo("Facing", ioComponent.facing);
	fieldTooltip("None: never turned. MirrorX: a sprite mirrored while walking left. TurnY: a mesh turned around Y, "
				 "facing the viewer when walking down the plane.");
	prop::InputText("Speed Parameter", &ioComponent.speedParameter);
	fieldTooltip("Float parameter of the Animator (of the entity or of its first child that has one) set to the "
				 "walking speed; empty for none.");
}

void renderProps(WalkBehind& ioComponent) {
	auto area = static_cast<uint64_t>(ioComponent.area);
	prop::row("Area", [&](const char*) -> bool {
		if (scriptEntityPicker(area, ImGui::GetContentRegionAvail().x)) {
			ioComponent.area = core::UUID{area};
			return true;
		}
		return false;
	});
	fieldTooltip("Entity holding the Walk Area whose depth sorts this mask (its Sort By Depth must be on).");
	prop::DragFloat("Baseline", &ioComponent.baseline, 0.05f, -1.e4f, 1.e4f, "%.2f");
	fieldTooltip("Height of the line on the plane of the area: an agent whose feet are above it walks behind the "
				 "mask, one below it in front.");
}

void renderProps(NavMeshVolume& ioComponent, const Entity& iOwner) {
	const NavMeshVolume defaults;
	drawVec3Control("Size", ioComponent.size, defaults.size.x());
	fieldTooltip("Full size of the box whose floors are baked, centred on the entity, on the world axes.");
	enumCombo("Sources", ioComponent.sources);
	fieldTooltip("CollidersAndMeshes: the colliders of the static bodies and the meshes of the entities without a "
				 "body. Colliders or Meshes: only those. Agents and obstacles are never read.");
	auto& settings = ioComponent.settings;
	const nav::NavMeshSettings defaultSettings;
	ImGui::SeparatorText("Agents");
	resetFloat("Height", settings.agentHeight, defaultSettings.agentHeight, 0.01f, 0.01f, 100.f, "%.2f");
	fieldTooltip("Free height an agent needs above the floor: lower ceilings are not walked under.");
	resetFloat("Radius", settings.agentRadius, defaultSettings.agentRadius, 0.01f, 0.f, 20.f, "%.2f");
	fieldTooltip("Radius of the agents: the floor is shrunk by it along the walls and the ledges.");
	resetFloat("Max Climb", settings.maxClimb, defaultSettings.maxClimb, 0.01f, 0.f, 20.f, "%.2f");
	fieldTooltip("Highest step an agent climbs: stairs, kerbs.");
	resetFloat("Max Slope", settings.maxSlope, defaultSettings.maxSlope, 0.5f, 0.f, 89.f, "%.1f");
	fieldTooltip("Steepest walkable slope, in degrees.");
	ImGui::SeparatorText("Voxels");
	resetFloat("Cell Size", settings.cellSize, defaultSettings.cellSize, 0.005f, 0.01f, 10.f, "%.3f");
	fieldTooltip("Width of a voxel: smaller follows the walls closer, but bakes slower.");
	resetFloat("Cell Height", settings.cellHeight, defaultSettings.cellHeight, 0.005f, 0.01f, 10.f, "%.3f");
	fieldTooltip("Height of a voxel: the precision of the floor heights.");
	resetFloat("Min Island", settings.minRegionArea, defaultSettings.minRegionArea, 0.1f, 0.f, 1.e4f, "%.1f");
	fieldTooltip("Smallest island of floor kept, in square units: table tops and crate lids are dropped below it.");
	resetFloat("Edge Error", settings.maxEdgeError, defaultSettings.maxEdgeError, 0.01f, 0.f, 10.f, "%.2f");
	fieldTooltip("Largest distance between a simplified border and the voxels it follows.");
	ImGui::SeparatorText("Mesh");
	if (ioComponent.isBaked())
		ImGui::TextDisabled("%zu triangles, %.1f square units", ioComponent.indices.size() / 3,
							static_cast<double>(ioComponent.getMesh().getArea()));
	else
		ImGui::TextDisabled("Not baked");
	prop::row("Bake", [&](const char* /*iId*/) -> bool {
		if (!ImGui::Button("Bake", {-FLT_MIN, 0.f}) || iOwner.getScene() == nullptr)
			return false;
		return nav::bakeNavMesh(*iOwner.getScene(), iOwner).has_value();
	});
	fieldTooltip("Cut the floors again from the static geometry inside the box, after it moved or changed (also the "
				 "nav.bake command).");
}

void renderProps(NavAgent& ioComponent) {
	const NavAgent defaults;
	auto volume = static_cast<uint64_t>(ioComponent.volume);
	prop::row("Volume", [&](const char*) -> bool {
		if (scriptEntityPicker(volume, ImGui::GetContentRegionAvail().x)) {
			ioComponent.volume = core::UUID{volume};
			return true;
		}
		return false;
	});
	fieldTooltip("Entity holding the Nav Mesh Volume the agent walks on; none: the first volume holding it.");
	resetFloat("Speed", ioComponent.speed, defaults.speed, 0.05f, 0.f, 1000.f, "%.2f");
	fieldTooltip("Highest speed, in world units per second.");
	resetFloat("Acceleration", ioComponent.acceleration, defaults.acceleration, 0.1f, 0.01f, 1000.f, "%.1f");
	fieldTooltip("Largest change of velocity per second: lower turns and stops wider.");
	resetFloat("Radius", ioComponent.radius, defaults.radius, 0.01f, 0.01f, 50.f, "%.2f");
	fieldTooltip("Radius of the actor, kept clear of the other agents and of the obstacles.");
	resetFloat("Stopping Distance", ioComponent.stoppingDistance, defaults.stoppingDistance, 0.01f, 0.f, 50.f, "%.2f");
	fieldTooltip("Distance from the goal at which the agent stops.");
	resetCheckbox("Avoidance", ioComponent.avoidance, defaults.avoidance);
	fieldTooltip("Steer clear of the other agents and of the obstacles; off walks the path straight.");
	resetCheckbox("Turn", ioComponent.turn, defaults.turn);
	fieldTooltip("Turn the entity around Y the way it walks (its front is +Z).");
	prop::InputText("Speed Parameter", &ioComponent.speedParameter);
	fieldTooltip("Float parameter of the Animator (of the entity or of its first child that has one) set to the "
				 "walking speed; empty for none.");
}

void renderProps(NavObstacle& ioComponent) {
	const NavObstacle defaults;
	resetFloat("Radius", ioComponent.radius, defaults.radius, 0.01f, 0.01f, 100.f, "%.2f");
	fieldTooltip("Radius of the vertical cylinder the agents steer around.");
	resetFloat("Height", ioComponent.height, defaults.height, 0.01f, 0.01f, 100.f, "%.2f");
	fieldTooltip("Height of the cylinder, as drawn by the navigation overlay.");
}

void renderProps(NavLink& ioComponent) {
	const NavLink defaults;
	drawVec3Control("End", ioComponent.end);
	fieldTooltip("End point, from the entity origin on the world axes; the start is the entity origin.");
	resetCheckbox("Both Ways", ioComponent.bidirectional, defaults.bidirectional);
	fieldTooltip("Crossed both ways; off: only from the start to the end (a drop).");
	resetFloat("Cost Scale", ioComponent.costScale, defaults.costScale, 0.05f, 1.f, 100.f, "%.2f");
	fieldTooltip("Cost of the crossing per unit of length (walking costs 1): higher makes the agents prefer to walk "
				 "around.");
}

void renderProps(SteeringAgent& ioComponent) {
	const SteeringAgent defaults;
	resetCheckbox("Enabled", ioComponent.enabled, defaults.enabled);
	fieldTooltip("Off leaves the agent where it is (Lua `entity.set_steering_enabled`).");
	enumCombo("Plane", ioComponent.plane);
	fieldTooltip("Plane2D: the (x, y) plane of a 2D scene. Ground: the (x, z) ground of a 3D scene. Space: the three "
				 "axes, for ships, birds and fish.");
	resetFloat("Max Speed", ioComponent.maxSpeed, defaults.maxSpeed, 0.05f, 0.f, 10000.f, "%.2f");
	fieldTooltip("Highest speed, in world units per second.");
	resetFloat("Max Acceleration", ioComponent.maxAcceleration, defaults.maxAcceleration, 0.1f, 0.01f, 100000.f,
			   "%.1f");
	fieldTooltip("Largest change of velocity per second: lower turns wider.");
	resetFloat("Radius", ioComponent.radius, defaults.radius, 0.01f, 0.01f, 1000.f, "%.2f");
	fieldTooltip("Radius of the agent, kept clear of the other agents and of the obstacles.");
	resetCheckbox("Turn", ioComponent.turn, defaults.turn);
	fieldTooltip("Turn the entity the way it moves: its front is +x in 2D, +z on the ground and in space.");

	ImGui::SeparatorText("Target");
	auto target = static_cast<uint64_t>(ioComponent.target);
	prop::row("Target", [&](const char*) -> bool {
		if (scriptEntityPicker(target, ImGui::GetContentRegionAvail().x)) {
			ioComponent.target = core::UUID{target};
			return true;
		}
		return false;
	});
	fieldTooltip("Entity sought, fled, reached, pursued or evaded; none: the target point.");
	drawVec3Control("Target Point", ioComponent.targetPoint);
	fieldTooltip("World point sought, fled or reached when no target entity is set.");
	resetFloat("Slow Radius", ioComponent.slowRadius, defaults.slowRadius, 0.05f, 0.f, 1000.f, "%.2f");
	fieldTooltip("Distance from the target at which Arrive starts to slow down.");
	resetFloat("Panic Distance", ioComponent.panicDistance, defaults.panicDistance, 0.1f, 0.f, 10000.f, "%.1f");
	fieldTooltip("Distance under which Flee and Evade run away; 0: always.");
	resetFloat("Prediction", ioComponent.prediction, defaults.prediction, 0.01f, 0.f, 60.f, "%.2f s");
	fieldTooltip("Longest look ahead of Pursue and Evade, in seconds.");

	ImGui::SeparatorText("Behaviours");
	auto& weights = ioComponent.weights;
	const auto& base = defaults.weights;
	const auto weight = [](const char* iLabel, float& ioValue, const float iDefault, const char* iTooltip) -> void {
		resetFloat(iLabel, ioValue, iDefault, 0.01f, 0.f, 100.f, "%.2f");
		fieldTooltip(iTooltip);
	};
	weight("Seek", weights.seek, base.seek, "Go straight to the target. 0 leaves the behaviour out.");
	weight("Flee", weights.flee, base.flee, "Run away from the target while it is closer than the panic distance.");
	weight("Arrive", weights.arrive, base.arrive, "Go to the target and stop on it.");
	weight("Pursue", weights.pursue, base.pursue, "Chase the point the target will reach.");
	weight("Evade", weights.evade, base.evade, "Run away from the point the target will reach.");
	weight("Wander", weights.wander, base.wander, "Stroll at random.");
	weight("Separation", weights.separation, base.separation, "Keep away from the members of the flock.");
	weight("Alignment", weights.alignment, base.alignment, "Head the way the members of the flock head.");
	weight("Cohesion", weights.cohesion, base.cohesion, "Stay with the members of the flock.");
	weight("Avoidance", weights.avoidance, base.avoidance,
		   "Steer around the other steering agents and the Nav Obstacles in the way.");
	weight("Formation", weights.formation, base.formation, "Hold the slot of the formation around the leader.");

	ImGui::SeparatorText("Wander");
	resetFloat("Wander Radius", ioComponent.wanderSettings.radius, defaults.wanderSettings.radius, 0.01f, 0.f, 100.f,
			   "%.2f");
	fieldTooltip("Radius of the circle (a sphere in space) the wander point moves on.");
	resetFloat("Wander Distance", ioComponent.wanderSettings.distance, defaults.wanderSettings.distance, 0.01f, 0.f,
			   100.f, "%.2f");
	fieldTooltip("Distance of the circle ahead of the agent: longer walks straighter.");
	resetFloat("Wander Jitter", ioComponent.wanderSettings.jitter, defaults.wanderSettings.jitter, 0.01f, 0.f, 100.f,
			   "%.2f");
	fieldTooltip("Largest turn of the wander point per second, in radians.");

	ImGui::SeparatorText("Flock");
	prop::InputText("Flock", &ioComponent.flock);
	fieldTooltip("Name of the flock: the agents of the same flock flock together.");
	resetFloat("Neighbour Radius", ioComponent.neighbourRadius, defaults.neighbourRadius, 0.05f, 0.f, 1000.f, "%.2f");
	fieldTooltip("Distance under which the members of the flock are neighbours.");
	resetFloat("Separation Distance", ioComponent.separationDistance, defaults.separationDistance, 0.01f, 0.f, 100.f,
			   "%.2f");
	fieldTooltip("Gap between two members under which Separation pushes them apart.");
	resetFloat("Look Ahead", ioComponent.lookAhead, defaults.lookAhead, 0.01f, 0.f, 30.f, "%.2f s");
	fieldTooltip("Time ahead Avoidance looks for a collision, in seconds.");

	ImGui::SeparatorText("Formation");
	auto leader = static_cast<uint64_t>(ioComponent.leader);
	prop::row("Leader", [&](const char*) -> bool {
		if (scriptEntityPicker(leader, ImGui::GetContentRegionAvail().x)) {
			ioComponent.leader = core::UUID{leader};
			return true;
		}
		return false;
	});
	fieldTooltip("Entity leading the formation; none: no formation.");
	drawVec3Control("Slot", ioComponent.slot);
	fieldTooltip("Place of the agent in the formation, in the frame of the leader (its front is +z, +x in 2D).");
}

void renderProps(BehaviourTreeAgent& ioComponent) {
	const BehaviourTreeAgent defaults;
	resetCheckbox("Enabled", ioComponent.enabled, defaults.enabled);
	fieldTooltip("Off stops the tree and its walk (Lua `entity.set_behaviour_tree_enabled`).");
	if (assetPathRow("Tree", ioComponent.tree, "drop a .owlbt", "Open the tree in its editor."))
		ioComponent.tree.clear();
	if (std::filesystem::path dropped; extensionDropTarget({".owlbt"}, dropped))
		ioComponent.tree = dropped.generic_string();
	fieldTooltip("Behaviour tree the entity runs, ticked after the scripts on the fixed tick.");
	shared<const scene::ai::BehaviourTree> tree;
	if (!ioComponent.tree.empty() && app::Application::instanced())
		tree = app::Application::get().getEngineContext().getBehaviourTrees().get(ioComponent.tree);
	if (!ioComponent.tree.empty() && !tree)
		ImGui::TextDisabled("The tree cannot be read.");
	if (tree && !tree->blackboard.empty()) {
		ImGui::SeparatorText("Blackboard");
		for (const auto& key: tree->blackboard) {
			ImGui::PushID(key.name.c_str());
			auto found = std::ranges::find(ioComponent.overrides, key.name, &scene::ai::BlackboardKey::name);
			bool overridden = found != ioComponent.overrides.end() && found->value.index() == key.value.index();
			if (prop::Checkbox(std::format("Set {}", key.name).c_str(), &overridden)) {
				if (overridden && found == ioComponent.overrides.end())
					ioComponent.overrides.push_back({.name = key.name, .value = key.value, .description = {}});
				else if (overridden)
					found->value = key.value;
				else if (found != ioComponent.overrides.end())
					ioComponent.overrides.erase(found);
				found = std::ranges::find(ioComponent.overrides, key.name, &scene::ai::BlackboardKey::name);
			}
			fieldTooltip(key.description.empty() ? "Start this key at the value below instead of the tree's."
												 : key.description.c_str());
			if (overridden && found != ioComponent.overrides.end())
				std::ignore = blackboardValueField(key.name.c_str(), found->value);
			else
				std::ignore = prop::row(key.name.c_str(), [&](const char*) -> bool {
					ImGui::TextDisabled("%s", scene::ai::toText(key.value).c_str());
					return false;
				});
			ImGui::PopID();
		}
	}
	if (tree)
		treeFunctionRows(ioComponent, *tree);
	if (const auto& instance = ioComponent.m_instance; instance) {
		ImGui::SeparatorText("Running");
		std::ignore = prop::row("Status", [&](const char*) -> bool {
			ImGui::TextUnformatted(statusName(instance->getStatus()));
			return false;
		});
		for (const auto& [name, value]: instance->getBlackboard())
			std::ignore = prop::row(name.c_str(), [&](const char*) -> bool {
				ImGui::TextUnformatted(scene::ai::toText(value).c_str());
				return false;
			});
	}
}

}// namespace owl::gui::component
