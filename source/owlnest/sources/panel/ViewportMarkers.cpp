/**
 * @file ViewportMarkers.cpp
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
#include <string_view>
#include <tuple>
#include <utility>
#include <vector>

namespace owl::nest::panel {

using namespace detail;

namespace {
// World position and unit direction (-Z of the world transform) of a light entity.
auto lightFrame(const shared<scene::Scene>& iScene, const scene::Entity& iEntity) -> std::pair<math::vec3, math::vec3> {
	math::Transform rigid = iScene->getWorldTransform(iEntity);
	rigid.scale() = {1.f, 1.f, 1.f};
	const math::vec4 forward = rigid() * math::vec4{0.f, 0.f, -1.f, 0.f};
	math::vec3 direction{forward.x(), forward.y(), forward.z()};
	if (direction.normSq() < 1e-12f)
		direction = {0.f, 0.f, -1.f};
	return {rigid.translation(), direction.normalized()};
}

// Draw a sphere as its three great circles in the world axis planes.
void drawLightRange(const math::vec3& iCenter, const float iRadius, const math::vec4& iColor, const int iEntityId) {
	drawLightCircle(iCenter, {1.f, 0.f, 0.f}, {0.f, 1.f, 0.f}, iRadius, iColor, iEntityId);
	drawLightCircle(iCenter, {1.f, 0.f, 0.f}, {0.f, 0.f, 1.f}, iRadius, iColor, iEntityId);
	drawLightCircle(iCenter, {0.f, 1.f, 0.f}, {0.f, 0.f, 1.f}, iRadius, iColor, iEntityId);
}

// Unit X axis of the world transform of a light entity (the width of a rectangle light).
auto lightAxis(const shared<scene::Scene>& iScene, const scene::Entity& iEntity) -> math::vec3 {
	const math::vec4 axis = iScene->getWorldTransform(iEntity)() * math::vec4{1.f, 0.f, 0.f, 0.f};
	const math::vec3 result{axis.x(), axis.y(), axis.z()};
	return result.normSq() > 1e-12f ? result.normalized() : math::vec3{1.f, 0.f, 0.f};
}

// Draw an arrow from a point along a unit direction, its head a cone of four lines.
void drawLightArrow(const math::vec3& iStart, const math::vec3& iDirection, const float iLength, const math::vec3& iU,
					const math::vec3& iV, const float iHead, const math::vec4& iColor, const int iEntityId) {
	const math::vec3 tip = iStart + iDirection * iLength;
	appRenderer().get2D().drawLine({.point1 = iStart, .point2 = tip, .color = iColor, .entityId = iEntityId});
	const math::vec3 base = tip - iDirection * (iHead * 2.f);
	for (const math::vec3& side: {iU, iV, iU * -1.f, iV * -1.f})
		appRenderer().get2D().drawLine(
				{.point1 = tip, .point2 = base + side * iHead, .color = iColor, .entityId = iEntityId});
}

// Draw the twelve edges of an axis-aligned box.
void drawProbeBox(const math::vec3& iCenter, const math::vec3& iExtents, const math::vec4& iColor,
				  const int iEntityId) {
	const auto corner = [&](const uint32_t iBits) -> math::vec3 {
		return iCenter + math::vec3{(iBits & 1U) != 0 ? iExtents.x() : -iExtents.x(),
									(iBits & 2U) != 0 ? iExtents.y() : -iExtents.y(),
									(iBits & 4U) != 0 ? iExtents.z() : -iExtents.z()};
	};
	for (uint32_t bits = 0; bits < 8; ++bits) {
		for (const uint32_t axis: {1U, 2U, 4U}) {
			if ((bits & axis) != 0)
				continue;
			appRenderer().get2D().drawLine(
					{.point1 = corner(bits), .point2 = corner(bits | axis), .color = iColor, .entityId = iEntityId});
		}
	}
}

// Draw the reflection probes: a small sphere at the capture point and the volume of influence, brighter selected.
void drawProbeMarkers(const shared<scene::Scene>& iScene, const scene::Entity& iSelected,
					  const std::function<float(const math::vec3&)>& iMarkerRadius) {
	using Shape = scene::component::ReflectionProbe::Shape;
	for (const auto view = iScene->view<scene::component::ReflectionProbe, scene::component::Transform>();
		 const auto entity: view) {
		const auto& probe = view.get<scene::component::ReflectionProbe>(entity);
		const scene::Entity ent{entity, iScene.get()};
		const auto id = static_cast<int>(entity);
		const math::vec3 position = iScene->getWorldTransform(ent).translation();
		const bool isSelected = iSelected && static_cast<uint32_t>(ent) == static_cast<uint32_t>(iSelected);
		const math::vec4 color{0.45f, 0.85f, 1.f, 1.f};
		const math::vec4 volume{0.45f, 0.85f, 1.f, isSelected ? 0.9f : 0.3f};
		drawLightRange(position, iMarkerRadius(position) * 1.2f, color, id);
		if (probe.shape == Shape::Sphere)
			drawLightRange(position, probe.radius, volume, id);
		else
			drawProbeBox(position, probe.extents, volume, id);
	}
}

// Draw the twelve edges of a box of half size `iExtents` in the frame of a world matrix.
void drawOrientedBox(const math::mat4& iWorld, const math::vec3& iExtents, const math::vec4& iColor,
					 const int iEntityId) {
	const auto corner = [&](const uint32_t iBits) -> math::vec3 {
		const math::vec4 local{(iBits & 1U) != 0 ? iExtents.x() : -iExtents.x(),
							   (iBits & 2U) != 0 ? iExtents.y() : -iExtents.y(),
							   (iBits & 4U) != 0 ? iExtents.z() : -iExtents.z(), 1.f};
		const math::vec4 world = iWorld * local;
		return {world.x(), world.y(), world.z()};
	};
	for (uint32_t bits = 0; bits < 8; ++bits) {
		for (const uint32_t axis: {1U, 2U, 4U}) {
			if ((bits & axis) != 0)
				continue;
			appRenderer().get2D().drawLine(
					{.point1 = corner(bits), .point2 = corner(bits | axis), .color = iColor, .entityId = iEntityId});
		}
	}
}

struct LightMarkerFrame {
	math::vec3 position;
	math::vec3 direction;
	math::vec3 u;
	math::vec3 v;
	float radius;
	math::vec4 color;
	math::vec4 dim;
	int id;
	bool isSelected;
};

void drawDirectionalLightMarker(const LightMarkerFrame& iFrame) {
	const auto& [position, direction, u, v, radius, color, dim, id, isSelected] = iFrame;
	// A sun disc with rays, and the arrow of the light direction.
	drawLightCircle(position, u, v, radius, color, id);
	constexpr int rays = 8;
	for (int ray = 0; ray < rays; ++ray) {
		const float angle = 2.f * std::numbers::pi_v<float> * static_cast<float>(ray) / rays;
		const math::vec3 out = u * std::cos(angle) + v * std::sin(angle);
		appRenderer().get2D().drawLine({.point1 = position + out * (radius * 1.3f),
										.point2 = position + out * (radius * 1.8f),
										.color = color,
										.entityId = id});
	}
	drawLightArrow(position, direction, radius * 5.f, u, v, radius * 0.4f, color, id);
	// Selected: parallel rays around it.
	if (isSelected) {
		for (const math::vec3& side: {u, v, u * -1.f, v * -1.f})
			drawLightArrow(position + side * (radius * 2.5f), direction, radius * 8.f, u, v, radius * 0.4f, dim, id);
	}
}

void drawSpotLightMarker(const scene::component::Light& iLight, const LightMarkerFrame& iFrame) {
	const auto& [position, direction, u, v, radius, color, dim, id, isSelected] = iFrame;
	const auto& light = iLight;
	// A small cone of the outer angle; selected, the cones down to the range.
	const float length = isSelected ? light.range : radius * 4.f;
	const math::vec3 center = position + direction * length;
	drawLightCircle(position, u, v, radius * 0.3f, color, id);
	for (const auto& [angle, coneColor]: {std::pair{light.outerAngle, color}, std::pair{light.innerAngle, dim}}) {
		if (!isSelected && coneColor.w() < color.w())
			continue;
		const float coneRadius = length * std::tan(angle);
		drawLightCircle(center, u, v, coneRadius, coneColor, id);
		for (const math::vec3& side: {u, v, u * -1.f, v * -1.f})
			appRenderer().get2D().drawLine(
					{.point1 = position, .point2 = center + side * coneRadius, .color = coneColor, .entityId = id});
	}
}
}// namespace

namespace detail {
// Draw a circle of lines around a centre, in the plane spanned by two unit vectors.
void drawLightCircle(const math::vec3& iCenter, const math::vec3& iU, const math::vec3& iV, const float iRadius,
					 const math::vec4& iColor, const int iEntityId) {
	constexpr int segments = 48;
	constexpr float step = 2.f * std::numbers::pi_v<float> / static_cast<float>(segments);
	auto previous = iCenter + iU * iRadius;
	for (int i = 1; i <= segments; ++i) {
		const float angle = step * static_cast<float>(i);
		const math::vec3 next = iCenter + iU * (std::cos(angle) * iRadius) + iV * (std::sin(angle) * iRadius);
		appRenderer().get2D().drawLine({.point1 = previous, .point2 = next, .color = iColor, .entityId = iEntityId});
		previous = next;
	}
}

// Draw the navigation volumes, links and obstacles, pickable, brighter when selected; a selected volume shows its mesh.
void drawNavMarkers(const shared<scene::Scene>& iScene, const scene::Entity& iSelected) {
	const auto isSelected = [&iSelected](const scene::Entity& iEntity) -> bool {
		return iSelected && static_cast<uint32_t>(iEntity) == static_cast<uint32_t>(iSelected);
	};
	const auto translation = [&iScene](const scene::Entity& iEntity) -> math::vec3 {
		const math::mat4 world = iScene->getWorldTransform(iEntity)();
		return {world(0, 3), world(1, 3), world(2, 3)};
	};
	for (const auto view = iScene->view<scene::component::NavMeshVolume>(); const auto entity: view) {
		const scene::Entity ent{entity, iScene.get()};
		const bool selected = isSelected(ent);
		const auto& volume = view.get<scene::component::NavMeshVolume>(entity);
		drawOrientedBox(math::translate(math::identity<float, 4>(), translation(ent)), volume.size * 0.5f,
						{0.35f, 0.55f, 1.f, selected ? 0.95f : 0.35f}, static_cast<int>(entity));
		if (!selected)
			continue;
		const auto& mesh = volume.getMesh();
		const math::vec3 lift{0.f, 0.03f, 0.f};
		for (const auto& [from, to]: mesh.getBorderEdges())
			appRenderer().get2D().drawLine({.point1 = mesh.getVertices()[from] + lift,
											.point2 = mesh.getVertices()[to] + lift,
											.color = {0.2f, 0.9f, 1.f, 1.f},
											.entityId = static_cast<int>(entity)});
	}
	for (const auto view = iScene->view<scene::component::NavLink>(); const auto entity: view) {
		const scene::Entity ent{entity, iScene.get()};
		const math::vec3 start = translation(ent);
		const math::vec3 end = start + view.get<scene::component::NavLink>(entity).end;
		const math::vec4 color{1.f, 0.3f, 0.9f, isSelected(ent) ? 1.f : 0.55f};
		appRenderer().get2D().drawLine(
				{.point1 = start, .point2 = end, .color = color, .entityId = static_cast<int>(entity)});
		drawLightRange(end, 0.15f, color, static_cast<int>(entity));
	}
	for (const auto view = iScene->view<scene::component::NavObstacle>(); const auto entity: view) {
		const scene::Entity ent{entity, iScene.get()};
		const auto& obstacle = view.get<scene::component::NavObstacle>(entity);
		const math::vec3 base = translation(ent);
		drawOrientedBox(
				math::translate(math::identity<float, 4>(), base + math::vec3{0.f, obstacle.height * 0.5f, 0.f}),
				{obstacle.radius, obstacle.height * 0.5f, obstacle.radius},
				{1.f, 0.55f, 0.15f, isSelected(ent) ? 1.f : 0.45f}, static_cast<int>(entity));
	}
}

// Draw the reverb zones: their volume, and selected, the outer edge of their fade.
void drawReverbZoneMarkers(const shared<scene::Scene>& iScene, const scene::Entity& iSelected) {
	using Shape = scene::component::ReverbZone::Shape;
	for (const auto view = iScene->view<scene::component::ReverbZone, scene::component::Transform>();
		 const auto entity: view) {
		const auto& zone = view.get<scene::component::ReverbZone>(entity);
		const scene::Entity ent{entity, iScene.get()};
		const auto id = static_cast<int>(entity);
		const math::mat4 world = iScene->getWorldTransform(ent)();
		const bool isSelected = iSelected && static_cast<uint32_t>(ent) == static_cast<uint32_t>(iSelected);
		const math::vec4 volume{0.62f, 0.83f, 0.42f, isSelected ? 0.95f : 0.35f};
		const math::vec4 fade{0.62f, 0.83f, 0.42f, 0.25f};
		const math::vec3 center{world(0, 3), world(1, 3), world(2, 3)};
		float scale = 0.f;
		std::array<float, 3> axisLength{};
		for (size_t axis = 0; axis < 3; ++axis) {
			axisLength.at(axis) = math::vec3{world(0, axis), world(1, axis), world(2, axis)}.norm();
			scale = std::max(scale, axisLength.at(axis));
		}
		if (zone.shape == Shape::Sphere) {
			drawLightRange(center, zone.radius * scale, volume, id);
			if (isSelected && zone.blendDistance > 0.f)
				drawLightRange(center, zone.radius * scale + zone.blendDistance, fade, id);
			continue;
		}
		drawOrientedBox(world, zone.extents, volume, id);
		if (isSelected && zone.blendDistance > 0.f) {
			math::vec3 outer = zone.extents;
			for (size_t axis = 0; axis < 3; ++axis)
				if (axisLength.at(axis) > 1e-6f)
					outer[axis] += zone.blendDistance / axisLength.at(axis);
			drawOrientedBox(world, outer, fade, id);
		}
	}
}
}// namespace detail

auto Viewport::showsLightMarkers() const -> bool {
	return m_parent != nullptr && mp_document != nullptr && mp_document->state() == SceneDocument::State::Edit &&
		   !m_isometric && m_parent->getSettings().showCameraGizmos;
}

auto Viewport::getLightMarkerRadius(const math::vec3& iPosition) const -> float {
	constexpr float screenFraction = 0.025f;
	const float distance = getViewProjection() == renderer::CameraEditor::Projection::Perspective
								   ? (iPosition - m_editorCamera.getPosition()).norm()
								   : m_editorCamera.getDistance();
	return std::max(0.02f, distance * screenFraction);
}

void Viewport::renderSkeletonMarkers(const shared<scene::Scene>& iScene) const {
	const scene::Entity selected = m_parent != nullptr ? m_parent->getSelectedEntity() : scene::Entity{};
	if (!selected || selected.getScene() != iScene.get())
		return;
	const auto id = static_cast<int>(static_cast<uint32_t>(selected));
	const math::mat4 world = iScene->getWorldTransform(selected)();
	const auto toWorld = [&world](const math::mat4& iLocal) -> math::vec3 {
		const math::vec4 point = world * math::vec4{iLocal(0, 3), iLocal(1, 3), iLocal(2, 3), 1.f};
		return {point.x(), point.y(), point.z()};
	};
	if (selected.hasComponent<scene::component::MeshRenderer>()) {
		const auto& mesh = selected.getComponent<scene::component::MeshRenderer>().mesh;
		if (const auto skeleton = mesh ? mesh->getSkeleton() : nullptr; skeleton) {
			std::vector<math::mat4> bones(skeleton->getBoneCount());
			const auto* animator = selected.hasComponent<scene::component::Animator>()
										   ? &selected.getComponent<scene::component::Animator>()
										   : nullptr;
			if (animator != nullptr && animator->hasPose(bones.size()))
				bones = animator->boneMatrices;
			else
				skeleton->computeModelMatrices(skeleton->getRestPose(), bones);
			constexpr math::vec4 boneColor{0.47f, 0.78f, 1.f, 0.9f};
			for (size_t index = 0; index < bones.size(); ++index) {
				if (const int32_t parent = skeleton->getBones()[index].parent; parent >= 0)
					appRenderer().get2D().drawLine({.point1 = toWorld(bones[static_cast<size_t>(parent)]),
													.point2 = toWorld(bones[index]),
													.color = boneColor,
													.entityId = id});
			}
		}
	}
	constexpr math::vec4 socketColor{0.47f, 1.f, 0.55f, 1.f};
	constexpr math::vec4 selectedColor{1.f, 0.8f, 0.25f, 1.f};
	const auto& selection = gui::component::getSocketSelection();
	for (const auto& name: iScene->getSocketNames(selected)) {
		const auto local = iScene->getSocketTransform(selected, name);
		if (!local)
			continue;
		const math::vec3 centre = toWorld(*local);
		const bool picked = selection.is(selected.getUUID(), name);
		const float size = getLightMarkerRadius(centre) * (picked ? 0.8f : 0.5f);
		const math::vec4& color = picked ? selectedColor : socketColor;
		for (size_t axis = 0; axis < 3; ++axis) {
			math::vec3 offset{0.f, 0.f, 0.f};
			offset[axis] = size;
			appRenderer().get2D().drawLine(
					{.point1 = centre - offset, .point2 = centre + offset, .color = color, .entityId = id});
		}
		if (picked)
			drawLightRange(centre, size * 0.6f, color, id);
	}
}

void Viewport::renderLightMarkers(const shared<scene::Scene>& iScene) const {
	using LightType = scene::component::Light::Type;
	const scene::Entity selected = m_parent != nullptr ? m_parent->getSelectedEntity() : scene::Entity{};
	for (const auto view = iScene->view<scene::component::Light, scene::component::Transform>();
		 const auto entity: view) {
		const auto& light = view.get<scene::component::Light>(entity);
		const scene::Entity ent{entity, iScene.get()};
		const auto id = static_cast<int>(entity);
		const auto [position, direction] = lightFrame(iScene, ent);
		// A light switched off is drawn grey.
		const math::vec4 color = light.enabled ? math::vec4{light.color.x(), light.color.y(), light.color.z(), 1.f}
											   : math::vec4{0.45f, 0.45f, 0.45f, 0.6f};
		const math::vec4 dim{color.x(), color.y(), color.z(), color.w() * 0.45f};
		const float radius = getLightMarkerRadius(position);
		const math::vec3 helper =
				std::abs(direction.y()) < 0.9f ? math::vec3{0.f, 1.f, 0.f} : math::vec3{1.f, 0.f, 0.f};
		const math::vec3 u = (direction ^ helper).normalized();
		const math::vec3 v = direction ^ u;
		const bool isSelected = selected && static_cast<uint32_t>(ent) == static_cast<uint32_t>(selected);
		switch (light.type) {
			case LightType::Directional:
				drawDirectionalLightMarker({position, direction, u, v, radius, color, dim, id, isSelected});
				break;
			case LightType::Point:
				{
					// A bulb sprite facing the camera, lit or switched off; selected, the range sphere.
					drawLightBulb(position, radius * 2.4f, light.enabled, id);
					if (isSelected) {
						drawLightRange(position, light.range, color, id);
					}
					break;
				}
			case LightType::Spot:
				drawSpotLightMarker(light, {position, direction, u, v, radius, color, dim, id, isSelected});
				break;
			case LightType::Rectangle:
				{
					// The emitting rectangle in the XY plane of the entity and the arrow of its face; selected, the range.
					const math::vec3 width = lightAxis(iScene, ent) * (0.5f * light.size.x());
					const math::vec3 height = (width.normalized() ^ direction) * (0.5f * light.size.y());
					const std::array corners{position + width + height, position - width + height,
											 position - width - height, position + width - height};
					for (size_t corner = 0; corner < corners.size(); ++corner)
						appRenderer().get2D().drawLine({.point1 = corners[corner],
														.point2 = corners[(corner + 1) % corners.size()],
														.color = color,
														.entityId = id});
					drawLightArrow(position, direction, radius * 4.f, u, v, radius * 0.4f, color, id);
					if (isSelected)
						drawLightRange(position, light.range, dim, id);
					break;
				}
			case LightType::Disc:
				{
					// The emitting disc and the arrow of its face; selected, the range.
					drawLightCircle(position, u, v, light.radius, color, id);
					drawLightArrow(position, direction, radius * 4.f, u, v, radius * 0.4f, color, id);
					if (isSelected)
						drawLightRange(position, light.range, dim, id);
					break;
				}
			case LightType::Sphere:
				{
					// The emitting sphere; selected, the range.
					drawLightRange(position, light.radius, color, id);
					if (isSelected)
						drawLightRange(position, light.range, dim, id);
					break;
				}
		}
	}
	renderLight2DMarkers(iScene, selected);
	drawProbeMarkers(iScene, selected,
					 [this](const math::vec3& iPosition) -> float { return getLightMarkerRadius(iPosition); });
}

void Viewport::renderLight2DMarkers(const shared<scene::Scene>& iScene, const scene::Entity& iSelected) const {
	using LightType = scene::component::Light2D::Type;
	constexpr math::vec3 axisX{1.f, 0.f, 0.f};
	constexpr math::vec3 axisY{0.f, 1.f, 0.f};
	for (const auto view = iScene->view<scene::component::Light2D, scene::component::Transform>();
		 const auto entity: view) {
		const auto& light = view.get<scene::component::Light2D>(entity);
		const scene::Entity ent{entity, iScene.get()};
		const auto id = static_cast<int>(entity);
		const math::mat4 world = iScene->getWorldTransform(ent)();
		const math::vec3 position{world(0, 3), world(1, 3), world(2, 3)};
		const math::vec4 color = light.enabled ? math::vec4{light.color.x(), light.color.y(), light.color.z(), 1.f}
											   : math::vec4{0.45f, 0.45f, 0.45f, 0.6f};
		const float radius = getLightMarkerRadius(position);
		const bool isSelected = iSelected && static_cast<uint32_t>(ent) == static_cast<uint32_t>(iSelected);
		if (light.type == LightType::Ambient) {
			// A sun disc: an ambient light has no position, only a handle to select it.
			drawLightCircle(position, axisX, axisY, radius, color, id);
			drawLightCircle(position, axisX, axisY, radius * 0.5f, color, id);
			continue;
		}
		drawLightBulb(position, radius * 2.4f, light.enabled, id);
		if (!isSelected)
			continue;
		if (light.type == LightType::Point) {
			drawLightCircle(position, axisX, axisY, light.radius, color, id);
			continue;
		}
		// Spot: its cone in the sprite plane, along the +X axis of the entity.
		math::vec3 direction{world(0, 0), world(1, 0), 0.f};
		direction = direction.normSq() > 1e-12f ? direction.normalized() : axisX;
		const math::vec3 side{-direction.y(), direction.x(), 0.f};
		for (const float angle: {light.outerAngle, -light.outerAngle, light.innerAngle, -light.innerAngle}) {
			const math::vec3 edge = direction * std::cos(angle) + side * std::sin(angle);
			appRenderer().get2D().drawLine(
					{.point1 = position, .point2 = position + edge * light.radius, .color = color, .entityId = id});
		}
	}
}

void Viewport::drawLightBulb(const math::vec3& iPosition, const float iSize, const bool iEnabled,
							 const int iEntityId) const {
	const auto texture =
			appRenderer().getTextureLibrary().get(iEnabled ? "icons/lights/bulb_on" : "icons/lights/bulb_off");
	if (texture == nullptr)
		return;
	// The rotation of the camera turns the quad (+Z normal) towards it.
	math::mat4 billboard = inverse(getActiveCamera().getView());
	billboard(0, 3) = iPosition.x();
	billboard(1, 3) = iPosition.y();
	billboard(2, 3) = iPosition.z();
	math::Transform transform{billboard};
	transform.scale() = {iSize, iSize, 1.f};
	appRenderer().get2D().drawQuad({.transform = transform, .texture = texture, .entityId = iEntityId});
}

void Viewport::renderParticleMarkers(const shared<scene::Scene>& iScene) const {
	const scene::Entity selected = m_parent != nullptr ? m_parent->getSelectedEntity() : scene::Entity{};
	const math::mat4 cameraToWorld = inverse(getActiveCamera().getView());
	const math::vec3 right{cameraToWorld(0, 0), cameraToWorld(1, 0), cameraToWorld(2, 0)};
	const math::vec3 up{cameraToWorld(0, 1), cameraToWorld(1, 1), cameraToWorld(2, 1)};
	for (const auto view = iScene->view<scene::component::ParticleEmitter, scene::component::Transform>();
		 const auto entity: view) {
		const scene::Entity emitter{entity, iScene.get()};
		const math::vec3 position = iScene->getWorldTransform(emitter).translation();
		const bool isSelected = selected && static_cast<uint32_t>(emitter) == static_cast<uint32_t>(selected);
		const math::vec4 color = isSelected ? math::vec4{1.f, 0.8f, 0.45f, 1.f} : math::vec4{1.f, 0.66f, 0.3f, 0.8f};
		const float radius = getLightMarkerRadius(position);
		// Four long rays and four short diagonal ones.
		constexpr int rays = 8;
		for (int ray = 0; ray < rays; ++ray) {
			const float angle = std::numbers::pi_v<float> * static_cast<float>(ray) / 4.f;
			const float length = radius * (ray % 2 == 0 ? 1.4f : 0.7f);
			const math::vec3 out = right * std::cos(angle) + up * std::sin(angle);
			appRenderer().get2D().drawLine({.point1 = position + out * (radius * 0.2f),
											.point2 = position + out * length,
											.color = color,
											.entityId = static_cast<int>(entity)});
		}
	}
}

auto Viewport::pickParticleEmitter() const -> scene::Entity {
	if (!showsLightMarkers())
		return {};
	const auto& scene = mp_document->getActiveScene();
	const auto ray = getCursorRay();
	if (!scene || !ray)
		return {};
	const auto& [origin, direction] = *ray;
	scene::Entity nearest;
	float nearestDistance = std::numeric_limits<float>::max();
	for (const auto view = scene->view<scene::component::ParticleEmitter, scene::component::Transform>();
		 const auto entity: view) {
		const scene::Entity emitter{entity, scene.get()};
		const math::vec3 center = scene->getWorldTransform(emitter).translation();
		const float radius = getLightMarkerRadius(center) * 1.4f;
		const math::vec3 toCenter = center - origin;
		const float along = toCenter * direction;
		if (along < 0.f || toCenter.normSq() - along * along > radius * radius || along >= nearestDistance)
			continue;
		nearestDistance = along;
		nearest = emitter;
	}
	return nearest;
}

auto Viewport::pickLight() const -> scene::Entity {
	if (!showsLightMarkers())
		return {};
	const auto& scene = mp_document->getActiveScene();
	const auto ray = getCursorRay();
	if (!scene || !ray)
		return {};
	const auto& [origin, direction] = *ray;
	scene::Entity nearest;
	float nearestDistance = std::numeric_limits<float>::max();
	for (const auto view = scene->view<scene::component::Light, scene::component::Transform>();
		 const auto entity: view) {
		const scene::Entity light{entity, scene.get()};
		const math::vec3 center = scene->getWorldTransform(light).translation();
		// A sphere a little larger than the cross, so that it is easy to hit.
		const float radius = getLightMarkerRadius(center) * 1.6f;
		const math::vec3 toCenter = center - origin;
		const float along = toCenter * direction;
		if (along < 0.f)
			continue;
		if (const float missSq = toCenter.normSq() - along * along; missSq > radius * radius)
			continue;
		if (along < nearestDistance) {
			nearestDistance = along;
			nearest = light;
		}
	}
	return nearest;
}

}// namespace owl::nest::panel
