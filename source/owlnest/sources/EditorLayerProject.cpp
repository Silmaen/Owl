/**
 * @file EditorLayerProject.cpp
 * @author Silmaen
 * @date 08/10/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "AssetKind.h"
#include "EditorLayer.h"
#include "commands/HudCommands.h"
#include "core/Log.h"
#include "document/ActionMapDocument.h"
#include "document/AnimationDocument.h"
#include "document/BehaviourTreeDocument.h"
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
#include "document/PcgGraphDocument.h"
#include "document/PluginDocument.h"
#include "document/SequenceDocument.h"
#include "document/SoundDocument.h"
#include "document/TilemapDocument.h"
#include "document/TilesetDocument.h"
#include "document/VisualScriptDocument.h"

#include <app/EngineContext.h>
#include <data/dialogue/DialogueLibrary.h>
#include <data/sequence/SequenceLibrary.h>
#include <data/table/DataTableLibrary.h>
#include <gui/FontPreviewCache.h>
#include <platform/AtomicFile.h>
#include <platform/UserDirectory.h>
#include <scene/Accessibility.h>
#include <scene/HudLibrary.h>
#include <scene/HudThemeLibrary.h>
#include <scene/SceneSerializer.h>
#include <scene/ScreenTransition.h>
#include <scene/SettingsManager.h>
#include <scene/ai/BehaviourTreeLibrary.h>
#include <sound/SoundCue.h>

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <format>
#include <fstream>
#include <string>
#include <system_error>
#include <tuple>
#include <typeinfo>
#include <utility>
#include <vector>

namespace owl::nest {

void EditorLayer::openAssetFile(const std::filesystem::path& iPath) {
	const auto kind = classifyAsset(iPath);
	// The built-in types keep their files: a plugin document type only takes what would open as text.
	if ((kind == AssetKind::Code || kind == AssetKind::Unsupported) && m_plugins.findDocumentType(iPath) != nullptr) {
		openPluginDocumentFile(iPath);
		return;
	}
	switch (kind) {
		case AssetKind::Scene:
		case AssetKind::Hud:
			openScene(iPath);
			return;
		case AssetKind::NodeGraph:
			openNodeGraphFile(iPath);
			return;
		case AssetKind::Animation:
			openAnimationFile(iPath);
			return;
		case AssetKind::Tilemap:
			openTilemapFile(iPath);
			return;
		case AssetKind::Tileset:
			openTilesetFile(iPath);
			return;
		case AssetKind::Font:
			openFontFile(iPath);
			return;
		case AssetKind::Image:
			openImageFile(iPath);
			return;
		case AssetKind::Prefab:
			openScene(iPath);
			return;
		case AssetKind::Mesh:
			openMeshFile(iPath);
			return;
		case AssetKind::ActionMap:
			openActionMapFile(iPath);
			return;
		case AssetKind::Material:
			openMaterialFile(iPath);
			return;
		case AssetKind::SoundCue:
		case AssetKind::Audio:
			openSoundFile(iPath);
			return;
		case AssetKind::Localisation:
			openLocalisationFile(iPath);
			return;
		case AssetKind::DataTable:
			openDataTableFile(iPath);
			return;
		case AssetKind::HudTheme:
			openHudThemeFile(iPath);
			return;
		case AssetKind::Dialogue:
			openDialogueFile(iPath);
			return;
		case AssetKind::Sequence:
			openSequenceFile(iPath);
			return;
		case AssetKind::Macro:
			runCommandFromUi("macro.run", {{"path", iPath.string()}}, commands::CommandSource::Gesture);
			return;
		case AssetKind::Replay:
			playReplayFile(iPath);
			return;
		case AssetKind::Code:
		case AssetKind::Unsupported:
			openCodeFile(iPath);
			return;
	}
}

void EditorLayer::newScene() {
	// Reuse an already-empty untitled tab when possible; otherwise create a new one.
	SceneDocument* target = nullptr;
	if (auto* current = activeSceneDocument(); current != nullptr && current->filePath().empty() && !current->isDirty())
		target = current;
	if (target == nullptr) {
		auto doc = mkUniq<SceneDocument>();
		doc->onAttach(this);
		target = static_cast<SceneDocument*>(m_documents.add(std::move(doc)));
	}
	target->newScene(activeViewportSize());
	m_documents.setActive(target);
	target->requestFocus();
	syncActiveDocumentPanels();
}

void EditorLayer::newHud() {
	newScene();
	auto* target = activeSceneDocument();
	if (target == nullptr || !target->getActiveScene())
		return;
	const auto& hud = target->getActiveScene();
	commands::makeHudScene(*hud);
	target->setHudMode(true);
	syncActiveDocumentPanels();
}

void EditorLayer::openScene() {
	if (const auto filepath = platform::FileDialog::openFile("Owl Scene (*.owl)|owl\n"); !filepath.empty())
		openScene(filepath);
}

void EditorLayer::openScene(const std::filesystem::path& iScenePath) {
	if (const auto extension = iScenePath.extension().string();
		extension != ".owl" && extension != ".owlhud" && extension != ".owlprefab") {
		OWL_CORE_ERROR("SceneDocument: Cannot open '{}', it is not a scene, a HUD or a prefab.", iScenePath.string())
		return;
	}

	// If this scene is already open in a tab, just make it active.
	if (auto* existing = findSceneDocumentByPath(iScenePath); existing != nullptr) {
		m_documents.setActive(existing);
		existing->requestFocus();
		syncActiveDocumentPanels();
		return;
	}

	if (getState() != State::Edit)
		onSceneStop();

	auto state = mkShared<AsyncProgressState>();
	state->setMessage("Loading scene...");
	m_asyncProgress.open("Loading Scene...", state, false);

	auto parsed = mkShared<scene::ParsedScene>();

	app::Application::get().getTaskScheduler().pushTask(core::task::Task(
			[state, scenePath = iScenePath, parsed]() -> void {
				state->progress.store(0.1f);
				std::ifstream file(scenePath, std::ios::binary | std::ios::ate);
				if (!file.is_open()) {
					state->setError("Failed to open scene: " + scenePath.string());
					return;
				}
				const auto size = static_cast<size_t>(file.tellg());
				file.seekg(0);
				std::vector<uint8_t> bytes(size);
				file.read(reinterpret_cast<char*>(bytes.data()), static_cast<std::streamsize>(size));
				state->progress.store(0.4f);
				state->setMessage("Parsing scene...");
				*parsed = scene::SceneSerializer::parseBuffer(bytes, scenePath.string(),
															  scene::documentKindOf(scenePath));
				if (!parsed->valid) {
					const auto message = std::format("Cannot open scene '{}': {}. Fix: {}.", scenePath.string(),
													 parsed->error, scene::fixHint(parsed->failure));
					OWL_ERROR("SceneDocument: Cannot open '{}': {}; fix: {}.", scenePath.string(), parsed->error,
							  scene::fixHint(parsed->failure))
					state->setError(message);
					return;
				}
				state->progress.store(0.8f);
				state->setMessage("Materialising entities...");
			},
			// Termination: runs on main thread — safe to modify scene & GPU.
			[this, state, scenePath = iScenePath, parsed]() -> void {
				if (state->hasError.load()) {
					state->completed.store(true);
					return;
				}
				const auto newScene = mkShared<scene::Scene>();
				if (const scene::SceneSerializer serializer(newScene);
					const auto loaded = serializer.applyParsed(*parsed)) {
					SceneDocument* target = nullptr;
					if (auto* current = activeSceneDocument();
						current != nullptr && current->filePath().empty() && !current->isDirty())
						target = current;
					if (target == nullptr) {
						auto doc = mkUniq<SceneDocument>();
						doc->onAttach(this);
						target = static_cast<SceneDocument*>(m_documents.add(std::move(doc)));
					}
					target->applyLoadedScene(newScene, scenePath, activeViewportSize());
					m_documents.setActive(target);
					target->requestFocus();
					syncActiveDocumentPanels();
				} else {
					state->setError(std::format("Cannot open scene '{}': {}. Fix: {}.", scenePath.string(),
												scene::describe(loaded.error()), scene::fixHint(loaded.error())));
				}
				state->completed.store(true);
			}));
}

void EditorLayer::openCodeFile(const std::filesystem::path& iPath) {
	if (iPath.empty() || !exists(iPath))
		return;
	// If already open, re-activate the existing tab.
	for (const auto& docPtr: m_documents.list()) {
		if (docPtr && docPtr->type() == DocumentType::Code && docPtr->filePath() == iPath) {
			m_documents.setActive(docPtr.get());
			docPtr->requestFocus();
			syncActiveDocumentPanels();
			return;
		}
	}
	auto doc = mkUniq<CodeEditorDocument>();
	doc->onAttach(this);
	if (!doc->loadFromFile(iPath)) {
		OWL_CORE_ERROR("Editor: Cannot open the code file '{}'.", iPath.string())
		doc->onDetach();
		return;
	}
	auto* raw = m_documents.add(std::move(doc));
	m_documents.setActive(raw);
	syncActiveDocumentPanels();
}

void EditorLayer::openNodeGraphFile(const std::filesystem::path& iPath) {
	if (iPath.empty() || !exists(iPath))
		return;
	// If already open, re-activate the existing tab.
	for (const auto& docPtr: m_documents.list()) {
		if (docPtr && docPtr->type() == DocumentType::NodeGraph && docPtr->filePath() == iPath) {
			m_documents.setActive(docPtr.get());
			docPtr->requestFocus();
			syncActiveDocumentPanels();
			return;
		}
	}
	uniq<NodeGraphDocument> doc;
	if (script::visual::isVisualScriptPath(iPath.string()))
		doc = mkUniq<VisualScriptDocument>();
	else if (iPath.extension() == scene::pcg::g_PcgGraphExtension)
		doc = mkUniq<PcgGraphDocument>();
	else if (iPath.extension() == scene::ai::g_BehaviourTreeExtension)
		doc = mkUniq<BehaviourTreeDocument>();
	else
		doc = mkUniq<NodeGraphDocument>();
	doc->onAttach(this);
	if (!doc->loadFromFile(iPath)) {
		OWL_CORE_ERROR("Editor: Cannot open the node graph '{}'.", iPath.string())
		doc->onDetach();
		return;
	}
	auto* raw = m_documents.add(std::move(doc));
	m_documents.setActive(raw);
	syncActiveDocumentPanels();
}

void EditorLayer::openAnimationFile(const std::filesystem::path& iPath) {
	if (iPath.empty() || !exists(iPath))
		return;
	for (const auto& docPtr: m_documents.list()) {
		if (docPtr && docPtr->type() == DocumentType::Animation && docPtr->filePath() == iPath) {
			m_documents.setActive(docPtr.get());
			docPtr->requestFocus();
			syncActiveDocumentPanels();
			return;
		}
	}
	auto doc = mkUniq<AnimationDocument>();
	doc->onAttach(this);
	if (!doc->loadFromFile(iPath)) {
		OWL_CORE_ERROR("Editor: Cannot open the animation '{}'.", iPath.string())
		doc->onDetach();
		return;
	}
	auto* raw = m_documents.add(std::move(doc));
	m_documents.setActive(raw);
	syncActiveDocumentPanels();
}

void EditorLayer::newAnimationClip() {
	auto doc = mkUniq<AnimationDocument>();
	doc->onAttach(this);
	auto* raw = m_documents.add(std::move(doc));
	m_documents.setActive(raw);
	syncActiveDocumentPanels();
}

void EditorLayer::openTilemapFile(const std::filesystem::path& iPath) {
	if (iPath.empty() || !exists(iPath))
		return;
	for (const auto& docPtr: m_documents.list()) {
		if (docPtr && docPtr->type() == DocumentType::Tilemap && docPtr->filePath() == iPath) {
			m_documents.setActive(docPtr.get());
			docPtr->requestFocus();
			syncActiveDocumentPanels();
			return;
		}
	}
	auto doc = mkUniq<TilemapDocument>();
	doc->onAttach(this);
	if (!doc->loadFromFile(iPath)) {
		OWL_CORE_ERROR("Editor: Cannot open the tilemap '{}'.", iPath.string())
		doc->onDetach();
		return;
	}
	auto* raw = m_documents.add(std::move(doc));
	m_documents.setActive(raw);
	syncActiveDocumentPanels();
}

void EditorLayer::newTilemapAsset() {
	auto doc = mkUniq<TilemapDocument>();
	doc->onAttach(this);
	// Provide a sensible starting grid so the canvas is non-empty out of the box.
	doc->asset().width = 16;
	doc->asset().height = 16;
	doc->asset().cellSize = 1.f;
	doc->asset().addLayer("layer0");
	auto* raw = m_documents.add(std::move(doc));
	m_documents.setActive(raw);
	syncActiveDocumentPanels();
}

void EditorLayer::openTilesetFile(const std::filesystem::path& iPath) {
	if (iPath.empty() || !exists(iPath))
		return;
	for (const auto& docPtr: m_documents.list()) {
		if (docPtr && docPtr->type() == DocumentType::Tileset && docPtr->filePath() == iPath) {
			m_documents.setActive(docPtr.get());
			docPtr->requestFocus();
			syncActiveDocumentPanels();
			return;
		}
	}
	auto doc = mkUniq<TilesetDocument>();
	doc->onAttach(this);
	if (!doc->loadFromFile(iPath)) {
		OWL_CORE_ERROR("Editor: Cannot open the tileset '{}'.", iPath.string())
		doc->onDetach();
		return;
	}
	auto* raw = m_documents.add(std::move(doc));
	m_documents.setActive(raw);
	syncActiveDocumentPanels();
}

void EditorLayer::openFontFile(const std::filesystem::path& iPath) {
	if (iPath.empty() || !exists(iPath))
		return;
	auto doc = mkUniq<FontDocument>();
	doc->onAttach(this);
	if (!doc->loadFromFile(iPath)) {
		OWL_CORE_ERROR("Editor: Cannot open the font '{}'.", iPath.string())
		doc->onDetach();
		return;
	}
	for (const auto& docPtr: m_documents.list()) {
		if (docPtr && docPtr->type() == DocumentType::Font && docPtr->filePath() == doc->filePath()) {
			doc->onDetach();
			m_documents.setActive(docPtr.get());
			docPtr->requestFocus();
			syncActiveDocumentPanels();
			return;
		}
	}
	auto* raw = m_documents.add(std::move(doc));
	m_documents.setActive(raw);
	syncActiveDocumentPanels();
}

void EditorLayer::openImageFile(const std::filesystem::path& iPath) {
	if (iPath.empty() || !exists(iPath))
		return;
	for (const auto& docPtr: m_documents.list()) {
		if (docPtr && docPtr->type() == DocumentType::Image && docPtr->filePath() == iPath) {
			m_documents.setActive(docPtr.get());
			docPtr->requestFocus();
			syncActiveDocumentPanels();
			return;
		}
	}
	auto doc = mkUniq<ImageDocument>();
	doc->onAttach(this);
	if (!doc->loadFromFile(iPath)) {
		OWL_CORE_ERROR("Editor: Cannot open the image '{}'.", iPath.string())
		doc->onDetach();
		return;
	}
	auto* raw = m_documents.add(std::move(doc));
	m_documents.setActive(raw);
	syncActiveDocumentPanels();
}

void EditorLayer::openMeshFile(const std::filesystem::path& iPath) {
	if (iPath.empty() || !exists(iPath))
		return;
	for (const auto& docPtr: m_documents.list()) {
		if (docPtr && docPtr->type() == DocumentType::Mesh && docPtr->filePath() == iPath) {
			m_documents.setActive(docPtr.get());
			docPtr->requestFocus();
			syncActiveDocumentPanels();
			return;
		}
	}
	auto doc = mkUniq<MeshDocument>();
	doc->onAttach(this);
	if (!doc->loadFromFile(iPath)) {
		OWL_CORE_ERROR("Editor: Cannot open the mesh '{}'.", iPath.string())
		doc->onDetach();
		return;
	}
	auto* raw = m_documents.add(std::move(doc));
	m_documents.setActive(raw);
	syncActiveDocumentPanels();
}

void EditorLayer::openSoundFile(const std::filesystem::path& iPath) {
	if (iPath.empty() || !exists(iPath))
		return;
	// An audio file opens the cue of the same name beside it, or starts that cue.
	const bool audio = classifyAsset(iPath) == AssetKind::Audio;
	const auto cuePath =
			audio ? std::filesystem::path{iPath}.replace_extension(sound::SoundCue::fileExtension()) : iPath;
	for (const auto& docPtr: m_documents.list()) {
		if (docPtr && docPtr->type() == DocumentType::Sound && docPtr->filePath() == cuePath) {
			m_documents.setActive(docPtr.get());
			docPtr->requestFocus();
			syncActiveDocumentPanels();
			return;
		}
	}
	auto doc = mkUniq<SoundDocument>();
	doc->onAttach(this);
	if (audio && !exists(cuePath)) {
		doc->startFromAudio(iPath);
	} else if (!doc->loadFromFile(cuePath)) {
		OWL_CORE_ERROR("Editor: Cannot open the sound cue '{}'.", cuePath.string())
		doc->onDetach();
		return;
	}
	auto* raw = m_documents.add(std::move(doc));
	m_documents.setActive(raw);
	syncActiveDocumentPanels();
}

void EditorLayer::openMaterialFile(const std::filesystem::path& iPath) {
	if (iPath.empty() || !exists(iPath))
		return;
	for (const auto& docPtr: m_documents.list()) {
		if (docPtr && docPtr->type() == DocumentType::Material && docPtr->filePath() == iPath) {
			m_documents.setActive(docPtr.get());
			docPtr->requestFocus();
			syncActiveDocumentPanels();
			return;
		}
	}
	auto doc = mkUniq<MaterialDocument>();
	doc->onAttach(this);
	if (!doc->loadFromFile(iPath)) {
		OWL_CORE_ERROR("Editor: Cannot open the material '{}'.", iPath.string())
		doc->onDetach();
		return;
	}
	auto* raw = m_documents.add(std::move(doc));
	m_documents.setActive(raw);
	syncActiveDocumentPanels();
}

void EditorLayer::openActionMapFile(const std::filesystem::path& iPath) {
	if (iPath.empty())
		return;
	for (const auto& docPtr: m_documents.list()) {
		if (docPtr && docPtr->type() == DocumentType::ActionMap && docPtr->filePath() == iPath) {
			m_documents.setActive(docPtr.get());
			docPtr->requestFocus();
			syncActiveDocumentPanels();
			return;
		}
	}
	auto doc = mkUniq<ActionMapDocument>();
	doc->onAttach(this);
	if (exists(iPath)) {
		if (!doc->loadFromFile(iPath)) {
			OWL_CORE_ERROR("Editor: Cannot open the action map '{}'.", iPath.string())
			doc->onDetach();
			return;
		}
	} else {
		doc->startFromDefaults(iPath);
	}
	auto* raw = m_documents.add(std::move(doc));
	m_documents.setActive(raw);
	syncActiveDocumentPanels();
}

void EditorLayer::openLocalisationFile(const std::filesystem::path& iPath) {
	if (iPath.empty())
		return;
	for (const auto& docPtr: m_documents.list()) {
		if (docPtr && docPtr->type() == DocumentType::Localisation && docPtr->filePath() == iPath) {
			m_documents.setActive(docPtr.get());
			docPtr->requestFocus();
			syncActiveDocumentPanels();
			return;
		}
	}
	auto doc = mkUniq<LocalisationDocument>();
	doc->onAttach(this);
	if (exists(iPath)) {
		if (!doc->loadFromFile(iPath)) {
			OWL_CORE_ERROR("Editor: Cannot open the localisation '{}'.", iPath.string())
			doc->onDetach();
			return;
		}
	} else {
		doc->startEmpty(iPath);
	}
	auto* raw = m_documents.add(std::move(doc));
	m_documents.setActive(raw);
	syncActiveDocumentPanels();
}

namespace {

template<typename T>
auto findOpenDocument(DocumentManager& iDocuments, const DocumentType iType, const std::filesystem::path& iPath) -> T* {
	for (const auto& docPtr: iDocuments.list()) {
		if (docPtr && docPtr->type() == iType && docPtr->filePath() == iPath)
			return static_cast<T*>(docPtr.get());
	}
	return nullptr;
}

auto normalised(const std::filesystem::path& iPath) -> std::filesystem::path {
	std::error_code error;
	auto path = std::filesystem::absolute(iPath, error);
	return error ? iPath : path.lexically_normal();
}

}// namespace

auto EditorLayer::openSoundCue(const std::filesystem::path& iPath) -> commands::SoundCueEditor* {
	const auto path = normalised(iPath);
	if (auto* doc = findOpenDocument<SoundDocument>(m_documents, DocumentType::Sound, path); doc != nullptr)
		return doc;
	openSoundFile(path);
	return findOpenDocument<SoundDocument>(m_documents, DocumentType::Sound, path);
}

auto EditorLayer::openLocalisation(const std::filesystem::path& iPath) -> commands::LocalisationEditor* {
	const auto path = normalised(iPath);
	if (auto* doc = findOpenDocument<LocalisationDocument>(m_documents, DocumentType::Localisation, path);
		doc != nullptr)
		return doc;
	openLocalisationFile(path);
	return findOpenDocument<LocalisationDocument>(m_documents, DocumentType::Localisation, path);
}

void EditorLayer::openDataTableFile(const std::filesystem::path& iPath) {
	if (iPath.empty() || !exists(iPath))
		return;
	for (const auto& docPtr: m_documents.list()) {
		if (docPtr && docPtr->type() == DocumentType::DataTable && docPtr->filePath() == iPath) {
			m_documents.setActive(docPtr.get());
			docPtr->requestFocus();
			syncActiveDocumentPanels();
			return;
		}
	}
	auto doc = mkUniq<DataTableDocument>();
	doc->onAttach(this);
	if (!doc->loadFromFile(iPath)) {
		OWL_CORE_ERROR("Editor: Cannot open the data table '{}'.", iPath.string())
		doc->onDetach();
		return;
	}
	auto* raw = m_documents.add(std::move(doc));
	m_documents.setActive(raw);
	syncActiveDocumentPanels();
}

auto EditorLayer::openDataTable(const std::filesystem::path& iPath) -> commands::DataTableEditor* {
	const auto path = normalised(iPath);
	if (auto* doc = findOpenDocument<DataTableDocument>(m_documents, DocumentType::DataTable, path); doc != nullptr)
		return doc;
	openDataTableFile(path);
	return findOpenDocument<DataTableDocument>(m_documents, DocumentType::DataTable, path);
}

void EditorLayer::openHudThemeFile(const std::filesystem::path& iPath) {
	if (iPath.empty() || !exists(iPath))
		return;
	for (const auto& docPtr: m_documents.list()) {
		if (docPtr && docPtr->type() == DocumentType::HudTheme && docPtr->filePath() == iPath) {
			m_documents.setActive(docPtr.get());
			docPtr->requestFocus();
			syncActiveDocumentPanels();
			return;
		}
	}
	auto doc = mkUniq<HudThemeDocument>();
	doc->onAttach(this);
	if (!doc->loadFromFile(iPath)) {
		OWL_CORE_ERROR("Editor: Cannot open the HUD theme '{}'.", iPath.string())
		doc->onDetach();
		return;
	}
	auto* raw = m_documents.add(std::move(doc));
	m_documents.setActive(raw);
	syncActiveDocumentPanels();
}

void EditorLayer::openPluginDocumentFile(const std::filesystem::path& iPath) {
	const auto path = normalised(iPath);
	const auto* type = m_plugins.findDocumentType(path);
	if (type == nullptr || !exists(path))
		return;
	if (auto* open = findOpenDocument<PluginDocument>(m_documents, DocumentType::Plugin, path); open != nullptr) {
		m_documents.setActive(open);
		open->requestFocus();
		syncActiveDocumentPanels();
		return;
	}
	auto doc = mkUniq<PluginDocument>(type->id);
	doc->onAttach(this);
	if (!doc->loadFromFile(path)) {
		OWL_CORE_ERROR("Editor: Cannot open the plugin document '{}'.", path.string())
		doc->onDetach();
		return;
	}
	auto* raw = m_documents.add(std::move(doc));
	m_documents.setActive(raw);
	syncActiveDocumentPanels();
}

auto EditorLayer::openPluginDocument(const std::filesystem::path& iPath) -> commands::PluginDocumentEditor* {
	const auto path = normalised(iPath);
	if (auto* doc = findOpenDocument<PluginDocument>(m_documents, DocumentType::Plugin, path); doc != nullptr)
		return doc;
	openPluginDocumentFile(path);
	return findOpenDocument<PluginDocument>(m_documents, DocumentType::Plugin, path);
}

auto EditorLayer::openHudTheme(const std::filesystem::path& iPath) -> commands::HudThemeEditor* {
	const auto path = normalised(iPath);
	if (auto* doc = findOpenDocument<HudThemeDocument>(m_documents, DocumentType::HudTheme, path); doc != nullptr)
		return doc;
	openHudThemeFile(path);
	return findOpenDocument<HudThemeDocument>(m_documents, DocumentType::HudTheme, path);
}

auto EditorLayer::openMaterial(const std::filesystem::path& iPath) -> commands::MaterialEditor* {
	const auto path = normalised(iPath);
	if (auto* doc = findOpenDocument<MaterialDocument>(m_documents, DocumentType::Material, path); doc != nullptr)
		return doc;
	openMaterialFile(path);
	return findOpenDocument<MaterialDocument>(m_documents, DocumentType::Material, path);
}

void EditorLayer::openDialogueFile(const std::filesystem::path& iPath) {
	if (iPath.empty() || !exists(iPath))
		return;
	for (const auto& docPtr: m_documents.list()) {
		if (docPtr && docPtr->type() == DocumentType::Dialogue && docPtr->filePath() == iPath) {
			m_documents.setActive(docPtr.get());
			docPtr->requestFocus();
			syncActiveDocumentPanels();
			return;
		}
	}
	auto doc = mkUniq<DialogueDocument>();
	doc->onAttach(this);
	if (!doc->loadFromFile(iPath)) {
		OWL_CORE_ERROR("Editor: Cannot open the dialogue '{}'.", iPath.string())
		doc->onDetach();
		return;
	}
	auto* raw = m_documents.add(std::move(doc));
	m_documents.setActive(raw);
	syncActiveDocumentPanels();
}

auto EditorLayer::openDialogue(const std::filesystem::path& iPath) -> commands::DialogueEditor* {
	const auto path = normalised(iPath);
	if (auto* doc = findOpenDocument<DialogueDocument>(m_documents, DocumentType::Dialogue, path); doc != nullptr)
		return doc;
	openDialogueFile(path);
	return findOpenDocument<DialogueDocument>(m_documents, DocumentType::Dialogue, path);
}

void EditorLayer::openSequenceFile(const std::filesystem::path& iPath) {
	if (iPath.empty() || !exists(iPath))
		return;
	auto* sceneDocument = activeSceneDocument();
	const scene::Entity selected = getSelectedEntity();
	for (const auto& docPtr: m_documents.list()) {
		if (docPtr && docPtr->type() == DocumentType::Sequence && docPtr->filePath() == iPath) {
			static_cast<SequenceDocument*>(docPtr.get())->resolvePreview(sceneDocument, selected);
			m_documents.setActive(docPtr.get());
			docPtr->requestFocus();
			syncActiveDocumentPanels();
			return;
		}
	}
	auto doc = mkUniq<SequenceDocument>();
	doc->onAttach(this);
	if (!doc->loadFromFile(iPath)) {
		OWL_CORE_ERROR("Editor: Cannot open the sequence '{}'.", iPath.string())
		doc->onDetach();
		return;
	}
	doc->resolvePreview(sceneDocument, selected);
	auto* raw = m_documents.add(std::move(doc));
	m_documents.setActive(raw);
	syncActiveDocumentPanels();
}

auto EditorLayer::openSequence(const std::filesystem::path& iPath) -> commands::SequenceEditor* {
	const auto path = normalised(iPath);
	if (auto* doc = findOpenDocument<SequenceDocument>(m_documents, DocumentType::Sequence, path); doc != nullptr)
		return doc;
	openSequenceFile(path);
	return findOpenDocument<SequenceDocument>(m_documents, DocumentType::Sequence, path);
}

auto EditorLayer::openFont(const std::filesystem::path& iPath) -> commands::FontEditor* {
	const auto path = normalised(iPath);
	if (auto* doc = findOpenDocument<FontDocument>(m_documents, DocumentType::Font, path); doc != nullptr)
		return doc;
	openFontFile(path);
	return findOpenDocument<FontDocument>(m_documents, DocumentType::Font, path);
}

auto EditorLayer::openTileset(const std::filesystem::path& iPath) -> commands::TilesetEditor* {
	const auto path = normalised(iPath);
	if (auto* doc = findOpenDocument<TilesetDocument>(m_documents, DocumentType::Tileset, path); doc != nullptr)
		return doc;
	openTilesetFile(path);
	return findOpenDocument<TilesetDocument>(m_documents, DocumentType::Tileset, path);
}

auto EditorLayer::openTilemap(const std::filesystem::path& iPath) -> commands::TilemapEditor* {
	const auto path = normalised(iPath);
	if (auto* doc = findOpenDocument<TilemapDocument>(m_documents, DocumentType::Tilemap, path); doc != nullptr)
		return doc;
	openTilemapFile(path);
	return findOpenDocument<TilemapDocument>(m_documents, DocumentType::Tilemap, path);
}

auto EditorLayer::openNodeGraph(const std::filesystem::path& iPath) -> commands::NodeGraphEditor* {
	const auto path = normalised(iPath);
	const auto find = [this, &path]() -> commands::NodeGraphEditor* {
		for (const auto& docPtr: m_documents.list())
			if (const Document* doc = docPtr.get(); doc != nullptr && doc->type() == DocumentType::NodeGraph &&
													doc->filePath() == path &&
													typeid(*doc) == typeid(NodeGraphDocument))
				return static_cast<NodeGraphDocument*>(docPtr.get());
		return nullptr;
	};
	if (auto* editor = find(); editor != nullptr)
		return editor;
	openNodeGraphFile(path);
	return find();
}

auto EditorLayer::openBehaviourTree(const std::filesystem::path& iPath) -> commands::BehaviourTreeEditor* {
	if (iPath.extension() != scene::ai::g_BehaviourTreeExtension)
		return nullptr;
	const auto path = normalised(iPath);
	const auto find = [this, &path]() -> commands::BehaviourTreeEditor* {
		for (const auto& docPtr: m_documents.list())
			if (docPtr && docPtr->type() == DocumentType::NodeGraph && docPtr->filePath() == path)
				return dynamic_cast<BehaviourTreeDocument*>(docPtr.get());
		return nullptr;
	};
	if (auto* editor = find(); editor != nullptr)
		return editor;
	openNodeGraphFile(path);
	return find();
}

auto EditorLayer::openVisualScript(const std::filesystem::path& iPath) -> commands::VisualScriptEditor* {
	if (iPath.extension() != script::visual::g_VisualScriptExtension)
		return nullptr;
	const auto path = normalised(iPath);
	const auto find = [this, &path]() -> commands::VisualScriptEditor* {
		for (const auto& docPtr: m_documents.list())
			if (docPtr && docPtr->type() == DocumentType::NodeGraph && docPtr->filePath() == path)
				return dynamic_cast<VisualScriptDocument*>(docPtr.get());
		return nullptr;
	};
	if (auto* editor = find(); editor != nullptr)
		return editor;
	openNodeGraphFile(path);
	return find();
}

auto EditorLayer::openPcgGraph(const std::filesystem::path& iPath) -> commands::PcgGraphEditor* {
	if (iPath.extension() != ".owlpcg")
		return nullptr;
	const auto path = normalised(iPath);
	const auto find = [this, &path]() -> commands::PcgGraphEditor* {
		for (const auto& docPtr: m_documents.list())
			if (docPtr && docPtr->type() == DocumentType::NodeGraph && docPtr->filePath() == path)
				return dynamic_cast<PcgGraphDocument*>(docPtr.get());
		return nullptr;
	};
	if (auto* editor = find(); editor != nullptr)
		return editor;
	openNodeGraphFile(path);
	return find();
}

void EditorLayer::openLocalisationEditor() {
	if (!m_project.isLoaded())
		return;
	openLocalisationFile(m_project.projectDirectory / std::string{data::localisation::Localisation::fileName});
}

void EditorLayer::openActionMapEditor() {
	if (!m_project.isLoaded())
		return;
	openActionMapFile(m_project.projectDirectory / std::string{input::ActionMap::fileName});
}

void EditorLayer::onActionMapSaved(const std::filesystem::path& iAbsolutePath) {
	if (!m_project.isLoaded() || iAbsolutePath.filename() != input::ActionMap::fileName)
		return;
	if (weakly_canonical(iAbsolutePath.parent_path()) != weakly_canonical(m_project.projectDirectory))
		return;
	std::ignore = app::Application::get().getEngineContext().loadActionMap(m_project.projectDirectory);
}

void EditorLayer::newTilesetAsset() {
	auto doc = mkUniq<TilesetDocument>();
	doc->onAttach(this);
	doc->tileset().resize(4, 4);
	doc->tileset().tileWidth = 32;
	doc->tileset().tileHeight = 32;
	auto* raw = m_documents.add(std::move(doc));
	m_documents.setActive(raw);
	syncActiveDocumentPanels();
}

namespace {
// The game's settings as Play sees them in the runner: the project defaults, then the player's overrides.
void loadGameSettings(const std::string& iGameName, const std::filesystem::path& iProjectDirectory) {
	auto& settings = app::Application::get().getEngineContext().getSettings();
	settings.setGameName(iGameName);
	scene::Accessibility::setDefaults(settings);
	if (const auto defaults = iProjectDirectory / "game_settings.yml"; exists(defaults))
		settings.loadDefaults(defaults);
	settings.loadUserSettings();
}

auto resolveAssetAbsolutePath(const std::filesystem::path& iRelative) -> std::filesystem::path {
	if (iRelative.empty())
		return {};
	if (!app::Application::instanced())
		return {};
	for (const auto& [title, assetsPath]: app::Application::get().getAssetDirectories()) {
		if (auto candidate = assetsPath / iRelative; exists(candidate))
			return weakly_canonical(candidate);
	}
	if (exists(iRelative))
		return weakly_canonical(iRelative);
	return {};
}
}// namespace

void EditorLayer::onTilemapSaved(const std::filesystem::path& iAbsolutePath) {
	const auto target = weakly_canonical(iAbsolutePath);
	for (const auto& docPtr: m_documents.list()) {
		if (!docPtr)
			continue;
		if (docPtr->type() == DocumentType::Scene) {
			auto* sceneDoc = static_cast<SceneDocument*>(docPtr.get());
			const auto& scene = sceneDoc->getActiveScene();
			if (!scene)
				continue;
			for (const auto view = scene->view<scene::component::Tilemap>(); auto entity: view) {
				auto& tilemap = view.get<scene::component::Tilemap>(entity);
				const auto resolved = resolveAssetAbsolutePath(tilemap.tilemapPath);
				if (!resolved.empty() && resolved == target)
					tilemap.asset.reset();
			}
		}
	}
}

void EditorLayer::onTilesetSaved(const std::filesystem::path& iAbsolutePath) {
	const auto target = weakly_canonical(iAbsolutePath);
	for (const auto& docPtr: m_documents.list()) {
		if (!docPtr)
			continue;
		if (docPtr->type() == DocumentType::Tilemap) {
			auto* tmDoc = static_cast<TilemapDocument*>(docPtr.get());
			if (tmDoc->asset().tileset && !tmDoc->asset().tilesetPath.empty()) {
				if (resolveAssetAbsolutePath(tmDoc->asset().tilesetPath) == target)
					tmDoc->asset().tileset.reset();
			}
		} else if (docPtr->type() == DocumentType::Scene) {
			auto* sceneDoc = static_cast<SceneDocument*>(docPtr.get());
			const auto& scene = sceneDoc->getActiveScene();
			if (!scene)
				continue;
			for (const auto view = scene->view<scene::component::Tilemap>(); auto entity: view) {
				auto& tilemap = view.get<scene::component::Tilemap>(entity);
				if (!tilemap.asset)
					continue;
				if (resolveAssetAbsolutePath(tilemap.asset->tilesetPath) == target)
					tilemap.asset->tileset.reset();
			}
		}
	}
}

auto EditorLayer::loadOrOpenSceneDocument(const std::filesystem::path& iScenePath) -> SceneDocument* {
	if (iScenePath.empty())
		return nullptr;
	if (auto* existing = findSceneDocumentByPath(iScenePath); existing != nullptr)
		return existing;
	if (!std::filesystem::exists(iScenePath))
		return nullptr;

	std::ifstream file(iScenePath, std::ios::binary | std::ios::ate);
	if (!file.is_open()) {
		OWL_CORE_WARN("SceneDocument: Cannot open '{}'.", iScenePath.string())
		return nullptr;
	}
	const auto size = static_cast<size_t>(file.tellg());
	file.seekg(0);
	std::vector<uint8_t> bytes(size);
	file.read(reinterpret_cast<char*>(bytes.data()), static_cast<std::streamsize>(size));
	const auto newScene = mkShared<scene::Scene>();
	const scene::SceneSerializer serializer(newScene, scene::documentKindOf(iScenePath));
	if (const auto loaded = serializer.deserializeFromBuffer(bytes, iScenePath.string()); !loaded) {
		OWL_CORE_WARN("SceneDocument: Cannot open scene '{}': {}. Fix: {}.", iScenePath.string(),
					  scene::describe(loaded.error()), scene::fixHint(loaded.error()))
		return nullptr;
	}
	auto doc = mkUniq<SceneDocument>();
	doc->onAttach(this);
	auto* target = static_cast<SceneDocument*>(m_documents.add(std::move(doc)));
	target->applyLoadedScene(newScene, iScenePath, activeViewportSize());
	return target;
}

void EditorLayer::saveSceneAs() {
	const auto* doc = activeSceneDocument();
	const bool isHud = doc != nullptr && doc->getActiveScene() &&
					   doc->getActiveScene()->getDocumentKind() == scene::DocumentKind::Hud;
	const std::string defaultName = (doc != nullptr && !doc->filePath().empty())
											? doc->filePath().filename().string()
											: std::string{isHud ? "Untitled.owlhud" : "Untitled.owl"};
	const bool isPrefab = doc != nullptr && doc->getActiveScene() &&
						  doc->getActiveScene()->getDocumentKind() == scene::DocumentKind::Prefab;
	const char* filter = "Owl Scene (*.owl)|owl\n";
	if (isHud)
		filter = "Owl HUD (*.owlhud)|owlhud\n";
	else if (isPrefab)
		filter = "Owl Prefab (*.owlprefab)|owlprefab\n";
	if (const auto filepath = platform::FileDialog::saveFile(filter, defaultName); !filepath.empty())
		saveSceneAs(filepath);
}

void EditorLayer::saveSceneAs(const std::filesystem::path& iScenePath) {
	auto* doc = activeSceneDocument();
	if (doc == nullptr || !doc->getActiveScene())
		return;
	// In Play or Pause the active scene is the runtime copy: writing it would replace the authored scene.
	if (doc->state() != SceneDocument::State::Edit) {
		m_toasts.push(gui::widgets::ToastKind::Error, std::format("Cannot save {} while playing", doc->title()),
					  "Stop the game first.");
		return;
	}

	// Serialize to string on main thread (read-only, safe), write file on background thread.
	const scene::SceneSerializer serializer(doc->getActiveScene());
	auto yamlData = mkShared<std::string>(serializer.serializeToString());
	doc->setScenePath(iScenePath);
	// The document is clean again only when the file is written, and only up to the state serialized here.
	const auto savePoint = doc->undoManager().savePoint();

	// Saving shows no dialog: the tab loses its unsaved mark when the write ends, a failure raises a toast.
	auto failed = mkShared<std::atomic<bool>>(false);
	app::Application::get().getTaskScheduler().pushTask(core::task::Task(
			[failed, yamlData, path = iScenePath]() -> void {
				if (const auto written = platform::writeFileAtomic(path, *yamlData); !written) {
					OWL_CORE_ERROR("SceneDocument: Failed to save {}: {}.", path.string(), describe(written.error()))
					failed->store(true);
					return;
				}
				OWL_CORE_INFO("SceneDocument: Scene saved to '{}'.", path.string())
			},
			[this, failed, savePoint, docId = doc->id(), title = doc->title(),
			 isHud = doc->getActiveScene()->getDocumentKind() == scene::DocumentKind::Hud]() -> void {
				if (failed->load()) {
					m_toasts.push(gui::widgets::ToastKind::Error, std::format("Could not save {}", title),
								  "See the Log for the reason.");
					return;
				}
				// The scenes drawing this HUD read it again from the file just written.
				if (isHud)
					app::Application::get().getEngineContext().getHudLibrary().clear();
				// The document may have been closed while the file was written.
				if (auto* saved = dynamic_cast<SceneDocument*>(m_documents.find(docId)); saved != nullptr)
					saved->undoManager().markSavedAt(savePoint);
				refreshWindowTitle();
			}));
	refreshWindowTitle();
}

void EditorLayer::saveCurrentScene() {
	const auto* doc = activeSceneDocument();
	if (doc == nullptr)
		return;
	// Both paths mark the document saved when the write succeeds; a cancelled dialog leaves it dirty.
	if (const auto path = doc->filePath(); path.empty())
		saveSceneAs();
	else
		saveSceneAs(path);
}

void EditorLayer::saveActiveDocument() {
	if (getState() != State::Edit)
		return;
	auto* active = m_documents.getActive();
	if (active == nullptr)
		return;
	if (auto* codeDoc = dynamic_cast<CodeEditorDocument*>(active); codeDoc != nullptr) {
		if (codeDoc->filePath().empty())
			return;
		if (codeDoc->save()) {
			OWL_INFO("CodeEditor: Saved '{}'.", codeDoc->filePath().string())
		} else {
			OWL_ERROR("CodeEditor: Cannot save '{}'.", codeDoc->filePath().string())
			m_toasts.push(gui::widgets::ToastKind::Error, std::format("Could not save {}", codeDoc->title()),
						  "See the Log for the reason.");
		}
		return;
	}
	if (const auto* sceneDoc = dynamic_cast<SceneDocument*>(active); sceneDoc != nullptr) {
		// The toast is pushed when the asynchronous write ends.
		if (!sceneDoc->filePath().empty())
			saveCurrentScene();
	}
}

void EditorLayer::newProject() {
	const auto templatesRoot = engineProjectTemplatesRoot();
	const auto parent = m_settings.recentProjects.empty()
								? app::Application::get().getWorkingDirectory()
								: std::filesystem::path{m_settings.recentProjects.front()}.parent_path();
	m_newProjectDialog.open(listProjectTemplates(templatesRoot), parent);
}


void EditorLayer::openSampleCatalog() {
	const auto parent = m_settings.recentProjects.empty()
								? app::Application::get().getWorkingDirectory()
								: std::filesystem::path{m_settings.recentProjects.front()}.parent_path();
	m_sampleCatalogDialog.open(m_settings.runnerServer, parent, platform::getUserDirectory() / "sample_catalog");
}

void EditorLayer::openProject() {
	const auto dir = platform::FileDialog::pickFolder();
	if (!dir.empty())
		requestProjectSwitch(dir);
}

void EditorLayer::requestProjectSwitch(const std::filesystem::path& iDir) { m_pendingProjectSwitch = iDir; }

void EditorLayer::openProject(const std::filesystem::path& iDir) {
	const auto configFile = iDir / "owl_project.yml";
	if (!exists(configFile)) {
		OWL_CORE_ERROR("Open Project: No 'owl_project.yml' in '{}', the folder leaves the recent projects.",
					   iDir.string())
		m_settings.removeRecentProject(iDir);
		return;
	}
	if (m_project.isLoaded())
		closeProject();

	if (!m_project.loadFromFile(configFile)) {
		OWL_ERROR("Open Project: Cannot load '{}'.", configFile.string())
		return;
	}
	app::Application::get().addAssetDirectory({std::format("Project: {}", m_project.name), m_project.projectDirectory},
											  true);
	mountProjectExtensions();
	app::Application::get().getEngineContext().setSimulationSettings(m_project.simulation);
	script::ScriptEngine::setGcSettings(m_project.scriptGc);
	app::Application::get().getEngineContext().setAutosaveSettings(m_project.autosave);
	app::Application::get().getEngineContext().setNetworkRules(m_project.network);
	app::Application::get().getEngineContext().setNetworkGame(m_project.name,
															  network::getVersionNumber(m_project.getGameVersion()));
	std::ignore = app::Application::get().getEngineContext().loadActionMap(m_project.projectDirectory);
	std::ignore = app::Application::get().getEngineContext().loadLocalisation(m_project.projectDirectory);
	app::Application::get().getEngineContext().setDefaultHud(m_project.defaultHud);
	app::Application::get().getEngineContext().setDefaultHudTheme(m_project.defaultHudTheme);
	app::Application::get().getEngineContext().setModScreen(m_project.modScreen);
	app::Application::get().getExtensions().setRefusedPermissions(m_project.refusedModPermissions);
	app::Application::get().getExtensions().setNativePluginsAllowed(m_project.allowNativePlugins);
	loadGameSettings(m_project.name, m_project.projectDirectory);
	std::ignore = m_project.loadGamepadMappings();
	m_contentBrowser.attach();
	refreshWindowTitle();

	// Add to recent projects list.
	m_settings.pushRecentProject(iDir);
	if (offerProjectUpgrade())
		return;
	startProjectSession();
}

void EditorLayer::startProjectSession() {
	startProjectRecovery();
	if (restoreProjectSession())
		return;
	if (!m_project.firstScene.empty()) {
		const auto scenePath = m_project.projectDirectory / m_project.firstScene;
		if (exists(scenePath))
			openScene(scenePath);
	}
}

auto EditorLayer::offerProjectUpgrade() -> bool {
	if (!project_upgrade::needsScan(m_project.engineVersion))
		return false;
	auto plan = project_upgrade::scan(m_project.projectDirectory, m_project.engineVersion);
	if (!plan.hasWork() && !plan.isBlocked())
		return false;
	OWL_WARN("Upgrade: Project '{}' holds {} file(s) of an earlier format, {} of a newer Owl.", m_project.name,
			 plan.countOf(UpgradeState::Older), plan.countOf(UpgradeState::Newer))
	m_upgradePrompt.open(std::move(plan));
	return true;
}

void EditorLayer::handleUpgradeChoice(const panel::UpgradePrompt::Choice iChoice) {
	if (iChoice == panel::UpgradePrompt::Choice::None)
		return;
	if (iChoice == panel::UpgradePrompt::Choice::Upgrade) {
		if (const auto result = m_commands.execute("project.upgrade", {}, makeCommandContext()); result) {
			const auto backup = result->data.find("backup");
			m_toasts.push(gui::widgets::ToastKind::Success, "Project upgraded",
						  backup != result->data.end()
								  ? std::format("Backup: {}", std::get<std::string>(backup->second))
								  : std::string{});
		} else {
			m_toasts.push(gui::widgets::ToastKind::Error, "Project not upgraded", result.error().message);
		}
	}
	startProjectSession();
}

void EditorLayer::saveProject() {
	if (!m_project.isLoaded())
		return;
	if (getState() == State::Edit)
		saveCurrentScene();
	if (!m_project.saveToFile(m_project.projectDirectory / "owl_project.yml"))
		OWL_ERROR("Save Project: Cannot write the project file.")
}

void EditorLayer::saveProjectAs() {
	if (!m_project.isLoaded())
		return;
	const auto dest = platform::FileDialog::pickFolder();
	if (dest.empty())
		return;
	if (std::filesystem::weakly_canonical(dest) == std::filesystem::weakly_canonical(m_project.projectDirectory)) {
		OWL_CORE_WARN("Save Project As: The destination is the current project folder, nothing is copied.")
		return;
	}
	std::error_code ec;
	if (!exists(dest))
		create_directories(dest, ec);
	// Flush the current yml + active scene into the source tree before copying.
	if (getState() == State::Edit)
		saveCurrentScene();
	if (!m_project.saveToFile(m_project.projectDirectory / "owl_project.yml")) {
		OWL_ERROR("Save Project As: Cannot write the project file, copy aborted.")
		return;
	}
	std::filesystem::copy(m_project.projectDirectory, dest,
						  std::filesystem::copy_options::recursive | std::filesystem::copy_options::overwrite_existing,
						  ec);
	if (ec) {
		OWL_CORE_ERROR("Save Project As: Copy failed, {}.", ec.message())
		return;
	}
	requestProjectSwitch(dest);
}

void EditorLayer::mountProjectExtensions() {
	const auto sources = m_project.isLoaded() ? m_project.getEnabledExtensions() : std::vector<std::filesystem::path>{};
	app::Application::get().getExtensions().setNativePluginsAllowed(m_project.isLoaded() &&
																	m_project.allowNativePlugins);
	std::ignore = app::Application::get().setExtensionSources(sources);
	std::ignore = m_plugins.load(app::Application::get().getExtensions());
	installRenderStack();
}

void EditorLayer::closeProject() {
	if (!m_project.isLoaded())
		return;
	saveProjectSession();
	if (auto* playing = findPlayingSceneDocument(); playing != nullptr) {
		if (m_playDriver.isActive() && playing == mp_playDocument)
			finishBoundedPlay(/*iInterrupted=*/true);
		playing->onSceneStop();
	}
	m_recovery.autosave(m_documents);
	m_recovery.setDirectory({});
	// The documents hold the project's scenes, textures and framebuffers: none may outlive the project.
	m_pendingCloseDocId = core::UUID{0};
	m_deferredCloseIds.clear();
	m_deferredOpenPaths.clear();
	m_documents.clear();
	m_contentBrowser.detach();
	gui::FontPreviewCache::get().clear();
	auto& app = app::Application::get();
	app.getEngineContext().getScreenTransition().reset();
	std::ignore = app.setExtensionSources({});
	m_plugins.unload();
	app.removeAssetDirectory(m_project.projectDirectory);
	// These libraries key their assets by project-relative path: two projects both have a `tables/waves.owltable`.
	auto& context = app.getEngineContext();
	context.getDataTables().clear();
	context.getDialogues().clear();
	context.getSequences().clear();
	context.getBehaviourTrees().clear();
	context.getHudLibrary().clear();
	context.getHudThemeLibrary().clear();
	m_project = {};
	app.getEngineContext().setSimulationSettings(m_project.simulation);
	script::ScriptEngine::setGcSettings(m_project.scriptGc);
	app.getEngineContext().setAutosaveSettings(m_project.autosave);
	app.getEngineContext().setNetworkRules(m_project.network);
	app.getEngineContext().setNetworkGame(m_project.name, network::getVersionNumber(m_project.getGameVersion()));
	std::ignore = app.getEngineContext().loadActionMap({});
	app.getEngineContext().setLocalisation({});
	app.getEngineContext().setDefaultHud(m_project.defaultHud);
	app.getEngineContext().setDefaultHudTheme(m_project.defaultHudTheme);
	app.getEngineContext().setModScreen(m_project.modScreen);
	app.getExtensions().setRefusedPermissions(m_project.refusedModPermissions);
	app.getExtensions().setNativePluginsAllowed(m_project.allowNativePlugins);
	loadGameSettings(m_project.name, m_project.projectDirectory);
	newScene();
	m_contentBrowser.attach();
	refreshWindowTitle();
}

void EditorLayer::importScene() {
	if (!m_project.isLoaded())
		return;
	const auto filepath = platform::FileDialog::openFile("Owl Scene (*.owl)|owl\n");
	if (filepath.empty())
		return;
	// The content browser asks before replacing a scene of the same name, and the import is undoable.
	m_contentBrowser.importPaths({filepath}, m_project.projectDirectory / "scenes");
}

}// namespace owl::nest
