/**
 * @file VisualScriptDocument.cpp
 * @author Silmaen
 * @date 15/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "VisualScriptDocument.h"
#include "VisualScriptDocumentSupport.h"

#include "../SnapshotCommand.h"
#include "../commands/CommandRegistry.h"
#include "../commands/DocumentCommands.h"

#include "EditorLayer.h"
#include "codeEditor/LanguageDefinitions.h"
#include "core/Log.h"
#include "external/imgui_text_edit.h"

#include <app/Application.h>
#include <data/assets/pack/ExtensionRegistry.h>
#include <gui/IconFont.h>
#include <gui/UiLayer.h>
#include <gui/utils.h>
#include <gui/widgets/Badge.h>
#include <gui/widgets/Combo.h>
#include <gui/widgets/EmptyState.h>
#include <gui/widgets/IconButton.h>
#include <gui/widgets/Menu.h>
#include <gui/widgets/NodeStyle.h>
#include <gui/widgets/PropertyGrid.h>
#include <gui/widgets/SearchField.h>
#include <gui/widgets/SectionHeader.h>
#include <gui/widgets/Toggle.h>
#include <platform/AtomicFile.h>
#include <platform/FileUtils.h>
#include <script/ScriptTypeChecker.h>

OWL_DIAG_PUSH
OWL_DIAG_DISABLE_CLANG("-Wreserved-identifier")
#include <imgui.h>
#include <imgui_internal.h>
#include <imgui_stdlib.h>
OWL_DIAG_POP

#include <algorithm>
#include <array>
#include <cctype>
#include <charconv>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <filesystem>
#include <format>
#include <functional>
#include <iterator>
#include <limits>
#include <map>
#include <numeric>
#include <optional>
#include <ranges>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <system_error>
#include <tuple>
#include <unordered_map>
#include <utility>
#include <variant>
#include <vector>

namespace owl::nest {

using vsdetail::idText;
using vsdetail::parseUuid;
using vsdetail::resultNode;
using vsdetail::resultText;

VisualScriptDocument::VisualScriptDocument() { m_savedText = vs::serialize(m_script); }

VisualScriptDocument::~VisualScriptDocument() = default;

auto VisualScriptDocument::starterScript() -> vs::VisualScript {
	vs::VisualScript script;
	script.nodes.push_back({.id = core::UUID{}, .type = "event.on_create", .position = {0.f, 0.f}, .values = {}});
	script.nodes.push_back({.id = core::UUID{}, .type = "event.on_update", .position = {0.f, 160.f}, .values = {}});
	return script;
}

auto VisualScriptDocument::title() const -> std::string {
	return m_path.empty() ? std::string{"Untitled"} : m_path.filename().string();
}

auto VisualScriptDocument::isDirty() const -> bool { return vs::serialize(m_script) != m_savedText; }

auto VisualScriptDocument::recoverySnapshot() const -> std::optional<std::string> { return vs::serialize(m_script); }

auto VisualScriptDocument::restoreRecoverySnapshot(const std::string& iSnapshot) -> bool {
	auto script = vs::deserialize(iSnapshot, title());
	if (!script) {
		OWL_WARN("Recovery: Cannot restore the autosave of visual script '{}'.", title())
		return false;
	}
	m_script = std::move(*script);
	m_undo.clear();
	m_compileStale = true;
	m_view.requestFrameAll();
	return true;
}

auto VisualScriptDocument::fileContent() const -> std::optional<std::string> { return vs::serialize(m_script); }

void VisualScriptDocument::onHistoryApplied() { m_compileStale = true; }

void VisualScriptDocument::onWritten([[maybe_unused]] const std::filesystem::path& iPath) {
	m_savedText = vs::serialize(m_script);
	vs::clearLibraryCache();
}

auto VisualScriptDocument::loadFromFile(const std::filesystem::path& iPath) -> bool {
	auto script = vs::deserialize(platform::fileToString(iPath), iPath.string());
	if (!script) {
		OWL_WARN("VisualScriptDocument: '{}' is not a visual script.", iPath.string())
		return false;
	}
	m_script = std::move(*script);
	m_path = iPath;
	m_savedText = vs::serialize(m_script);
	resetHistory();
	m_compileStale = true;
	m_view.requestFrameAll();
	return true;
}

void VisualScriptDocument::onAttach(EditorLayer* iEditor) { NodeGraphDocument::onAttach(iEditor); }

auto VisualScriptDocument::commit(vs::VisualScript iNext, const std::string& iDescription, const bool iMerge) -> bool {
	if (iNext == m_script)
		return false;
	auto before = std::move(m_script);
	m_script = iNext;
	m_undo.push(mkUniq<SnapshotCommand<vs::VisualScript>>(std::move(before), std::move(iNext), iDescription, iMerge));
	m_compileStale = true;
	return true;
}

void VisualScriptDocument::compileIfStale() {
	if (!m_compileStale)
		return;
	m_compileStale = false;
	m_checked = false;
	auto compiled = vs::compile(m_script);
	m_diagnostics = compiled ? std::vector<vs::CompileDiagnostic>{} : compiled.error();
	if (!compiled)
		return;
	m_compiledLua = std::move(*compiled);
	if (auto debug = vs::compileForDebug(m_script); debug)
		m_nodeLines = std::move(debug->nodeLines);
	std::erase_if(m_breakpoints,
				  [this](const core::UUID iNode) -> bool { return m_script.findNode(iNode) == nullptr; });
	syncBreakpoints();
}

void VisualScriptDocument::syncBreakpoints() const {
	if (m_path.empty())
		return;
	std::vector<int> lines;
	for (const auto node: m_breakpoints)
		if (const auto found = m_nodeLines.find(node); found != m_nodeLines.end())
			lines.insert(lines.end(), found->second.begin(), found->second.end());
	script::ScriptDebugger::setBreakpoints(m_path.string(), lines);
}

void VisualScriptDocument::toggleBreakpoint(const core::UUID iNode) {
	if (m_script.findNode(iNode) == nullptr)
		return;
	if (m_breakpoints.erase(iNode) == 0)
		m_breakpoints.insert(iNode);
	compileIfStale();
	syncBreakpoints();
	auto view = m_view.getDebugView();
	view.breakpoints = m_breakpoints;
	m_view.setDebugView(std::move(view));
}

auto VisualScriptDocument::findNodeAtLine(const int iLine) -> std::optional<core::UUID> {
	compileIfStale();
	for (const auto& [node, lines]: m_nodeLines)
		if (std::ranges::contains(lines, iLine))
			return node;
	return std::nullopt;
}

void VisualScriptDocument::revealLine(const int iLine) {
	if (const auto node = findNodeAtLine(iLine); node.has_value()) {
		m_view.setSelection({*node});
		m_view.requestFocus(*node);
	}
}

void VisualScriptDocument::setDebugState(const std::vector<script::WatchValue>& iValues,
										 const std::optional<int> iStoppedLine) {
	VisualScriptDebugView view{.breakpoints = m_breakpoints, .stopped = std::nullopt, .values = {}, .entries = {}};
	for (const auto& value: iValues) {
		view.values.emplace(value.name, value.value);
		if (value.entries.empty())
			continue;
		auto& entries = view.entries[value.name];
		for (const auto& entry: value.entries) entries.emplace_back(entry.name, entry.value);
	}
	if (iStoppedLine.has_value())
		view.stopped = findNodeAtLine(*iStoppedLine);
	m_view.setDebugView(std::move(view));
}

namespace {

OWL_DIAG_PUSH
OWL_DIAG_DISABLE_CLANG("-Wweak-vtables")
// The documents a command of a script without an editor reaches: that script alone.
class LoneScriptHost final : public commands::DocumentHost {
public:
	explicit LoneScriptHost(commands::VisualScriptEditor& iScript) : m_script{iScript} {}
	auto openSoundCue(const std::filesystem::path& /*iPath*/) -> commands::SoundCueEditor* override { return nullptr; }
	auto openLocalisation(const std::filesystem::path& /*iPath*/) -> commands::LocalisationEditor* override {
		return nullptr;
	}
	auto openDataTable(const std::filesystem::path& /*iPath*/) -> commands::DataTableEditor* override {
		return nullptr;
	}
	auto openDialogue(const std::filesystem::path& /*iPath*/) -> commands::DialogueEditor* override { return nullptr; }
	auto openSequence(const std::filesystem::path& /*iPath*/) -> commands::SequenceEditor* override { return nullptr; }
	auto openBehaviourTree(const std::filesystem::path& /*iPath*/) -> commands::BehaviourTreeEditor* override {
		return nullptr;
	}
	auto openVisualScript(const std::filesystem::path& /*iPath*/) -> commands::VisualScriptEditor* override {
		return &m_script;
	}
	auto openHudTheme(const std::filesystem::path& /*iPath*/) -> commands::HudThemeEditor* override { return nullptr; }
	auto openMaterial(const std::filesystem::path& /*iPath*/) -> commands::MaterialEditor* override { return nullptr; }

private:
	commands::VisualScriptEditor& m_script;
};
OWL_DIAG_POP

}// namespace

auto VisualScriptDocument::sendCommand(const std::string_view iName, commands::CommandArgs iArgs)
		-> std::optional<commands::CommandResult> {
	if (mp_editorLayer != nullptr && !m_path.empty()) {
		iArgs.set("path", m_path.generic_string());
		auto result = mp_editorLayer->execute(iName, iArgs, commands::CommandSource::Gesture);
		if (!result)
			return std::nullopt;
		return std::move(*result);
	}
	// Without an editor, or before its first save, the same command edits this document alone.
	static const commands::CommandRegistry registry;
	LoneScriptHost host{*this};
	commands::CommandContext context;
	context.documents = &host;
	iArgs.set("path", m_path.empty() ? std::string{"untitled.owlvs"} : m_path.generic_string());
	auto result = registry.execute(iName, iArgs, context);
	if (!result)
		return std::nullopt;
	return std::move(*result);
}

auto VisualScriptDocument::addNode(const std::string& iType, const std::array<float, 2> iPosition,
								   const std::optional<VisualScriptPinRef>& iLinkFrom) -> core::UUID {
	commands::CommandArgs args{{"type", iType}, {"position", math::vec2{iPosition[0], iPosition[1]}}};
	if (iLinkFrom.has_value()) {
		args.set("link_node", std::format("{}", static_cast<uint64_t>(iLinkFrom->node)));
		args.set("link_pin", iLinkFrom->pin);
		args.set("link_output", iLinkFrom->output);
	}
	const auto result = sendCommand("vs.add_node", std::move(args));
	if (!result) {
		OWL_WARN("VisualScriptDocument: Cannot add a node '{}'.", iType)
		return core::UUID{0};
	}
	const auto id = resultNode(*result);
	m_view.setSelection({id});
	return id;
}

void VisualScriptDocument::deleteNodes(const std::span<const core::UUID> iNodes) {
	std::string nodes;
	for (const auto id: iNodes) nodes += std::format("{}{}", nodes.empty() ? "" : ",", static_cast<uint64_t>(id));
	std::ignore = sendCommand("vs.remove_nodes", {{"nodes", nodes}});
}

void VisualScriptDocument::setPinSplit(const core::UUID iNode, const std::string& iGroup, const bool iSplit) {
	std::ignore = sendCommand("vs.split_pin", {{"node", idText(iNode)}, {"pin", iGroup}, {"split", iSplit}});
}

auto VisualScriptDocument::copyNodes(const std::span<const core::UUID> iNodes) const -> std::string {
	vs::VisualScript part;
	const std::set<uint64_t> ids(iNodes.begin(), iNodes.end());
	for (const auto& node: m_script.nodes) {
		if (!ids.contains(node.id))
			continue;
		part.nodes.push_back(node);
		if (const auto name = node.values.find("variable"); name != node.values.end())
			if (const auto* variable = m_script.findVariable(name->second);
				variable != nullptr && part.findVariable(variable->name) == nullptr)
				part.variables.push_back(*variable);
	}
	for (const auto& link: m_script.links)
		if (ids.contains(link.fromNode) && ids.contains(link.toNode))
			part.links.push_back(link);
	return vs::serialize(part);
}

auto VisualScriptDocument::pasteNodes(const std::string& iText, const std::array<float, 2> iOffset)
		-> std::vector<core::UUID> {
	const auto result = sendCommand("vs.paste", {{"text", iText}, {"offset", math::vec2{iOffset[0], iOffset[1]}}});
	if (!result)
		return {};
	std::vector<core::UUID> pasted;
	for (const auto part: std::string_view{resultText(*result, "nodes")} | std::views::split(','))
		pasted.push_back(parseUuid(std::string_view{part.begin(), part.end()}));
	m_view.setSelection(pasted);
	return pasted;
}

}// namespace owl::nest
