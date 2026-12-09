/**
 * @file EditorLayerActions.cpp
 * @author Silmaen
 * @date 06/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "EditorLayer.h"

#include "AssetKind.h"
#include "EditorResources.h"
#include "commands/Macro.h"
#include "commands/WalkAreaCommands.h"
#include "document/ActionMapDocument.h"
#include "document/AnimationDocument.h"
#include "document/CodeEditorDocument.h"
#include "document/DataTableDocument.h"
#include "document/DialogueDocument.h"
#include "document/FontDocument.h"
#include "document/HudThemeDocument.h"
#include "document/ImageDocument.h"
#include "document/LocalisationDocument.h"
#include "document/MaterialDocument.h"
#include "document/MeshDocument.h"
#include "document/NodeGraphDocument.h"
#include "document/PluginDocument.h"
#include "document/SequenceDocument.h"
#include "document/SoundDocument.h"
#include "document/TilemapDocument.h"
#include "document/TilesetDocument.h"
#include "document/VisualScriptDocument.h"

#include <debug/LogSink.h>
#include <gui/FontPreviewCache.h>
#include <gui/IconBank.h>
#include <gui/IconFont.h>
#include <gui/component/render.h>
#include <gui/utils.h>
#include <gui/widgets/IconButton.h>
#include <gui/widgets/Menu.h>
#include <gui/widgets/Tooltip.h>
#include <physics/PhysicCommand.h>
#include <platform/AtomicFile.h>
#include <platform/UserDirectory.h>
#include <renderer/gpu/RenderDevice.h>
#include <scene/component/components.h>
#include <sound/SoundSystem.h>

#include <imgui_stdlib.h>
#include <magic_enum/magic_enum.hpp>

OWL_DIAG_PUSH
OWL_DIAG_DISABLE_CLANG("-Wreserved-identifier")
#include <imgui_internal.h>
OWL_DIAG_POP

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <format>
#include <fstream>
#include <functional>
#include <optional>
#include <sstream>
#include <string_view>
#include <tuple>
#include <unordered_map>
#include <utility>
#include <vector>

namespace owl::nest {

void EditorLayer::registerCameraActions() {
	const auto onViewport = [this](std::function<void(panel::Viewport&)> iAction) -> std::function<void()> {
		return [this, action = std::move(iAction)]() -> void {
			if (auto* vp = activeViewport(); vp != nullptr && getState() == State::Edit)
				action(*vp);
		};
	};
	m_actionRegistry.registerAction("view.resetCamera", "Camera: Reset View", {input::key::Home, Modifiers::None},
									onViewport([](panel::Viewport& ioViewport) -> void { ioViewport.resetView(); }));
	m_actionRegistry.registerAction("view.frameScene", "Camera: Frame Scene", {input::key::F, Modifiers::Shift},
									onViewport([](panel::Viewport& ioViewport) -> void { ioViewport.frameScene(); }));
	m_actionRegistry.registerAction(
			"view.cameraViewpoint", "Camera: Selected Camera Viewpoint", {},
			onViewport([](panel::Viewport& ioViewport) -> void { ioViewport.goToCameraViewpoint(); }));
	m_actionRegistry.registerAction("view.pilotCamera", "Camera: Pilot Selected Camera", {},
									onViewport([this](panel::Viewport& ioViewport) -> void {
										if (ioViewport.isPiloted(getSelectedEntity()))
											ioViewport.stopPiloting();
										else
											ioViewport.pilotSelectedCamera();
									}));
	using Axis = renderer::CameraEditor::ViewAxis;
	constexpr std::array<std::tuple<Axis, const char*, const char*>, 6> views{
			{{Axis::Front, "view.cameraFront", "Camera: Front View (XY)"},
			 {Axis::Back, "view.cameraBack", "Camera: Back View"},
			 {Axis::Top, "view.cameraTop", "Camera: Top View (XZ)"},
			 {Axis::Bottom, "view.cameraBottom", "Camera: Bottom View"},
			 {Axis::Right, "view.cameraRight", "Camera: Right View (YZ)"},
			 {Axis::Left, "view.cameraLeft", "Camera: Left View"}}};
	for (const auto& [axis, id, label]: views)
		m_actionRegistry.registerAction(
				id, label, {}, onViewport([axis](panel::Viewport& ioViewport) -> void { ioViewport.viewAlong(axis); }));
	for (const auto mode: panel::g_viewNavigationModes)
		m_actionRegistry.registerAction(panel::getActionId(mode), std::format("Navigation: {}", panel::getName(mode)),
										{}, [this, mode]() -> void { m_settings.viewNavigation = mode; });
}

void EditorLayer::registerPlaybackActions() {
	m_actionRegistry.registerAction("scene.play", "Play/Resume", {input::key::F5, Modifiers::None}, [this]() -> void {
		if (getState() == State::Edit)
			onScenePlay();
		else if (getState() == State::Pause)
			onSceneResume();
	});
	m_actionRegistry.registerAction("scene.pause", "Pause", {input::key::F6, Modifiers::None}, [this]() -> void {
		if (getState() == State::Play)
			onScenePause();
	});
	m_actionRegistry.registerAction("scene.stop", "Stop", {input::key::F7, Modifiers::None}, [this]() -> void {
		// Deferred to the next update: the button and the shortcut fire while the running scene is still being drawn.
		if (getState() == State::Play || getState() == State::Pause)
			requestStop();
	});
	m_actionRegistry.registerAction("scene.step", "Step Frame", {input::key::F8, Modifiers::None}, [this]() -> void {
		if (getState() == State::Pause)
			onSceneStep();
	});
	m_actionRegistry.registerAction(
			"scene.rewind", "Rewind One Second", {input::key::F9, Modifiers::None}, [this]() -> void {
				if (auto* doc = activeSceneDocument(); doc != nullptr && doc->state() != SceneDocument::State::Edit)
					std::ignore = doc->rewind(1.0);
			});
	m_actionRegistry.registerAction(
			"scene.record", "Record Play Session", {input::key::F5, Modifiers::Shift}, [this]() -> void {
				if (auto* doc = activeSceneDocument(); doc != nullptr && doc->state() == SceneDocument::State::Edit)
					doc->setRecordingNextPlay(!doc->isRecordingNextPlay());
			});
	m_actionRegistry.registerAction(
			"scene.play_controls", "Fold Play Controls", {input::key::F10, Modifiers::None},
			[this]() -> void { m_settings.playControlsCollapsed = !m_settings.playControlsCollapsed; });
}

void EditorLayer::registerTextScaleActions() {
	constexpr int step = 10;
	m_actionRegistry.registerAction(
			"view.textLarger", "Text Size: Larger", {input::key::Equal, Modifiers::Ctrl},
			[this]() -> void { m_settings.textScalePercent = std::min(150, m_settings.textScalePercent + step); });
	m_actionRegistry.registerAction(
			"view.textSmaller", "Text Size: Smaller", {input::key::Minus, Modifiers::Ctrl},
			[this]() -> void { m_settings.textScalePercent = std::max(75, m_settings.textScalePercent - step); });
	m_actionRegistry.registerAction("view.textReset", "Text Size: Reset", {input::key::D0, Modifiers::Ctrl},
									[this]() -> void { m_settings.textScalePercent = 100; });
}

void EditorLayer::registerGuizmoActions() {
	struct GuizmoAction {
		const char* id;
		const char* label;
		input::KeyCode key;
		gui::Guizmo::Type type;
	};
	const std::array<GuizmoAction, 5> actions{
			{{"guizmo.none", "Gizmo: None", input::key::Q, gui::Guizmo::Type::None},
			 {"guizmo.translate", "Gizmo: Translate", input::key::W, gui::Guizmo::Type::Translation},
			 {"guizmo.rotate", "Gizmo: Rotate", input::key::E, gui::Guizmo::Type::Rotation},
			 {"guizmo.scale", "Gizmo: Scale", input::key::R, gui::Guizmo::Type::Scale},
			 {"guizmo.all", "Gizmo: All", input::key::T, gui::Guizmo::Type::All}}};
	for (const auto& action: actions) {
		m_actionRegistry.registerAction(action.id, action.label, {action.key, Modifiers::None},
										[this, type = action.type]() -> void {
											auto* vp = activeViewport();
											if (vp != nullptr && getState() == State::Edit &&
												(vp->isFocused() || vp->isHovered()) && !gui::Guizmo::isUsing())
												vp->setGuizmoType(type);
										});
	}
}

void EditorLayer::registerDocumentCycleActions() {
	m_actionRegistry.registerAction("doc.next", "Next Document", {input::key::Tab, Modifiers::Ctrl},
									[this]() -> void { cycleDocument(true); });
	m_actionRegistry.registerAction("doc.prev", "Previous Document",
									{input::key::Tab, Modifiers::Ctrl | Modifiers::Shift},
									[this]() -> void { cycleDocument(false); });
}

}// namespace owl::nest
