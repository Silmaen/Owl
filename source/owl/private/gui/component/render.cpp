/**
 * @file render.cpp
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
auto editInGraphHandler() -> std::function<void(const std::string&)>& {
	static std::function<void(const std::string&)> handler;
	return handler;
}

// The handler is edited in the visual script of the scene: a graph, or no script yet.
void editInGraphButton(const Scene& iScene, const std::string& iName) {
	const auto& script = iScene.getSceneScript().scriptPath;
	if (!editInGraphHandler() || (!script.empty() && !script::visual::isVisualScriptPath(script)))
		return;
	ImGui::SameLine();
	if (widgets::iconButton("##editInGraph",
							{.glyph = icon::workflow,
							 .tooltip = "Edit in Graph",
							 .description = script.empty() ? "Create the visual script of this scene with this event."
														   : "Open the visual script of this scene on this event."}))
		editInGraphHandler()(iName);
}

auto openAssetAtLineHandler() -> std::function<void(const std::filesystem::path&, uint32_t)>& {
	static std::function<void(const std::filesystem::path&, uint32_t)> handler;
	return handler;
}

// Script path as stored in a component, resolved against the asset folders.
auto resolveScriptPath(const std::string& iScriptPath) -> std::filesystem::path {
	std::filesystem::path resolved{iScriptPath};
	if (!app::Application::instanced())
		return resolved;
	for (const auto& [title, assetsPath]: app::Application::get().getAssetDirectories()) {
		if (const auto candidate = assetsPath / iScriptPath; exists(candidate))
			return candidate;
	}
	return resolved;
}

auto drawTilePickerGrid(const shared<scene::Tileset>& iTileset, uint32_t& ioTileIndex) -> bool {
	bool changed = false;
	constexpr float kPickerThumb = 32.f;
	constexpr uint32_t kColumns = 8;
	const auto tileCount = iTileset->tileCount();
	for (uint32_t i = 0; i < tileCount; ++i) {
		ImGui::PushID(static_cast<int>(i));
		const bool highlighted = i == ioTileIndex;
		if (highlighted) {
			ImGui::PushStyleColor(ImGuiCol_Border, IM_COL32(255, 200, 60, 255));
			ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 2.f);
		}
		const auto uvs = iTileset->getTileUv(i);
		const ImVec2 uv0 = gui::vec(uvs[3]);
		const ImVec2 uv1 = gui::vec(uvs[1]);
		if (ImGui::ImageButton("##tile", static_cast<ImTextureID>(iTileset->texture->getRendererId()),
							   ImVec2(kPickerThumb, kPickerThumb), uv0, uv1)) {
			if (i != ioTileIndex) {
				ioTileIndex = i;
				changed = true;
			}
			ImGui::CloseCurrentPopup();
		}
		if (ImGui::IsItemHovered()) {
			const auto& meta = iTileset->getTileMeta(i);
			if (meta.name.empty())
				ImGui::SetTooltip("#%u", i);
			else
				ImGui::SetTooltip("#%u %s", i, meta.name.c_str());
		}
		if (highlighted) {
			ImGui::PopStyleVar();
			ImGui::PopStyleColor();
		}
		ImGui::PopID();
		if ((i + 1) % kColumns != 0 && (i + 1) < tileCount)
			ImGui::SameLine();
	}
	return changed;
}
}// namespace

namespace detail {
auto openAssetHandler() -> std::function<void(const std::filesystem::path&)>& {
	static std::function<void(const std::filesystem::path&)> handler;
	return handler;
}

// Read the properties a script declares again when its path or its file changes, keeping the values already set.
void syncScriptProperties(LuaScript& ioComponent) {
	struct Scan {
		std::string path;
		std::filesystem::file_time_type time;
		double checkedAt = -1.0;
	};
	static std::unordered_map<const LuaScript*, Scan> scans;
	if (ioComponent.scriptPath.empty())
		return;
	auto& scan = scans[&ioComponent];
	const double now = ImGui::GetTime();
	if (scan.path == ioComponent.scriptPath && now - scan.checkedAt < 1.0)
		return;
	scan.checkedAt = now;
	const auto resolved = resolveScriptPath(ioComponent.scriptPath);
	std::error_code error;
	const auto time = std::filesystem::last_write_time(resolved, error);
	if (error || (scan.path == ioComponent.scriptPath && scan.time == time))
		return;
	scan.path = ioComponent.scriptPath;
	scan.time = time;
	auto fresh = script::ScriptEngine::extractProperties(resolved);
	// An unreadable script (syntax error) yields nothing: keep the values set until it reads again.
	if (fresh.empty() && !ioComponent.properties.empty())
		return;
	for (auto& property: fresh) {
		const auto old = std::ranges::find_if(ioComponent.properties, [&property](const auto& iOld) -> bool {
			return iOld.name == property.name && iOld.type == property.type;
		});
		if (old != ioComponent.properties.end())
			property.value = old->value;
	}
	ioComponent.properties = std::move(fresh);
}

// Functions a script defines, read again when its file changes (at most once a second).
auto scriptFunctionsOf(const std::string& iScriptPath) -> const std::vector<script::ScriptFunction>& {
	struct Cache {
		std::vector<script::ScriptFunction> functions;
		std::filesystem::file_time_type time;
		double checkedAt = -1.0;
	};
	static std::unordered_map<std::string, Cache> caches;
	auto& cache = caches[iScriptPath];
	const double now = ImGui::GetTime();
	if (cache.checkedAt >= 0.0 && now - cache.checkedAt < 1.0)
		return cache.functions;
	cache.checkedAt = now;
	const auto resolved = resolveScriptPath(iScriptPath);
	std::error_code error;
	const auto time = std::filesystem::last_write_time(resolved, error);
	if (error) {
		cache.functions.clear();
		return cache.functions;
	}
	if (time != cache.time || cache.functions.empty()) {
		cache.time = time;
		cache.functions = script::ScriptEngine::extractFunctions(resolved);
	}
	return cache.functions;
}

auto inspectedScene() -> const Scene*& {
	static const Scene* scene = nullptr;
	return scene;
}

// Small Open button that reveals a function of a script in the code editor.
void openFunctionButton(const char* iId, const std::string& iScriptPath, const uint32_t iLine) {
	ImGui::PushID(iId);
	if (widgets::iconButton("##openFunction", {.glyph = icon::externalLink,
											   .tooltip = "Open",
											   .description = "Open the script at the line of the function.",
											   .disabled = !openAssetHandler() && !openAssetAtLineHandler()}))
		std::ignore = component::openAssetAtLine(iScriptPath, iLine);
	ImGui::PopID();
}

// Inspector row naming a Lua function the engine calls: the name, then the script of the scene that defines it.
void handlerRow(const char* iLabel, std::string& ioName, const char* iDefaultName, const char* iTooltip) {
	prop::InputText(iLabel, &ioName);
	if (iTooltip != nullptr)
		fieldTooltip(iTooltip);
	const std::string name = ioName.empty() && iDefaultName != nullptr ? std::string{iDefaultName} : ioName;
	if (name.empty())
		return;
	const Scene* scene = inspectedScene();
	if (scene == nullptr)
		return;
	ImGui::PushID(iLabel);
	std::string definedIn;
	uint32_t line = 0;
	bool anyScript = false;
	std::vector<const std::string*> paths{&scene->getSceneScript().scriptPath};
	for (const auto view = scene->view<LuaScript>(); const auto entity: view)
		paths.push_back(&view.get<LuaScript>(entity).scriptPath);
	for (const auto* path: paths) {
		if (path->empty())
			continue;
		anyScript = true;
		if (const auto* function = findFunction(scriptFunctionsOf(*path), name); function != nullptr) {
			definedIn = *path;
			line = function->line;
			break;
		}
	}
	if (!definedIn.empty()) {
		if (script::visual::isVisualScriptPath(definedIn))
			ImGui::TextDisabled("%s: %s", name.c_str(), definedIn.c_str());
		else
			ImGui::TextDisabled("%s: %s, line %u", name.c_str(), definedIn.c_str(), line);
		ImGui::SameLine();
		openFunctionButton("##open", definedIn, line);
		if (definedIn == scene->getSceneScript().scriptPath)
			editInGraphButton(*scene, name);
	} else if (scene->getDocumentKind() == DocumentKind::Hud) {
		ImGui::TextDisabled("%s: in the HUD script, or a script of the scene that draws this HUD.", name.c_str());
		editInGraphButton(*scene, name);
	} else if (!anyScript) {
		widgets::notice(std::format("No script in this scene defines {}.", name).c_str());
		editInGraphButton(*scene, name);
	} else {
		widgets::notice(std::format("No script of this scene defines {}.", name).c_str());
		editInGraphButton(*scene, name);
	}
	ImGui::PopID();
}

// The hooks the engine calls on a script: defined or not, with the line and an Open button.
void renderHooks(const LuaScript& iComponent) {
	if (iComponent.scriptPath.empty() || !widgets::subHeader("Hooks", true))
		return;
	const auto& functions = scriptFunctionsOf(iComponent.scriptPath);
	for (const auto& hook: script::ScriptEngine::getHookNames()) {
		const auto* function = findFunction(functions, hook);
		ImGui::PushID(hook.c_str());
		ImGui::AlignTextToFramePadding();
		if (function != nullptr) {
			ImGui::TextUnformatted(hook.c_str());
			ImGui::SameLine();
			if (script::visual::isVisualScriptPath(iComponent.scriptPath))
				ImGui::TextDisabled("in the graph");
			else
				ImGui::TextDisabled("line %u", function->line);
			ImGui::SameLine();
			openFunctionButton("##open", iComponent.scriptPath, function->line);
		} else {
			ImGui::TextDisabled("%s (not defined)", hook.c_str());
		}
		ImGui::PopID();
	}
}

// Accept a Content Browser item whose extension is one of the given ones (lower case, with the dot).
auto extensionDropTarget(const std::initializer_list<std::string_view> iExtensions, std::filesystem::path& oPath)
		-> bool {
	bool accepted = false;
	if (ImGui::BeginDragDropTarget()) {
		if (const ImGuiPayload* payload = ImGui::AcceptDragDropPayload("CONTENT_BROWSER_ITEM")) {
			const auto* const data = static_cast<const char*>(payload->Data);
			const std::filesystem::path candidate{
					std::string(data, ::strnlen(data, static_cast<size_t>(payload->DataSize)))};
			auto extension = candidate.extension().string();
			std::ranges::transform(extension, extension.begin(), [](const unsigned char iChar) -> char {
				return static_cast<char>(std::tolower(iChar));
			});
			if (std::ranges::find(iExtensions, extension) != iExtensions.end()) {
				oPath = candidate;
				accepted = true;
			}
		}
		ImGui::EndDragDropTarget();
	}
	return accepted;
}

auto defaultMaterial() -> const renderer::MaterialParameters& {
	static const renderer::MaterialParameters s_defaults;
	return s_defaults;
}

// The reset slot left of a field: a button when there is something to reset, else the same blank width.
void resetSlot(MaterialEdit& ioEdit, const uint32_t iBit, const bool iResettable) {
	const float size = ImGui::GetFrameHeight();
	if (!iResettable) {
		ImGui::Dummy({size, size});
	} else {
		if (ImGui::Button(icon::rotateCcw, {size, size})) {
			ioEdit.reset |= iBit;
			ioEdit.changed = true;
		}
		fieldTooltip(ioEdit.boxes ? "Stop overriding: use the material's value." : "Reset to the default value.");
	}
	ImGui::SameLine();
}

// An unsigned integer field with its reset slot, clamped to a range.
auto resetUint(const char* iLabel, uint32_t& ioValue, const uint32_t iDefault, const float iSpeed, const uint32_t iMin,
			   const uint32_t iMax) -> bool {
	return resettable(iLabel, ioValue, iDefault, [&](const char* iId, uint32_t& ioField) -> bool {
		int value = static_cast<int>(ioField);
		if (!prop::DragInt(iId, &value, iSpeed, static_cast<int>(iMin), static_cast<int>(iMax)))
			return false;
		ioField = static_cast<uint32_t>(std::clamp(value, static_cast<int>(iMin), static_cast<int>(iMax)));
		return true;
	});
}

// An angle stored in radians, edited in degrees, with its reset slot.
auto resetDegrees(const char* iLabel, float& ioRadians, const float iDefault, const float iMin, const float iMax)
		-> bool {
	return resettable(iLabel, ioRadians, iDefault, [&](const char* iId, float& ioField) -> bool {
		float degrees = math::degrees(ioField);
		if (!prop::DragFloat(iId, &degrees, 0.5f, iMin, iMax, "%.1f deg"))
			return false;
		ioField = math::radians(std::clamp(degrees, iMin, iMax));
		return true;
	});
}

auto drawDegrees(const char* iLabel, float& ioRadians) -> bool {
	float degrees = math::degrees(ioRadians);
	if (!prop::DragFloat(iLabel, &degrees, 0.5f, -180.f, 180.f, "%.1f deg"))
		return false;
	ioRadians = math::radians(degrees);
	return true;
}

// Texture map of a material, stored as a serialized texture name (`nam:` relative to the assets, `pat:` absolute).
auto drawMapField(const char* iLabel, std::string& ioName) -> bool {
	const bool relative = ioName.starts_with("nam:");
	const bool hasPrefix = relative || ioName.starts_with("pat:");
	const std::string shown = hasPrefix ? ioName.substr(4) : ioName;
	bool changed = false;
	if (assetPathRow(iLabel, shown, "drop an image", "Open the texture.")) {
		ioName.clear();
		changed = true;
	}
	if (std::filesystem::path dropped; extensionDropTarget({".png", ".jpg", ".jpeg", ".bmp", ".tga"}, dropped)) {
		ioName = std::string{dropped.is_absolute() ? "pat:" : "nam:"} + dropped.generic_string();
		changed = true;
	}
	return changed;
}

auto tilePickField(const char* iLabel, const shared<scene::Tileset>& iTileset, uint32_t& ioTileIndex) -> bool {
	ImGui::PushID(iLabel);
	ImGui::TextUnformatted(iLabel);
	ImGui::SameLine();
	bool changed = false;
	constexpr float kThumbSize = 32.f;
	const auto popupId = std::format("##picker_{}", iLabel);
	// Thumbnail button — shows the currently-selected tile or a placeholder.
	if (iTileset && iTileset->texture && iTileset->texture->isLoaded() && ioTileIndex < iTileset->tileCount()) {
		const auto uvs = iTileset->getTileUv(ioTileIndex);
		const ImVec2 uv0 = gui::vec(uvs[3]);// top-left
		const ImVec2 uv1 = gui::vec(uvs[1]);// bottom-right
		if (ImGui::ImageButton("##thumb", static_cast<ImTextureID>(iTileset->texture->getRendererId()),
							   ImVec2(kThumbSize, kThumbSize), uv0, uv1))
			ImGui::OpenPopup(popupId.c_str());
	} else {
		if (ImGui::Button("##thumb", ImVec2(kThumbSize, kThumbSize)))
			ImGui::OpenPopup(popupId.c_str());
	}
	ImGui::SameLine();
	ImGui::Text("#%u", ioTileIndex);
	if (ImGui::BeginPopup(popupId.c_str())) {
		if (!iTileset || !iTileset->texture || !iTileset->texture->isLoaded()) {
			ImGui::TextDisabled("(no tileset assigned)");
		} else {
			if (drawTilePickerGrid(iTileset, ioTileIndex))
				changed = true;
		}
		ImGui::EndPopup();
	}
	ImGui::PopID();
	return changed;
}
}// namespace detail

void renderProps(Transform& ioComponent) {
	drawVec3Control("Translation", ioComponent.transform.translation());
	math::vec3 rotation = degrees(ioComponent.transform.rotation());
	drawVec3Control("Rotation", rotation);
	ioComponent.transform.rotation() = radians(rotation);
	drawVec3Control("Scale", ioComponent.transform.scale(), 1.0f);
}

void renderProps(WorldPosition& ioComponent) {
	prop::InputDouble3("Position", &ioComponent.position.x());
	fieldTooltip("Position in the world, in double precision. The Transform translation is this position minus the "
				 "world origin of the scene; only a root entity uses it.");
	auto frame = static_cast<uint64_t>(ioComponent.frame);
	prop::row("Frame", [&](const char*) -> bool {
		if (scriptEntityPicker(frame, ImGui::GetContentRegionAvail().x)) {
			ioComponent.frame = core::UUID{frame};
			return true;
		}
		return false;
	});
	fieldTooltip("Entity with a Frame component the position is measured from (a star system); none measures it from "
				 "the origin of the universe. In the active frame the position is relative to the world origin.");
}

void renderProps(PrefabLink& ioComponent) {
	ImGui::Text("Asset: %s", ioComponent.prefabAssetPath.c_str());
	ImGui::Text("Synced Version: %u", ioComponent.syncedVersion);
	fieldTooltip("Version of the prefab file the instance was last updated from; the file takes the next version "
				 "whenever its entities change.");
	ImGui::Text("Mapped Entities: %zu", ioComponent.uuidMapping.size());
	if (!ioComponent.overriddenComponents.empty())
		ImGui::Text("Overrides: %zu", ioComponent.overriddenComponents.size());
}

void renderProps(RendererTag& ioComponent) {
	static const renderer::RenderStack noStack;
	const auto& stack =
			app::Application::instanced() ? app::Application::get().getRenderer().getRenderStack() : noStack;
	const auto& layers = stack.getLayers();
	const char* preview =
			ioComponent.rendererName.empty() ? "(default — first layer)" : ioComponent.rendererName.c_str();
	if (prop::BeginCombo("Layer", preview)) {
		const bool defaultSelected = ioComponent.rendererName.empty();
		if (ImGui::Selectable("(default — first layer)", defaultSelected))
			ioComponent.rendererName.clear();
		if (defaultSelected)
			ImGui::SetItemDefaultFocus();
		for (const auto& layer: layers) {
			const auto& lname = layer->getName();
			const bool selected = (ioComponent.rendererName == lname);
			if (ImGui::Selectable(lname.c_str(), selected))
				ioComponent.rendererName = lname;
			if (selected)
				ImGui::SetItemDefaultFocus();
		}
		ImGui::EndCombo();
	}
	fieldTooltip("Routes this entity to a specific renderer in the project's stack. "
				 "Empty falls back to the first layer.");
	// Surface a one-shot warning if the chosen name doesn't match any active layer.
	if (!ioComponent.rendererName.empty()) {
		const bool known = std::ranges::any_of(
				layers, [&](const auto& l) -> bool { return l->getName() == ioComponent.rendererName; });
		if (!known) {
			ImGui::TextColored(vec(UiLayer::getTheme().warning), "Unknown layer — entity will be skipped.");
		}
	}
}

void setOpenAssetHandler(std::function<void(const std::filesystem::path&)> iHandler) {
	openAssetHandler() = std::move(iHandler);
}

void setEditInGraphHandler(std::function<void(const std::string&)> iHandler) {
	editInGraphHandler() = std::move(iHandler);
}

void setOpenAssetAtLineHandler(std::function<void(const std::filesystem::path&, uint32_t)> iHandler) {
	openAssetAtLineHandler() = std::move(iHandler);
}

auto openAssetAtLine(const std::filesystem::path& iPath, const uint32_t iLine) -> bool {
	if (iPath.empty())
		return false;
	if (script::visual::isVisualScriptPath(iPath.string()))
		return openAsset(iPath);
	if (openAssetAtLineHandler()) {
		openAssetAtLineHandler()(iPath, iLine);
		return true;
	}
	return openAsset(iPath);
}

void setInspectedScene(const scene::Scene* iScene) { inspectedScene() = iScene; }

auto openAsset(const std::filesystem::path& iPath) -> bool {
	if (iPath.empty() || !openAssetHandler())
		return false;
	openAssetHandler()(iPath);
	return true;
}

}// namespace owl::gui::component
