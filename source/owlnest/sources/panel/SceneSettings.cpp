/**
 * @file SceneSettings.cpp
 * @author Silmaen
 * @date 06/05/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "SceneSettings.h"

#include "../AssetKind.h"
#include "../DockLayout.h"

#include "../commands/SceneSettingsCommands.h"

#include <core/YamlEmitter.h>
#include <gui/IconFont.h>
#include <gui/component/render.h>
#include <gui/widgets/AssetField.h>
#include <gui/widgets/Combo.h>
#include <gui/widgets/IconButton.h>
#include <gui/widgets/PropertyGrid.h>
#include <gui/widgets/SectionHeader.h>
#include <gui/widgets/Toggle.h>
#include <gui/widgets/Tooltip.h>
#include <renderer/RendererIsometric.h>
#include <renderer/RendererMesh.h>
#include <renderer/RendererRaycast.h>
#include <renderer/RendererVoxel.h>
#include <scene/WorldStreamer.h>

#include <imgui.h>
#include <imgui_stdlib.h>

#include <algorithm>
#include <array>
#include <cfloat>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <format>
#include <initializer_list>
#include <limits>
#include <optional>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

namespace owl::nest::panel {

namespace {

auto serializeConfig(const renderer::EnabledRenderersConfig& iConfig) -> std::string {
	if (iConfig.isEmpty())
		return {};
	return iConfig.toYaml();
}

auto indexOfEntry(const renderer::EnabledRenderersConfig& iConfig, const std::string& iName) -> size_t {
	for (size_t i = 0; i < iConfig.entries.size(); ++i)
		if (iConfig.entries[i].name == iName)
			return i;
	return iConfig.entries.size();
}

auto readColor(const core::YamlNode& iNode, const char* iKey, const math::vec4& iDefault) -> math::vec4 {
	if (!iNode || !iNode.isMap())
		return iDefault;
	const auto v = iNode[iKey];
	if (!v || !v.isSequence() || v.size() != 4)
		return iDefault;
	try {
		return {v[0].as<float>(), v[1].as<float>(), v[2].as<float>(), v[3].as<float>()};
	} catch (const core::YamlError&) { return iDefault; }
}

void writeColor(const core::YamlRef& ioNode, const char* iKey, const math::vec4& iValue) {
	const auto seq = ioNode.getOrAdd(iKey);
	seq.setSequence();
	for (const float channel: {iValue.r(), iValue.g(), iValue.b(), iValue.a()}) seq.append().set(channel);
}

auto overrideFloat(const core::YamlNode& iNode, const char* iKey, const float iDefault) -> float {
	const auto v = iNode[iKey];
	return v && v.isScalar() ? v.as<float>(iDefault) : iDefault;
}

auto overrideVec3(const core::YamlNode& iNode, const char* iKey, const math::vec3& iDefault) -> math::vec3 {
	const auto v = iNode[iKey];
	if (!v || !v.isSequence() || v.size() != 3)
		return iDefault;
	try {
		return {v[0].as<float>(), v[1].as<float>(), v[2].as<float>()};
	} catch (const core::YamlError&) { return iDefault; }
}

void writeVec3(const core::YamlRef& ioNode, const char* iKey, const math::vec3& iValue) {
	const auto seq = ioNode.getOrAdd(iKey);
	seq.setSequence();
	for (const float component: {iValue.x(), iValue.y(), iValue.z()}) seq.append().set(component);
}

auto renderColorOverride(const core::YamlRef& ioOverrides, const char* iKey, const char* iLabel,
						 const math::vec4& iDefault) -> bool {
	const math::vec4 color = readColor(ioOverrides, iKey, iDefault);
	std::array<float, 4> values{color.r(), color.g(), color.b(), color.a()};
	gui::widgets::propertyLabel(iLabel);
	bool changed = false;
	if (ImGui::ColorEdit4("##color", values.data())) {
		writeColor(ioOverrides, iKey, {values[0], values[1], values[2], values[3]});
		changed = true;
	}
	if (gui::widgets::propertyReset(ioOverrides[iKey].isDefined())) {
		ioOverrides.remove(iKey);
		changed = true;
	}
	return changed;
}

auto renderIntOverride(const core::YamlRef& ioOverrides, const char* iKey, const char* iLabel, const int iMax,
					   const char* iFormat, const char* iTooltip) -> bool {
	int value = ioOverrides[iKey] ? ioOverrides[iKey].as<int>(0) : 0;
	if (!gui::widgets::propertyInt(iLabel, value, 0, 0, iMax, iFormat, iTooltip))
		return false;
	if (value == 0)
		ioOverrides.remove(iKey);
	else
		ioOverrides.getOrAdd(iKey).set(value);
	return true;
}

// The pixel-art look of a mesh layer: the height of its low-resolution image, its colour levels and its outline.
auto renderPixelArtOverrides(const core::YamlRef& ioOverrides) -> bool {
	bool changed = renderIntOverride(ioOverrides, "PixelHeight", "Pixel Height", 4096, "%d texels",
									 "Draw the layer as pixel art, this many texels high (the height of the "
									 "backdrops in pixels), shown with nearest filtering; 0 draws it at the "
									 "resolution of the frame. Play only: the editor shows it at full resolution.");
	changed |= renderIntOverride(ioOverrides, "PixelColorLevels", "Colour Levels", 256, "%d per channel",
								 "Pixel art: levels kept of each colour channel (0 keeps every colour).");
	ImGui::PushID("pixelOutline");
	changed |= renderColorOverride(ioOverrides, "PixelOutline", "Pixel Outline", {0.f, 0.f, 0.f, 0.f});
	ImGui::PopID();
	return changed;
}

auto renderTilesetOverride(const core::YamlRef& ioOverrides, const char* iKey, const char* iLabel) -> bool {
	std::string path = ioOverrides[iKey] ? ioOverrides[iKey].as<std::string>("") : std::string{};
	gui::widgets::propertyLabel(iLabel, "Tileset drawn as the texture of the plane; empty keeps the solid colour.");
	bool changed = false;
	if (ImGui::InputTextWithHint("##value", "drop a .owltileset", &path)) {
		ioOverrides.getOrAdd(iKey).set(path);
		changed = true;
	}
	if (std::filesystem::path dropped; gui::widgets::assetDropTarget(gui::widgets::AssetKind::Tileset, dropped)) {
		ioOverrides.getOrAdd(iKey).set(dropped.generic_string());
		changed = true;
	}
	if (gui::widgets::propertyReset(!path.empty())) {
		ioOverrides.remove(iKey);
		changed = true;
	}
	return changed;
}

auto renderTileIndexOverride(const core::YamlRef& ioOverrides, const char* iKey, const char* iLabel) -> bool {
	int index = ioOverrides[iKey] ? ioOverrides[iKey].as<int>(0) : 0;
	if (!gui::widgets::propertyInt(iLabel, index, 0, 0, 65535, "%d", "Index of the tile sampled in the tileset."))
		return false;
	ioOverrides.getOrAdd(iKey).set(std::clamp(index, 0, 65535));
	return true;
}

template<typename Config>
auto renderLightingOverrides(const core::YamlRef& ioOverrides) -> bool {
	const Config defaults;
	bool changed = false;
	math::vec3 sun = overrideVec3(ioOverrides, "SunDirection", defaults.sunDirection);
	if (gui::widgets::propertyVec3("Sun Direction", sun, defaults.sunDirection, 0.01f,
								   "World-space direction the sun light travels.")) {
		writeVec3(ioOverrides, "SunDirection", sun);
		changed = true;
	}
	float illuminance = overrideFloat(ioOverrides, "SunIlluminance", defaults.sunIlluminance);
	if (gui::widgets::propertyFloat("Sun Illuminance", illuminance, defaults.sunIlluminance, 100.f, "%.0f lx",
									"Illuminance of the sun, lighting a scene that has no light.")) {
		ioOverrides.getOrAdd("SunIlluminance").set(std::max(illuminance, 0.f));
		changed = true;
	}
	math::vec3 ambient = overrideVec3(ioOverrides, "Ambient", defaults.ambient);
	if (gui::widgets::propertyVec3("Ambient", ambient, defaults.ambient, 0.01f,
								   "Linear colour of the constant sky lighting a scene without an environment.")) {
		writeVec3(ioOverrides, "Ambient", ambient);
		changed = true;
	}
	float luminance = overrideFloat(ioOverrides, "AmbientLuminance", defaults.ambientLuminance);
	if (gui::widgets::propertyFloat("Ambient Luminance", luminance, defaults.ambientLuminance, 100.f, "%.0f cd/m2",
									"Luminance of a white ambient colour.")) {
		ioOverrides.getOrAdd("AmbientLuminance").set(std::max(luminance, 0.f));
		changed = true;
	}
	return changed;
}

auto renderRaycastOverrides(const core::YamlRef& ioOverrides) -> bool {
	const renderer::RaycastConfig defaults;
	bool changed = false;
	float fov = overrideFloat(ioOverrides, "Fov", defaults.fovDegrees);
	if (gui::widgets::propertyFloat("Field of View", fov, defaults.fovDegrees, 0.5f, "%.1f deg")) {
		ioOverrides.getOrAdd("Fov").set(std::clamp(fov, 30.f, 120.f));
		changed = true;
	}
	float maxDist = overrideFloat(ioOverrides, "MaxDistance", defaults.maxDistance);
	if (gui::widgets::propertyFloat("Max Distance", maxDist, defaults.maxDistance, 0.5f, "%.1f cells")) {
		ioOverrides.getOrAdd("MaxDistance").set(std::clamp(maxDist, 1.f, 256.f));
		changed = true;
	}
	int numRays = ioOverrides["NumRays"] ? ioOverrides["NumRays"].as<int>(0) : 0;
	if (gui::widgets::propertyInt("Rays", numRays, 0, 0, 4096, numRays == 0 ? "viewport width" : "%d",
								  "Rays cast per frame; 0 casts one per viewport column.")) {
		ioOverrides.getOrAdd("NumRays").set(numRays);
		changed = true;
	}
	changed |= renderColorOverride(ioOverrides, "CeilingColor", "Ceiling", defaults.ceilingColor);
	changed |= renderColorOverride(ioOverrides, "FloorColor", "Floor", defaults.floorColor);
	changed |= renderTilesetOverride(ioOverrides, "CeilingTileset", "Ceiling Tileset");
	changed |= renderTileIndexOverride(ioOverrides, "CeilingTileIndex", "Ceiling Tile");
	changed |= renderTilesetOverride(ioOverrides, "FloorTileset", "Floor Tileset");
	changed |= renderTileIndexOverride(ioOverrides, "FloorTileIndex", "Floor Tile");
	changed |= renderColorOverride(ioOverrides, "FogColor", "Fog Colour", defaults.fogColor);
	float fogStart = overrideFloat(ioOverrides, "FogStart", defaults.fogStart);
	if (gui::widgets::propertyFloat("Fog Start", fogStart, defaults.fogStart, 0.5f, "%.1f cells",
									"Distance at which the fog starts mixing in.")) {
		ioOverrides.getOrAdd("FogStart").set(std::clamp(fogStart, 0.f, 256.f));
		changed = true;
	}
	float fogEnd = overrideFloat(ioOverrides, "FogEnd", defaults.fogEnd);
	if (gui::widgets::propertyFloat("Fog End", fogEnd, defaults.fogEnd, 0.5f, "%.1f cells",
									"Distance at which the fog is full; not above Fog Start turns the fog off.")) {
		ioOverrides.getOrAdd("FogEnd").set(std::clamp(fogEnd, 0.f, 256.f));
		changed = true;
	}
	return changed;
}

auto renderIsometricOverrides(const core::YamlRef& ioOverrides) -> bool {
	bool changed = false;
	const renderer::IsometricConfig defaults;
	for (const auto& [key, label, fallback, tooltip]:
		 {std::tuple{"TileWidth", "Tile Width", static_cast<int>(defaults.tileSize.x()),
					 "Width of a flat tile, in pixels."},
		  std::tuple{"TileHeight", "Tile Height", static_cast<int>(defaults.tileSize.y()),
					 "Height of a flat tile, in pixels: half the width gives the 2:1 view (30° pitch)."}}) {
		int value = ioOverrides[key] ? ioOverrides[key].as<int>(fallback) : fallback;
		if (gui::widgets::propertyInt(label, value, fallback, 2, 4096, "%d px", tooltip)) {
			ioOverrides.getOrAdd(key).set(std::clamp(value, 2, 4096));
			changed = true;
		}
	}
	float zStep = ioOverrides["ZStep"] ? ioOverrides["ZStep"].as<float>(defaults.zStep) : defaults.zStep;
	if (gui::widgets::propertyFloat("Height Step", zStep, defaults.zStep, 0.5f, "%.1f px",
									"Screen pixels of one world height unit.")) {
		ioOverrides.getOrAdd("ZStep").set(std::clamp(zStep, 0.f, 4096.f));
		changed = true;
	}
	int zoom = ioOverrides["Zoom"] ? ioOverrides["Zoom"].as<int>(0) : 0;
	if (gui::widgets::propertyInt("Zoom", zoom, 0, renderer::IsometricCamera::minZoomLevel,
								  renderer::IsometricCamera::maxZoomLevel, "2^%d",
								  "Zoom level in Play: each step doubles or halves the sprite pixels.")) {
		ioOverrides.getOrAdd("Zoom").set(std::clamp(zoom, int32_t{renderer::IsometricCamera::minZoomLevel},
													int32_t{renderer::IsometricCamera::maxZoomLevel}));
		changed = true;
	}
	return changed;
}

// The camera a layer draws with (the scene one, the first-person view of a raycast layer...) and its field of view.
auto renderProjectionOverrides(const core::YamlRef& ioOverrides, const char* iSceneHint,
							   const std::initializer_list<const char*> iCandidates = {"Scene", "Raycast"}) -> bool {
	constexpr float defaultFov = 75.f;
	bool changed = false;
	const std::string projection =
			ioOverrides["Projection"] ? ioOverrides["Projection"].as<std::string>("Scene") : std::string{"Scene"};
	gui::widgets::propertyLabel("Projection", iSceneHint);
	if (gui::widgets::beginCombo("##projection", projection.c_str())) {
		for (const auto* candidate: iCandidates) {
			const bool selected = (projection == candidate);
			if (ImGui::Selectable(candidate, selected) && !selected) {
				ioOverrides.getOrAdd("Projection").set(std::string{candidate});
				changed = true;
			}
			if (selected)
				ImGui::SetItemDefaultFocus();
		}
		ImGui::EndCombo();
	}
	std::ignore = gui::widgets::propertyReset(false);
	float fov = overrideFloat(ioOverrides, "Fov", defaultFov);
	if (gui::widgets::propertyFloat("Field of View", fov, defaultFov, 0.5f, "%.1f deg",
									"Raycast projection: the field of view of the raycast layer it draws over; "
									"Perspective: the vertical one.")) {
		ioOverrides.getOrAdd("Fov").set(std::clamp(fov, 30.f, 120.f));
		changed = true;
	}
	return changed;
}

auto renderParticlesOverrides(const core::YamlRef& ioOverrides) -> bool {
	return renderProjectionOverrides(ioOverrides, "Scene draws the particles with the scene camera; Raycast in the "
												  "first-person view of a raycast layer, world Z the height above the "
												  "eye, hidden behind its walls.");
}


auto render2DOverrides(const core::YamlRef& ioOverrides) -> bool {
	bool changed = false;
	const std::string space =
			ioOverrides["Space"] ? ioOverrides["Space"].as<std::string>("World") : std::string{"World"};
	gui::widgets::propertyLabel("Space", "World draws with the scene camera, Screen in viewport pixels.");
	if (gui::widgets::beginCombo("##space", space.c_str())) {
		for (const auto* candidate: {"World", "Screen"}) {
			const bool selected = (space == candidate);
			if (ImGui::Selectable(candidate, selected) && !selected) {
				ioOverrides.getOrAdd("Space").set(std::string{candidate});
				changed = true;
			}
			if (selected)
				ImGui::SetItemDefaultFocus();
		}
		ImGui::EndCombo();
	}
	std::ignore = gui::widgets::propertyReset(false);
	float referenceHeight = ioOverrides["ReferenceHeight"] ? ioOverrides["ReferenceHeight"].as<float>(0.f) : 0.f;
	if (gui::widgets::propertyFloat("Reference Height", referenceHeight, 0.f, 1.f,
									referenceHeight <= 0.f ? "pixels" : "%.0f units",
									"Screen space: height of the screen in units, so the overlay scales with the "
									"resolution (720 for a 1280x720 layout); 0 keeps one unit per pixel.")) {
		ioOverrides.getOrAdd("ReferenceHeight").set(std::clamp(referenceHeight, 0.f, 16384.f));
		changed = true;
	}
	const std::string billboard =
			ioOverrides["Billboard"] ? ioOverrides["Billboard"].as<std::string>("None") : std::string{"None"};
	gui::widgets::propertyLabel("Billboard",
								"World space in a 3D scene: Upright turns the sprites around the world Y axis to "
								"the camera, Full lays them in the screen plane; their 2D lights then sit on the "
								"ground plane (x, z).");
	if (gui::widgets::beginCombo("##billboard", billboard.c_str())) {
		for (const auto* candidate: {"None", "Upright", "Full"}) {
			const bool selected = (billboard == candidate);
			if (ImGui::Selectable(candidate, selected) && !selected) {
				ioOverrides.getOrAdd("Billboard").set(std::string{candidate});
				changed = true;
			}
			if (selected)
				ImGui::SetItemDefaultFocus();
		}
		ImGui::EndCombo();
	}
	std::ignore = gui::widgets::propertyReset(false);
	bool depthTest = ioOverrides["DepthTest"] ? ioOverrides["DepthTest"].as<bool>(false) : false;
	if (gui::widgets::propertyBool("Depth Test", depthTest, false,
								   "Hide the sprites behind the meshes and voxels drawn by the layers before this "
								   "one, and draw them back to front.")) {
		ioOverrides.getOrAdd("DepthTest").set(depthTest);
		changed = true;
	}
	return changed;
}

auto renderMeshOverrides(const core::YamlRef& ioOverrides) -> bool {
	bool changed =
			renderProjectionOverrides(ioOverrides,
									  "Scene draws the meshes with the scene camera; Raycast in the first-person view "
									  "of a raycast layer, the floor at Z -0.5, hidden behind its walls and sprites; "
									  "Perspective in depth below a 2D camera, the plane Z = 0 framed as it is.",
									  {"Scene", "Raycast", "Perspective"});
	const renderer::MeshLayerConfig defaults;
	bool occlusion = ioOverrides["OcclusionCulling"] ? ioOverrides["OcclusionCulling"].as<bool>(false) : false;
	if (gui::widgets::propertyBool("Occlusion Culling", occlusion, defaults.occlusionCulling,
								   "Skip the opaque meshes hidden behind others: a depth of the meshes and voxel "
								   "worlds is drawn first, then each mesh is tested against it on the GPU.")) {
		ioOverrides.getOrAdd("OcclusionCulling").set(occlusion);
		changed = true;
	}
	float scale =
			ioOverrides["OcclusionScale"] ? ioOverrides["OcclusionScale"].as<float>(1.f) : defaults.occlusionScale;
	if (gui::widgets::propertyFloat("Occluder Resolution", scale, defaults.occlusionScale, 0.01f, "%.2f x frame",
									"Resolution of the occluder depth: 1 is exact, lower is cheaper but a mesh "
									"seen through a gap narrower than a texel may be skipped.")) {
		ioOverrides.getOrAdd("OcclusionScale").set(std::clamp(scale, 0.125f, 1.f));
		changed = true;
	}
	changed |= renderLightingOverrides<renderer::MeshLayerConfig>(ioOverrides);
	changed |= renderPixelArtOverrides(ioOverrides);
	return changed;
}

}// namespace

auto SceneSettings::renderLayerOverridesEditor(const std::string& iTypeKey, const core::YamlRef& ioOverrides) -> bool {
	bool changed = false;
	if (!ioOverrides.isMap())
		ioOverrides.setMap();
	if (iTypeKey != "Renderer2D" && iTypeKey != "RendererRaycast" && iTypeKey != "RendererIsometric" &&
		iTypeKey != "RendererMesh" && iTypeKey != "RendererVoxel" && iTypeKey != "RendererParticles") {
		ImGui::TextDisabled("No editable override for the type '%s'.", iTypeKey.c_str());
		return false;
	}
	if (!gui::widgets::beginProperties("##overrides"))
		return false;
	if (iTypeKey == "Renderer2D") {
		changed = render2DOverrides(ioOverrides);
	} else if (iTypeKey == "RendererIsometric") {
		changed = renderIsometricOverrides(ioOverrides);
	} else if (iTypeKey == "RendererMesh") {
		changed = renderMeshOverrides(ioOverrides);
	} else if (iTypeKey == "RendererVoxel") {
		changed = renderLightingOverrides<renderer::VoxelConfig>(ioOverrides);
	} else if (iTypeKey == "RendererParticles") {
		changed = renderParticlesOverrides(ioOverrides);
	} else {
		changed = renderRaycastOverrides(ioOverrides);
	}
	gui::widgets::endProperties();
	return changed;
}

auto SceneSettings::renderRendererStackSection() -> bool {
	auto& sceneCfg = m_scene->getEnabledRenderers();
	const auto& projectCfg = mp_project->rendererStack;

	bool changed = false;

	int moveUp = -1;
	int moveDown = -1;
	int detachAt = -1;

	for (int i = 0; i < static_cast<int>(sceneCfg.entries.size()); ++i) {
		auto& entry = sceneCfg.entries[static_cast<size_t>(i)];
		const auto* projectEntry = projectCfg.find(entry.name);
		ImGui::PushID(i);
		bool enabled = entry.enabled;
		if (gui::widgets::toggle("##enabled", &enabled)) {
			entry.enabled = enabled;
			changed = true;
		}
		gui::widgets::itemTooltip("Enabled", nullptr, "Draw this layer in the scene.");
		ImGui::SameLine();
		ImGui::AlignTextToFramePadding();
		ImGui::TextUnformatted(entry.name.c_str());
		ImGui::SameLine();
		ImGui::TextDisabled("%s", projectEntry != nullptr ? projectEntry->typeKey.c_str() : "?");
		const float side = ImGui::GetFrameHeight();
		const float spacing = ImGui::GetStyle().ItemSpacing.x;
		ImGui::SameLine(std::max(ImGui::GetCursorPosX(), ImGui::GetContentRegionMax().x - side * 3.f - spacing * 2.f));
		if (gui::widgets::iconButton("##up", {.glyph = gui::icon::chevronUp, .tooltip = "Move up", .disabled = i == 0}))
			moveUp = i;
		ImGui::SameLine();
		if (gui::widgets::iconButton("##down", {.glyph = gui::icon::chevronDown,
												.tooltip = "Move down",
												.disabled = i + 1 == static_cast<int>(sceneCfg.entries.size())}))
			moveDown = i;
		ImGui::SameLine();
		if (gui::widgets::iconButton("##detach", {.glyph = gui::icon::unlink,
												  .tooltip = "Detach",
												  .description = "Remove the scene override: the layer follows the "
																 "project again."}))
			detachAt = i;
		if (projectEntry != nullptr && gui::widgets::subHeader("Overrides")) {
			core::YamlDocument overrides{entry.overrides};
			if (renderLayerOverridesEditor(projectEntry->typeKey, overrides.getEditableRoot())) {
				entry.overrides = overrides.emit();
				changed = true;
			}
		}
		ImGui::PopID();
	}

	if (moveUp > 0) {
		const auto idx = static_cast<size_t>(moveUp);
		std::swap(sceneCfg.entries[idx], sceneCfg.entries[idx - 1]);
		changed = true;
	}
	if (moveDown >= 0 && moveDown + 1 < static_cast<int>(sceneCfg.entries.size())) {
		const auto idx = static_cast<size_t>(moveDown);
		std::swap(sceneCfg.entries[idx], sceneCfg.entries[idx + 1]);
		changed = true;
	}
	if (detachAt >= 0) {
		sceneCfg.entries.erase(sceneCfg.entries.begin() + detachAt);
		changed = true;
	}

	return changed;
}

auto SceneSettings::renderAddLayerSection() -> bool {
	auto& sceneCfg = m_scene->getEnabledRenderers();
	const auto& projectCfg = mp_project->rendererStack;

	std::vector<const renderer::RendererStackEntry*> missing;
	for (const auto& projEntry: projectCfg.entries) {
		if (indexOfEntry(sceneCfg, projEntry.name) == sceneCfg.entries.size())
			missing.push_back(&projEntry);
	}
	if (missing.empty())
		return false;

	ImGui::Spacing();
	ImGui::TextDisabled("Add a scene override for:");
	bool added = false;
	for (const auto* entry: missing) {
		ImGui::PushID(entry->name.c_str());
		if (gui::widgets::iconButton("##add", {.glyph = gui::icon::plus, .tooltip = "Add a scene override"})) {
			renderer::EnabledRenderersConfig::Entry newEntry;
			newEntry.name = entry->name;
			newEntry.enabled = true;
			sceneCfg.entries.push_back(std::move(newEntry));
			added = true;
		}
		ImGui::SameLine();
		ImGui::AlignTextToFramePadding();
		ImGui::TextUnformatted(entry->name.c_str());
		ImGui::SameLine();
		ImGui::TextDisabled("%s", entry->typeKey.c_str());
		ImGui::PopID();
	}
	return added;
}

void SceneSettings::renderPhysicsSection() const {
	if (!gui::widgets::sectionHeader("Physics", gui::icon::gauge, false).open)
		return;
	const scene::PhysicsSettings defaults;
	const scene::PhysicsSettings before = m_scene->getPhysicsSettings();
	scene::PhysicsSettings edited = before;
	if (gui::widgets::beginProperties("##physics")) {
		auto subSteps = static_cast<int>(edited.solverSubSteps);
		if (gui::widgets::propertyInt(
					"Collision Steps", subSteps, static_cast<int>(defaults.solverSubSteps), 1,
					static_cast<int>(scene::PhysicsSettings::maxSolverSubSteps), "%d",
					"Collision passes inside one physics step: more keeps fast bodies and long chains stable, "
					"at a cost per pass."))
			edited.solverSubSteps = static_cast<uint32_t>(subSteps);
		auto velocitySteps = static_cast<int>(edited.velocitySteps);
		if (gui::widgets::propertyInt("Velocity Iterations", velocitySteps, static_cast<int>(defaults.velocitySteps), 1,
									  static_cast<int>(scene::PhysicsSettings::maxSolverIterations), "%d",
									  "Velocity passes of the solver in each collision step: more keep long chains "
									  "of joints stiff, at a cost per pass."))
			edited.velocitySteps = static_cast<uint32_t>(velocitySteps);
		auto positionSteps = static_cast<int>(edited.positionSteps);
		if (gui::widgets::propertyInt("Position Iterations", positionSteps, static_cast<int>(defaults.positionSteps), 1,
									  static_cast<int>(scene::PhysicsSettings::maxSolverIterations), "%d",
									  "Position passes of the solver in each collision step, against the drift of "
									  "the joints."))
			edited.positionSteps = static_cast<uint32_t>(positionSteps);
		auto workers = static_cast<int>(edited.workerCount);
		if (gui::widgets::propertyInt("Solver Threads", workers, static_cast<int>(defaults.workerCount), 0,
									  static_cast<int>(scene::PhysicsSettings::maxWorkerCount),
									  workers == 0 ? "auto" : "%d",
									  "Threads of the physics solver: 0 picks a count from the hardware, 1 is "
									  "single-threaded."))
			edited.workerCount = static_cast<uint32_t>(workers);
		std::ignore = gui::widgets::propertyBool("Interpolate", edited.interpolate, defaults.interpolate,
												 "Blend the drawn positions between the last two physics steps "
												 "(smooth motion, one step of latency).");
		std::ignore = gui::widgets::propertyVec3("Gravity", edited.gravity, defaults.gravity, 0.05f,
												 "World gravity felt by every dynamic body, summed with the fields of "
												 "the Gravity Source components; zero for space.");
		std::ignore = gui::widgets::propertyFloat("Rails Time Scale", edited.railsTimeScale, defaults.railsTimeScale,
												  0.1f, "%.1f",
												  "Time scale above which the time warps: the moving bodies leave the "
												  "solver and follow their arcs around the source whose sphere of "
												  "influence holds them.");
		auto regionRadius = static_cast<float>(edited.regionRadius);
		if (gui::widgets::propertyFloat("Region Radius", regionRadius, static_cast<float>(defaults.regionRadius), 100.f,
										"%.0f m",
										"Distance beyond which a body goes to a physics world of its own, with its "
										"own origin, so groups of bodies far apart keep their precision; 0 keeps a "
										"single world."))
			edited.regionRadius = static_cast<double>(regionRadius);
		gui::widgets::propertyLabel("Gravity Model", "Sum: every gravity field adds up. Patched: only the uniform "
													 "fields and the source whose sphere of influence holds the "
													 "body, the conics of the time warp.");
		constexpr std::array<const char*, 2> models{"Sum", "Patched"};
		const auto current = static_cast<size_t>(edited.gravityModel);
		if (gui::widgets::beginCombo("##gravityModel", models[std::min(current, models.size() - 1)])) {
			for (size_t index = 0; index < models.size(); ++index)
				if (ImGui::Selectable(models[index], index == current))
					edited.gravityModel = static_cast<scene::PhysicsSettings::GravityModel>(index);
			ImGui::EndCombo();
		}
		if (gui::widgets::propertyReset(edited.gravityModel != defaults.gravityModel))
			edited.gravityModel = defaults.gravityModel;
		gui::widgets::endProperties();
	}
	ImGui::TextDisabled("One step per simulation tick (%.0f Hz, Project Settings). Applied when Play starts.",
						static_cast<double>(mp_project->simulation.clamped().tickRate));
	gui::widgets::endSection();
	edited = edited.clamped();
	if (edited == before)
		return;
	const commands::CommandTarget target{.registry = mp_commands, .scene = m_scene, .undo = mp_undoManager};
	std::ignore = target.execute(
			"scene.set_physics_settings",
			{{"solver_sub_steps", static_cast<int64_t>(edited.solverSubSteps)},
			 {"worker_count", static_cast<int64_t>(edited.workerCount)},
			 {"interpolate", edited.interpolate},
			 {"gravity", math::vec3{edited.gravity}},
			 {"rails_time_scale", static_cast<double>(edited.railsTimeScale)},
			 {"velocity_steps", static_cast<int64_t>(edited.velocitySteps)},
			 {"position_steps", static_cast<int64_t>(edited.positionSteps)},
			 {"region_radius", edited.regionRadius},
			 {"gravity_model",
			  std::string{edited.gravityModel == scene::PhysicsSettings::GravityModel::Patched ? "Patched" : "Sum"}}});
}

void SceneSettings::renderSimulationSection() const {
	if (!gui::widgets::sectionHeader("Simulation", gui::icon::timer, false).open)
		return;
	const auto before = m_scene->getRandomSeed();
	int seed = static_cast<int>(std::min<uint64_t>(before, std::numeric_limits<int>::max()));
	bool edited = false;
	if (gui::widgets::beginProperties("##simulation")) {
		edited = gui::widgets::propertyInt("Random Seed", seed, 0, 0, std::numeric_limits<int>::max(), "%d",
										   "Seed of the random streams (`math.random`, the entities created in Play): "
										   "the same seed and the same inputs replay the same game.");
		gui::widgets::endProperties();
	}
	const commands::CommandTarget target{.registry = mp_commands, .scene = m_scene, .undo = mp_undoManager};
	std::optional<std::pair<int64_t, std::optional<double>>> subspaceEdit;
	if (gui::widgets::beginProperties("##subspaces")) {
		for (const auto& [id, rate]: m_scene->getSubspaceRates()) {
			auto value = static_cast<float>(rate);
			if (gui::widgets::propertyFloat(std::format("Subspace {} Rate", id).c_str(), value, 1.f, 0.05f, "%.2f",
											"Pace of the clock of the entities with a `Subspace` component of this id, "
											"in times the pace of the scene; 0 stops them."))
				subspaceEdit = std::pair{static_cast<int64_t>(id), std::optional<double>{value}};
		}
		gui::widgets::endProperties();
	}
	if (ImGui::SmallButton("Add Subspace")) {
		int64_t next = 1;
		while (m_scene->getSubspaceRates().contains(static_cast<uint32_t>(next))) ++next;
		subspaceEdit = std::pair{next, std::optional<double>{1.0}};
	}
	ImGui::SetItemTooltip("Give a new subspace its own simulation rate.");
	if (!m_scene->getSubspaceRates().empty()) {
		ImGui::SameLine();
		if (ImGui::SmallButton("Remove Last"))
			subspaceEdit = std::pair{static_cast<int64_t>(m_scene->getSubspaceRates().rbegin()->first),
									 std::optional<double>{}};
	}
	gui::widgets::endSection();
	if (edited)
		std::ignore = target.execute("scene.set_random_seed", {{"seed", static_cast<int64_t>(seed)}});
	if (subspaceEdit.has_value()) {
		commands::CommandArgs args;
		args.set("subspace", subspaceEdit->first);
		if (subspaceEdit->second.has_value())
			args.set("rate", *subspaceEdit->second);
		std::ignore = target.execute("scene.set_subspace_rate", args);
	}
}

void SceneSettings::renderWorldOriginSection() const {
	if (!gui::widgets::sectionHeader("World Origin", gui::icon::globe, false).open)
		return;
	const scene::FloatingOriginSettings defaults;
	const auto& before = m_scene->getFloatingOriginSettings();
	bool enabled = before.enabled;
	auto radius = static_cast<float>(before.shiftRadius);
	commands::CommandArgs args;
	if (gui::widgets::beginProperties("##worldOrigin")) {
		if (gui::widgets::propertyBool("Floating Origin", enabled, defaults.enabled,
									   "Move the world origin onto the primary camera when it goes farther than the "
									   "shift radius, so that far worlds keep a fine precision."))
			args.set("enabled", enabled);
		if (gui::widgets::propertyFloat("Shift Radius", radius, static_cast<float>(defaults.shiftRadius), 10.f,
										"%.0f m", "Distance from the origin beyond which the origin moves."))
			args.set("shift_radius",
					 std::max(static_cast<double>(radius), scene::FloatingOriginSettings::minShiftRadius));
		gui::widgets::endProperties();
	}
	const auto& origin = m_scene->getWorldOrigin();
	std::array<double, 3> edited{origin.x(), origin.y(), origin.z()};
	ImGui::TextUnformatted("Origin");
	ImGui::SameLine();
	ImGui::SetNextItemWidth(-FLT_MIN);
	const bool originEdited = ImGui::InputScalarN("##worldOrigin", ImGuiDataType_Double, edited.data(), 3, nullptr,
												  nullptr, "%.3f", ImGuiInputTextFlags_EnterReturnsTrue);
	gui::widgets::itemTooltip("World Origin", nullptr,
							  "World position of the scene origin: the roots keep their place in the world when it "
							  "moves. The viewport Camera menu moves it to the view or the selection.");
	std::optional<core::UUID> chosenFrame;
	{
		const auto active = m_scene->getActiveFrame();
		const auto activeEntity = m_scene->findEntityByUUID(active);
		ImGui::TextUnformatted("Active Frame");
		ImGui::SameLine();
		ImGui::SetNextItemWidth(-FLT_MIN);
		if (gui::widgets::beginCombo("##activeFrame", activeEntity ? activeEntity.getName().c_str() : "Universe")) {
			if (ImGui::Selectable("Universe", active == core::UUID{0}))
				chosenFrame = core::UUID{0};
			for (const auto [handle, frame, id]: m_scene->view<scene::component::Frame, scene::component::ID>().each())
				if (ImGui::Selectable(scene::Entity{handle, m_scene.get()}.getName().c_str(), id.id == active))
					chosenFrame = id.id;
			ImGui::EndCombo();
		}
		gui::widgets::itemTooltip("Active Frame", nullptr,
								  "Reference frame (an entity with a Frame component) the world origin and the "
								  "physics are expressed in; the entities of the other frames are placed relative to "
								  "it, far away, and not simulated.");
	}
	ImGui::TextDisabled("Entities with a World Position keep it in double.");
	gui::widgets::endSection();
	const commands::CommandTarget target{.registry = mp_commands, .scene = m_scene, .undo = mp_undoManager};
	if (chosenFrame && *chosenFrame != m_scene->getActiveFrame()) {
		commands::CommandArgs frameArgs;
		if (*chosenFrame != core::UUID{0})
			frameArgs.set("entity", static_cast<int64_t>(static_cast<uint64_t>(*chosenFrame)));
		std::ignore = target.execute("scene.set_active_frame", frameArgs);
	}
	if (originEdited)
		std::ignore = target.execute("scene.set_world_origin", {{"x", edited[0]}, {"y", edited[1]}, {"z", edited[2]}});
	if (!args.getValues().empty())
		std::ignore = target.execute("scene.set_floating_origin", args);
}

auto SceneSettings::runCommand(const std::string& iName, const commands::CommandArgs& iArgs) const -> bool {
	const commands::CommandTarget target{.registry = mp_commands, .scene = m_scene, .undo = mp_undoManager};
	return target.execute(iName, iArgs).has_value();
}

namespace {

auto cellsText(const std::vector<math::vec3i>& iCells) -> std::string {
	std::string text;
	for (const auto& cell: iCells) {
		if (!text.empty())
			text += "; ";
		text += std::format("{} {} {}", cell.x(), cell.y(), cell.z());
	}
	return text;
}

auto stateLabel(const scene::WorldCellState iState) -> const char* {
	switch (iState) {
		case scene::WorldCellState::Unloaded:
			return "-";
		case scene::WorldCellState::Loading:
			return "loading";
		case scene::WorldCellState::Loaded:
			return "loaded";
		case scene::WorldCellState::Failed:
			return "failed";
	}
	return "-";
}

auto cellVector(const std::array<int32_t, 3>& iCell) -> math::vec3 {
	return {static_cast<float>(iCell[0]), static_cast<float>(iCell[1]), static_cast<float>(iCell[2])};
}


auto worldPartitionArgs(const scene::WorldPartitionSettings& iSettings) -> commands::CommandArgs {
	const scene::WorldPartitionSettings defaults;
	const auto& settings = iSettings;
	bool enabled = settings.enabled;
	auto cellSize = static_cast<float>(settings.cellSize);
	auto load = static_cast<float>(settings.loadRadius);
	auto unload = static_cast<float>(settings.unloadRadius);
	commands::CommandArgs args;
	if (gui::widgets::beginProperties("##worldPartition")) {
		if (gui::widgets::propertyBool("Streaming", enabled, defaults.enabled,
									   "In Play, merge the scene of each cell near a streaming source (or the camera) "
									   "into this one, in the background, and remove it once every source left."))
			args.set("enabled", enabled);
		if (gui::widgets::propertyFloat("Cell Size", cellSize, static_cast<float>(defaults.cellSize), 1.f, "%.0f m",
										"Side of a cubic cell on world coordinates."))
			args.set("cell_size", std::max(static_cast<double>(cellSize), scene::WorldPartitionSettings::minCellSize));
		if (gui::widgets::propertyFloat("Load Radius", load, static_cast<float>(defaults.loadRadius), 1.f, "%.0f m",
										"A cell loads once a source is nearer than this to it."))
			args.set("load_radius", std::max(static_cast<double>(load), 0.0));
		if (gui::widgets::propertyFloat("Unload Radius", unload, static_cast<float>(defaults.unloadRadius), 1.f,
										"%.0f m", "A loaded cell leaves once every source is farther than this."))
			args.set("unload_radius", std::max(static_cast<double>(unload), 0.0));
		gui::widgets::endProperties();
	}
	return args;
}

void renderWorldCellTable(scene::Scene& ioScene, const scene::WorldPartitionSettings& iSettings,
						  std::vector<math::vec3i>& ioSelectedCells,
						  std::optional<std::pair<math::vec3i, std::string>>& oChangedScene,
						  std::optional<math::vec3i>& oRemoved) {
	const auto& settings = iSettings;
	const bool streamed = ioScene.hasWorldStreamer();
	constexpr ImGuiTableFlags tableFlags = ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerH |
										   ImGuiTableFlags_SizingStretchProp | ImGuiTableFlags_ScrollY;
	const float height =
			std::min(ImGui::GetTextLineHeightWithSpacing() * (static_cast<float>(settings.cells.size()) + 1.5f),
					 ImGui::GetTextLineHeightWithSpacing() * 10.f);
	if (!settings.cells.empty() && ImGui::BeginTable("##worldCells", 4, tableFlags, {0.f, height})) {
		ImGui::TableSetupColumn("Cell", ImGuiTableColumnFlags_WidthFixed);
		ImGui::TableSetupColumn("Scene");
		ImGui::TableSetupColumn("State", ImGuiTableColumnFlags_WidthFixed);
		ImGui::TableSetupColumn("##actions", ImGuiTableColumnFlags_WidthFixed);
		ImGui::TableHeadersRow();
		for (const auto& cell: settings.cells) {
			ImGui::PushID(std::format("{} {} {}", cell.coords.x(), cell.coords.y(), cell.coords.z()).c_str());
			ImGui::TableNextRow();
			ImGui::TableNextColumn();
			const auto selected = std::ranges::find(ioSelectedCells, cell.coords);
			const bool isSelected = selected != ioSelectedCells.end();
			const auto label = std::format("{} {} {}", cell.coords.x(), cell.coords.y(), cell.coords.z());
			if (ImGui::Selectable(label.c_str(), isSelected,
								  ImGuiSelectableFlags_SpanAllColumns | ImGuiSelectableFlags_AllowOverlap)) {
				if (!ImGui::GetIO().KeyCtrl && !ImGui::GetIO().KeyShift)
					ioSelectedCells.clear();
				if (isSelected && (ImGui::GetIO().KeyCtrl || ImGui::GetIO().KeyShift))
					std::erase(ioSelectedCells, cell.coords);
				else
					ioSelectedCells.push_back(cell.coords);
			}
			ImGui::TableNextColumn();
			ImGui::TextUnformatted(cell.scene.c_str());
			if (std::filesystem::path dropped; gui::widgets::assetDropTarget(gui::widgets::AssetKind::Scene, dropped))
				oChangedScene = std::pair{cell.coords, dropped.generic_string()};
			ImGui::TableNextColumn();
			ImGui::TextDisabled("%s", streamed ? stateLabel(ioScene.getWorldStreamer().getState(cell.coords)) : "-");
			ImGui::TableNextColumn();
			if (gui::widgets::iconButton("##open", {.glyph = gui::icon::externalLink,
													.tooltip = "Open",
													.description = "Open the scene of the cell to edit it."}))
				std::ignore = gui::component::openAsset(cell.scene);
			ImGui::SameLine();
			if (gui::widgets::iconButton("##remove", {.glyph = gui::icon::trash2, .tooltip = "Remove the cell"}))
				oRemoved = cell.coords;
			ImGui::PopID();
		}
		ImGui::EndTable();
	}
}

}// namespace

void SceneSettings::renderWorldPartitionSection() {
	if (m_scene->getDocumentKind() != scene::DocumentKind::Scene)
		return;
	if (!gui::widgets::sectionHeader("World Partition", gui::icon::grid3x3, false).open)
		return;
	const auto& settings = m_scene->getWorldPartitionSettings();
	const auto args = worldPartitionArgs(settings);
	if (!args.getValues().empty())
		std::ignore = runCommand("scene.set_world_partition", args);
	std::erase_if(m_selectedCells,
				  [&](const math::vec3i& iCell) -> bool { return settings.findCell(iCell) == nullptr; });
	std::optional<std::pair<math::vec3i, std::string>> changedScene;
	std::optional<math::vec3i> removed;
	renderWorldCellTable(*m_scene, settings, m_selectedCells, changedScene, removed);
	if (changedScene)
		std::ignore = runCommand(
				"scene.set_world_cell_scene",
				{{"cell", cellVector({changedScene->first.x(), changedScene->first.y(), changedScene->first.z()})},
				 {"scene", changedScene->second}});
	if (removed)
		std::ignore = runCommand("scene.remove_world_cells", {{"cells", cellsText({*removed})}});
	ImGui::TextUnformatted("New cell");
	ImGui::SameLine();
	ImGui::SetNextItemWidth(-FLT_MIN);
	ImGui::InputInt3("##newCell", m_newCell.data());
	ImGui::TextDisabled("Drop a scene here to add it at these coordinates.");
	if (std::filesystem::path dropped; gui::widgets::assetDropTarget(gui::widgets::AssetKind::Scene, dropped))
		std::ignore = runCommand("scene.add_world_cell",
								 {{"cell", cellVector(m_newCell)}, {"scene", dropped.generic_string()}});
	if (!m_selectedCells.empty()) {
		ImGui::Text("%zu selected", m_selectedCells.size());
		ImGui::SameLine();
		ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x * 0.5f);
		ImGui::InputInt3("##cellOffset", m_cellOffset.data());
		ImGui::SameLine();
		if (ImGui::Button("Move")) {
			const auto selection = m_selectedCells;
			if (runCommand("scene.move_world_cells",
						   {{"cells", cellsText(selection)}, {"offset", cellVector(m_cellOffset)}})) {
				m_selectedCells.clear();
				const math::vec3i offset{m_cellOffset[0], m_cellOffset[1], m_cellOffset[2]};
				for (const auto& cell: selection) m_selectedCells.push_back(cell + offset);
			}
		}
		ImGui::SameLine();
		if (ImGui::Button("Remove"))
			std::ignore = runCommand("scene.remove_world_cells", {{"cells", cellsText(m_selectedCells)}});
	}
	ImGui::TextDisabled(
			"Ctrl-click selects several cells; the viewport outlines every cell, the loaded ones in green.");
	gui::widgets::endSection();
}

void SceneSettings::renderScriptSection() {
	const bool hud = m_scene->getDocumentKind() == scene::DocumentKind::Hud;
	if (!hud && m_scene->getDocumentKind() != scene::DocumentKind::Scene)
		return;
	if (!gui::widgets::sectionHeader("Script", gui::icon::fileCode2, false).open)
		return;
	m_scriptEdit = m_scene->getSceneScript();
	const auto before = m_scriptEdit.scriptPath.empty() ? std::string{} : m_scriptEdit.toYaml();
	gui::component::setInspectedScene(m_scene.get());
	gui::component::renderProps(m_scriptEdit);
	const auto after = m_scriptEdit.scriptPath.empty() ? std::string{} : m_scriptEdit.toYaml();
	if (after != before) {
		const commands::CommandTarget target{.registry = mp_commands, .scene = m_scene, .undo = mp_undoManager};
		std::ignore = target.execute("scene.set_script", {{"script", after}});
	}
	if (hud)
		ImGui::TextDisabled("Runs in every scene that draws this HUD and defines the callbacks of its widgets.");
	else
		ImGui::TextDisabled("Runs before the entity scripts, with the same hooks and no entity (no entity_id).");
	gui::widgets::endSection();
}

void SceneSettings::renderHudSection() {
	if (!gui::widgets::sectionHeader("HUD", gui::icon::panelsTopLeft, false).open)
		return;
	const auto& own = m_scene->getHudPath();
	const std::string& projectDefault = mp_project->defaultHud;
	const auto choose = [this](const commands::CommandArgs& iArgs) -> void {
		const commands::CommandTarget target{.registry = mp_commands, .scene = m_scene, .undo = mp_undoManager};
		std::ignore = target.execute("scene.set_hud", iArgs);
	};
	std::string preview = std::format("Project default ({})", projectDefault.empty() ? "none" : projectDefault);
	if (own)
		preview = own->empty() ? "None" : *own;
	const bool open = gui::widgets::beginCombo("##hud", preview.c_str());
	if (open) {
		if (!m_hudChoiceOpen)
			m_hudFiles = listAssets(mp_project->projectDirectory, ".owlhud");
		if (ImGui::Selectable("Project default", !own))
			choose({{"use_default", true}});
		if (ImGui::Selectable("None", own && own->empty()))
			choose({{"path", std::string{}}});
		for (const auto& file: m_hudFiles) {
			if (ImGui::Selectable(file.c_str(), own && *own == file))
				choose({{"path", file}});
		}
		ImGui::EndCombo();
	}
	m_hudChoiceOpen = open;
	if (std::filesystem::path dropped; gui::widgets::assetDropTarget(gui::widgets::AssetKind::Hud, dropped))
		choose({{"path", dropped.generic_string()}});
	ImGui::TextDisabled("Drawn over the scene in pixels, shared by the scenes naming the same file.");
	renderHudThemeChoice();
	gui::widgets::endSection();
}

void SceneSettings::renderTransitionSection() {
	if (m_scene->getDocumentKind() != scene::DocumentKind::Scene ||
		!gui::widgets::sectionHeader("Transition", gui::icon::clapperboard, false).open)
		return;
	const auto& own = m_scene->getLoadingScreen();
	const auto choose = [this](const std::string& iPath) -> void {
		const commands::CommandTarget target{.registry = mp_commands, .scene = m_scene, .undo = mp_undoManager};
		std::ignore = target.execute("scene.set_loading_screen", {{"path", iPath}});
	};
	ImGui::TextUnformatted("Loading screen");
	const bool open = gui::widgets::beginCombo("##loadingScreen", own.empty() ? "Plain cover" : own.c_str());
	if (open) {
		if (!m_loadingChoiceOpen) {
			m_loadingFiles = listAssets(mp_project->projectDirectory, ".owl");
			const auto huds = listAssets(mp_project->projectDirectory, ".owlhud");
			m_loadingFiles.insert(m_loadingFiles.end(), huds.begin(), huds.end());
		}
		if (ImGui::Selectable("Plain cover", own.empty()))
			choose({});
		for (const auto& file: m_loadingFiles) {
			if (ImGui::Selectable(file.c_str(), own == file))
				choose(file);
		}
		ImGui::EndCombo();
	}
	m_loadingChoiceOpen = open;
	if (std::filesystem::path dropped; gui::widgets::assetDropTarget(gui::widgets::AssetKind::Scene, dropped) ||
									   gui::widgets::assetDropTarget(gui::widgets::AssetKind::Hud, dropped))
		choose(dropped.generic_string());
	ImGui::TextDisabled("Drawn and updated while `scene.transition_to` loads the next scene; its scripts read "
						"`scene.get_load_progress()`.");
	gui::widgets::endSection();
}

void SceneSettings::renderHudThemeChoice() {
	const auto& own = m_scene->getHudThemePath();
	const std::string& projectDefault = mp_project->defaultHudTheme;
	const auto choose = [this](const commands::CommandArgs& iArgs) -> void {
		const commands::CommandTarget target{.registry = mp_commands, .scene = m_scene, .undo = mp_undoManager};
		std::ignore = target.execute("scene.set_hud_theme", iArgs);
	};
	std::string preview = std::format("Project default ({})", projectDefault.empty() ? "none" : projectDefault);
	if (own)
		preview = own->empty() ? "None" : *own;
	ImGui::TextUnformatted("Theme");
	const bool open = gui::widgets::beginCombo("##hudTheme", preview.c_str());
	if (open) {
		if (!m_themeChoiceOpen)
			m_themeFiles = listAssets(mp_project->projectDirectory, ".owlhudtheme");
		if (ImGui::Selectable("Project default", !own))
			choose({{"use_default", true}});
		if (ImGui::Selectable("None", own && own->empty()))
			choose({{"path", std::string{}}});
		for (const auto& file: m_themeFiles) {
			if (ImGui::Selectable(file.c_str(), own && *own == file))
				choose({{"path", file}});
		}
		ImGui::EndCombo();
	}
	m_themeChoiceOpen = open;
	if (std::filesystem::path dropped; gui::widgets::assetDropTarget(gui::widgets::AssetKind::HudTheme, dropped))
		choose({{"path", dropped.generic_string()}});
	ImGui::TextDisabled("Styles the widgets naming a style; the project's default theme when none is chosen.");
}

void SceneSettings::renderCostSection() {
	if (m_scene->status != scene::Scene::Status::Editing)
		return;
	constexpr double period = 1.0;
	if (const double now = ImGui::GetTime(); now >= m_nextCostCheck || m_costScene.lock() != m_scene) {
		m_costs = findSceneCosts(*m_scene);
		m_costScene = m_scene;
		m_nextCostCheck = now + period;
	}
	if (m_costs.empty() || !gui::widgets::sectionHeader("Cost", gui::icon::triangleAlert, false).open)
		return;
	for (size_t index = 0; index < m_costs.size(); ++index) {
		const auto& [entity, message] = m_costs[index];
		ImGui::PushID(static_cast<int>(index));
		if (gui::widgets::iconButton("##select", {.glyph = gui::icon::locate, .tooltip = "Select the entity"}))
			if (const auto found = m_scene->findEntityByUUID(entity); found && m_select)
				m_select(found);
		ImGui::SameLine();
		ImGui::TextWrapped("%s", message.c_str());
		ImGui::PopID();
	}
	gui::widgets::endSection();
}

void SceneSettings::onImGuiRender() {
	if (!m_visible)
		return;

	if (!ImGui::Begin(panelWindow::title(gui::icon::settings2, "Scene Settings", panelWindow::sceneSettings).c_str(),
					  &m_visible)) {
		ImGui::End();
		return;
	}

	if (mp_project == nullptr || !m_scene) {
		ImGui::TextDisabled("Open a scene to edit its settings.");
		ImGui::End();
		return;
	}

	m_frameSnapshot = serializeConfig(m_scene->getEnabledRenderers());

	switch (m_scene->status) {
		case scene::Scene::Status::Editing:
			ImGui::TextDisabled("Active scene — editing");
			break;
		case scene::Scene::Status::Playing:
			ImGui::TextDisabled("Active scene — playing");
			break;
		case scene::Scene::Status::Ended:
			ImGui::TextDisabled("Active scene — %s", m_scene->getPlayOutcome().has_value()
															 ? m_scene->getPlayOutcome()->name.c_str()
															 : "ended");
			break;
	}
	ImGui::Separator();

	renderCostSection();
	renderPhysicsSection();
	renderSimulationSection();
	renderWorldOriginSection();
	renderWorldPartitionSection();
	renderHudSection();
	renderTransitionSection();
	renderScriptSection();

	if (!gui::widgets::sectionHeader("Renderer Stack", gui::icon::layers, false).open) {
		ImGui::End();
		return;
	}
	if (mp_project->rendererStack.isEmpty()) {
		ImGui::TextWrapped("The active project declares no renderer stack — only an "
						   "implicit `Renderer2D` is active. Edit the project settings to "
						   "compose a stack first.");
		gui::widgets::endSection();
		ImGui::End();
		return;
	}
	ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
	ImGui::TextWrapped("Layers listed here are emitted in this order; project layers "
					   "omitted from the list still run after, in project order.");
	ImGui::PopStyleColor();
	ImGui::Spacing();

	bool changed = renderRendererStackSection();
	if (renderAddLayerSection())
		changed = true;
	gui::widgets::endSection();

	if (changed) {
		const auto afterYaml = serializeConfig(m_scene->getEnabledRenderers());
		if (afterYaml != m_frameSnapshot) {
			const commands::CommandTarget target{.registry = mp_commands, .scene = m_scene, .undo = mp_undoManager};
			std::ignore = target.execute("scene.set_renderers", {{"config", afterYaml}});
			m_frameSnapshot = afterYaml;
			m_dirty = true;
		}
	}

	ImGui::End();
}

}// namespace owl::nest::panel
