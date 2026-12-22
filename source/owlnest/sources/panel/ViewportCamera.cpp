/**
 * @file ViewportCamera.cpp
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
#include "core/Log.h"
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
#include <scene/component/Planet.h>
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

void Viewport::renderCameraMarkers(const shared<scene::Scene>& iScene) const {
	const auto cameraIcon = appRenderer().getTextureLibrary().get("icons/triggers/camera");
	for (const auto camView = iScene->view<scene::component::Camera, scene::component::Transform>();
		 const auto entity: camView) {
		const auto& camComp = camView.get<scene::component::Camera>(entity);
		const scene::Entity ent{entity, iScene.get()};
		if (isPiloted(ent))
			continue;
		const math::Transform worldT = iScene->getWorldTransform(ent);
		const math::mat4 worldMat = worldT();
		// Local +Y is the camera forward (matches `RendererRaycast::beginScene`).
		const math::vec4 worldFwd4 = worldMat * math::vec4{0.f, 1.f, 0.f, 0.f};
		math::vec2 fwd2{worldFwd4.x(), worldFwd4.y()};
		if (fwd2.normSq() < 1e-8f)
			fwd2 = math::vec2{0.f, 1.f};
		fwd2.normalize();
		const math::vec3 origin{worldT.translation().x(), worldT.translation().y(), worldT.translation().z() + 0.02f};

		const bool isPrimary = camComp.primary;
		const math::vec4 mainColor = getCameraMarkerColor(isPrimary);
		if (showsCameraModels()) {
			math::Transform rigid = worldT;
			rigid.scale() = {1.f, 1.f, 1.f};
			renderCameraFrustum(camComp, rigid(), mainColor, static_cast<int>(entity));
			continue;
		}

		if (cameraIcon != nullptr) {
			math::Transform iconTransform;
			iconTransform.translation() = origin;
			iconTransform.rotation() = worldT.rotation();
			const float iconScale = isPrimary ? 0.55f : 0.45f;
			iconTransform.scale() = {iconScale, iconScale, 1.f};
			appRenderer().get2D().drawQuad({.transform = iconTransform,
											.color = mainColor,
											.texture = cameraIcon,
											.entityId = static_cast<int>(entity)});
		}

		// Forward arrow.
		constexpr float arrowLen = 1.0f;
		const math::vec3 tip{origin.x() + fwd2.x() * arrowLen, origin.y() + fwd2.y() * arrowLen, origin.z()};
		appRenderer().get2D().drawLine(
				{.point1 = origin, .point2 = tip, .color = mainColor, .entityId = static_cast<int>(entity)});

		float fovRad = math::radians(75.f);
		if (camComp.camera.getProjectionType() == scene::SceneCamera::ProjectionType::Perspective)
			fovRad = camComp.camera.getPerspectiveVerticalFov();
		constexpr float coneLen = 2.0f;
		const float cosH = std::cos(fovRad * 0.5f);
		const float sinH = std::sin(fovRad * 0.5f);
		const math::vec2 leftDir{fwd2.x() * cosH - fwd2.y() * sinH, fwd2.x() * sinH + fwd2.y() * cosH};
		const math::vec2 rightDir{fwd2.x() * cosH + fwd2.y() * sinH, -fwd2.x() * sinH + fwd2.y() * cosH};
		const math::vec4 coneColor{mainColor.x(), mainColor.y(), mainColor.z(), 0.45f};
		appRenderer().get2D().drawLine(
				{.point1 = origin,
				 .point2 = {origin.x() + leftDir.x() * coneLen, origin.y() + leftDir.y() * coneLen, origin.z()},
				 .color = coneColor,
				 .entityId = static_cast<int>(entity)});
		appRenderer().get2D().drawLine(
				{.point1 = origin,
				 .point2 = {origin.x() + rightDir.x() * coneLen, origin.y() + rightDir.y() * coneLen, origin.z()},
				 .color = coneColor,
				 .entityId = static_cast<int>(entity)});
	}
}

auto Viewport::showsCameraModels() const -> bool {
	return !m_isometric && getViewProjection() == renderer::CameraEditor::Projection::Perspective;
}

void Viewport::renderCameraModels(const shared<scene::Scene>& iScene) const {
	if (!m_cameraModel && !m_cameraModelMissing) {
		for (const auto& [title, assetsPath]: app::Application::get().getAssetDirectories()) {
			const auto file = assetsPath / "meshes" / "camera.glb";
			if (!exists(file))
				continue;
			if (const auto loaded = data::geometry::MeshLoader::loadMesh(file); loaded.mesh)
				m_cameraModel = mkShared<renderer::MeshResource>(appRenderer(), file, loaded);
			break;
		}
		m_cameraModelMissing = !m_cameraModel;
		if (m_cameraModelMissing)
			OWL_WARN("Viewport: 'meshes/camera.glb' not found in the editor assets, cameras show their frustum only.")
	}
	if (!m_upTriangle) {
		const std::array<renderer::Mesh3DVertex, 3> vertices{
				renderer::Mesh3DVertex{.position = {-1.f, 0.f, 0.f}, .normal = {0.f, 0.f, 1.f}, .uv = {0.f, 0.f}},
				renderer::Mesh3DVertex{.position = {1.f, 0.f, 0.f}, .normal = {0.f, 0.f, 1.f}, .uv = {1.f, 0.f}},
				renderer::Mesh3DVertex{.position = {0.f, 1.f, 0.f}, .normal = {0.f, 0.f, 1.f}, .uv = {0.5f, 1.f}}};
		constexpr std::array<uint32_t, 3> indices{0, 1, 2};
		m_upTriangle = appRenderer().get3D().createMesh(vertices, indices);
	}
	const std::array<shared<renderer::gpu::Texture2D>, 1> white{appRenderer().get3D().getWhiteTexture()};
	appRenderer().getMesh().beginScene(getActiveCamera(), {});
	for (const auto view = iScene->view<scene::component::Camera, scene::component::Transform>();
		 const auto entity: view) {
		if (isPiloted(scene::Entity{entity, iScene.get()}))
			continue;
		math::Transform rigid = iScene->getWorldTransform(scene::Entity{entity, iScene.get()});
		rigid.scale() = {1.f, 1.f, 1.f};
		const auto& camera = view.get<scene::component::Camera>(entity);
		const auto id = static_cast<int32_t>(entity);
		if (m_cameraModel)
			appRenderer().getMesh().drawMesh(
					*m_cameraModel, rigid(), m_cameraModel->getBaseColorTexture(),
					{.tint = camera.primary ? math::vec4{1.f, 1.f, 1.f, 1.f} : math::vec4{0.75f, 0.85f, 1.f, 1.f},
					 .entityId = id},
					false);
		// The filled triangle above the far rectangle of the frustum points to the up of the camera.
		const auto extent = getFrustumExtent(camera);
		const float side = extent.halfWidth * 0.35f;
		const math::mat4 local =
				math::scale(math::translate(math::identity<float, 4>(),
											math::vec3{0.f, extent.halfHeight + side * 0.15f, -extent.depth}),
							math::vec3{side, side * 0.8f, 1.f});
		appRenderer().get3D().drawMesh(m_upTriangle, rigid() * local, white,
									   {.tint = getCameraMarkerColor(camera.primary), .entityId = id});
	}
	appRenderer().getMesh().endScene();
}

auto Viewport::getFrustumExtent(const scene::component::Camera& iCamera) const -> FrustumExtent {
	constexpr float depth = 1.5f;
	const auto& size = m_framebuffer ? m_framebuffer->getSpecification().size : math::vec2ui{16, 9};
	const float aspect = size.y() > 0 ? static_cast<float>(size.x()) / static_cast<float>(size.y()) : 1.f;
	const bool perspective = iCamera.camera.getProjectionType() == scene::SceneCamera::ProjectionType::Perspective;
	const float maxAspect = iCamera.camera.getMaxAspectRatio();
	const float heightScale = maxAspect > 0.f && aspect > maxAspect ? maxAspect / aspect : 1.f;
	const float halfHeight =
			heightScale * (perspective ? depth * std::tan(iCamera.camera.getPerspectiveVerticalFov() * 0.5f)
									   : iCamera.camera.getOrthographicSize() * 0.5f);
	return {.halfWidth = halfHeight * aspect, .halfHeight = halfHeight, .depth = depth, .perspective = perspective};
}

auto Viewport::getCameraMarkerColor(const bool iPrimary) -> math::vec4 {
	return iPrimary ? math::vec4{1.f, 0.78f, 0.16f, 0.95f} : math::vec4{0.55f, 0.85f, 0.95f, 0.75f};
}

void Viewport::renderCameraFrustum(const scene::component::Camera& iCamera, const math::mat4& iWorld,
								   const math::vec4& iColor, const int iEntityId) const {
	const auto [halfWidth, halfHeight, depth, perspective] = getFrustumExtent(iCamera);
	const auto toWorld = [&iWorld](const float iX, const float iY, const float iZ) -> math::vec3 {
		const math::vec4 point = iWorld * math::vec4{iX, iY, iZ, 1.f};
		return {point.x(), point.y(), point.z()};
	};
	// The camera looks down its local -Z.
	const std::array<math::vec3, 4> far{toWorld(-halfWidth, -halfHeight, -depth),
										toWorld(halfWidth, -halfHeight, -depth), toWorld(halfWidth, halfHeight, -depth),
										toWorld(-halfWidth, halfHeight, -depth)};
	for (size_t i = 0; i < far.size(); ++i) {
		const math::vec3 start =
				perspective ? toWorld(0.f, 0.f, 0.f)
							: toWorld(i == 0 || i == 3 ? -halfWidth : halfWidth, i < 2 ? -halfHeight : halfHeight, 0.f);
		appRenderer().get2D().drawLine({.point1 = start, .point2 = far[i], .color = iColor, .entityId = iEntityId});
		appRenderer().get2D().drawLine(
				{.point1 = far[i], .point2 = far[(i + 1) % far.size()], .color = iColor, .entityId = iEntityId});
	}
}

void Viewport::renderGrid(const float iStep, const bool iOnGround) const {
	if (iStep <= 0.f)
		return;
	const auto& focal = m_isometric ? m_isoCamera.getTarget() : m_editorCamera.getFocalPoint();
	// Half of the visible height at the reference point, times a margin for the sides and the tilt.
	float extent = std::max(1.f, m_editorCamera.getDistance()) * 1.6f;
	if (m_isometric) {
		const auto& tile = m_isoCamera.getConfig().tileSize;
		const auto& size = m_isoCamera.getViewportSize();
		extent = (static_cast<float>(size.x()) / static_cast<float>(tile.x()) +
				  static_cast<float>(size.y()) / static_cast<float>(tile.y())) /
				 m_isoCamera.getZoom();
	}
	float step = iStep;
	constexpr float maxLines = 120.f;
	while (extent * 2.f / step > maxLines) step *= 2.f;
	// The second axis of the plane: Y on the XY plane, Z on the ground.
	const float focalV = iOnGround ? focal.z() : focal.y();
	const float minX = std::floor((focal.x() - extent) / step) * step;
	const float minV = std::floor((focalV - extent) / step) * step;
	const float maxX = focal.x() + extent;
	const float maxV = focalV + extent;
	const auto at = [iOnGround](const float iX, const float iV) -> math::vec3 {
		return iOnGround ? math::vec3{iX, 0.f, iV} : math::vec3{iX, iV, 0.f};
	};
	const auto& theme = gui::UiLayer::getTheme();
	const math::vec4 lineColor = gui::Theme::withAlpha(theme.text, 0.07f);
	const math::vec4 secondAxis = gui::Theme::withAlpha(iOnGround ? theme.axisZ : theme.axisY, 0.45f);
	const auto columns = static_cast<int>((maxX - minX) / step) + 1;
	for (int i = 0; i < columns; ++i) {
		const float x = minX + step * static_cast<float>(i);
		const bool axis = std::abs(x) < step * 0.5f;
		appRenderer().get2D().drawLine(
				{.point1 = at(x, minV), .point2 = at(x, maxV), .color = axis ? secondAxis : lineColor});
	}
	const auto rows = static_cast<int>((maxV - minV) / step) + 1;
	for (int i = 0; i < rows; ++i) {
		const float v = minV + step * static_cast<float>(i);
		const bool axis = std::abs(v) < step * 0.5f;
		appRenderer().get2D().drawLine({.point1 = at(minX, v),
										.point2 = at(maxX, v),
										.color = axis ? gui::Theme::withAlpha(theme.axisX, 0.45f) : lineColor});
	}
}

void Viewport::frameSelection() {
	if (mp_document == nullptr || m_parent == nullptr)
		return;
	const auto& activeScene = mp_document->getActiveScene();
	const scene::Entity selected = m_parent->getSelectedEntity();
	if (!activeScene || !selected)
		return;
	math::Transform world = activeScene->getWorldTransform(selected);
	// A unit quad scaled by the transform: half its diagonal encloses it.
	float radius = 0.5f * std::sqrt(world.scale().x() * world.scale().x() + world.scale().y() * world.scale().y());
	if (selected.hasComponent<scene::component::Planet>()) {
		const auto& settings = selected.getComponent<scene::component::Planet>().settings;
		radius = static_cast<float>(settings.radius) * settings.shape.getMaxExtent() + settings.heightScale;
	}
	// A walk area is framed on its floors, which lie anywhere around its entity.
	if (selected.hasComponent<scene::component::WalkArea>()) {
		const auto& vertices = selected.getComponent<scene::component::WalkArea>().getMesh().getVertices();
		if (!vertices.empty()) {
			math::vec2 low = vertices.front();
			math::vec2 high = vertices.front();
			for (const auto& vertex: vertices) {
				low = {std::min(low.x(), vertex.x()), std::min(low.y(), vertex.y())};
				high = {std::max(high.x(), vertex.x()), std::max(high.y(), vertex.y())};
			}
			const math::vec2 centre = (low + high) * 0.5f;
			const math::vec4 point = world() * math::vec4{centre.x(), centre.y(), 0.f, 1.f};
			world.translation() = {point.x(), point.y(), point.z()};
			radius = 0.5f * (high - low).norm();
		}
	}
	if (m_isometric) {
		m_isoCamera.setTarget(world.translation());
		return;
	}
	m_editorCamera.frame(world.translation(), radius);
}

void Viewport::moveWorldOriginTo(const math::vec3& iPoint) {
	if (mp_document == nullptr || m_parent == nullptr || !mp_document->getActiveScene())
		return;
	const auto& scene = mp_document->getActiveScene();
	// On a snap step the float grid of the scene stays the grid of the world.
	const auto step = static_cast<double>(resolveTranslationSnapStep(m_parent->getSettings(), std::nullopt));
	const auto& origin = scene->getWorldOrigin();
	const auto onStep = [step](const double iValue) -> double { return std::round(iValue / step) * step; };
	const commands::CommandTarget target{.registry = &m_parent->getRegistry(), .scene = scene, .undo = mp_undoManager};
	std::ignore =
			target.execute("scene.set_world_origin", {{"x", onStep(origin.x() + static_cast<double>(iPoint.x()))},
													  {"y", onStep(origin.y() + static_cast<double>(iPoint.y()))},
													  {"z", onStep(origin.z() + static_cast<double>(iPoint.z()))}});
}

void Viewport::followWorldOrigin(const scene::Scene& iScene) {
	const auto& origin = iScene.getWorldOrigin();
	if (mp_originScene == &iScene && origin != m_lastWorldOrigin) {
		const math::vec3d delta = origin - m_lastWorldOrigin;
		const math::vec3 shift{static_cast<float>(delta.x()), static_cast<float>(delta.y()),
							   static_cast<float>(delta.z())};
		m_editorCamera.moveBy(-shift);
		m_isoCamera.setTarget(m_isoCamera.getTarget() - shift);
	}
	mp_originScene = &iScene;
	m_lastWorldOrigin = origin;
}

void Viewport::frameScene() {
	if (mp_document == nullptr)
		return;
	const auto& activeScene = mp_document->getActiveScene();
	if (!activeScene)
		return;
	std::optional<std::pair<math::vec3, math::vec3>> bounds;
	for (const auto entity: activeScene->view<scene::component::Transform>()) {
		const math::Transform world = activeScene->getWorldTransform(scene::Entity{entity, activeScene.get()});
		const math::vec3 half = world.scale() * 0.5f;
		const math::vec3 low = world.translation() - half;
		const math::vec3 high = world.translation() + half;
		if (!bounds) {
			bounds = {low, high};
			continue;
		}
		for (size_t axis = 0; axis < 3; ++axis) {
			bounds->first[axis] = std::min(bounds->first[axis], low[axis]);
			bounds->second[axis] = std::max(bounds->second[axis], high[axis]);
		}
	}
	if (!bounds) {
		m_editorCamera.resetView();
		return;
	}
	const math::vec3 center = (bounds->first + bounds->second) * 0.5f;
	if (m_isometric) {
		m_isoCamera.setTarget({center.x(), center.y(), 0.f});
		return;
	}
	m_editorCamera.frame(center, (bounds->second - bounds->first).norm() * 0.5f);
}

auto Viewport::canGoToCameraViewpoint() const -> bool {
	if (m_parent == nullptr)
		return false;
	const scene::Entity selected = m_parent->getSelectedEntity();
	if (!selected || !selected.hasComponent<scene::component::Camera>())
		return false;
	const auto& stack = appRenderer().getRenderStack();
	if (stack.isEmpty())
		return true;
	shared<renderer::RenderLayer> layer;
	if (selected.hasComponent<scene::component::RendererTag>())
		layer = stack.findByName(selected.getComponent<scene::component::RendererTag>().rendererName);
	if (!layer)
		layer = stack.getDefaultLayer();
	return !layer || std::string_view{layer->getTypeKey()} != "RendererRaycast";
}

void Viewport::goToCameraViewpoint() {
	if (!canGoToCameraViewpoint() || mp_document == nullptr || !mp_document->getActiveScene())
		return;
	moveViewOnto(m_parent->getSelectedEntity());
}

void Viewport::moveViewOnto(const scene::Entity& iCamera) {
	const auto& sceneCamera = iCamera.getComponent<scene::component::Camera>().camera;
	const math::Transform world = mp_document->getActiveScene()->getWorldTransform(iCamera);
	if (m_isometric) {
		m_isoCamera.setTarget({world.translation().x(), world.translation().y(), 0.f});
		return;
	}
	using Projection = renderer::CameraEditor::Projection;
	if (sceneCamera.getProjectionType() == scene::SceneCamera::ProjectionType::Orthographic) {
		// The 2D view shows `distance * tan(fov / 2)` above and below its centre: match the camera's half size.
		const float halfHeight = sceneCamera.getOrthographicSize() * 0.5f;
		const float distance = std::max(1.f, halfHeight / std::tan(math::radians(m_editorCamera.getFov()) * 0.5f));
		m_editorCamera.setDistance(distance);
		m_editorCamera.setProjection(Projection::Orthographic);
		const math::vec3 eye{world.translation().x(), world.translation().y(), distance};
		m_editorCamera.lookFrom(eye, {0.f, 0.f, -1.f});
		return;
	}
	const math::vec4 forward = world() * math::vec4{0.f, 0.f, -1.f, 0.f};
	m_editorCamera.setProjection(Projection::Perspective);
	m_editorCamera.lookFrom(world.translation(), {forward.x(), forward.y(), forward.z()});
}

auto Viewport::canPilotSelectedCamera() const -> bool { return !m_isometric && canGoToCameraViewpoint(); }

void Viewport::pilotSelectedCamera() {
	if (!canPilotSelectedCamera() || mp_document == nullptr || mp_document->state() != SceneDocument::State::Edit)
		return;
	const scene::Entity selected = m_parent->getSelectedEntity();
	if (isPiloted(selected))
		return;
	renderer::CameraEditor saved = m_editorCamera;
	if (m_pilot.isActive()) {
		const auto& scene = mp_document->getActiveScene();
		if (const auto camera = scene ? scene->findEntityByUUID(m_pilot.getEntity()) : scene::Entity{};
			camera && m_pilot.isGestureActive() && mp_undoManager != nullptr)
			commitTransformEdit(camera, scene, m_pilotBeforeYaml);
		saved = m_pilot.stop().value_or(saved);
	}
	moveViewOnto(selected);
	m_pilot.start(selected.getUUID(), saved, m_editorCamera);
	m_pilotBeforeYaml.clear();
}

void Viewport::stopPiloting() {
	if (!m_pilot.isActive())
		return;
	if (const auto& scene = mp_document != nullptr ? mp_document->getActiveScene() : nullptr;
		scene && m_pilot.isGestureActive() && mp_undoManager != nullptr) {
		if (const auto camera = scene->findEntityByUUID(m_pilot.getEntity()); camera)
			commitTransformEdit(camera, scene, m_pilotBeforeYaml);
	}
	m_pilotBeforeYaml.clear();
	if (auto saved = m_pilot.stop(); saved.has_value()) {
		m_editorCamera = *saved;
		m_editorCamera.setViewportSize(getSize());
	}
}

auto Viewport::isFlying() const -> bool {
	return mp_document != nullptr && mp_document->state() == SceneDocument::State::Edit && !m_isometric &&
		   isHovered() && m_editorCamera.isFlying(appInput());
}

auto Viewport::isPiloted(const scene::Entity& iEntity) const -> bool {
	return m_pilot.isActive() && iEntity && iEntity.getUUID() == m_pilot.getEntity();
}

void Viewport::updatePilot(const shared<scene::Scene>& iScene, const core::Timestep& iTimeStep) {
	const scene::Entity camera = iScene->findEntityByUUID(m_pilot.getEntity());
	if (!camera || !camera.hasComponent<scene::component::Camera>()) {
		stopPiloting();
		return;
	}
	if (m_pilot.shouldFollowEntity(m_editorCamera)) {
		moveViewOnto(camera);
		m_pilot.markFollowed(m_editorCamera);
	}
	if (isHovered())
		m_editorCamera.onUpdate(iTimeStep, appInput());
	const bool held = appInput().isMouseButtonPressed(input::mouse::ButtonLeft) ||
					  appInput().isMouseButtonPressed(input::mouse::ButtonRight) ||
					  appInput().isMouseButtonPressed(input::mouse::ButtonMiddle);
	const auto& sceneCamera = camera.getComponent<scene::component::Camera>().camera;
	switch (m_pilot.track(m_editorCamera, held)) {
		case CameraPilot::Step::Begin:
			m_pilotBeforeYaml = scene::SceneSerializer::serializeEntityToString(camera);
			[[fallthrough]];
		case CameraPilot::Step::Move:
			{
				const bool ortho = sceneCamera.getProjectionType() == scene::SceneCamera::ProjectionType::Orthographic;
				const math::Transform world =
						CameraPilot::getCameraWorld(m_editorCamera, iScene->getWorldTransform(camera), ortho);
				math::mat4 local = world();
				if (const auto& hierarchy = camera.getComponent<scene::component::Hierarchy>();
					hierarchy.parentId != core::UUID{0}) {
					if (const auto parent = iScene->findEntityByUUID(hierarchy.parentId); parent)
						local = math::inverse(iScene->getWorldTransform(parent)()) * local;
				}
				auto& transform = camera.getComponent<scene::component::Transform>().transform;
				const math::vec3 scale = transform.scale();
				transform = math::Transform{local};
				transform.scale() = scale;
				break;
			}
		case CameraPilot::Step::Commit:
			if (mp_undoManager != nullptr)
				commitTransformEdit(camera, iScene, m_pilotBeforeYaml);
			m_pilotBeforeYaml.clear();
			break;
		case CameraPilot::Step::Idle:
			break;
	}
	m_pilotCamera = sceneCamera;
	m_pilotCamera.setViewportSize(getSize());
	m_pilotCamera.setTransform(iScene->getWorldTransform(camera)());
}

auto Viewport::getActiveCamera() const -> const renderer::Camera& {
	if (m_isometric)
		return m_isoCamera;
	if (m_sequenceView)
		return m_sequenceCamera;
	if (m_pilot.isActive())
		return m_pilotCamera;
	return m_editorCamera;
}

auto Viewport::pickCameraModel() const -> scene::Entity {
	if (m_parent == nullptr || !m_parent->getSettings().showCameraGizmos || !showsCameraModels() || !m_cameraModel)
		return {};
	const auto& scene = mp_document->getActiveScene();
	const auto ray = getCursorRay();
	if (!scene || !ray)
		return {};
	const auto& [origin, direction] = *ray;
	scene::Entity nearest;
	float nearestDistance = std::numeric_limits<float>::max();
	for (const auto view = scene->view<scene::component::Camera, scene::component::Transform>();
		 const auto entity: view) {
		const scene::Entity camera{entity, scene.get()};
		if (isPiloted(camera))
			continue;
		math::Transform rigid = scene->getWorldTransform(camera);
		rigid.scale() = {1.f, 1.f, 1.f};
		const math::mat4 model = rigid();
		const math::mat4 toObject = inverse(model);
		const math::vec4 localOrigin = toObject * math::vec4{origin.x(), origin.y(), origin.z(), 1.f};
		const math::vec4 localDirection = toObject * math::vec4{direction.x(), direction.y(), direction.z(), 0.f};
		const auto hit =
				m_cameraModel->getGeometry().raycast({localOrigin.x(), localOrigin.y(), localOrigin.z()},
													 {localDirection.x(), localDirection.y(), localDirection.z()});
		if (!hit)
			continue;
		const math::vec4 world = model * math::vec4{hit->x(), hit->y(), hit->z(), 1.f};
		if (const float distance = (math::vec3{world.x(), world.y(), world.z()} - origin).norm();
			distance < nearestDistance) {
			nearestDistance = distance;
			nearest = camera;
		}
	}
	return nearest;
}

}// namespace owl::nest::panel
