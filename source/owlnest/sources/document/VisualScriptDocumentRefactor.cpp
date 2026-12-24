/**
 * @file VisualScriptDocumentRefactor.cpp
 * @author Silmaen
 * @date 15/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "VisualScriptDocument.h"
#include "VisualScriptDocumentSupport.h"

#include "../SnapshotCommand.h"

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
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <system_error>
#include <tuple>
#include <unordered_map>
#include <utility>
#include <vector>

namespace owl::nest {

using vsdetail::idList;
using vsdetail::idText;
using vsdetail::resultCount;
using vsdetail::resultNode;
using vsdetail::resultText;
using vsdetail::typeChecker;

auto VisualScriptDocument::measureText(const std::string_view iText) const -> float {
	if (ImGui::GetCurrentContext() == nullptr)
		return 7.f * static_cast<float>(iText.size());
	return ImGui::CalcTextSize(iText.data(), iText.data() + iText.size()).x;
}

auto VisualScriptDocument::groupNodes(const std::span<const core::UUID> iNodes, const std::string& iTitle)
		-> core::UUID {
	const auto result = sendCommand("vs.group", {{"nodes", idList(iNodes)}, {"title", iTitle}});
	return result ? resultNode(*result, "group") : core::UUID{0};
}

void VisualScriptDocument::setGroup(const vs::GraphGroup& iGroup) {
	std::ignore = sendCommand("vs.set_group", {{"group", idText(iGroup.id)},
											   {"title", iGroup.title},
											   {"color", iGroup.color},
											   {"position", math::vec2{iGroup.position[0], iGroup.position[1]}},
											   {"size", math::vec2{iGroup.size[0], iGroup.size[1]}},
											   {"merge", true}});
}

auto VisualScriptDocument::straightenNodes(const std::span<const core::UUID> iNodes) -> size_t {
	const auto result = sendCommand("vs.straighten", {{"nodes", idList(iNodes)}});
	return result ? resultCount(*result) : 0;
}

void VisualScriptDocument::check() {
	compileIfStale();
	m_checkResults = vs::checkTypes(m_script, typeChecker());
	m_checked = true;
}

auto VisualScriptDocument::groupEvents() -> size_t {
	const auto result = sendCommand("vs.group_events", {});
	return result ? resultCount(*result) : 0;
}

void VisualScriptDocument::removeGroup(const core::UUID iGroup, const bool iWithNodes) {
	std::ignore = sendCommand("vs.ungroup", {{"group", idText(iGroup)}, {"with_nodes", iWithNodes}});
}

auto VisualScriptDocument::collapseToFunction(const std::span<const core::UUID> iNodes) -> std::string {
	const auto result = sendCommand("vs.collapse_to_function", {{"nodes", idList(iNodes)}});
	if (!result)
		return {};
	m_view.setSelection({resultNode(*result)});
	return resultText(*result, "name");
}

auto VisualScriptDocument::moveFunctionToLibrary(const std::string& iName, const std::filesystem::path& iAssetDirectory,
												 const std::string& iLibrary) -> bool {
	if (!sendCommand("vs.move_function_to_library",
					 {{"name", iName}, {"library", iLibrary}, {"folder", iAssetDirectory.generic_string()}}))
		return false;
	m_libraryScanFrame = -1000;
	return true;
}

}// namespace owl::nest
