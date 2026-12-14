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
	prop::row("Collides With", [&](const char* iId) -> bool {
		bool changed = false;
		for (uint8_t bit = 0; bit < SceneBody::layerCount; ++bit) {
			if (bit > 0)
				ImGui::SameLine(0.f, 2.f);
			bool on = ((ioComponent.body.mask >> bit) & 1u) != 0;
			if (ImGui::Checkbox(std::format("##{}{}", iId, bit).c_str(), &on)) {
				ioComponent.body.mask = static_cast<uint8_t>(on ? ioComponent.body.mask | (1u << bit)
																: ioComponent.body.mask & ~(1u << bit));
				changed = true;
			}
			if (ImGui::IsItemHovered())
				ImGui::SetTooltip("Layer %u", static_cast<uint32_t>(bit));
		}
		return changed;
	});
	fieldTooltip("Layers this body collides with, 0 to 7 from the left: two bodies collide when each one ticks the "
				 "other's layer.");
	prop::DragFloat("Gravity Scale", &ioComponent.body.gravityScale, 0.01f, -10.f, 10.f, "%.2f");
	fieldTooltip("Share of the gravity a dynamic body feels, the world gravity and the gravity sources: 0 for none, "
				 "negative to fall up.");
	prop::Checkbox("Gravity Fields", &ioComponent.body.gravityFields);
	fieldTooltip("Feel the fields of the Gravity Source components; off leaves the body to the world gravity of the "
				 "scene (Scene Settings, Physics).");
	if (prop::DragFloat("Drag Area", &ioComponent.body.dragArea, 0.01f, 0.f, 1.e6f, "%.2f m2"))
		ioComponent.body.dragArea = std::max(ioComponent.body.dragArea, 0.f);
	fieldTooltip(
			"Drag coefficient times the area facing the flow (about 0.5 for a sphere of 1 m2): how hard the air of "
			"an Atmosphere slows the body; 0 for none.");
	prop::Checkbox("Part of Parent Body", &ioComponent.body.part);
	fieldTooltip("Merge this collider into the body of the nearest ancestor with a Physical body: one rigid assembly "
				 "whose mass and centre of mass add the parts up. The type, sensor, layers and surface of the part "
				 "are the ones of the assembly; Lua physics.detach breaks it off.");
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
				 "Hinge: the bodies turn around the anchor (around Z in 2D). Slider: they slide along the axis.");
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
		prop::DragFloat("Motor Speed", &joint.motorSpeed, 0.01f, -1000.f, 1000.f);
		fieldTooltip("Target speed, radians per second for a hinge, units per second for a slider.");
		prop::DragFloat("Motor Force", &joint.motorForce, 0.1f, 0.f, 1.e6f);
		fieldTooltip("Largest torque or force the motor applies.");
	}
}

}// namespace owl::gui::component
