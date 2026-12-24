/**
 * @file HeadlessDocuments.cpp
 * @author Silmaen
 * @date 24/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "HeadlessDocuments.h"

#include "core/Log.h"

#include <platform/AtomicFile.h>
#include <platform/FileUtils.h>

#include <utility>

namespace owl::nest::session {

namespace {

// Width of a glyph of the canvas text without a font, as the editor measures it without a window.
constexpr float g_glyphWidth = 7.f;

}// namespace

HeadlessDocuments::HeadlessDocuments() = default;

HeadlessDocuments::~HeadlessDocuments() = default;

void HeadlessDocuments::setProjectDirectory(const std::filesystem::path& iProject) {
	if (iProject == m_project)
		return;
	m_project = iProject;
	m_sequences.clear();
	m_scripts.clear();
}

auto HeadlessDocuments::resolve(const std::filesystem::path& iPath) const -> std::filesystem::path {
	const auto path = iPath.is_relative() && !m_project.empty() ? m_project / iPath : iPath;
	return std::filesystem::weakly_canonical(std::filesystem::absolute(path));
}

auto HeadlessDocuments::openSoundCue(const std::filesystem::path& /*iPath*/) -> commands::SoundCueEditor* {
	return nullptr;
}

auto HeadlessDocuments::openLocalisation(const std::filesystem::path& /*iPath*/) -> commands::LocalisationEditor* {
	return nullptr;
}

auto HeadlessDocuments::openDataTable(const std::filesystem::path& /*iPath*/) -> commands::DataTableEditor* {
	return nullptr;
}

auto HeadlessDocuments::openDialogue(const std::filesystem::path& /*iPath*/) -> commands::DialogueEditor* {
	return nullptr;
}

auto HeadlessDocuments::openSequence(const std::filesystem::path& iPath) -> commands::SequenceEditor* {
	const auto path = resolve(iPath);
	if (const auto found = m_sequences.find(path); found != m_sequences.end())
		return &found->second;
	auto loaded = data::sequence::Sequence::loadFile(path);
	if (!loaded)
		return nullptr;
	return &m_sequences.try_emplace(path, path, std::move(*loaded)).first->second;
}

auto HeadlessDocuments::openBehaviourTree(const std::filesystem::path& /*iPath*/) -> commands::BehaviourTreeEditor* {
	return nullptr;
}

auto HeadlessDocuments::openVisualScript(const std::filesystem::path& iPath) -> commands::VisualScriptEditor* {
	const auto path = resolve(iPath);
	if (const auto found = m_scripts.find(path); found != m_scripts.end())
		return &found->second;
	if (!std::filesystem::exists(path))
		return nullptr;
	auto loaded = script::visual::deserialize(platform::fileToString(path), path.string());
	if (!loaded)
		return nullptr;
	return &m_scripts.try_emplace(path, path, std::move(*loaded)).first->second;
}

auto HeadlessDocuments::openHudTheme(const std::filesystem::path& /*iPath*/) -> commands::HudThemeEditor* {
	return nullptr;
}

auto HeadlessDocuments::openMaterial(const std::filesystem::path& /*iPath*/) -> commands::MaterialEditor* {
	return nullptr;
}

HeadlessDocuments::SequenceFile::SequenceFile(std::filesystem::path iPath, data::sequence::Sequence iSequence)
	: m_path{std::move(iPath)}, m_sequence{std::move(iSequence)} {}

auto HeadlessDocuments::SequenceFile::apply(data::sequence::Sequence iNext, const std::string& /*iDescription*/,
											const bool /*iMerge*/) -> bool {
	if (iNext.serializeToString() == m_sequence.serializeToString())
		return false;
	if (!iNext.saveToFile(m_path)) {
		OWL_WARN("HeadlessDocuments: Cannot write '{}'.", m_path.string())
		return false;
	}
	m_sequence = std::move(iNext);
	return true;
}

HeadlessDocuments::ScriptFile::ScriptFile(std::filesystem::path iPath, script::visual::VisualScript iScript)
	: m_path{std::move(iPath)}, m_script{std::move(iScript)} {}

auto HeadlessDocuments::ScriptFile::applyGraph(script::visual::VisualScript iNext, const std::string& /*iDescription*/,
											   const bool /*iMerge*/) -> bool {
	const auto text = script::visual::serialize(iNext);
	if (text == script::visual::serialize(m_script))
		return false;
	if (const auto written = platform::writeFileAtomic(m_path, text); !written) {
		OWL_WARN("HeadlessDocuments: Cannot write '{}': {}.", m_path.string(), platform::describe(written.error()))
		return false;
	}
	m_script = std::move(iNext);
	return true;
}

auto HeadlessDocuments::ScriptFile::measureText(const std::string_view iText) const -> float {
	return g_glyphWidth * static_cast<float>(iText.size());
}

}// namespace owl::nest::session
