/**
 * @file ViewportHelpers.h
 * @author Silmaen
 * @date 06/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#pragma once

#include "Viewport.h"

#include "PlayOverlay.h"

#include "../DockLayout.h"

#include "EditorLayer.h"
#include "document/DocumentManager.h"
#include "document/SceneDocument.h"
#include "document/SequenceDocument.h"

#include "../UndoManager.h"
#include "../commands/ComponentCommands.h"
#include "../commands/VoxelCommands.h"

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

namespace owl::nest::panel::detail {

struct TilemapSnapInfo {
	math::vec3 worldTranslation{0.f, 0.f, 0.f};///< World-space translation of the tilemap entity.
	float cellSize = 1.f;///< Cell size in world units.
	uint32_t width = 1;///< Grid width in cells.
	uint32_t height = 1;///< Grid height in cells.
};

auto findFirstTilemapInfo(const scene::Scene* iScene) -> std::optional<TilemapSnapInfo>;

inline auto resolveTranslationSnapStep(const EditorSettings& iSettings, const std::optional<TilemapSnapInfo>& iTilemap)
		-> float {
	if (iSettings.snapAutoFromTilemap && iTilemap.has_value())
		return std::max(0.0001f, iTilemap->cellSize * iSettings.snapMultiplier);
	return std::max(0.0001f, iSettings.snapStep);
}

// Draw a circle of lines around a centre, in the plane spanned by two unit vectors.
void drawLightCircle(const math::vec3& iCenter, const math::vec3& iU, const math::vec3& iV, const float iRadius,
					 const math::vec4& iColor, const int iEntityId);

// Draw the navigation volumes, links and obstacles, pickable, brighter when selected; a selected volume shows its mesh.
void drawNavMarkers(const shared<scene::Scene>& iScene, const scene::Entity& iSelected);

// Draw the reverb zones: their volume, and selected, the outer edge of their fade.
void drawReverbZoneMarkers(const shared<scene::Scene>& iScene, const scene::Entity& iSelected);

}// namespace owl::nest::panel::detail
