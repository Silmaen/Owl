/**
 * @file EngineContext.cpp
 * @author Silmaen
 * @date 08/10/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "owlpch.h"

#include "app/EngineContext.h"

#include "data/assets/AssetSearchPaths.h"
#include "input/KeyCodes.h"
#include "network/GameSession.h"
#include "platform/Storefront.h"

#include "data/dialogue/DialogueLibrary.h"
#include "data/sequence/SequenceLibrary.h"
#include "data/table/DataTableLibrary.h"
#include "input/Input.h"
#include "renderer/MaterialLibrary.h"
#include "renderer/MeshCache.h"
#include "renderer/Renderer.h"
#include "renderer/RendererVoxel.h"
#include "scene/HudLibrary.h"
#include "scene/HudThemeLibrary.h"
#include "scene/ScenePreload.h"
#include "scene/ScreenTransition.h"
#include "scene/SettingsManager.h"
#include "scene/ai/BehaviourTreeLibrary.h"
#include "sound/SoundSystem.h"

#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>

namespace owl::app {

EngineContext::EngineContext()
	: mp_storefront{mkUniq<platform::Storefront>()}, mp_renderer{mkUniq<renderer::Renderer>()},
	  mp_screenTransition{mkUniq<scene::ScreenTransition>()}, mp_settings{mkUniq<scene::SettingsManager>()},
	  mp_meshCache{mkUniq<renderer::MeshCache>(*mp_renderer)}, mp_materialLibrary{mkUniq<renderer::MaterialLibrary>()},
	  mp_voxelMeshCache{mkUniq<renderer::VoxelMeshCache>()}, mp_input{mkUniq<input::Input>()},
	  mp_sound{mkUniq<sound::SoundSystem>()}, mp_hudThemeLibrary{mkUniq<scene::HudThemeLibrary>()},
	  mp_dataTables{mkUniq<data::table::DataTableLibrary>()}, mp_dialogues{mkUniq<data::dialogue::DialogueLibrary>()},
	  mp_sequences{mkUniq<data::sequence::SequenceLibrary>()},
	  mp_behaviourTrees{mkUniq<scene::ai::BehaviourTreeLibrary>()}, mp_hudLibrary{mkUniq<scene::HudLibrary>(this)},
	  mp_scenePreload{mkUniq<scene::ScenePreload>()} {}

EngineContext::~EngineContext() = default;

void EngineContext::setStorefront(uniq<platform::Storefront> iStorefront) {
	mp_storefront = iStorefront ? std::move(iStorefront) : mkUniq<platform::Storefront>();
}

void EngineContext::setRenderer(uniq<renderer::Renderer> iRenderer) {
	// The GPU resources of the context belong to the device of the renderer replaced.
	mp_scenePreload->cancel();
	mp_hudLibrary->clear();
	mp_voxelMeshCache->clear();
	mp_meshCache.reset();
	mp_renderer = iRenderer ? std::move(iRenderer) : mkUniq<renderer::Renderer>();
	mp_meshCache = mkUniq<renderer::MeshCache>(*mp_renderer);
}

void EngineContext::setSound(uniq<sound::SoundSystem> iSound) {
	mp_sound = iSound ? std::move(iSound) : mkUniq<sound::SoundSystem>();
}

void EngineContext::setInput(uniq<input::Input> iInput) {
	mp_input = iInput ? std::move(iInput) : mkUniq<input::Input>();
}

auto EngineContext::getNetworkSession() -> network::GameSession& {
	if (mp_networkSession == nullptr)
		mp_networkSession = mkShared<network::GameSession>(m_networkGameId, m_networkGameVersion, m_networkRules);
	return *mp_networkSession;
}

auto EngineContext::getNetworkHook() const -> shared<scene::NetworkHook> { return mp_networkSession; }

auto EngineContext::defaultModScreen() -> const std::string& {
	static const std::string s_path{"mods/mod_manager.owl"};
	return s_path;
}

void EngineContext::resetNetworkSession() { mp_networkSession.reset(); }

void EngineContext::setNetworkGame(const std::string& iGameId, const uint32_t iVersion) {
	m_networkGameId = iGameId;
	m_networkGameVersion = iVersion;
}

auto EngineContext::loadActionMap(const std::filesystem::path& iProjectDirectory) -> bool {
	setActionMap({});
	if (iProjectDirectory.empty())
		return false;
	const auto file = iProjectDirectory / input::ActionMap::fileName;
	if (!exists(file))
		return false;
	auto map = input::ActionMap::loadFile(file);
	if (!map)
		return false;
	setActionMap(*map);
	return true;
}

void EngineContext::setUserBindingsFile(const std::filesystem::path& iFile) {
	m_userBindingsFile = iFile;
	if (iFile.empty() || !exists(iFile))
		return;
	if (auto map = input::ActionMap::loadFile(iFile))
		m_actionMap = mkShared<const input::ActionMap>(map->withDefaults());
	else
		OWL_CORE_WARN("EngineContext: The player's bindings file '{}' is unreadable: {}.", iFile.string(), map.error())
}

auto EngineContext::beginRebind(const std::string& iAction, const std::size_t iBindingIndex,
								const input::InputState& iBaseline) -> bool {
	const auto* action = m_actionMap->find(iAction);
	if (action == nullptr) {
		OWL_CORE_WARN("EngineContext: Cannot rebind the unknown action '{}'.", iAction)
		return false;
	}
	if (iBindingIndex > action->bindings.size()) {
		OWL_CORE_WARN("EngineContext: Action '{}' has no binding {}.", iAction, iBindingIndex)
		return false;
	}
	m_rebindAction = iAction;
	m_rebindIndex = iBindingIndex;
	m_rebindCapture.begin(iBaseline, action->kind);
	return true;
}

auto EngineContext::updateRebind(const input::InputState& iState) -> bool {
	if (!m_rebindCapture.isArmed())
		return false;
	if (iState.isKeyPressed(input::key::Escape)) {
		m_rebindCapture.cancel();
		return false;
	}
	const auto captured = m_rebindCapture.feed(iState);
	if (!captured)
		return false;
	auto map = *m_actionMap;
	if (!map.rebind(m_rebindAction, m_rebindIndex, *captured))
		return false;
	m_actionMap = mkShared<const input::ActionMap>(std::move(map));
	if (!m_userBindingsFile.empty() && !m_actionMap->saveFile(m_userBindingsFile))
		OWL_CORE_WARN("EngineContext: The player's bindings could not be saved in '{}'.", m_userBindingsFile.string())
	return true;
}

void EngineContext::resetBindings() {
	m_rebindCapture.cancel();
	m_actionMap = m_baseActionMap;
	if (m_userBindingsFile.empty())
		return;
	std::error_code errorCode;
	std::filesystem::remove(m_userBindingsFile, errorCode);
}

void EngineContext::setLocalisation(data::localisation::Localisation iLocalisation) {
	m_localisation = std::move(iLocalisation);
	m_stringIndex.clear();
	for (const auto& entry: m_localisation.strings) m_stringIndex.emplace(entry.key, &entry);
	m_language = m_localisation.resolveLanguage(m_requestedLanguage);
	++m_localisationGeneration;
}

auto EngineContext::loadLocalisation(const std::filesystem::path& iProjectDirectory) -> bool {
	std::optional<data::localisation::Localisation> loaded;
	if (const auto file = iProjectDirectory / data::localisation::Localisation::fileName;
		!iProjectDirectory.empty() && exists(file))
		loaded = data::localisation::Localisation::loadFile(file);
	else if (const auto text = data::assets::readAssetText(std::string{data::localisation::Localisation::fileName});
			 text.has_value())
		loaded = data::localisation::Localisation::deserializeFromString(*text);
	setLocalisation(loaded.value_or(data::localisation::Localisation{}));
	return loaded.has_value();
}

void EngineContext::setLanguage(const std::string_view iCode) {
	m_requestedLanguage = iCode;
	if (auto resolved = m_localisation.resolveLanguage(iCode); resolved != m_language) {
		m_language = std::move(resolved);
		++m_localisationGeneration;
	}
}

auto EngineContext::translate(const std::string_view iKey) const -> std::string_view {
	const auto found = m_stringIndex.find(iKey);
	return found == m_stringIndex.end()
				   ? iKey
				   : data::localisation::getValue(*found->second, m_language, m_localisation.fallback);
}

auto EngineContext::getLanguageFont() const -> const std::string& {
	static const std::string s_none;
	const auto* language = m_localisation.findLanguage(m_language);
	return language != nullptr ? language->font : s_none;
}

auto EngineContext::loadActionMapFromText(const std::string_view iText) -> bool {
	setActionMap({});
	auto map = input::ActionMap::fromYaml(iText, input::ActionMap::fileName);
	if (!map)
		return false;
	setActionMap(*map);
	return true;
}

}// namespace owl::app
