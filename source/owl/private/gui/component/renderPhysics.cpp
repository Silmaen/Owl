/**
 * @file renderPhysics.cpp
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

namespace {

// The layers a body collides with, one box per layer.
void renderCollisionMask(SceneBody& ioBody) {
	prop::row("Collides With", [&](const char* iId) -> bool {
		bool changed = false;
		for (uint8_t bit = 0; bit < SceneBody::layerCount; ++bit) {
			if (bit > 0)
				ImGui::SameLine(0.f, 2.f);
			bool on = ((ioBody.mask >> bit) & 1u) != 0;
			if (ImGui::Checkbox(std::format("##{}{}", iId, bit).c_str(), &on)) {
				ioBody.mask = static_cast<uint8_t>(on ? ioBody.mask | (1u << bit) : ioBody.mask & ~(1u << bit));
				changed = true;
			}
			if (ImGui::IsItemHovered())
				ImGui::SetTooltip("Layer %u", static_cast<uint32_t>(bit));
		}
		return changed;
	});
}

// The entity a kinematic or static body rides on.
void renderBodyAnchor(SceneBody& ioBody) {
	auto anchor = static_cast<uint64_t>(ioBody.anchor);
	prop::row("Anchor", [&](const char*) -> bool {
		if (scriptEntityPicker(anchor, ImGui::GetContentRegionAvail().x)) {
			ioBody.anchor = core::UUID{anchor};
			return true;
		}
		return false;
	});
	fieldTooltip("Entity this body rides on (a turning planet, a station): each step it moves with that entity, a "
				 "kinematic body at the speed of its point, so what rests on it is carried along; none keeps it "
				 "where it is.");
}

}// namespace

void renderProps(PhysicBody& ioComponent) {
	constexpr auto bodyTypeDesc = [](const SceneBody::BodyType iType) -> const char* {
		switch (iType) {
			case SceneBody::BodyType::Static:
				return "Static: never moves. Participates in collisions but is never simulated.";
			case SceneBody::BodyType::Dynamic:
				return "Dynamic: fully simulated. Affected by gravity, forces, impulses, and collisions.";
			case SceneBody::BodyType::Kinematic:
				return "Kinematic: moved programmatically. Not affected by forces but can push dynamic bodies.";
		}
		return "";
	};
	const std::string currentName{magic_enum::enum_name(ioComponent.body.type)};
	if (prop::BeginCombo("Type", currentName.c_str())) {
		for (const auto& name: magic_enum::enum_names<SceneBody::BodyType>()) {
			const std::string sName{name};
			const auto type = magic_enum::enum_cast<SceneBody::BodyType>(sName).value_or(SceneBody::BodyType::Static);
			if (ImGui::Selectable(sName.c_str(), currentName == sName))
				ioComponent.body.type = type;
			if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal | ImGuiHoveredFlags_NoSharedDelay))
				ImGui::SetTooltip("%s", bodyTypeDesc(type));
		}
		ImGui::EndCombo();
	}
	fieldTooltip(bodyTypeDesc(ioComponent.body.type));
	const std::string dimensionName{magic_enum::enum_name(ioComponent.body.dimension)};
	if (prop::BeginCombo("Dimension", dimensionName.c_str())) {
		for (const auto dimension: magic_enum::enum_values<SceneBody::Dimension>())
			if (ImGui::Selectable(std::string(magic_enum::enum_name(dimension)).c_str(),
								  dimension == ioComponent.body.dimension))
				ioComponent.body.dimension = dimension;
		ImGui::EndCombo();
	}
	fieldTooltip("Plane: a 2D body, moving in the XY plane and turning around Z. Space: a 3D body, free in space. Both "
				 "collide with each other.");
	const std::string shapeName{magic_enum::enum_name(ioComponent.body.shape)};
	if (prop::BeginCombo("Shape", shapeName.c_str())) {
		for (const auto shape: magic_enum::enum_values<SceneBody::Shape>())
			if (ImGui::Selectable(std::string(magic_enum::enum_name(shape)).c_str(), shape == ioComponent.body.shape))
				ioComponent.body.shape = shape;
		ImGui::EndCombo();
	}
	fieldTooltip(
			"Box: Size is its full size (a 2D box is one unit deep). Sphere: Size X is its diameter (a disc in 2D). "
			"Capsule: Size X is its diameter, Size Y its full height along Y. Cylinder: Size X is its diameter, "
			"Size Y its height along Y.");
	prop::Checkbox("Fixed Rotation", &ioComponent.body.fixedRotation);
	fieldTooltip("Lock rotation — the body cannot spin (useful for platformer characters).");
	drawVec3Control("Size", ioComponent.body.colliderSize, 1.0f);
	prop::DragFloat("Density", &ioComponent.body.density, 0.00025f, 0.0f, 10.0f);
	fieldTooltip("Material density. Affects mass proportionally to collider size.");
	prop::DragFloat("Restitution", &ioComponent.body.restitution, 0.00025f, 0.0f, 1.0f);
	fieldTooltip("Bounciness. 0 = no bounce, 1 = perfectly elastic.");
	prop::DragFloat("Friction", &ioComponent.body.friction, 0.00025f, 0.0f, 1.0f);
	fieldTooltip("Surface friction coefficient. 0 = ice, 1 = rubber.");
	prop::Checkbox("Sensor", &ioComponent.body.sensor);
	fieldTooltip("A sensor stops nothing: the bodies entering and leaving it call on_trigger_enter and on_trigger_exit "
				 "on both entities. Rays and shape queries go through it.");
	int layer = ioComponent.body.layer;
	if (prop::DragInt("Layer", &layer, 0.05f, 0, SceneBody::layerCount - 1))
		ioComponent.body.layer = static_cast<uint8_t>(std::clamp(layer, 0, SceneBody::layerCount - 1));
	fieldTooltip("Collision layer of the body, 0 to 7.");
	renderCollisionMask(ioComponent.body);
	fieldTooltip("Layers this body collides with, 0 to 7 from the left: two bodies collide when each one ticks the "
				 "other's layer.");
	prop::DragFloat("Gravity Scale", &ioComponent.body.gravityScale, 0.01f, -10.f, 10.f, "%.2f");
	fieldTooltip("Share of the gravity a dynamic body feels, the world gravity and the gravity sources: 0 for none, "
				 "negative to fall up.");
	prop::Checkbox("Gravity Fields", &ioComponent.body.gravityFields);
	fieldTooltip("Feel the fields of the Gravity Source components; off leaves the body to the world gravity of the "
				 "scene (Scene Settings, Physics).");
	prop::DragFloat("Buoyancy", &ioComponent.body.buoyancy, 0.01f, 0.f, 100.f, "%.2f");
	fieldTooltip("Share of the weight of the fluid it displaces that pushes the body up inside a Fluid: 1 is "
				 "physical, 0 for none. The drag area also slows it in a fluid.");
	if (prop::DragFloat("Drag Area", &ioComponent.body.dragArea, 0.01f, 0.f, 1.e6f, "%.2f m2"))
		ioComponent.body.dragArea = std::max(ioComponent.body.dragArea, 0.f);
	fieldTooltip(
			"Drag coefficient times the area facing the flow (about 0.5 for a sphere of 1 m2): how hard the air of "
			"an Atmosphere slows the body; 0 for none.");
	prop::Checkbox("Part of Parent Body", &ioComponent.body.part);
	fieldTooltip("Merge this collider into the body of the nearest ancestor with a Physical body: one rigid assembly "
				 "whose mass and centre of mass add the parts up. The type, sensor, layers and surface of the part "
				 "are the ones of the assembly; Lua physics.detach breaks it off.");
	if (ioComponent.body.type != SceneBody::BodyType::Dynamic)
		renderBodyAnchor(ioComponent.body);
	else if (ioComponent.body.dimension == SceneBody::Dimension::Space && !ioComponent.body.part) {
		prop::Checkbox("Freeze at Rest", &ioComponent.body.freezeAtRest);
		fieldTooltip("After a second at rest on a turning planet or an anchored body, this body and those joined to it "
					 "leave the solver and ride on that ground, until another body touches them or a script pushes, "
					 "moves or drives them. On a still ground, every body sleeps by itself.");
	}
}

namespace {

void renderAxisMode(const char* iLabel, SceneJoint::AxisMode& ioMode, float& ioLower, float& ioUpper,
					const float iSpeed, const float iBound) {
	ImGui::PushID(iLabel);
	enumCombo(iLabel, ioMode);
	fieldTooltip("Free moves without bound, Limited moves between the two limits and returns to rest by the spring, "
				 "Locked does not move.");
	if (ioMode == SceneJoint::AxisMode::Limited) {
		prop::DragFloat("Lower", &ioLower, iSpeed, -iBound, iBound, "%.3f");
		fieldTooltip("Smallest value of the axis, from the pose the joint starts in (radians for a rotation).");
		prop::DragFloat("Upper", &ioUpper, iSpeed, -iBound, iBound, "%.3f");
		fieldTooltip("Largest value of the axis, from the pose the joint starts in (radians for a rotation).");
	}
	ImGui::PopID();
}

void renderSixDofAxes(SceneJoint& ioJoint) {
	prop::DragFloat("Spring Frequency", &ioJoint.springFrequency, 0.01f, 0.f, 60.f, "%.2f Hz");
	fieldTooltip("Spring that brings the limited axes back to the pose the joint starts in; 0 leaves them loose.");
	prop::DragFloat("Spring Damping", &ioJoint.springDamping, 0.005f, 0.f, 1.f);
	fieldTooltip("Damping ratio of the spring: 0 bounces forever, 1 stops without bouncing.");
	constexpr std::array<const char*, 3> linearNames{"Move X", "Move Y", "Move Z"};
	constexpr std::array<const char*, 3> angularNames{"Turn X", "Turn Y", "Turn Z"};
	for (std::size_t axis = 0; axis < 3; ++axis) {
		renderAxisMode(linearNames[axis], ioJoint.linearMode[axis], ioJoint.linearLower[axis],
					   ioJoint.linearUpper[axis], 0.01f, 1000.f);
	}
	for (std::size_t axis = 0; axis < 3; ++axis) {
		renderAxisMode(angularNames[axis], ioJoint.angularMode[axis], ioJoint.angularLower[axis],
					   ioJoint.angularUpper[axis], 0.01f, std::numbers::pi_v<float>);
	}
}

void renderWheel(WheeledVehicle::Wheel& ioWheel) {
	drawVec3Control("Attachment", ioWheel.attachment, 0.f);
	fieldTooltip("Top of the suspension, in the frame of this entity.");
	prop::DragFloat("Radius", &ioWheel.radius, 0.005f, 0.01f, 100.f, "%.3f");
	fieldTooltip("Radius of the wheel.");
	prop::DragFloat("Width", &ioWheel.width, 0.005f, 0.01f, 100.f, "%.3f");
	fieldTooltip("Width of the wheel.");
	prop::DragFloat("Suspension Length", &ioWheel.suspensionLength, 0.005f, 0.02f, 100.f, "%.3f");
	fieldTooltip("Length of the suspension fully extended, from the attachment point to the wheel centre.");
	prop::DragFloat("Suspension Travel", &ioWheel.suspensionTravel, 0.005f, 0.01f, 100.f, "%.3f");
	fieldTooltip("How far the suspension compresses before it hits its stop.");
	prop::DragFloat("Suspension Frequency", &ioWheel.suspensionFrequency, 0.01f, 0.1f, 60.f, "%.2f Hz");
	fieldTooltip("Frequency of the suspension spring: the higher, the stiffer.");
	prop::DragFloat("Suspension Damping", &ioWheel.suspensionDamping, 0.005f, 0.f, 2.f);
	fieldTooltip("Damping ratio of the suspension spring: 0 bounces forever, 1 stops without bouncing.");
	prop::Checkbox("Steerable", &ioWheel.steerable);
	fieldTooltip("The steering turns this wheel.");
	prop::Checkbox("Driven", &ioWheel.driven);
	fieldTooltip("The engine turns this wheel; landing gear is not driven.");
	prop::Checkbox("Braked", &ioWheel.braked);
	fieldTooltip("The brake slows this wheel.");
	prop::Checkbox("Enabled##wheel", &ioWheel.enabled);
	fieldTooltip("Off: the wheel is retracted or lost with its part, the vehicle rolls on the others (Lua "
				 "physics.set_wheel).");
	if (prop::DragFloat("Friction", &ioWheel.friction, 0.01f, 0.f, 10.f, "%.2f"))
		ioWheel.friction = std::max(ioWheel.friction, 0.f);
	fieldTooltip("Grip of the tyre, multiplying its friction: 1 for a road tyre, less on ice.");
	prop::DragFloat("Brake Share", &ioWheel.brakeShare, 0.01f, 0.f, 1.f, "%.2f");
	fieldTooltip("Share of the brake torque the wheel takes: differential braking (Lua physics.set_wheel brake).");
	prop::DragFloat("Steer Share", &ioWheel.steerShare, 0.01f, -1.f, 1.f, "%.2f");
	fieldTooltip("Share of the steering angle of a steerable wheel, negative to turn the other way (Lua "
				 "physics.set_wheel steer).");
}

}// namespace

void renderProps(Frame& ioComponent) {
	prop::Checkbox("Enabled", &ioComponent.enabled);
	fieldTooltip("Whether the frame is there; off places its entities at the origin of the universe.");
	prop::InputDouble3("Origin", &ioComponent.origin.x());
	fieldTooltip("Position of the origin of the frame in the universe, in metres, in double precision. The entities of "
				 "the frame keep their World Position next to this origin.");
	prop::row("Radius", [&](const char* iId) -> bool {
		return ImGui::InputScalar(iId, ImGuiDataType_Double, &ioComponent.radius, nullptr, nullptr, "%.6g");
	});
	ioComponent.radius = std::max(ioComponent.radius, 0.0);
	fieldTooltip("Size of the frame, a star system's radius, in metres.");
}

void renderProps(Subspace& ioComponent) {
	auto id = static_cast<int>(ioComponent.id);
	if (prop::DragInt("Subspace", &id, 1.f, 0, static_cast<int>(Subspace::maxId), id > 0 ? "%d" : "base"))
		ioComponent.id = static_cast<uint32_t>(std::clamp(id, 0, static_cast<int>(Subspace::maxId)));
	fieldTooltip(
			"Part of the world with a simulation clock of its own: its rate is set in the Scene Settings, and in a "
			"lockstep session each subspace has its own inputs. 0 is the base subspace, at the pace of the scene.");
	auto player = ioComponent.player == Subspace::noPlayer ? -1 : static_cast<int>(ioComponent.player);
	if (prop::DragInt("Follows Player", &player, 1.f, -1, 1 << 20, player >= 0 ? "%d" : "none"))
		ioComponent.player = player < 0 ? Subspace::noPlayer : static_cast<uint32_t>(player);
	fieldTooltip("Player this entity travels with when that player moves to another subspace in a network session; "
				 "none for an entity that stays where it is.");
}

void renderProps(PhysicsRegion& ioComponent) {
	auto region = static_cast<int>(ioComponent.region);
	if (prop::DragInt("Region", &region, 1.f, 0, static_cast<int>(PhysicsRegion::maxAuthoredRegion),
					  region > 0 ? "%d" : "auto"))
		ioComponent.region =
				static_cast<uint32_t>(std::clamp(region, 0, static_cast<int>(PhysicsRegion::maxAuthoredRegion)));
	fieldTooltip("Bodies with the same region share one physics world and one origin, whatever their distance from the "
				 "scene origin; 0 lets the distance decide (Region Radius of the Scene Settings).");
}

void renderProps(Fluid& ioComponent) {
	prop::Checkbox("Enabled", &ioComponent.enabled);
	fieldTooltip("Whether the fluid is there.");
	const std::string shapeName{magic_enum::enum_name(ioComponent.shape)};
	if (prop::BeginCombo("Shape", shapeName.c_str())) {
		for (const auto shape: magic_enum::enum_values<Fluid::Shape>())
			if (ImGui::Selectable(std::string(magic_enum::enum_name(shape)).c_str(), shape == ioComponent.shape))
				ioComponent.shape = shape;
		ImGui::EndCombo();
	}
	fieldTooltip("Box: a pond or a pool, its surface the top face. Sphere: the ocean of a planet, its surface the "
				 "sphere.");
	prop::DragFloat("Density", &ioComponent.density, 1.f, 0.f, 1.e6f, "%.0f kg/m3");
	fieldTooltip("Density of the liquid: 1000 for fresh water. It sets the push on a body with a buoyancy.");
	if (ioComponent.shape == Fluid::Shape::Box) {
		drawVec3Control("Size", ioComponent.size, 0.f);
		fieldTooltip("Size of the box along X, Y and Z of the entity, before its scale.");
	} else {
		prop::DragFloat("Radius", &ioComponent.radius, 1.f, 0.f, 1.e9f, ioComponent.radius > 0.f ? "%.1f m" : "planet");
		fieldTooltip("Radius of the sea; 0 takes the radius of the Gravity Source of the entity.");
	}
}

void renderProps(CharacterController& ioComponent) {
	prop::Checkbox("Enabled", &ioComponent.enabled);
	fieldTooltip("Walk the entity on the colliders; off leaves it where it is.");
	prop::DragFloat("Radius", &ioComponent.radius, 0.01f, 0.05f, 50.f, "%.2f");
	fieldTooltip("Radius of the capsule.");
	prop::DragFloat("Height", &ioComponent.height, 0.01f, 0.1f, 100.f, "%.2f");
	fieldTooltip("Total height of the capsule; the entity position is its centre.");
	prop::DragFloat("Max Slope", &ioComponent.maxSlope, 0.5f, 0.f, 89.f, "%.1f deg");
	fieldTooltip("Steepest slope the character stands on; steeper ones make it slide.");
	prop::DragFloat("Step Height", &ioComponent.stepHeight, 0.01f, 0.f, 10.f, "%.2f");
	fieldTooltip("Highest step climbed without jumping; 0 for none.");
	prop::DragFloat("Walk Speed", &ioComponent.walkSpeed, 0.05f, 0.f, 1000.f, "%.2f");
	fieldTooltip("Walking speed at full input (Lua entity.set_character_input).");
	prop::DragFloat("Jump Speed", &ioComponent.jumpSpeed, 0.05f, 0.f, 1000.f, "%.2f");
	fieldTooltip("Upward speed of a jump; 0 for no jump.");
	prop::DragFloat("Mass", &ioComponent.mass, 1.f, 0.1f, 1.e6f, "%.1f kg");
	fieldTooltip("What the character pushes on the dynamic bodies it stands on.");
	prop::DragFloat("Gravity Scale", &ioComponent.gravityScale, 0.01f, 0.f, 100.f, "%.2f");
	fieldTooltip("Share of the gravity (the world one plus the fields) the character feels; its up is opposite to it.");
	prop::Checkbox("Free Float", &ioComponent.freeFloat);
	fieldTooltip("Float instead of walking (an EVA): the velocity carries on, changed by the gravity, the jetpack "
				 "thrust and the impulses of Lua physics.set_character_thrust and add_character_impulse; the up stays "
				 "as it is.");
}

void renderProps(WheeledVehicle& ioComponent) {
	drawVec3Control("Up", ioComponent.up, 0.f);
	fieldTooltip("Up of the vehicle in the frame of this entity: the suspensions push along it, away from the ground.");
	drawVec3Control("Forward", ioComponent.forward, 0.f);
	fieldTooltip("Forward of the vehicle in the frame of this entity.");
	prop::DragFloat("Engine Torque", &ioComponent.engineTorque, 1.f, 0.f, 1.e6f, "%.0f N.m");
	fieldTooltip("Largest torque of the engine; the gearbox multiplies it for the driven wheels.");
	prop::DragFloat("Brake Torque", &ioComponent.brakeTorque, 1.f, 0.f, 1.e6f, "%.0f N.m");
	fieldTooltip("Largest braking torque of each braked wheel.");
	prop::DragFloat("Max Steer Angle", &ioComponent.maxSteerAngle, 0.1f, 0.f, 89.f, "%.1f deg");
	fieldTooltip("Largest steering angle of the steerable wheels.");
	prop::DragFloat("Throttle", &ioComponent.throttle, 0.01f, -1.f, 1.f, "%.2f");
	fieldTooltip("Pedal in Play: -1 reverse to 1 forward; Lua physics.set_vehicle_input sets it.");
	prop::DragFloat("Steering", &ioComponent.steering, 0.01f, -1.f, 1.f, "%.2f");
	fieldTooltip("Steering in Play: -1 left to 1 right.");
	prop::DragFloat("Brake", &ioComponent.brake, 0.01f, 0.f, 1.f, "%.2f");
	fieldTooltip("Brake pedal in Play: 0 to 1.");
	if (!widgets::subHeader("Wheels", true))
		return;
	std::optional<std::size_t> removed;
	for (std::size_t index = 0; index < ioComponent.wheels.size(); ++index) {
		ImGui::PushID(static_cast<int>(index));
		if (widgets::subHeader(std::format("Wheel {}", index).c_str(), false)) {
			renderWheel(ioComponent.wheels[index]);
			if (ImGui::Button("Remove Wheel", {-FLT_MIN, 0.f}))
				removed = index;
		}
		ImGui::PopID();
	}
	if (removed)
		ioComponent.wheels.erase(ioComponent.wheels.begin() + static_cast<std::ptrdiff_t>(*removed));
	if (ImGui::Button("Add Wheel", {-FLT_MIN, 0.f})) {
		WheeledVehicle::Wheel wheel;
		if (!ioComponent.wheels.empty())
			wheel = ioComponent.wheels.back();
		wheel.attachment.x() = -wheel.attachment.x();
		ioComponent.wheels.push_back(wheel);
	}
	fieldTooltip("Add a wheel, a mirror of the last one across the middle of the vehicle.");
}

void renderProps(PhysicJoint& ioComponent) {
	auto& joint = ioComponent.joint;
	const std::string typeName{magic_enum::enum_name(joint.type)};
	if (prop::BeginCombo("Type", typeName.c_str())) {
		for (const auto type: magic_enum::enum_values<SceneJoint::Type>())
			if (ImGui::Selectable(std::string(magic_enum::enum_name(type)).c_str(), type == joint.type))
				joint.type = type;
		ImGui::EndCombo();
	}
	fieldTooltip("Fixed: the bodies move as one. Distance: the anchors keep their distance (a rod, or a spring). "
				 "Hinge: the bodies turn around the anchor (around Z in 2D). Slider: they slide along the axis. "
				 "SixDof: each "
				 "translation and rotation is free, limited (and sprung back to rest) or locked.");
	auto connected = static_cast<uint64_t>(joint.connected);
	prop::row("Connected", [&](const char*) -> bool {
		if (scriptEntityPicker(connected, ImGui::GetContentRegionAvail().x)) {
			joint.connected = core::UUID{connected};
			return true;
		}
		return false;
	});
	fieldTooltip("Entity whose Physical body is joined; none joins the body to the world.");
	drawVec3Control("Anchor", joint.anchor, 0.f);
	fieldTooltip("Joint point, in the frame of this entity.");
	prop::DragFloat("Break Force", &joint.breakForce, 1.f, 0.f, 1.e9f, joint.breakForce > 0.f ? "%.1f N" : "never");
	fieldTooltip("Force beyond which the joint breaks and both entities get on_joint_break; 0 never breaks.");
	prop::DragFloat("Break Torque", &joint.breakTorque, 1.f, 0.f, 1.e9f,
					joint.breakTorque > 0.f ? "%.1f N.m" : "never");
	fieldTooltip("Torque beyond which the joint breaks; 0 never breaks.");
	if (joint.type == SceneJoint::Type::Distance) {
		drawVec3Control("Connected Anchor", joint.connectedAnchor, 0.f);
		fieldTooltip("Point on the connected body, in its frame (in the world without one).");
		prop::DragFloat("Spring Frequency", &joint.springFrequency, 0.01f, 0.f, 60.f, "%.2f Hz");
		fieldTooltip("0 keeps the distance rigid; above, the joint is a spring of that frequency.");
		prop::DragFloat("Spring Damping", &joint.springDamping, 0.005f, 0.f, 1.f);
		fieldTooltip("Damping ratio of the spring: 0 bounces forever, 1 stops without bouncing.");
	}
	if (joint.type == SceneJoint::Type::Hinge || joint.type == SceneJoint::Type::Slider) {
		drawVec3Control("Axis", joint.axis, 0.f);
		fieldTooltip("Hinge axis or slide direction, in the frame of this entity; a 2D hinge always turns around Z.");
	}
	if (joint.type == SceneJoint::Type::Fixed)
		return;
	if (joint.type == SceneJoint::Type::SixDof) {
		renderSixDofAxes(joint);
		return;
	}
	prop::Checkbox("Limited", &joint.limited);
	fieldTooltip("Bound the motion: angles of a hinge (radians, -pi to pi around the start pose), positions of a "
				 "slider, lengths of a distance joint.");
	if (joint.limited) {
		prop::DragFloat("Lower Limit", &joint.lowerLimit, 0.01f, -1000.f, 1000.f);
		fieldTooltip("Smallest angle, position or length.");
		prop::DragFloat("Upper Limit", &joint.upperLimit, 0.01f, -1000.f, 1000.f);
		fieldTooltip("Largest angle, position or length.");
	}
	if (joint.type == SceneJoint::Type::Distance)
		return;
	prop::Checkbox("Motor", &joint.motor);
	fieldTooltip("Drive the hinge or the slider at Motor Speed; Lua changes it with physics.set_joint_motor.");
	if (joint.motor) {
		const std::string modeName{magic_enum::enum_name(joint.motorMode)};
		if (prop::BeginCombo("Motor Mode", modeName.c_str())) {
			for (const auto mode: magic_enum::enum_values<SceneJoint::MotorMode>())
				if (ImGui::Selectable(std::string(magic_enum::enum_name(mode)).c_str(), mode == joint.motorMode))
					joint.motorMode = mode;
			ImGui::EndCombo();
		}
		fieldTooltip("Velocity: the joint runs at the motor speed. Position: a servo holds it at the target.");
		if (joint.motorMode == SceneJoint::MotorMode::Position) {
			prop::DragFloat("Motor Target", &joint.motorTarget, 0.01f, -1000.f, 1000.f);
			fieldTooltip("Angle (radians) or position the servo holds the joint at; Lua physics.set_joint_target "
						 "moves it.");
			prop::DragFloat("Motor Gain", &joint.motorGain, 0.05f, 0.01f, 100.f, "%.2f Hz");
			fieldTooltip("Stiffness of the servo: the frequency of the spring that pulls the joint to the target.");
		} else {
			prop::DragFloat("Motor Speed", &joint.motorSpeed, 0.01f, -1000.f, 1000.f);
			fieldTooltip("Target speed, radians per second for a hinge, units per second for a slider.");
		}
		prop::DragFloat("Motor Force", &joint.motorForce, 0.1f, 0.f, 1.e6f);
		fieldTooltip("Largest torque or force the motor applies.");
	}
}

}// namespace owl::gui::component
