/**
 * @file renderAnimation.cpp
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
// Combo over a list of names; an empty list falls back to free text.
auto nameCombo(const char* iLabel, std::string& ioValue, const std::vector<std::string>& iNames,
			   const char* iNone = nullptr) -> bool {
	if (iNames.empty() && iNone == nullptr)
		return prop::InputText(iLabel, &ioValue);
	bool changed = false;
	const std::string preview = ioValue.empty() && iNone != nullptr ? std::string{iNone} : ioValue;
	if (prop::BeginCombo(iLabel, preview.c_str())) {
		if (iNone != nullptr && ImGui::Selectable(iNone, ioValue.empty())) {
			ioValue.clear();
			changed = true;
		}
		for (const auto& name: iNames) {
			if (ImGui::Selectable(name.c_str(), name == ioValue)) {
				ioValue = name;
				changed = true;
			}
		}
		ImGui::EndCombo();
	}
	return changed;
}

auto meshOf(const scene::Entity& iOwner) -> shared<renderer::MeshResource> {
	if (!iOwner || !iOwner.hasComponent<MeshRenderer>())
		return nullptr;
	return iOwner.getComponent<MeshRenderer>().mesh;
}

void renderAnimatorParameters(data::animation::StateMachine& ioMachine) {
	if (!widgets::subHeader("Parameters", true))
		return;
	std::optional<size_t> removed;
	for (size_t index = 0; index < ioMachine.parameters.size(); ++index) {
		auto& parameter = ioMachine.parameters[index];
		ImGui::PushID(static_cast<int>(index));
		prop::InputText("Name", &parameter.name);
		enumCombo("Type", parameter.type);
		if (parameter.type == data::animation::ParameterType::Float)
			prop::DragFloat("Default", &parameter.value, 0.01f, -1.e6f, 1.e6f, "%.2f");
		else if (parameter.type == data::animation::ParameterType::Bool) {
			bool flag = parameter.value >= 0.5f;
			if (prop::Checkbox("Default", &flag))
				parameter.value = flag ? 1.f : 0.f;
		}
		if (removeButton("Remove the parameter"))
			removed = index;
		ImGui::Separator();
		ImGui::PopID();
	}
	eraseAt(ioMachine.parameters, removed);
	if (ImGui::Button("Add Parameter", {-FLT_MIN, 0.f}))
		ioMachine.parameters.push_back({.name = std::format("param{}", ioMachine.parameters.size()),
										.type = data::animation::ParameterType::Float,
										.value = 0.f});
	fieldTooltip("A value the scripts set (`animator.set_float`, `set_bool`, `trigger`) and the transitions test.");
}

void renderAnimatorStates(data::animation::StateMachine& ioMachine, const std::vector<std::string>& iClips) {
	if (!widgets::subHeader("States", true))
		return;
	std::vector<std::string> names;
	names.reserve(ioMachine.states.size());
	for (const auto& state: ioMachine.states) names.push_back(state.name);
	nameCombo("Entry State", ioMachine.entryState, names, "(first state)");
	fieldTooltip("State the machine starts in.");
	std::optional<size_t> removed;
	for (size_t index = 0; index < ioMachine.states.size(); ++index) {
		auto& state = ioMachine.states[index];
		ImGui::PushID(static_cast<int>(index));
		prop::InputText("Name", &state.name);
		nameCombo("Clip", state.clip, iClips, "(rest pose)");
		prop::DragFloat("Speed", &state.speed, 0.01f, -10.f, 10.f, "%.2f");
		prop::Checkbox("Loop", &state.loop);
		if (removeButton("Remove the state"))
			removed = index;
		ImGui::Separator();
		ImGui::PopID();
	}
	eraseAt(ioMachine.states, removed);
	if (ImGui::Button("Add State", {-FLT_MIN, 0.f}))
		ioMachine.states.push_back({.name = std::format("state{}", ioMachine.states.size()),
									.clip = iClips.empty() ? std::string{} : iClips.front(),
									.speed = 1.f,
									.loop = true});
	if (!iClips.empty() && ImGui::Button("Add a State per Clip", {-FLT_MIN, 0.f})) {
		for (const auto& clip: iClips) {
			if (!ioMachine.findState(clip))
				ioMachine.states.push_back({.name = clip, .clip = clip, .speed = 1.f, .loop = true});
		}
	}
	fieldTooltip("One state per clip of the mesh not yet played by a state, named after the clip.");
}

void renderTransitionConditions(data::animation::StateTransition& ioTransition,
								const std::vector<std::string>& iParameters) {
	std::optional<size_t> removed;
	for (size_t index = 0; index < ioTransition.conditions.size(); ++index) {
		auto& condition = ioTransition.conditions[index];
		ImGui::PushID(static_cast<int>(index));
		nameCombo("If", condition.parameter, iParameters);
		enumCombo("Test", condition.op);
		if (condition.op == data::animation::ConditionOp::Greater || condition.op == data::animation::ConditionOp::Less)
			prop::DragFloat("Threshold", &condition.threshold, 0.01f, -1.e6f, 1.e6f, "%.2f");
		if (removeButton("Remove the condition"))
			removed = index;
		ImGui::PopID();
	}
	eraseAt(ioTransition.conditions, removed);
	if (ImGui::Button("Add Condition", {-FLT_MIN, 0.f}))
		ioTransition.conditions.push_back({.parameter = iParameters.empty() ? std::string{} : iParameters.front(),
										   .op = data::animation::ConditionOp::Greater,
										   .threshold = 0.f});
}

void renderAnimatorTransitions(data::animation::StateMachine& ioMachine) {
	if (!widgets::subHeader("Transitions", true))
		return;
	std::vector<std::string> states{std::string{data::animation::StateMachine::g_anyState}};
	states.reserve(ioMachine.states.size() + 1);
	for (const auto& state: ioMachine.states) states.push_back(state.name);
	const std::vector<std::string> targets{states.begin() + 1, states.end()};
	std::vector<std::string> parameters;
	parameters.reserve(ioMachine.parameters.size());
	for (const auto& parameter: ioMachine.parameters) parameters.push_back(parameter.name);
	std::optional<size_t> removed;
	for (size_t index = 0; index < ioMachine.transitions.size(); ++index) {
		auto& transition = ioMachine.transitions[index];
		ImGui::PushID(static_cast<int>(index));
		nameCombo("From", transition.from, states);
		nameCombo("To", transition.to, targets);
		prop::DragFloat("Fade", &transition.duration, 0.01f, 0.f, 10.f, "%.2f s");
		fieldTooltip("Length of the cross-fade, in seconds.");
		bool waits = transition.exitTime >= 0.f;
		if (prop::Checkbox("Exit Time", &waits))
			transition.exitTime = waits ? 1.f : -1.f;
		fieldTooltip("Wait for a normalized time of the source state (1 = the end of its clip) before leaving it.");
		if (waits)
			prop::DragFloat("At", &transition.exitTime, 0.01f, 0.f, 100.f, "%.2f");
		renderTransitionConditions(transition, parameters);
		if (removeButton("Remove the transition"))
			removed = index;
		ImGui::Separator();
		ImGui::PopID();
	}
	eraseAt(ioMachine.transitions, removed);
	if (ImGui::Button("Add Transition", {-FLT_MIN, 0.f}))
		ioMachine.transitions.push_back({.from = states.size() > 1 ? states[1] : states.front(),
										 .to = states.size() > 2 ? states[2] : std::string{},
										 .duration = 0.2f,
										 .exitTime = -1.f,
										 .conditions = {}});
	fieldTooltip("Transitions are tested in order: the first one whose conditions hold fires.");
}

// Point added after the last one, one unit further along the end of the curve.
auto nextPoint(const math::SplineCurve& iCurve) -> math::SplinePoint {
	const auto& points = iCurve.getPoints();
	if (points.empty())
		return {};
	const auto end = iCurve.sampleAtDistance(iCurve.getLength());
	const math::vec3 direction = end.tangent.normSq() > 0.f ? end.tangent : math::vec3{1.f, 0.f, 0.f};
	const math::vec3 position = points.back().position + direction;
	return {.position = position, .tangentIn = direction * -0.33f, .tangentOut = direction * 0.33f};
}

void renderSplinePoints(Spline& ioComponent, const scene::Entity& iOwner) {
	auto& selection = getSplineSelection();
	const core::UUID owner = iOwner ? iOwner.getUUID() : core::UUID{0};
	auto points = ioComponent.curve.getPoints();
	selection.clamp(owner, points.size());
	const bool bezier = ioComponent.curve.getInterpolation() == math::SplineInterpolation::Bezier;
	bool changed = false;
	std::optional<size_t> removed;
	for (size_t index = 0; index < points.size(); ++index) {
		auto& point = points[index];
		ImGui::PushID(static_cast<int>(index));
		const bool selected = selection.contains(owner, index);
		if (ImGui::Selectable(std::format("Point {}", index).c_str(), selected, ImGuiSelectableFlags_AllowOverlap,
							  {ImGui::GetContentRegionAvail().x - ImGui::GetFrameHeight() * 2.f, 0.f}))
			selection.select(owner, index, ImGui::GetIO().KeyCtrl || ImGui::GetIO().KeyShift);
		ImGui::SameLine();
		if (bezier && widgets::iconButton("##smooth", {.glyph = icon::route,
													   .tooltip = "Smooth the point",
													   .description = "Set its two handles from its neighbours."})) {
			point.tangentOut = ioComponent.curve.getSmoothTangent(index);
			point.tangentIn = point.tangentOut * -1.f;
			changed = true;
		}
		ImGui::SameLine();
		if (removeButton("Delete the point"))
			removed = index;
		changed |= prop::DragFloat3("Position", point.position.data(), 0.05f, 0.f, 0.f, "%.2f");
		if (bezier) {
			changed |= prop::DragFloat3("Handle In", point.tangentIn.data(), 0.05f, 0.f, 0.f, "%.2f");
			changed |= prop::DragFloat3("Handle Out", point.tangentOut.data(), 0.05f, 0.f, 0.f, "%.2f");
		}
		ImGui::PopID();
	}
	if (removed) {
		eraseAt(points, removed);
		selection.clear();
		changed = true;
	}
	if (ImGui::Button("Add Point", {-FLT_MIN, 0.f})) {
		points.push_back(nextPoint(ioComponent.curve));
		selection.select(owner, points.size() - 1);
		changed = true;
	}
	fieldTooltip("Append a point one unit after the end of the curve; drag its handle in the viewport to place it. "
				 "In the viewport: click a point, Ctrl+click adds it to the selection, Alt+click on the curve inserts "
				 "a point, Delete removes the selected points.");
	if (changed)
		ioComponent.curve.setPoints(std::move(points));
	const bool canInsert = selection.points.size() == 1 && selection.entity == owner &&
						   selection.points.front() < ioComponent.curve.getSegmentCount();
	ImGui::BeginDisabled(!canInsert);
	if (ImGui::Button("Insert After Selected", {-FLT_MIN, 0.f}) && canInsert) {
		const size_t inserted =
				ioComponent.curve.insertAtParameter(static_cast<float>(selection.points.front()) + 0.5f);
		selection.select(owner, inserted);
	}
	ImGui::EndDisabled();
	fieldTooltip("Insert a point in the middle of the segment after the selected point, keeping the shape.");
	ImGui::BeginDisabled(selection.entity != owner || selection.points.empty());
	if (ImGui::Button("Delete Selected", {-FLT_MIN, 0.f}) && selection.entity == owner) {
		auto kept = ioComponent.curve.getPoints();
		for (const auto index: selection.points | std::views::reverse)
			if (index < kept.size())
				kept.erase(kept.begin() + static_cast<std::ptrdiff_t>(index));
		ioComponent.curve.setPoints(std::move(kept));
		selection.clear();
	}
	ImGui::EndDisabled();
}

void renderSplineLanes(Spline& ioComponent) {
	std::optional<size_t> removed;
	for (size_t index = 0; index < ioComponent.lanes.size(); ++index) {
		auto& lane = ioComponent.lanes[index];
		ImGui::PushID(static_cast<int>(index));
		prop::InputText("Name", &lane.name);
		ImGui::SameLine();
		if (removeButton("Remove the lane"))
			removed = index;
		prop::DragFloat("Offset", &lane.offset, 0.05f, -1.e4f, 1.e4f, "%.2f");
		fieldTooltip("Lateral offset from the curve: positive to the right when looking along it.");
		prop::DragFloat("Height", &lane.height, 0.05f, -1.e4f, 1.e4f, "%.2f");
		fieldTooltip("Offset along the up direction.");
		ImGui::Separator();
		ImGui::PopID();
	}
	eraseAt(ioComponent.lanes, removed);
	if (ImGui::Button("Add Lane", {-FLT_MIN, 0.f}))
		ioComponent.lanes.push_back({.name = std::format("lane{}", ioComponent.lanes.size()),
									 .offset = ioComponent.lanes.empty() ? 1.f : ioComponent.lanes.back().offset + 1.f,
									 .height = 0.f});
	fieldTooltip("A path beside the curve that followers and scripts name: a lane of a road, a track of a rail.");
}

void renderFollowerStops(SplineFollower& ioComponent) {
	std::optional<size_t> removed;
	for (size_t index = 0; index < ioComponent.stops.size(); ++index) {
		auto& stop = ioComponent.stops[index];
		ImGui::PushID(static_cast<int>(index));
		if (auto point = static_cast<int>(stop.point); prop::DragInt("Point", &point, 0.1f, 0, 100000))
			stop.point = static_cast<uint32_t>(std::max(point, 0));
		fieldTooltip("Index of the control point of the spline where the entity waits, from 0.");
		ImGui::SameLine();
		if (removeButton("Remove the stop"))
			removed = index;
		prop::DragFloat("Seconds", &stop.seconds, 0.05f, 0.f, 3600.f, "%.2f s");
		fieldTooltip("Time the entity waits at the point before going on.");
		ImGui::Separator();
		ImGui::PopID();
	}
	eraseAt(ioComponent.stops, removed);
	if (ImGui::Button("Add Stop", {-FLT_MIN, 0.f}))
		ioComponent.stops.push_back(
				{.point = ioComponent.stops.empty() ? 0 : ioComponent.stops.back().point + 1, .seconds = 1.f});
	fieldTooltip("A control point where the entity waits each time it reaches it: a bus stop, a table to serve.");
}
}// namespace

void renderProps(Animator& ioComponent, const scene::Entity& iOwner) {
	const auto mesh = meshOf(iOwner);
	std::vector<std::string> clips;
	if (mesh) {
		for (const auto& clip: mesh->getClips()) clips.push_back(clip.name);
	}
	if (!mesh || !mesh->isSkinned())
		widgets::notice("The Mesh Renderer of this entity draws no skinned mesh: the animator has nothing to move.");
	prop::Checkbox("Playing", &ioComponent.playing);
	fieldTooltip("Off holds the current pose.");
	prop::DragFloat("Speed", &ioComponent.speed, 0.01f, 0.f, 10.f, "%.2f");
	fieldTooltip("Time scale of the whole machine.");
	if (prop::Checkbox("Preview", &ioComponent.preview) && !ioComponent.preview)
		ioComponent.invalidate();
	fieldTooltip("Play the machine in Edit mode, to check the clips and the fades without starting the game.");
	if (const auto state = ioComponent.player.getCurrentState(); state && *state < ioComponent.machine.states.size())
		ImGui::Text("State: %s (%.0f %%)", ioComponent.machine.states[*state].name.c_str(),
					static_cast<double>(ioComponent.player.getBlendWeight()) * 100.0);
	if (mesh && mesh->getSkeleton())
		ImGui::Text("Bones: %zu, clips: %zu", mesh->getSkeleton()->getBoneCount(), clips.size());
	renderAnimatorParameters(ioComponent.machine);
	renderAnimatorStates(ioComponent.machine, clips);
	renderAnimatorTransitions(ioComponent.machine);
}

auto getSocketSelection() -> SocketSelection& {
	static SocketSelection s_selection;
	return s_selection;
}

void renderProps(MeshSockets& ioComponent, const scene::Entity& iOwner) {
	const auto mesh = meshOf(iOwner);
	std::vector<std::string> bones;
	if (mesh && mesh->getSkeleton()) {
		for (const auto& bone: mesh->getSkeleton()->getBones()) bones.push_back(bone.name);
	}
	if (mesh && !mesh->getSockets().empty()) {
		std::string fileSockets;
		for (const auto& socket: mesh->getSockets()) fileSockets += (fileSockets.empty() ? "" : ", ") + socket.name;
		ImGui::TextWrapped("Sockets of the mesh file: %s", fileSockets.c_str());
	}
	std::optional<size_t> removed;
	for (size_t index = 0; index < ioComponent.sockets.size(); ++index) {
		auto& socket = ioComponent.sockets[index];
		ImGui::PushID(static_cast<int>(index));
		auto& selection = getSocketSelection();
		const bool selected = iOwner && selection.is(iOwner.getUUID(), socket.name);
		if (widgets::iconButton("##moveSocket", {.glyph = icon::move,
												 .tooltip = selected ? "Moved in the viewport" : "Move in the viewport",
												 .description = "Select the socket: the viewport gizmo moves and "
																"turns it, relative to its bone.",
												 .selected = selected})) {
			if (selected)
				selection.clear();
			else if (iOwner)
				selection = {.entity = iOwner.getUUID(), .socket = socket.name};
		}
		ImGui::SameLine();
		if (selected)
			ImGui::TextColored({1.f, 0.8f, 0.25f, 1.f}, "%s (selected)", socket.name.c_str());
		else
			ImGui::TextUnformatted(socket.name.c_str());
		prop::InputText("Name", &socket.name);
		nameCombo("Bone", socket.bone, bones, "(entity origin)");
		fieldTooltip("Bone the socket follows in the animation; none for the origin of the entity.");
		prop::DragFloat3("Position", socket.offset.translation().data(), 0.005f, -1.e4f, 1.e4f, "%.3f");
		math::vec3 degrees = socket.offset.rotation() * (180.f / std::numbers::pi_v<float>);
		if (prop::DragFloat3("Rotation", degrees.data(), 0.5f, -360.f, 360.f, "%.1f"))
			socket.offset.rotation() = degrees * (std::numbers::pi_v<float> / 180.f);
		prop::DragFloat3("Scale", socket.offset.scale().data(), 0.005f, 0.001f, 1.e3f, "%.3f");
		if (removeButton("Remove the socket"))
			removed = index;
		ImGui::Separator();
		ImGui::PopID();
	}
	eraseAt(ioComponent.sockets, removed);
	if (ImGui::Button("Add Socket", {-FLT_MIN, 0.f}))
		ioComponent.sockets.push_back({.name = std::format("socket{}", ioComponent.sockets.size()),
									   .bone = bones.empty() ? std::string{} : bones.front(),
									   .offset = {}});
	fieldTooltip("A named point where an entity is snapped (`socket.attach`, the Attach to Socket menu of the "
				 "hierarchy); the viewport draws the sockets of the selected entity, a click on one selects it for "
				 "the gizmo.");
}

void renderProps(SocketAttachment& ioComponent, const scene::Entity& iOwner) {
	std::vector<std::string> names;
	if (iOwner && iOwner.getScene() != nullptr) {
		const auto parentId = iOwner.getComponent<Hierarchy>().parentId;
		if (const auto parent = iOwner.getScene()->findEntityByUUID(parentId); parent)
			names = iOwner.getScene()->getSocketNames(parent);
	}
	if (names.empty())
		widgets::notice("The parent of this entity has no socket: add a Mesh Sockets component to it.");
	nameCombo("Socket", ioComponent.socket, names);
	fieldTooltip("Socket of the parent the entity is snapped on; its transform follows the socket.");
}

auto SplineSelection::contains(const core::UUID iEntity, const size_t iIndex) const -> bool {
	return entity == iEntity && entity != core::UUID{0} && std::ranges::binary_search(points, iIndex);
}

void SplineSelection::select(const core::UUID iEntity, const size_t iIndex, const bool iAdd, const Handle iHandle) {
	if (entity != iEntity || !iAdd) {
		entity = iEntity;
		points.clear();
	}
	handle = iHandle;
	if (const auto found = std::ranges::lower_bound(points, iIndex); found != points.end() && *found == iIndex) {
		if (iAdd)
			points.erase(found);
	} else {
		points.insert(found, iIndex);
	}
	if (points.size() != 1)
		handle = Handle::Point;
}

void SplineSelection::clamp(const core::UUID iEntity, const size_t iCount) {
	if (entity != iEntity) {
		clear();
		return;
	}
	std::erase_if(points, [iCount](const size_t iIndex) -> bool { return iIndex >= iCount; });
	if (points.size() != 1)
		handle = Handle::Point;
}

auto getSplineSelection() -> SplineSelection& {
	static SplineSelection s_selection;
	return s_selection;
}

void renderProps(Spline& ioComponent, const scene::Entity& iOwner) {
	auto interpolation = ioComponent.curve.getInterpolation();
	enumCombo("Interpolation", interpolation);
	if (interpolation != ioComponent.curve.getInterpolation()) {
		if (interpolation == math::SplineInterpolation::Bezier) {
			// Bezier handles start where the Catmull-Rom curve had them: the shape stays.
			auto points = ioComponent.curve.getPoints();
			for (size_t index = 0; index < points.size(); ++index) {
				points[index].tangentOut = ioComponent.curve.getSmoothTangent(index);
				points[index].tangentIn = points[index].tangentOut * -1.f;
			}
			ioComponent.curve.setPoints(std::move(points));
		}
		ioComponent.curve.setInterpolation(interpolation);
	}
	fieldTooltip("Linear: straight segments. CatmullRom: a smooth curve through the points. Bezier: a smooth curve "
				 "shaped by two handles per point.");
	if (bool closed = ioComponent.curve.isClosed(); prop::Checkbox("Closed", &closed))
		ioComponent.curve.setClosed(closed);
	fieldTooltip("Join the last point to the first: a loop.");
	if (auto resolution = static_cast<int>(ioComponent.curve.getResolution());
		prop::DragInt("Resolution", &resolution, 0.2f, 1, 256))
		ioComponent.curve.setResolution(static_cast<uint32_t>(std::clamp(resolution, 1, 256)));
	fieldTooltip("Samples per segment of the table that measures the distances along the curve.");
	prop::DragFloat3("Up", ioComponent.up.data(), 0.01f, -1.f, 1.f, "%.2f");
	fieldTooltip("Up direction of the path, in the space of the entity: (0, 1, 0) in 3D, (0, 0, 1) for a 2D path. "
				 "It places the lanes and turns the followers.");
	ImGui::TextDisabled("Length: %.2f, %zu segments", static_cast<double>(ioComponent.curve.getLength()),
						ioComponent.curve.getSegmentCount());
	if (widgets::subHeader("Points", true))
		renderSplinePoints(ioComponent, iOwner);
	if (widgets::subHeader("Lanes", true))
		renderSplineLanes(ioComponent);
}

void renderProps(SplineFollower& ioComponent) {
	prop::Checkbox("Enabled", &ioComponent.enabled);
	fieldTooltip("Switch the follower off to leave the entity where it is.");
	auto spline = static_cast<uint64_t>(ioComponent.spline);
	prop::row("Spline", [&](const char*) -> bool {
		if (scriptEntityPicker(spline, ImGui::GetContentRegionAvail().x)) {
			ioComponent.spline = core::UUID{spline};
			return true;
		}
		return false;
	});
	fieldTooltip("Entity holding the Spline component the entity moves along.");
	prop::InputText("Lane", &ioComponent.lane);
	fieldTooltip("Name of a lane of the spline; empty for the curve itself.");
	prop::DragFloat("Offset", &ioComponent.offset, 0.05f, -1.e4f, 1.e4f, "%.2f");
	fieldTooltip("Extra lateral offset, added to the lane's.");
	prop::DragFloat("Speed", &ioComponent.speed, 0.05f, -1.e4f, 1.e4f, "%.2f");
	fieldTooltip("Speed along the curve, in units of the spline per second; negative goes backwards.");
	prop::DragFloat("Start Distance", &ioComponent.startDistance, 0.05f, -1.e6f, 1.e6f, "%.2f");
	fieldTooltip("Distance along the curve where Play starts the entity.");
	enumCombo("Mode", ioComponent.mode);
	fieldTooltip("At the end: Once stops (after a lap on a closed spline), Loop starts again, PingPong turns round.");
	prop::Checkbox("Orient", &ioComponent.orient);
	fieldTooltip("Face the direction of the curve: the -Z axis in 3D, the +X axis on a 2D path.");
	if (widgets::subHeader("Stops", true))
		renderFollowerStops(ioComponent);
}

}// namespace owl::gui::component
