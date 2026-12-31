/**
 * @file AssetScanner.cpp
 * @author Silmaen
 * @date 09/03/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "data/assets/pack/AssetScanner.h"

#include "app/Application.h"
#include "core/YamlEmitter.h"
#include "data/assets/AssetReference.h"
#include "data/assets/AssetSearchPaths.h"
#include "data/dialogue/Dialogue.h"
#include "data/fonts/FontLibrary.h"
#include "data/fonts/FontSettings.h"
#include "data/fonts/RichText.h"
#include "data/geometry/MeshLoader.h"
#include "data/localisation/Localisation.h"
#include "data/table/DataTable.h"
#include "script/visual/VisualScript.h"

#include <algorithm>
#include <filesystem>
#include <format>
#include <fstream>
#include <optional>
#include <regex>
#include <set>
#include <sstream>
#include <string>
#include <tuple>
#include <variant>
#include <vector>


namespace owl::data::assets::pack {

namespace {
// A script map held as the `LuaScript` component of an entity, to scan it like the entity scripts.
auto holdAsScript(const core::YamlNode& iScript) -> uniq<core::YamlEmitter> {
	auto holder = mkUniq<core::YamlEmitter>();
	*holder << core::yaml::BeginMap << core::yaml::Key << "LuaScript" << core::yaml::Value << iScript
			<< core::yaml::EndMap;
	return holder;
}

auto makeRelativePath(const std::filesystem::path& iAbsolute) -> std::string {
	if (!app::Application::instanced())
		return iAbsolute.filename().string();
	for (const auto& [title, assetsPath]: app::Application::get().getAssetDirectories()) {
		if (isInDirectory(iAbsolute, assetsPath))
			return relative(iAbsolute, assetsPath).generic_string();
	}
	return iAbsolute.filename().string();
}

auto hasAsset(const std::vector<AssetReference>& iAssets, const std::string& iPackPath) -> bool {
	return std::ranges::any_of(iAssets, [&iPackPath](const auto& ref) -> auto { return ref.packPath == iPackPath; });
}

void pushWarning(std::vector<std::string>* ioWarnings, const std::string& iKind, const std::string& iName,
				 const std::string& iSource) {
	if (ioWarnings != nullptr && !iName.empty())
		ioWarnings->push_back(std::format("{} '{}' referenced by {} not found", iKind, iName, iSource));
}

auto resolveDataAssetPath(const std::string& iRelative) -> std::optional<AssetReference> {
	if (iRelative.empty())
		return std::nullopt;
	if (const std::filesystem::path absPath(iRelative); absPath.is_absolute() && std::filesystem::exists(absPath))
		return AssetReference{.packPath = makeRelativePath(absPath),
							  .diskPath = absPath,
							  .assetType = AssetType::Other};
	if (!app::Application::instanced())
		return std::nullopt;
	for (const auto& [title, assetsPath]: app::Application::get().getAssetDirectories()) {
		if (auto p = assetsPath / iRelative; std::filesystem::exists(p))
			return AssetReference{.packPath = iRelative, .diskPath = p, .assetType = AssetType::Other};
	}
	return std::nullopt;
}

// Reads a `gid:` reference at the current path of its asset.
auto resolveDataAsset(const std::string& iReference) -> std::optional<AssetReference> {
	return resolveDataAssetPath(data::assets::toAssetPath(iReference));
}

auto readYamlScalar(const std::filesystem::path& iFile, const char* iKey) -> std::string {
	std::ifstream in(iFile, std::ios::binary);
	if (!in.is_open())
		return {};
	std::stringstream buffer;
	buffer << in.rdbuf();
	auto text = buffer.str();
	// A document-end line may be followed by binary data (`.owltilemap` chunks): only the first document is read.
	if (const auto end = text.find("\n...\n"); end != std::string::npos)
		text.resize(end + 1);
	try {
		const core::YamlDocument document{text};
		if (const auto root = document.getRoot(); root.isMap() && root[iKey].isScalar())
			return root[iKey].as<std::string>();
	} catch (const core::YamlError&) { return {}; }
	return {};
}

void scanSceneRecursive(const std::filesystem::path& iSceneFile, std::set<std::string>& ioVisitedScenes,
						std::vector<AssetReference>& ioAssets, std::vector<std::string>* ioWarnings);

void scanEntity(const core::YamlNode& iEntity, const std::string& iSceneName, std::set<std::string>& ioVisitedScenes,
				std::vector<AssetReference>& ioAssets, std::vector<std::string>* ioWarnings);

void scanTileset(const std::string& iTilesetPath, const std::string& iSceneName, std::vector<AssetReference>& ioAssets,
				 std::vector<std::string>* ioWarnings);

void scanHud(const std::string& iHudPath, const std::string& iSource, std::set<std::string>& ioVisitedScenes,
			 std::vector<AssetReference>& ioAssets, std::vector<std::string>* ioWarnings);

void followPrefab(const std::string& iName, const std::string& iSource, std::set<std::string>& ioVisitedScenes,
				  std::vector<AssetReference>& ioAssets, std::vector<std::string>* ioWarnings);
void scanHudTheme(const std::string& iThemePath, const std::string& iSource, std::vector<AssetReference>& ioAssets,
				  std::vector<std::string>* ioWarnings);

auto resolveTexturePath(const std::string& iSerialized) -> std::optional<AssetReference> {
	if (iSerialized.size() < 4)
		return std::nullopt;
	const auto key = iSerialized.substr(0, 4);
	const auto val = iSerialized.substr(4);

	if (key == "emp:" || key == "siz:" || key == "spec")
		return std::nullopt;

	std::filesystem::path resolvedPath;
	std::string packPath;

	if (key == "nam:") {
		if (!app::Application::instanced())
			return std::nullopt;
		const std::filesystem::path name(val);
		for (const auto& [title, assetsPath]: app::Application::get().getAssetDirectories()) {
			if (const auto filePath = assetsPath / name; std::filesystem::exists(filePath)) {
				resolvedPath = filePath;
				packPath = val;
				break;
			}
		}
		if (resolvedPath.empty())
			return std::nullopt;
	} else if (key == "pat:") {
		resolvedPath = val;
		if (!std::filesystem::exists(resolvedPath))
			return std::nullopt;
		packPath = makeRelativePath(resolvedPath);
	} else {
		return std::nullopt;
	}

	return AssetReference{.packPath = packPath, .diskPath = resolvedPath, .assetType = AssetType::Texture};
}

// Reads a `gid:` reference at the current path of its asset.
auto resolveTexture(const std::string& iReference) -> std::optional<AssetReference> {
	return resolveTexturePath(data::assets::fromTextureReference(iReference));
}

void addFontSidecar(std::vector<AssetReference>& ioAssets, const AssetReference& iFont) {
	const auto diskPath = fonts::FontSettings::sidecarPath(iFont.diskPath);
	if (!exists(diskPath))
		return;
	if (const auto packPath = fonts::FontSettings::sidecarPath(iFont.packPath).generic_string();
		!hasAsset(ioAssets, packPath))
		ioAssets.push_back({.packPath = packPath, .diskPath = diskPath, .assetType = AssetType::Other});
}

auto resolveFont(const std::string& iFontName) -> std::optional<AssetReference> {
	if (iFontName.empty())
		return std::nullopt;
	if (!app::Application::instanced())
		return std::nullopt;

	for (const auto& [title, assetsPath]: app::Application::get().getAssetDirectories()) {
		const auto fontsDir = assetsPath / "fonts";
		if (!std::filesystem::exists(fontsDir))
			continue;
		for (const auto& item: std::filesystem::recursive_directory_iterator(fontsDir)) {
			if (!item.is_regular_file() || item.path().extension() != ".ttf")
				continue;
			if (item.path().stem() == iFontName) {
				const auto rel = relative(item.path(), assetsPath).generic_string();
				return AssetReference{.packPath = rel, .diskPath = item.path(), .assetType = AssetType::Font};
			}
		}
	}
	return std::nullopt;
}

auto resolveSoundPath(const std::string& iSoundAsset) -> std::optional<AssetReference> {
	if (iSoundAsset.empty())
		return std::nullopt;
	// Absolute path: resolve directly.
	if (const std::filesystem::path absPath(iSoundAsset); absPath.is_absolute() && exists(absPath))
		return AssetReference{.packPath = makeRelativePath(absPath),
							  .diskPath = absPath,
							  .assetType = AssetType::Sound};
	if (!app::Application::instanced())
		return std::nullopt;
	for (const auto& [title, assetsPath]: app::Application::get().getAssetDirectories()) {
		if (auto p = assetsPath / iSoundAsset; exists(p))
			return AssetReference{.packPath = iSoundAsset, .diskPath = p, .assetType = AssetType::Sound};
		if (auto p = assetsPath / "sounds" / iSoundAsset; exists(p)) {
			const auto rel = std::filesystem::path("sounds") / iSoundAsset;
			return AssetReference{.packPath = rel.string(), .diskPath = p, .assetType = AssetType::Sound};
		}
	}
	return std::nullopt;
}

// Reads a `gid:` reference at the current path of its asset.
auto resolveSound(const std::string& iReference) -> std::optional<AssetReference> {
	return resolveSoundPath(data::assets::toAssetPath(iReference));
}

auto resolveScriptPath(const std::string& iScriptPath) -> std::optional<AssetReference> {
	if (iScriptPath.empty())
		return std::nullopt;
	// If the path is absolute and exists, use it directly.
	if (const std::filesystem::path absPath(iScriptPath); absPath.is_absolute() && exists(absPath))
		return AssetReference{.packPath = makeRelativePath(absPath),
							  .diskPath = absPath,
							  .assetType = AssetType::Script};
	if (!app::Application::instanced())
		return std::nullopt;
	for (const auto& [title, assetsPath]: app::Application::get().getAssetDirectories()) {
		if (auto p = assetsPath / iScriptPath; exists(p))
			return AssetReference{.packPath = iScriptPath, .diskPath = p, .assetType = AssetType::Script};
		if (auto p = assetsPath / "scripts" / iScriptPath; exists(p)) {
			const auto rel = std::filesystem::path("scripts") / iScriptPath;
			return AssetReference{.packPath = rel.string(), .diskPath = p, .assetType = AssetType::Script};
		}
	}
	return std::nullopt;
}

// Reads a `gid:` reference at the current path of its asset.
auto resolveScript(const std::string& iReference) -> std::optional<AssetReference> {
	return resolveScriptPath(data::assets::toAssetPath(iReference));
}

auto resolveScenePath(const std::string& iLevelName) -> std::optional<std::filesystem::path> {
	if (iLevelName.empty())
		return std::nullopt;

	std::string resolvedName = iLevelName;
	if (std::filesystem::path(resolvedName).extension() != ".owl")
		resolvedName += ".owl";

	// Absolute path: resolve directly.
	if (std::filesystem::path absPath(resolvedName); absPath.is_absolute() && exists(absPath))
		return absPath;

	if (!app::Application::instanced())
		return std::nullopt;

	for (const auto& [title, assetsPath]: app::Application::get().getAssetDirectories()) {
		if (auto p = assetsPath / resolvedName; exists(p))
			return p;
		if (auto p = assetsPath / "scenes" / resolvedName; exists(p))
			return p;
	}
	return std::nullopt;
}

// Reads a `gid:` reference at the current path of its asset.
auto resolveScene(const std::string& iReference) -> std::optional<std::filesystem::path> {
	return resolveScenePath(data::assets::toAssetPath(iReference));
}

void followScene(const std::string& iName, const std::string& iSource,// NOLINT(misc-no-recursion)
				 std::set<std::string>& ioVisitedScenes, std::vector<AssetReference>& ioAssets,
				 std::vector<std::string>* ioWarnings) {
	if (auto scenePath = resolveScene(iName); scenePath)
		scanSceneRecursive(*scenePath, ioVisitedScenes, ioAssets, ioWarnings);
	else
		pushWarning(ioWarnings, "Scene", iName, iSource);
}

void followSound(const std::string& iName, const std::string& iSource,// NOLINT(misc-no-recursion)
				 std::vector<AssetReference>& ioAssets, std::vector<std::string>* ioWarnings) {
	const auto ref = resolveSound(iName);
	if (!ref) {
		pushWarning(ioWarnings, "Sound", iName, iSource);
		return;
	}
	if (hasAsset(ioAssets, ref->packPath))
		return;
	ioAssets.push_back(*ref);
	if (ref->diskPath.extension() != ".owlsound")
		return;
	// A sound cue carries the audio files of its takes.
	try {
		const auto document = core::YamlDocument::fromFile(ref->diskPath);
		for (const auto variant: document->getRoot()["variants"])
			if (const auto file = variant["file"].as<std::string>(""); !file.empty() && !file.ends_with(".owlsound"))
				followSound(file, std::format("the sound cue {}", iName), ioAssets, ioWarnings);
	} catch (const core::YamlError& e) {
		pushWarning(ioWarnings, "Sound", std::format("{} ({})", iName, e.what()), iSource);
	}
}

void followTexture(const std::string& iSerialized, const std::string& iSource, std::vector<AssetReference>& ioAssets,
				   std::vector<std::string>* ioWarnings) {
	if (auto ref = resolveTexture(iSerialized); ref) {
		if (!hasAsset(ioAssets, ref->packPath))
			ioAssets.push_back(*ref);
	} else
		pushWarning(ioWarnings, "Texture", iSerialized, iSource);
}

auto isDataTableFile(const std::string& iName) -> bool {
	return data::table::DataTable::isTable(std::filesystem::path(iName));
}

void scanDataFile(const std::string& iPath, const char* iKind, const std::string& iSource,
				  std::vector<AssetReference>& ioAssets, std::vector<std::string>* ioWarnings);

auto isSoundFile(const std::string& iName) -> bool;

void scanTilemap(const std::string& iTilemapPath, const std::string& iSceneName, std::vector<AssetReference>& ioAssets,
				 std::vector<std::string>* ioWarnings);

// A data table carries the tables its Reference columns point into and the assets of its Asset cells, scenes scanned.
void followDataTable(const std::string& iName, const std::string& iSource,// NOLINT(misc-no-recursion)
					 std::set<std::string>& ioVisitedScenes, std::vector<AssetReference>& ioAssets,
					 std::vector<std::string>* ioWarnings) {
	auto ref = resolveDataAsset(iName);
	if (!ref) {
		pushWarning(ioWarnings, "Data table", iName, iSource);
		return;
	}
	if (hasAsset(ioAssets, ref->packPath))
		return;
	ioAssets.push_back(*ref);
	const auto table = data::table::DataTable::loadFile(ref->diskPath);
	if (!table) {
		pushWarning(ioWarnings, "Data table", std::format("{} (unreadable)", iName), iSource);
		return;
	}
	const auto source = std::format("the data table {}", iName);
	for (size_t column = 0; column < table->columns.size(); ++column) {
		const auto& definition = table->columns[column];
		if (definition.type == data::table::ColumnType::Reference && !definition.table.empty())
			followDataTable(definition.table, source, ioVisitedScenes, ioAssets, ioWarnings);
		if (definition.type != data::table::ColumnType::Asset)
			continue;
		for (const auto& row: table->rows) {
			const auto& asset = std::get<std::string>(row.cells[column]);
			if (asset.empty())
				continue;
			if (isDataTableFile(asset))
				followDataTable(asset, source, ioVisitedScenes, ioAssets, ioWarnings);
			else if (std::filesystem::path(asset).extension() == ".owl")
				followScene(asset, source, ioVisitedScenes, ioAssets, ioWarnings);
			else if (std::filesystem::path(asset).extension() == ".owlprefab")
				followPrefab(asset, source, ioVisitedScenes, ioAssets, ioWarnings);
			else if (isSoundFile(asset))
				followSound(asset, source, ioAssets, ioWarnings);
			else if (std::filesystem::path(asset).extension() == ".owltilemap")
				scanTilemap(asset, source, ioAssets, ioWarnings);
			else
				scanDataFile(asset, "Asset", source, ioAssets, ioWarnings);
		}
	}
}

auto isDialogueFile(const std::string& iName) -> bool {
	return data::dialogue::Dialogue::isDialogue(std::filesystem::path(iName));
}

// A dialogue carries the voice lines and sounds of its nodes.
void followDialogue(const std::string& iName, const std::string& iSource, std::vector<AssetReference>& ioAssets,
					std::vector<std::string>* ioWarnings) {
	auto ref = resolveDataAsset(iName);
	if (!ref) {
		pushWarning(ioWarnings, "Dialogue", iName, iSource);
		return;
	}
	if (hasAsset(ioAssets, ref->packPath))
		return;
	ioAssets.push_back(*ref);
	const auto dialogue = data::dialogue::Dialogue::loadFile(ref->diskPath);
	if (!dialogue) {
		pushWarning(ioWarnings, "Dialogue", std::format("{} (unreadable)", iName), iSource);
		return;
	}
	const auto source = std::format("the dialogue {}", iName);
	for (const auto& node: dialogue->nodes)
		if (!node.sound.empty())
			followSound(node.sound, source, ioAssets, ioWarnings);
}

auto isSoundFile(const std::string& iName) -> bool {
	const auto ext = std::filesystem::path(iName).extension();
	return ext == ".wav" || ext == ".ogg" || ext == ".mp3" || ext == ".flac" || ext == ".owlsound";
}

auto isSerializedTexture(const std::string& iValue) -> bool {
	return iValue.starts_with("nam:") || iValue.starts_with("pat:");
}

// A module of `require` sits in the asset folders, or under a folder holding the script that requires it.
auto resolveModule(const std::string& iModulePath, const std::filesystem::path& iRequiring)
		-> std::optional<AssetReference> {
	if (auto ref = resolveScript(iModulePath); ref)
		return ref;
	for (auto folder = iRequiring.parent_path(); !folder.empty(); folder = folder.parent_path()) {
		if (const auto candidate = folder / iModulePath; exists(candidate))
			return AssetReference{.packPath = iModulePath, .diskPath = candidate, .assetType = AssetType::Script};
		if (folder == folder.parent_path())
			break;
	}
	return std::nullopt;
}

void scanLuaScript(const std::filesystem::path& iScriptPath,// NOLINT(misc-no-recursion)
				   std::set<std::string>& ioVisitedScenes, std::vector<AssetReference>& ioAssets,
				   std::vector<std::string>* ioWarnings) {
	if (!exists(iScriptPath))
		return;
	std::ifstream scriptFile(iScriptPath);
	std::string scriptContent((std::istreambuf_iterator<char>(scriptFile)), std::istreambuf_iterator<char>());
	if (script::visual::isVisualScriptPath(iScriptPath.string())) {
		// The game compiles the graph at load: the libraries it calls go in the pack; their Lua is in the caller's.
		if (const auto graph = script::visual::deserialize(scriptContent, iScriptPath.string()); graph) {
			for (const auto& node: graph->nodes) {
				const auto library = node.values.find("library");
				if (library == node.values.end() || library->second.empty() || hasAsset(ioAssets, library->second))
					continue;
				if (auto ref = resolveScript(library->second); ref)
					ioAssets.push_back(*ref);
				else
					pushWarning(ioWarnings, "Visual script library", library->second, iScriptPath.filename().string());
			}
		}
		scriptContent = script::visual::compileText(scriptContent, iScriptPath.string()).value_or(std::string{});
	}
	const auto source = iScriptPath.filename().string();
	// Any quoted scene path, the argument of `sound.play` or any quoted sound file, any quoted serialized texture.
	static const std::regex scenePattern(R"(["']((?:scenes/)?[^"']+\.owl)["'])");
	static const std::regex soundPattern(
			R"((?:sound\.play\s*\(\s*["']([^"']+)["']\s*\))|["']([^"'\s]+\.(?:wav|ogg|mp3|flac|owlsound))["'])");
	static const std::regex texturePattern(R"(["']((?:nam|pat):[^"']+)["'])");
	const auto end = std::sregex_iterator();
	for (auto it = std::sregex_iterator(scriptContent.begin(), scriptContent.end(), scenePattern); it != end; ++it)
		followScene((*it)[1].str(), source, ioVisitedScenes, ioAssets, ioWarnings);
	for (auto it = std::sregex_iterator(scriptContent.begin(), scriptContent.end(), soundPattern); it != end; ++it)
		followSound((*it)[1].matched ? (*it)[1].str() : (*it)[2].str(), source, ioAssets, ioWarnings);
	for (auto it = std::sregex_iterator(scriptContent.begin(), scriptContent.end(), texturePattern); it != end; ++it)
		followTexture((*it)[1].str(), source, ioAssets, ioWarnings);
	static const std::regex tablePattern(R"(["']([^"'\s]+\.owltable)["'])");
	for (auto it = std::sregex_iterator(scriptContent.begin(), scriptContent.end(), tablePattern); it != end; ++it)
		followDataTable((*it)[1].str(), source, ioVisitedScenes, ioAssets, ioWarnings);
	static const std::regex dialoguePattern(R"(["']([^"'\s]+\.owldlg)["'])");
	for (auto it = std::sregex_iterator(scriptContent.begin(), scriptContent.end(), dialoguePattern); it != end; ++it)
		followDialogue((*it)[1].str(), source, ioAssets, ioWarnings);
	// A HUD a script names (the loading screen of `scene.transition_to`), with what its widgets use.
	static const std::regex hudPattern(R"(["']([^"'\s]+\.owlhud)["'])");
	for (auto it = std::sregex_iterator(scriptContent.begin(), scriptContent.end(), hudPattern); it != end; ++it)
		scanHud((*it)[1].str(), source, ioVisitedScenes, ioAssets, ioWarnings);
	// A prefab `scene.spawn_prefab` spawns, with what its entities use.
	static const std::regex prefabPattern(R"(["']([^"'\s]+\.owlprefab)["'])");
	for (auto it = std::sregex_iterator(scriptContent.begin(), scriptContent.end(), prefabPattern); it != end; ++it)
		followPrefab((*it)[1].str(), source, ioVisitedScenes, ioAssets, ioWarnings);
	// The tilemaps `tilemap.set_asset` shows and the graphs `tilemap.generate` runs.
	static const std::regex tilemapPattern(R"(["']([^"'\s]+\.owltilemap)["'])");
	for (auto it = std::sregex_iterator(scriptContent.begin(), scriptContent.end(), tilemapPattern); it != end; ++it)
		scanTilemap((*it)[1].str(), source, ioAssets, ioWarnings);
	static const std::regex graphPattern(R"(["']([^"'\s]+\.owlpcg)["'])");
	for (auto it = std::sregex_iterator(scriptContent.begin(), scriptContent.end(), graphPattern); it != end; ++it)
		scanDataFile((*it)[1].str(), "PCG graph", source, ioAssets, ioWarnings);
	// The modules it requires (`require("scripts.game.towers")` reads `scripts/game/towers.lua`), scanned in turn.
	static const std::regex requirePattern(R"(\brequire\s*\(?\s*["']([A-Za-z0-9_.]+)["'])");
	for (auto it = std::sregex_iterator(scriptContent.begin(), scriptContent.end(), requirePattern); it != end; ++it) {
		std::string modulePath = (*it)[1].str();
		std::ranges::replace(modulePath, '.', '/');
		modulePath += ".lua";
		if (auto ref = resolveModule(modulePath, iScriptPath); ref) {
			if (hasAsset(ioAssets, ref->packPath))
				continue;
			ioAssets.push_back(*ref);
			scanLuaScript(ref->diskPath, ioVisitedScenes, ioAssets, ioWarnings);
		} else
			pushWarning(ioWarnings, "Script module", modulePath, source);
	}
}

// The string and list-of-strings properties of a `LuaScript` follow the rules of the strings quoted in its script.
void scanScriptProperties(const core::YamlNode& iProperties,// NOLINT(misc-no-recursion)
						  const std::string& iSceneName, std::set<std::string>& ioVisitedScenes,
						  std::vector<AssetReference>& ioAssets, std::vector<std::string>* ioWarnings) {
	if (!iProperties || !iProperties.isSequence())
		return;
	for (const auto property: iProperties) {
		const auto type = property["type"];
		const auto value = property["value"];
		if (!type || !type.isScalar() || !value)
			continue;
		const auto kind = type.as<std::string>();
		std::vector<std::string> texts;
		if (kind == "string" && value.isScalar())
			texts.push_back(value.as<std::string>());
		else if (kind == "strings" && value.isSequence())
			for (const auto item: value)
				if (item.isScalar())
					texts.push_back(item.as<std::string>());
		const auto name = property["name"] ? property["name"].as<std::string>() : std::string{};
		const auto source = std::format("the '{}' script property in {}", name, iSceneName);
		for (const auto& text: texts) {
			if (isSerializedTexture(text))
				followTexture(text, source, ioAssets, ioWarnings);
			else if (std::filesystem::path(text).extension() == ".owl")
				followScene(text, source, ioVisitedScenes, ioAssets, ioWarnings);
			else if (isSoundFile(text))
				followSound(text, source, ioAssets, ioWarnings);
			else if (isDataTableFile(text))
				followDataTable(text, source, ioVisitedScenes, ioAssets, ioWarnings);
			else if (isDialogueFile(text))
				followDialogue(text, source, ioAssets, ioWarnings);
			else if (std::filesystem::path(text).extension() == ".owlprefab")
				followPrefab(text, source, ioVisitedScenes, ioAssets, ioWarnings);
			else if (std::filesystem::path(text).extension() == ".owltilemap")
				scanTilemap(text, source, ioAssets, ioWarnings);
			else if (std::filesystem::path(text).extension() == ".owlpcg")
				scanDataFile(text, "PCG graph", source, ioAssets, ioWarnings);
		}
	}
}

void scanSceneRecursive(const std::filesystem::path& iSceneFile,// NOLINT(misc-no-recursion)
						std::set<std::string>& ioVisitedScenes, std::vector<AssetReference>& ioAssets,
						std::vector<std::string>* ioWarnings) {
	const auto sceneStr = iSceneFile.string();
	if (ioVisitedScenes.contains(sceneStr))
		return;
	ioVisitedScenes.insert(sceneStr);

	if (!exists(iSceneFile))
		return;

	// Add the scene file itself.
	if (const auto scenePack = makeRelativePath(iSceneFile); !hasAsset(ioAssets, scenePack)) {
		ioAssets.push_back({.packPath = scenePack, .diskPath = iSceneFile, .assetType = AssetType::Scene});
	}

	// Parse the YAML.
	uniq<core::YamlDocument> dataDocument;
	try {
		dataDocument = core::YamlDocument::fromFile(sceneStr);
	} catch (...) { return; }
	const auto data = dataDocument->getRoot();

	if (!data["Scene"])
		return;

	const auto sceneName = iSceneFile.filename().string();
	if (const auto hud = data["Hud"]; hud && hud.isScalar())
		scanHud(hud.as<std::string>(), sceneName, ioVisitedScenes, ioAssets, ioWarnings);
	if (const auto theme = data["HudTheme"]; theme && theme.isScalar())
		scanHudTheme(theme.as<std::string>(), sceneName, ioAssets, ioWarnings);
	if (const auto loading = data["LoadingScreen"]; loading && loading.isScalar()) {
		if (const auto path = loading.as<std::string>(); std::filesystem::path{path}.extension() == ".owlhud")
			scanHud(path, sceneName, ioVisitedScenes, ioAssets, ioWarnings);
		else
			followScene(path, sceneName, ioVisitedScenes, ioAssets, ioWarnings);
	}

	if (const auto sceneScript = data["SceneScript"]; sceneScript && sceneScript.isMap()) {
		scanEntity(holdAsScript(sceneScript)->getRoot(), sceneName, ioVisitedScenes, ioAssets, ioWarnings);
	}

	if (const auto partition = data["WorldPartition"];
		partition && partition["cells"] && partition["cells"].isSequence()) {
		for (const auto cell: partition["cells"]) {
			const auto scene = cell["scene"];
			if (!scene || !scene.isScalar())
				continue;
			if (const auto ref = resolveDataAsset(scene.as<std::string>()); ref)
				scanSceneRecursive(ref->diskPath, ioVisitedScenes, ioAssets, ioWarnings);
			else
				pushWarning(ioWarnings, "World cell scene", scene.as<std::string>(), sceneName);
		}
	}

	auto entities = data["Entities"];
	if (!entities)
		return;

	for (auto entity: entities) scanEntity(entity, sceneName, ioVisitedScenes, ioAssets, ioWarnings);
}

// NOLINTNEXTLINE(misc-no-recursion)
void scanTilemap(const std::string& iTilemapPath, const std::string& iSceneName, std::vector<AssetReference>& ioAssets,
				 std::vector<std::string>* ioWarnings) {
	const auto tilemapRef = resolveDataAsset(iTilemapPath);
	if (!tilemapRef) {
		pushWarning(ioWarnings, "Tilemap", iTilemapPath, iSceneName);
		return;
	}
	if (!hasAsset(ioAssets, tilemapRef->packPath))
		ioAssets.push_back(*tilemapRef);

	if (const auto tilesetPath = readYamlScalar(tilemapRef->diskPath, "tilesetPath"); !tilesetPath.empty())
		scanTileset(tilesetPath, iSceneName, ioAssets, ioWarnings);
}

void scanObjectSheet(const std::string& iSheetPath, const std::string& iSceneName,
					 std::vector<AssetReference>& ioAssets, std::vector<std::string>* ioWarnings) {
	const auto sheetRef = resolveDataAsset(iSheetPath);
	if (!sheetRef) {
		pushWarning(ioWarnings, "Object sheet", iSheetPath, iSceneName);
		return;
	}
	if (!hasAsset(ioAssets, sheetRef->packPath))
		ioAssets.push_back(*sheetRef);
	const std::filesystem::path texturePath = std::filesystem::path{iSheetPath}.replace_extension(".png");
	const auto textureSerialized = (texturePath.is_absolute() ? "pat:" : "nam:") + texturePath.generic_string();
	if (auto textureRef = resolveTexture(textureSerialized)) {
		if (!hasAsset(ioAssets, textureRef->packPath))
			ioAssets.push_back(*textureRef);
	} else
		pushWarning(ioWarnings, "Texture", textureSerialized, iSceneName);
}

void scanTileset(const std::string& iTilesetPath, const std::string& iSceneName, std::vector<AssetReference>& ioAssets,
				 std::vector<std::string>* ioWarnings) {
	const auto tilesetRef = resolveDataAsset(iTilesetPath);
	if (!tilesetRef) {
		pushWarning(ioWarnings, "Tileset", iTilesetPath, iSceneName);
		return;
	}
	if (!hasAsset(ioAssets, tilesetRef->packPath))
		ioAssets.push_back(*tilesetRef);

	for (const char* key: {"texture", "normalTexture", "roughnessTexture", "opacityTexture"}) {
		const auto textureSerialized = readYamlScalar(tilesetRef->diskPath, key);
		if (textureSerialized.empty())
			continue;
		if (auto textureRef = resolveTexture(textureSerialized)) {
			if (!hasAsset(ioAssets, textureRef->packPath))
				ioAssets.push_back(*textureRef);
		} else
			pushWarning(ioWarnings, "Texture", textureSerialized, iSceneName);
	}
}

// A plain data file (environment image, colour LUT) referenced by its asset path.
void scanDataFile(const std::string& iPath, const char* iKind, const std::string& iSource,
				  std::vector<AssetReference>& ioAssets, std::vector<std::string>* ioWarnings) {
	if (iPath.empty())
		return;
	auto ref = resolveDataAsset(iPath);
	if (!ref) {
		pushWarning(ioWarnings, iKind, iPath, iSource);
		return;
	}
	if (!hasAsset(ioAssets, ref->packPath))
		ioAssets.push_back(*ref);
}

// The texture maps written in a material map (a `.owlmat` or the overrides of a mesh slot).
void scanMaterialMaps(const core::YamlNode& iMaterial, const std::string& iSource,
					  std::vector<AssetReference>& ioAssets, std::vector<std::string>* ioWarnings) {
	for (const char* key: {"baseColorMap", "metallicMap", "roughnessMap", "normalMap", "occlusionMap", "emissiveMap"}) {
		const auto map = iMaterial[key];
		if (!map || !map.isScalar() || map.as<std::string>().empty())
			continue;
		const auto serialized = map.as<std::string>();
		if (auto ref = resolveTexture(serialized); ref) {
			if (!hasAsset(ioAssets, ref->packPath))
				ioAssets.push_back(*ref);
		} else
			pushWarning(ioWarnings, "Texture", serialized, iSource);
	}
}

void scanTexture(const std::string& iSerialized, const std::string& iSource, std::vector<AssetReference>& ioAssets,
				 std::vector<std::string>* ioWarnings) {
	if (auto ref = resolveTexture(iSerialized); ref) {
		if (!hasAsset(ioAssets, ref->packPath))
			ioAssets.push_back(*ref);
	} else
		pushWarning(ioWarnings, "Texture", iSerialized, iSource);
}

// The textures of a material graph: the defaults of its texture parameters and the texture values a child sets.
void scanGraphTextures(const core::YamlNode& iMaterial, const std::string& iSource,
					   std::vector<AssetReference>& ioAssets, std::vector<std::string>* ioWarnings) {
	const auto graph = iMaterial["graph"];
	if (const auto parameters = graph.isMap() ? graph["parameters"] : core::YamlNode{};
		parameters && parameters.isSequence()) {
		for (const auto parameter: parameters) {
			const auto type = parameter["type"];
			const auto value = parameter["default"];
			if (type && type.isScalar() && type.as<std::string>() == "Texture" && value && value.isScalar() &&
				!value.as<std::string>().empty())
				scanTexture(value.as<std::string>(), iSource, ioAssets, ioWarnings);
		}
	}
	if (const auto values = iMaterial["graphValues"]; values && values.isMap()) {
		for (const auto item: values) {
			const auto text = item.isScalar() ? item.as<std::string>() : std::string{};
			// Numbers are the values of number parameters; anything else names a texture.
			if (!text.empty() && text.find_first_not_of("0123456789.-+eE ,") != std::string::npos)
				scanTexture(text, iSource, ioAssets, ioWarnings);
		}
	}
}

// NOLINTNEXTLINE(misc-no-recursion): a `.owlmat` parent chain stops at a material already collected.
void scanMaterial(const std::string& iPath, const std::string& iSource, std::vector<AssetReference>& ioAssets,
				  std::vector<std::string>* ioWarnings) {
	auto ref = resolveDataAsset(iPath);
	if (!ref) {
		pushWarning(ioWarnings, "Material", iPath, iSource);
		return;
	}
	if (hasAsset(ioAssets, ref->packPath))
		return;
	ioAssets.push_back(*ref);
	uniq<core::YamlDocument> rootDocument;
	try {
		rootDocument = core::YamlDocument::fromFile(ref->diskPath);
	} catch (const core::YamlError&) {
		pushWarning(ioWarnings, "Material", iPath, iSource);
		return;
	}
	const auto root = rootDocument->getRoot();
	const auto material = root["Material"];
	if (!material || !material.isMap())
		return;
	scanMaterialMaps(material, iPath, ioAssets, ioWarnings);
	scanGraphTextures(material, iPath, ioAssets, ioWarnings);
	if (const auto parent = material["parent"]; parent && parent.isScalar() && !parent.as<std::string>().empty())
		scanMaterial(parent.as<std::string>(), iPath, ioAssets, ioWarnings);
}

// The mesh file of a `MeshRenderer` (with the buffers and images a `.gltf` names) and its texture override.
void scanMeshRenderer(const core::YamlNode& iMeshRenderer, const std::string& iSceneName,
					  std::vector<AssetReference>& ioAssets, std::vector<std::string>* ioWarnings) {
	if (auto texture = iMeshRenderer["texture"]; texture) {
		const auto serialized = texture.as<std::string>();
		if (auto ref = resolveTexture(serialized); ref) {
			if (!hasAsset(ioAssets, ref->packPath))
				ioAssets.push_back(*ref);
		} else
			pushWarning(ioWarnings, "Texture", serialized, iSceneName);
	}
	if (const auto slots = iMeshRenderer["materials"]; slots && slots.isSequence()) {
		for (const auto slot: slots) {
			if (const auto material = slot["material"];
				material && material.isScalar() && !material.as<std::string>().empty())
				scanMaterial(material.as<std::string>(), iSceneName, ioAssets, ioWarnings);
			if (const auto overrides = slot["overrides"]; overrides && overrides.isMap())
				scanMaterialMaps(overrides, iSceneName, ioAssets, ioWarnings);
		}
	}
	const auto path = iMeshRenderer["mesh"] ? iMeshRenderer["mesh"].as<std::string>() : std::string{};
	if (path.empty())
		return;
	auto meshRef = resolveDataAsset(path);
	if (!meshRef) {
		pushWarning(ioWarnings, "Mesh", path, iSceneName);
		return;
	}
	meshRef->assetType = AssetType::Mesh;
	if (!hasAsset(ioAssets, meshRef->packPath))
		ioAssets.push_back(*meshRef);
	const auto packFolder = std::filesystem::path{meshRef->packPath}.parent_path();
	const auto diskFolder = meshRef->diskPath.parent_path();
	for (const auto& uri: data::geometry::MeshLoader::getExternalFiles(meshRef->diskPath)) {
		const auto diskPath = (diskFolder / uri).lexically_normal();
		if (!exists(diskPath)) {
			pushWarning(ioWarnings, "Mesh file", uri, path);
			continue;
		}
		const auto packPath = (packFolder / uri).lexically_normal().generic_string();
		if (!hasAsset(ioAssets, packPath))
			ioAssets.push_back({.packPath = packPath, .diskPath = diskPath, .assetType = AssetType::Other});
	}
}

// The fonts of the texts of an entity, the sound of its `SoundSource` and the layers and stingers of its `AdaptiveMusic`.
void scanFontsAndSounds(const core::YamlNode& iEntity, const std::string& iSceneName,
						std::vector<AssetReference>& ioAssets, std::vector<std::string>* ioWarnings) {
	for (const char* component: {"TextRenderer", "UiText"})
		if (auto text = iEntity[component]; text)
			if (auto font = text["font"]; font) {
				const auto name = font.as<std::string>();
				if (auto ref = resolveFont(name); ref) {
					if (!hasAsset(ioAssets, ref->packPath))
						ioAssets.push_back(*ref);
					addFontSidecar(ioAssets, *ref);
				} else {
					pushWarning(ioWarnings, "Font", name, iSceneName);
				}
			}
	if (auto soundSrc = iEntity["SoundSource"]; soundSrc)
		if (auto asset = soundSrc["soundAsset"]; asset)
			followSound(asset.as<std::string>(), iSceneName, ioAssets, ioWarnings);
	if (auto music = iEntity["AdaptiveMusic"]; music) {
		for (const auto layer: music["layers"])
			if (auto asset = layer["asset"]; asset && !asset.as<std::string>().empty())
				followSound(asset.as<std::string>(), iSceneName, ioAssets, ioWarnings);
		for (const auto state: music["states"])
			if (auto stinger = state["stinger"]; stinger && !stinger.as<std::string>().empty())
				followSound(stinger.as<std::string>(), iSceneName, ioAssets, ioWarnings);
	}
}

// The fonts of the exported languages: the localised texts are drawn with them.
void scanLocalisationFonts(const std::filesystem::path& iProjectDir, std::vector<AssetReference>& ioAssets,
						   std::vector<std::string>* ioWarnings) {
	const auto file = iProjectDir / localisation::Localisation::fileName;
	if (!exists(file))
		return;
	const auto localised = localisation::Localisation::loadFile(file);
	if (!localised)
		return;
	for (const auto& language: localised->withExportedLanguages().languages) {
		if (language.font.empty())
			continue;
		if (auto ref = resolveFont(language.font); ref) {
			if (!hasAsset(ioAssets, ref->packPath))
				ioAssets.push_back(*ref);
			addFontSidecar(ioAssets, *ref);
		} else {
			pushWarning(ioWarnings, "Font", language.font, std::format("the language {}", language.code));
		}
	}
}

// The nine-slice textures of the boxes of the widgets of an entity.
void scanWidgetBoxes(const core::YamlNode& iEntity, const std::string& iSceneName,
					 std::vector<AssetReference>& ioAssets, std::vector<std::string>* ioWarnings) {
	for (const char* widget:
		 {"UiPanel", "UiButton", "UiSlider", "UiCheckbox", "UiDropdown", "UiProgressBar", "UiList", "UiWindow"})
		if (const auto node = iEntity[widget]; node && node["Box"] && node["Box"]["texture"])
			followTexture(node["Box"]["texture"].as<std::string>(), iSceneName, ioAssets, ioWarnings);
}

// The data files a component names by path: an environment image, a sequence, a behaviour tree.
void scanDataFields(const core::YamlNode& iEntity, const std::string& iSceneName, std::vector<AssetReference>& ioAssets,
					std::vector<std::string>* ioWarnings) {
	for (const auto& [component, field, kind]:
		 {std::tuple{"Environment", "hdri", "Environment image"}, std::tuple{"SequencePlayer", "sequence", "Sequence"},
		  std::tuple{"BehaviourTreeAgent", "tree", "Behaviour tree"}})
		if (auto node = iEntity[component]; node && node[field] && !node[field].as<std::string>().empty())
			scanDataFile(node[field].as<std::string>(), kind, iSceneName, ioAssets, ioWarnings);
}

void scanEntityTextures(const core::YamlNode& iEntity, const std::string& iSceneName,
						std::vector<AssetReference>& ioAssets, std::vector<std::string>* ioWarnings) {
	const auto addTextureField = [&](const core::YamlNode& iComponent, const char* iField = "texture") -> void {
		if (auto tex = iComponent[iField]; tex) {
			const auto val = tex.as<std::string>();
			if (auto ref = resolveTexture(val); ref) {
				if (!hasAsset(ioAssets, ref->packPath))
					ioAssets.push_back(*ref);
			} else
				pushWarning(ioWarnings, "Texture", val, iSceneName);
		}
	};
	if (auto sprite = iEntity["SpriteRenderer"]; sprite)
		addTextureField(sprite);
	if (auto anim = iEntity["AnimatedSpriteRenderer"]; anim)
		addTextureField(anim);
	if (auto bg = iEntity["BackgroundTexture"]; bg)
		addTextureField(bg);
	for (const auto& [component, field]:
		 {std::pair{"UiImage", "texture"}, std::pair{"UiToolCursor", "texture"}, std::pair{"HudMarker", "icon"},
		  std::pair{"HudMarker", "arrow"}, std::pair{"UiWindow", "closeIcon"}, std::pair{"UiWindow", "foldIcon"},
		  std::pair{"UiWindow", "unfoldIcon"}})
		if (auto node = iEntity[component]; node)
			addTextureField(node, field);
	if (const auto tree = iEntity["UiTree"]; tree && tree["nodes"] && tree["nodes"].isSequence())
		for (const auto node: tree["nodes"])
			if (node["icon"] && !node["icon"].as<std::string>().empty())
				addTextureField(node, "icon");
	if (const auto text = iEntity["UiText"]; text && text["markup"] && text["markup"].as<bool>() && text["text"])
		for (const auto& span: data::fonts::parseRichText(text["text"].as<std::string>()).spans)
			if (!span.icon.empty())
				scanTexture(span.icon, iSceneName, ioAssets, ioWarnings);
}

// Textures, scatter meshes and graph of a `Planet` component.
void scanPlanetPaths(const core::YamlNode& iPlanet, const std::string& iSceneName,
					 std::vector<AssetReference>& ioAssets, std::vector<std::string>* ioWarnings) {
	const auto scanNamedTexture = [&](const core::YamlNode& iTexture) -> void {
		if (iTexture && iTexture.isScalar() && !iTexture.as<std::string>().empty())
			scanTexture(iTexture.as<std::string>(), iSceneName, ioAssets, ioWarnings);
	};
	scanNamedTexture(iPlanet["nightLights"]);
	scanNamedTexture(iPlanet["overlay"]);
	if (const auto shells = iPlanet["shells"]; shells && shells.isSequence())
		for (const auto shell: shells) scanNamedTexture(shell["texture"]);
	if (const auto rules = iPlanet["scatter"]; rules && rules.isSequence())
		for (const auto rule: rules) scanMeshRenderer(rule, iSceneName, ioAssets, ioWarnings);
	if (const auto shape = iPlanet["shape"]; shape && shape.isMap() && shape["mesh"])
		scanMeshRenderer(shape, iSceneName, ioAssets, ioWarnings);
	if (const auto layers = iPlanet["layers"]; layers && layers.isSequence()) {
		for (const auto layer: layers) {
			scanNamedTexture(layer["texture"]);
			scanNamedTexture(layer["normal"]);
		}
	}
	// The layers of a scene written before the layer list.
	for (const char* layer: {"sandTexture", "grassTexture", "rockTexture", "snowTexture", "sandNormal", "grassNormal",
							 "rockNormal", "snowNormal"})
		scanNamedTexture(iPlanet[layer]);
	if (auto graph = iPlanet["graph"]; graph && graph.isScalar() && !graph.as<std::string>().empty()) {
		if (const auto ref = resolveDataAsset(graph.as<std::string>()); ref) {
			if (!hasAsset(ioAssets, ref->packPath))
				ioAssets.push_back(*ref);
		} else {
			pushWarning(ioWarnings, "Planet graph", graph.as<std::string>(), iSceneName);
		}
	}
}

void scanEntityPaths(const core::YamlNode& iEntity, const std::string& iSceneName,
					 std::vector<AssetReference>& ioAssets, std::vector<std::string>* ioWarnings) {
	if (auto tilemap = iEntity["Tilemap"]; tilemap)
		if (auto path = tilemap["tilemapPath"]; path)
			scanTilemap(path.as<std::string>(), iSceneName, ioAssets, ioWarnings);
	if (auto object = iEntity["IsometricObject"]; object)
		if (auto path = object["atlasPath"]; path)
			scanObjectSheet(path.as<std::string>(), iSceneName, ioAssets, ioWarnings);
	for (const char* component: {"RaycastDoor", "RaycastPushWall"})
		if (auto node = iEntity[component]; node)
			if (auto path = node["tilesetPath"]; path)
				scanTileset(path.as<std::string>(), iSceneName, ioAssets, ioWarnings);
	if (auto voxel = iEntity["VoxelWorld"]; voxel)
		if (auto path = voxel["Tileset"]; path)
			scanTileset(path.as<std::string>(), iSceneName, ioAssets, ioWarnings);
	if (const auto planet = iEntity["Planet"]; planet)
		scanPlanetPaths(planet, iSceneName, ioAssets, ioWarnings);
}

void scanEntity(const core::YamlNode& iEntity,// NOLINT(misc-no-recursion)
				const std::string& iSceneName, std::set<std::string>& ioVisitedScenes,
				std::vector<AssetReference>& ioAssets, std::vector<std::string>* ioWarnings) {
	scanEntityTextures(iEntity, iSceneName, ioAssets, ioWarnings);
	scanWidgetBoxes(iEntity, iSceneName, ioAssets, ioWarnings);
	scanFontsAndSounds(iEntity, iSceneName, ioAssets, ioWarnings);
	if (auto meshRenderer = iEntity["MeshRenderer"]; meshRenderer)
		scanMeshRenderer(meshRenderer, iSceneName, ioAssets, ioWarnings);
	scanDataFields(iEntity, iSceneName, ioAssets, ioWarnings);
	if (auto camera = iEntity["Camera"]; camera && camera["camera"] && camera["camera"]["postProcess"]) {
		if (const auto lut = camera["camera"]["postProcess"]["lut"]; lut && lut.isScalar())
			scanDataFile(lut.as<std::string>(), "Colour LUT", iSceneName, ioAssets, ioWarnings);
	}
	if (auto luaScript = iEntity["LuaScript"]; luaScript) {
		if (auto scriptPath = luaScript["scriptPath"]; scriptPath) {
			const auto name = scriptPath.as<std::string>();
			if (auto ref = resolveScript(name); ref) {
				if (!hasAsset(ioAssets, ref->packPath))
					ioAssets.push_back(*ref);
				scanLuaScript(ref->diskPath, ioVisitedScenes, ioAssets, ioWarnings);
			} else
				pushWarning(ioWarnings, "Script", name, iSceneName);
		}
		scanScriptProperties(luaScript["properties"], iSceneName, ioVisitedScenes, ioAssets, ioWarnings);
	}
	if (auto trigger = iEntity["Trigger"]; trigger)
		if (auto level = trigger["LevelName"]; level) {
			const auto name = level.as<std::string>();
			if (!name.empty()) {
				if (auto scenePath = resolveScene(name); scenePath)
					scanSceneRecursive(*scenePath, ioVisitedScenes, ioAssets, ioWarnings);
				else
					pushWarning(ioWarnings, "Trigger scene", name, iSceneName);
			}
		}
	scanEntityPaths(iEntity, iSceneName, ioAssets, ioWarnings);
}

// NOLINTNEXTLINE(misc-no-recursion) a HUD is scanned like a scene, and its scripts can name scenes
void scanHud(const std::string& iHudPath, const std::string& iSource, std::set<std::string>& ioVisitedScenes,
			 std::vector<AssetReference>& ioAssets, std::vector<std::string>* ioWarnings) {
	if (iHudPath.empty())
		return;
	const auto hudRef = resolveDataAsset(iHudPath);
	if (!hudRef) {
		pushWarning(ioWarnings, "HUD", iHudPath, iSource);
		return;
	}
	if (hasAsset(ioAssets, hudRef->packPath))
		return;
	ioAssets.push_back(*hudRef);
	uniq<core::YamlDocument> dataDocument;
	try {
		dataDocument = core::YamlDocument::fromFile(hudRef->diskPath);
	} catch (...) {
		pushWarning(ioWarnings, "HUD", iHudPath, iSource);
		return;
	}
	const auto data = dataDocument->getRoot();
	const auto entities = data["Entities"];
	if (!data["Hud"] || !entities)
		return;
	const auto hudName = hudRef->diskPath.filename().string();
	if (const auto theme = data["HudTheme"]; theme && theme.isScalar())
		scanHudTheme(theme.as<std::string>(), hudName, ioAssets, ioWarnings);
	if (const auto hudScript = data["SceneScript"]; hudScript && hudScript.isMap()) {
		scanEntity(holdAsScript(hudScript)->getRoot(), hudName, ioVisitedScenes, ioAssets, ioWarnings);
	}
	for (auto entity: entities) scanEntity(entity, hudName, ioVisitedScenes, ioAssets, ioWarnings);
}

// A prefab spawned by a script goes in the pack with the assets of its entities (meshes, scripts, sounds...).
void followPrefab(const std::string& iName, const std::string& iSource,// NOLINT(misc-no-recursion)
				  std::set<std::string>& ioVisitedScenes, std::vector<AssetReference>& ioAssets,
				  std::vector<std::string>* ioWarnings) {
	// A prefab the game writes at run time (`save.write_prefab`) lives in the user directory, not in the pack.
	if (iName.starts_with("user://"))
		return;
	const auto ref = resolveDataAsset(iName);
	if (!ref) {
		pushWarning(ioWarnings, "Prefab", iName, iSource);
		return;
	}
	if (hasAsset(ioAssets, ref->packPath))
		return;
	ioAssets.push_back(*ref);
	uniq<core::YamlDocument> dataDocument;
	try {
		dataDocument = core::YamlDocument::fromFile(ref->diskPath);
	} catch (...) {
		pushWarning(ioWarnings, "Prefab", iName, iSource);
		return;
	}
	const auto data = dataDocument->getRoot();
	const auto prefabName = ref->diskPath.filename().string();
	if (const auto entities = data["Entities"]; entities && entities.isSequence())
		for (auto entity: entities) scanEntity(entity, prefabName, ioVisitedScenes, ioAssets, ioWarnings);
}

// A theme carries the nine-slice textures and the fonts of its styles.
void scanHudTheme(const std::string& iThemePath, const std::string& iSource, std::vector<AssetReference>& ioAssets,
				  std::vector<std::string>* ioWarnings) {
	if (iThemePath.empty())
		return;
	const auto themeRef = resolveDataAsset(iThemePath);
	if (!themeRef) {
		pushWarning(ioWarnings, "HUD theme", iThemePath, iSource);
		return;
	}
	if (hasAsset(ioAssets, themeRef->packPath))
		return;
	ioAssets.push_back(*themeRef);
	uniq<core::YamlDocument> dataDocument;
	try {
		dataDocument = core::YamlDocument::fromFile(themeRef->diskPath);
	} catch (...) {
		pushWarning(ioWarnings, "HUD theme", iThemePath, iSource);
		return;
	}
	const auto data = dataDocument->getRoot();
	const auto themeName = themeRef->diskPath.filename().string();
	for (const auto style: data["Styles"]) {
		if (const auto texture = style["texture"]; texture && texture.isScalar() && !texture.as<std::string>().empty())
			followTexture(texture.as<std::string>(), themeName, ioAssets, ioWarnings);
		const auto font = style["font"];
		if (!font || !font.isScalar() || font.as<std::string>().empty())
			continue;
		if (auto ref = resolveFont(font.as<std::string>()); ref) {
			if (!hasAsset(ioAssets, ref->packPath))
				ioAssets.push_back(*ref);
			addFontSidecar(ioAssets, *ref);
		} else {
			pushWarning(ioWarnings, "Font", font.as<std::string>(), themeName);
		}
	}
}

void collectEngineAssets(std::vector<AssetReference>& ioAssets) {
	if (!app::Application::instanced())
		return;
	for (const auto& [title, assetsPath]: app::Application::get().getAssetDirectories()) {
		// Collect all shader files (slang sources + any pre-compiled .spv).
		if (const auto shadersDir = assetsPath / "shaders"; exists(shadersDir)) {
			for (const auto& item: std::filesystem::recursive_directory_iterator(shadersDir)) {
				if (!item.is_regular_file())
					continue;
				if (const auto rel = relative(item.path(), assetsPath).generic_string(); !hasAsset(ioAssets, rel)) {
					ioAssets.push_back({.packPath = rel, .diskPath = item.path(), .assetType = AssetType::Other});
				}
			}
		}
	}
	if (auto font = resolveFont(std::string{fonts::g_DefaultFontName}); font) {
		if (!hasAsset(ioAssets, font->packPath))
			ioAssets.push_back(*font);
		addFontSidecar(ioAssets, *font);
	}
}

}// namespace

auto AssetScanner::scanScene(const std::filesystem::path& iSceneFile, std::vector<std::string>* oWarnings)
		-> std::vector<AssetReference> {
	std::set<std::string> visited;
	std::vector<AssetReference> assets;
	scanSceneRecursive(iSceneFile, visited, assets, oWarnings);
	collectEngineAssets(assets);
	return assets;
}

namespace {

// A scene of the project on disk: in an asset folder, then in the project folder, at its path or under `scenes/`.
auto findProjectScene(const std::filesystem::path& iProjectDir, const std::string& iScene) -> std::filesystem::path {
	std::string resolvedName = iScene;
	if (std::filesystem::path(resolvedName).extension() != ".owl")
		resolvedName += ".owl";
	std::vector<std::filesystem::path> roots;
	if (app::Application::instanced())
		for (const auto& [title, assetsPath]: app::Application::get().getAssetDirectories())
			roots.push_back(assetsPath);
	roots.push_back(iProjectDir);
	for (const auto& root: roots)
		for (const auto& path: {root / resolvedName, root / "scenes" / resolvedName})
			if (exists(path))
				return path;
	return {};
}

}// namespace

namespace {

// One file an `extraAssets` pattern names, followed by its kind as a quoted name of a script is.
void followExtraAsset(const std::string& iPath, std::set<std::string>& ioVisitedScenes,// NOLINT(misc-no-recursion)
					  std::vector<AssetReference>& ioAssets, std::vector<std::string>* ioWarnings) {
	const std::string source{"the project's extraAssets"};
	const auto extension = std::filesystem::path(iPath).extension().string();
	if (extension == ".owl")
		followScene(iPath, source, ioVisitedScenes, ioAssets, ioWarnings);
	else if (extension == ".owlprefab")
		followPrefab(iPath, source, ioVisitedScenes, ioAssets, ioWarnings);
	else if (extension == ".owlhud")
		scanHud(iPath, source, ioVisitedScenes, ioAssets, ioWarnings);
	else if (extension == ".owltilemap")
		scanTilemap(iPath, source, ioAssets, ioWarnings);
	else if (isSoundFile(iPath))
		followSound(iPath, source, ioAssets, ioWarnings);
	else if (isDataTableFile(iPath))
		followDataTable(iPath, source, ioVisitedScenes, ioAssets, ioWarnings);
	else if (isDialogueFile(iPath))
		followDialogue(iPath, source, ioAssets, ioWarnings);
	else if (extension == ".lua") {
		if (auto ref = resolveScriptPath(iPath); ref && !hasAsset(ioAssets, ref->packPath)) {
			ioAssets.push_back(*ref);
			scanLuaScript(ref->diskPath, ioVisitedScenes, ioAssets, ioWarnings);
		}
	} else if (extension == ".png" || extension == ".jpg" || extension == ".jpeg" || extension == ".ktx2" ||
			   extension == ".hdr" || extension == ".exr")
		followTexture("nam:" + iPath, source, ioAssets, ioWarnings);
	else
		scanDataFile(iPath, "Asset", source, ioAssets, ioWarnings);
}

}// namespace

// A `**` tries every split of the rest of the path.
auto AssetScanner::matchesGlob(const std::string_view iPattern,// NOLINT(misc-no-recursion)
							   const std::string_view iPath) -> bool {
	if (iPattern.empty())
		return iPath.empty();
	if (iPattern.starts_with("**")) {
		auto rest = iPattern.substr(2);
		if (rest.starts_with('/'))
			rest = rest.substr(1);
		if (rest.empty())
			return true;
		for (size_t start = 0; start <= iPath.size(); ++start)
			if ((start == 0 || iPath[start - 1] == '/') && matchesGlob(rest, iPath.substr(start)))
				return true;
		return false;
	}
	if (iPattern.front() == '*') {
		for (size_t length = 0; length <= iPath.size(); ++length) {
			if (matchesGlob(iPattern.substr(1), iPath.substr(length)))
				return true;
			if (length < iPath.size() && iPath[length] == '/')
				return false;
		}
		return false;
	}
	if (iPath.empty())
		return false;
	if (iPattern.front() == '?' ? iPath.front() == '/' : iPattern.front() != iPath.front())
		return false;
	return matchesGlob(iPattern.substr(1), iPath.substr(1));
}

void AssetScanner::scanExtraAssets(const std::vector<std::string>& iPatterns, std::vector<AssetReference>& ioAssets,
								   std::vector<std::string>* oWarnings) {
	if (iPatterns.empty() || !app::Application::instanced())
		return;
	const auto& application = app::Application::get();
	std::set<std::string> visited;
	for (const auto& pattern: iPatterns) {
		size_t matched = 0;
		for (const auto& [title, assetsPath]: application.getAssetDirectories()) {
			if (application.getAssetOrigin(assetsPath) != app::Application::AssetOrigin::Project ||
				!std::filesystem::is_directory(assetsPath))
				continue;
			for (const auto& entry: std::filesystem::recursive_directory_iterator(
						 assetsPath, std::filesystem::directory_options::skip_permission_denied)) {
				if (!entry.is_regular_file() || entry.path().extension() == ".owlmeta")
					continue;
				const auto path = relative(entry.path(), assetsPath).generic_string();
				if (!matchesGlob(pattern, path))
					continue;
				++matched;
				followExtraAsset(path, visited, ioAssets, oWarnings);
			}
		}
		if (matched == 0 && oWarnings != nullptr)
			oWarnings->push_back(std::format("Extra assets '{}' match no file", pattern));
	}
}

auto AssetScanner::scanProject(const std::filesystem::path& iProjectDir, const std::string& iFirstScene,
							   std::vector<std::string>* oWarnings, const std::string& iDefaultHud,
							   const std::string& iDefaultHudTheme, const std::string& iModScreen)
		-> std::vector<AssetReference> {
	const auto firstScenePath = findProjectScene(iProjectDir, iFirstScene);

	if (firstScenePath.empty()) {
		if (oWarnings != nullptr)
			oWarnings->push_back(std::format("First scene '{}' not found in project", iFirstScene));
		return {};
	}

	auto assets = scanScene(firstScenePath, oWarnings);
	std::set<std::string> visited;
	if (!iModScreen.empty()) {
		if (const auto modScreenPath = findProjectScene(iProjectDir, iModScreen); !modScreenPath.empty())
			scanSceneRecursive(modScreenPath, visited, assets, oWarnings);
		else if (oWarnings != nullptr)
			oWarnings->push_back(std::format("Mod screen '{}' not found", iModScreen));
	}
	scanHud(iDefaultHud, "the project's DefaultHud", visited, assets, oWarnings);
	scanHudTheme(iDefaultHudTheme, "the project's DefaultHudTheme", assets, oWarnings);
	scanLocalisationFonts(iProjectDir, assets, oWarnings);
	return assets;
}

}// namespace owl::data::assets::pack
