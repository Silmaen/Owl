/**
 * @file Viewport.cpp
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
#include <scene/component/Planet.h>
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
// How far the editor sees in a scene holding planets: as far as their game cameras, kilometres away.
constexpr float g_planetFarClip = 1.e10f;

auto editorFarClipOf(const scene::Scene& iScene) -> float {
	return iScene.view<scene::component::Planet>().empty() ? 0.f : g_planetFarClip;
}

// Time a seek re-simulates per editor frame, so the editor stays responsive while it rewinds.
constexpr std::chrono::microseconds g_SeekBudget{25000};

auto makeWindowTitle(const SceneDocument& iDoc, const EditorLayer* iParent) -> std::string {
	std::string base;
	if (iParent != nullptr)
		base = iParent->getDocumentManager().displayTitleFor(&iDoc);
	if (base.empty())
		base = iDoc.title();
	return documentWindowTitle(DocumentType::Scene, base, static_cast<uint64_t>(iDoc.id()));
}

auto snapToTilemapCellCenter(const math::vec3& iWorldTranslation, const TilemapSnapInfo& iTilemap, const float iStep)
		-> math::vec3 {
	const float offsetX = (iTilemap.width % 2 == 0) ? iTilemap.cellSize * 0.5f : 0.f;
	const float offsetY = (iTilemap.height % 2 == 0) ? iTilemap.cellSize * 0.5f : 0.f;
	const float relX = iWorldTranslation.x() - iTilemap.worldTranslation.x() - offsetX;
	const float relY = iWorldTranslation.y() - iTilemap.worldTranslation.y() - offsetY;
	const float kX = std::round(relX / iStep);
	const float kY = std::round(relY / iStep);
	return math::vec3{
			iTilemap.worldTranslation.x() + offsetX + kX * iStep,
			iTilemap.worldTranslation.y() + offsetY + kY * iStep,
			iWorldTranslation.z(),
	};
}

auto toParentSpace(const shared<scene::Scene>& iScene, const scene::Entity& iEntity, const math::mat4& iWorld)
		-> math::mat4 {
	const auto& hierarchy = iEntity.getComponent<scene::component::Hierarchy>();
	if (hierarchy.parentId == core::UUID{0})
		return iWorld;
	if (const auto parent = iScene->findEntityByUUID(hierarchy.parentId); parent) {
		const math::mat4 parentWorldInv = math::inverse(iScene->getWorldTransform(parent)());
		return parentWorldInv * iWorld;
	}
	return iWorld;
}

void snapToTilemapAfterDrag(const shared<scene::Scene>& iScene, const scene::Entity& iEntity,
							scene::component::Transform& ioTransform, const auto& iTilemapInfo,
							const EditorSettings& iSettings) {
	const math::Transform worldT = iScene->getWorldTransform(iEntity);
	const float effectiveStep = std::max(0.0001f, iTilemapInfo.cellSize * iSettings.snapMultiplier);
	const math::vec3 snappedWorld = snapToTilemapCellCenter(worldT.translation(), iTilemapInfo, effectiveStep);
	if (snappedWorld == worldT.translation())
		return;
	const math::Transform targetWorld{snappedWorld, worldT.rotation(), worldT.scale()};
	const math::Transform newLocal{toParentSpace(iScene, iEntity, targetWorld())};
	ioTransform.transform.translation() = newLocal.translation();
}
}// namespace

namespace detail {
auto findFirstTilemapInfo(const scene::Scene* iScene) -> std::optional<TilemapSnapInfo> {
	if (iScene == nullptr)
		return std::nullopt;
	const auto view = iScene->view<scene::component::Tilemap>();
	for (const auto entity: view) {
		const auto& tilemap = view.get<scene::component::Tilemap>(entity);
		if (!tilemap.asset)
			continue;
		const scene::Entity sceneEntity{entity, const_cast<scene::Scene*>(iScene)};
		TilemapSnapInfo info;
		info.worldTranslation = iScene->getWorldTransform(sceneEntity).translation();
		info.cellSize = std::max(0.0001f, tilemap.asset->cellSize);
		info.width = std::max(1u, tilemap.asset->width);
		info.height = std::max(1u, tilemap.asset->height);
		return info;
	}
	return std::nullopt;
}
}// namespace detail

Viewport::Viewport() : BasePanel{"SceneView"} {}

Viewport::~Viewport() = default;

void Viewport::setDocument(SceneDocument* iDocument) {
	mp_document = iDocument;
	if (iDocument != nullptr) {
		// Stable ImGui id (after ###) so ImGui preserves dock state across renames.
		m_name = makeWindowTitle(*iDocument, m_parent);
	} else {
		m_name = "SceneView";
	}
}

void Viewport::onRender() {
	if (mp_document == nullptr) {
		BasePanel::onRender();
		return;
	}

	m_name = makeWindowTitle(*mp_document, m_parent);

	ImGuiWindowFlags flags =
			ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse | ImGuiWindowFlags_NoCollapse;
	if (mp_document->isDirty())
		flags |= ImGuiWindowFlags_UnsavedDocument;

	if (const auto dockspaceId = ImGui::GetID("OwlDockSpace");
		const auto* centralNode = ImGui::DockBuilderGetCentralNode(dockspaceId))
		ImGui::SetNextWindowDockID(centralNode->ID, ImGuiCond_FirstUseEver);

	ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2{0, 0});
	const bool visible = ImGui::Begin(m_name.c_str(), &m_pOpen, flags);
	m_visible = visible;
	if (m_parent != nullptr)
		m_parent->renderDocumentTabMenu(*mp_document);
	m_focused = ImGui::IsWindowFocused();
	m_hovered = ImGui::IsWindowHovered();
	app::Application::get().getImGuiLayer()->blockEvents(!m_focused && !m_hovered);

	// Focus transition → this viewport's document becomes the active document.
	if (m_focused && !m_wasFocused && m_parent != nullptr)
		m_parent->getDocumentManager().setActive(mp_document);
	m_wasFocused = m_focused;

	if (visible) {
		const auto cursor = ImGui::GetCursorScreenPos();
		const auto avail = ImGui::GetContentRegionAvail();
		const float safeW = std::max(0.f, avail.x);
		const float safeH = std::max(0.f, avail.y);
		m_lower = {cursor.x, cursor.y};
		m_upper = {cursor.x + safeW, cursor.y + safeH};
		m_size = {static_cast<uint32_t>(safeW), static_cast<uint32_t>(safeH)};
		if (mp_document->isHudEditing())
			mp_document->getHudEditor().onRender(*mp_document);
		else
			onRenderInternal();
	}
	ImGui::End();
	ImGui::PopStyleVar();
}

void Viewport::attach() {
	const renderer::gpu::FramebufferSpecification specs{
			.size = {1280, 720},
			.attachments =
					{
							{.format = renderer::gpu::AttachmentSpecification::Format::Surface,
							 .tiling = renderer::gpu::AttachmentSpecification::Tiling::Optimal},
							{.format = renderer::gpu::AttachmentSpecification::Format::RedInteger,
							 .tiling = renderer::gpu::AttachmentSpecification::Tiling::Optimal},
							{.format = renderer::gpu::AttachmentSpecification::Format::Depth32F,
							 .tiling = renderer::gpu::AttachmentSpecification::Tiling::Optimal},
					},
			.samples = 1,
			.swapChainTarget = false,
			.debugName = "editor"};
	m_framebuffer = renderer::gpu::Framebuffer::create(appRenderer().getDevice(), specs);
	m_editorCamera = renderer::CameraEditor(30.0f, 1.778f, 0.1f, 1000.0f);
}

void Viewport::detach() {
	OWL_DEBUG("Viewport: Framebuffer released.")
	m_framebuffer.reset();
	m_previewFramebuffer.reset();
}

void Viewport::onUpdate(const core::Timestep& iTimeStep) {
	OWL_PROFILE_FUNCTION()

	if (mp_document == nullptr)
		return;
	const auto& activeScene = mp_document->getActiveScene();
	if (!activeScene)
		return;
	if (mp_document->isHudEditing()) {
		mp_document->getHudEditor().onUpdate(*mp_document->getEditorScene());
		return;
	}

	// resize frame buffer if needed.
	if (const auto spec = m_framebuffer->getSpecification(); getSize().surface() > 0 && getSize() != spec.size) {
		m_framebuffer->resize(getSize());
		m_editorCamera.setViewportSize(getSize());
	}
	activeScene->onViewportResize(getSize());

	if (mp_document->state() == SceneDocument::State::Edit)
		updateIsometricMode(activeScene);
	if (m_pilot.isActive() && (mp_document->state() != SceneDocument::State::Edit || m_isometric))
		stopPiloting();
	if (m_parent != nullptr)
		m_viewNav.mode = m_parent->getSettings().viewNavigation;
	if (m_parent != nullptr)
		m_navTool.sync(m_parent->getSettings().showNavGraph,
					   mp_document->state() == SceneDocument::State::Edit && m_isometric);
	if (mp_document->state() == SceneDocument::State::Edit && m_isometric) {
		if (isHovered())
			handleIsometricInput();
		updateIsometricCursor(activeScene);
		pickNavigationCells();
		handleNavigationTool(activeScene);
	} else if (mp_document->state() == SceneDocument::State::Edit) {
		updateEditorCamera(activeScene, iTimeStep);
	}

	// A viewport hidden behind another tab draws nothing; a running scene still steps.
	if (!m_visible && (m_parent == nullptr || !m_parent->rendersHiddenViewports())) {
		if (mp_document->state() == SceneDocument::State::Play) {
			activeScene->onUpdateRuntime(iTimeStep, /*iRender=*/false);
			handleRuntimeRequests(activeScene);
		}
		return;
	}

	// Render
	m_framebuffer->bind();
	appRenderer().getDevice().setClearColor({0.1f, 0.1f, 0.1f, 1});
	appRenderer().getDevice().clear();

	// Get Mouse position.
	auto [mx, my] = ImGui::GetMousePos();
	mx -= m_lower.x();
	my -= m_lower.y();
	const math::vec2 viewportSizeInternal = m_upper - m_lower;
	if (appRenderer().getDevice().getApi() == renderer::gpu::RenderAPI::Type::OpenGL)
		my = viewportSizeInternal.y() - my;
	const int mouseX = static_cast<int>(mx);
	const int mouseY = static_cast<int>(my);

	// Clear our entity ID attachment to -1
	m_framebuffer->clearAttachment(1, -1);

	if (mp_document->state() != SceneDocument::State::Play)
		releaseStrandedCursor();

	activeScene->setColorVisionPreview(
			{.deficiency = m_colorVisionPreview, .mode = renderer::ColorVisionMode::Simulate, .strength = 1.f});
	switch (mp_document->state()) {
		case SceneDocument::State::Edit:
			{
				handleVoxelBrush(activeScene);
				if (m_parent != nullptr) {
					const float ambient = m_parent->getSettings().editorAmbient;
					activeScene->setEditorAmbient({ambient, ambient, ambient});
					activeScene->setEditorHudVisible(m_parent->getSettings().showHud);
				}
				followWorldOrigin(*activeScene);
				m_editorCamera.setPerspectiveFarClip(editorFarClipOf(*activeScene));
				updateSelectionOutline(activeScene);
				activeScene->onUpdateEditor(iTimeStep, getActiveCamera());
				break;
			}
		case SceneDocument::State::Play:
			updatePlay(activeScene, iTimeStep, {mx, my}, viewportSizeInternal);
			break;
		case SceneDocument::State::Pause:
			{
				if (mp_document->isSeeking()) {
					std::ignore = mp_document->advanceSeek(g_SeekBudget);
					mp_document->getActiveScene()->onRenderRuntime();
				} else if (mp_document->consumeStepRequest()) {
					// One step of Pause is one simulation tick, whatever the frame duration.
					activeScene->onUpdateRuntime(activeScene->getSimulationClock().getStepTimestep());
					mp_document->handleTeleportRequest(getSize());
				} else {
					activeScene->onRenderRuntime();
				}
				break;
			}
	}

	if (mouseX >= 0 && mouseY >= 0 && mouseX < static_cast<int>(viewportSizeInternal.x()) &&
		mouseY < static_cast<int>(viewportSizeInternal.y())) {
		// The pick may lag a frame or two (OpenGL reads asynchronously): the entity can be gone since.
		const int pixelData = m_framebuffer->readPixel(1, mouseX, mouseY);
		const auto handle = static_cast<entt::entity>(pixelData);
		m_hoveredEntity = pixelData == -1 || !activeScene->isValid(handle) ? scene::Entity()
																		   : scene::Entity(handle, activeScene.get());
		mp_hoveredScene = activeScene.get();
	}
	renderOverlay();

	m_framebuffer->unbind();
	renderCameraPreview(activeScene);
}

void Viewport::updateEditorCamera(const shared<scene::Scene>& iScene, const core::Timestep& iTimeStep) {
	if (m_parent != nullptr) {
		const auto& settings = m_parent->getSettings();
		m_editorCamera.setNavigation({.rotate = static_cast<float>(settings.cameraRotatePercent) / 100.f,
									  .pan = static_cast<float>(settings.cameraPanPercent) / 100.f,
									  .zoom = static_cast<float>(settings.cameraZoomPercent) / 100.f,
									  .invertY = settings.cameraInvertY,
									  .deadZone = static_cast<float>(settings.cameraDeadZone),
									  .mouseLook = !m_parent->getVoxelBrush().active,
									  .leftDrag = m_viewNav.getActiveLeftDrag()});
		m_editorCamera.setFlySpeed(settings.cameraFlySpeed);
	}
	if (const bool sequenceView = updateSequenceView(iScene); !sequenceView && m_pilot.isActive())
		updatePilot(iScene, iTimeStep);
	else if (!sequenceView && isHovered())
		m_editorCamera.onUpdate(iTimeStep, appInput());
	// The wheel sets the fly speed during a flight: the setting follows it.
	if (m_parent != nullptr)
		m_parent->getSettings().cameraFlySpeed = m_editorCamera.getFlySpeed();
}

void Viewport::releaseStrandedCursor() {
	// Never leave the cursor captured or hidden outside Play (e.g. after Stop), or it would be stuck in the editor.
	if (mp_document->state() != SceneDocument::State::Play) {
		m_cursorCapture.reset();
		if (app::Application::get().getWindow().getCursorMode() != window::CursorMode::Normal) {
			app::Application::get().getWindow().setCursorMode(window::CursorMode::Normal);
			ImGui::GetIO().ConfigFlags &= ~ImGuiConfigFlags_NoMouseCursorChange;
		}
	}
}

void Viewport::updatePlay(const shared<scene::Scene>& iScene, const core::Timestep& iTimeStep, const math::vec2& iMouse,
						  const math::vec2& iViewportSize) {
	const float mx = iMouse.x();
	const float my = iMouse.y();
	const auto& viewportSizeInternal = iViewportSize;
	// Click to capture the cursor (hidden/locked), Esc to free; no focus/hover release (the captured cursor's unbounded virtual position would read as "left the viewport" and cancel capture every frame). NoMouseCursorChange stops ImGui from re-showing the cursor while captured.
	auto& window = app::Application::get().getWindow();
	const auto cursorMode = window.getCursorMode();
	// Capture ends when the scene stops wanting it; the game cursor hides the system one on the game only.
	const auto nextMode = m_cursorCapture.next(
			cursorMode, iScene->wantsCursorCapture(), m_hovered && ImGui::IsMouseClicked(ImGuiMouseButton_Left),
			appInput().isKeyPressed(input::key::Escape), m_hovered && iScene->wantsCursorHidden());
	if (nextMode != cursorMode) {
		window.setCursorMode(nextMode);
		if (nextMode != window::CursorMode::Normal)
			ImGui::GetIO().ConfigFlags |= ImGuiConfigFlags_NoMouseCursorChange;
		else
			ImGui::GetIO().ConfigFlags &= ~ImGuiConfigFlags_NoMouseCursorChange;
	}
	// The HUD is Y-down from the top left: undo the OpenGL flip of the picking coordinates.
	const bool flipped = appRenderer().getDevice().getApi() == renderer::gpu::RenderAPI::Type::OpenGL;
	const math::vec2 vpMouse = {mx, flipped ? viewportSizeInternal.y() - my : my};
	// A press reaches the game only when it starts on the game: not on an overlay control, not on another panel.
	const bool captured = window.getCursorMode() == window::CursorMode::Disabled;
	const bool overOverlay =
			anyContains(m_overlayRects, m_overlayCount, ImGui::GetMousePos().x, ImGui::GetMousePos().y);
	const bool mousePressed = m_playGate.filter(ImGui::IsMouseDown(ImGuiMouseButton_Left), captured || m_hovered,
												!captured && overOverlay);
	// The wheel of the input frame, as the runner passes it: x horizontal, y vertical.
	const math::vec2 wheel = (m_hovered || captured) ? appInput().readState().wheel : math::vec2{0.f, 0.f};
	scene::UiInputSystem::update(iScene.get(), m_framebuffer->getSpecification().size, vpMouse, mousePressed,
								 iTimeStep.getSeconds(), wheel);
	iScene->onUpdateRuntime(iTimeStep);
	handleRuntimeRequests(iScene);
	mp_document->updateLoadingScreen(iTimeStep, getSize());
}

void Viewport::handleRuntimeRequests(const shared<scene::Scene>& iScene) {
	// Handle quit request from Lua (scene.quit()) → request stop.
	if (iScene->quitRequested)
		mp_document->requestStop();
	if (auto& transition = app::Application::get().getEngineContext().getScreenTransition();
		const auto pending = transition.pendingLoadPath()) {
		iScene->teleportRequest.pending = true;
		iScene->teleportRequest.levelName = *pending;
		iScene->teleportRequest.targetName.clear();
		iScene->teleportRequest.initialVelocity = {0.f, 0.f};
		iScene->teleportRequest.rotationDelta = 0.f;
		iScene->teleportRequest.keepCurrent = transition.isKeepingScene();
	}
	mp_document->handleTeleportRequest(getSize());
	mp_document->handleSaveLoadRequest(getSize());
}

void Viewport::renderCameraPreview(const shared<scene::Scene>& iScene) {
	m_previewEntity = core::UUID{0};
	if (m_parent == nullptr || !m_parent->getSettings().showCameraPreview || m_isometric ||
		mp_document->state() != SceneDocument::State::Edit || !canGoToCameraViewpoint())
		return;
	const scene::Entity selected = m_parent->getSelectedEntity();
	if (isPiloted(selected) || getSize().surface() == 0)
		return;
	const auto viewport = getSize();
	const float width = std::clamp(static_cast<float>(viewport.x()) * 0.28f, 160.f, 480.f);
	const math::vec2ui size{static_cast<uint32_t>(width),
							std::max(1u, static_cast<uint32_t>(width / viewport.ratio()))};
	if (!m_previewFramebuffer) {
		using Attachment = renderer::gpu::AttachmentSpecification;
		m_previewFramebuffer = renderer::gpu::Framebuffer::create(
				appRenderer().getDevice(),
				{.size = size,
				 .attachments = {{.format = Attachment::Format::Surface, .tiling = Attachment::Tiling::Optimal},
								 {.format = Attachment::Format::RedInteger, .tiling = Attachment::Tiling::Optimal},
								 {.format = Attachment::Format::Depth32F, .tiling = Attachment::Tiling::Optimal}},
				 .samples = 1,
				 .swapChainTarget = false,
				 .debugName = "camera_preview"});
	} else if (m_previewFramebuffer->getSpecification().size != size) {
		m_previewFramebuffer->resize(size);
	}
	m_previewCamera = selected.getComponent<scene::component::Camera>().camera;
	m_previewCamera.setViewportSize(size);
	m_previewCamera.setTransform(iScene->getWorldTransform(selected)());
	m_previewFramebuffer->bind();
	appRenderer().getDevice().setClearColor({0.1f, 0.1f, 0.1f, 1});
	appRenderer().getDevice().clear();
	m_previewFramebuffer->clearAttachment(1, -1);
	iScene->renderEditorView(m_previewCamera);
	m_previewFramebuffer->unbind();
	m_previewEntity = selected.getUUID();
}

void Viewport::onRenderInternal() {
	OWL_PROFILE_FUNCTION()

	if (const auto tex = gui::imTexture(m_framebuffer, 0); tex.has_value())
		ImGui::Image(tex.value(), gui::vec(getSize()), gui::vec(m_framebuffer->getLowerData()),
					 gui::vec(m_framebuffer->getUpperData()));
	if (m_parent != nullptr) {
		if (ImGui::BeginDragDropTarget()) {
			if (const ImGuiPayload* payload = ImGui::AcceptDragDropPayload("CONTENT_BROWSER_ITEM")) {
				const auto* path = static_cast<const char*>(payload->Data);
				m_parent->handleContentBrowserDrop(std::filesystem::path{path},
												   mp_document != nullptr ? getDropPoint(mp_document->getActiveScene())
																		  : std::nullopt);
			}
			ImGui::EndDragDropTarget();
		}
	}
	renderGizmo();
	renderOverlayToolbar();
	renderCameraGizmo();
	renderCameraPreviewInset();
	handleNavigationRelease();
	renderContextMenu();
}

void Viewport::renderEntityContextMenu(const scene::Entity& iSelected) {
	gui::widgets::menuHeader(iSelected.getName().c_str(), "Entity");
	const auto frameKey = m_parent->getActionShortcut("view.frameSelection");
	if (gui::widgets::menuItem({.glyph = gui::icon::focus, .label = "Frame", .shortcut = frameKey.c_str()}))
		frameSelection();
	if (canGoToCameraViewpoint() && gui::widgets::menuItem({.glyph = gui::icon::video, .label = "Camera Viewpoint"}))
		goToCameraViewpoint();
	if (isPiloted(iSelected)) {
		if (gui::widgets::menuItem({.glyph = gui::icon::logOut, .label = "Stop Piloting"}))
			stopPiloting();
	} else if (canPilotSelectedCamera() &&
			   gui::widgets::menuItem({.glyph = gui::icon::move3d, .label = "Pilot Camera"})) {
		pilotSelectedCamera();
	}
	const auto duplicateKey = m_parent->getActionShortcut("entity.duplicate");
	if (gui::widgets::menuItem({.glyph = gui::icon::copy, .label = "Duplicate", .shortcut = duplicateKey.c_str()}))
		std::ignore = m_parent->runAction("entity.duplicate");
	if (iSelected.hasComponent<scene::component::Visibility>()) {
		const auto& visibility = iSelected.getComponent<scene::component::Visibility>();
		if (gui::widgets::menuItem({.glyph = visibility.editorVisible ? gui::icon::eyeOff : gui::icon::eye,
									.label = visibility.editorVisible ? "Hide in the Editor" : "Show in the Editor"}))
			iSelected.getScene()->setVisible(iSelected, !visibility.editorVisible, true);
	}
	ImGui::Separator();
	const auto deleteKey = m_parent->getActionShortcut("entity.delete");
	if (gui::widgets::menuItem(
				{.glyph = gui::icon::trash2, .label = "Delete", .shortcut = deleteKey.c_str(), .danger = true}))
		std::ignore = m_parent->runAction("entity.delete");
}

void Viewport::renderSceneContextMenu() {
	using Projection = renderer::CameraEditor::Projection;
	gui::widgets::menuHeader(mp_document->title().c_str(), "Scene");
	const bool ortho = getViewProjection() == Projection::Orthographic;
	if (m_isometric) {
		std::ignore = gui::widgets::menuItem({.glyph = gui::icon::check, .label = "Isometric", .enabled = false});
	} else {
		if (gui::widgets::menuItem({.glyph = ortho ? gui::icon::check : nullptr, .label = "2D Orthographic"}))
			setViewProjection(Projection::Orthographic);
		if (gui::widgets::menuItem({.glyph = ortho ? nullptr : gui::icon::check, .label = "3D Perspective"}))
			setViewProjection(Projection::Perspective);
	}
	ImGui::Separator();
	auto& settings = m_parent->getSettings();
	if (gui::widgets::menuItem({.glyph = settings.showGrid ? gui::icon::check : nullptr, .label = "Grid"}))
		settings.showGrid = !settings.showGrid;
	if (gui::widgets::menuItem(
				{.glyph = settings.gridOnGround ? gui::icon::check : nullptr, .label = "Grid on the Ground"}))
		settings.gridOnGround = !settings.gridOnGround;
	if (gui::widgets::menuItem({.glyph = gui::icon::house, .label = "Reset View"}))
		resetView();
	if (gui::widgets::menuItem({.glyph = gui::icon::scan, .label = "Frame Scene"}))
		frameScene();
}

void Viewport::renderContextMenu() {
	if (mp_document == nullptr || m_parent == nullptr || mp_document->state() != SceneDocument::State::Edit)
		return;
	// A right click that did not drag (the camera pans with Ctrl or Alt + right drag; the voxel brush erases).
	const auto& io = ImGui::GetIO();
	constexpr float clickTravel = 4.f;
	const bool click = io.MouseDragMaxDistanceSqr[ImGuiMouseButton_Right] < clickTravel * clickTravel;
	if (m_hovered && click && ImGui::IsMouseReleased(ImGuiMouseButton_Right) && !io.KeyCtrl && !io.KeyAlt &&
		!m_parent->getVoxelBrush().active && !gui::Guizmo::isOver()) {
		const auto camera = pickMarker();
		m_parent->setSelectedEntity(camera ? camera : getHoveredEntity());
		ImGui::OpenPopup("##viewportMenu");
	}
	if (!ImGui::BeginPopup("##viewportMenu"))
		return;
	if (const scene::Entity selected = m_parent->getSelectedEntity(); selected) {
		renderEntityContextMenu(selected);
	} else {
		renderSceneContextMenu();
	}
	ImGui::EndPopup();
}

void Viewport::renderCameraGizmo() {
	if (mp_document == nullptr || mp_document->state() != SceneDocument::State::Edit || m_isometric)
		return;
	using Axis = renderer::CameraEditor::ViewAxis;
	struct Tip {
		math::vec3 direction;
		ImU32 color;
		const char* label;
		Axis from;
		const char* name;
	};
	constexpr ImU32 red = IM_COL32(230, 80, 80, 255);
	constexpr ImU32 green = IM_COL32(110, 210, 110, 255);
	constexpr ImU32 blue = IM_COL32(90, 140, 235, 255);
	constexpr std::array<Tip, 6> tips{{{{1.f, 0.f, 0.f}, red, "X", Axis::Right, "Right (+X)"},
									   {{-1.f, 0.f, 0.f}, red, nullptr, Axis::Left, "Left (-X)"},
									   {{0.f, 1.f, 0.f}, green, "Y", Axis::Top, "Top (+Y)"},
									   {{0.f, -1.f, 0.f}, green, nullptr, Axis::Bottom, "Bottom (-Y)"},
									   {{0.f, 0.f, 1.f}, blue, "Z", Axis::Front, "Front (+Z)"},
									   {{0.f, 0.f, -1.f}, blue, nullptr, Axis::Back, "Back (-Z)"}}};
	constexpr float radius = 30.f;
	constexpr float tipRadius = 7.f;
	constexpr float margin = 10.f;
	constexpr float side = 2.f * (radius + tipRadius + 2.f);
	ImGui::SetNextWindowPos({m_upper.x() - margin, m_upper.y() - margin}, ImGuiCond_Always, {1.f, 1.f});
	ImGui::SetNextWindowSize({side, side});
	ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2{0.f, 0.f});
	constexpr ImGuiWindowFlags flags =
			ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove |
			ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse |
			ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoNav | ImGuiWindowFlags_NoSavedSettings |
			ImGuiWindowFlags_NoDocking | ImGuiWindowFlags_NoBackground;
	const bool open =
			ImGui::Begin(std::format("##vpCube{:x}", static_cast<uint64_t>(mp_document->id())).c_str(), nullptr, flags);
	ImGui::PopStyleVar();
	if (!open) {
		ImGui::End();
		return;
	}
	const ImVec2 origin = ImGui::GetWindowPos();
	const ImVec2 center{origin.x + side * 0.5f, origin.y + side * 0.5f};
	const math::mat4 view = m_editorCamera.getView();
	// World axes mapped into view space: (x, -y) is their direction on screen, z orders them back to front.
	std::array<std::pair<ImVec2, float>, tips.size()> projected{};
	for (size_t i = 0; i < tips.size(); ++i) {
		const auto& dir = tips[i].direction;
		const math::vec4 v = view * math::vec4{dir.x(), dir.y(), dir.z(), 0.f};
		projected[i] = {{center.x + v.x() * radius, center.y - v.y() * radius}, v.z()};
	}
	std::array<size_t, tips.size()> order{0, 1, 2, 3, 4, 5};
	std::ranges::sort(order, [&projected](const size_t iA, const size_t iB) -> bool {
		return projected[iA].second < projected[iB].second;
	});
	const ImVec2 mouse = ImGui::GetMousePos();
	const bool windowHovered = ImGui::IsWindowHovered();
	const auto distanceSq = [&mouse](const ImVec2& iPoint) -> float {
		return (mouse.x - iPoint.x) * (mouse.x - iPoint.x) + (mouse.y - iPoint.y) * (mouse.y - iPoint.y);
	};
	// The front-most tip under the cursor wins; the centre resets the view.
	std::optional<size_t> hovered;
	if (windowHovered) {
		for (const size_t index: order)
			if (distanceSq(projected[index].first) <= tipRadius * tipRadius)
				hovered = index;
	}
	const bool centreHovered = windowHovered && !hovered && distanceSq(center) <= tipRadius * tipRadius;
	auto* drawList = ImGui::GetWindowDrawList();
	const auto& theme = gui::UiLayer::getTheme();
	drawList->AddCircleFilled(center, radius + tipRadius,
							  windowHovered ? IM_COL32(20, 20, 24, 170) : IM_COL32(20, 20, 24, 110));
	drawList->AddCircleFilled(center, centreHovered ? 5.f : 3.f,
							  ImGui::GetColorU32(gui::vec(centreHovered ? theme.accent : theme.textMuted)));
	for (const size_t index: order) {
		const auto& tip = tips[index];
		const ImVec2 pos = projected[index].first;
		const bool isHovered = hovered == index;
		if (tip.label != nullptr) {
			drawList->AddLine(center, pos, tip.color, 2.f);
			drawList->AddCircleFilled(pos, tipRadius, tip.color);
			const ImVec2 textSize = ImGui::CalcTextSize(tip.label);
			drawList->AddText({pos.x - textSize.x * 0.5f, pos.y - textSize.y * 0.5f}, IM_COL32(20, 20, 24, 255),
							  tip.label);
		} else {
			drawList->AddCircleFilled(pos, tipRadius - 1.f, (tip.color & 0x00FFFFFFu) | 0x50000000u);
			drawList->AddCircle(pos, tipRadius - 1.f, tip.color, 0, 1.5f);
		}
		if (isHovered)
			drawList->AddCircle(pos, tipRadius + 2.f, ImGui::GetColorU32(gui::vec(theme.accent)), 0, 2.f);
	}
	if (hovered) {
		gui::widgets::richTooltip(std::format("View from {}", tips[*hovered].name).c_str(), nullptr,
								  "Turn the camera to look from this side, around the same point.");
		if (ImGui::IsMouseClicked(ImGuiMouseButton_Left))
			m_editorCamera.viewAlong(tips[*hovered].from);
	} else if (centreHovered) {
		gui::widgets::richTooltip("Reset View", nullptr, "Face the XY plane from +Z, ten units from the origin.");
		if (ImGui::IsMouseClicked(ImGuiMouseButton_Left))
			m_editorCamera.resetView();
	}
	ImGui::End();
}

void Viewport::renderCameraMenu() {
	using Axis = renderer::CameraEditor::ViewAxis;
	gui::widgets::menuHeader("Camera");
	if (gui::widgets::menuItem({.glyph = gui::icon::house, .label = "Reset View"}))
		resetView();
	const bool hasSelection = m_parent != nullptr && m_parent->getSelectedEntity();
	const auto frameKey = m_parent != nullptr ? m_parent->getActionShortcut("view.frameSelection") : std::string{};
	if (gui::widgets::menuItem({.glyph = gui::icon::focus,
								.label = "Frame Selection",
								.shortcut = frameKey.c_str(),
								.enabled = hasSelection}))
		frameSelection();
	if (gui::widgets::menuItem({.glyph = gui::icon::scan, .label = "Frame Scene"}))
		frameScene();
	if (gui::widgets::menuItem({.glyph = gui::icon::globe, .label = "Move World Origin Here"}))
		moveWorldOriginTo(m_isometric ? m_isoCamera.getTarget() : m_editorCamera.getFocalPoint());
	if (gui::widgets::menuItem(
				{.glyph = gui::icon::globe, .label = "Move World Origin to Selection", .enabled = hasSelection}) &&
		m_parent != nullptr && mp_document->getActiveScene())
		moveWorldOriginTo(
				mp_document->getActiveScene()->getWorldTransform(m_parent->getSelectedEntity()).translation());
	if (gui::widgets::menuItem(
				{.glyph = gui::icon::video, .label = "Selected Camera Viewpoint", .enabled = canGoToCameraViewpoint()}))
		goToCameraViewpoint();
	if (isPiloting()) {
		if (gui::widgets::menuItem({.glyph = gui::icon::logOut, .label = "Stop Piloting"}))
			stopPiloting();
	} else if (gui::widgets::menuItem({.glyph = gui::icon::move3d,
									   .label = "Pilot Selected Camera",
									   .enabled = canPilotSelectedCamera()})) {
		pilotSelectedCamera();
	}
	ImGui::Separator();
	constexpr std::array<std::pair<Axis, const char*>, 6> views{{{Axis::Front, "Front (XY)"},
																 {Axis::Back, "Back"},
																 {Axis::Top, "Top (XZ)"},
																 {Axis::Bottom, "Bottom"},
																 {Axis::Right, "Right (YZ)"},
																 {Axis::Left, "Left"}}};
	for (const auto& [axis, label]: views)
		if (gui::widgets::menuItem({.glyph = gui::icon::cuboid, .label = label}))
			viewAlong(axis);
}

void Viewport::setGuizmoType(const gui::Guizmo::Type& iType) { m_gizmoType = iType; }

auto Viewport::getGuizmoType() const -> gui::Guizmo::Type { return m_gizmoType; }

auto Viewport::getGuizmoTypeI() const -> uint16_t { return static_cast<uint16_t>(m_gizmoType); }

void Viewport::renderGizmo() {
	// Gizmos
	if (mp_document == nullptr || m_parent == nullptr)
		return;
	if (mp_document->state() != SceneDocument::State::Edit)
		return;
	const auto& activeScene = mp_document->getActiveScene();
	if (!activeScene)
		return;

	if (renderWaypointGizmo() || renderSocketGizmo() || renderSplineGizmo() || renderWalkAreaGizmo())
		return;
	if (const scene::Entity selectedEntity = m_parent->getSelectedEntity();
		selectedEntity && m_gizmoType != gui::Guizmo::Type::None && !isPiloted(selectedEntity)) {
		gui::Guizmo::initialize(m_lower, m_upper - m_lower,
								m_isometric || m_editorCamera.getProjectionMode() ==
													   renderer::CameraEditor::Projection::Orthographic);

		const auto& camera = getActiveCamera();
		const math::mat4& cameraProjection = camera.getProjection();
		const math::mat4 cameraView = camera.getView();

		auto& tc = selectedEntity.getComponent<scene::component::Transform>();
		math::mat4 transform = activeScene->getWorldTransform(selectedEntity)();

		const bool ctrlHeld = appInput().isKeyPressed(input::key::LeftControl);
		const bool snapEnabledInSettings = m_parent != nullptr && m_parent->getSettings().snapEnabled;
		const bool snap = ctrlHeld || snapEnabledInSettings;
		const auto tilemapInfo = findFirstTilemapInfo(activeScene.get());
		float snapValue = 0.5f;
		if (gui::Guizmo::isRotate(m_gizmoType)) {
			snapValue = m_parent->getSettings().snapRotationDegrees;
		} else if (m_parent != nullptr) {
			snapValue = resolveTranslationSnapStep(m_parent->getSettings(), tilemapInfo);
		}

		gui::Guizmo::manipulate(cameraView, cameraProjection, m_gizmoType, transform, snap ? snapValue : 0.f,
								m_parent->getSettings().gizmoWorldSpace ? gui::Guizmo::Space::World
																		: gui::Guizmo::Space::Local);

		const bool isUsing = gui::Guizmo::isUsing();

		if (isUsing && !m_gizmoWasUsing && mp_undoManager != nullptr)
			m_gizmoBeforeYaml = scene::SceneSerializer::serializeEntityToString(selectedEntity);

		if (isUsing) {
			const math::mat4 localMat = toParentSpace(activeScene, selectedEntity, transform);
			const math::Transform newLocal{localMat};
			const math::vec3 deltaRotation = newLocal.rotation() - tc.transform.rotation();
			tc.transform.translation() = newLocal.translation();
			tc.transform.rotation() += deltaRotation;
			tc.transform.scale() = newLocal.scale();
		}

		if (!isUsing && m_gizmoWasUsing && snap && (m_gizmoType == gui::Guizmo::Type::Translation) &&
			tilemapInfo.has_value() && m_parent != nullptr && m_parent->getSettings().snapAutoFromTilemap)
			snapToTilemapAfterDrag(activeScene, selectedEntity, tc, *tilemapInfo, m_parent->getSettings());

		if (!isUsing && m_gizmoWasUsing && mp_undoManager != nullptr && !m_gizmoBeforeYaml.empty()) {
			commitTransformEdit(selectedEntity, activeScene, m_gizmoBeforeYaml);
			m_gizmoBeforeYaml.clear();
		}
		m_gizmoWasUsing = isUsing;
	}
}

void Viewport::commitTransformEdit(const scene::Entity& iEntity, const shared<scene::Scene>& iScene,
								   const std::string& iBeforeYaml) const {
	const auto afterYaml = scene::SceneSerializer::serializeEntityToString(iEntity);
	if (iBeforeYaml == afterYaml)
		return;
	const auto transform = iEntity.getComponent<scene::component::Transform>().transform;
	// The command records the move from the state before the drag.
	std::ignore = scene::SceneSerializer::applyEntityFromString(iEntity, iBeforeYaml);
	const commands::CommandTarget target{.registry = &m_parent->getRegistry(), .scene = iScene, .undo = mp_undoManager};
	if (const auto moved = target.execute("entity.set_transform",
										  {{"entity", static_cast<int64_t>(static_cast<uint64_t>(iEntity.getUUID()))},
										   {"translation", transform.translation()},
										   {"rotation", transform.rotation()},
										   {"scale", transform.scale()}});
		!moved)
		std::ignore = scene::SceneSerializer::applyEntityFromString(iEntity, afterYaml);
}

void Viewport::onEvent(event::Event& ioEvent) {
	if (mp_document != nullptr && mp_document->state() == SceneDocument::State::Edit && isHovered() && !m_isometric)
		m_editorCamera.onEvent(ioEvent);

	event::EventDispatcher dispatcher(ioEvent);
	dispatcher.dispatch<event::MouseButtonPressedEvent>(
			[this]<typename T0>(T0&& ioPh1) -> auto { return onMouseButtonPressed(std::forward<T0>(ioPh1)); });
}

auto Viewport::getCursorRay() const -> std::optional<std::pair<math::vec3, math::vec3>> {
	const math::vec2 vpSize = m_upper - m_lower;
	if (vpSize.x() <= 0.f || vpSize.y() <= 0.f)
		return std::nullopt;
	const auto mousePos = ImGui::GetMousePos();
	const float ndcX = 2.f * (mousePos.x - m_lower.x()) / vpSize.x() - 1.f;
	const float screenY = 2.f * (mousePos.y - m_lower.y()) / vpSize.y() - 1.f;
	const bool isOpenGl = appRenderer().getDevice().getApi() == renderer::gpu::RenderAPI::Type::OpenGL;
	const float ndcY = isOpenGl ? -screenY : screenY;
	const auto& camera = getActiveCamera();
	const math::mat4 vpInv = inverse(camera.getProjection() * camera.getView());
	const auto unproject = [&](const float iDepth) -> std::optional<math::vec3> {
		const math::vec4 point = vpInv * math::vec4{ndcX, ndcY, iDepth, 1.f};
		if (std::abs(point.w()) < 1e-6f)
			return std::nullopt;
		return math::vec3{point.x() / point.w(), point.y() / point.w(), point.z() / point.w()};
	};
	// Reversed-Z: the near plane at depth 1, a farther point halfway (finite with an infinite far plane).
	const auto nearPoint = unproject(renderer::g_nearDepth);
	const auto farPoint = unproject(0.5f);
	if (!nearPoint || !farPoint || (*farPoint - *nearPoint).normSq() < 1e-12f)
		return std::nullopt;
	return std::pair{*nearPoint, (*farPoint - *nearPoint).normalized()};
}

auto Viewport::getDropPoint(const shared<scene::Scene>& iScene) const -> std::optional<math::vec3> {
	const auto ray = getCursorRay();
	if (!ray || !iScene)
		return std::nullopt;
	const auto& [origin, direction] = *ray;
	if (const auto hovered = getHoveredEntity(); hovered && hovered.hasComponent<scene::component::MeshRenderer>()) {
		if (const auto& mesh = hovered.getComponent<scene::component::MeshRenderer>().mesh; mesh) {
			const math::mat4 model = iScene->getWorldTransform(hovered)();
			const math::mat4 toObject = inverse(model);
			const math::vec4 localOrigin = toObject * math::vec4{origin.x(), origin.y(), origin.z(), 1.f};
			const math::vec4 localDirection = toObject * math::vec4{direction.x(), direction.y(), direction.z(), 0.f};
			if (const auto hit =
						mesh->getGeometry().raycast({localOrigin.x(), localOrigin.y(), localOrigin.z()},
													{localDirection.x(), localDirection.y(), localDirection.z()});
				hit) {
				const math::vec4 world = model * math::vec4{hit->x(), hit->y(), hit->z(), 1.f};
				return math::vec3{world.x(), world.y(), world.z()};
			}
		}
	}
	if (const auto hovered = getHoveredEntity(); hovered && hovered.hasComponent<scene::component::VoxelWorld>()) {
		const auto& voxel = hovered.getComponent<scene::component::VoxelWorld>();
		const auto targetable = [&voxel](const int32_t iX, const int32_t iY, const int32_t iZ) -> bool {
			return !voxel.registry.isAir(voxel.world.getBlock(math::vec3i{iX, iY, iZ}));
		};
		if (const auto hit = data::voxel::raycastVoxel(targetable, origin, direction, 256.f); hit)
			return math::vec3{static_cast<float>(hit->block.x()) + 0.5f + 0.5f * static_cast<float>(hit->normal.x()),
							  static_cast<float>(hit->block.y()) + 0.5f + 0.5f * static_cast<float>(hit->normal.y()),
							  static_cast<float>(hit->block.z()) + 0.5f + 0.5f * static_cast<float>(hit->normal.z())};
	}
	for (const size_t axis: {size_t{1}, size_t{2}}) {
		if (std::abs(direction[axis]) < 1e-4f)
			continue;
		if (const float distance = -origin[axis] / direction[axis]; distance > 0.f) {
			math::vec3 point = origin + direction * distance;
			point[axis] = 0.f;
			return point;
		}
	}
	return std::nullopt;
}

auto Viewport::onMouseButtonPressed(const event::MouseButtonPressedEvent& ioEvent) -> bool {
	if (mp_document == nullptr || mp_document->state() != SceneDocument::State::Edit || m_parent == nullptr ||
		ioEvent.getMouseButton() != input::mouse::ButtonLeft)
		return false;
	// The voxel brush and the navigation tool of the isometric view own the clicks when active.
	const bool toolOwnsClicks = m_parent->getVoxelBrush().active ||
								(m_navTool.active && m_isometric && m_parent->getSettings().showNavGraph);
	const bool free =
			!toolOwnsClicks && isHovered() && !gui::Guizmo::isOver() && !appInput().isKeyPressed(input::key::LeftAlt);
	// Ctrl + left drag orbits in every mode and Ctrl + click adds to a selection: the press picks at once.
	const bool ctrl = appInput().isKeyPressed(input::key::LeftControl);
	if (m_viewNav.pressLeft(free && !ctrl) || (free && ctrl))
		pickAtCursor();
	return false;
}

void Viewport::pickAtCursor() {
	if (const auto socket = pickSocket(); socket) {
		gui::component::getSocketSelection() = {.entity = m_parent->getSelectedEntity().getUUID(), .socket = *socket};
		return;
	}
	gui::component::getSocketSelection().clear();
	if (onSplineClick())
		return;
	if (onWalkAreaClick())
		return;
	if (const int handle = pickPatrolWaypoint(); handle >= 0) {
		m_patrolHandle = handle;
		return;
	}
	m_patrolHandle = -1;
	const auto camera = pickMarker();
	m_parent->setSelectedEntity(camera ? camera : getHoveredEntity());
}

void Viewport::handleNavigationRelease() {
	if (!ImGui::IsMouseReleased(ImGuiMouseButton_Left))
		return;
	const float travel = std::sqrt(ImGui::GetIO().MouseDragMaxDistanceSqr[ImGuiMouseButton_Left]);
	if (m_viewNav.releaseLeft(travel) && m_hovered && m_parent != nullptr && mp_document != nullptr &&
		mp_document->state() == SceneDocument::State::Edit)
		pickAtCursor();
}

auto Viewport::getHoveredEntity() const -> scene::Entity {
	if (mp_document == nullptr || mp_document->getActiveScene().get() != mp_hoveredScene)
		return {};
	return m_hoveredEntity;
}

}// namespace owl::nest::panel
