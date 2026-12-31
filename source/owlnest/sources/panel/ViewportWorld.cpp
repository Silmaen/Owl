/**
 * @file ViewportWorld.cpp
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

void Viewport::updateIsometricMode(const shared<scene::Scene>& iScene) {
	const auto layer = iScene ? iScene->getSelfDrawnLayer() : nullptr;
	const auto* isometric = dynamic_cast<const renderer::RendererIsometricLayer*>(layer.get());
	const bool entering = isometric != nullptr && !m_isometric;
	m_isometric = isometric != nullptr;
	if (!m_isometric) {
		m_isoCursor.reset();
		m_hoveredCell.reset();
		return;
	}
	m_isoCamera.setConfig(isometric->getConfig());
	m_isoCamera.setViewportSize(getSize());
	if (entering)
		m_isoCamera.setZoomLevel(isometric->getZoomLevel());
}

void Viewport::handleIsometricInput() {
	const auto& io = ImGui::GetIO();
	const auto mouse = ImGui::GetMousePos();
	const math::vec2 pixel{mouse.x - m_lower.x(), mouse.y - m_lower.y()};
	const float wheel = appInput().readState().wheel.y();
	if (wheel > 0.f || wheel < 0.f) {
		// Zoom around the cursor: the ground point under it stays put.
		const float height = m_isoCamera.getTarget().z();
		const math::vec3 before = m_isoCamera.viewportToWorld(pixel, height);
		m_isoCamera.setZoomLevel(m_isoCamera.getZoomLevel() + (wheel > 0.f ? 1 : -1));
		const math::vec3 after = m_isoCamera.viewportToWorld(pixel, height);
		m_isoCamera.setTarget(m_isoCamera.getTarget() + (before - after));
	}
	const bool drag = ImGui::IsMouseDragging(ImGuiMouseButton_Middle) ||
					  ImGui::IsMouseDragging(ImGuiMouseButton_Right) ||
					  ((io.KeyAlt || m_viewNav.leftDragNavigates) && ImGui::IsMouseDragging(ImGuiMouseButton_Left));
	if (drag && !gui::Guizmo::isUsing())
		m_isoCamera.pan({io.MouseDelta.x, io.MouseDelta.y});
}

void Viewport::updateIsometricCursor(const shared<scene::Scene>& iScene) {
	m_isoCursor.reset();
	m_hoveredCell.reset();
	m_hoveredCornerZ.fill(0.f);
	if (!isHovered() || !iScene)
		return;
	const auto mouse = ImGui::GetMousePos();
	const math::vec2 pixel{mouse.x - m_lower.x(), mouse.y - m_lower.y()};
	float height = 0.f;
	for (const auto view = iScene->view<scene::component::Tilemap>(); const auto entity: view) {
		const auto& asset = view.get<scene::component::Tilemap>(entity).asset;
		if (!asset || !asset->tileset || asset->tileset->kind != scene::Tileset::Kind::Isometric)
			continue;
		const math::vec3 origin = iScene->getWorldTransform(scene::Entity{entity, iScene.get()}).translation();
		height = origin.z();
		m_hoveredMapOrigin = origin;
		m_hoveredMapEntity = scene::Entity{entity, iScene.get()}.getUUID();
		if (const auto hit = scene::terrain::pickTerrain(*asset, m_isoCamera, pixel, origin); hit.has_value()) {
			m_hoveredCell = hit->cell;
			const auto corners = asset->getCellCorners(hit->cell.x(), hit->cell.y());
			for (size_t i = 0; i < corners.size(); ++i)
				m_hoveredCornerZ[i] = static_cast<float>(corners[i]) * scene::terrain::heightStep;
			m_isoCursor = hit->point;
			return;
		}
		break;
	}
	m_isoCursor = m_isoCamera.viewportToWorld(pixel, height);
}

void Viewport::pickNavigationCells() {
	if (m_parent == nullptr || !m_parent->getSettings().showNavGraph || !m_hovered)
		return;
	const auto& io = ImGui::GetIO();
	if (!io.KeyShift)
		return;
	if (ImGui::IsMouseClicked(ImGuiMouseButton_Right)) {
		m_navFrom.reset();
		m_navTo.reset();
		return;
	}
	if (!ImGui::IsMouseClicked(ImGuiMouseButton_Left) || !m_hoveredCell.has_value())
		return;
	if (!m_navFrom.has_value() || m_navTo.has_value()) {
		m_navFrom = m_hoveredCell;
		m_navTo.reset();
	} else {
		m_navTo = m_hoveredCell;
	}
}

void Viewport::handleNavigationTool(const shared<scene::Scene>& iScene) {
	m_navSide.reset();
	if (!m_navTool.active || m_parent == nullptr || !m_parent->getSettings().showNavGraph || !m_hovered ||
		!m_hoveredCell.has_value() || !m_isoCursor.has_value() || !iScene)
		return;
	const auto& io = ImGui::GetIO();
	if (io.KeyShift || io.KeyAlt)
		return;
	const auto entity = iScene->findEntityByUUID(m_hoveredMapEntity);
	if (!entity || !entity.hasComponent<scene::component::Tilemap>())
		return;
	const auto& tilemap = entity.getComponent<scene::component::Tilemap>();
	if (!tilemap.asset || tilemap.navigation.isEmpty())
		return;
	auto& entry = iScene->getNavigation().acquire(static_cast<uint64_t>(entity.getUUID()), *tilemap.asset,
												  tilemap.navigation);
	const auto cell = *m_hoveredCell;
	const auto base = entry.map.getBaseCell(*tilemap.asset, cell.x(), cell.y());
	if (!base.has_value())
		return;
	const commands::CommandTarget target{.registry = &m_parent->getRegistry(), .scene = iScene, .undo = mp_undoManager};
	const auto id = static_cast<int64_t>(static_cast<uint64_t>(entity.getUUID()));
	if (ImGui::IsMouseReleased(ImGuiMouseButton_Right)) {
		const auto drag = ImGui::GetMouseDragDelta(ImGuiMouseButton_Right, 0.f);
		if (drag.x * drag.x + drag.y * drag.y < 16.f) {
			m_navPopupCell = cell;
			m_navPopupEntity = entity.getUUID();
			m_navOpenPopup = true;
			const auto* exception = tilemap.navigation.findOverride(cell.x(), cell.y());
			m_navCostEdit = exception != nullptr ? exception->cost : 0.f;
		}
	}
	// The side nearest to the cursor inside the cell.
	const float fx = m_isoCursor->x() - m_hoveredMapOrigin.x() - static_cast<float>(cell.x()) - 0.5f;
	const float fy = m_isoCursor->y() - m_hoveredMapOrigin.y() - static_cast<float>(cell.y()) - 0.5f;
	auto side = fy > 0.f ? scene::nav::Direction::South : scene::nav::Direction::North;
	if (std::abs(fx) >= std::abs(fy))
		side = fx > 0.f ? scene::nav::Direction::East : scene::nav::Direction::West;
	const auto nx = static_cast<int64_t>(cell.x()) + scene::nav::offsetX(side);
	const auto ny = static_cast<int64_t>(cell.y()) + scene::nav::offsetY(side);
	if (nx < 0 || ny < 0)
		return;
	const auto neighbour = entry.map.getBaseCell(*tilemap.asset, static_cast<uint32_t>(nx), static_cast<uint32_t>(ny));
	const auto bit = scene::nav::directionBit(side);
	const auto back = scene::nav::directionBit(scene::nav::opposite(side));
	if (!neighbour.has_value())
		return;
	const bool forward = (base->exits & bit) != 0 && (neighbour->enters & bit) != 0;
	const bool backward = (neighbour->exits & back) != 0 && (base->enters & back) != 0;
	if (!forward && !backward)
		return;
	m_navSide = side;
	if (!ImGui::IsMouseClicked(ImGuiMouseButton_Left))
		return;
	const auto next = scene::nav::nextSideState(tilemap.navigation.getSideState(cell.x(), cell.y(), side));
	std::ignore = target.execute("nav.set_edge",
								 {{"entity", id},
								  {"x", static_cast<int64_t>(cell.x())},
								  {"y", static_cast<int64_t>(cell.y())},
								  {"side", std::string{scene::nav::directionNames[static_cast<size_t>(side)]}},
								  {"state", std::string{scene::nav::sideStateNames[static_cast<size_t>(next)]}}});
}

void Viewport::renderNavigationPopup() {
	if (m_navOpenPopup) {
		ImGui::OpenPopup("##navCell");
		m_navOpenPopup = false;
	}
	if (!ImGui::BeginPopup("##navCell"))
		return;
	const auto& scene = mp_document->getActiveScene();
	if (!m_navPopupCell.has_value() || !scene || m_parent == nullptr) {
		ImGui::EndPopup();
		return;
	}
	const auto cell = *m_navPopupCell;
	const commands::CommandTarget target{.registry = &m_parent->getRegistry(), .scene = scene, .undo = mp_undoManager};
	const auto id = static_cast<int64_t>(static_cast<uint64_t>(m_navPopupEntity));
	ImGui::TextUnformatted(std::format("Road cell ({}, {})", cell.x(), cell.y()).c_str());
	ImGui::SetNextItemWidth(120.f);
	ImGui::DragFloat("Cost", &m_navCostEdit, 0.05f, 0.f, 64.f, m_navCostEdit > 0.f ? "%.2f" : "tile default");
	if (ImGui::IsItemDeactivatedAfterEdit()) {
		std::ignore = target.execute("nav.set_cell_cost", {{"entity", id},
														   {"x", static_cast<int64_t>(cell.x())},
														   {"y", static_cast<int64_t>(cell.y())},
														   {"cost", static_cast<double>(m_navCostEdit)}});
	}
	ImGui::SetItemTooltip("%s",
						  "Cost of crossing the cell, in cells (1 is a normal road, 3 three times slower). 0 keeps "
						  "the cost of its tile.");
	if (ImGui::Button("Clear exceptions")) {
		std::ignore = target.execute(
				"nav.clear_cell",
				{{"entity", id}, {"x", static_cast<int64_t>(cell.x())}, {"y", static_cast<int64_t>(cell.y())}});
		ImGui::CloseCurrentPopup();
	}
	ImGui::EndPopup();
}

void Viewport::renderNavigationOverlay(const shared<scene::Scene>& iScene) const {
	if (m_parent == nullptr || !m_parent->getSettings().showNavGraph || !iScene)
		return;
	constexpr math::vec4 pathColor{1.f, 0.95f, 0.20f, 1.f};
	scene::nav::drawNavigationGraph(*iScene);
	scene::nav::drawNavigationRoutes(*iScene);
	scene::nav::drawWalkAreas(*iScene);
	scene::nav::drawNavMeshes(*iScene);
	if (m_navTool.active && m_hoveredCell.has_value() && m_isometric)
		scene::nav::drawNavigationCellEditor(*iScene, static_cast<uint64_t>(m_hoveredMapEntity), m_hoveredCell->x(),
											 m_hoveredCell->y(), m_navSide);
	bool pathDone = false;
	for (const auto view = iScene->view<scene::component::Tilemap>(); const auto entity: view) {
		const auto& tilemap = view.get<scene::component::Tilemap>(entity);
		if (!tilemap.asset || tilemap.navigation.isEmpty())
			continue;
		const scene::Entity sceneEntity{entity, iScene.get()};
		const auto& asset = *tilemap.asset;
		const math::vec3 origin = iScene->getWorldTransform(sceneEntity).translation();
		auto& entry = iScene->getNavigation().acquire(static_cast<uint64_t>(sceneEntity.getUUID()), asset,
													  tilemap.navigation);
		const auto& map = entry.map;
		const auto center = [&](const uint32_t iX, const uint32_t iY) -> math::vec3 {
			return scene::nav::getCellCenter(asset, origin, iX, iY);
		};
		if (pathDone || !m_navFrom.has_value() || !m_navTo.has_value())
			continue;
		pathDone = true;
		const std::array<uint64_t, 6> key{m_navFrom->x(),   m_navFrom->y(),
										  m_navTo->x(),     m_navTo->y(),
										  map.getVersion(), static_cast<uint64_t>(sceneEntity.getUUID())};
		if (key != m_navKey) {
			m_navKey = key;
			if (mp_navFinder == nullptr)
				mp_navFinder = mkUniq<scene::nav::Pathfinder>();
			if (!mp_navFinder->find(map, *m_navFrom, *m_navTo, scene::nav::PathMode::Auto, m_navPath))
				m_navPath.cells.clear();
		}
		for (size_t i = 1; i < m_navPath.cells.size(); ++i) {
			const auto from =
					center(m_navPath.cells[i - 1].x(), m_navPath.cells[i - 1].y()) + math::vec3{0.f, 0.f, 0.03f};
			const auto to = center(m_navPath.cells[i].x(), m_navPath.cells[i].y()) + math::vec3{0.f, 0.f, 0.03f};
			appRenderer().get2D().drawLine({.point1 = from, .point2 = to, .color = pathColor});
		}
		for (const auto& end: {*m_navFrom, *m_navTo}) {
			const auto c = center(end.x(), end.y());
			const std::array<math::vec3, 4> ring{c + math::vec3{-0.3f, 0.f, 0.05f}, c + math::vec3{0.f, -0.3f, 0.05f},
												 c + math::vec3{0.3f, 0.f, 0.05f}, c + math::vec3{0.f, 0.3f, 0.05f}};
			for (size_t i = 0; i < ring.size(); ++i)
				appRenderer().get2D().drawLine(
						{.point1 = ring[i], .point2 = ring[(i + 1) % ring.size()], .color = pathColor});
		}
	}
}

void Viewport::renderIsometricCursor() const {
	const auto& theme = gui::UiLayer::getTheme();
	if (m_hoveredCell.has_value()) {
		const auto cx = static_cast<float>(m_hoveredCell->x());
		const auto cy = static_cast<float>(m_hoveredCell->y());
		const std::array<math::vec3, 4> corners{m_hoveredMapOrigin + math::vec3{cx, cy, m_hoveredCornerZ[0]},
												m_hoveredMapOrigin + math::vec3{cx + 1.f, cy, m_hoveredCornerZ[1]},
												m_hoveredMapOrigin +
														math::vec3{cx + 1.f, cy + 1.f, m_hoveredCornerZ[2]},
												m_hoveredMapOrigin + math::vec3{cx, cy + 1.f, m_hoveredCornerZ[3]}};
		for (size_t i = 0; i < corners.size(); ++i)
			appRenderer().get2D().drawLine(
					{.point1 = corners[i], .point2 = corners[(i + 1) % corners.size()], .color = theme.accent});
	}
	if (!m_isoCursor.has_value())
		return;
	const math::vec3& origin = *m_isoCursor;
	appRenderer().get2D().drawLine(
			{.point1 = origin, .point2 = origin + math::vec3{1.f, 0.f, 0.f}, .color = theme.axisX});
	appRenderer().get2D().drawLine(
			{.point1 = origin, .point2 = origin + math::vec3{0.f, 1.f, 0.f}, .color = theme.axisY});
	appRenderer().get2D().drawLine(
			{.point1 = origin, .point2 = origin + math::vec3{0.f, 0.f, 1.f}, .color = theme.axisZ});
}

void Viewport::handleVoxelBrush(const shared<scene::Scene>& iScene) {
	if (m_parent == nullptr || !iScene) {
		if (iScene)
			iScene->setEditorVoxelHighlight(false);
		return;
	}
	auto& brush = m_parent->getVoxelBrush();
	if (!brush.active || !isHovered()) {
		iScene->setEditorVoxelHighlight(false);
		return;
	}
	// Find the first voxel world in the scene.
	scene::Entity worldEntity;
	scene::component::VoxelWorld* voxelWorld = nullptr;
	if (const auto view = iScene->view<scene::component::VoxelWorld>(); view.begin() != view.end()) {
		const auto entity = *view.begin();
		worldEntity = scene::Entity{entity, iScene.get()};
		voxelWorld = &view.get<scene::component::VoxelWorld>(entity);
	}
	if (voxelWorld == nullptr) {
		iScene->setEditorVoxelHighlight(false);
		return;
	}

	const auto ray = getCursorRay();
	if (!ray) {
		iScene->setEditorVoxelHighlight(false);
		return;
	}
	const auto& [origin, direction] = *ray;

	auto& world = voxelWorld->world;
	const auto& registry = voxelWorld->registry;
	const auto targetable = [&](const int32_t iX, const int32_t iY, const int32_t iZ) -> bool {
		return !registry.isAir(world.getBlock(math::vec3i{iX, iY, iZ}));
	};
	const auto hit = data::voxel::raycastVoxel(targetable, origin, direction, 256.f);
	if (!hit) {
		iScene->setEditorVoxelHighlight(false);
		return;
	}
	iScene->setEditorVoxelHighlight(true, hit->block, hit->normal);

	if (gui::Guizmo::isOver() || mp_undoManager == nullptr)
		return;
	// Alt / Ctrl + click drive the editor camera, not the brush.
	if (appInput().isKeyPressed(input::key::LeftAlt) || appInput().isKeyPressed(input::key::LeftControl))
		return;
	const bool place = ImGui::IsMouseClicked(ImGuiMouseButton_Left);
	const bool erase = ImGui::IsMouseClicked(ImGuiMouseButton_Right);
	if (!place && !erase)
		return;
	const math::vec3i adjacent{hit->block.x() + hit->normal.x(), hit->block.y() + hit->normal.y(),
							   hit->block.z() + hit->normal.z()};
	std::vector<commands::VoxelBlockEdit> edits;
	const auto addEdit = [&](const math::vec3i& iCoord, const data::voxel::BlockId iNew,
							 const data::voxel::PackedMeta iNewMeta) -> void {
		const data::voxel::BlockId old = world.getBlock(iCoord);
		const data::voxel::PackedMeta oldMeta = world.getMeta(iCoord);
		if (old != iNew || oldMeta != iNewMeta)
			edits.push_back(
					{.coord = iCoord, .before = old, .after = iNew, .beforeMeta = oldMeta, .afterMeta = iNewMeta});
	};
	std::string description;
	if (erase || (place && brush.eraser && !brush.structure.has_value())) {
		addEdit(hit->block, data::voxel::g_AirBlock, data::voxel::g_DefaultMeta);
		description = "Erase voxel";
	} else if (place && brush.structure.has_value()) {
		brush.structure->forEachSolid([&](const math::vec3i& iLocal, const data::voxel::BlockId iId,
										  const data::voxel::PackedMeta iMeta) -> void {
			addEdit(math::vec3i{adjacent.x() + iLocal.x(), adjacent.y() + iLocal.y(), adjacent.z() + iLocal.z()}, iId,
					iMeta);
		});
		description = "Stamp structure";
	} else if (place) {
		addEdit(adjacent, brush.paintBlock,
				data::voxel::packMeta({.orientation = brush.orientation, .state = brush.state}));
		description = "Paint voxel";
	}
	if (edits.empty())
		return;
	std::string blocks;
	for (const auto& edit: edits)
		blocks += std::format("{}{} {} {} {} {}", blocks.empty() ? "" : "; ", edit.coord.x(), edit.coord.y(),
							  edit.coord.z(), edit.after, edit.afterMeta);
	const commands::CommandTarget target{.registry = &m_parent->getRegistry(), .scene = iScene, .undo = mp_undoManager};
	std::ignore = target.execute("voxel.set_blocks",
								 {{"entity", static_cast<int64_t>(static_cast<uint64_t>(worldEntity.getUUID()))},
								  {"blocks", blocks},
								  {"description", description}});
}

void Viewport::renderWorldCells(const shared<scene::Scene>& iScene) {
	const auto& settings = iScene->getWorldPartitionSettings();
	if (settings.cells.empty())
		return;
	const auto& origin = iScene->getWorldOrigin();
	const auto size = static_cast<float>(std::max(settings.cellSize, scene::WorldPartitionSettings::minCellSize));
	const bool streamed = iScene->hasWorldStreamer();
	for (const auto& cell: settings.cells) {
		const math::vec3d corner = settings.getCellCorner(cell.coords) - origin;
		const math::vec3 low{static_cast<float>(corner.x()), static_cast<float>(corner.y()),
							 static_cast<float>(corner.z())};
		const bool loaded =
				streamed && iScene->getWorldStreamer().getState(cell.coords) == scene::WorldCellState::Loaded;
		const math::vec4 color = loaded ? math::vec4{0.35f, 0.9f, 0.45f, 0.9f} : math::vec4{0.4f, 0.6f, 1.f, 0.6f};
		const auto at = [&](const int iX, const int iY, const int iZ) -> math::vec3 {
			return low + math::vec3{static_cast<float>(iX) * size, static_cast<float>(iY) * size,
									static_cast<float>(iZ) * size};
		};
		// The twelve edges of the cube: from each of four corners, the edges toward its three neighbours.
		for (const auto& [x, y, z]:
			 {std::array{0, 0, 0}, std::array{1, 1, 0}, std::array{1, 0, 1}, std::array{0, 1, 1}}) {
			for (const auto& [dx, dy, dz]: {std::array{1, 0, 0}, std::array{0, 1, 0}, std::array{0, 0, 1}}) {
				const int nx = dx != 0 ? 1 - x : x;
				const int ny = dy != 0 ? 1 - y : y;
				const int nz = dz != 0 ? 1 - z : z;
				appRenderer().get2D().drawLine(
						{.point1 = at(x, y, z), .point2 = at(nx, ny, nz), .color = color, .entityId = -1});
			}
		}
	}
}

}// namespace owl::nest::panel
