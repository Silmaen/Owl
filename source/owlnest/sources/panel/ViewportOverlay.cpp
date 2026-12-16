/**
 * @file ViewportOverlay.cpp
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
constexpr math::vec4 g_selectionColor{0.95f, 0.55f, 0.f, 1.f};

void drawTriggerIcons(const shared<scene::Scene>& iScene) {
	auto& textureLibrary = appRenderer().getTextureLibrary();
	for (const auto view = iScene->view<scene::component::Trigger, scene::component::Transform>();
		 const auto entity: view) {
		auto [trigger, tc] = view.get<scene::component::Trigger, scene::component::Transform>(entity);
		std::string iconName;
		switch (trigger.trigger.type) {
			case scene::SceneTrigger::TriggerType::Victory:
				iconName = "icons/triggers/victory";
				break;
			case scene::SceneTrigger::TriggerType::Death:
				iconName = "icons/triggers/death";
				break;
			case scene::SceneTrigger::TriggerType::Target:
				iconName = "icons/triggers/target";
				break;
			case scene::SceneTrigger::TriggerType::Teleport:
				iconName = "icons/triggers/teleport";
				break;
			case scene::SceneTrigger::TriggerType::Timer:
				iconName = "icons/triggers/timer";
				break;
			case scene::SceneTrigger::TriggerType::Interaction:
				iconName = "icons/triggers/interaction";
				break;
			case scene::SceneTrigger::TriggerType::LuaCallback:
				iconName = "icons/triggers/lua_callback";
				break;
		}
		if (!iconName.empty()) {
			if (const auto icon = textureLibrary.get(iconName); icon != nullptr) {
				const scene::Entity ent{entity, iScene.get()};
				math::Transform iconTransform = iScene->getWorldTransform(ent);
				iconTransform.translation().z() += 0.01f;
				iconTransform.scale() = {0.5f, 0.5f, 1.f};
				appRenderer().get2D().drawQuad({.transform = iconTransform,
												.color = {1.f, 1.f, 1.f, 0.7f},
												.texture = icon,
												.entityId = static_cast<int>(entity)});
			}
		}
	}
}

void drawPushWallOverlay(const shared<scene::Scene>& iScene, const scene::Entity& iSelected) {
	constexpr math::vec4 kPushwallOutline{0.25f, 0.85f, 0.35f, 1.f};
	constexpr math::vec4 kDestinationLine{0.95f, 0.85f, 0.25f, 1.f};
	// 1. Green outline around every pushwall.
	for (const auto view = iScene->view<scene::component::RaycastPushWall, scene::component::Transform>();
		 const auto entity: view) {
		const scene::Entity ent{entity, iScene.get()};
		math::Transform worldTransform = iScene->getWorldTransform(ent);
		worldTransform.scale().x() = 1.f;
		worldTransform.scale().y() = 1.f;
		appRenderer().get2D().drawRect(
				{.transform = worldTransform, .color = kPushwallOutline, .entityId = static_cast<int>(entity)});
	}
	// 2. Destination guide for the selected pushwall.
	if (iSelected && iSelected.hasComponent<scene::component::RaycastPushWall>()) {
		const auto& push = iSelected.getComponent<scene::component::RaycastPushWall>();
		const math::Transform wt = iScene->getWorldTransform(iSelected);
		const math::vec3 origin{wt.translation().x(), wt.translation().y(), wt.translation().z() + 0.03f};
		const math::vec3 dest{origin.x() + push.slideDirection.x() * push.slideDistance,
							  origin.y() + push.slideDirection.y() * push.slideDistance, origin.z()};
		appRenderer().get2D().drawLine({.point1 = origin,
										.point2 = dest,
										.color = kDestinationLine,
										.entityId = static_cast<int>(static_cast<uint32_t>(iSelected))});
		math::Transform circleTr;
		circleTr.translation() = dest;
		circleTr.scale() = math::vec3{0.2f, 0.2f, 1.f};
		appRenderer().get2D().drawCircle({.transform = circleTr,
										  .color = kDestinationLine,
										  .thickness = 0.5f,
										  .fade = 0.01f,
										  .entityId = static_cast<int>(static_cast<uint32_t>(iSelected))});
	}
}

void drawDoorOverlay(const shared<scene::Scene>& iScene, const scene::Entity& iSelected) {
	constexpr math::vec4 kDestinationLine{0.95f, 0.85f, 0.25f, 1.f};
	if (iSelected && iSelected.hasComponent<scene::component::RaycastDoor>()) {
		const auto& door = iSelected.getComponent<scene::component::RaycastDoor>();
		using OD = scene::component::RaycastDoor::OpeningDirection;
		float dx = 0.f;
		float dy = 0.f;
		switch (door.openingDirection) {
			case OD::East:
				dx = 1.f;
				break;
			case OD::West:
				dx = -1.f;
				break;
			case OD::North:
				dy = 1.f;
				break;
			case OD::South:
				dy = -1.f;
				break;
		}
		const math::Transform wt = iScene->getWorldTransform(iSelected);
		const math::vec3 origin{wt.translation().x(), wt.translation().y(), wt.translation().z() + 0.03f};
		const math::vec3 dest{origin.x() + dx, origin.y() + dy, origin.z()};
		appRenderer().get2D().drawLine({.point1 = origin,
										.point2 = dest,
										.color = kDestinationLine,
										.entityId = static_cast<int>(static_cast<uint32_t>(iSelected))});
		math::Transform circleTr;
		circleTr.translation() = dest;
		circleTr.scale() = math::vec3{0.2f, 0.2f, 1.f};
		appRenderer().get2D().drawCircle({.transform = circleTr,
										  .color = kDestinationLine,
										  .thickness = 0.5f,
										  .fade = 0.01f,
										  .entityId = static_cast<int>(static_cast<uint32_t>(iSelected))});
	}
}

// Translucent pill holding one cluster of viewport controls, anchored at a corner of the viewport.
auto beginOverlay(const std::string& iId, const ImVec2& iPos, const ImVec2& iPivot, const bool iNoInputs = false)
		-> bool {
	const auto& theme = gui::UiLayer::getTheme();
	ImGui::SetNextWindowPos(iPos, ImGuiCond_Always, iPivot);
	ImGuiWindowFlags flags = ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove |
							 ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoScrollbar |
							 ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoNav |
							 ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoSavedSettings |
							 ImGuiWindowFlags_NoDocking;
	if (iNoInputs)
		flags |= ImGuiWindowFlags_NoInputs;
	ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2{3.f, 3.f});
	ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2{2.f, 2.f});
	ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 7.f);
	ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 1.f);
	ImGui::PushStyleColor(ImGuiCol_WindowBg, gui::vec(gui::Theme::withAlpha(theme.surface1, 0.9f)));
	ImGui::PushStyleColor(ImGuiCol_Border, gui::vec(gui::Theme::withAlpha(theme.line, 0.8f)));
	return ImGui::Begin(iId.c_str(), nullptr, flags);
}

auto toPhase(const SceneDocument::State iState) -> PlayPhase {
	switch (iState) {
		case SceneDocument::State::Play:
			return PlayPhase::Play;
		case SceneDocument::State::Pause:
			return PlayPhase::Pause;
		case SceneDocument::State::Edit:
			break;
	}
	return PlayPhase::Edit;
}

// Screen rectangle of the current overlay window, to keep the game from seeing the clicks it takes.
auto currentOverlayRect() -> OverlayRect {
	const auto pos = ImGui::GetWindowPos();
	const auto size = ImGui::GetWindowSize();
	return {pos.x, pos.y, pos.x + size.x, pos.y + size.y};
}

void endOverlay() {
	ImGui::End();
	ImGui::PopStyleColor(2);
	ImGui::PopStyleVar(4);
}

void overlaySeparator() {
	ImGui::SameLine();
	const auto pos = ImGui::GetCursorScreenPos();
	const float height = ImGui::GetFrameHeight();
	ImGui::GetWindowDrawList()->AddLine({pos.x + 2.f, pos.y + 4.f}, {pos.x + 2.f, pos.y + height - 4.f},
										ImGui::GetColorU32(gui::vec(gui::UiLayer::getTheme().line)));
	ImGui::Dummy({5.f, height});
	ImGui::SameLine();
}
}// namespace

void Viewport::renderOverlay() const {
	OWL_PROFILE_FUNCTION()

	if (mp_document == nullptr)
		return;
	const auto& activeScene = mp_document->getActiveScene();
	if (!activeScene)
		return;

	if (mp_document->state() != SceneDocument::State::Edit) {
		// The running scene draws the overlay itself, with its own camera, once asked.
		activeScene->getNavigation().setDebugVisible(scene::nav::NavWorld::DebugSource::Editor,
													 m_parent != nullptr && m_parent->getSettings().showNavGraph);
		const scene::Entity camera = activeScene->getPrimaryCamera();
		// A scene played without a primary camera (an empty one) has no view to draw the overlay through.
		if (!camera)
			return;
		auto& cam = camera.getComponent<scene::component::Camera>().camera;
		cam.setTransform(activeScene->getWorldTransform(camera)());
		appRenderer().get2D().beginScene(cam);
	} else {
		appRenderer().get2D().beginScene(getActiveCamera());
	}

	if (mp_document->state() == SceneDocument::State::Edit) {
		// Draw selected entity outline
		if (const scene::Entity selectedEntity = m_parent != nullptr ? m_parent->getSelectedEntity() : scene::Entity{};
			selectedEntity && !isPiloted(selectedEntity)) {
			const math::Transform worldTransform = activeScene->getWorldTransform(selectedEntity);
			// The silhouette of the meshes of a selection is outlined by the scene render itself.
			const bool outlined =
					activeScene->getOutline() && activeScene->getOutline()->root == selectedEntity.getUUID();
			if (!outlined && selectedEntity.hasComponent<scene::component::Camera>() && showsCameraModels() &&
				m_cameraModel) {
				math::Transform rigid = worldTransform;
				rigid.scale() = {1.f, 1.f, 1.f};
				renderSelectionBox(rigid(), m_cameraModel->getGeometry());
			} else if (!outlined && (!selectedEntity.hasComponent<scene::component::Light>() || m_isometric)) {
				appRenderer().get2D().drawRect({.transform = worldTransform, .color = g_selectionColor});
				appRenderer().get2D().drawQuad(
						{.transform = worldTransform, .color = gui::Theme::withAlpha(g_selectionColor, 0.2f)});
			}
		}

		if (m_parent != nullptr && m_parent->getSettings().showGrid)
			renderGrid(resolveTranslationSnapStep(m_parent->getSettings(), findFirstTilemapInfo(activeScene.get())),
					   m_parent->getSettings().gridOnGround && !m_isometric &&
							   getViewProjection() == renderer::CameraEditor::Projection::Perspective);
		if (m_isometric) {
			renderIsometricCursor();
			renderNavigationOverlay(activeScene);
		}

		if (m_parent == nullptr || m_parent->getSettings().showTriggerIcons)
			drawTriggerIcons(activeScene);

		if (m_parent != nullptr && m_parent->getSettings().showCameraGizmos)
			renderCameraMarkers(activeScene);
		if (showsLightMarkers()) {
			renderLightMarkers(activeScene);
			renderParticleMarkers(activeScene);
		}
		renderBehaviourOverlays(activeScene);
		renderSplineOverlay(activeScene);
		renderWalkAreaOverlay(activeScene);
		renderJointOverlay(activeScene);
		renderWheelOverlay(activeScene);
		renderGravityOverlay(activeScene);
		renderPlanetCollisionOverlay(activeScene);
		renderSequenceOverlay(activeScene);
		renderSkeletonMarkers(activeScene);
		renderWorldCells(activeScene);

		const scene::Entity selectedForGizmo = m_parent != nullptr ? m_parent->getSelectedEntity() : scene::Entity{};
		drawReverbZoneMarkers(activeScene, selectedForGizmo);
		drawNavMarkers(activeScene, selectedForGizmo);
		drawPushWallOverlay(activeScene, selectedForGizmo);
		drawDoorOverlay(activeScene, selectedForGizmo);
	}

	appRenderer().get2D().endScene();
	// After the lines: the overlay ignores the depth, so a model drawn before would show the grid through it.
	if (mp_document->state() == SceneDocument::State::Edit && m_parent != nullptr &&
		m_parent->getSettings().showCameraGizmos && showsCameraModels())
		renderCameraModels(activeScene);
}

void Viewport::updateSelectionOutline(const shared<scene::Scene>& iScene) const {
	const scene::Entity selected = m_parent != nullptr ? m_parent->getSelectedEntity() : scene::Entity{};
	if (!selected || isPiloted(selected)) {
		iScene->setOutline(std::nullopt);
		return;
	}
	const auto root = static_cast<entt::entity>(selected);
	const auto meshes = iScene->view<scene::component::MeshRenderer>();
	const bool hasMesh = std::ranges::any_of(meshes, [&](const auto iHandle) -> bool {
		return meshes.get<scene::component::MeshRenderer>(iHandle).mesh && iScene->isInSubtree(iHandle, root);
	});
	iScene->setOutline(
			hasMesh ? std::optional{scene::Scene::Outline{.root = selected.getUUID(), .color = g_selectionColor}}
					: std::nullopt);
}

void Viewport::renderSelectionBox(const math::mat4& iWorld, const renderer::MeshGeometry& iGeometry) {
	const auto& lo = iGeometry.boundsMin;
	const auto& hi = iGeometry.boundsMax;
	std::array<math::vec3, 8> corners;
	for (size_t i = 0; i < corners.size(); ++i) {
		const math::vec4 corner{(i & 1u) != 0 ? hi.x() : lo.x(), (i & 2u) != 0 ? hi.y() : lo.y(),
								(i & 4u) != 0 ? hi.z() : lo.z(), 1.f};
		const math::vec4 world = iWorld * corner;
		corners[i] = {world.x(), world.y(), world.z()};
	}
	// The 12 edges join the corners whose indices differ by one bit.
	for (size_t a = 0; a < corners.size(); ++a) {
		for (const size_t bit: {1u, 2u, 4u}) {
			if ((a & bit) == 0)
				appRenderer().get2D().drawLine(
						{.point1 = corners[a], .point2 = corners[a | bit], .color = g_selectionColor});
		}
	}
}

void Viewport::renderToolsOverlay(const uint64_t iId, const float iMargin) {
	using gui::widgets::iconButton;
	auto& settings = m_parent->getSettings();
	const auto shortcut = [this](const char* iAction) -> std::string { return m_parent->getActionShortcut(iAction); };
	if (beginOverlay(std::format("##vpTools{:x}", iId), {m_lower.x() + iMargin, m_lower.y() + iMargin}, {0.f, 0.f})) {
		struct Tool {
			gui::Guizmo::Type type;
			const char* glyph;
			const char* name;
			const char* action;
			const char* description;
		};
		constexpr std::array tools{Tool{gui::Guizmo::Type::None, gui::icon::mousePointer2, "Select", "guizmo.none",
										"Click an entity to select it; no gizmo."},
								   Tool{gui::Guizmo::Type::Translation, gui::icon::move, "Move", "guizmo.translate",
										"Drag an axis to move the selection. Hold Ctrl to snap."},
								   Tool{gui::Guizmo::Type::Rotation, gui::icon::rotate3d, "Rotate", "guizmo.rotate",
										"Drag a ring to rotate the selection."},
								   Tool{gui::Guizmo::Type::Scale, gui::icon::scale3d, "Scale", "guizmo.scale",
										"Drag an axis to scale the selection."}};
		for (const auto& tool: tools) {
			const auto key = shortcut(tool.action);
			if (iconButton(tool.name, {.glyph = tool.glyph,
									   .tooltip = tool.name,
									   .shortcut = key.c_str(),
									   .description = tool.description,
									   .selected = m_gizmoType == tool.type}))
				setGuizmoType(tool.type);
			ImGui::SameLine();
		}
		overlaySeparator();
		if (iconButton("space", {.glyph = settings.gizmoWorldSpace ? gui::icon::globe : gui::icon::box,
								 .tooltip = settings.gizmoWorldSpace ? "World axes" : "Local axes",
								 .description = "Move along the world axes, or along the axes of the selection."}))
			settings.gizmoWorldSpace = !settings.gizmoWorldSpace;
		ImGui::SameLine();
		if (iconButton("snap", {.glyph = gui::icon::magnet,
								.tooltip = "Snap to grid",
								.description = "Moves snap to the grid step; Ctrl snaps while dragging anyway.",
								.selected = settings.snapEnabled}))
			settings.snapEnabled = !settings.snapEnabled;
		ImGui::SameLine();
		const auto& scene = mp_document->getActiveScene();
		const float step = resolveTranslationSnapStep(settings, findFirstTilemapInfo(scene ? scene.get() : nullptr));
		const auto stepText = std::format("{:g}", step);
		if (gui::widgets::button("snapStep",
								 {.label = stepText.c_str(),
								  .tooltip = "Snap step",
								  .description = "Presets from the tilemap cell when there is one, else world units."}))
			ImGui::OpenPopup("##snapStep");
		if (ImGui::BeginPopup("##snapStep")) {
			m_parent->renderSnapStepPopup();
			ImGui::EndPopup();
		}
		auto* previewSequence = findPreviewSequence();
		if (const auto selected = m_parent->getSelectedEntity();
			previewSequence != nullptr || (selected && selected.hasComponent<scene::component::SequencePlayer>())) {
			overlaySeparator();
			if (previewSequence != nullptr &&
				iconButton("lookThrough",
						   {.glyph = gui::icon::eye,
							.tooltip = "Look through the sequence",
							.description = "Show the sequence camera at the playhead of the Sequencer; turned off, "
										   "the view stays there to be moved and keyed.",
							.selected = previewSequence->isLookingThrough()}))
				previewSequence->setLookingThrough(!previewSequence->isLookingThrough());
			if (iconButton("keyFromView", {.glyph = gui::icon::camera,
										   .tooltip = "Key from view",
										   .description = "Write the pose of this view as a key at the playhead of the "
														  "Sequencer, on its selected camera track.",
										   .disabled = m_sequenceView}))
				std::ignore = addSequenceKeyFromView();
		}
	}
	endOverlay();
}

void Viewport::renderFrameChip(const uint64_t iId, const float iMargin) {
	const auto& theme = gui::UiLayer::getTheme();
	auto& settings = m_parent->getSettings();
	if (beginOverlay(std::format("##vpFps{:x}", iId), {m_lower.x() + iMargin, m_upper.y() - iMargin}, {0.f, 1.f})) {
		const auto& meter = m_parent->getFrameMeter();
		const auto gpu = meter.getGpuMs();
		gui::UiLayer::pushTextStyle(gui::TextStyle::Value);
		const auto text = std::format("{:.2f} ms CPU{}", meter.getWorkMs(),
									  gpu.has_value() ? std::format("  {:.2f} ms GPU", *gpu) : "");
		ImGui::AlignTextToFramePadding();
		ImGui::TextColored(gui::vec(theme.textMuted), " %s ", text.c_str());
		gui::UiLayer::popTextStyle();
		if (ImGui::IsItemClicked()) {
			settings.showStats = true;
			ImGui::SetWindowFocus(panelWindow::stats);
		}
		if (ImGui::BeginPopupContextItem("##fpsChipMenu")) {
			if (gui::widgets::menuItem({.label = "Hide the frame stats"}))
				settings.showFrameChip = false;
			ImGui::EndPopup();
		}
		gui::widgets::itemTooltip(
				"Frame stats", nullptr,
				std::format("Cost of a frame, the waits for the display excluded ({:.0f} fps displayed). Capped by the "
							"display, the CPU and the GPU lower their clocks, so a frame costs more than at full load: "
							"Stats > Measure at Full Load gives the real rate. Click to open the Stats panel, "
							"right-click to hide it (Show menu to bring it back).",
							meter.getDisplayFps())
						.c_str());
		addOverlayRect(currentOverlayRect());
	}
	endOverlay();
}

void Viewport::renderPlayNavigationToggle(const uint64_t iId, const float iMargin) {
	auto& settings = m_parent->getSettings();
	if (beginOverlay(std::format("##vpPlayShow{:x}", iId), {m_upper.x() - iMargin, m_upper.y() - iMargin},
					 {1.f, 1.f})) {
		if (gui::widgets::iconButton("playShow", {.glyph = gui::icon::eye,
												  .tooltip = "Navigation graph and routes",
												  .description = "Draw the road graph and the route of each "
																 "vehicle over the running scene.",
												  .selected = settings.showNavGraph}))
			settings.showNavGraph = !settings.showNavGraph;
		addOverlayRect(currentOverlayRect());
	}
	endOverlay();
}

void Viewport::renderOverlayToolbar() {
	if (mp_document == nullptr || m_parent == nullptr)
		return;
	using gui::widgets::iconButton;
	const auto& theme = gui::UiLayer::getTheme();
	const auto state = mp_document->state();
	const bool editing = state == SceneDocument::State::Edit;
	const auto id = static_cast<uint64_t>(mp_document->id());
	const float margin = 8.f;
	auto& settings = m_parent->getSettings();
	m_overlayCount = 0;
	m_playBanner.update(toPhase(state), ImGui::GetIO().DeltaTime);
	if (!editing)
		ImGui::GetWindowDrawList()->AddRect({m_lower.x() + 1.f, m_lower.y() + 1.f},
											{m_upper.x() - 1.f, m_upper.y() - 1.f},
											ImGui::GetColorU32(gui::vec(theme.play)), 0.f, 2.f);

	// Tools: gizmo mode and snap.
	if (editing)
		renderToolsOverlay(id, margin);

	// Playback, centred; while the scene runs it folds into a handle in the top-right corner.
	const bool collapsed = !editing && settings.playControlsCollapsed;
	renderPlayControls(collapsed);

	// View options, top-right.
	if (editing) {
		renderViewOverlay();
		renderPilotBanner();
		renderNavigationPopup();
	} else
		renderPlayBanner(collapsed);

	// Frame time chip, bottom-left (hidden from the Show menu or its own right-click menu).
	const bool frameChip = settings.showFrameChip;
	if (frameChip)
		renderFrameChip(id, margin);
	if (!editing && settings.showNetworkChip)
		renderNetworkChip(frameChip ? ImGui::GetFrameHeight() + 6.f : 0.f);

	// While the scene runs, the navigation overlay (graph and routes of the vehicles) is one toggle, bottom-right.
	if (!editing && m_isometric)
		renderPlayNavigationToggle(id, margin);
}

void Viewport::renderPlayControls(const bool iCollapsed) {
	using gui::widgets::iconButton;
	const auto& theme = gui::UiLayer::getTheme();
	const auto state = mp_document->state();
	const bool editing = state == SceneDocument::State::Edit;
	const auto id = static_cast<uint64_t>(mp_document->id());
	const float margin = 8.f;
	auto& settings = m_parent->getSettings();
	const auto shortcut = [this](const char* iAction) -> std::string { return m_parent->getActionShortcut(iAction); };
	const bool collapsed = iCollapsed;
	if (collapsed) {
		if (beginOverlay(std::format("##vpPlayHandle{:x}", id), {m_upper.x() - margin, m_lower.y() + margin},
						 {1.f, 0.f})) {
			const bool paused = state == SceneDocument::State::Pause;
			const auto key = shortcut("scene.play_controls");
			ImGui::PushStyleColor(ImGuiCol_Text, gui::vec(paused ? theme.textMuted : theme.play));
			if (iconButton("handle",
						   {.glyph = paused ? gui::icon::pause : gui::icon::play,
							.tooltip = paused ? "Paused: show the play controls" : "Playing: show the play controls",
							.shortcut = key.c_str(),
							.description = "Click to bring back Play, Pause, Step and Stop over the game."}))
				settings.playControlsCollapsed = false;
			ImGui::PopStyleColor();
			addOverlayRect(currentOverlayRect());
		}
		endOverlay();
	} else if (beginOverlay(std::format("##vpPlay{:x}", id), {(m_lower.x() + m_upper.x()) * 0.5f, m_lower.y() + margin},
							{0.5f, 0.f})) {
		const bool playing = state == SceneDocument::State::Play;
		const bool paused = state == SceneDocument::State::Pause;
		const auto recordKey = shortcut("scene.record");
		const bool recording = mp_document->isRecordingNextPlay();
		if (iconButton("record",
					   {.glyph = gui::icon::circleDot,
						.tooltip = recording ? "Recording the next Play" : "Record the next Play",
						.shortcut = recordKey.c_str(),
						.description = "Records the inputs of the Play session; Stop writes them to replays/ as a "
									   ".owlreplay, played again frame-exact from the Content Browser.",
						.selected = recording,
						.disabled = !editing}))
			std::ignore = m_parent->runAction("scene.record");
		ImGui::SameLine();
		const auto playKey = shortcut("scene.play");
		if (iconButton("play",
					   {.glyph = gui::icon::play,
						.tooltip = paused ? "Resume" : "Play",
						.shortcut = playKey.c_str(),
						.description = "Run the scene in the viewport; changes made while playing are reverted.",
						.selected = playing,
						.disabled = playing}))
			std::ignore = m_parent->runAction("scene.play");
		ImGui::SameLine();
		const auto pauseKey = shortcut("scene.pause");
		if (iconButton("pause", {.glyph = gui::icon::pause,
								 .tooltip = "Pause",
								 .shortcut = pauseKey.c_str(),
								 .selected = paused,
								 .disabled = !playing}))
			std::ignore = m_parent->runAction("scene.pause");
		ImGui::SameLine();
		const auto stepKey = shortcut("scene.step");
		if (iconButton("step", {.glyph = gui::icon::skipForward,
								.tooltip = "Step one frame",
								.shortcut = stepKey.c_str(),
								.disabled = !paused}))
			std::ignore = m_parent->runAction("scene.step");
		ImGui::SameLine();
		const auto stopKey = shortcut("scene.stop");
		if (iconButton("stop", {.glyph = gui::icon::square,
								.tooltip = "Stop",
								.shortcut = stopKey.c_str(),
								.description = "Leave the play mode and restore the scene.",
								.disabled = editing}))
			std::ignore = m_parent->runAction("scene.stop");
		if (!editing) {
			renderTimeline();
			renderReplayStatus();
		}
		if (!editing) {
			overlaySeparator();
			const auto key = shortcut("scene.play_controls");
			if (iconButton("fold", {.glyph = gui::icon::chevronUp,
									.tooltip = "Hide the play controls",
									.shortcut = key.c_str(),
									.description = "Folds the controls into a small handle in the corner, so they "
												   "never cover the game."}))
				settings.playControlsCollapsed = true;
		}
		addOverlayRect(currentOverlayRect());
	}
	if (!collapsed)
		endOverlay();
}

void Viewport::renderTimeline() {
	const uint64_t count = mp_document->getTimelineFrameCount();
	if (count == 0) {
		m_scrubFrame.reset();
		return;
	}
	uint64_t frame = m_scrubFrame.value_or(mp_document->isSeeking() ? mp_document->getSeekTarget()
																	: mp_document->getTimelineFrame());
	constexpr uint64_t first = 0;
	const auto label = std::format("{:.1f} s / {:.1f} s", mp_document->getTimelineSeconds(frame),
								   mp_document->getTimelineSeconds(count));
	overlaySeparator();
	ImGui::SetNextItemWidth(ImGui::GetFontSize() * 14.f);
	if (ImGui::SliderScalar("##timeline", ImGuiDataType_U64, &frame, &first, &count, label.c_str()))
		m_scrubFrame = frame;
	if (ImGui::IsItemDeactivated() && m_scrubFrame) {
		std::ignore = mp_document->seek(*m_scrubFrame);
		m_scrubFrame.reset();
	}
	const auto rewindKey = m_parent->getActionShortcut("scene.rewind");
	ImGui::SetItemTooltip("Timeline of the Play session (%s: back one second). Drag it to rewind or fast-forward: the "
						  "frames are simulated again with the recorded inputs, then the game pauses there; Play or "
						  "Step goes on from that frame and drops what came after.",
						  rewindKey.c_str());
}

void Viewport::renderReplayStatus() const {
	const auto& theme = gui::UiLayer::getTheme();
	const auto& activeScene = mp_document->getActiveScene();
	if (!activeScene)
		return;
	const auto& progress = activeScene->getReplayProgress();
	std::string label;
	math::vec4 colour = theme.textMuted;
	if (mp_document->isSeeking()) {
		label = std::format("Rewinding {} / {}", mp_document->getTimelineFrame(), mp_document->getSeekTarget());
		colour = theme.play;
	} else if (progress.divergedFrame.has_value()) {
		label = std::format("Replay diverged at frame {}", *progress.divergedFrame);
		colour = theme.warning;
	} else if (mp_document->isOnTimeline()) {
		label = "Rewound: Play or Step goes on from here";
	} else if (activeScene->isRecordingReplay() && mp_document->isRecordingNextPlay()) {
		label = std::format("{} REC", gui::icon::circleDot);
		colour = theme.error;
	} else if (progress.frameCount > 0) {
		if (progress.finished) {
			label = "Replay done, live input";
			colour = theme.success;
		} else {
			label = std::format("Replay {} / {}", progress.frame, progress.frameCount);
			colour = theme.play;
		}
	}
	if (label.empty())
		return;
	ImGui::SameLine();
	ImGui::AlignTextToFramePadding();
	ImGui::TextColored(gui::vec(colour), " %s", label.c_str());
}

void Viewport::renderNetworkChip(const float iAbove) {
	if (!app::Application::instanced() || !app::Application::get().getEngineContext().hasNetworkSession())
		return;
	const auto& stats = app::Application::get().getEngineContext().getNetworkSession().getStats();
	if (stats.role == network::NetRole::Offline)
		return;
	const auto& theme = gui::UiLayer::getTheme();
	const float margin = 8.f;
	const auto id = static_cast<uint64_t>(mp_document->id());
	if (beginOverlay(std::format("##vpNet{:x}", id), {m_lower.x() + margin, m_upper.y() - margin - iAbove},
					 {0.f, 1.f})) {
		gui::UiLayer::pushTextStyle(gui::TextStyle::Value);
		const auto text = std::format(
				"{} {}  {} players  {} ms  {:.1f} / {:.1f} kB/s  {} entities{}", gui::icon::globe,
				stats.role == network::NetRole::Host ? "Host" : "Client", stats.players, stats.roundTripMs,
				stats.sentPerSecond / 1000.f, stats.receivedPerSecond / 1000.f, stats.replicatedEntities,
				stats.desyncTick.has_value() ? std::format("  desync at {}", *stats.desyncTick) : std::string{});
		ImGui::AlignTextToFramePadding();
		ImGui::TextColored(gui::vec(stats.desyncTick.has_value() ? theme.error : theme.textMuted), " %s ",
						   text.c_str());
		gui::UiLayer::popTextStyle();
		gui::widgets::itemTooltip(
				"Network stats", nullptr,
				"The session of this Play: round trip, bytes sent and received per second, replicated "
				"entities. Scene > Show > Network for the players and the simulated link.");
		addOverlayRect(currentOverlayRect());
	}
	endOverlay();
}

void Viewport::renderPlayBanner(const bool iCollapsed) {
	const auto& theme = gui::UiLayer::getTheme();
	const auto state = mp_document->state();
	const auto id = static_cast<uint64_t>(mp_document->id());
	const float margin = 8.f;
	const bool collapsed = iCollapsed;
	if (!m_playBanner.visible())
		return;
	{
		// Brief, non-interactive message when Play or Pause starts; the state stays readable on the handle.
		const float y = collapsed ? margin : margin * 2.f + ImGui::GetFrameHeight() + 6.f;
		ImGui::PushStyleVar(ImGuiStyleVar_Alpha, m_playBanner.alpha());
		if (beginOverlay(std::format("##vpPlaying{:x}", id), {(m_lower.x() + m_upper.x()) * 0.5f, m_lower.y() + y},
						 {0.5f, 0.f}, true)) {
			ImGui::AlignTextToFramePadding();
			ImGui::TextColored(gui::vec(theme.play), " %s ", gui::icon::play);
			ImGui::SameLine();
			gui::UiLayer::pushTextStyle(gui::TextStyle::Label);
			ImGui::AlignTextToFramePadding();
			ImGui::TextUnformatted(state == SceneDocument::State::Pause ? "Paused" : "Playing");
			ImGui::SameLine();
			ImGui::AlignTextToFramePadding();
			ImGui::TextColored(gui::vec(theme.textMuted), "%s", "— changes are reverted on Stop ");
			gui::UiLayer::popTextStyle();
		}
		endOverlay();
		ImGui::PopStyleVar();
	}
}

void Viewport::renderCameraPreviewInset() {
	if (m_previewEntity == core::UUID{0} || !m_previewFramebuffer || mp_document == nullptr)
		return;
	const auto& scene = mp_document->getActiveScene();
	const scene::Entity camera = scene ? scene->findEntityByUUID(m_previewEntity) : scene::Entity{};
	const auto texture = gui::imTexture(m_previewFramebuffer, 0);
	if (!camera || !texture.has_value())
		return;
	// Above the view-cube of `renderCameraGizmo` (its side and margin).
	constexpr float cubeSide = 78.f;
	constexpr float margin = 10.f;
	if (beginOverlay(std::format("##vpPreview{:x}", static_cast<uint64_t>(mp_document->id())),
					 {m_upper.x() - margin, m_upper.y() - margin - cubeSide - 6.f}, {1.f, 1.f})) {
		ImGui::AlignTextToFramePadding();
		ImGui::TextUnformatted(std::format("{}  {}", gui::icon::video, camera.getName()).c_str());
		ImGui::SameLine();
		if (gui::widgets::iconButton("pilotPreview", {.glyph = gui::icon::move3d,
													  .tooltip = "Pilot Camera",
													  .description = "Render the view through this camera and move "
																	 "it with the view."}))
			pilotSelectedCamera();
		const auto size = m_previewFramebuffer->getSpecification().size;
		ImGui::Image(texture.value(), {static_cast<float>(size.x()), static_cast<float>(size.y())},
					 gui::vec(m_previewFramebuffer->getLowerData()), gui::vec(m_previewFramebuffer->getUpperData()));
	}
	endOverlay();
}

void Viewport::renderPilotBanner() {
	if (!m_pilot.isActive() || mp_document == nullptr || !mp_document->getActiveScene())
		return;
	const scene::Entity camera = mp_document->getActiveScene()->findEntityByUUID(m_pilot.getEntity());
	if (!camera)
		return;
	constexpr float margin = 8.f;
	if (beginOverlay(std::format("##vpPilot{:x}", static_cast<uint64_t>(mp_document->id())),
					 {(m_lower.x() + m_upper.x()) * 0.5f, m_upper.y() - margin}, {0.5f, 1.f})) {
		ImGui::AlignTextToFramePadding();
		ImGui::TextUnformatted(std::format("{}  Piloting {}", gui::icon::video, camera.getName()).c_str());
		ImGui::SameLine();
		if (gui::widgets::button("stopPilot", {.glyph = gui::icon::logOut,
											   .label = "Stop",
											   .tooltip = "Stop piloting",
											   .description = "Put the editor view back where it was before."}))
			stopPiloting();
	}
	endOverlay();
}

void Viewport::renderProjectionButton() {
	using Projection = renderer::CameraEditor::Projection;
	const bool ortho = getViewProjection() == Projection::Orthographic;
	if (m_isometric) {
		std::ignore = gui::widgets::button(
				"projection",
				{.glyph = gui::icon::grid3x3,
				 .label = "Iso",
				 .tooltip = "Isometric view",
				 .description = "The scene draws an isometric layer: the 2:1 dimetric view is locked. "
								"Pan with the middle or right drag (or the left drag outside the Standard "
								"mode), zoom by powers of two with the wheel.",
				 .disabled = true});
	} else if (gui::widgets::button("projection",
									{.glyph = ortho ? gui::icon::square : gui::icon::cuboid,
									 .label = ortho ? "2D" : "3D",
									 .tooltip = "View",
									 .description = "2D: orthographic front view of the scene plane. 3D: "
													"perspective, orbit with Ctrl + left drag or the Orbit "
													"mode."}))
		ImGui::OpenPopup("##projection");
	if (ImGui::BeginPopup("##projection")) {
		if (gui::widgets::menuItem({.glyph = ortho ? gui::icon::check : nullptr, .label = "2D Orthographic"}))
			setViewProjection(Projection::Orthographic);
		if (gui::widgets::menuItem({.glyph = ortho ? nullptr : gui::icon::check, .label = "3D Perspective"}))
			setViewProjection(Projection::Perspective);
		ImGui::EndPopup();
	}
}

void Viewport::renderShowMenu(EditorSettings& ioSettings) {
	if (!ImGui::BeginPopup("##show"))
		return;
	const auto option = [](const char* iLabel, bool& ioFlag) -> void {
		if (gui::widgets::menuItem({.glyph = ioFlag ? gui::icon::check : nullptr, .label = iLabel}))
			ioFlag = !ioFlag;
	};
	gui::widgets::menuHeader("Show");
	option("Grid", ioSettings.showGrid);
	option("Grid on the ground (3D)", ioSettings.gridOnGround);
	option("Camera markers", ioSettings.showCameraGizmos);
	option("Camera preview", ioSettings.showCameraPreview);
	option("Trigger icons", ioSettings.showTriggerIcons);
	option("HUD", ioSettings.showHud);
	option("Frame stats", ioSettings.showFrameChip);
	option("Network stats (networked Play)", ioSettings.showNetworkChip);
	if (m_isometric)
		option("Navigation graph and routes", ioSettings.showNavGraph);
	ImGui::Separator();
	gui::widgets::menuHeader("Colour vision preview");
	for (const auto& [deficiency, label]:
		 {std::pair{renderer::ColorDeficiency::None, "Typical vision"},
		  std::pair{renderer::ColorDeficiency::Protanopia, "Protanopia (no red cones)"},
		  std::pair{renderer::ColorDeficiency::Deuteranopia, "Deuteranopia (no green cones)"},
		  std::pair{renderer::ColorDeficiency::Tritanopia, "Tritanopia (no blue cones)"}}) {
		if (gui::widgets::menuItem(
					{.glyph = m_colorVisionPreview == deficiency ? gui::icon::check : nullptr, .label = label}))
			m_colorVisionPreview = deficiency;
	}
	ImGui::Separator();
	ImGui::SetNextItemWidth(160.f);
	ImGui::SliderFloat("Editor ambient", &ioSettings.editorAmbient, 0.f, 2.f, "%.2f");
	gui::widgets::itemTooltip("Editor ambient", nullptr,
							  "Grey light added to every lit 3D surface in Edit mode only, to work in dark "
							  "places; Play shows the scene's own lighting.");
	ImGui::EndPopup();
}

void Viewport::renderViewOverlay() {
	using gui::widgets::iconButton;
	const auto id = static_cast<uint64_t>(mp_document->id());
	constexpr float margin = 8.f;
	auto& settings = m_parent->getSettings();
	if (beginOverlay(std::format("##vpView{:x}", id), {m_upper.x() - margin, m_lower.y() + margin}, {1.f, 0.f})) {
		renderProjectionButton();
		ImGui::SameLine();
		renderNavigationButtons(settings);
		ImGui::SameLine();
		if (iconButton("show",
					   {.glyph = gui::icon::eye,
						.tooltip = "Show",
						.description =
								"Grid, camera markers, trigger icons, the HUD, the colour vision preview and the "
								"editor ambient light."}))
			ImGui::OpenPopup("##show");
		renderShowMenu(settings);
		if (m_isometric) {
			ImGui::SameLine();
			if (iconButton("navTool",
						   {.glyph = gui::icon::signpost,
							.tooltip = "Navigation tool",
							.description = "Edit one-way roads, closed sides and slower cells on the graph. Click an "
										   "arrow of a cell edge to cycle two-way, exit only, enter only, closed; "
										   "right-click a cell to set its cost.",
							.selected = m_navTool.active})) {
				m_navTool.toggle(settings.showNavGraph);
			}
		}
		ImGui::SameLine();
		const auto frameKey = m_parent->getActionShortcut("view.frameSelection");
		if (iconButton("frame", {.glyph = gui::icon::focus,
								 .tooltip = "Frame selection",
								 .shortcut = frameKey.c_str(),
								 .description = "Centre the view on the selected entity.",
								 .disabled = !m_parent->getSelectedEntity()}))
			frameSelection();
		ImGui::SameLine();
		if (iconButton("camera", {.glyph = gui::icon::video,
								  .tooltip = "Camera",
								  .description = "Reset the view, look along an axis, frame the scene or move onto the "
												 "selected camera."}))
			ImGui::OpenPopup("##camera");
		if (ImGui::BeginPopup("##camera")) {
			renderCameraMenu();
			ImGui::EndPopup();
		}
		ImGui::SameLine();
		if (iconButton("stats", {.glyph = gui::icon::gauge,
								 .tooltip = "Frame stats",
								 .description = "Show the Stats panel: frame time, renderer and GPU counters.",
								 .selected = settings.showStats}))
			settings.showStats = !settings.showStats;
	}
	endOverlay();
}

void Viewport::renderNavigationButtons(EditorSettings& ioSettings) {
	struct ModeButton {
		ViewNavigationMode mode;
		const char* id;
		const char* glyph;
		const char* tooltip;
	};
	constexpr std::array buttons{
			ModeButton{.mode = ViewNavigationMode::Standard,
					   .id = "navStandard",
					   .glyph = gui::icon::mousePointer2,
					   .tooltip = "Standard navigation"},
			ModeButton{.mode = ViewNavigationMode::Orbit,
					   .id = "navOrbit",
					   .glyph = gui::icon::orbit,
					   .tooltip = "Orbit"},
			ModeButton{.mode = ViewNavigationMode::Fly, .id = "navFly", .glyph = gui::icon::plane, .tooltip = "Fly"},
			ModeButton{.mode = ViewNavigationMode::Pan, .id = "navPan", .glyph = gui::icon::hand, .tooltip = "Pan"}};
	for (const auto& [mode, buttonId, glyph, tooltip]: buttons) {
		const auto shortcut = m_parent->getActionShortcut(getActionId(mode));
		if (gui::widgets::iconButton(buttonId, {.glyph = glyph,
												.tooltip = tooltip,
												.shortcut = shortcut.c_str(),
												.description = getHelp(mode),
												.selected = ioSettings.viewNavigation == mode}))
			ioSettings.viewNavigation = mode;
		ImGui::SameLine();
	}
	const bool canFly = !m_isometric && getViewProjection() == renderer::CameraEditor::Projection::Perspective;
	if (gui::widgets::iconButton(
				"flySpeed", {.glyph = gui::icon::rabbit,
							 .tooltip = "Fly speed",
							 .description = "Speed of W A S D, Q and E while a drag looks around (the wheel changes it "
											"during the flight); Shift flies three times faster.",
							 .disabled = !canFly}))
		ImGui::OpenPopup("##flySpeed");
	if (ImGui::BeginPopup("##flySpeed")) {
		gui::widgets::menuHeader("Fly speed");
		ImGui::Dummy({ImGui::GetFontSize() * 16.f, 0.f});
		if (gui::widgets::beginProperties("##flySpeedGrid")) {
			if (gui::widgets::propertyFloat("Speed", ioSettings.cameraFlySpeed, g_defaultCameraFlySpeed, 0.1f,
											"%.1f units/s", "From 0.1 to 100 units/s; Shift flies three times faster."))
				ioSettings.cameraFlySpeed = std::clamp(ioSettings.cameraFlySpeed, 0.1f, 100.f);
			gui::widgets::endProperties();
		}
		ImGui::EndPopup();
	}
}

void Viewport::resetView() {
	if (m_isometric) {
		m_isoCamera.setTarget({0.f, 0.f, 0.f});
		m_isoCamera.setZoomLevel(0);
		return;
	}
	m_editorCamera.resetView();
}

}// namespace owl::nest::panel
