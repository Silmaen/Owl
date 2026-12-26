/**
 * @file renderWorld.cpp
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
NavigationGraphSwitch g_navigationGraphSwitch;

// Name of a tile source in plain words.
auto navSourceLabel(const scene::nav::NavSource iSource) -> const char* {
	return iSource == scene::nav::NavSource::Overlay ? "Overlay (roads, tracks)" : "Terrain (the ground itself)";
}

// Name of a graph reading mode in plain words.
auto navModeLabel(const scene::nav::NavMode iMode) -> const char* {
	switch (iMode) {
		case scene::nav::NavMode::Rules:
			return "Explicit rules (legacy)";
		case scene::nav::NavMode::Connections:
			return "Tileset connections";
		case scene::nav::NavMode::AnyCell:
			return "Any non-empty cell";
	}
	return "";
}

void renderNavigationSources(scene::nav::NavProfile& ioProfile, const scene::TilemapAsset* const iAsset) {
	using scene::nav::NavMode;
	const char* layerName = "(no such layer)";
	if (iAsset != nullptr && ioProfile.layer < iAsset->layers.size())
		layerName = iAsset->layers[ioProfile.layer].name.c_str();
	if (prop::BeginCombo("Graph read from layer", layerName)) {
		if (iAsset != nullptr) {
			for (uint32_t i = 0; i < iAsset->layers.size(); ++i) {
				const auto& name = iAsset->layers[i].name;
				ImGui::PushID(static_cast<int>(i));
				if (ImGui::Selectable(name.empty() ? "(unnamed)" : name.c_str(), i == ioProfile.layer))
					ioProfile.layer = i;
				ImGui::PopID();
			}
		}
		ImGui::EndCombo();
	}
	fieldTooltip("The layer of the tilemap whose cells make the graph (the roads).");
	if (prop::BeginCombo("Tile read", navSourceLabel(ioProfile.source))) {
		for (const auto source: {scene::nav::NavSource::Overlay, scene::nav::NavSource::Terrain}) {
			if (ImGui::Selectable(navSourceLabel(source), ioProfile.source == source))
				ioProfile.source = source;
		}
		ImGui::EndCombo();
	}
	fieldTooltip("Which tile of a cell the graph reads: the overlay (roads, tracks) or the ground tile.");
	if (prop::BeginCombo("Read mode", navModeLabel(ioProfile.mode))) {
		for (const auto mode: {NavMode::Connections, NavMode::AnyCell}) {
			if (ImGui::Selectable(navModeLabel(mode), ioProfile.mode == mode))
				ioProfile.mode = mode;
		}
		ImGui::EndCombo();
	}
	fieldTooltip("Tileset connections: a tile is a road when the tileset gives it connections. Any non-empty cell: "
				 "every cell with a tile can be walked on, in the four directions.");
}

void renderNavigationSlopes(scene::nav::NavProfile& ioProfile) {
	auto rise = static_cast<int>(ioProfile.maxRise);
	if (prop::DragInt("Max slope rise", &rise, 1.f, 0, scene::nav::NavProfile::maxRiseLimit))
		ioProfile.maxRise = static_cast<uint8_t>(std::clamp(rise, 0, int{scene::nav::NavProfile::maxRiseLimit}));
	fieldTooltip("Highest rise, in height steps, a move may cross over one cell.");
	prop::DragFloat("Climb cost", &ioProfile.climbCost, 0.05f, 0.f, 20.f, "%.2f");
	fieldTooltip("Extra cost, in cells, of climbing one height step.");
	prop::Checkbox("Allow steep slopes", &ioProfile.allowSteep);
	fieldTooltip("Whether a cell on a steep slope (a corner two steps above the lowest) can be crossed.");
}

void renderNavigation(scene::nav::NavProfile& ioProfile, const scene::TilemapAsset* const iAsset) {
	ImGui::Separator();
	if (!ImGui::TreeNodeEx("Navigation", ImGuiTreeNodeFlags_DefaultOpen | ImGuiTreeNodeFlags_SpanAvailWidth))
		return;
	using scene::nav::NavMode;
	const bool legacy = ioProfile.mode == NavMode::Rules;
	if (legacy && ioProfile.rules.empty()) {
		ImGui::TextDisabled("No navigation graph: vehicles and characters cannot look for a path on this tilemap.");
		if (ImGui::Button("Enable navigation"))
			ioProfile.mode = NavMode::Connections;
		fieldTooltip("Build a graph from the roads of the tilemap, as the tileset describes them (Tileset Editor, "
					 "tile connections).");
		ImGui::TreePop();
		return;
	}
	renderNavigationSources(ioProfile, iAsset);
	if (legacy) {
		ImGui::TextWrapped("This profile still lists explicit rules for %zu tile(s).", ioProfile.rules.size());
		if (ImGui::Button("Use the tileset connections instead")) {
			ioProfile.mode = NavMode::Connections;
			ioProfile.rules.clear();
		}
		fieldTooltip("Drops the rules: the roads are read from the connections of the tileset.");
	}
	renderNavigationSlopes(ioProfile);
	// --- Overlay and exceptions -----------------------------------------------------------
	if (g_navigationGraphSwitch.isShown && g_navigationGraphSwitch.setShown) {
		const bool shown = g_navigationGraphSwitch.isShown();
		if (ImGui::Button(shown ? "Hide graph" : "Show graph"))
			g_navigationGraphSwitch.setShown(!shown);
		fieldTooltip("Draw the graph on the viewport: green two-way roads, orange one-way roads.");
	}
	if (!ioProfile.overrides.empty()) {
		ImGui::TextDisabled("%zu cell(s) with an exception (one-way, closed side or own cost).",
							ioProfile.overrides.size());
		ImGui::SameLine();
		if (ImGui::SmallButton("Clear exceptions"))
			ioProfile.overrides.clear();
	}
	ImGui::TextDisabled("One-way roads and slower cells: Navigation tool of the isometric view.");
	ImGui::TreePop();
}

auto interactionActionCombo(const char* iLabel, std::string& ioAction) -> bool {
	const auto& actions = app::Application::get().getEngineContext().getActionMap()->getActions();
	const char* preview = ioAction.empty() ? "(disabled)" : ioAction.c_str();
	bool changed = false;
	if (prop::BeginCombo(iLabel, preview)) {
		if (ImGui::Selectable("(disabled)", ioAction.empty())) {
			ioAction.clear();
			changed = true;
		}
		for (const auto& action: actions) {
			if (action.kind != input::ActionKind::Button)
				continue;
			const bool selected = action.name == ioAction;
			if (ImGui::Selectable(action.name.c_str(), selected)) {
				ioAction = action.name;
				changed = true;
			}
			if (selected)
				ImGui::SetItemDefaultFocus();
		}
		ImGui::EndCombo();
	}
	return changed;
}

void remeshVoxelWorld(VoxelWorld& ioComponent) {
	for (const auto& coord: ioComponent.world.chunkCoordinates())
		if (const auto chunk = ioComponent.world.getChunk(coord))
			chunk->markDirty();
}

auto drawBlockSurface(data::voxel::BlockSurface& ioSurface) -> bool {
	bool changed = drawUnitFloat("Metallic", ioSurface.metallic);
	changed |= drawUnitFloat("Roughness", ioSurface.roughness);
	changed |= prop::DragFloat("Luminance (cd/m2)", &ioSurface.emissive, 10.f, 0.f, data::voxel::g_MaxBlockLuminance,
							   "%.0f", ImGuiSliderFlags_Logarithmic);
	fieldTooltip("Luminance of the tile colour glowing without light: lava 5 000, glowstone 2 000, 0 for none.");
	changed |= drawUnitFloat("Clearcoat", ioSurface.clearcoat);
	fieldTooltip("A smooth clear layer over the block: wet stone, ice, varnish.");
	return changed;
}

void renderBlockTypes(VoxelWorld& ioComponent) {
	if (ioComponent.registry.count() <= 1 || !ImGui::TreeNodeEx("Blocks", ImGuiTreeNodeFlags_SpanAvailWidth))
		return;
	bool changed = false;
	for (data::voxel::BlockId id = 1; id < static_cast<data::voxel::BlockId>(ioComponent.registry.count()); ++id) {
		auto block = ioComponent.registry.get(id);
		ImGui::PushID(static_cast<int>(id));
		if (ImGui::TreeNodeEx("block", ImGuiTreeNodeFlags_SpanAvailWidth, "%u  %s", static_cast<uint32_t>(id),
							  block.name.c_str())) {
			bool edited = prop::Checkbox("Solid", &block.solid);
			fieldTooltip("Whether the block collides with the players.");
			edited |= prop::Checkbox("Breakable", &block.breakable);
			fieldTooltip("Whether a player breaks the block (off for bedrock or an altar).");
			if (drawBlockSurface(block.surface) || edited)
				changed |= ioComponent.registry.setBlock(id, block);
			ImGui::TreePop();
		}
		ImGui::PopID();
	}
	ImGui::TreePop();
	if (changed)
		remeshVoxelWorld(ioComponent);
}
}// namespace

void renderProps(IsometricObject& ioComponent) {
	const auto& texture = ioComponent.atlas ? ioComponent.atlas->getTexture() : nullptr;
	if (assetPathRow("Sheet", ioComponent.atlasPath.generic_string(), "drop an object sheet .json",
					 "Object sheets are written by tools/iso_atlas.", texture)) {
		ioComponent.atlasPath.clear();
		ioComponent.atlas.reset();
		ioComponent.building.clear();
	}
	if (std::filesystem::path dropped; widgets::assetDropTarget(widgets::AssetKind::ObjectSheet, dropped)) {
		ioComponent.atlasPath = dropped;
		ioComponent.atlas.reset();
	}
	prop::ColorEdit4("Color", ioComponent.color.data());
	fieldTooltip("Tint multiplied with the sprites of the object.");
	if (ioComponent.atlasPath.empty()) {
		widgets::notice("No sheet: drop the .json of an object sheet from the Content Browser on the field.");
		return;
	}
	if (!ioComponent.atlas) {
		ImGui::TextDisabled("(sheet will be loaded on the next scene resolve)");
		return;
	}
	const auto& objects = ioComponent.atlas->getObjects();
	if (objects.empty()) {
		widgets::notice("The sheet could not be read: check the path and the file.");
		return;
	}
	if (prop::BeginCombo("Building", ioComponent.building.empty() ? "(none)" : ioComponent.building.c_str())) {
		for (const auto& object: objects) {
			const bool isSelected = object.name == ioComponent.building;
			if (ImGui::Selectable(object.name.c_str(), isSelected))
				ioComponent.building = object.name;
			if (isSelected)
				ImGui::SetItemDefaultFocus();
		}
		ImGui::EndCombo();
	}
	fieldTooltip("Object of the sheet. The entity position is the back corner of its footprint.");
	if (const auto* object = ioComponent.getObject(); object != nullptr) {
		ImGui::Text("Footprint: %u x %u tiles", object->footprint.x(), object->footprint.y());
		ImGui::Text("Slices: %zu, height %.2f", object->slices.size(), static_cast<double>(object->getHeight()));
	} else {
		widgets::notice("No such building in the sheet: pick one in the list.");
	}
}

void setNavigationGraphSwitch(NavigationGraphSwitch iSwitch) { g_navigationGraphSwitch = std::move(iSwitch); }

void renderProps(Tilemap& ioComponent) {
	// --- Tilemap asset slot (path drop target) --------------------------------------------
	if (assetPathRow("Tilemap", ioComponent.tilemapPath.generic_string(), "drop a .owltilemap",
					 "Edit the tilemap in the Tilemap Editor.",
					 ioComponent.asset && ioComponent.asset->tileset ? ioComponent.asset->tileset->texture : nullptr)) {
		ioComponent.tilemapPath.clear();
		ioComponent.asset.reset();
	}
	if (std::filesystem::path dropped; widgets::assetDropTarget(widgets::AssetKind::Tilemap, dropped)) {
		ioComponent.tilemapPath = dropped;
		ioComponent.asset.reset();// force lazy reload at next scene resolve
	}

	// --- Read-only summary ----------------------------------------------------------------
	if (ioComponent.asset) {
		const auto& asset = *ioComponent.asset;
		ImGui::Separator();
		ImGui::Text("Size: %u × %u cells", asset.width, asset.height);
		ImGui::Text("Cell size: %.3f", static_cast<double>(asset.cellSize));
		const auto tilesetLabel =
				asset.tilesetPath.empty() ? std::string{"<unset>"} : asset.tilesetPath.generic_string();
		ImGui::Text("Tileset: %s", tilesetLabel.c_str());
		ImGui::Text("Layers: %zu", asset.layers.size());
		for (size_t i = 0; i < asset.layers.size(); ++i) {
			const auto& layer = asset.layers[i];
			const size_t occupied = layer.getOccupiedCount();
			ImGui::BulletText("[%zu] %s (%s, %zu / %u tiles, parallax %.2f, %.2f)", i,
							  layer.name.empty() ? "<unnamed>" : layer.name.c_str(),
							  layer.visible ? "visible" : "hidden", occupied, asset.width * asset.height,
							  static_cast<double>(layer.parallax.x()), static_cast<double>(layer.parallax.y()));
		}
		if (ioComponent.tilemapPath.empty()) {
			ImGui::Spacing();
			ImGui::TextColored({1.f, 0.7f, 0.4f, 1.f},
							   "Inline tilemap (no path) — open in the editor and Save As to persist.");
		}
	} else if (!ioComponent.tilemapPath.empty()) {
		ImGui::TextDisabled("(asset will be loaded on the next scene resolve)");
	} else {
		ImGui::TextDisabled("(no tilemap assigned)");
	}
	renderNavigation(ioComponent.navigation, ioComponent.asset.get());
}

void renderProps(RaycastDoor& ioComponent) {
	// --- Tileset asset slot ---------------------------------------------------------------
	if (assetPathRow("Tileset", ioComponent.tilesetPath, "drop a .owltileset",
					 "Edit the atlas in the Tileset Editor; use the tileset of the world tilemap to share its texture.",
					 ioComponent.tileset ? ioComponent.tileset->texture : nullptr)) {
		ioComponent.tilesetPath.clear();
		ioComponent.tileset.reset();
	}
	if (std::filesystem::path dropped; widgets::assetDropTarget(widgets::AssetKind::Tileset, dropped)) {
		ioComponent.tilesetPath = dropped.generic_string();
		ioComponent.tileset.reset();// force lazy reload at next scene resolve
	}
	tilePickField("Face Tile", ioComponent.tileset, ioComponent.faceTileIndex);
	fieldTooltip("Click the thumbnail to pick the plate tile from the tileset atlas. Typical Wolf3D "
				 "atlas slots: tile 24 (steel door) or 25 (elevator).");
	tilePickField("Lateral Tile", ioComponent.tileset, ioComponent.lateralTileIndex);
	fieldTooltip("Click the thumbnail to pick the jamb tile. Sampled on the two cube inside faces "
				 "perpendicular to the opening direction. Typical Wolf3D atlas slots: tiles 98–105.");
	using OD = RaycastDoor::OpeningDirection;
	constexpr std::array kDirLabels{"North", "South", "East", "West"};
	const auto dirIndex = static_cast<size_t>(ioComponent.openingDirection);
	if (prop::BeginCombo("Opening Direction", kDirLabels[dirIndex])) {
		for (size_t i = 0; i < kDirLabels.size(); ++i) {
			const bool selected = i == dirIndex;
			if (ImGui::Selectable(kDirLabels[i], selected))
				ioComponent.openingDirection = static_cast<OD>(i);
			if (selected)
				ImGui::SetItemDefaultFocus();
		}
		ImGui::EndCombo();
	}
	fieldTooltip("Cardinal direction the plate retracts to when opening. The door always slides "
				 "exactly one cell (plus a 1-pixel margin so the plate is fully hidden when open).");
	prop::DragFloat("Open Speed", &ioComponent.slideSpeed, 0.1f, 0.0f, 32.0f, "%.2f c/s");
	fieldTooltip("Animation speed while opening, in cells per second.");
	prop::DragFloat("Hold Time", &ioComponent.holdTime, 0.1f, 0.0f, 60.0f, "%.2f s");
	fieldTooltip("How long the door stays fully open before automatically closing. 0 = close immediately.");
	prop::DragFloat("Close Speed", &ioComponent.closeSpeed, 0.1f, 0.0f, 32.0f, "%.2f c/s");
	fieldTooltip("Animation speed while closing, in cells per second.");
	interactionActionCombo("Interaction Action", ioComponent.interactionAction);
	fieldTooltip("Button action of the project's input map the player triggers to open the door when in range. "
				 "Pick (disabled) to drive activation exclusively from Lua via door.activate(entity_id).");
	prop::DragFloat("Interaction Range", &ioComponent.interactionRange, 0.05f, 0.0f, 8.0f, "%.2f cells");
	fieldTooltip("Maximum distance between the player and the door's current centre for the built-in "
				 "interaction action to fire.");
	ImGui::Separator();
	const char* stateName = nullptr;
	switch (ioComponent.state) {
		case RaycastDoor::State::Idle:
			stateName = "idle";
			break;
		case RaycastDoor::State::Opening:
			stateName = "opening";
			break;
		case RaycastDoor::State::Open:
			stateName = "open";
			break;
		case RaycastDoor::State::Closing:
			stateName = "closing";
			break;
	}
	ImGui::Text("Runtime: state=%s offset=%.3f hold=%.3f", stateName, static_cast<double>(ioComponent.currentOffset),
				static_cast<double>(ioComponent.holdTimer));
}

void renderProps(RaycastPushWall& ioComponent) {
	if (assetPathRow("Tileset", ioComponent.tilesetPath, "drop a .owltileset",
					 "Edit the atlas in the Tileset Editor; use the tileset of the world tilemap to share its texture.",
					 ioComponent.tileset ? ioComponent.tileset->texture : nullptr)) {
		ioComponent.tilesetPath.clear();
		ioComponent.tileset.reset();
	}
	if (std::filesystem::path dropped; widgets::assetDropTarget(widgets::AssetKind::Tileset, dropped)) {
		ioComponent.tilesetPath = dropped.generic_string();
		ioComponent.tileset.reset();
	}
	tilePickField("Tile", ioComponent.tileset, ioComponent.tileIndex);
	fieldTooltip("Click the thumbnail to pick the block tile from the tileset atlas. Sampled on every "
				 "face of the moving cube.");
	prop::DragFloat2("Slide Direction", ioComponent.slideDirection.data(), 0.05f, -1.0f, 1.0f, "%.2f");
	fieldTooltip("Unit-length vector along which the pushwall slides when triggered.");
	prop::DragFloat("Slide Distance", &ioComponent.slideDistance, 0.05f, 0.0f, 16.0f, "%.2f cells");
	fieldTooltip("Total travel distance, in cells. Pushwalls slide once and stay at Final.");
	prop::DragFloat("Slide Speed", &ioComponent.slideSpeed, 0.1f, 0.0f, 32.0f, "%.2f c/s");
	fieldTooltip("Animation speed while moving, in cells per second.");
	interactionActionCombo("Interaction Action", ioComponent.interactionAction);
	fieldTooltip("Button action of the project's input map the player triggers to open the pushwall when in range. "
				 "Pick (disabled) to drive activation exclusively from Lua via pushwall.activate(entity_id).");
	prop::DragFloat("Interaction Range", &ioComponent.interactionRange, 0.05f, 0.0f, 8.0f, "%.2f cells");
	fieldTooltip("Maximum distance between the player and the pushwall's current centre for the built-in "
				 "interaction action to fire.");
	ImGui::Separator();
	const char* stateName = nullptr;
	switch (ioComponent.state) {
		case RaycastPushWall::State::Idle:
			stateName = "idle";
			break;
		case RaycastPushWall::State::Moving:
			stateName = "moving";
			break;
		case RaycastPushWall::State::Final:
			stateName = "final";
			break;
	}
	ImGui::Text("Runtime: state=%s offset=%.3f", stateName, static_cast<double>(ioComponent.currentOffset));
}

void renderProps(VoxelWorld& ioComponent) {
	const size_t blockCount = ioComponent.registry.count() > 0 ? ioComponent.registry.count() - 1 : 0;
	ImGui::Text("Blocks: %zu", blockCount);
	ImGui::Text("Chunks: %zu", ioComponent.world.chunkCount());
	if (assetPathRow("Tileset", ioComponent.tilesetPath.generic_string(), "drop a .owltileset",
					 "Edit the atlas of the blocks in the Tileset Editor; face indices are its tile indices.",
					 ioComponent.tileset ? ioComponent.tileset->texture : nullptr)) {
		ioComponent.tilesetPath.clear();
		ioComponent.tileset.reset();
	}
	if (std::filesystem::path dropped; widgets::assetDropTarget(widgets::AssetKind::Tileset, dropped)) {
		ioComponent.tilesetPath = dropped.generic_string();
		ioComponent.tileset.reset();// force lazy reload at next scene resolve
	}
	ImGui::Separator();
	drawVec3Control("Sun Direction", ioComponent.sunDirection);
	prop::ColorEdit3("Ambient", ioComponent.ambient.data());
	if (prop::Checkbox("Ambient Occlusion", &ioComponent.ambientOcclusion))
		remeshVoxelWorld(ioComponent);
	fieldTooltip("Bake per-vertex ambient occlusion that darkens concave block edges; off gives flat lighting.");
	renderBlockTypes(ioComponent);
	ImGui::Separator();
	prop::Checkbox("Procedural Terrain", &ioComponent.proceduralTerrain);
	fieldTooltip("Stream chunks in/out around the camera from the seed below, instead of authored chunks.");
	if (ioComponent.proceduralTerrain) {
		auto& t = ioComponent.terrain;
		auto dragU32 = [](const char* iLabel, uint32_t& ioValue, const int iMin, const int iMax) -> void {
			int v = static_cast<int>(ioValue);
			if (prop::DragInt(iLabel, &v, 1.f, iMin, iMax))
				ioValue = static_cast<uint32_t>(std::clamp(v, iMin, iMax));
		};
		auto dragId = [](const char* iLabel, data::voxel::BlockId& ioValue) -> void {
			int v = static_cast<int>(ioValue);
			if (prop::DragInt(iLabel, &v, 1.f, 0, 65535))
				ioValue = static_cast<data::voxel::BlockId>(std::clamp(v, 0, 65535));
		};
		dragU32("Seed", t.seed, 0, 1000000);
		prop::DragFloat("Frequency", &t.frequency, 0.001f, 0.001f, 0.5f, "%.4f");
		dragU32("Octaves", t.octaves, 1, 8);
		prop::DragFloat("Lacunarity", &t.lacunarity, 0.05f, 1.f, 4.f);
		prop::DragFloat("Persistence", &t.persistence, 0.02f, 0.f, 1.f);
		prop::DragInt("Base Height", &t.baseHeight);
		prop::DragInt("Amplitude", &t.amplitude, 1.f, 0, 256);
		prop::DragInt("Sea Level", &t.seaLevel);
		prop::DragInt("Dirt Depth", &t.dirtDepth, 1.f, 0, 32);
		prop::DragFloat("Cave Frequency", &t.caveFrequency, 0.005f, 0.f, 0.5f, "%.3f");
		prop::DragFloat("Cave Threshold", &t.caveThreshold, 0.02f, 0.f, 2.f);
		fieldTooltip("Cave noise above this carves rock to air; >= 1 disables caves.");
		prop::Checkbox("Biomes", &t.biomes);
		fieldTooltip("Vary the surface block by a low-frequency biome field (desert / plains / snow / mountain).");
		if (t.biomes)
			prop::DragFloat("Biome Frequency", &t.biomeFrequency, 0.001f, 0.001f, 0.1f, "%.4f");
		prop::DragInt("Stream Radius", &ioComponent.streamRadius, 1.f, 0, 32);
		prop::DragInt("Stream Height", &ioComponent.streamHeight, 1.f, 0, 16);
		fieldTooltip("Runtime view distance in chunks (horizontal radius / vertical half-extent), around the player.");
		prop::DragInt("Editor Stream Radius", &ioComponent.editorStreamRadius, 1.f, 0, 32);
		prop::DragInt("Editor Stream Height", &ioComponent.editorStreamHeight, 1.f, 0, 16);
		fieldTooltip("View distance used while editing (usually larger, to see further); applies in the editor only.");
		dragId("Stone Block", t.stone);
		dragId("Grass Block", t.grass);
		dragId("Dirt Block", t.dirt);
		dragId("Sand Block", t.sand);
		dragId("Water Block", t.water);
		fieldTooltip("Block id used to fill water up to the sea level; 0 (air) disables water.");
		if (t.biomes)
			dragId("Snow Block", t.snow);
		if (ImGui::Button("Regenerate"))
			ioComponent.regenerate();
		fieldTooltip("Clear streamed chunks, the edited ones included, so they regenerate from the current "
					 "parameters.");
		ImGui::Text("Edited Chunks: %zu", ioComponent.editedChunks.size());
		fieldTooltip("Chunks whose blocks were edited by a brush, a player or a script: saved with the scene.");
	}
}

void renderProps(VoxelPlayer& ioComponent) {
	prop::DragFloat("Walk Speed", &ioComponent.walkSpeed, 0.1f, 0.f, 50.f, "%.2f");
	prop::DragFloat("Run Speed", &ioComponent.runSpeed, 0.1f, 0.f, 50.f, "%.2f");
	prop::DragFloat("Jump Speed", &ioComponent.jumpSpeed, 0.1f, 0.f, 50.f, "%.2f");
	prop::DragFloat("Gravity", &ioComponent.gravity, 0.5f, 0.f, 100.f, "%.2f");
	prop::DragFloat("Look Speed", &ioComponent.lookSpeed, 0.05f, 0.05f, 10.f, "%.2f");
	prop::DragFloat("Mouse Sensitivity", &ioComponent.mouseSensitivity, 0.0005f, 0.0001f, 0.05f, "%.4f");
	fieldTooltip(
			"Radians per pixel while the cursor is captured (left-click the viewport to capture, Esc to release).");
	prop::DragFloat("Fly Speed", &ioComponent.flySpeed, 0.5f, 0.f, 100.f, "%.2f");
	prop::DragFloat("Super Speed x", &ioComponent.superSpeedMultiplier, 0.1f, 1.f, 20.f, "%.2f");
	fieldTooltip("Fly mode: double-tap Space to toggle, J toggles super-speed; WASD horizontal, Space up, Shift down.");
	drawVec3Control("Half Extents", ioComponent.halfExtents, 0.4f);
	fieldTooltip("Half the player collision box on each axis (the transform is its centre / eye).");
	prop::DragFloat("Reach", &ioComponent.reach, 0.25f, 1.f, 32.f, "%.2f");
	fieldTooltip("Targeting-ray length in blocks. The primary action (left click, right trigger) breaks the "
				 "targeted block, the secondary one (right click, left trigger) places one.");
	int placeBlock = static_cast<int>(ioComponent.placeBlock);
	if (prop::DragInt("Place Block", &placeBlock, 0.1f, 0, 65535))
		ioComponent.placeBlock = static_cast<data::voxel::BlockId>(std::max(0, placeBlock));
	fieldTooltip("Block id the secondary action places (an index into the targeted world's block registry); 0 "
				 "places nothing (an empty hotbar slot).");
	prop::Checkbox("Capture Cursor", &ioComponent.captureCursor);
	fieldTooltip("Let clicking the viewport hide/lock the cursor for mouse-look (Esc frees it); the click that "
				 "captures edits nothing. Off keeps a normal cursor.");
	prop::Checkbox("Can Fly", &ioComponent.canFly);
	fieldTooltip("Let a double tap on jump toggle the free-fly mode; off for a game played on foot.");
}

}// namespace owl::gui::component
