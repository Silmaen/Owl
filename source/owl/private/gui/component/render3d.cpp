/**
 * @file render3d.cpp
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
#include "renderer/MaterialGraph.h"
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
#include <map>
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
#include <vector>

using namespace owl::scene;
using namespace owl::scene::component;

namespace owl::gui::component {

using namespace detail;

namespace {
// One field: its override box (when asked), its reset button, then its widget, greyed while not overridden.
template<typename T, typename Draw>
void materialField(MaterialEdit& ioEdit, const renderer::MaterialField iField, const char* iLabel, T& ioValue,
				   const T* iInherited, const T& iDefault, Draw&& iDraw) {
	const auto bit = static_cast<uint32_t>(iField);
	bool overridden = true;
	ImGui::PushID(iLabel);
	if (ioEdit.boxes) {
		overridden = (ioEdit.fields & bit) != 0;
		bool checked = overridden;
		if (ImGui::Checkbox("##override", &checked)) {
			if (checked) {
				if (iInherited != nullptr)
					ioValue = *iInherited;
				ioEdit.fields |= bit;
			} else {
				ioEdit.fields &= ~bit;
			}
			overridden = checked;
			ioEdit.changed = true;
		}
		fieldTooltip("Override this field; unchecked, the material's value is used.");
		ImGui::SameLine();
	}
	resetSlot(ioEdit, bit, ioEdit.boxes ? overridden : !std::equal_to<T>{}(ioValue, iDefault));
	ImGui::PopID();
	T shown = (overridden || iInherited == nullptr) ? ioValue : *iInherited;
	ImGui::BeginDisabled(!overridden);
	if (std::forward<Draw>(iDraw)(iLabel, shown) && overridden) {
		ioValue = shown;
		ioEdit.changed = true;
	}
	ImGui::EndDisabled();
}

// A field named by its member of `MaterialParameters`.
template<typename T, typename Draw>
void memberField(MaterialEdit& ioEdit, const renderer::MaterialField iField, const char* iLabel,
				 T renderer::MaterialParameters::* iMember, Draw&& iDraw) {
	materialField(ioEdit, iField, iLabel, ioEdit.values.*iMember,
				  ioEdit.inherited != nullptr ? &(ioEdit.inherited->*iMember) : nullptr, defaultMaterial().*iMember,
				  std::forward<Draw>(iDraw));
}

constexpr std::array<const char*, renderer::g_materialMapCount> g_materialMapLabels{
		"Base colour map", "Metallic map", "Normal map", "Occlusion map", "Emissive map", "Roughness map"};

// Colour of a field that is not a number: sRGB colour edit.
template<typename Vec>
auto drawColor(const char* iLabel, Vec& ioColor) -> bool {
	if constexpr (std::is_same_v<Vec, math::vec4>)
		return prop::ColorEdit4(iLabel, ioColor.data());
	else
		return prop::ColorEdit3(iLabel, ioColor.data());
}

// Name of a map or empty text for a file material slot.
auto fileMaterialOf(const MeshRenderer& iComponent, const size_t iSlot) -> shared<const renderer::Material> {
	if (!iComponent.mesh || iSlot >= iComponent.mesh->getSubmeshes().size())
		return nullptr;
	return iComponent.mesh->getFileMaterial(iSlot);
}

// Values a slot's overrides replace: its resolved material, else the material it names, else the file's.
auto inheritedValuesOf(const MeshRenderer& iComponent, const MeshRenderer::MaterialSlot& iSlot, const size_t iIndex)
		-> std::optional<renderer::MaterialParameters> {
	if (iSlot.resolved)
		return iSlot.resolved->getParameters();
	if (!iSlot.material.empty() && app::Application::instanced()) {
		if (const auto material = app::Application::get().getEngineContext().getMaterialLibrary().get(iSlot.material))
			return material->getParameters();
		return std::nullopt;
	}
	if (const auto material = fileMaterialOf(iComponent, iIndex))
		return material->getParameters();
	return std::nullopt;
}

// The graph parameters a slot overrides for this entity: one text per parameter, empty for the material's own value.
auto renderGraphValues(MeshRenderer::MaterialSlot& ioSlot, const renderer::MaterialGraph* iGraph) -> bool {
	bool changed = false;
	std::vector<std::string> names;
	if (iGraph != nullptr)
		for (const auto& parameter: iGraph->parameters) names.push_back(parameter.name);
	for (const auto& name: ioSlot.graphValues | std::views::keys)
		if (!std::ranges::contains(names, name))
			names.push_back(name);
	for (const auto& name: names) {
		const auto found = ioSlot.graphValues.find(name);
		std::string text = found != ioSlot.graphValues.end() ? found->second : std::string{};
		const auto inherited = ioSlot.resolved ? ioSlot.resolved->getGraphValues().find(name)
											   : std::map<std::string, std::string>::const_iterator{};
		const bool hasInherited = ioSlot.resolved && inherited != ioSlot.resolved->getGraphValues().end();
		if (prop::row(name.c_str(), [&](const char* iId) -> bool {
				return ImGui::InputTextWithHint(iId, hasInherited ? inherited->second.c_str() : "", &text);
			})) {
			if (text.empty())
				ioSlot.graphValues.erase(name);
			else
				ioSlot.graphValues[name] = text;
			changed = true;
		}
		fieldTooltip("Value of the graph parameter for this entity only: numbers separated by spaces, or a texture "
					 "path; empty keeps the value of the material (Lua entity.set_material_param).");
	}
	return changed;
}

// One material slot: the material asset, then the fields it overrides for this entity.
auto renderMaterialSlot(const MeshRenderer& iComponent, MeshRenderer::MaterialSlot& ioSlot, const size_t iIndex)
		-> bool {
	bool changed = false;
	ImGui::PushID(static_cast<int>(iIndex));
	const auto fileMaterial = fileMaterialOf(iComponent, iIndex);
	if (ioSlot.material.empty() && fileMaterial) {
		ImGui::ColorButton("##fileColor", vec(fileMaterial->getParameters().baseColor),
						   ImGuiColorEditFlags_AlphaPreview | ImGuiColorEditFlags_NoTooltip);
		ImGui::SameLine();
		ImGui::TextDisabled("File material");
	}
	if (assetPathRow("Material", ioSlot.material.generic_string(), "File material", "Open the material.")) {
		ioSlot.material.clear();
		changed = true;
	}
	if (std::filesystem::path dropped; extensionDropTarget({".owlmat"}, dropped)) {
		ioSlot.material = dropped;
		changed = true;
	}
	if (ImGui::TreeNodeEx("Overrides", ImGuiTreeNodeFlags_SpanAvailWidth)) {
		const auto inherited = inheritedValuesOf(iComponent, ioSlot, iIndex);
		if (renderMaterialFields(ioSlot.overrides.values, ioSlot.overrides.fields, true,
								 inherited ? &*inherited : nullptr))
			changed = true;
		ImGui::TreePop();
	}
	if (const auto graph = ioSlot.resolved ? ioSlot.resolved->getGraph() : nullptr;
		(graph && !graph->parameters.empty()) || !ioSlot.graphValues.empty()) {
		if (ImGui::TreeNodeEx("Graph Values", ImGuiTreeNodeFlags_SpanAvailWidth)) {
			if (renderGraphValues(ioSlot, graph.get()))
				changed = true;
			ImGui::TreePop();
		}
	}
	ImGui::PopID();
	if (changed)
		ioSlot.invalidate();
	return changed;
}

// The "Materials" section of a mesh renderer: one slot per submesh of the loaded mesh.
void renderMaterialSlots(MeshRenderer& ioComponent) {
	const size_t count = ioComponent.mesh ? ioComponent.mesh->getSubmeshes().size() : ioComponent.materials.size();
	if (count == 0 ||
		!ImGui::TreeNodeEx("Materials", ImGuiTreeNodeFlags_DefaultOpen | ImGuiTreeNodeFlags_SpanAvailWidth))
		return;
	for (size_t index = 0; index < count; ++index) {
		const auto label = std::format("Slot {}", index);
		if (!ImGui::TreeNodeEx(label.c_str(), ImGuiTreeNodeFlags_DefaultOpen | ImGuiTreeNodeFlags_SpanAvailWidth))
			continue;
		if (index < ioComponent.materials.size()) {
			std::ignore = renderMaterialSlot(ioComponent, ioComponent.materials[index], index);
		} else {
			MeshRenderer::MaterialSlot scratch;
			if (renderMaterialSlot(ioComponent, scratch, index)) {
				ioComponent.materials.resize(index + 1);
				ioComponent.materials[index] = std::move(scratch);
			}
		}
		ImGui::TreePop();
	}
	ImGui::TreePop();
}

void renderLightShape(Light& ioComponent, const Light& iDefaults) {
	if (ioComponent.type == Light::Type::Rectangle) {
		resettable("Size", ioComponent.size, iDefaults.size, [](const char* iId, math::vec2& ioField) -> bool {
			if (!prop::DragFloat2(iId, &ioField.x(), 0.01f, g_minAreaSize, 1000.f))
				return false;
			ioField = {std::max(ioField.x(), g_minAreaSize), std::max(ioField.y(), g_minAreaSize)};
			return true;
		});
		fieldTooltip(
				"Width (along X) and height (along Y) of the emitting rectangle, in world units: the power spreads "
				"over it, a larger panel gives softer highlights and shadows.");
	}
	if (ioComponent.type == Light::Type::Disc || ioComponent.type == Light::Type::Sphere) {
		resetFloat("Radius", ioComponent.radius, iDefaults.radius, 0.005f, g_minAreaSize, 1000.f);
		fieldTooltip("Radius of the emitting disc or sphere, in world units: larger gives softer highlights and "
					 "shadows.");
	}
	if (ioComponent.type == Light::Type::Spot) {
		constexpr float maxAngle = 89.f;
		if (resetDegrees("Inner Angle", ioComponent.innerAngle, iDefaults.innerAngle, 0.f, maxAngle))
			ioComponent.outerAngle = std::max(ioComponent.outerAngle, ioComponent.innerAngle);
		fieldTooltip("Half angle of the cone at full intensity, in degrees.");
		if (resetDegrees("Outer Angle", ioComponent.outerAngle, iDefaults.outerAngle, 0.f, maxAngle))
			ioComponent.innerAngle = std::min(ioComponent.innerAngle, ioComponent.outerAngle);
		fieldTooltip("Half angle of the cone where the light reaches zero, in degrees.");
	}
}

// A double field with its reset slot, dragged at a speed proportional to the value.
auto resetDouble(const char* iLabel, double& ioValue, const double iDefault, const double iMin, const double iMax,
				 const char* iFormat = "%.1f") -> bool {
	return resettable(iLabel, ioValue, iDefault, [&](const char* iId, double& ioField) -> bool {
		const float speed = static_cast<float>(std::max(std::abs(ioField) * 0.002, 0.01));
		return prop::row(iId, [&](const char* iRowId) -> bool {
			if (!ImGui::DragScalar(iRowId, ImGuiDataType_Double, &ioField, speed, &iMin, &iMax, iFormat))
				return false;
			ioField = std::clamp(ioField, iMin, iMax);
			return true;
		});
	});
}

void renderPlanetShape(renderer::PlanetSettings& ioSettings) {
	const renderer::PlanetSettings defaults;
	resetDouble("Radius", ioSettings.radius, defaults.radius, 1.0, 1e12, "%.1f m");
	fieldTooltip("Radius of the sea surface, in metres (Earth: 6 371 000).");
	resetFloat("Height Scale", ioSettings.heightScale, defaults.heightScale, 0.5f, 0.f, 1e7f, "%.1f m");
	fieldTooltip("Height of the highest ground (a height value of 1) above the lowest (0), in metres.");
	resetFloat("Sea Level", ioSettings.seaLevel, defaults.seaLevel, 0.005f, 0.f, 1.f);
	fieldTooltip("Height value of the sea: lower ground is flattened to it and drawn as sea.");
	resetFloat("Detail", ioSettings.detailAmplitude, defaults.detailAmplitude, 0.002f, 0.f, 1.f);
	fieldTooltip("Amplitude of the noise added to the heights of the graph, in height values.");
	resetFloat("Detail Frequency", ioSettings.detailFrequency, defaults.detailFrequency, 0.1f, 0.f, 10000.f);
	fieldTooltip("Cycles of the detail noise around the planet.");
	resetUint("Detail Octaves", ioSettings.detailOctaves, defaults.detailOctaves, 0.05f, 1,
			  renderer::g_planetMaxDetailOctaves);
	fieldTooltip("Layers of the detail noise, each finer and weaker than the one before.");
	resetFloat("Detail Lacunarity", ioSettings.detailLacunarity, defaults.detailLacunarity, 0.01f, 1.f, 4.f);
	fieldTooltip("How much finer each octave of the detail is than the one before.");
	resetFloat("Detail Gain", ioSettings.detailGain, defaults.detailGain, 0.005f, 0.f, 1.f);
	fieldTooltip("How much weaker each octave of the detail is than the one before.");
	resetFloat("Detail Mask", ioSettings.detailMask, defaults.detailMask, 0.005f, 0.f, 1.f);
	fieldTooltip("Above 0, the detail fades toward the low ground of the height map: smooth plains, rough peaks.");
	resetFloat("Micro Relief", ioSettings.microAmplitude, defaults.microAmplitude, 0.01f, 0.f, 1e4f, "%.2f m");
	fieldTooltip("Height of a fine relief drawn near the camera only; the collision keeps the ground without it.");
	if (ioSettings.microAmplitude > 0.f) {
		resetFloat("Micro Wavelength", ioSettings.microWavelength, defaults.microWavelength, 0.05f, 0.01f, 1e6f,
				   "%.2f m");
		fieldTooltip("Size of the bumps of the micro relief, in metres.");
	}
}

// The base shape of a planet: a sphere, an ellipsoid, a union of spheres or a mesh, with radial bumps.
void renderPlanetBaseShape(renderer::PlanetShape& ioShape) {
	const renderer::PlanetShape defaults;
	if (resettable("Base Shape", ioShape.kind, defaults.kind, drawEnum<renderer::PlanetShapeKind>) &&
		ioShape.kind == renderer::PlanetShapeKind::Spheres && ioShape.spheres.empty()) {
		ioShape.spheres.push_back({.centre = {-0.35f, 0.f, 0.f}, .radius = 0.55f});
		ioShape.spheres.push_back({.centre = {0.4f, 0.05f, 0.f}, .radius = 0.45f});
	}
	fieldTooltip("What the relief stands on: a sphere of the radius, an ellipsoid, the smooth union of spheres or the "
				 "outer surface of a mesh. The shape is centred on its centre of mass, where the gravity pulls from, "
				 "and must be seen whole from there.");
	switch (ioShape.kind) {
		case renderer::PlanetShapeKind::Ellipsoid:
			drawVec3Control("Axes", ioShape.axes, 1.f);
			fieldTooltip("Semi-axes of the ellipsoid along X, Y and Z, in planet radii (0.05 to 1).");
			break;
		case renderer::PlanetShapeKind::Spheres:
			{
				std::optional<size_t> removed;
				for (size_t index = 0; index < ioShape.spheres.size(); ++index) {
					ImGui::PushID(static_cast<int>(index));
					auto& sphere = ioShape.spheres[index];
					ImGui::SeparatorText(std::format("Sphere {}", index + 1).c_str());
					drawVec3Control("Centre", sphere.centre, 0.f);
					fieldTooltip("Centre of the sphere, in planet radii.");
					resetFloat("Sphere Radius", sphere.radius, 1.f, 0.005f, 0.01f, 1.f, "%.3f radii");
					if (ImGui::Button("Remove"))
						removed = index;
					ImGui::PopID();
				}
				if (removed.has_value())
					ioShape.spheres.erase(ioShape.spheres.begin() + static_cast<std::ptrdiff_t>(*removed));
				ImGui::BeginDisabled(ioShape.spheres.size() >= renderer::g_planetMaxShapeSpheres);
				if (ImGui::Button("Add Sphere"))
					ioShape.spheres.push_back({.centre = {0.f, 0.f, 0.f}, .radius = 0.5f});
				ImGui::EndDisabled();
				fieldTooltip("Spheres joined into the shape, at most eight.");
				resetFloat("Smoothness", ioShape.smoothness, defaults.smoothness, 0.005f, 0.f, 1.f, "%.3f radii");
				fieldTooltip("Width of the smooth joint between two spheres; 0 is a sharp crease.");
				break;
			}
		case renderer::PlanetShapeKind::Mesh:
			if (assetPathRow("Shape Mesh", ioShape.mesh, "drop a mesh", "The mesh whose outer surface is the shape."))
				ioShape.mesh.clear();
			if (std::filesystem::path dropped; widgets::assetDropTarget(widgets::AssetKind::Any, dropped)) {
				if (const auto extension = dropped.extension();
					extension == ".glb" || extension == ".gltf" || extension == ".obj")
					ioShape.mesh = dropped.generic_string();
			}
			break;
		case renderer::PlanetShapeKind::Sphere:
			break;
	}
	resetFloat("Bumps", ioShape.noiseAmplitude, defaults.noiseAmplitude, 0.002f, 0.f, 0.5f, "%.3f radii");
	fieldTooltip("Height of the radial bumps added to the shape, in planet radii; 0 keeps it smooth.");
	if (ioShape.noiseAmplitude > 0.f) {
		resetFloat("Bump Frequency", ioShape.noiseFrequency, defaults.noiseFrequency, 0.05f, 0.f, 1000.f);
		fieldTooltip("Cycles of the bumps around the body.");
	}
}

void renderPlanetLod(renderer::PlanetSettings& ioSettings) {
	const renderer::PlanetSettings defaults;
	resetUint("Max Level", ioSettings.maxLevel, defaults.maxLevel, 0.1f, 0, renderer::g_planetMaxLevel);
	fieldTooltip("Deepest level of the quadtree of a cube face: each level halves the chunks near the camera.");
	resetFloat("LOD Factor", ioSettings.lodFactor, defaults.lodFactor, 0.01f, 0.5f, 16.f);
	fieldTooltip("A chunk splits while the camera is closer than this many times its size: higher is finer.");
	resetUint("Chunk Resolution", ioSettings.chunkResolution, defaults.chunkResolution, 0.2f, 2,
			  renderer::g_planetMaxChunkResolution);
	fieldTooltip("Quads along a side of a chunk.");
	resetFloat("Geomorphing", ioSettings.geomorphRange, defaults.geomorphRange, 0.01f, 0.f, 1.f);
	fieldTooltip("Above 0, the ground of a chunk blends toward the coarser level as the camera nears the distance "
				 "where they switch, so the relief does not pop; higher blends over a longer distance.");
	resetDouble("Scaled Space", ioSettings.scaledSpaceDistance, defaults.scaledSpaceDistance, 0.0, 1e15, "%.0f m");
	fieldTooltip("Beyond this distance from its centre the planet is drawn shrunk toward the camera, its angular size "
				 "kept, with the coarsest chunks only; 0 never.");
}

void renderPlanetCollision(PlanetCollision& ioCollision) {
	const PlanetCollision defaults;
	resetCheckbox("Collision", ioCollision.enabled, defaults.enabled);
	fieldTooltip("The ground collides with the dynamic bodies and stops the physics rays (layer 0).");
	if (!ioCollision.enabled)
		return;
	resetFloat("Patch Size", ioCollision.patchSize, defaults.patchSize, 0.5f, PlanetCollision::minPatchSize,
			   PlanetCollision::maxPatchSize, "%.1f m");
	fieldTooltip("Side of a collider patch on the ground: the patches are built around each dynamic body near the "
				 "ground.");
	resetUint("Patch Resolution", ioCollision.patchResolution, defaults.patchResolution, 0.2f,
			  PlanetCollision::minPatchResolution, PlanetCollision::maxPatchResolution);
	fieldTooltip("Quads along a side of a collider patch: the patch size over this is the spacing of the ground "
				 "samples.");
}

// A band of a layer rule: its start, its end and its blend.
void renderPlanetBand(const char* iName, float& ioMin, float& ioMax, float& ioBlend, const float iLow,
					  const float iHigh, const char* iTooltip) {
	const auto label = [iName](const char* iField) -> std::string { return std::format("{} {}", iName, iField); };
	resetFloat(label("Min").c_str(), ioMin, iLow, 0.002f, iLow, iHigh, "%.3f");
	resetFloat(label("Max").c_str(), ioMax, iHigh, 0.002f, iLow, iHigh, "%.3f");
	resetFloat(label("Blend").c_str(), ioBlend, 0.f, 0.002f, 0.f, iHigh - iLow, "%.3f");
	fieldTooltip(iTooltip);
}

// The look and the rules of one ground layer.
void renderPlanetLayer(renderer::PlanetLayer& ioLayer, const bool iBase) {
	const renderer::PlanetLayer defaults;
	prop::InputText("Name", &ioLayer.name);
	fieldTooltip("Name of the layer, what the surface object rules target.");
	resetColor("Colour", ioLayer.color, defaults.color);
	fieldTooltip("Tint of the layer, and its colour seen from afar where the texture fades out.");
	std::ignore = drawMapField("Texture", ioLayer.texture);
	fieldTooltip("Albedo texture tiled on the ground, drop an image; empty for the plain colour.");
	std::ignore = drawMapField("Normal", ioLayer.normal);
	fieldTooltip("Normal map tiled on the ground like the texture (OpenGL convention, green up), drop an image; it "
				 "fades out with the texture. Empty for the normal of the ground.");
	resetFloat("Tiling", ioLayer.tiling, defaults.tiling, 0.1f, 0.01f, renderer::g_planetMaxLayerTiling, "%.2f m");
	fieldTooltip("Length of the ground one repeat of the texture covers, in metres.");
	resetFloat("Roughness", ioLayer.roughness, defaults.roughness, 0.005f, 0.f, 1.f);
	fieldTooltip("Perceptual roughness of the layer, blended with the other layers like the colour: low is glossy, "
				 "high is matte.");
	if (iBase) {
		ImGui::TextDisabled("The first layer covers the ground the others leave.");
		return;
	}
	renderPlanetBand("Altitude", ioLayer.minAltitude, ioLayer.maxAltitude, ioLayer.altitudeBlend,
					 -renderer::g_planetLayerAltitudeLimit, renderer::g_planetLayerAltitudeLimit,
					 "Altitudes the layer covers (0 at the sea, 1 at the highest ground, negative on a seabed): whole "
					 "from the min to the max, fading out over the blend beyond them.");
	renderPlanetBand("Slope", ioLayer.minSlope, ioLayer.maxSlope, ioLayer.slopeBlend, 0.f, 2.f,
					 "Steepness the layer covers (1 minus the cosine of the angle with the planet up).");
	renderPlanetBand("Latitude", ioLayer.minLatitude, ioLayer.maxLatitude, ioLayer.latitudeBlend, 0.f, 1.f,
					 "Latitudes the layer covers, 0 on the equator and 1 at the poles.");
	renderPlanetBand("Noise", ioLayer.minNoise, ioLayer.maxNoise, ioLayer.noiseBlend, 0.f, 1.f,
					 "Values of the regional noise the layer covers: a narrow band paints it over some regions only.");
	drawVec3Control("Facing Axis", ioLayer.facingAxis, defaults.facingAxis.z());
	fieldTooltip("Axis of the planet the facing band measures against: the layer can cover one hemisphere, a leading "
				 "face or a day side.");
	renderPlanetBand("Facing", ioLayer.minFacing, ioLayer.maxFacing, ioLayer.facingBlend, -1.f, 1.f,
					 "Facings the layer covers: the cosine between the planet up and the facing axis, 1 on the side "
					 "the axis points to, -1 on the other.");
	resetFloat("Polar Drop", ioLayer.polarDrop, defaults.polarDrop, 0.005f, -2.f, 2.f);
	fieldTooltip("Altitude the altitude band drops by at the poles: a lower snow line there.");
	resetFloat("Noise Shift", ioLayer.noiseShift, defaults.noiseShift, 0.005f, -2.f, 2.f);
	fieldTooltip("Altitude the altitude band moves by with the regional bias (the noise times the biome strength): a "
				 "snow line or a shore that wanders over the regions.");
}

void renderPlanetLayers(renderer::PlanetSettings& ioSettings) {
	const renderer::PlanetSettings defaults;
	resetCheckbox("Layered", ioSettings.layered, defaults.layered);
	fieldTooltip("Colour the ground per pixel from layers chosen by altitude, slope, latitude and a regional noise, "
				 "instead of the colour ramp above.");
	if (!ioSettings.layered)
		return;
	if (prop::BeginCombo("Biome Preset", "Apply a preset...")) {
		for (const auto biome: magic_enum::enum_values<renderer::PlanetBiome>()) {
			if (ImGui::Selectable(std::string{magic_enum::enum_name(biome)}.c_str()))
				ioSettings.layers = renderer::makePlanetBiomeLayers(biome);
		}
		ImGui::EndCombo();
	}
	fieldTooltip("Replace the layers by the ready-made ones of a kind of planet (temperate, desert, tundra, volcanic, "
				 "airless); undo brings the previous ones back.");
	std::optional<size_t> removed;
	std::optional<std::pair<size_t, size_t>> swapped;
	for (size_t index = 0; index < ioSettings.layers.size(); ++index) {
		ImGui::PushID(static_cast<int>(index));
		auto& layer = ioSettings.layers[index];
		const std::string title =
				std::format("{}: {}###layer", index + 1, layer.name.empty() ? std::string{"(unnamed)"} : layer.name);
		if (ImGui::TreeNodeEx(title.c_str(), ImGuiTreeNodeFlags_SpanAvailWidth)) {
			renderPlanetLayer(layer, index == 0);
			ImGui::BeginDisabled(index == 0);
			if (ImGui::Button("Move Up"))
				swapped = std::pair{index - 1, index};
			ImGui::EndDisabled();
			ImGui::SameLine();
			ImGui::BeginDisabled(index + 1 >= ioSettings.layers.size());
			if (ImGui::Button("Move Down"))
				swapped = std::pair{index, index + 1};
			ImGui::EndDisabled();
			ImGui::SameLine();
			ImGui::BeginDisabled(ioSettings.layers.size() <= 1);
			if (ImGui::Button("Remove"))
				removed = index;
			ImGui::EndDisabled();
			ImGui::TreePop();
		}
		ImGui::PopID();
	}
	if (swapped.has_value())
		std::swap(ioSettings.layers[swapped->first], ioSettings.layers[swapped->second]);
	if (removed.has_value())
		ioSettings.layers.erase(ioSettings.layers.begin() + static_cast<std::ptrdiff_t>(*removed));
	ImGui::BeginDisabled(ioSettings.layers.size() >= renderer::g_planetMaxLayers);
	if (ImGui::Button("Add Layer")) {
		renderer::PlanetLayer layer;
		layer.name = std::format("layer{}", ioSettings.layers.size() + 1);
		ioSettings.layers.push_back(std::move(layer));
	}
	ImGui::EndDisabled();
	fieldTooltip("Layers stack in order, each one covering those above it in the list where its rules hold; at most "
				 "eight.");
	resetFloat("Biome Strength", ioSettings.biomeStrength, defaults.biomeStrength, 0.005f, 0.f, 1.f);
	fieldTooltip("Strength of the regional bias the Noise Shift of the layers follows.");
	resetFloat("Biome Frequency", ioSettings.biomeFrequency, defaults.biomeFrequency, 0.05f, 0.f, 1000.f);
	fieldTooltip("Cycles of the regional noise around the planet.");
	resetFloat("Texture Fade Start", ioSettings.textureFadeStart, defaults.textureFadeStart, 1.f, 0.f, 1e9f, "%.0f m");
	fieldTooltip("Distance from which the layer textures start to fade to their plain colours.");
	resetFloat("Texture Fade End", ioSettings.textureFadeEnd, defaults.textureFadeEnd, 1.f, 0.f, 1e9f, "%.0f m");
	fieldTooltip("Distance from which only the plain colours remain.");
}

void renderPlanetShells(renderer::PlanetSettings& ioSettings) {
	const renderer::PlanetShell defaults;
	std::optional<size_t> removed;
	for (size_t index = 0; index < ioSettings.shells.size(); ++index) {
		ImGui::PushID(static_cast<int>(index));
		auto& shell = ioSettings.shells[index];
		const bool ring = shell.kind == renderer::PlanetShellKind::Ring;
		ImGui::SeparatorText(std::format("{} {}", ring ? "Ring" : "Clouds", index + 1).c_str());
		resettable("Kind", shell.kind, defaults.kind, drawEnum<renderer::PlanetShellKind>);
		fieldTooltip("Clouds: a sphere above the sea. Ring: a flat annulus in the equatorial plane.");
		std::ignore = drawMapField("Texture", shell.texture);
		fieldTooltip("Density of the clouds (luminance, or alpha when it has one), colour of the ring.");
		resetColor("Colour", shell.color, defaults.color);
		resetFloat("Opacity", shell.opacity, defaults.opacity, 0.005f, 0.f, 1.f);
		fieldTooltip("Opacity of the shell.");
		resetFloat("Rotation", shell.rotation, defaults.rotation, 0.5f, -1e6f, 1e6f, "%.1f deg");
		fieldTooltip("Angle of the shell about the axis of the planet at time 0.");
		resetFloat("Spin", shell.spin, defaults.spin, 0.01f, -1e4f, 1e4f, "%.2f deg/s");
		fieldTooltip("Turn about the axis of the planet, in degrees per second.");
		if (ring) {
			resetFloat("Inner Radius", shell.innerRadius, defaults.innerRadius, 0.01f, 1.f, 100.f, "%.2f radii");
			resetFloat("Outer Radius", shell.outerRadius, defaults.outerRadius, 0.01f, 1.f, 100.f, "%.2f radii");
			fieldTooltip("Edges of the ring, in planet radii.");
			prop::Checkbox("Casts Shadow", &shell.castShadow);
			fieldTooltip("The ring casts its shadow on the planet by its opacity (the first ring that casts).");
			prop::Checkbox("Receives Planet Shadow", &shell.receivePlanetShadow);
			fieldTooltip("The ring lies in the shadow of the planet where the planet hides the sun from it.");
			resetFloat("Ring Thickness", shell.ringThickness, defaults.ringThickness, 10.f, 0.f, 1e9f, "%.0f m");
			fieldTooltip("Thickness of the ring: its opacity deepens as the view grazes it; 0 for a flat sheet.");
		} else {
			resetFloat("Height", shell.height, defaults.height, 0.5f, 0.f, 1e8f, "%.1f m");
			fieldTooltip(
					"Height of the clouds above the sea surface, in metres (the base of the layer when volumetric).");
			prop::Checkbox("Volumetric", &shell.volumetric);
			fieldTooltip(
					"Ray march the clouds as a layer of medium near them; the textured sphere draws from afar, and "
					"its texture is the weather map.");
			if (shell.volumetric) {
				resetFloat("Thickness", shell.thickness, defaults.thickness, 10.f, 1.f, 1e7f, "%.0f m");
				fieldTooltip("Thickness of the layer above its base.");
				resetFloat("Coverage", shell.coverage, defaults.coverage, 0.005f, 0.f, 1.f);
				fieldTooltip("Share of the layer the noise fills; the weather map doubles it where it is white.");
				resetFloat("Cloud Type", shell.cloudType, defaults.cloudType, 0.005f, 0.f, 1.f);
				fieldTooltip("From flat stratus (0) to towering cumulus (1).");
				resetFloat("Extinction", shell.extinction, defaults.extinction, 0.0005f, 1e-6f, 10.f, "%.4f /m");
				fieldTooltip("How fast the cloud hides what is behind it, at full density.");
				resetFloat("Noise Scale", shell.noiseScale, defaults.noiseScale, 10.f, 1.f, 1e7f, "%.0f m");
				fieldTooltip("Size of the features of the clouds.");
				resetFloat("Volumetric Range", shell.volumetricRange, defaults.volumetricRange, 100.f, 0.f, 1e9f,
						   "%.0f m");
				fieldTooltip("Height of the eye over the top of the layer beyond which the textured sphere draws.");
			}
		}
		if (ImGui::Button("Remove"))
			removed = index;
		ImGui::PopID();
	}
	if (removed.has_value())
		ioSettings.shells.erase(ioSettings.shells.begin() + static_cast<std::ptrdiff_t>(*removed));
	ImGui::BeginDisabled(ioSettings.shells.size() >= renderer::g_planetMaxShells);
	if (ImGui::Button("Add Clouds"))
		ioSettings.shells.push_back({});
	ImGui::SameLine();
	if (ImGui::Button("Add Ring")) {
		renderer::PlanetShell ring;
		ring.kind = renderer::PlanetShellKind::Ring;
		ring.opacity = 0.9f;
		ioSettings.shells.push_back(ring);
	}
	ImGui::EndDisabled();
	fieldTooltip("Clouds and rings drawn over the terrain, at most four.");
}

void renderPlanetScatter(renderer::PlanetSettings& ioSettings) {
	const renderer::PlanetScatterRule defaults;
	const size_t layerCount = std::min(ioSettings.layers.size(), renderer::g_planetMaxLayers);
	std::optional<size_t> removed;
	for (size_t index = 0; index < ioSettings.scatter.size(); ++index) {
		ImGui::PushID(static_cast<int>(index));
		auto& rule = ioSettings.scatter[index];
		ImGui::SeparatorText(std::format("Rule {}", index + 1).c_str());
		if (assetPathRow("Mesh", rule.mesh, "drop a mesh", "The mesh placed on the ground."))
			rule.mesh.clear();
		if (std::filesystem::path dropped; widgets::assetDropTarget(widgets::AssetKind::Any, dropped)) {
			if (const auto extension = dropped.extension();
				extension == ".glb" || extension == ".gltf" || extension == ".obj")
				rule.mesh = dropped.generic_string();
		}
		resetFloat("Density", rule.density, defaults.density, 0.0001f, 0.f, 100.f, "%.4f /m2");
		fieldTooltip("Objects per square metre of ground, before the limits below.");
		resetFloat("Min Altitude", rule.minAltitude, defaults.minAltitude, 0.005f, 0.f, 1.f);
		resetFloat("Max Altitude", rule.maxAltitude, defaults.maxAltitude, 0.005f, 0.f, 1.f);
		fieldTooltip("Land altitudes the objects stand between: 0 at the sea, 1 at the highest ground.");
		resetFloat("Max Slope", rule.maxSlope, defaults.maxSlope, 0.005f, 0.f, 2.f);
		fieldTooltip("Steepest ground an object stands on (1 minus the cosine of its angle with the planet up).");
		for (size_t layer = 0; layer < layerCount; ++layer) {
			const std::string& name = ioSettings.layers[layer].name;
			if (name.empty())
				continue;
			ImGui::PushID(static_cast<int>(layer));
			const auto found = std::ranges::find(rule.layers, name);
			bool allowed = found != rule.layers.end();
			if (prop::row(std::format("On {}", name).c_str(),
						  [&](const char* iRowId) -> bool { return ImGui::Checkbox(iRowId, &allowed); })) {
				if (allowed)
					rule.layers.push_back(name);
				else
					rule.layers.erase(found);
			}
			ImGui::PopID();
		}
		fieldTooltip(
				"Ground layers the objects stand on (the dominant layer of the point); none checked is any layer.");
		resetFloat("Distance", rule.distance, defaults.distance, 1.f, 1.f, 1e6f, "%.0f m");
		fieldTooltip(
				"Distance from the camera within which the objects are placed and drawn; they shrink to nothing over "
				"its last tenth.");
		resetFloat("Min Scale", rule.minScale, defaults.minScale, 0.01f, 0.001f, 1000.f);
		resetFloat("Max Scale", rule.maxScale, defaults.maxScale, 0.01f, 0.001f, 1000.f);
		fieldTooltip("Range of the random uniform scale of the objects.");
		resettable("Seed", rule.seed, defaults.seed, [](const char* iId, uint64_t& ioField) -> bool {
			return prop::row(iId, [&](const char* iRowId) -> bool {
				return ImGui::InputScalar(iRowId, ImGuiDataType_U64, &ioField);
			});
		});
		fieldTooltip("Seed of the placement: the same seed puts the objects at the same places.");
		resetCheckbox("Collide", rule.collide, defaults.collide);
		fieldTooltip("The objects collide: the convex hull of the mesh stands in the collision patches of the planet, "
					 "so a craft sets down on them, tips over or hits them.");
		ImGui::BeginDisabled(!rule.collide);
		resetFloat("Collide Scale", rule.collideScale, defaults.collideScale, 0.01f, 0.f, 1000.f);
		fieldTooltip("Smallest scale of an object that collides, 0 for all: the pebbles stay drawn only.");
		ImGui::EndDisabled();
		resetCheckbox("Cast Shadows", rule.castShadows, defaults.castShadows);
		fieldTooltip("The objects cast shadows: off for grass and pebbles, their shadows cost as much as they do.");
		ImGui::BeginDisabled(!rule.castShadows);
		resetFloat("Shadow Distance", rule.shadowDistance, defaults.shadowDistance, 1.f, 0.f, 1e6f, "%.0f m");
		fieldTooltip("Distance from the camera within which they cast shadows, 0 for the distance of the rule.");
		ImGui::EndDisabled();
		resetFloat("Impostor Distance", rule.impostorDistance, defaults.impostorDistance, 1.f, 0.f, 1e6f, "%.0f m");
		fieldTooltip("Distance from the camera past which each object is one card showing a picture of the mesh, "
					 "without shadow; 0 for never. For dense rules seen far away, a forest for example.");
		resetFloat("Ground Cover", rule.groundCover, defaults.groundCover, 0.005f, 0.f, 1.f);
		fieldTooltip(
				"How much the ground takes the look of the objects where the rule places them, past their distance "
				"and up to orbit, so a forest seems to go on; 0 leaves the ground as it is.");
		ImGui::BeginDisabled(!(rule.groundCover > 0.f));
		resetColor("Ground Colour", rule.groundColor, defaults.groundColor);
		fieldTooltip("Colour of the ground there: that of the objects seen from afar.");
		resetFloat("Ground Roughness", rule.groundRoughness, defaults.groundRoughness, 0.005f, 0.f, 1.f);
		fieldTooltip("Roughness of the ground there, near 1 for foliage and rubble.");
		ImGui::EndDisabled();
		if (ImGui::Button("Remove"))
			removed = index;
		ImGui::PopID();
	}
	if (removed.has_value())
		ioSettings.scatter.erase(ioSettings.scatter.begin() + static_cast<std::ptrdiff_t>(*removed));
	ImGui::BeginDisabled(ioSettings.scatter.size() >= renderer::g_planetMaxScatterRules);
	if (ImGui::Button("Add Rule"))
		ioSettings.scatter.push_back({});
	ImGui::EndDisabled();
	fieldTooltip("Rules placing copies of a mesh on the ground around the camera, at most sixteen.");
}

void renderPlanetLandforms(renderer::PlanetSettings& ioSettings) {
	const renderer::PlanetLandform defaults;
	std::optional<size_t> removed;
	for (size_t index = 0; index < ioSettings.landforms.size(); ++index) {
		ImGui::PushID(static_cast<int>(index));
		auto& landform = ioSettings.landforms[index];
		ImGui::SeparatorText(std::format("Landform {}", index + 1).c_str());
		enumCombo("Kind", landform.kind);
		fieldTooltip("Cap: the directions within the angle of the axis (a basin, a plateau, a hemisphere). Band: the "
					 "directions at the angle from the axis (a ridge or a trench, round the equator at 90).");
		drawVec3Control("Axis", landform.axis, defaults.axis.y());
		fieldTooltip("Axis of the planet frame the angle is measured from.");
		resetFloat("Angle", landform.angle, defaults.angle, 0.1f, 0.f, 180.f, "%.1f deg");
		fieldTooltip("Cap: angular radius of its whole part. Band: angle of its middle from the axis.");
		resetFloat("Width", landform.width, defaults.width, 0.1f, 0.f, 180.f, "%.1f deg");
		fieldTooltip("Angle over which the landform fades out, 0 for a step.");
		resetFloat("Height", landform.height, defaults.height, 0.005f, -2.f, 2.f);
		fieldTooltip(
				"Height value added at its whole part (the height map spans 0 to 1), negative to lower the ground.");
		if (ImGui::Button("Remove"))
			removed = index;
		ImGui::PopID();
	}
	if (removed.has_value())
		ioSettings.landforms.erase(ioSettings.landforms.begin() + static_cast<std::ptrdiff_t>(*removed));
	ImGui::BeginDisabled(ioSettings.landforms.size() >= renderer::g_planetMaxLandforms);
	if (ImGui::Button("Add Landform"))
		ioSettings.landforms.push_back({});
	ImGui::EndDisabled();
	fieldTooltip("Relief at places of the planet over the height map: a lower hemisphere, a ridge round the equator, "
				 "a basin; at most sixteen.");
}

void renderPlanetStamps(renderer::PlanetSettings& ioSettings) {
	const renderer::PlanetStamp defaults;
	std::optional<size_t> removed;
	for (size_t index = 0; index < ioSettings.stamps.size(); ++index) {
		ImGui::PushID(static_cast<int>(index));
		auto& stamp = ioSettings.stamps[index];
		ImGui::SeparatorText(std::format("Stamp {}", index + 1).c_str());
		enumCombo("Kind", stamp.kind);
		fieldTooltip("Flatten: the ground brought to the height over the sea level (a pad). Raise: lifted by the "
					 "height (a mound). Dig: lowered by it (a pit).");
		drawVec3Control("Direction", stamp.direction, defaults.direction.y());
		fieldTooltip("Direction of its centre from the centre of the planet, in the planet frame.");
		resetFloat("Radius", stamp.radius, defaults.radius, 0.5f, 0.f, 1e8f, "%.1f m");
		fieldTooltip("Radius over which it acts fully, along the ground.");
		resetFloat("Falloff", stamp.falloff, defaults.falloff, 0.5f, 0.f, 1e8f, "%.1f m");
		fieldTooltip("Metres beyond the radius over which it fades out, 0 for a step.");
		resetFloat("Height", stamp.height, defaults.height, 0.1f, -1e7f, 1e7f, "%.1f m");
		fieldTooltip("Flatten: height over the sea level. Raise, Dig: metres added or taken.");
		if (ImGui::Button("Remove"))
			removed = index;
		ImGui::PopID();
	}
	if (removed.has_value())
		ioSettings.stamps.erase(ioSettings.stamps.begin() + static_cast<std::ptrdiff_t>(*removed));
	ImGui::BeginDisabled(ioSettings.stamps.size() >= renderer::g_planetMaxStamps);
	if (ImGui::Button("Add Stamp"))
		ioSettings.stamps.push_back({});
	ImGui::EndDisabled();
	fieldTooltip("Edits of the ground at places, applied last in order: a flat pad, a mound, a pit (Lua "
				 "scene.planet_stamp adds them while the game runs).");
}

// A choice among the liquids of a planet; with `iDry`, an empty name for none.
auto drawLiquidChoice(const char* iLabel, std::string& ioName, const renderer::PlanetSettings& iSettings,
					  const bool iDry) -> bool {
	bool changed = false;
	const std::string current = ioName.empty() ? std::string{"(dry)"} : ioName;
	if (!prop::BeginCombo(iLabel, current.c_str()))
		return false;
	if (iDry && ImGui::Selectable("(dry)", ioName.empty())) {
		ioName.clear();
		changed = true;
	}
	for (const auto& liquid: iSettings.liquids) {
		if (ImGui::Selectable(liquid.name.c_str(), liquid.name == ioName)) {
			ioName = liquid.name;
			changed = true;
		}
	}
	ImGui::EndCombo();
	return changed;
}

void renderPlanetLiquids(renderer::PlanetSettings& ioSettings) {
	const renderer::PlanetSettings defaults;
	resetCheckbox("Sea", ioSettings.sea, defaults.sea);
	fieldTooltip("The body has a sea: lower ground is drawn as sea. Off (or no ocean and a dry sea liquid), the ground "
				 "keeps its relief and its layers at every height.");
	resettable("Sea Liquid", ioSettings.seaLiquid, defaults.seaLiquid,
			   [&ioSettings](const char* iId, std::string& ioField) -> bool {
				   return drawLiquidChoice(iId, ioField, ioSettings, true);
			   });
	fieldTooltip("Liquid of the sea: its deep colour is the colour of the sea, an ocean or not; dry without an ocean "
				 "draws no sea.");
	resetCheckbox("Ocean", ioSettings.ocean, defaults.ocean);
	fieldTooltip(
			"Draw the sea as its liquid: shallow to deep colour with the depth, the sun glint, the sky reflected at "
			"grazing angles and its emission.");
	resetCheckbox("Waves", ioSettings.waves, defaults.waves);
	fieldTooltip("Animated waves on the liquids and foam along the shores.");
	if (ioSettings.waves) {
		resetFloat("Wave Height", ioSettings.waveHeight, defaults.waveHeight, 0.01f, 0.f, 100.f, "%.2f m");
		fieldTooltip("Height of the largest wave.");
		resetFloat("Wave Length", ioSettings.waveLength, defaults.waveLength, 0.1f, 0.1f, 1e4f, "%.1f m");
		fieldTooltip("Length of the largest wave; the shorter ones follow it.");
		resetFloat("Foam Depth", ioSettings.foamDepth, defaults.foamDepth, 0.05f, 0.f, 1e3f, "%.2f m");
		fieldTooltip("Depth of liquid under which the shore foams; 0 draws no foam.");
	}
	resetCheckbox("Seabed", ioSettings.seabed, defaults.seabed);
	fieldTooltip("Keep the relief of the sea floor, for the drawing and the physics, the sea surface drawn over it; a "
				 "camera under the surface sees the fog of the liquid and the surface from below.");
	std::optional<size_t> removed;
	const renderer::PlanetLiquid liquidDefaults;
	for (size_t index = 0; index < ioSettings.liquids.size(); ++index) {
		ImGui::PushID(static_cast<int>(index));
		auto& liquid = ioSettings.liquids[index];
		ImGui::SeparatorText(liquid.name.empty() ? "(unnamed)" : liquid.name.c_str());
		prop::InputText("Name", &liquid.name);
		fieldTooltip("Name the sea and the rivers refer to the liquid by.");
		resetColor("Shallow", liquid.shallowColor, liquidDefaults.shallowColor);
		resetColor("Deep", liquid.deepColor, liquidDefaults.deepColor);
		fieldTooltip("Colours of the liquid at the shore and where it is deep.");
		resetFloat("Depth", liquid.depth, liquidDefaults.depth, 0.5f, 0.01f, 1e7f, "%.1f m");
		fieldTooltip("Depth at which the liquid takes its deep colour.");
		resetColor("Emission Colour", liquid.emissionColor, liquidDefaults.emissionColor);
		resetFloat("Emission", liquid.emission, liquidDefaults.emission, 1.f, 0.f, 1e6f, "%.0f nits");
		fieldTooltip("Light the liquid emits whatever the sun (lava): it glows on the night side. 0 emits none.");
		resetFloat("Roughness", liquid.roughness, liquidDefaults.roughness, 0.005f, 0.f, 1.f);
		fieldTooltip("Perceptual roughness of the surface: low gives a sharp sun glint, high spreads it.");
		resetFloat("Density", liquid.density, liquidDefaults.density, 10.f, 0.f, 1e5f, "%.0f kg/m3");
		fieldTooltip("Density of the liquid: the buoyancy of a spherical Fluid on the planet entity.");
		resetFloat("Flow Speed", liquid.flowSpeed, liquidDefaults.flowSpeed, 0.01f, -1e3f, 1e3f, "%.2f m/s");
		fieldTooltip("Drift of the waves of the liquid, in metres per second.");
		resetColor("Fog Colour", liquid.fogColor, liquidDefaults.fogColor);
		resetFloat("Fog Density", liquid.fogDensity, liquidDefaults.fogDensity, 0.001f, 0.f, 1e3f, "%.3f /m");
		fieldTooltip("The view under the surface (with a seabed) fades into the fog colour by this much per metre.");
		resetFloat("Reflectivity", liquid.reflectivity, liquidDefaults.reflectivity, 0.005f, 0.f, 1.f);
		fieldTooltip("Share of the light reflected head-on: 0.02 for water, 0.8 for a liquid metal.");
		resetFloat("Clarity", liquid.clarity, liquidDefaults.clarity, 0.1f, 0.f, 1e5f);
		resetFloat("Iridescence", liquid.iridescence, liquidDefaults.iridescence, 0.01f, 0.f, 1.f);
		fieldTooltip("Rainbow sheen of the surface: oil, a soap film.");
		if (prop::BeginCombo("Pattern", std::string{magic_enum::enum_name(liquid.pattern)}.c_str())) {
			for (const auto pattern: magic_enum::enum_values<renderer::PlanetLiquidPattern>())
				if (ImGui::Selectable(std::string{magic_enum::enum_name(pattern)}.c_str(), pattern == liquid.pattern))
					liquid.pattern = pattern;
			ImGui::EndCombo();
		}
		fieldTooltip("A second matter over the liquid, carried by its current: plates of crust with the liquid in the "
					 "cracks, thin veins, or wide swirls.");
		if (liquid.pattern != renderer::PlanetLiquidPattern::None) {
			resetColor("Pattern Colour", liquid.patternColor, liquidDefaults.patternColor);
			resetFloat("Pattern Scale", liquid.patternScale, liquidDefaults.patternScale, 0.1f, 0.05f, 4096.f,
					   "%.1f m");
			fieldTooltip("Size of a plate, of the space between veins or of a swirl.");
			resetFloat("Pattern Amount", liquid.patternAmount, liquidDefaults.patternAmount, 0.01f, 0.f, 1.f);
			fieldTooltip("Share of the surface the second matter takes.");
			resetFloat("Pattern Glow", liquid.patternGlow, liquidDefaults.patternGlow, 0.01f, 0.f, 10.f);
			fieldTooltip(
					"Share of the emission the second matter gives: 0 for a cold crust, above 1 for bright veins.");
			resetFloat("Pattern Roughness", liquid.patternRoughness, liquidDefaults.patternRoughness, 0.005f, 0.f, 1.f);
			fieldTooltip("Perceptual roughness of the second matter.");
		}
		ImGui::BeginDisabled(ioSettings.liquids.size() <= 1);
		if (ImGui::Button("Remove"))
			removed = index;
		ImGui::EndDisabled();
		ImGui::PopID();
	}
	if (removed.has_value())
		ioSettings.liquids.erase(ioSettings.liquids.begin() + static_cast<std::ptrdiff_t>(*removed));
	ImGui::BeginDisabled(ioSettings.liquids.size() >= renderer::g_planetMaxLiquids);
	for (const auto preset: magic_enum::enum_values<renderer::PlanetLiquidPreset>()) {
		// Rows of three buttons.
		if (static_cast<uint32_t>(preset) % 3 != 0)
			ImGui::SameLine();
		const std::string label = std::format("Add {}", magic_enum::enum_name(preset));
		if (ImGui::Button(label.c_str())) {
			auto liquid = renderer::PlanetLiquid::preset(preset);
			const std::string base = liquid.name;
			for (uint32_t suffix = 2; ioSettings.findLiquid(liquid.name) >= 0; ++suffix)
				liquid.name = std::format("{}{}", base, suffix);
			ioSettings.liquids.push_back(std::move(liquid));
		}
	}
	ImGui::EndDisabled();
	fieldTooltip("Liquids of the planet, at most eight: the sea takes one, each river another.");
}

void renderPlanetLook(renderer::PlanetSettings& ioSettings) {
	const renderer::PlanetSettings defaults;
	resetColor("Low Land", ioSettings.lowColor, defaults.lowColor);
	resetColor("High Land", ioSettings.highColor, defaults.highColor);
	resetColor("Peaks", ioSettings.peakColor, defaults.peakColor);
	fieldTooltip("Colours of the land by height, from the shore to the peaks; the sea takes the deep colour of its "
				 "liquid.");
	resetCheckbox("Atmosphere", ioSettings.atmosphere, defaults.atmosphere);
	fieldTooltip("Draw the atmosphere shell: the sky from the ground, the blue limb from orbit.");
	if (!ioSettings.atmosphere)
		return;
	resetFloat("Thickness", ioSettings.atmosphereHeight, defaults.atmosphereHeight, 0.5f, 0.f, 1e8f, "%.1f m");
	fieldTooltip("Height of the atmosphere above the sea surface, in metres (Earth: 100 000).");
	resettable("Rayleigh", ioSettings.rayleighDepth, defaults.rayleighDepth,
			   [](const char* iId, math::vec3& ioField) -> bool {
				   return prop::DragFloat3(iId, ioField.data(), 0.001f, 0.f, 10.f, "%.3f");
			   });
	fieldTooltip("Optical depth of the air at the zenith per channel (red, green, blue): the colour of the sky.");
	resetFloat("Haze", ioSettings.mieDepth, defaults.mieDepth, 0.001f, 0.f, 10.f);
	fieldTooltip("Optical depth of the haze (Mie): the glow around the sun.");
	resetFloat("Intensity", ioSettings.scatteringIntensity, defaults.scatteringIntensity, 0.01f, 0.f, 1000.f);
	fieldTooltip("Strength of the scattered sunlight.");
	resetFloat("Sky From", ioSettings.skyFadeStart, defaults.skyFadeStart, 10.f, 0.f, 1e9f, "%.0f m");
	fieldTooltip("Altitude above the sea where the sky of the Environment (the stars) starts to show.");
	resetFloat("Sky Until", ioSettings.skyFadeEnd, defaults.skyFadeEnd, 10.f, 0.f, 1e9f, "%.0f m");
	fieldTooltip("Altitude where the sky is whole: below it the camera of the scene sees the sky fade out into the "
				 "atmosphere. 0 keeps the sky as authored at every altitude.");
	resetCheckbox("Continuous", ioSettings.atmosphereContinuous, defaults.atmosphereContinuous);
	fieldTooltip("One atmosphere from both sides: the ground gets the light the air scatters and the light it absorbs "
				 "along the view, from orbit as from the ground, so crossing the top of the atmosphere does not change "
				 "the look. Replaces the aerial distance.");
	resetCheckbox("Veil Objects", ioSettings.atmosphereVeilObjects, defaults.atmosphereVeilObjects);
	fieldTooltip(
			"With Continuous, the meshes (crafts, buildings, surface objects) get the same air as the ground at "
			"their place, so the far ones fade into the haze. Where several planets have it, the one whose air the "
			"camera is in, or nearest to, veils the meshes.");
	resetFloat("Aerial Distance", ioSettings.aerialDistance, defaults.aerialDistance, 10.f, 0.f, 1e9f, "%.0f m");
	fieldTooltip("Distance over which the ground fades two thirds of the way into the colour of the sky (aerial "
				 "perspective), darker on the night side. 0 draws none.");
	std::ignore = drawMapField("Night Lights", ioSettings.nightLights);
	fieldTooltip("Equirectangular image of the lights of the night side (cities), drop an image; empty for none.");
	resetFloat("Night Intensity", ioSettings.nightIntensity, defaults.nightIntensity, 1.f, 0.f, 1e6f, "%.0f nits");
	fieldTooltip("Luminance of a white texel of the night lights; they fade out where the sun rises. 0 draws none.");
	std::ignore = drawMapField("Overlay", ioSettings.overlay);
	fieldTooltip("Equirectangular image laid over the ground (a resource map, a scan, lit colonies), drop an image or "
				 "name a runtime texture of Lua texture.create; empty for none.");
	if (!ioSettings.overlay.empty()) {
		enumCombo("Overlay Blend", ioSettings.overlayBlend);
		fieldTooltip("Mix: over the ground by the opacity and the alpha of the image. Multiply: darkening the ground. "
					 "Emit: glowing at the emission, by day and night. EmitNight: glowing on the night side only (lit "
					 "colonies). The overlay takes the place of the night lights.");
		resetFloat("Overlay Opacity", ioSettings.overlayOpacity, defaults.overlayOpacity, 0.01f, 0.f, 1.f);
		fieldTooltip("Opacity of a Mix or Multiply overlay.");
		resetFloat("Overlay Emission", ioSettings.overlayEmission, defaults.overlayEmission, 1.f, 0.f, 1e6f,
				   "%.0f nits");
		fieldTooltip("Luminance of a white texel of an Emit or EmitNight overlay.");
	}
}
}// namespace

auto renderMaterialFields(renderer::MaterialParameters& ioValues, uint32_t& ioFields, const bool iShowOverrides,
						  const renderer::MaterialParameters* iInherited) -> bool {
	using Field = renderer::MaterialField;
	using P = renderer::MaterialParameters;
	MaterialEdit edit{.values = ioValues, .fields = ioFields, .inherited = iInherited, .boxes = iShowOverrides};
	const auto unit = [](const char* iLabel, float& ioValue) -> bool { return drawUnitFloat(iLabel, ioValue); };
	const auto channel = drawEnum<renderer::TextureChannel>;

	const bool anything = iShowOverrides ? ioFields != 0 : ioValues.differingFields(defaultMaterial()) != 0;
	ImGui::BeginDisabled(!anything);
	if (ImGui::Button(std::format("{} Reset all", icon::rotateCcw).c_str()))
		edit.reset = renderer::g_allMaterialFields;
	fieldTooltip(iShowOverrides ? "Stop overriding every field." : "Give every field its default value.");
	ImGui::EndDisabled();

	ImGui::SeparatorText("Surface");
	memberField(edit, Field::ShadingModel, "Shading", &P::shadingModel, drawEnum<renderer::ShadingModel>);
	memberField(edit, Field::BaseColor, "Base colour", &P::baseColor, drawColor<math::vec4>);
	memberField(edit, Field::Metallic, "Metallic", &P::metallic, unit);
	memberField(edit, Field::Ior, "IOR", &P::ior, [](const char* iLabel, float& ioValue) -> bool {
		return prop::DragFloat(iLabel, &ioValue, 0.005f, 1.f, 3.f, "%.3f");
	});
	fieldTooltip("Index of refraction of a dielectric: water 1.33, plastic and glass 1.5, diamond 2.42. Sets the "
				 "reflection at normal incidence (4 % at 1.5); metals ignore it.");
	memberField(edit, Field::Roughness, "Roughness", &P::roughness, unit);
	memberField(edit, Field::NormalScale, "Normal scale", &P::normalScale,
				[](const char* iLabel, float& ioValue) -> bool { return drawUnitFloat(iLabel, ioValue, 0.f, 4.f); });
	memberField(edit, Field::NormalConvention, "Normal convention", &P::normalConvention,
				drawEnum<renderer::NormalConvention>);
	fieldTooltip("OpenGl when the green of the normal map points up the image (glTF, Blender, nor_gl), DirectX when "
				 "it points down (Unreal, nor_dx).");
	memberField(edit, Field::OcclusionStrength, "Occlusion", &P::occlusionStrength, unit);
	memberField(edit, Field::DoubleSided, "Double sided", &P::doubleSided,
				[](const char* iLabel, bool& ioValue) -> bool { return prop::Checkbox(iLabel, &ioValue); });

	ImGui::SeparatorText("Maps");
	const auto mapRow = [&](const renderer::MaterialMap iMap) -> void {
		const auto index = static_cast<size_t>(iMap);
		materialField(edit, renderer::mapField(iMap), g_materialMapLabels[index], ioValues.maps[index],
					  iInherited != nullptr ? &iInherited->maps[index] : nullptr, defaultMaterial().maps[index],
					  drawMapField);
	};
	mapRow(renderer::MaterialMap::BaseColor);
	mapRow(renderer::MaterialMap::Metallic);
	memberField(edit, Field::MetallicChannel, "Metallic channel", &P::metallicChannel, channel);
	mapRow(renderer::MaterialMap::Roughness);
	memberField(edit, Field::RoughnessChannel, "Roughness channel", &P::roughnessChannel, channel);
	mapRow(renderer::MaterialMap::Occlusion);
	memberField(edit, Field::OcclusionChannel, "Occlusion channel", &P::occlusionChannel, channel);
	mapRow(renderer::MaterialMap::Normal);
	mapRow(renderer::MaterialMap::Emissive);
	const auto& occlusion = ioValues.maps[static_cast<size_t>(renderer::MaterialMap::Occlusion)];
	ImGui::BeginDisabled(occlusion.empty());
	if (ImGui::Button("Use the occlusion map as ARM")) {
		ioValues.maps[static_cast<size_t>(renderer::MaterialMap::Metallic)] = occlusion;
		ioValues.maps[static_cast<size_t>(renderer::MaterialMap::Roughness)] = occlusion;
		ioValues.occlusionChannel = renderer::TextureChannel::R;
		ioValues.roughnessChannel = renderer::TextureChannel::G;
		ioValues.metallicChannel = renderer::TextureChannel::B;
		if (iShowOverrides)
			ioFields |= static_cast<uint32_t>(Field::MetallicMap) | static_cast<uint32_t>(Field::RoughnessMap) |
						static_cast<uint32_t>(Field::MetallicChannel) | static_cast<uint32_t>(Field::RoughnessChannel) |
						static_cast<uint32_t>(Field::OcclusionChannel);
		edit.changed = true;
	}
	fieldTooltip("One image packing occlusion in R, roughness in G and metallic in B: it becomes the metallic and "
				 "roughness maps too, each reading its channel.");
	ImGui::EndDisabled();

	ImGui::SeparatorText("Emission");
	memberField(edit, Field::Emissive, "Emissive", &P::emissive, drawColor<math::vec3>);
	memberField(edit, Field::EmissiveLuminance, "Luminance (cd/m2)", &P::emissiveLuminance,
				[](const char* iLabel, float& ioValue) -> bool {
					return prop::DragFloat(iLabel, &ioValue, 10.f, 0.f, 1.e7f, "%.0f", ImGuiSliderFlags_Logarithmic);
				});

	ImGui::SeparatorText("Layers");
	memberField(edit, Field::Clearcoat, "Clearcoat", &P::clearcoat, unit);
	memberField(edit, Field::ClearcoatRoughness, "Clearcoat roughness", &P::clearcoatRoughness, unit);
	memberField(edit, Field::ClearcoatIor, "Clearcoat IOR", &P::clearcoatIor,
				[](const char* iLabel, float& ioValue) -> bool {
					return prop::DragFloat(iLabel, &ioValue, 0.005f, 1.f, 3.f, "%.3f");
				});
	memberField(edit, Field::SheenColor, "Sheen colour", &P::sheenColor, drawColor<math::vec3>);
	memberField(edit, Field::SheenRoughness, "Sheen roughness", &P::sheenRoughness, unit);
	memberField(edit, Field::Anisotropy, "Anisotropy", &P::anisotropy,
				[](const char* iLabel, float& ioValue) -> bool { return drawUnitFloat(iLabel, ioValue, -1.f, 1.f); });
	memberField(edit, Field::AnisotropyRotation, "Anisotropy rotation", &P::anisotropyRotation, drawDegrees);

	const auto shading =
			(iShowOverrides && iInherited != nullptr && (ioFields & static_cast<uint32_t>(Field::ShadingModel)) == 0)
					? iInherited->shadingModel
					: ioValues.shadingModel;
	if (shading == renderer::ShadingModel::Toon) {
		ImGui::SeparatorText("Toon");
		memberField(edit, Field::ToonBands, "Bands", &P::toonBands, [](const char* iLabel, uint32_t& ioValue) -> bool {
			int bands = static_cast<int>(ioValue);
			if (!prop::DragInt(iLabel, &bands, 0.1f, 1, 16))
				return false;
			ioValue = static_cast<uint32_t>(std::clamp(bands, 1, 16));
			return true;
		});
		memberField(edit, Field::ToonRim, "Rim", &P::toonRim, unit);
	}

	ImGui::SeparatorText("Alpha");
	memberField(edit, Field::AlphaMode, "Alpha mode", &P::alphaMode, drawEnum<renderer::AlphaMode>);
	memberField(edit, Field::AlphaCutoff, "Alpha cutoff", &P::alphaCutoff, unit);

	if (edit.reset != 0) {
		if (iShowOverrides)
			ioFields &= ~edit.reset;
		else
			ioValues.copyFields(defaultMaterial(), edit.reset);
	}
	return edit.changed;
}

void renderProps(MeshRenderer& ioComponent) {
	const auto& mesh = ioComponent.mesh;
	auto preview = ioComponent.texture;
	if (!preview && mesh)
		preview = mesh->getBaseColorTexture();
	if (assetPathRow("Mesh", ioComponent.meshPath.generic_string(), "drop a .gltf, .glb or .obj", "Open the mesh file.",
					 preview))
		ioComponent.setMeshPath({});
	if (std::filesystem::path dropped; widgets::assetDropTarget(widgets::AssetKind::Mesh, dropped))
		ioComponent.setMeshPath(dropped);
	prop::ColorEdit4("Color", ioComponent.color.data());
	fieldTooltip("Multiplies the base colour of the mesh material.");
	widgets::textureField("Texture", ioComponent.texture, {100.f, 100.f},
						  mesh ? mesh->getBaseColorTexture() : shared<renderer::gpu::Texture2D>{});
	fieldTooltip("Replaces the base-colour texture of the mesh material; empty keeps the material's (shown faded).");
	prop::Checkbox("Transparent", &ioComponent.transparent);
	fieldTooltip("Draw with alpha blending (the colour alpha), after the opaque meshes and sorted back-to-front.");
	renderMaterialSlots(ioComponent);
	if (mesh) {
		const auto& geometry = mesh->getGeometry();
		ImGui::Text("Vertices: %zu, triangles: %zu", geometry.vertices.size(), geometry.indices.size() / 3);
	} else if (!ioComponent.meshPath.empty()) {
		ImGui::TextDisabled("(loaded on the next frame, or the file cannot be read: see the log)");
	} else {
		widgets::notice("No mesh: drop a .gltf, .glb or .obj file on the field.");
	}
}

void renderProps(Environment& ioComponent) {
	const Environment defaults;
	if (assetPathRow("HDRI", ioComponent.hdri.generic_string(), "drop a .hdr", "Open the image.", nullptr, false))
		ioComponent.hdri.clear();
	if (std::filesystem::path dropped; extensionDropTarget({".hdr"}, dropped))
		ioComponent.hdri = dropped;
	fieldTooltip("Equirectangular HDR image lighting the 3D layers; empty lights them with the ambient colour.");
	resetFloat("Luminance (cd/m2)", ioComponent.intensity, defaults.intensity, 10.f, 0.f, 1.e6f, "%.1f",
			   ImGuiSliderFlags_Logarithmic);
	fieldTooltip("Luminance of the sky: a pixel value of 1 of the image, or a white ambient, shines this bright. Clear "
				 "day 10 000, overcast 2 000, dusk 100, night 0.01; 0 leaves only the lights.");
	if (ioComponent.hdri.empty()) {
		resetColor("Ambient", ioComponent.ambient, defaults.ambient);
		fieldTooltip("Colour of the constant sky lighting the scene without an image.");
	}
	resetDegrees("Rotation", ioComponent.rotation, defaults.rotation, -360.f, 360.f);
	fieldTooltip("Rotation of the image about the vertical axis, in degrees.");
	resetCheckbox("Show Sky", ioComponent.showSky, defaults.showSky);
	fieldTooltip("Draw the image behind the scene as its sky.");
	if (!ioComponent.showSky)
		return;
	resetCheckbox("Filter Sky", ioComponent.filterSky, defaults.filterSky);
	fieldTooltip("Draw the image of the sky filtered: a star of a few texels stays round and does not step from pixel "
				 "to pixel as the camera turns.");
	resetFloat("Sun Disc", ioComponent.sunDisc, defaults.sunDisc, 0.01f, 0.f, 180.f, "%.2f deg");
	fieldTooltip("Angular diameter of a sun disc drawn at the resolution of the screen toward the sun of the scene (of "
				 "the first planet with an atmosphere, else the brightest directional light). 0 draws none; a "
				 "Procedural Sky draws its own.");
	resetFloat("Stars", ioComponent.stars, defaults.stars, 0.01f, 0.f, 100.f);
	fieldTooltip("Brightness of stars drawn at the resolution of the screen in every direction, as a share of the "
				 "luminance. 0 draws none; a Procedural Sky draws its own.");
}

void renderProps(Light& ioComponent) {
	const Light defaults;
	resetCheckbox("Enabled", ioComponent.enabled, defaults.enabled);
	fieldTooltip("A light switched off keeps its settings and stops shining.");
	const auto previousType = ioComponent.type;
	resettable("Type", ioComponent.type, defaults.type, drawEnum<Light::Type>);
	fieldTooltip("Directional: parallel rays like the sun. Point: radiates from its position. Spot: a point light "
				 "restricted to a cone. Rectangle and Disc: a panel emitting from its -Z face, soft highlights and "
				 "shadows. Sphere: a bulb of a given radius. It shines along -Z of the entity.");
	const bool directional = ioComponent.type == Light::Type::Directional;
	const float defaultIntensity = directional ? g_defaultSunIlluminance : g_defaultBulbPower;
	// Switching between lux and lumens keeps a default value a default value of the new unit.
	if (previousType != ioComponent.type &&
		std::equal_to<float>{}(ioComponent.intensity,
							   previousType == Light::Type::Directional ? g_defaultSunIlluminance : g_defaultBulbPower))
		ioComponent.intensity = defaultIntensity;
	resetColor("Color", ioComponent.color, defaults.color);
	fieldTooltip("Colour of the light, as authored (sRGB): candle and fire about [1, 0.55, 0.25], tungsten bulb "
				 "[1, 0.8, 0.6], noon sun white, overcast sky [0.85, 0.9, 1].");
	if (directional) {
		resetFloat("Illuminance (lx)", ioComponent.intensity, defaultIntensity, 100.f, 0.f, 200000.f, "%.1f",
				   ImGuiSliderFlags_Logarithmic);
		fieldTooltip("Light received by a surface facing it: noon sun 100 000 lx, overcast 10 000, sunrise 400, full "
					 "moon 0.25.");
	} else {
		resetFloat("Power (lm)", ioComponent.intensity, defaultIntensity, 1.f, 0.f, 1.e6f, "%.1f",
				   ImGuiSliderFlags_Logarithmic);
		fieldTooltip("Luminous power: candle 12 lm, 60 W bulb 800, fireplace 2 000, street lamp 10 000. It falls off "
					 "with the square of the distance.");
		resetFloat("Range", ioComponent.range, defaults.range, 0.1f, 0.01f, 100000.0f);
		fieldTooltip("Distance where the light is cut off smoothly, in world units (metres).");
	}
	renderLightShape(ioComponent, defaults);
	if (directional) {
		resettable("Angular Radius", ioComponent.angularRadius, defaults.angularRadius,
				   [](const char* iId, float& ioField) -> bool {
					   const float maxDegrees = math::degrees(g_maxAngularRadius);
					   float degrees = math::degrees(ioField);
					   if (!prop::DragFloat(iId, &degrees, 0.01f, 0.f, maxDegrees, "%.2f deg"))
						   return false;
					   ioField = math::radians(std::clamp(degrees, 0.f, maxDegrees));
					   return true;
				   });
		fieldTooltip("Apparent radius of the light, in degrees: the sun about 0.27. Softens the shadows with the "
					 "distance to their caster and widens the highlight; 0 for hard shadows.");
	}
	resetFloat("Lens Flare", ioComponent.flare, defaults.flare, 0.01f, 0.f, 1000.f);
	fieldTooltip("Strength of the lens flare of the light for a camera with lens flares (post process); 0 never "
				 "flares. A point light flares with the illuminance it gives at the camera.");
	resetCheckbox("Cast Shadows", ioComponent.castShadows, defaults.castShadows);
	fieldTooltip(directional ? "The first shadow-casting directional light of the scene shadows the 3D layers."
							 : "Point, spot and area lights nearest to the camera cast shadows, within a budget per "
							   "frame (4 spots and 4 cubes on OpenGL, 16 of each on Vulkan); the others light without "
							   "shadow. An area light casts through a cube, softened by its size.");
	if (!ioComponent.castShadows)
		return;
	if (directional) {
		resetFloat("Shadow Distance", ioComponent.shadowDistance, defaults.shadowDistance, 0.5f, 1.0f, 100000.0f);
		fieldTooltip("Distance from the camera the shadows cover, in world units.");
		resettable("Cascades", ioComponent.cascadeCount, defaults.cascadeCount,
				   [](const char* iId, uint32_t& ioField) -> bool {
					   int cascades = static_cast<int>(ioField);
					   if (!prop::DragInt(iId, &cascades, 0.1f, 1, 4))
						   return false;
					   ioField = static_cast<uint32_t>(std::clamp(cascades, 1, 4));
					   return true;
				   });
		fieldTooltip("Number of shadow cascades, from 1 to 4: more give sharper shadows near the camera.");
		bool custom = !ioComponent.cascadeSplits.empty();
		if (prop::Checkbox("Custom Splits", &custom)) {
			ioComponent.cascadeSplits.clear();
			if (custom)
				for (uint32_t index = 1; index <= ioComponent.cascadeCount; ++index)
					ioComponent.cascadeSplits.push_back(ioComponent.shadowDistance * static_cast<float>(index) /
														static_cast<float>(ioComponent.cascadeCount));
		}
		fieldTooltip("Give the end distance of each cascade by hand (a large scene: 20, 200, 2000) instead of the "
					 "automatic distribution.");
		float previous = 0.f;
		for (size_t index = 0; index < ioComponent.cascadeSplits.size() && index < ioComponent.cascadeCount; ++index) {
			auto& split = ioComponent.cascadeSplits[index];
			prop::DragFloat(std::format("Split {}", index + 1).c_str(), &split, 0.5f, previous + 0.01f, 1000000.0f,
							"%.2f");
			previous = split;
			fieldTooltip("Distance from the camera where this cascade ends, in world units; increasing.");
		}
		resetFloat("Split Blend", ioComponent.cascadeSplitBlend, defaults.cascadeSplitBlend, 0.01f, 0.0f, 1.0f);
		fieldTooltip("Distribution of the cascades without a custom split: 0 even, 1 logarithmic (finer near the "
					 "camera).");
	}
	resettable("Resolution", ioComponent.shadowResolution, defaults.shadowResolution,
			   [](const char* iId, uint32_t& ioField) -> bool {
				   bool changed = false;
				   if (prop::BeginCombo(iId, std::to_string(ioField).c_str())) {
					   for (const uint32_t resolution: {512u, 1024u, 2048u, 4096u}) {
						   const bool isSelected = ioField == resolution;
						   if (ImGui::Selectable(std::to_string(resolution).c_str(), isSelected)) {
							   ioField = resolution;
							   changed = true;
						   }
						   if (isSelected)
							   ImGui::SetItemDefaultFocus();
					   }
					   ImGui::EndCombo();
				   }
				   return changed;
			   });
	fieldTooltip(directional ? "Size of each cascade's shadow map, in texels."
							 : "Size of the shadow map (spot) or of each face of the shadow cube (point and area "
							   "lights), in texels.");
	resetFloat("Bias", ioComponent.shadowBias, defaults.shadowBias, 0.05f, 0.0f, 20.0f);
	fieldTooltip("Depth bias against self-shadowing, in shadow-map texels along the surface normal.");
}

void renderProps(Star& ioComponent) {
	const Star defaults;
	resetDouble("Reference Distance", ioComponent.referenceDistance, defaults.referenceDistance, 0.0, 1e18, "%.4g m");
	fieldTooltip("Distance where a receiver gets the intensity of the light of the entity; it falls with the square of "
				 "the distance beyond. 0 lights every receiver alike.");
	resetDouble("Radius", ioComponent.radius, defaults.radius, 0.0, 1e14, "%.4g m");
	fieldTooltip("Radius of the star: its apparent size seen from each receiver softens shadows and eclipses.");
	resetFloat("Temperature", ioComponent.temperature, defaults.temperature, 10.f, 0.f, 40000.f, "%.0f K");
	fieldTooltip("Surface temperature giving the colour of the light (a black body: red below 4000 K, blue above "
				 "10000 K); 0 keeps the colour of the light.");
	if (ioComponent.temperature > 0.f) {
		math::vec3 color = Star::colorOfTemperature(ioComponent.temperature);
		prop::ColorEdit3("Colour", color.data(), ImGuiColorEditFlags_NoInputs | ImGuiColorEditFlags_NoPicker);
		fieldTooltip("Colour of the black body at this temperature.");
	}
}

void renderProps(Decal& ioComponent) {
	const Decal defaults;
	prop::Checkbox("Enabled", &ioComponent.enabled);
	fieldTooltip("Draw the decal; its box is the transform of the entity, the image goes along its -Z axis.");
	widgets::textureField("Texture", ioComponent.texture);
	fieldTooltip("Image projected onto the scene; none draws the tint alone.");
	prop::ColorEdit4("Tint", ioComponent.tint.data());
	fieldTooltip("Colour multiplying the image; its alpha scales the whole decal.");
	resetFloat("Depth Fade", ioComponent.depthFade, defaults.depthFade, 0.01f, 0.f, 1.f);
	fieldTooltip("Fraction of the box depth the decal fades over towards its front and back faces: 0 is a hard edge.");
	resetFloat("Angle Fade", ioComponent.angleFade, defaults.angleFade, 0.01f, 0.f, 1.f);
	fieldTooltip("Fades the decal on surfaces turned away from its axis: 0 paints them, 1 fades them out at a right "
				 "angle.");
}

void renderProps(AssemblyDrawing& ioComponent) {
	const AssemblyDrawing defaults;
	prop::Checkbox("Merge Static Parts", &ioComponent.merge);
	fieldTooltip("Draw the parts of this subtree that do not move relative to it as one mesh per material, built again "
				 "when a part changes; a part with a body of its own, an animator or one that moves stays separate.");
	prop::Checkbox("Impostor When Far", &ioComponent.impostor);
	fieldTooltip("Draw the merged assembly as a card captured from a few directions once it is smaller on screen than "
				 "the impostor size of the graphics quality; identical assemblies share their cards and one draw.");
	resetFloat("Flexibility", ioComponent.flexibility, defaults.flexibility, 0.01f, 0.f, 10000.f, "%.3f deg/kN m");
	fieldTooltip("Bend the drawing in Play under the loads through the links: degrees a link one metre thick turns "
				 "under a torque of 1 kN m; twice as thick is eight times stiffer. 0 draws it rigid. The physics, the "
				 "colliders and the transforms stay straight.");
	if (ioComponent.flexibility <= 0.f)
		return;
	resetFloat("Maximum Bend", ioComponent.maxBend, defaults.maxBend, 0.1f, 0.f, 90.f, "%.1f deg");
	fieldTooltip("Most a part turns from the root, however long the chain and strong the load.");
}

void renderProps(Volume& ioComponent) {
	const Volume defaults;
	auto& look = ioComponent.look;
	prop::Checkbox("Enabled", &ioComponent.enabled);
	fieldTooltip("Draw the volume; its shape is the unit cube or sphere of the entity, scaled by its transform.");
	resettable("Shape", look.shape, defaults.look.shape, drawEnum<renderer::VolumeShape>);
	fieldTooltip("Box: the unit cube of the entity; Sphere: the sphere of diameter one.");
	resettable("Source", look.source, defaults.look.source, drawEnum<renderer::VolumeSource>);
	fieldTooltip("Noise: a fractal noise drifting with the wind; Texture: a 3D texture as slices side by side; Grid: "
				 "smoke written at run time by emitters and scripts.");
	resetFloat("Density", look.density, defaults.look.density, 0.01f, 0.f, 100.f);
	fieldTooltip("Factor of the density.");
	resetFloat("Extinction", look.extinction, defaults.look.extinction, 0.01f, 0.f, 1000.f, "%.3f /m");
	fieldTooltip("How fast the medium hides what is behind it, per world unit, at density 1.");
	resetColor("Albedo", look.albedo, defaults.look.albedo);
	fieldTooltip("Share of the light scattered (the rest is absorbed): white for clouds, darker for smoke.");
	resetFloat("Anisotropy", look.anisotropy, defaults.look.anisotropy, 0.01f, -0.9f, 0.9f);
	fieldTooltip("Phase function: above 0 the light goes on forward (a bright rim towards the sun), below 0 back.");
	resetFloat("Edge Fade", look.edgeFade, defaults.look.edgeFade, 0.01f, 0.f, 1.f);
	fieldTooltip("Share of the size the density fades over towards the surface of the shape.");
	switch (look.source) {
		case renderer::VolumeSource::Noise:
			resetFloat("Noise Scale", look.noiseScale, defaults.look.noiseScale, 0.05f, 0.001f, 1.e6f, "%.2f m");
			fieldTooltip("Size of the features of the noise, in world units.");
			resetFloat("Coverage", look.coverage, defaults.look.coverage, 0.01f, 0.f, 1.f);
			fieldTooltip("Share of the volume the noise fills.");
			break;
		case renderer::VolumeSource::Texture:
			widgets::textureField("Texture", ioComponent.texture);
			fieldTooltip("3D texture of the density in its red channel, its slices side by side row by row.");
			resetUint("Slices", look.textureSlices, defaults.look.textureSlices, 0.1f, 1, 4096);
			fieldTooltip("Number of slices of the texture, along the Z axis of the shape.");
			break;
		case renderer::VolumeSource::Grid:
			resetUint("Grid Resolution", ioComponent.gridResolution, defaults.gridResolution, 0.1f, 2,
					  renderer::g_maxVolumeGridResolution);
			fieldTooltip("Cells of the smoke grid along each axis.");
			resetFloat("Dissipation", ioComponent.dissipation, defaults.dissipation, 0.5f, 0.f, 3600.f, "%.1f s");
			fieldTooltip("Seconds for the smoke to fade by half; 0 keeps it.");
			break;
	}
	resetFloat("Wind Drift", ioComponent.windDrift, defaults.windDrift, 0.01f, 0.f, 10.f);
	fieldTooltip("Share of the wind of an Atmosphere the noise and the smoke drift with; 0 holds them still.");
	prop::Checkbox("Cast Shadows", &ioComponent.castShadows);
	fieldTooltip("Darken the sun on the meshes and the terrain under the volume.");
}

void renderProps(RenderTarget& ioComponent) {
	const RenderTarget defaults;
	prop::Checkbox("Enabled", &ioComponent.enabled);
	fieldTooltip("Draw the image; off keeps the last one.");
	resettable("Update", ioComponent.update, defaults.update, drawEnum<RenderTarget::Update>);
	fieldTooltip("Every frame, or on request only for a still picture: redrawn for a few frames after a request "
				 "(a resize, or the refresh_render_target script call), then kept.");
	prop::InputText("Target Name", &ioComponent.targetName);
	fieldTooltip("Name a HUD UI Image gives in its Render Target field to show this image.");
	std::array size{static_cast<int>(ioComponent.size.x()), static_cast<int>(ioComponent.size.y())};
	if (prop::row("Size", [&](const char* iId) -> bool { return ImGui::DragInt2(iId, size.data(), 1.f, 1, 4096); }))
		ioComponent.size = {static_cast<uint32_t>(std::clamp(size[0], 1, 4096)),
							static_cast<uint32_t>(std::clamp(size[1], 1, 4096))};
	fieldTooltip("Size of the image, in pixels. The camera of the entity draws into it: give it the same aspect.");
	prop::ColorEdit4("Clear Color", &ioComponent.clearColor.x());
	fieldTooltip("Colour of the image where nothing is drawn.");
	static const renderer::RenderStack noStack;
	const auto& stack =
			app::Application::instanced() ? app::Application::get().getRenderer().getRenderStack() : noStack;
	for (const auto& layer: stack.getLayers()) {
		const std::string& name = layer->getName();
		bool own = ioComponent.ownsLayer(name);
		if (prop::Checkbox(std::format("Isolate {}", name).c_str(), &own)) {
			if (own)
				ioComponent.isolatedLayers.push_back(name);
			else
				std::erase(ioComponent.isolatedLayers, name);
		}
		fieldTooltip("Isolated view: the image draws only the isolated layers, and the main view leaves them out. "
					 "The post-processing is the one of the entity's Camera.");
	}
	for (const auto& layer: stack.getLayers()) {
		const std::string& name = layer->getName();
		bool drawn = std::ranges::find(ioComponent.hiddenLayers, name) == ioComponent.hiddenLayers.end();
		if (prop::Checkbox(std::format("Draw {}", name).c_str(), &drawn)) {
			if (drawn)
				std::erase(ioComponent.hiddenLayers, name);
			else
				ioComponent.hiddenLayers.push_back(name);
		}
		fieldTooltip(
				"Whether the image shows this layer of the renderer stack (leave out the markers over the world).");
	}
}

void renderProps(ProceduralSky& ioComponent) {
	prop::Checkbox("Enabled", &ioComponent.enabled);
	fieldTooltip("Compute the sky from the sun; off goes back to the image or the ambient of the Environment.");
	prop::DragFloat3("Sun Direction", &ioComponent.sunDirection.x(), 0.01f, -1.f, 1.f, "%.3f");
	fieldTooltip("Direction towards the sun. A Day Night Cycle on the entity writes it from its time of day.");
	prop::DragFloat("Turbidity", &ioComponent.turbidity, 0.05f, 1.7f, 10.f, "%.2f");
	fieldTooltip("Haze of the air: 2 is a very clear sky, 10 a hazy one with a white horizon.");
	prop::ColorEdit3("Ground Color", &ioComponent.groundColor.x());
	fieldTooltip("Colour of the ground below the horizon, lit by the sky.");
	prop::ColorEdit3("Night Color", &ioComponent.nightColor.x());
	fieldTooltip("Colour of the night sky.");
	prop::DragFloat("Night Brightness", &ioComponent.nightBrightness, 0.001f, 0.f, 1.f, "%.4f");
	fieldTooltip("Brightness of the night sky against the zenith at noon (1): the light of the night.");
	prop::DragFloat("Stars", &ioComponent.stars, 0.01f, 0.f, 10.f, "%.2f");
	fieldTooltip("Brightness of the stars, 0 for none.");
	prop::DragFloat("Disc Size", &ioComponent.discSize, 0.05f, 0.f, 20.f, "%.2f");
	fieldTooltip("Angular diameter of the sun and moon discs, in degrees; 0 for none.");
	int resolution = static_cast<int>(ioComponent.resolution);
	if (prop::DragInt("Resolution", &resolution, 4.f, 64, 1024))
		ioComponent.resolution = static_cast<uint32_t>(std::clamp(resolution, 64, 1024));
	fieldTooltip("Width of the sky image in pixels, its height half of it. Sharper stars, a longer redraw.");
}

void renderProps(ReflectionProbe& ioComponent) {
	const ReflectionProbe defaults;
	resettable("Shape", ioComponent.shape, defaults.shape, drawEnum<ReflectionProbe::Shape>);
	fieldTooltip("Volume where the probe replaces the reflections of the environment, centred on the entity and "
				 "aligned on the world axes.");
	if (ioComponent.shape == ReflectionProbe::Shape::Box) {
		resettable("Extents", ioComponent.extents, defaults.extents, [](const char* iId, math::vec3& ioField) -> bool {
			if (!prop::DragFloat3(iId, &ioField.x(), 0.01f, 0.01f, 10000.f))
				return false;
			ioField = {std::max(ioField.x(), 0.01f), std::max(ioField.y(), 0.01f), std::max(ioField.z(), 0.01f)};
			return true;
		});
		fieldTooltip("Half size of the box along X, Y and Z, in world units: fit it to the walls of a room.");
	} else {
		resetFloat("Radius", ioComponent.radius, defaults.radius, 0.01f, 0.01f, 10000.f);
		fieldTooltip("Radius of the sphere of influence, in world units.");
	}
	resetFloat("Blend Distance", ioComponent.blendDistance, defaults.blendDistance, 0.01f, 0.f, 1000.f);
	fieldTooltip("Distance inside the volume over which the probe fades in from its border, blending with its "
				 "neighbour or the environment.");
	resetCheckbox("Parallax", ioComponent.parallax, defaults.parallax);
	fieldTooltip("Project the reflections on the volume, so a room reflects its walls at the right place; off sees "
				 "them as if infinitely far.");
	resetFloat("Intensity", ioComponent.intensity, defaults.intensity, 0.01f, 0.f, 100.f);
	fieldTooltip("Scale of the captured reflections.");
	resettable("Resolution", ioComponent.resolution, defaults.resolution,
			   [](const char* iId, uint32_t& ioField) -> bool {
				   constexpr std::array<const char*, 6> sizes{"16", "32", "64", "128", "256", "512"};
				   int current = std::clamp(std::countr_zero(ioField) - 4, 0, 5);
				   if (!prop::Combo(iId, &current, std::span<const char* const>{sizes}))
					   return false;
				   ioField = 16u << static_cast<uint32_t>(current);
				   return true;
			   });
	fieldTooltip("Size of each face of the captured cube, in texels: sharper mirror reflections, a longer capture.");
	resetCheckbox("Realtime", ioComponent.realtime, defaults.realtime);
	fieldTooltip("Capture the probe again while the scene runs, the realtime probes in turn, one per frame; off "
				 "captures it once, when it moves or is baked.");
	prop::row("Capture", [&](const char* /*iId*/) -> bool {
		if (!ImGui::Button("Bake", {-FLT_MIN, 0.f}))
			return false;
		++ioComponent.captureRequest;
		return true;
	});
	fieldTooltip("Capture the probe again, after the geometry or the lighting around it changed.");
}

void renderProps(Planet& ioComponent) {
	const Planet defaults;
	if (assetPathRow("Height Graph", ioComponent.graph, "drop a .owlpcg", "Edit the graph."))
		ioComponent.graph.clear();
	if (std::filesystem::path dropped; widgets::assetDropTarget(widgets::AssetKind::Any, dropped)) {
		if (dropped.extension() == ".owlpcg")
			ioComponent.graph = dropped.generic_string();
	}
	fieldTooltip("A PCG graph whose Write Heights node gives the relief; without one the detail noise alone shapes "
				 "the ground.");
	resettable("Seed", ioComponent.seed, defaults.seed, [](const char* iId, uint64_t& ioField) -> bool {
		return prop::row(iId, [&](const char* iRowId) -> bool {
			return ImGui::InputScalar(iRowId, ImGuiDataType_U64, &ioField);
		});
	});
	fieldTooltip("Seed of the graph and of the detail noise: the same seed gives the same planet.");
	resetUint("Height Resolution", ioComponent.heightResolution, defaults.heightResolution, 1.f,
			  Planet::minHeightResolution, Planet::maxHeightResolution);
	fieldTooltip("Side of the square the graph is evaluated on, in cells.");
	resetUint("Reference Resolution", ioComponent.referenceResolution, defaults.referenceResolution, 1.f, 0,
			  Planet::maxHeightResolution);
	fieldTooltip(
			"Side the sizes in cells of the graph are read against: another height resolution then keeps the relief "
			"where it is, a finer one only adds detail. 0 reads them in cells of the map itself.");
	resetCheckbox("Distinct Sides", ioComponent.distinctSides, defaults.distinctSides);
	fieldTooltip(
			"Give each of the six sides of the planet a relief of its own: continents that differ all round, for six "
			"times the memory of the height map. Off, the same relief repeats round the planet as in a mirror.");
	resetCheckbox("Eclipses", ioComponent.eclipses, defaults.eclipses);
	fieldTooltip("The planet hides the sun from the camera: the directional lights and the sunlight of the atmospheres "
				 "dim by the share of the sun disc it covers (its night side, the shadow it casts on a moon).");
	auto sun = static_cast<uint64_t>(ioComponent.sun);
	prop::row("Sun", [&](const char*) -> bool {
		if (scriptEntityPicker(sun, ImGui::GetContentRegionAvail().x)) {
			ioComponent.sun = core::UUID{sun};
			return true;
		}
		return false;
	});
	fieldTooltip("Directional light lighting the atmosphere, the clouds and the sea glint of this planet; none takes "
				 "the brightest directional light of the scene.");
	auto& settings = ioComponent.settings;
	if (ImGui::TreeNodeEx("Shape", ImGuiTreeNodeFlags_SpanAvailWidth | ImGuiTreeNodeFlags_DefaultOpen)) {
		renderPlanetShape(settings);
		renderPlanetBaseShape(settings.shape);
		ImGui::TreePop();
	}
	if (ImGui::TreeNodeEx("Detail and Distance", ImGuiTreeNodeFlags_SpanAvailWidth)) {
		renderPlanetLod(settings);
		ImGui::TreePop();
	}
	if (ImGui::TreeNodeEx("Colours and Atmosphere", ImGuiTreeNodeFlags_SpanAvailWidth)) {
		renderPlanetLook(settings);
		ImGui::TreePop();
	}
	if (ImGui::TreeNodeEx("Sea and Liquids", ImGuiTreeNodeFlags_SpanAvailWidth)) {
		renderPlanetLiquids(settings);
		ImGui::TreePop();
	}
	if (ImGui::TreeNodeEx("Clouds and Rings", ImGuiTreeNodeFlags_SpanAvailWidth)) {
		renderPlanetShells(settings);
		ImGui::TreePop();
	}
	if (ImGui::TreeNodeEx("Landforms", ImGuiTreeNodeFlags_SpanAvailWidth)) {
		renderPlanetLandforms(settings);
		ImGui::TreePop();
	}
	if (ImGui::TreeNodeEx("Stamps", ImGuiTreeNodeFlags_SpanAvailWidth)) {
		renderPlanetStamps(settings);
		ImGui::TreePop();
	}
	if (ImGui::TreeNodeEx("Surface Objects", ImGuiTreeNodeFlags_SpanAvailWidth)) {
		renderPlanetScatter(settings);
		ImGui::TreePop();
	}
	if (ImGui::TreeNodeEx("Terrain Layers", ImGuiTreeNodeFlags_SpanAvailWidth)) {
		renderPlanetLayers(settings);
		ImGui::TreePop();
	}
	if (ImGui::TreeNodeEx("Collision", ImGuiTreeNodeFlags_SpanAvailWidth)) {
		renderPlanetCollision(ioComponent.collision);
		ImGui::TreePop();
	}
	if (const auto& terrain = ioComponent.m_runtime.terrain; terrain) {
		const auto& stats = terrain->getStats();
		ImGui::TextDisabled("%u chunks drawn of %u selected, %u building, %u kept", stats.drawn, stats.selected,
							stats.pending, stats.cached);
	} else {
		ImGui::TextDisabled("Drawn by a RendererPlanet layer of the renderer stack.");
	}
}

void renderProps(PlanetRiver& ioComponent) {
	const PlanetRiver defaults;
	resetFloat("Width", ioComponent.width, defaults.width, 0.1f, 0.f, 1e7f, "%.1f m");
	fieldTooltip("Width of the bed along the spline of the entity.");
	resetFloat("Depth", ioComponent.depth, defaults.depth, 0.05f, 0.f, 1e7f, "%.2f m");
	fieldTooltip("Depth of the bed below the ground.");
	resetFloat("Falloff", ioComponent.falloff, defaults.falloff, 0.1f, 0.f, 1e7f, "%.1f m");
	fieldTooltip("Distance over which the banks rise from the bed back to the ground.");
	resetFloat("Fill", ioComponent.fill, defaults.fill, 0.005f, 0.f, 1.f);
	fieldTooltip("Share of the depth the liquid fills.");
	resettable("Liquid", ioComponent.liquid, defaults.liquid,
			   [](const char* iId, std::string& ioField) -> bool { return prop::InputText(iId, &ioField); });
	fieldTooltip("Name of a liquid of the planet filling the bed (water, lava...); empty for a dry canyon.");
	resetCheckbox("Lake", ioComponent.lake, defaults.lake);
	fieldTooltip("A level surface held by its banks instead of a bed following the ground: one spline point gives a "
				 "round lake, more a long or a branching one.");
	resetFloat("Shore Noise", ioComponent.shoreNoise, defaults.shoreNoise, 0.1f, 0.f, 1e7f, "%.1f m");
	fieldTooltip("How far the shore wanders from the path; 0 keeps the width even.");
	ImGui::TextDisabled("Carves the planet this entity is a child of, along its Spline.");
}

void renderProps(DebrisField& ioComponent) {
	const DebrisField defaults;
	if (assetPathRow("Mesh", ioComponent.mesh, "drop a mesh", "The mesh laid in the volume."))
		ioComponent.mesh.clear();
	if (std::filesystem::path dropped; widgets::assetDropTarget(widgets::AssetKind::Any, dropped)) {
		if (const auto extension = dropped.extension();
			extension == ".glb" || extension == ".gltf" || extension == ".obj")
			ioComponent.mesh = dropped.generic_string();
	}
	enumCombo("Shape", ioComponent.shape);
	fieldTooltip("Ring: between two radii from the Y axis of the entity, across its XZ plane. Box: a box centred on "
				 "the entity. Sphere: a ball, hollow inside the inner radius.");
	if (ioComponent.shape == DebrisField::Shape::Box) {
		drawVec3Control("Size", ioComponent.size, defaults.size.x());
		fieldTooltip("Size of the box, in metres.");
	} else {
		resetDouble("Inner Radius", ioComponent.innerRadius, defaults.innerRadius, 0.0, 1e13, "%.0f m");
		resetDouble("Outer Radius", ioComponent.outerRadius, defaults.outerRadius, 1.0, 1e13, "%.0f m");
		fieldTooltip("Radii of the ring from its axis, or of the ball and its hollow.");
	}
	if (ioComponent.shape == DebrisField::Shape::Ring) {
		resetFloat("Thickness", ioComponent.thickness, defaults.thickness, 1.f, 0.01f, 1e9f, "%.0f m");
		fieldTooltip("Thickness of the ring across its plane.");
		std::optional<size_t> removed;
		for (size_t index = 0; index < ioComponent.profile.size(); ++index) {
			ImGui::PushID(static_cast<int>(index));
			resetFloat(std::format("Profile {}", index + 1).c_str(), ioComponent.profile[index], 1.f, 0.01f, 0.f,
					   100.f);
			ImGui::SameLine();
			if (ImGui::SmallButton("x"))
				removed = index;
			ImGui::PopID();
		}
		if (removed.has_value())
			ioComponent.profile.erase(ioComponent.profile.begin() + static_cast<std::ptrdiff_t>(*removed));
		ImGui::BeginDisabled(ioComponent.profile.size() >= g_debrisMaxProfile);
		if (ImGui::Button("Add Profile Point"))
			ioComponent.profile.push_back(1.f);
		ImGui::EndDisabled();
		fieldTooltip("Density of the ring from its inner to its outer edge, the points evenly spaced and multiplying "
					 "the density; none for an even ring.");
		resetCheckbox("Orbit", ioComponent.orbit, defaults.orbit);
		fieldTooltip("The objects circle the axis at the Kepler speed of their radius, on the rails clock.");
		ImGui::BeginDisabled(!ioComponent.orbit);
		resetDouble("Gravitational Parameter", ioComponent.gravitationalParameter, defaults.gravitationalParameter, 0.0,
					1e25, "%.3g m3/s2");
		fieldTooltip("Of the body the ring circles; 0 takes the one of a Gravity Source of this entity or its parent.");
		resetCheckbox("Own Clock", ioComponent.ownClock, defaults.ownClock);
		fieldTooltip("The orbit runs on the Time below instead of the rails clock: a script writes it on each tick "
					 "(entity.set_field), the rows drawn between the values of the last two ticks.");
		ImGui::BeginDisabled(!ioComponent.ownClock);
		resetDouble("Time", ioComponent.time, defaults.time, -1e15, 1e15, "%.3f s");
		fieldTooltip("Time of the orbit clock, in seconds.");
		ImGui::EndDisabled();
		ImGui::EndDisabled();
		resetDouble("Wake Length", ioComponent.wakeLength, defaults.wakeLength, 0.0, 1e12, "%.0f m");
		fieldTooltip(
				"Distance between two wakes, across them: the objects clump in tilted stripes; 0 for an even ring.");
		ImGui::BeginDisabled(ioComponent.wakeLength <= 0.0);
		resetFloat("Wake Tilt", ioComponent.wakeTilt, defaults.wakeTilt, 0.1f, -89.f, 89.f, "%.1f deg");
		fieldTooltip("Angle of the wakes to the direction of the orbit.");
		resetFloat("Wake Contrast", ioComponent.wakeContrast, defaults.wakeContrast, 0.01f, 0.f, 1.f);
		fieldTooltip("Share of the density the wakes gather: 0 even, 1 empty between them.");
		ImGui::EndDisabled();
		auto lifter = static_cast<uint64_t>(ioComponent.liftEntity);
		prop::row("Lift Entity", [&](const char*) -> bool {
			if (scriptEntityPicker(lifter, ImGui::GetContentRegionAvail().x)) {
				ioComponent.liftEntity = core::UUID{lifter};
				return true;
			}
			return false;
		});
		fieldTooltip("A moon about which the ring is lifted out of its plane, the lift following it; none for a flat "
					 "ring.");
		ImGui::BeginDisabled(ioComponent.liftEntity == core::UUID{0});
		resetFloat("Lift Height", ioComponent.liftHeight, defaults.liftHeight, 1.f, -1e9f, 1e9f, "%.0f m");
		fieldTooltip("Height of the lift by the moon (negative lowers).");
		resetFloat("Lift Width", ioComponent.liftWidth, defaults.liftWidth, 1.f, 1.f, 1e12f, "%.0f m");
		fieldTooltip("Distance across the ring from the radius of the moon at which the lift falls to about a third.");
		resetFloat("Lift Length", ioComponent.liftLength, defaults.liftLength, 1.f, 1.f, 1e12f, "%.0f m");
		fieldTooltip("Distance along the orbit from the moon at which the lift falls to about a third.");
		ImGui::EndDisabled();
	}
	resetFloat("Density", ioComponent.density, defaults.density, 1e-7f, 0.f, 10.f, "%.7f /m3");
	fieldTooltip("Objects per cubic metre.");
	resetFloat("Cell Size", ioComponent.cellSize, defaults.cellSize, 1.f, 1.f, 1e7f, "%.0f m");
	fieldTooltip("Side of the cells the objects are placed in: each cell is filled from the seed alone.");
	resetFloat("Distance", ioComponent.distance, defaults.distance, 1.f, 1.f, 1e8f, "%.0f m");
	fieldTooltip("Distance from the eye within which the objects are placed and drawn.");
	resetFloat("Min Scale", ioComponent.minScale, defaults.minScale, 0.01f, 0.001f, 1e6f);
	resetFloat("Max Scale", ioComponent.maxScale, defaults.maxScale, 0.01f, 0.001f, 1e6f);
	resetFloat("Size Exponent", ioComponent.sizeExponent, defaults.sizeExponent, 0.01f, -10.f, 10.f);
	fieldTooltip("The scales follow a power law between the two: 0 even, higher for more small objects.");
	resettable("Seed", ioComponent.seed, defaults.seed, [](const char* iId, uint64_t& ioField) -> bool {
		return prop::row(iId, [&](const char* iRowId) -> bool {
			return ImGui::InputScalar(iRowId, ImGuiDataType_U64, &ioField);
		});
	});
	fieldTooltip("Seed of the placement: the same seed lays the objects at the same places.");
}

void renderProps(StreamingSource& ioComponent) {
	const StreamingSource defaults;
	resetCheckbox("Enabled", ioComponent.enabled, defaults.enabled);
	fieldTooltip("Stream the world partition cells around this entity; a scene without an enabled source streams "
				 "around its primary camera.");
	resetFloat("Radius Scale", ioComponent.radiusScale, defaults.radiusScale, 0.01f, StreamingSource::minRadiusScale,
			   StreamingSource::maxRadiusScale);
	fieldTooltip("Factor on the load and unload radii of the scene (World Partition, Scene Settings) for this source.");
}

}// namespace owl::gui::component
