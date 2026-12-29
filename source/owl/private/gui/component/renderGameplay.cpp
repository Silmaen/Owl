/**
 * @file renderGameplay.cpp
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
#include "scene/TilemapAsset.h"
#include "scene/Tileset.h"
#include "scene/ai/BehaviourTreeInstance.h"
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

void renderProps(Player& ioComponent) {
	prop::Checkbox("Primary", &ioComponent.primary);
	fieldTooltip("Mark this entity as the primary player. Only one primary player per scene.");
	prop::DragFloat("Linear Impulse", &ioComponent.player.linearImpulse, 0.025f, 0.0f, 10.0f);
	fieldTooltip("Horizontal impulse magnitude applied when moving left/right.");
	prop::DragFloat("Jump Impulse", &ioComponent.player.jumpImpulse, 0.025f, 0.0f, 10.0f);
	fieldTooltip("Vertical impulse magnitude applied on jump.");
	prop::Checkbox("Can jump", &ioComponent.player.canJump);
	fieldTooltip("Whether the player is allowed to jump. Toggle off for floating/swimming characters.");
}

void renderProps(Trigger& ioComponent) {
	// Tooltip explanations for each trigger type.
	constexpr auto triggerDescription = [](const SceneTrigger::TriggerType iType) -> const char* {
		switch (iType) {
			case SceneTrigger::TriggerType::Victory:
				return "Victory: player winning this level. Loads the victory scene or built-in screen.";
			case SceneTrigger::TriggerType::Death:
				return "Death: player losing this level. Loads the game-over scene or built-in screen.";
			case SceneTrigger::TriggerType::Target:
				return "Target: passive spawn/teleport destination marker. Does nothing on its own.";
			case SceneTrigger::TriggerType::Teleport:
				return "Teleport: load another scene when the player overlaps. Optional target entity name "
					   "determines spawn position.";
			case SceneTrigger::TriggerType::Timer:
				return "Timer: fires a Lua callback at a fixed interval. One-shot or repeating.";
			case SceneTrigger::TriggerType::Interaction:
				return "Interaction: fires a Lua callback when the player is within range and presses E.";
			case SceneTrigger::TriggerType::LuaCallback:
				return "LuaCallback: fires a generic Lua callback when the player overlaps.";
		}
		return "";
	};
	// the type.
	const std::string currentName{magic_enum::enum_name(ioComponent.trigger.type)};
	if (prop::BeginCombo("Type", currentName.c_str())) {
		for (const auto& name: magic_enum::enum_names<SceneTrigger::TriggerType>()) {
			const std::string sName{name};
			const auto type = magic_enum::enum_cast<SceneTrigger::TriggerType>(sName).value_or(
					SceneTrigger::TriggerType::Victory);
			if (ImGui::Selectable(sName.c_str(), currentName == sName))
				ioComponent.trigger.type = type;
			if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal | ImGuiHoveredFlags_NoSharedDelay))

				ImGui::SetTooltip("%s", triggerDescription(type));
		}

		ImGui::EndCombo();
	}
	if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal | ImGuiHoveredFlags_NoSharedDelay))

		ImGui::SetTooltip("%s", triggerDescription(ioComponent.trigger.type));
	if (ioComponent.trigger.type == SceneTrigger::TriggerType::Victory ||
		ioComponent.trigger.type == SceneTrigger::TriggerType::Death) {
		prop::InputText("Scene", &ioComponent.trigger.levelName);

		fieldTooltip("Path to the scene to load (e.g. scenes/victory.owl). Leave empty to use the built-in screen.");
		if (ioComponent.trigger.levelName.empty())

			ImGui::TextDisabled("Empty = built-in screen");
	}
	if (ioComponent.trigger.type == SceneTrigger::TriggerType::Teleport) {
		prop::InputText("Level Name", &ioComponent.trigger.levelName);

		fieldTooltip("Destination scene path (e.g. scenes/level2.owl).");

		prop::InputText("Target Name", &ioComponent.trigger.targetName);

		fieldTooltip("Name of the entity (Target trigger) that marks where the player appears in the new scene.");
	}
	if (ioComponent.trigger.type == SceneTrigger::TriggerType::Timer) {
		prop::DragFloat("Duration (s)", &ioComponent.trigger.timerDuration, 0.1f, 0.01f, 3600.0f);

		fieldTooltip("Time in seconds before the callback fires.");

		prop::Checkbox("Repeating", &ioComponent.trigger.timerRepeating);

		fieldTooltip("If checked, the timer restarts after each fire. Otherwise it fires once.");

		handlerRow("Callback", ioComponent.trigger.callbackName, "on_timer",
				   "Lua function name to call. Defaults to on_timer if empty.");
	}
	if (ioComponent.trigger.type == SceneTrigger::TriggerType::Interaction) {
		prop::DragFloat("Interaction Range", &ioComponent.trigger.interactionRange, 0.05f, 0.1f, 20.0f);

		fieldTooltip("Distance within which the player can press E to interact.");

		handlerRow("Callback", ioComponent.trigger.callbackName, "on_interact",
				   "Lua function name to call. Defaults to on_interact if empty.");
	}
	if (ioComponent.trigger.type == SceneTrigger::TriggerType::LuaCallback) {
		handlerRow("Callback", ioComponent.trigger.callbackName, "on_triggered",
				   "Lua function name to call when the player overlaps. Defaults to on_triggered if empty.");
	}
	// Info: all overlap triggers also fire on_trigger_enter / on_trigger_exit.
	if (ioComponent.trigger.type != SceneTrigger::TriggerType::Victory &&
		ioComponent.trigger.type != SceneTrigger::TriggerType::Death &&
		ioComponent.trigger.type != SceneTrigger::TriggerType::Target) {
		ImGui::TextDisabled("Also fires: on_trigger_enter / on_trigger_exit");
	}
}

void renderProps(EntityLink& ioComponent) {
	auto target = static_cast<uint64_t>(ioComponent.linkedEntityId);
	prop::row("Linked Entity", [&](const char*) -> bool {
		if (!scriptEntityPicker(target, ImGui::GetContentRegionAvail().x))
			return false;
		ioComponent.linkedEntityId = core::UUID{target};
		ioComponent.linkedEntity = {};
		ioComponent.linkedEntityName.clear();
		if (const Scene* scene = inspectedScene(); scene != nullptr && target != 0)
			if (const Entity found = scene->findEntityByUUID(core::UUID{target}); found)
				ioComponent.linkedEntityName = found.getName();
		return true;
	});
	fieldTooltip("Entity this one follows. The link keeps the entity through a rename; a deleted target leaves it "
				 "unbound.");
}

void renderProps(FlyCamera& ioComponent) {
	prop::DragFloat("Move Speed", &ioComponent.moveSpeed, 0.1f, 0.1f, 200.f, "%.2f");
	fieldTooltip("Translation speed in world units per second (WASD move, Space/E up, Left-Shift/Q down).");
	prop::DragFloat("Look Speed", &ioComponent.lookSpeed, 0.05f, 0.05f, 10.f, "%.2f");
	fieldTooltip("Rotation speed in radians per second for the arrow-key look controls.");
}

void renderProps(LightFlicker& ioComponent) {
	prop::Checkbox("Enabled", &ioComponent.enabled);
	fieldTooltip("Switch the flicker off to keep the light at its authored values.");
	enumCombo("Style", ioComponent.style);
	fieldTooltip("Fire: layered noise. Candle: a wavering drawn from the seed. Pulse: two sines of unrelated rates.");
	prop::DragFloat("Amplitude", &ioComponent.amplitude, 0.005f, 0.f, 1.f, "%.3f");
	fieldTooltip("Largest relative swing of the intensity: 0.28 goes from 72 % to 128 % of the authored value.");
	prop::DragFloat("Speed", &ioComponent.speed, 0.01f, 0.01f, 20.f, "%.2f");
	fieldTooltip("Time scale of the flicker.");
	prop::DragFloat("Seed", &ioComponent.seed, 0.5f, -100000.f, 100000.f, "%.1f");
	fieldTooltip("Offset in the noise: lights with different seeds never flicker together.");
	prop::DragFloat3("Color Shift", &ioComponent.colorShift.x(), 0.005f, -1.f, 1.f, "%.3f");
	fieldTooltip("Added to the colour at the brightest moment and taken off at the dimmest. It tints the sprite of an "
				 "entity without a light.");
	prop::DragFloat3("Position Jitter", &ioComponent.positionJitter.x(), 0.001f, 0.f, 10.f, "%.4f");
	fieldTooltip("Largest displacement of the position along each axis, in world units.");
	prop::DragFloat("Dip Rate", &ioComponent.dipRate, 0.01f, 0.f, 10.f, "%.2f");
	fieldTooltip("Dips per second, when a draught bends the flame; 0 for none.");
	prop::DragFloat("Dip Depth", &ioComponent.dipDepth, 0.01f, 0.f, 1.f, "%.2f");
	fieldTooltip("Share of the intensity a full dip takes off.");
	auto follow = static_cast<uint64_t>(ioComponent.follow);
	prop::row("Follow", [&](const char*) -> bool {
		if (scriptEntityPicker(follow, ImGui::GetContentRegionAvail().x)) {
			ioComponent.follow = core::UUID{follow};
			return true;
		}
		return false;
	});
	fieldTooltip("Entity whose flicker this one follows: its scale breathes with the intensity of that entity.");
	prop::DragFloat3("Scale Response", &ioComponent.scaleResponse.x(), 0.005f, -2.f, 2.f, "%.3f");
	fieldTooltip("Relative change of the scale along each axis for a relative change of 1 of the followed intensity.");
}

void renderProps(Oscillator& ioComponent) {
	prop::Checkbox("Enabled", &ioComponent.enabled);
	fieldTooltip("Switch the movement off to keep the entity at its rest position.");
	prop::DragFloat3("Offset", &ioComponent.offset.x(), 0.05f, -1000.f, 1000.f, "%.2f");
	fieldTooltip("Farthest displacement from the rest position, in world units; the viewport draws the range.");
	prop::DragFloat("Period", &ioComponent.period, 0.05f, 0.05f, 600.f, "%.2f s");
	fieldTooltip("Duration of a round trip.");
	prop::DragFloat("Phase", &ioComponent.phase, 0.005f, 0.f, 1.f, "%.3f");
	fieldTooltip("Share of the cycle already done when Play starts.");
	enumCombo("Easing", ioComponent.easing);
	fieldTooltip("Linear: constant speed. Smooth: slowing down towards each end.");
	ImGui::TextDisabled("A body moves through the physics step: a kinematic body carries what stands on it.");
}

void renderProps(Replicated& ioComponent) {
	enumCombo("Authority", ioComponent.authority);
	fieldTooltip("Server: the server simulates the entity and sends it. Owner: its owner simulates it and the server "
				 "passes it on.");
	std::ignore = resetUint("Owner", ioComponent.owner, 0, 0.1f, 0, 255);
	fieldTooltip("Player owning the entity when the match starts, 0 for the host; scripts change it with "
				 "net.set_owner.");
	prop::Checkbox("Transform", &ioComponent.transform);
	fieldTooltip("Send the position, rotation and scale.");
	prop::Checkbox("Interpolate", &ioComponent.interpolate);
	fieldTooltip("Show the received transforms smoothly, a little in the past; off shows them as they arrive.");
	prop::Checkbox("Predict", &ioComponent.predict);
	fieldTooltip("Its owner simulates it at once and only corrects it when the server disagrees.");
	prop::DragFloat("Relevance", &ioComponent.relevance, 0.1f, 0.f, 100000.f, "%.1f");
	fieldTooltip("Distance within which a client receives the entity, from the entities it owns; 0 for everywhere.");
	prop::DragFloat("Priority", &ioComponent.priority, 0.01f, 0.f, 100.f, "%.2f");
	fieldTooltip("Share of the snapshot budget: twice the priority, sent twice as often when the budget is short.");
	prop::DragFloat("Hit Radius", &ioComponent.hitRadius, 0.01f, 0.f, 1000.f, "%.2f");
	fieldTooltip("Radius of the hit sphere rewound to what a shooting player saw (lag compensation); 0 for none.");
	if (!ImGui::TreeNodeEx("Components", ImGuiTreeNodeFlags_SpanAvailWidth))
		return;
	for (const auto& descriptor: scene::ComponentRegistry::getAll()) {
		if (!descriptor.optional || descriptor.key == Replicated::key() ||
			descriptor.key == scene::component::UnknownComponents::key())
			continue;
		const auto found = std::ranges::find(ioComponent.components, descriptor.key);
		bool sent = found != ioComponent.components.end();
		if (!ImGui::Checkbox(descriptor.name.c_str(), &sent))
			continue;
		if (sent)
			ioComponent.components.push_back(descriptor.key);
		else
			ioComponent.components.erase(found);
	}
	ImGui::TreePop();
}

void renderProps(Persistent& ioComponent) {
	prop::Checkbox("Enabled", &ioComponent.enabled);
	fieldTooltip("Carry the entity and its children to the next level, with their components and their place; an "
				 "entity of the same UUID there is replaced by it. Saves keep it like the rest of the level.");
	ImGui::TextDisabled("Velocities and script locals start again in the next level.");
}

void renderProps(Patrol& ioComponent) {
	prop::Checkbox("Enabled", &ioComponent.enabled);
	fieldTooltip("Switch the patrol off to keep the entity where it is.");
	enumCombo("Mode", ioComponent.mode);
	fieldTooltip("At the last waypoint: Loop goes back to the first, PingPong walks the route in reverse.");
	prop::DragFloat("Speed", &ioComponent.speed, 0.05f, 0.f, 100.f, "%.2f");
	fieldTooltip("Walking speed, in world units per second.");
	prop::DragFloat("Wait Time", &ioComponent.waitTime, 0.05f, 0.f, 600.f, "%.2f s");
	fieldTooltip("Seconds spent at each waypoint.");
	prop::DragFloat("Wander Radius", &ioComponent.wanderRadius, 0.05f, 0.f, 1000.f, "%.2f");
	fieldTooltip("Without waypoints: radius of the random wander around the rest position; 0 for none.");
	prop::DragFloat("Seed", &ioComponent.seed, 0.5f, -100000.f, 100000.f, "%.1f");
	fieldTooltip("Seed of the random wander.");
	prop::Checkbox("Face Direction", &ioComponent.faceDirection);
	fieldTooltip("Mirror the sprite (scale x) towards the direction it walks.");
	prop::DragFloat("Hop Height", &ioComponent.hopHeight, 0.005f, 0.f, 10.f, "%.3f");
	fieldTooltip("Height of the hop while walking; 0 for none.");
	prop::DragFloat("Hop Rate", &ioComponent.hopRate, 0.1f, 0.f, 100.f, "%.1f");
	fieldTooltip("Rate of the hop, in radians per second.");
	if (!widgets::subHeader("Waypoints", true))
		return;
	std::optional<std::size_t> removed;
	for (std::size_t index = 0; index < ioComponent.waypoints.size(); ++index) {
		ImGui::PushID(static_cast<int>(index));
		const float side = ImGui::GetFrameHeight();
		ImGui::SetNextItemWidth(
				std::max(side, ImGui::GetContentRegionAvail().x - side - ImGui::GetStyle().ItemSpacing.x));
		ImGui::DragFloat3("##waypoint", &ioComponent.waypoints[index].x(), 0.05f, 0.f, 0.f, "%.2f");
		ImGui::SameLine();
		if (widgets::iconButton("##remove", {.glyph = icon::x, .tooltip = "Remove the waypoint"}))
			removed = index;
		ImGui::PopID();
	}
	if (removed)
		ioComponent.waypoints.erase(ioComponent.waypoints.begin() + static_cast<std::ptrdiff_t>(*removed));
	if (ImGui::Button("Add Waypoint", {-FLT_MIN, 0.f})) {
		const auto last = ioComponent.waypoints.empty() ? math::vec3{0.f, 0.f, 0.f} : ioComponent.waypoints.back();
		ioComponent.waypoints.emplace_back(last.x() + 1.f, last.y(), last.z());
	}
	fieldTooltip("Add a waypoint one unit after the last one; drag its handle in the viewport to place it.");
}

void renderProps(Drift& ioComponent) {
	prop::Checkbox("Enabled", &ioComponent.enabled);
	fieldTooltip("Switch the drift off to keep the entity at its rest position.");
	prop::DragFloat3("Velocity", &ioComponent.velocity.x(), 0.01f, -1000.f, 1000.f, "%.3f");
	fieldTooltip("Drift velocity, in world units per second.");
	prop::DragFloat3("Range", &ioComponent.range.x(), 0.1f, 0.f, 100000.f, "%.1f");
	fieldTooltip(
			"Half extent of the drift along each axis: the entity jumps from +range back to -range; 0 for no wrap.");
	prop::DragFloat("Camera Follow", &ioComponent.cameraFollow, 0.005f, 0.f, 1.f, "%.3f");
	fieldTooltip("Share of the camera movement followed: 0 pins the entity to the world, 1 to the screen (parallax).");
}

void renderProps(GravitySource& ioComponent) {
	constexpr auto typeDescription = [](const GravitySource::Type iType) -> const char* {
		switch (iType) {
			case GravitySource::Type::Uniform:
				return "Uniform: the same pull along Direction everywhere in reach (a gravity zone).";
			case GravitySource::Type::Point:
				return "Point: Strength at Radius toward the entity, falling with the square of the distance, capped "
					   "inside Radius.";
			case GravitySource::Type::Spherical:
				return "Spherical: a planet; as Point outside Radius, less and less toward its centre inside.";
			case GravitySource::Type::Axial:
				return "Axial: a turning habitat; away from the axis along Direction through the entity, Strength at "
					   "Radius from it, growing with the distance.";
		}
		return "";
	};
	const std::string typeName{magic_enum::enum_name(ioComponent.type)};
	if (prop::BeginCombo("Type", typeName.c_str())) {
		for (const auto type: magic_enum::enum_values<GravitySource::Type>()) {
			if (ImGui::Selectable(std::string(magic_enum::enum_name(type)).c_str(), type == ioComponent.type))
				ioComponent.type = type;
			if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal | ImGuiHoveredFlags_NoSharedDelay))
				ImGui::SetTooltip("%s", typeDescription(type));
		}
		ImGui::EndCombo();
	}
	fieldTooltip(typeDescription(ioComponent.type));
	prop::Checkbox("Enabled", &ioComponent.enabled);
	fieldTooltip("Switch the field off to leave the bodies to the other fields.");
	prop::DragFloat("Strength", &ioComponent.strength, 0.05f, -10000.f, 10000.f, "%.2f");
	fieldTooltip("Pull in world units per second squared: everywhere for Uniform, at Radius otherwise (9.81 is the "
				 "gravity at the surface of the Earth); negative pushes away.");
	if (ioComponent.type != GravitySource::Type::Uniform) {
		if (prop::DragFloat("Radius", &ioComponent.radius, 0.05f, GravitySource::minRadius, 1.e9f, "%.2f"))
			ioComponent.radius = std::max(ioComponent.radius, GravitySource::minRadius);
		fieldTooltip(ioComponent.type == GravitySource::Type::Axial
							 ? "Distance from the axis where the pull is Strength: the floor of the ring."
							 : "Distance from the entity where the pull is Strength: the surface of the planet. Bodies "
							   "on rails stop on it.");
	}
	if (ioComponent.type == GravitySource::Type::Uniform || ioComponent.type == GravitySource::Type::Axial) {
		prop::DragFloat3(ioComponent.type == GravitySource::Type::Axial ? "Axis" : "Direction",
						 &ioComponent.direction.x(), 0.01f, -1.f, 1.f, "%.2f");
		fieldTooltip(ioComponent.type == GravitySource::Type::Axial
							 ? "Axis the habitat turns about, in world space; normalised when read."
							 : "Direction of the pull, in world space; normalised when read.");
	}
	if (prop::DragFloat("Range", &ioComponent.range, 0.1f, 0.f, 1.e9f, ioComponent.range > 0.f ? "%.1f" : "infinite"))
		ioComponent.range = std::max(ioComponent.range, 0.f);
	fieldTooltip("Distance beyond which the field pulls nothing; 0 reaches the whole scene.");
}

void renderProps(SimulationLod& ioComponent) {
	prop::Checkbox("Enabled", &ioComponent.enabled);
	fieldTooltip("Off keeps the entity fully simulated wherever the focus is.");
	if (prop::DragFloat("Radius", &ioComponent.radius, 1.f, 0.f, 1.e9f, "%.1f"))
		ioComponent.radius = std::max(ioComponent.radius, 0.f);
	fieldTooltip("Distance to the focus (the streaming sources, else the primary camera) within which the entity is "
				 "fully simulated.");
	if (prop::DragFloat("Hysteresis", &ioComponent.hysteresis, 0.5f, 0.f, 1.e9f, "%.1f"))
		ioComponent.hysteresis = std::max(ioComponent.hysteresis, 0.f);
	fieldTooltip(
			"Extra distance beyond Radius before a demotion, so an entity on the edge does not switch every tick.");
	auto interval = static_cast<int>(ioComponent.coarseInterval);
	if (prop::DragInt("Coarse Interval", &interval, 0.2f, 1, static_cast<int>(SimulationLod::maxCoarseInterval)))
		ioComponent.coarseInterval =
				static_cast<uint32_t>(std::clamp(interval, 1, static_cast<int>(SimulationLod::maxCoarseInterval)));
	fieldTooltip("Ticks between two coarse ticks of the demoted entity: its script gets on_coarse_tick(dt) instead of "
				 "on_update and on_tick.");
	const std::string modelName{magic_enum::enum_name(ioComponent.model)};
	if (prop::BeginCombo("Model", modelName.c_str())) {
		for (const auto model: magic_enum::enum_values<SimulationLod::Model>())
			if (ImGui::Selectable(std::string(magic_enum::enum_name(model)).c_str(), model == ioComponent.model))
				ioComponent.model = model;
		ImGui::EndCombo();
	}
	fieldTooltip("What the physics body does while demoted. Hold: it stays where it was. Rails: it follows its arc "
				 "around the strongest gravity source, on each coarse tick.");
	if (ioComponent.m_demoted)
		ImGui::TextDisabled("Demoted");
}

void renderProps(Orbit& ioComponent) {
	prop::Checkbox("Enabled", &ioComponent.enabled);
	fieldTooltip("Switch the orbit off to leave the entity where it is.");
	auto parent = static_cast<uint64_t>(ioComponent.parent);
	prop::row("Parent", [&](const char*) -> bool {
		if (scriptEntityPicker(parent, ImGui::GetContentRegionAvail().x)) {
			ioComponent.parent = core::UUID{parent};
			return true;
		}
		return false;
	});
	fieldTooltip("Entity orbited: its Gravity Source gives the pull; an orbiting parent moves first.");
	const auto doubleField = [](const char* iLabel, double& ioValue, const double iSpeed, const double iMin,
								const double iMax, const char* iFormat, const char* iTooltip) -> void {
		prop::row(iLabel, [&](const char* iId) -> bool {
			if (!ImGui::DragScalar(iId, ImGuiDataType_Double, &ioValue, static_cast<float>(iSpeed), &iMin, &iMax,
								   iFormat))
				return false;
			ioValue = std::clamp(ioValue, iMin, iMax);
			return true;
		});
		fieldTooltip(iTooltip);
	};
	doubleField("Semi-Major Axis", ioComponent.semiMajorAxis,
				std::max(std::abs(ioComponent.semiMajorAxis) * 0.002, 0.01), -1e15, 1e15, "%.1f",
				"Half the long axis of the orbit, in world units; negative on a hyperbola.");
	doubleField("Eccentricity", ioComponent.eccentricity, 0.001, 0.0, 10.0, "%.4f",
				"0 for a circle, below 1 for an ellipse, above 1 for a hyperbola (the entity does not come back).");
	doubleField("Inclination", ioComponent.inclination, 0.1, 0.0, 180.0, "%.2f deg",
				"Tilt of the orbit over the XZ plane; above 90 the orbit turns backwards.");
	doubleField("Ascending Node", ioComponent.ascendingNode, 0.1, 0.0, 360.0, "%.2f deg",
				"Where the orbit rises through the XZ plane, measured from +X.");
	doubleField("Periapsis Argument", ioComponent.periapsisArgument, 0.1, 0.0, 360.0, "%.2f deg",
				"Where the closest point lies, measured from the ascending node.");
	doubleField("Mean Anomaly", ioComponent.meanAnomaly, 0.1, -360.0, 360.0, "%.2f deg",
				"Where the entity starts on its orbit: 0 at the closest point, 180 at the farthest.");
	if (ioComponent.eccentricity < 1.0 && ioComponent.semiMajorAxis > 0.0)
		ImGui::TextDisabled("Periapsis %.1f, apoapsis %.1f", ioComponent.getElements().getPeriapsis(),
							ioComponent.getElements().getApoapsis());
}

void renderProps(Atmosphere& ioComponent) {
	prop::Checkbox("Enabled", &ioComponent.enabled);
	fieldTooltip("Switch the air off: the bodies fly through it without drag.");
	if (prop::DragFloat("Surface Density", &ioComponent.surfaceDensity, 0.005f, 0.f, 1000.f, "%.3f kg/m3"))
		ioComponent.surfaceDensity = std::max(ioComponent.surfaceDensity, 0.f);
	fieldTooltip("Density of the air at the surface (the radius of the Gravity Source): 1.225 on Earth.");
	if (prop::DragFloat("Scale Height", &ioComponent.scaleHeight, 10.f, Atmosphere::minScaleHeight, 1.e7f, "%.0f m"))
		ioComponent.scaleHeight = std::max(ioComponent.scaleHeight, Atmosphere::minScaleHeight);
	fieldTooltip("Climb over which the density falls by a factor e (2.7): about 8500 m on Earth.");
	if (prop::DragFloat("Height", &ioComponent.height, 100.f, 0.f, 1.e8f, "%.0f m"))
		ioComponent.height = std::max(ioComponent.height, 0.f);
	fieldTooltip("Altitude of the top of the air: above it nothing slows the bodies.");
	ImGui::SeparatorText("Wind");
	prop::DragFloat3("Wind", &ioComponent.wind.x(), 0.1f, -1000.f, 1000.f, "%.1f m/s");
	fieldTooltip("Velocity of the wind at the surface, along the world axes (kept along the ground of a Gravity "
				 "Source): it pushes the bodies with a drag area and the particles with a wind response.");
	prop::DragFloat3("Wind Aloft", &ioComponent.windAloft.x(), 0.1f, -1000.f, 1000.f, "%.1f m/s");
	fieldTooltip("Velocity of the wind at the aloft altitude and above; it changes linearly from the surface.");
	if (prop::DragFloat("Aloft Altitude", &ioComponent.windAloftAltitude, 10.f, 1.f, 1.e7f, "%.0f m"))
		ioComponent.windAloftAltitude = std::max(ioComponent.windAloftAltitude, 1.f);
	fieldTooltip("Altitude where the wind reaches the aloft velocity.");
	if (prop::DragFloat("Gust Strength", &ioComponent.gustStrength, 0.1f, 0.f, 1000.f, "%.1f m/s"))
		ioComponent.gustStrength = std::max(ioComponent.gustStrength, 0.f);
	fieldTooltip("Largest speed the gusts add to the wind; 0 blows steadily.");
	if (prop::DragFloat("Gust Scale", &ioComponent.gustScale, 1.f, 0.01f, 1.e6f, "%.0f m"))
		ioComponent.gustScale = std::max(ioComponent.gustScale, 0.01f);
	fieldTooltip("Size of a gust: the gusts are a noise of that size carried by the wind.");
	if (prop::DragFloat("Temperature", &ioComponent.temperature, 0.5f, 0.f, 5000.f, "%.1f K"))
		ioComponent.temperature = std::max(ioComponent.temperature, 0.f);
	fieldTooltip("Temperature of the air without a profile (288 K on Earth), for its pressure and speed of sound.");
	if (prop::DragFloat("Molar Mass", &ioComponent.molarMass, 0.0001f, 0.0001f, 1.f, "%.4f kg/mol"))
		ioComponent.molarMass = std::max(ioComponent.molarMass, 0.0001f);
	fieldTooltip("Mean molar mass of the gas without a profile: 0.029 for air, 0.044 for carbon dioxide, 0.0023 for a "
				 "hydrogen giant.");
	if (prop::DragFloat("Heat Ratio", &ioComponent.heatRatio, 0.005f, 1.f, 2.f, "%.3f"))
		ioComponent.heatRatio = std::clamp(ioComponent.heatRatio, 1.f, 2.f);
	fieldTooltip("Ratio of the specific heats of the gas (1.4 for air, 1.3 for carbon dioxide): the speed of sound.");
	std::optional<size_t> removed;
	for (size_t index = 0; index < ioComponent.profile.size(); ++index) {
		ImGui::PushID(static_cast<int>(index));
		auto& level = ioComponent.profile[index];
		ImGui::SeparatorText(std::format("Level {}", index + 1).c_str());
		if (prop::DragFloat("Altitude", &level.altitude, 10.f, 0.f, 1.e7f, "%.0f m"))
			level.altitude = std::max(level.altitude, 0.f);
		fieldTooltip("Altitude of the level over the surface; the levels are read in the order of their altitudes.");
		if (prop::DragFloat("Density", &level.density, 0.001f, 0.f, 1000.f, "%.4f kg/m3"))
			level.density = std::max(level.density, 0.f);
		fieldTooltip("Density of the air there; between two levels it is interpolated on a log scale.");
		if (prop::DragFloat("Level Temperature", &level.temperature, 0.5f, 0.f, 5000.f, "%.1f K"))
			level.temperature = std::max(level.temperature, 0.f);
		fieldTooltip("Temperature of the air there, interpolated linearly.");
		if (prop::DragFloat("Level Molar Mass", &level.molarMass, 0.0001f, 0.0001f, 1.f, "%.4f kg/mol"))
			level.molarMass = std::max(level.molarMass, 0.0001f);
		fieldTooltip("Mean molar mass of the gas there, interpolated linearly.");
		if (ImGui::Button("Remove Level"))
			removed = index;
		ImGui::PopID();
	}
	if (removed.has_value())
		ioComponent.profile.erase(ioComponent.profile.begin() + static_cast<std::ptrdiff_t>(*removed));
	if (!std::ranges::is_sorted(ioComponent.profile, {}, &AirLevel::altitude))
		std::ranges::stable_sort(ioComponent.profile, {}, &AirLevel::altitude);
	ImGui::BeginDisabled(ioComponent.profile.size() >= g_atmosphereMaxLevels);
	if (ImGui::Button("Add Profile Level")) {
		AirLevel level;
		if (!ioComponent.profile.empty()) {
			level = ioComponent.profile.back();
			level.altitude += std::max(ioComponent.scaleHeight, 1.f);
			level.density *= 0.37f;
		}
		ioComponent.profile.push_back(level);
	}
	ImGui::EndDisabled();
	fieldTooltip("Measured air by altitude (density, temperature, gas) in place of the exponential: a hot or a cold "
				 "atmosphere, a Mach-dependent drag, air-breathing engines; empty keeps the exponential.");
}

void renderProps(Spin& ioComponent) {
	prop::Checkbox("Enabled", &ioComponent.enabled);
	fieldTooltip("Switch the spin off to leave the rotation of the entity as it is.");
	prop::DragFloat3("Axis", &ioComponent.axis.x(), 0.01f, -1.f, 1.f, "%.2f");
	fieldTooltip("World direction of the pole: the entity's +Y points along it and it turns about it.");
	const auto doubleField = [](const char* iLabel, double& ioValue, const double iSpeed, const double iMin,
								const double iMax, const char* iFormat, const char* iTooltip) -> bool {
		const bool changed = prop::row(iLabel, [&](const char* iId) -> bool {
			if (!ImGui::DragScalar(iId, ImGuiDataType_Double, &ioValue, static_cast<float>(iSpeed), &iMin, &iMax,
								   iFormat))
				return false;
			ioValue = std::clamp(ioValue, iMin, iMax);
			return true;
		});
		fieldTooltip(iTooltip);
		return changed;
	};
	if (doubleField("Period", ioComponent.period, std::max(std::abs(ioComponent.period) * 0.002, 0.1), -1e9, 1e9,
					"%.1f s", "Time of one turn (a day); negative turns the other way.") &&
		std::abs(ioComponent.period) < Spin::minPeriod)
		ioComponent.period = ioComponent.period < 0.0 ? -Spin::minPeriod : Spin::minPeriod;
	doubleField("Angle", ioComponent.angle, 0.1, -360.0, 360.0, "%.2f deg",
				"Where the entity starts its turn; advanced in Play.");
}

void renderProps(FollowTarget& ioComponent) {
	prop::Checkbox("Enabled", &ioComponent.enabled);
	fieldTooltip("Switch the follow off to leave the entity where it is.");
	auto target = static_cast<uint64_t>(ioComponent.target);
	prop::row("Target", [&](const char*) -> bool {
		if (scriptEntityPicker(target, ImGui::GetContentRegionAvail().x)) {
			ioComponent.target = core::UUID{target};
			return true;
		}
		return false;
	});
	fieldTooltip("Entity followed: this one stays at the offset from its world position.");
	prop::DragFloat3("Offset", &ioComponent.offset.x(), 0.1f, -100000.f, 100000.f, "%.2f");
	fieldTooltip("Offset from the target along the world axes, in world units.");
	prop::Checkbox("Follow Yaw", &ioComponent.followYaw);
	fieldTooltip("Turn with the heading of the target (its rotation about Y), pitch and roll kept: a minimap camera "
				 "looking down keeps the player's forward at the top.");
}

void renderProps(FirstPersonController& ioComponent) {
	prop::Checkbox("Enabled", &ioComponent.enabled);
	fieldTooltip("Walk the entity on foot; off leaves it to scripts.");
	prop::DragFloat("Walk Speed", &ioComponent.walkSpeed, 0.05f, 0.f, 50.f, "%.2f");
	prop::DragFloat("Run Speed", &ioComponent.runSpeed, 0.05f, 0.f, 50.f, "%.2f");
	fieldTooltip("Speed while the sprint action is held.");
	prop::DragFloat("Look Speed", &ioComponent.lookSpeed, 0.05f, 0.f, 20.f, "%.2f");
	fieldTooltip("Radians per second of the look action (arrow keys, right stick).");
	prop::DragFloat("Mouse Sensitivity", &ioComponent.mouseSensitivity, 0.0001f, 0.0001f, 0.05f, "%.4f");
	fieldTooltip("Radians per pixel while the cursor is captured.");
	prop::Checkbox("Capture Cursor", &ioComponent.captureCursor);
	fieldTooltip("Clicking the view hides and locks the cursor for mouse look (Esc frees it).");
	prop::DragFloat("Eye Height", &ioComponent.eyeHeight, 0.01f, 0.1f, 10.f, "%.2f");
	fieldTooltip("Height of the eye (the transform of the entity) above the feet.");
	prop::DragFloat("Height", &ioComponent.height, 0.01f, 0.2f, 10.f, "%.2f");
	fieldTooltip("Height of the body box that collides with the meshes.");
	prop::DragFloat("Radius", &ioComponent.radius, 0.01f, 0.05f, 5.f, "%.2f");
	fieldTooltip("Half width of the body box.");
	prop::DragFloat("Step Height", &ioComponent.stepHeight, 0.01f, 0.f, 2.f, "%.2f");
	fieldTooltip("Highest step climbed without jumping: a box lower than this is walked onto.");
	prop::DragFloat("Gravity", &ioComponent.gravity, 0.05f, 0.f, 100.f, "%.2f");
	prop::DragFloat("Jump Speed", &ioComponent.jumpSpeed, 0.05f, 0.f, 50.f, "%.2f");
	fieldTooltip("Upward speed of a jump; 0 for no jump.");
	prop::DragFloat("Reach", &ioComponent.reach, 0.05f, 0.f, 50.f, "%.2f");
	fieldTooltip("Farthest an interaction trigger is used from: aim at it (its box is outlined) and press the interact "
				 "action.");
}

void renderProps(ShipController& ioComponent) {
	prop::Checkbox("Enabled", &ioComponent.enabled);
	fieldTooltip("Fly the entity; off leaves it to scripts.");
	prop::Checkbox("Flight Assist", &ioComponent.flightAssist);
	fieldTooltip("Dampers stop the drift and the spin once the controls are released; the ship_assist action (Z) "
				 "toggles it in Play.");
	prop::Checkbox("Invert Pitch", &ioComponent.invertPitch);
	fieldTooltip("Stick or mouse forward raises the nose instead of lowering it; a game sets it from its settings.");
	prop::DragFloat("Thrust", &ioComponent.thrust, 0.1f, 0.f, 10000.f, "%.1f m/s2");
	fieldTooltip("Acceleration of the main engine along the nose (ship_thrust: W / S, the triggers).");
	prop::DragFloat("Strafe Thrust", &ioComponent.strafeThrust, 0.1f, 0.f, 10000.f, "%.1f m/s2");
	fieldTooltip("Acceleration of the side thrusters (ship_strafe: Q / E, Space / Left-Ctrl, the d-pad).");
	prop::DragFloat("Max Speed", &ioComponent.maxSpeed, 1.f, 0.f, 1.e6f, "%.0f m/s");
	fieldTooltip("Top speed; 0 for none.");
	prop::DragFloat("Turn Rate", &ioComponent.turnRate, 0.01f, 0.f, 20.f, "%.2f rad/s");
	fieldTooltip("Pitch and yaw rate of the look action (arrow keys, right stick) at full deflection.");
	prop::DragFloat("Roll Rate", &ioComponent.rollRate, 0.01f, 0.f, 20.f, "%.2f rad/s");
	fieldTooltip("Roll rate of the ship_roll action (A / D, the bumpers) at full deflection.");
	prop::DragFloat("Mouse Sensitivity", &ioComponent.mouseSensitivity, 0.0001f, 0.0001f, 0.05f, "%.4f");
	fieldTooltip("Radians of pitch and yaw per pixel while the cursor is captured.");
	prop::DragFloat("Angular Response", &ioComponent.angularResponse, 0.05f, 0.f, 100.f, "%.2f /s");
	fieldTooltip("How fast the rotation rate follows the controls: higher is snappier; 0 turns at the commanded rate "
				 "at once and stops on release (no rotational inertia).");
	prop::DragFloat("Assist Damping", &ioComponent.assistDamping, 0.01f, 0.f, 100.f, "%.2f /s");
	fieldTooltip("Strength of the dampers of the flight assist on the velocity no thruster pushes.");
	prop::DragFloat("Level Rate", &ioComponent.levelRate, 0.01f, 0.f, 100.f, "%.2f /s");
	fieldTooltip("With the flight assist, how fast the wings roll back level with the world up once the roll is "
				 "released; 0 keeps the roll.");
	{
		float degrees = math::degrees(ioComponent.maxPitch);
		if (prop::DragFloat("Max Pitch", &degrees, 0.5f, 0.f, 90.f, "%.1f deg"))
			ioComponent.maxPitch = math::radians(std::clamp(degrees, 0.f, 90.f));
	}
	fieldTooltip("Arcade flight above 0: the yaw turns about the world up, as a first-person view does, and the nose "
				 "stays within this angle of the horizon; 0 turns freely about the ship's own axes.");
	prop::DragFloat("Throttle Rate", &ioComponent.throttleRate, 0.01f, 0.f, 100.f, "%.2f /s");
	fieldTooltip("Persistent throttle above 0: ship_thrust (W / S, the triggers) moves the throttle at this rate and "
				 "the ship holds the commanded share of its max speed once released; 0 thrusts only while held.");
	if (ioComponent.throttleRate > 0.f) {
		prop::DragFloat("Min Throttle", &ioComponent.minThrottle, 0.01f, -1.f, 0.f, "%.2f");
		fieldTooltip("Lowest persistent throttle: -1 allows full reverse, 0 none.");
	}
	prop::Checkbox("Capture Cursor", &ioComponent.captureCursor);
	fieldTooltip("Clicking the view hides and locks the cursor for mouse steering or the game's aim (Esc frees it).");
	prop::Checkbox("Mouse Steer", &ioComponent.mouseSteer);
	fieldTooltip("The captured mouse pitches and yaws the ship; off leaves the mouse to the game (an aim circle) and "
				 "only the look action turns the ship.");
}

void renderProps(DayNightCycle& ioComponent) {
	prop::Checkbox("Enabled", &ioComponent.enabled);
	fieldTooltip("Advance the hours in Play; off freezes the time of day, the lighting still follows it.");
	prop::DragFloat("Time Of Day", &ioComponent.timeOfDay, 0.05f, 0.f, 24.f, "%.2f h");
	fieldTooltip("Hour of the day: sunrise at 6, noon at 12, sunset at 18. Play starts at this hour.");
	prop::DragFloat("Day Length", &ioComponent.dayLength, 1.f, 1.f, 86400.f, "%.0f s");
	fieldTooltip("Duration of a whole day, in seconds.");
	prop::DragFloat("Azimuth", &ioComponent.azimuth, 0.5f, -360.f, 360.f, "%.1f deg");
	fieldTooltip("Direction of the sunrise about the vertical axis: 0 towards -Z, 90 towards +X.");
	prop::DragFloat("Max Elevation", &ioComponent.maxElevation, 0.5f, 1.f, 90.f, "%.1f deg");
	fieldTooltip("Height of the sun at noon above the horizon.");
	auto sun = static_cast<uint64_t>(ioComponent.sun);
	prop::row("Sun", [&](const char*) -> bool {
		if (scriptEntityPicker(sun, ImGui::GetContentRegionAvail().x)) {
			ioComponent.sun = core::UUID{sun};
			return true;
		}
		return false;
	});
	fieldTooltip("Directional light turned along the path of the sun by day and of the moon by night.");
	prop::DragFloat("Sun Illuminance", &ioComponent.sunIlluminance, 100.f, 0.f, 200000.f, "%.0f lx");
	fieldTooltip("Illuminance of the sun at its highest; it fades to 0 at the horizon.");
	prop::ColorEdit3("Sun Color", &ioComponent.sunColor.x());
	fieldTooltip("Colour of the sun high in the sky.");
	prop::ColorEdit3("Sunset Color", &ioComponent.sunsetColor.x());
	fieldTooltip("Colour of the sun near the horizon, at dawn and dusk.");
	prop::DragFloat("Moon Illuminance", &ioComponent.moonIlluminance, 10.f, 0.f, 100000.f, "%.0f lx");
	fieldTooltip("Illuminance of the moon at its highest, brighter than nature for a playable night.");
	prop::ColorEdit3("Moon Color", &ioComponent.moonColor.x());
	fieldTooltip("Colour of the moonlight.");
	prop::DragFloat("Night Exposure", &ioComponent.nightExposure, 0.05f, -10.f, 10.f, "%.2f EV");
	fieldTooltip("Exposure added to the cameras at night in Play, as the eye adapts to the dark.");
}

}// namespace owl::gui::component
