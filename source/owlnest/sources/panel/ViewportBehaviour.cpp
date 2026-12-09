/**
 * @file ViewportBehaviour.cpp
 * @author Silmaen
 * @date 06/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "Viewport.h"
#include "ViewportHelpers.h"

#include "PlayOverlay.h"

#include "../DockLayout.h"

#include "EditorLayer.h"
#include "document/DocumentManager.h"
#include "document/SceneDocument.h"
#include "document/SequenceDocument.h"

#include "../UndoManager.h"
#include "../commands/ComponentCommands.h"
#include "../commands/VoxelCommands.h"
#include "AppContext.h"

#include <app/Application.h>
#include <app/EngineContext.h>
#include <data/voxel/VoxelRaycast.h>
#include <scene/component/Animator.h>
#include <scene/component/Light.h>
#include <scene/component/MeshRenderer.h>
#include <scene/component/NavMeshVolume.h>
#include <scene/component/ReflectionProbe.h>
#include <scene/component/ReverbZone.h>
#include <scene/component/SequencePlayer.h>
#include <scene/component/VoxelWorld.h>
#include <scene/component/WalkArea.h>

#include <data/geometry/MeshLoader.h>
#include <gui/IconBank.h>
#include <gui/IconFont.h>
#include <gui/UiLayer.h>
#include <gui/widgets/IconButton.h>
#include <gui/widgets/Menu.h>
#include <gui/widgets/PropertyGrid.h>
#include <gui/widgets/Tooltip.h>
#include <math/linAlgebra.h>
#include <math/matrixCreation.h>
#include <network/GameSession.h>
#include <owlgui.h>
#include <renderer/ClipSpace.h>
#include <renderer/MeshCache.h>
#include <renderer/RenderLayer.h>
#include <renderer/RenderStack.h>
#include <renderer/Renderer.h>
#include <renderer/RendererIsometricLayer.h>
#include <renderer/RendererMesh.h>
#include <scene/SceneSerializer.h>
#include <scene/TilemapAsset.h>
#include <scene/TilemapTerrain.h>
#include <scene/Tileset.h>
#include <scene/WorldStreamer.h>
#include <scene/component/RaycastDoor.h>
#include <scene/component/RaycastPushWall.h>
#include <scene/component/RendererTag.h>
#include <scene/component/Tilemap.h>
#include <scene/component/Visibility.h>
#include <scene/nav/NavDebugDraw.h>
#include <scene/nav/NavWorld.h>

OWL_DIAG_PUSH
OWL_DIAG_DISABLE_CLANG("-Wreserved-identifier")
#include <imgui.h>
#include <imgui_internal.h>
OWL_DIAG_POP

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <format>
#include <functional>
#include <limits>
#include <numbers>
#include <optional>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>
#include <vector>

namespace owl::nest::panel {

using namespace detail;

namespace {
// Space of the waypoints of a patrol: the world transform of the parent, identity for a root.
auto patrolSpace(const shared<scene::Scene>& iScene, const scene::Entity& iEntity) -> math::mat4 {
	const auto parentId = iEntity.getComponent<scene::component::Hierarchy>().parentId;
	if (parentId != core::UUID{0}) {
		if (const auto parent = iScene->findEntityByUUID(parentId); parent)
			return iScene->getWorldTransform(parent)();
	}
	return math::identity<float, 4>();
}

auto transformPoint(const math::mat4& iMatrix, const math::vec3& iPoint) -> math::vec3 {
	const math::vec4 point = iMatrix * math::vec4{iPoint.x(), iPoint.y(), iPoint.z(), 1.f};
	return {point.x(), point.y(), point.z()};
}

// The waypoints as the YAML `values` of `component.set`.
auto waypointValues(const std::vector<math::vec3>& iWaypoints) -> std::string {
	std::string text = "{waypoints: [";
	for (std::size_t index = 0; index < iWaypoints.size(); ++index)
		text += std::format("{}[{}, {}, {}]", index == 0 ? "" : ", ", iWaypoints[index].x(), iWaypoints[index].y(),
							iWaypoints[index].z());
	return text + "]}";
}
}// namespace

void Viewport::renderBehaviourOverlays(const shared<scene::Scene>& iScene) const {
	if (m_parent == nullptr || mp_document == nullptr || mp_document->state() != SceneDocument::State::Edit)
		return;
	const scene::Entity selected = m_parent->getSelectedEntity();
	if (!selected)
		return;
	const auto id = static_cast<int>(static_cast<uint32_t>(selected));
	constexpr math::vec4 range{0.35f, 0.85f, 1.f, 1.f};
	constexpr math::vec4 route{1.f, 0.8f, 0.25f, 1.f};
	if (selected.hasComponent<scene::component::Oscillator>()) {
		const auto& oscillator = selected.getComponent<scene::component::Oscillator>();
		const math::vec3 start = iScene->getWorldTransform(selected).translation();
		const math::vec3 end = start + oscillator.offset;
		const float radius = getLightMarkerRadius(start);
		appRenderer().get2D().drawLine({.point1 = start, .point2 = end, .color = range, .entityId = id});
		for (const auto& point: {start, end})
			drawLightCircle(point, {1.f, 0.f, 0.f}, {0.f, 1.f, 0.f}, radius, range, id);
	}
	if (selected.hasComponent<scene::component::Patrol>()) {
		const auto& patrol = selected.getComponent<scene::component::Patrol>();
		const math::mat4 space = patrolSpace(iScene, selected);
		const float z = selected.getComponent<scene::component::Transform>().transform.translation().z();
		math::vec3 previous;
		for (std::size_t index = 0; index < patrol.waypoints.size(); ++index) {
			const math::vec3 point =
					transformPoint(space, {patrol.waypoints[index].x(), patrol.waypoints[index].y(), z});
			const float radius = getLightMarkerRadius(point);
			if (index > 0)
				appRenderer().get2D().drawLine({.point1 = previous, .point2 = point, .color = route, .entityId = id});
			const bool picked = static_cast<int>(index) == m_patrolHandle;
			drawLightCircle(point, {1.f, 0.f, 0.f}, {0.f, 1.f, 0.f}, radius * (picked ? 1.6f : 1.f),
							picked ? math::vec4{1.f, 1.f, 1.f, 1.f} : route, id);
			previous = point;
		}
		if (patrol.waypoints.empty() && patrol.wanderRadius > 0.f) {
			const math::vec3 centre = iScene->getWorldTransform(selected).translation();
			drawLightCircle(centre, {1.f, 0.f, 0.f}, {0.f, 1.f, 0.f}, patrol.wanderRadius, route, id);
		}
	}
}

auto Viewport::pickPatrolWaypoint() const -> int {
	if (m_parent == nullptr || mp_document == nullptr)
		return -1;
	const auto& scene = mp_document->getActiveScene();
	const scene::Entity selected = m_parent->getSelectedEntity();
	const auto ray = getCursorRay();
	if (!scene || !selected || !selected.hasComponent<scene::component::Patrol>() || !ray)
		return -1;
	const auto& [origin, direction] = *ray;
	const auto& patrol = selected.getComponent<scene::component::Patrol>();
	const math::mat4 space = patrolSpace(scene, selected);
	const float z = selected.getComponent<scene::component::Transform>().transform.translation().z();
	int nearest = -1;
	float nearestDistance = std::numeric_limits<float>::max();
	for (std::size_t index = 0; index < patrol.waypoints.size(); ++index) {
		const math::vec3 point = transformPoint(space, {patrol.waypoints[index].x(), patrol.waypoints[index].y(), z});
		const math::vec3 toPoint = point - origin;
		const float along = toPoint.x() * direction.x() + toPoint.y() * direction.y() + toPoint.z() * direction.z();
		if (along <= 0.f)
			continue;
		const float offAxis = (toPoint - direction * along).norm();
		if (offAxis <= getLightMarkerRadius(point) * 1.8f && along < nearestDistance) {
			nearestDistance = along;
			nearest = static_cast<int>(index);
		}
	}
	return nearest;
}

auto Viewport::renderWaypointGizmo() -> bool {
	if (m_parent == nullptr || mp_document == nullptr || m_patrolHandle < 0)
		return false;
	const auto& scene = mp_document->getActiveScene();
	const scene::Entity selected = m_parent->getSelectedEntity();
	if (!scene || !selected || !selected.hasComponent<scene::component::Patrol>() ||
		mp_document->state() != SceneDocument::State::Edit) {
		m_patrolHandle = -1;
		return false;
	}
	auto& waypoints = selected.getComponent<scene::component::Patrol>().waypoints;
	if (static_cast<std::size_t>(m_patrolHandle) >= waypoints.size()) {
		m_patrolHandle = -1;
		return false;
	}
	auto& waypoint = waypoints[static_cast<std::size_t>(m_patrolHandle)];
	const math::mat4 space = patrolSpace(scene, selected);
	const float z = selected.getComponent<scene::component::Transform>().transform.translation().z();
	gui::Guizmo::initialize(m_lower, m_upper - m_lower,
							m_isometric || m_editorCamera.getProjectionMode() ==
												   renderer::CameraEditor::Projection::Orthographic);
	const auto& camera = getActiveCamera();
	math::mat4 cameraProjection = camera.getProjection();
	if (appRenderer().getDevice().getApi() == renderer::gpu::RenderAPI::Type::Vulkan)
		cameraProjection(1, 1) *= -1.f;
	const math::vec3 world = transformPoint(space, {waypoint.x(), waypoint.y(), z});
	math::mat4 handle = math::Transform{world, {0.f, 0.f, 0.f}, {1.f, 1.f, 1.f}}();
	const bool snap = appInput().isKeyPressed(input::key::LeftControl) || m_parent->getSettings().snapEnabled;
	gui::Guizmo::manipulate(camera.getView(), cameraProjection, gui::Guizmo::Type::Translation, handle,
							snap ? resolveTranslationSnapStep(m_parent->getSettings(), std::nullopt) : 0.f,
							gui::Guizmo::Space::World);
	const bool isUsing = gui::Guizmo::isUsing();
	if (isUsing && !m_patrolWasUsing)
		m_patrolBefore = waypoints;
	if (isUsing) {
		const math::vec3 moved = transformPoint(inverse(space), math::Transform{handle}.translation());
		waypoint = {moved.x(), moved.y(), waypoint.z()};
	}
	if (!isUsing && m_patrolWasUsing && !m_patrolBefore.empty()) {
		const auto afterValues = waypointValues(waypoints);
		if (waypointValues(m_patrolBefore) != afterValues) {
			waypoints = m_patrolBefore;
			const commands::CommandTarget target{.registry = &m_parent->getRegistry(),
												 .scene = scene,
												 .undo = mp_undoManager};
			std::ignore = target.execute("component.set",
										 {{"entity", static_cast<int64_t>(static_cast<uint64_t>(selected.getUUID()))},
										  {"component", std::string{"Patrol"}},
										  {"values", afterValues}});
		}
		m_patrolBefore.clear();
	}
	m_patrolWasUsing = isUsing;
	return true;
}

auto Viewport::pickSocket() const -> std::optional<std::string> {
	if (m_parent == nullptr || mp_document == nullptr)
		return std::nullopt;
	const auto& scene = mp_document->getActiveScene();
	const scene::Entity selected = m_parent->getSelectedEntity();
	const auto ray = getCursorRay();
	if (!scene || !selected || selected.getScene() != scene.get() || !ray)
		return std::nullopt;
	const auto& [origin, direction] = *ray;
	const math::mat4 world = scene->getWorldTransform(selected)();
	std::optional<std::string> nearest;
	float nearestDistance = std::numeric_limits<float>::max();
	for (const auto& name: scene->getSocketNames(selected)) {
		const auto local = scene->getSocketTransform(selected, name);
		if (!local)
			continue;
		const math::mat4 socket = world * *local;
		const math::vec3 point{socket(0, 3), socket(1, 3), socket(2, 3)};
		const math::vec3 toPoint = point - origin;
		const float along = toPoint.x() * direction.x() + toPoint.y() * direction.y() + toPoint.z() * direction.z();
		if (along <= 0.f)
			continue;
		const float offAxis = (toPoint - direction * along).norm();
		if (offAxis <= getLightMarkerRadius(point) * 0.8f && along < nearestDistance) {
			nearestDistance = along;
			nearest = name;
		}
	}
	return nearest;
}

auto Viewport::renderSocketGizmo() -> bool {
	const auto& selection = gui::component::getSocketSelection();
	if (m_parent == nullptr || mp_document == nullptr || selection.entity == core::UUID{0})
		return false;
	const auto& scene = mp_document->getActiveScene();
	const scene::Entity selected = m_parent->getSelectedEntity();
	if (!scene || !selected || selected.getUUID() != selection.entity ||
		!selected.hasComponent<scene::component::MeshSockets>())
		return false;
	auto& sockets = selected.getComponent<scene::component::MeshSockets>().sockets;
	const auto found = std::ranges::find(sockets, selection.socket, &scene::component::MeshSockets::Socket::name);
	const auto local = scene->getSocketTransform(selected, selection.socket);
	if (found == sockets.end() || !local)
		return false;
	// The frame of the socket: the entity, then the bone the offset is relative to.
	const math::mat4 frame = scene->getWorldTransform(selected)() * *local * math::inverse(found->offset());
	gui::Guizmo::initialize(m_lower, m_upper - m_lower,
							m_isometric || m_editorCamera.getProjectionMode() ==
												   renderer::CameraEditor::Projection::Orthographic);
	const auto& camera = getActiveCamera();
	math::mat4 cameraProjection = camera.getProjection();
	if (appRenderer().getDevice().getApi() == renderer::gpu::RenderAPI::Type::Vulkan)
		cameraProjection(1, 1) *= -1.f;
	math::mat4 handle = frame * found->offset();
	const auto type = m_gizmoType == gui::Guizmo::Type::None ? gui::Guizmo::Type::Translation : m_gizmoType;
	const bool snap = appInput().isKeyPressed(input::key::LeftControl) || m_parent->getSettings().snapEnabled;
	const float snapValue = gui::Guizmo::isRotate(type)
									? m_parent->getSettings().snapRotationDegrees
									: resolveTranslationSnapStep(m_parent->getSettings(), std::nullopt);
	gui::Guizmo::manipulate(camera.getView(), cameraProjection, type, handle, snap ? snapValue : 0.f,
							m_parent->getSettings().gizmoWorldSpace ? gui::Guizmo::Space::World
																	: gui::Guizmo::Space::Local);
	const bool isUsing = gui::Guizmo::isUsing();
	if (isUsing && !m_socketWasUsing)
		m_socketBefore = found->offset;
	if (isUsing)
		found->offset = math::Transform{math::inverse(frame) * handle};
	if (!isUsing && m_socketWasUsing && m_socketBefore) {
		const math::Transform after = found->offset;
		found->offset = *m_socketBefore;
		const bool changed = after.translation() != m_socketBefore->translation() ||
							 after.rotation() != m_socketBefore->rotation() || after.scale() != m_socketBefore->scale();
		if (changed) {
			const commands::CommandTarget target{.registry = &m_parent->getRegistry(),
												 .scene = scene,
												 .undo = mp_undoManager};
			if (!target.execute("entity.set_socket",
								{{"entity", static_cast<int64_t>(static_cast<uint64_t>(selected.getUUID()))},
								 {"socket", selection.socket},
								 {"translation", after.translation()},
								 {"rotation", after.rotation()},
								 {"scale", after.scale()}}))
				found->offset = after;
		}
		m_socketBefore.reset();
	}
	m_socketWasUsing = isUsing;
	return true;
}

auto Viewport::pickMarker() const -> scene::Entity {
	if (const auto camera = pickCameraModel(); camera)
		return camera;
	if (const auto light = pickLight(); light)
		return light;
	return pickParticleEmitter();
}

}// namespace owl::nest::panel
