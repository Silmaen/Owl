/**
 * @file renderAssembly.cpp
 * @author Silmaen
 * @date 01/01/2027
 * Copyright (c) 2027 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "owlpch.h"

#include "renderHelpers.h"

#include "gui/component/render.h"
#include "gui/widgets/CurveEditor.h"
#include "scene/component/AeroSurface.h"
#include "scene/component/PartLook.h"
#include "scene/component/PlasmaGlow.h"
#include "scene/component/ThermalPart.h"

#include <imgui.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <optional>
#include <string>

using namespace owl::scene::component;

namespace owl::gui::component {

using namespace detail;

namespace {

// A factor curve: the canvas, its keys as numbers, and a start from the curve that stands for an empty one.
void factorCurve(const char* iLabel, math::Curve& ioCurve, const std::initializer_list<math::Keyframe> iSeed,
				 const char* iTooltip) {
	const bool open = ImGui::TreeNodeEx(iLabel, ImGuiTreeNodeFlags_SpanAvailWidth);
	fieldTooltip(iTooltip);
	if (!open)
		return;
	if (ioCurve.empty()) {
		if (ImGui::Button("Use a curve"))
			for (const auto& key: iSeed) ioCurve.addKey(key);
		fieldTooltip("Start from keys that give the same factors, then move them.");
		ImGui::TreePop();
		return;
	}
	widgets::curveEditor(iLabel, ioCurve, {0.f, 120.f});
	std::optional<size_t> removed;
	for (size_t index = 0; index < ioCurve.keyCount(); ++index) {
		ImGui::PushID(static_cast<int>(index));
		std::array<float, 2> key{ioCurve.key(index).time, ioCurve.key(index).value};
		if (removeButton("Remove the key"))
			removed = index;
		ImGui::SameLine();
		if (prop::DragFloat2("Key", key.data(), 0.01f, 0.f, 0.f, "%.3f"))
			ioCurve.setKey(index, {key[0], key[1]});
		fieldTooltip("Where the key is on the axis, and its factor.");
		ImGui::PopID();
	}
	if (removed)
		ioCurve.removeKey(*removed);
	if (ImGui::Button("Add a key") && !ioCurve.empty()) {
		const auto last = ioCurve.key(ioCurve.keyCount() - 1);
		ioCurve.addKey({last.time + 1.f, last.value});
	}
	fieldTooltip("Add a key after the last one.");
	ImGui::SameLine();
	if (ImGui::Button("Clear"))
		ioCurve.clear();
	fieldTooltip("Remove every key: back to the default factors.");
	ImGui::TreePop();
}

// A double edited as a float, written only when it changes.
void dragDouble(const char* iLabel, double& ioValue, const float iSpeed, const float iMax, const char* iFormat) {
	auto value = static_cast<float>(ioValue);
	if (prop::DragFloat(iLabel, &value, iSpeed, 0.f, iMax, iFormat))
		ioValue = static_cast<double>(value);
}

}// namespace

void renderProps(AeroSurface& ioComponent) {
	constexpr float bound = 1.e6f;
	prop::Checkbox("Enabled", &ioComponent.enabled);
	fieldTooltip("Let the air of an Atmosphere push this part.");
	prop::DragFloat("Drag", &ioComponent.drag, 0.01f, 0.f, bound);
	fieldTooltip("Drag coefficient of the area the part shows to the wind: about 1 for a plate or a box, 0.5 for a "
				 "sphere. What another part hides does not count.");
	prop::DragFloat("Lift", &ioComponent.lift, 0.01f, -bound, bound);
	fieldTooltip("Lift coefficient, 0 for a part without lift: about 1 for a fin or a wing.");
	prop::DragFloat("Lift Area", &ioComponent.liftArea, 0.05f, 0.f, bound, "%.2f m2");
	fieldTooltip("Reference area of the lift: the plan area of the wing.");
	drawVec3Control("Normal", ioComponent.normal);
	fieldTooltip("Up side of the surface, in the frame of the part: the lift pushes towards it when the air comes from "
				 "below.");
	drawVec3Control("Centre", ioComponent.centre);
	fieldTooltip("Point of the part the forces act at, in its frame.");
	factorCurve("Drag by Angle", ioComponent.dragByAngle, {{-90.f, 1.f}, {0.f, 1.f}, {90.f, 1.f}},
				"Factor of the drag by angle of attack, in degrees from -90 to 90; empty for 1.");
	factorCurve("Lift by Angle", ioComponent.liftByAngle,
				{{-90.f, 0.f}, {-45.f, -1.f}, {0.f, 0.f}, {45.f, 1.f}, {90.f, 0.f}},
				"Factor of the lift by angle of attack, in degrees from -90 to 90; empty for a flat plate, "
				"sin(2 angle).");
	factorCurve("Drag by Mach", ioComponent.dragByMach, {{0.f, 1.f}, {1.f, 1.f}, {5.f, 1.f}},
				"Factor of the drag by Mach number; empty for 1.");
	factorCurve("Lift by Mach", ioComponent.liftByMach, {{0.f, 1.f}, {1.f, 1.f}, {5.f, 1.f}},
				"Factor of the lift by Mach number; empty for 1.");
}

void renderProps(ThermalPart& ioComponent) {
	constexpr float bound = 1.e9f;
	prop::Checkbox("Enabled", &ioComponent.enabled);
	fieldTooltip("Let the temperature evolve; off, the part keeps it and exchanges no heat.");
	dragDouble("Temperature", ioComponent.temperature, 1.f, static_cast<float>(ThermalPart::maxTemperature), "%.1f K");
	fieldTooltip("Temperature, in kelvins: 273.15 is the freezing point of water. The simulation moves it.");
	prop::DragFloat("Capacity", &ioComponent.capacity, 10.f, ThermalPart::minCapacity, bound, "%.1f J/K");
	fieldTooltip("Heat that warms the part by one kelvin: its mass times the specific heat of its material, 900 J/K "
				 "per kilogram for aluminium.");
	prop::DragFloat("Conductance", &ioComponent.conductance, 0.1f, 0.f, bound, "%.2f W/K");
	fieldTooltip("Heat that flows to the nearest parent of the assembly with a Thermal Part, per kelvin between them; "
				 "0 insulates the part.");
	auto link = static_cast<uint64_t>(ioComponent.link);
	prop::row("Link", [&](const char*) -> bool {
		if (!scriptEntityPicker(link, ImGui::GetContentRegionAvail().x))
			return false;
		ioComponent.link = core::UUID{link};
		return true;
	});
	fieldTooltip("Another part of the same assembly heat flows to (a heat pipe, a part touching this one); none for "
				 "the parent alone.");
	if (ioComponent.link != core::UUID{0}) {
		prop::DragFloat("Link Conductance", &ioComponent.linkConductance, 0.1f, 0.f, bound, "%.2f W/K");
		fieldTooltip("Heat that flows to the linked part, per kelvin between them.");
	}
	prop::DragFloat("Emissivity", &ioComponent.emissivity, 0.01f, 0.f, 1.f);
	fieldTooltip("How well the part radiates: 0.05 for polished metal, 0.9 for black paint.");
	prop::DragFloat("Radiating Area", &ioComponent.radiatingArea, 0.05f, 0.f, bound, "%.2f m2");
	fieldTooltip("Area that radiates to space and to the air around; large for a radiator.");
	prop::DragFloat("Air Transfer", &ioComponent.airTransfer, 0.001f, 0.f, 1.f, "%.4f");
	fieldTooltip("Share of the heat of the air flowing against the exposed area that reaches the part: about 0.01 for "
				 "a wall, 0 for a part the air does not heat.");
	prop::DragFloat("Power", &ioComponent.power, 1.f, -bound, bound, "%.1f W");
	fieldTooltip("Heat given to the part (an engine, the sun), or taken from it when negative; physics.set_heat_powers "
				 "writes it from a script.");
}

void renderProps(PartLook& ioComponent) {
	constexpr auto hottest = static_cast<float>(ThermalPart::maxTemperature);
	const PartLook defaults;
	resetFloat("Glow", ioComponent.glow, defaults.glow, 0.01f, 0.f, 1.f);
	fieldTooltip("Glow of hot metal: dull red when low, yellow white at 1, as bright by day as by night.");
	resetFloat("Soot", ioComponent.soot, defaults.soot, 0.01f, 0.f, 1.f);
	fieldTooltip("Soot over the surface: black and dull at 1.");
	resetFloat("Frost", ioComponent.frost, defaults.frost, 0.01f, 0.f, 1.f);
	fieldTooltip("Frost over the surface and its soot: white at 1.");
	resetCheckbox("Glow from Heat", ioComponent.heatGlow, defaults.heatGlow);
	fieldTooltip("Glow with the temperature of the Thermal Part of this entity; the brighter of it and Glow shows.");
	if (!ioComponent.heatGlow)
		return;
	resetFloat("Glow Start", ioComponent.glowStart, defaults.glowStart, 1.f, 0.f, hottest, "%.0f K");
	fieldTooltip("Temperature the glow starts at: about 800 K for metal.");
	resetFloat("Glow Full", ioComponent.glowFull, defaults.glowFull, 1.f, 0.f, hottest, "%.0f K");
	fieldTooltip("Temperature the glow is full at.");
}

void renderProps(PlasmaGlow& ioComponent) {
	constexpr float hottest = 1.e9f;
	constexpr auto logarithmic = ImGuiSliderFlags_Logarithmic;
	const PlasmaGlow defaults;
	auto& look = ioComponent.look;
	resetCheckbox("Enabled", ioComponent.enabled, defaults.enabled);
	fieldTooltip("Draw the glow of the air around this craft: every mesh of the entity and its children shapes it.");
	resetCheckbox("Automatic", ioComponent.automatic, defaults.automatic);
	fieldTooltip("Take the strength and the direction from the air of the Atmosphere and the velocity of the entity; "
				 "otherwise Strength and Heading drive the glow.");
	resetFloat("Strength", ioComponent.strength, defaults.strength, 0.01f, 0.f, 100.f);
	fieldTooltip("Strength of the glow, 1 for a full one; a factor of the one the air gives when Automatic.");
	resettable("Heading", ioComponent.heading, defaults.heading, [](const char* iId, math::vec3& ioField) -> bool {
		return prop::DragFloat3(iId, ioField.data(), 0.01f, -1.f, 1.f, "%.2f");
	});
	fieldTooltip("Direction the craft flies towards, in its own space; an Automatic glow uses it in the preview only.");
	if (ioComponent.automatic) {
		resetFloat("Start Heating", ioComponent.startHeating, defaults.startHeating, 100.f, 0.f, hottest, "%.3g W/m2",
				   logarithmic);
		fieldTooltip("Heating of the air the glow starts at: about 50 kW/m2 for a craft from an orbit of the Earth.");
		resetFloat("Full Heating", ioComponent.fullHeating, defaults.fullHeating, 100.f, 0.f, hottest, "%.3g W/m2",
				   logarithmic);
		fieldTooltip("Heating of the air the glow is full at.");
		resetCheckbox("Preview", ioComponent.preview, defaults.preview);
		fieldTooltip("Show the glow at its full strength along Heading while the scene is edited.");
	}
	resetColor("Front Color", look.frontColor, defaults.look.frontColor);
	fieldTooltip("Colour of the bright layer ahead of the craft.");
	resetColor("Wake Color", look.wakeColor, defaults.look.wakeColor);
	fieldTooltip("Colour the wake turns to behind the craft.");
	resetFloat("Standoff", look.standoff, defaults.look.standoff, 0.005f, 0.01f, 2.f);
	fieldTooltip("Distance of the bright layer ahead of the craft, in sizes of the craft across the flow.");
	resetFloat("Wake Length", look.wakeLength, defaults.look.wakeLength, 0.05f, 0.f, 100.f, "%.2f");
	fieldTooltip("Length of the wake behind the craft, in sizes of the craft across the flow; 0 for none.");
	resetFloat("Turbulence", look.turbulence, defaults.look.turbulence, 0.01f, 0.f, 1.f);
	fieldTooltip("Share of the glow broken into streaks carried by the flow: 0 is smooth.");
}

}// namespace owl::gui::component
