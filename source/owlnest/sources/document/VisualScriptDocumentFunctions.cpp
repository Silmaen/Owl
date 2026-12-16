/**
 * @file VisualScriptDocumentFunctions.cpp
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

using vsdetail::assetDirectoryOf;
using vsdetail::typedCombo;
using vsdetail::TypedItem;
using vsdetail::valueOf;

auto VisualScriptDocument::ensureCustomEvent(const std::string& iFunction) -> core::UUID {
	for (const auto& node: m_script.nodes) {
		if (node.type == "event.custom" && valueOf(node, "function") == iFunction) {
			m_view.setSelection({node.id});
			m_view.requestFocus(node.id);
			return node.id;
		}
	}
	const auto center = m_view.getViewCenter();
	const auto id = addNode("event.custom", {center[0] - 80.f, center[1] - 30.f});
	setNodeValue(id, "function", iFunction);
	m_view.requestFocus(id);
	return id;
}

auto VisualScriptDocument::prepareSceneGraph(const std::filesystem::path& iSceneFile)
		-> std::optional<std::pair<std::filesystem::path, std::string>> {
	if (!app::Application::instanced())
		return std::nullopt;
	for (const auto& [title, directory]: app::Application::get().getAssetDirectories()) {
		const auto relative = iSceneFile.lexically_relative(directory);
		if (relative.empty() || *relative.begin() == "..")
			continue;
		const std::string_view suffix = iSceneFile.extension() == ".owlhud" ? "_hud" : "";
		const auto asset =
				std::format("scripts/{}{}{}", iSceneFile.stem().string(), suffix, vs::g_VisualScriptExtension);
		const auto file = directory / asset;
		std::error_code error;
		std::filesystem::create_directories(file.parent_path(), error);
		if (!exists(file) && !platform::writeFileAtomic(file, vs::serialize(starterScript()))) {
			OWL_WARN("VisualScriptDocument: Cannot write '{}'.", file.string())
			return std::nullopt;
		}
		return std::pair{file, asset};
	}
	OWL_WARN("VisualScriptDocument: '{}' is in no asset folder, save it in the project first.", iSceneFile.string())
	return std::nullopt;
}

auto VisualScriptDocument::addFunction(const bool iMacro) -> std::string {
	auto next = m_script;
	std::string name = iMacro ? "macro" : "function";
	const std::string base = name;
	for (uint32_t counter = 2; next.findFunction(name) != nullptr; ++counter)
		name = std::format("{}_{}", base, counter);
	next.functions.push_back(
			{.name = name,
			 .inputs = {},
			 .outputs = {},
			 .macro = iMacro,
			 .exits = iMacro ? std::vector<std::string>{"Then", "Else"} : std::vector<std::string>{"Then"},
			 .exported = false,
			 .category = {},
			 .pure = false});
	const auto center = m_view.getViewCenter();
	const vs::GraphNode entry{.id = core::UUID{},
							  .type = "func.entry",
							  .position = {center[0] - 220.f, center[1]},
							  .values = {{"function", name}}};
	vs::GraphNode ret{.id = core::UUID{},
					  .type = "func.return",
					  .position = {center[0] + 80.f, center[1]},
					  .values = {{"function", name}}};
	if (iMacro)
		ret.values["exit"] = "Then";
	next.links.push_back({.fromNode = entry.id, .fromPin = "Then", .toNode = ret.id, .toPin = "Exec", .waypoints = {}});
	next.nodes.push_back(entry);
	next.nodes.push_back(std::move(ret));
	commit(std::move(next), iMacro ? "Add Macro" : "Add Function");
	m_view.setSelection({entry.id});
	return name;
}

void VisualScriptDocument::removeFunction(const std::string& iName) {
	auto next = m_script;
	std::erase_if(next.functions, [&](const vs::GraphFunction& iFunction) -> bool { return iFunction.name == iName; });
	std::vector<core::UUID> doomed;
	for (const auto& node: next.nodes)
		if (node.type.starts_with("func.") && valueOf(node, "function") == iName && valueOf(node, "library").empty())
			doomed.push_back(node.id);
	for (const auto id: doomed) next.removeNode(id);
	commit(std::move(next), "Remove Function");
}

void VisualScriptDocument::renameFunction(const std::string& iName, const std::string& iNewName) {
	if (iName == iNewName || m_script.findFunction(iNewName) != nullptr)
		return;
	auto next = m_script;
	for (auto& function: next.functions)
		if (function.name == iName)
			function.name = iNewName;
	for (auto& node: next.nodes)
		if (node.type.starts_with("func.") && valueOf(node, "function") == iName && valueOf(node, "library").empty())
			node.values["function"] = iNewName;
	commit(std::move(next), "Rename Function", true);
}

namespace {

void renameFunctionLinks(vs::VisualScript& ioScript, const std::string& iName,
						 const std::map<std::string, std::string>& iInputs,
						 const std::map<std::string, std::string>& iOutputs) {
	for (auto& link: ioScript.links) {
		const auto* from = ioScript.findNode(link.fromNode);
		const auto* to = ioScript.findNode(link.toNode);
		const auto named = [&iName](const vs::GraphNode* iNode, const char* iType) -> bool {
			return iNode != nullptr && iNode->type == iType && valueOf(*iNode, "function") == iName &&
				   valueOf(*iNode, "library").empty();
		};
		if (((named(from, "func.call") || named(from, "func.pure")) && iOutputs.contains(link.fromPin)))
			link.fromPin = iOutputs.at(link.fromPin);
		if ((named(from, "func.entry") && iInputs.contains(link.fromPin)))
			link.fromPin = iInputs.at(link.fromPin);
		if (((named(to, "func.call") || named(to, "func.pure")) && iInputs.contains(link.toPin)))
			link.toPin = iInputs.at(link.toPin);
		if ((named(to, "func.return") && iOutputs.contains(link.toPin)))
			link.toPin = iOutputs.at(link.toPin);
	}
}

void eraseDanglingFunctionLinks(vs::VisualScript& ioScript) {
	std::erase_if(ioScript.links, [&ioScript](const vs::GraphLink& iLink) -> bool {
		for (const auto& [nodeId, pinName, output]:
			 {std::tuple{iLink.fromNode, iLink.fromPin, true}, std::tuple{iLink.toNode, iLink.toPin, false}}) {
			const auto* node = ioScript.findNode(nodeId);
			if (node == nullptr || !node->type.starts_with("func."))
				continue;
			const auto pins = vs::getNodePins(ioScript, *node);
			const auto& side = output ? pins.outputs : pins.inputs;
			if (std::ranges::find(side, pinName, &vs::PinSpec::name) == side.end())
				return true;
		}
		return false;
	});
}

}// namespace

void VisualScriptDocument::setFunction(const std::string& iName, vs::GraphFunction iFunction, const bool iMerge) {
	auto next = m_script;
	const auto found = std::ranges::find(next.functions, iName, &vs::GraphFunction::name);
	if (found == next.functions.end())
		return;
	iFunction.name = iName;
	if (iFunction.exits.empty())
		iFunction.exits = {"Then"};
	// A pin renamed in place keeps its links and the returns their exit.
	std::map<std::string, std::string> inputs;
	std::map<std::string, std::string> outputs;
	const auto renames = [](const auto& iBefore, const auto& iAfter, auto&& iKey,
							std::map<std::string, std::string>& oMap) -> void {
		if (iBefore.size() != iAfter.size())
			return;
		for (size_t i = 0; i < iBefore.size(); ++i)
			if (iKey(iBefore[i]) != iKey(iAfter[i]))
				oMap[iKey(iBefore[i])] = iKey(iAfter[i]);
	};
	const auto parameterName = [](const vs::GraphParameter& iParameter) -> std::string { return iParameter.name; };
	const auto exitName = [](const std::string& iExit) -> std::string { return iExit; };
	renames(found->inputs, iFunction.inputs, parameterName, inputs);
	renames(found->outputs, iFunction.outputs, parameterName, outputs);
	renames(found->exits, iFunction.exits, exitName, outputs);
	renameFunctionLinks(next, iName, inputs, outputs);
	for (auto& node: next.nodes)
		if (node.type == "func.return" && valueOf(node, "function") == iName && outputs.contains(valueOf(node, "exit")))
			node.values["exit"] = outputs.at(valueOf(node, "exit"));
	*found = std::move(iFunction);
	eraseDanglingFunctionLinks(next);
	for (auto& node: next.nodes)
		if (node.type == "func.return" && valueOf(node, "function") == iName && found->exits.size() > 1 &&
			!std::ranges::contains(found->exits, valueOf(node, "exit")))
			node.values["exit"] = found->exits.front();
	commit(std::move(next), "Edit Function", iMerge);
}

auto VisualScriptDocument::addCustomNode() -> std::string {
	auto next = m_script;
	std::string name = "custom";
	for (uint32_t counter = 2; next.findCustomNode(name) != nullptr || next.findFunction(name) != nullptr; ++counter)
		name = std::format("custom_{}", counter);
	next.customNodes.push_back({.name = name,
								.title = "Custom",
								.inputs = {{.name = "value", .type = vs::PinType::Number}},
								.outputs = {{.name = "result", .type = vs::PinType::Number}},
								.code = "return value",
								.pure = true});
	const auto center = m_view.getViewCenter();
	const vs::GraphNode call{.id = core::UUID{},
							 .type = "custom.pure",
							 .position = {center[0] - 60.f, center[1] - 30.f},
							 .values = {{"custom", name}}};
	next.nodes.push_back(call);
	commit(std::move(next), "Add Custom Node");
	m_view.setSelection({call.id});
	return name;
}

void VisualScriptDocument::removeCustomNode(const std::string& iName) {
	auto next = m_script;
	std::erase_if(next.customNodes, [&](const vs::CustomNode& iCustom) -> bool { return iCustom.name == iName; });
	std::vector<core::UUID> doomed;
	for (const auto& node: next.nodes)
		if (node.type.starts_with("custom.") && valueOf(node, "custom") == iName)
			doomed.push_back(node.id);
	for (const auto id: doomed) next.removeNode(id);
	commit(std::move(next), "Remove Custom Node");
}

void VisualScriptDocument::renameCustomNode(const std::string& iName, const std::string& iNewName) {
	if (iName == iNewName || m_script.findCustomNode(iNewName) != nullptr || m_script.findFunction(iNewName) != nullptr)
		return;
	auto next = m_script;
	for (auto& custom: next.customNodes)
		if (custom.name == iName)
			custom.name = iNewName;
	for (auto& node: next.nodes)
		if (node.type.starts_with("custom.") && valueOf(node, "custom") == iName)
			node.values["custom"] = iNewName;
	commit(std::move(next), "Rename Custom Node", true);
}

void VisualScriptDocument::setCustomNode(const std::string& iName, vs::CustomNode iCustom, const bool iMerge) {
	auto next = m_script;
	const auto found = std::ranges::find(next.customNodes, iName, &vs::CustomNode::name);
	if (found == next.customNodes.end())
		return;
	iCustom.name = iName;
	const auto renamed = [](const std::vector<vs::GraphParameter>& iBefore,
							const std::vector<vs::GraphParameter>& iAfter) -> std::map<std::string, std::string> {
		std::map<std::string, std::string> out;
		if (iBefore.size() == iAfter.size())
			for (size_t i = 0; i < iBefore.size(); ++i)
				if (iBefore[i].name != iAfter[i].name)
					out[iBefore[i].name] = iAfter[i].name;
		return out;
	};
	const auto inputs = renamed(found->inputs, iCustom.inputs);
	const auto outputs = renamed(found->outputs, iCustom.outputs);
	const auto isCall = [&iName](const vs::GraphNode* iNode) -> bool {
		return iNode != nullptr && iNode->type.starts_with("custom.") && valueOf(*iNode, "custom") == iName;
	};
	for (auto& link: next.links) {
		if (isCall(next.findNode(link.fromNode)) && outputs.contains(link.fromPin))
			link.fromPin = outputs.at(link.fromPin);
		if (isCall(next.findNode(link.toNode)) && inputs.contains(link.toPin))
			link.toPin = inputs.at(link.toPin);
	}
	for (auto& node: next.nodes)
		if (isCall(&node)) {
			node.type = iCustom.pure ? "custom.pure" : "custom.call";
			for (const auto& [before, after]: inputs)
				if (const auto value = node.values.extract(before); !value.empty())
					node.values[after] = value.mapped();
		}
	*found = std::move(iCustom);
	std::erase_if(next.links, [&](const vs::GraphLink& iLink) -> bool {
		for (const auto& [nodeId, pinName, output]:
			 {std::tuple{iLink.fromNode, iLink.fromPin, true}, std::tuple{iLink.toNode, iLink.toPin, false}}) {
			const auto* node = next.findNode(nodeId);
			if (!isCall(node))
				continue;
			const auto pins = vs::getNodePins(next, *node);
			const auto& side = output ? pins.outputs : pins.inputs;
			if (std::ranges::find(side, pinName, &vs::PinSpec::name) == side.end())
				return true;
		}
		return false;
	});
	commit(std::move(next), "Edit Custom Node", iMerge);
}

void VisualScriptDocument::renderCustomNodeProperties(const vs::CustomNode& iCustom) {
	if (gui::widgets::beginProperties("##custom")) {
		auto name = iCustom.name;
		gui::widgets::propertyLabel("Name", "Lua name of the function; renaming updates its nodes.");
		if (ImGui::InputText("##name", &name, ImGuiInputTextFlags_EnterReturnsTrue) && vs::isValidName(name))
			renameCustomNode(iCustom.name, name);
		std::ignore = gui::widgets::propertyReset(false);
		auto edited = iCustom;
		gui::widgets::propertyLabel("Title", "Title shown on the node.");
		if (ImGui::InputText("##title", &edited.title))
			setCustomNode(iCustom.name, edited, true);
		std::ignore = gui::widgets::propertyReset(false);
		gui::widgets::propertyLabel("Pure", "No execution pins: runs where its outputs are read.");
		if (gui::widgets::toggle("##pure", &edited.pure))
			setCustomNode(iCustom.name, edited);
		std::ignore = gui::widgets::propertyReset(false);
		gui::widgets::endProperties();
	}
	ImGui::PushID("inputs");
	if (auto inputs = renderParameters("Inputs", iCustom.inputs, "value", "Add Input"); inputs.has_value()) {
		auto edited = iCustom;
		edited.inputs = std::move(*inputs);
		setCustomNode(iCustom.name, edited);
	}
	ImGui::PopID();
	ImGui::PushID("outputs");
	if (auto outputs = renderParameters("Outputs", iCustom.outputs, "result", "Add Output"); outputs.has_value()) {
		auto edited = iCustom;
		edited.outputs = std::move(*outputs);
		setCustomNode(iCustom.name, edited);
	}
	ImGui::PopID();
	if (gui::widgets::subHeader("Lua", true)) {
		auto edited = iCustom;
		gui::UiLayer::pushTextStyle(gui::TextStyle::Code);
		if (ImGui::InputTextMultiline("##code", &edited.code,
									  {ImGui::GetContentRegionAvail().x, ImGui::GetTextLineHeight() * 10.f},
									  ImGuiInputTextFlags_AllowTabInput))
			setCustomNode(iCustom.name, edited, true);
		gui::UiLayer::popTextStyle();
		ImGui::TextDisabled("The inputs are its parameters; return the outputs in order.");
	}
	gui::widgets::endSection();
}

void VisualScriptDocument::renderCustomNodes() {
	std::optional<std::string> removed;
	for (size_t i = 0; i < m_script.customNodes.size(); ++i) {
		ImGui::PushID(static_cast<int>(i));
		const auto custom = m_script.customNodes[i];
		const auto section = gui::widgets::sectionHeader(
				custom.title.empty() ? custom.name.c_str() : custom.title.c_str(), "vs_node_call", true, false);
		if (ImGui::BeginDragDropSource()) {
			const auto payload = std::format("{}|{}", custom.pure ? "custom.pure" : "custom.call", custom.name);
			ImGui::SetDragDropPayload(g_VisualScriptNodePayload, payload.data(), payload.size());
			ImGui::Text("%s %s", gui::icon::code, custom.name.c_str());
			ImGui::EndDragDropSource();
		}
		if (section.menuClicked)
			ImGui::OpenPopup("##customMenu");
		if (ImGui::BeginPopup("##customMenu")) {
			gui::widgets::menuHeader(custom.name.c_str(), "Custom Node");
			if (gui::widgets::menuItem({.glyph = gui::icon::trash2, .label = "Remove", .danger = true}))
				removed = custom.name;
			ImGui::EndPopup();
		}
		if (section.open)
			renderCustomNodeProperties(custom);
		ImGui::PopID();
	}
	if (removed.has_value())
		removeCustomNode(*removed);
	if (m_script.customNodes.empty())
		std::ignore = gui::widgets::emptyState(gui::icon::code, "No custom node",
											   "A custom node runs Lua you write, with the pins you give it.");
	ImGui::Spacing();
	if (gui::widgets::button("##addCustom", {.glyph = gui::icon::plus,
											 .label = "Add Custom Node",
											 .tooltip = "Add Custom Node",
											 .description = "Typed inputs and outputs, a Lua body.",
											 .width = ImGui::GetContentRegionAvail().x}))
		std::ignore = addCustomNode();
}

auto VisualScriptDocument::renderParameters(const char* iTitle, const std::vector<vs::GraphParameter>& iParameters,
											const std::string& iAddName, const char* iAddLabel)
		-> std::optional<std::vector<vs::GraphParameter>> {
	static constexpr std::array g_parameterTypes{vs::PinType::Number,    vs::PinType::Integer, vs::PinType::Boolean,
												 vs::PinType::String,    vs::PinType::Entity,  vs::PinType::Vector2,
												 vs::PinType::Vector3,   vs::PinType::Color,   vs::PinType::Table,
												 vs::PinType::Transform, vs::PinType::Matrix,  vs::PinType::Any};
	if (!gui::widgets::subHeader(iTitle, true))
		return std::nullopt;
	std::optional<std::vector<vs::GraphParameter>> result;
	std::optional<size_t> erased;
	for (size_t i = 0; i < iParameters.size(); ++i) {
		ImGui::PushID(static_cast<int>(i));
		auto edited = iParameters;
		ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x * 0.45f);
		if (ImGui::InputText("##name", &edited[i].name, ImGuiInputTextFlags_EnterReturnsTrue) &&
			vs::isValidName(edited[i].name))
			result = edited;
		ImGui::SameLine();
		ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x - ImGui::GetFrameHeight() - 4.f);
		std::vector<TypedItem> types;
		std::optional<size_t> current;
		for (const auto type: g_parameterTypes) {
			if (type == iParameters[i].type)
				current = types.size();
			types.push_back({.label = std::string{getPinTypeName(type)}, .type = type});
		}
		if (const auto picked = typedCombo("##type", types, current); picked.has_value()) {
			edited[i].type = g_parameterTypes[*picked];
			result = edited;
		}
		ImGui::SameLine();
		if (gui::widgets::iconButton("##remove", {.glyph = gui::icon::x, .tooltip = "Remove"}))
			erased = i;
		ImGui::PopID();
	}
	if (erased.has_value()) {
		auto edited = iParameters;
		edited.erase(edited.begin() + static_cast<std::ptrdiff_t>(*erased));
		result = std::move(edited);
	}
	if (gui::widgets::button("##add", {.glyph = gui::icon::plus, .label = iAddLabel})) {
		auto edited = iParameters;
		std::string name = iAddName;
		for (uint32_t counter = 2; std::ranges::contains(edited, name, &vs::GraphParameter::name); ++counter)
			name = std::format("{}_{}", iAddName, counter);
		edited.push_back({.name = name, .type = vs::PinType::Number});
		result = std::move(edited);
	}
	return result;
}

void VisualScriptDocument::renderFunctionEntries(
		const std::function<void(const std::string&, const std::string&, const vs::NodeType&)>& iItem) const {
	const auto* call = vs::findNodeType("func.call");
	const auto* pure = vs::findNodeType("func.pure");
	const auto* ret = vs::findNodeType("func.return");
	if (call == nullptr || pure == nullptr || ret == nullptr)
		return;
	const auto folder = [](const vs::GraphFunction& iFunction) -> std::string {
		return iFunction.category.empty() ? std::string{} : iFunction.category + " / ";
	};
	for (const auto& function: m_script.functions) {
		const auto& type = function.pure ? *pure : *call;
		iItem(std::format("{}|{}", type.id, function.name), std::format("{}Call {}", folder(function), function.name),
			  type);
		iItem(std::format("func.return|{}", function.name),
			  std::format("{}Return from {}", folder(function), function.name), *ret);
	}
	for (const auto& custom: m_script.customNodes)
		if (const auto* type = vs::findNodeType(custom.pure ? "custom.pure" : "custom.call"); type != nullptr)
			iItem(std::format("{}|{}", type->id, custom.name), custom.title.empty() ? custom.name : custom.title,
				  *type);
	for (const auto& library: m_libraries) {
		const auto file = std::filesystem::path{library.path}.stem().string();
		for (const auto& function: library.functions) {
			const auto& type = function.pure ? *pure : *call;
			iItem(std::format("{}|{}|{}", type.id, function.name, library.path),
				  std::format("{} / {}{}", file, folder(function), function.name), type);
		}
	}
	for (const auto& module: m_luaModules) {
		const auto file = module.module.substr(module.module.rfind('.') + 1);
		for (const auto& function: module.functions)
			if (const auto* type = vs::findNodeType(function.pure ? "lua.pure" : "lua.call"); type != nullptr)
				iItem(std::format("{}|{}|{}", type->id, module.module, function.name),
					  std::format("{} / {}", file, function.name), *type);
	}
}

void VisualScriptDocument::refreshLibraries() {
	if (!app::Application::instanced() || ImGui::GetFrameCount() - m_libraryScanFrame < 180)
		return;
	m_libraryScanFrame = ImGui::GetFrameCount();
	std::vector<LibraryEntry> libraries;
	std::vector<LuaModuleEntry> modules;
	std::error_code error;
	const auto& extensions = app::Application::get().getExtensions();
	for (const auto& [title, directory]: app::Application::get().getAssetDirectories()) {
		for (const auto& entry: std::filesystem::recursive_directory_iterator(directory, error)) {
			// The packs of extensions/ are read below, at the paths their mounted assets have.
			if (const auto relative = entry.path().lexically_relative(directory);
				!extensions.isEmpty() && !relative.empty() && *relative.begin() == "extensions")
				continue;
			if (entry.is_regular_file() && entry.path().extension() == ".lua") {
				auto functions = vs::parseLuaFunctions(platform::fileToString(entry.path()));
				if (functions.empty())
					continue;
				auto module = entry.path().lexically_relative(directory).replace_extension().generic_string();
				std::ranges::replace(module, '/', '.');
				modules.push_back({.module = std::move(module), .functions = std::move(functions)});
				continue;
			}
			if (!entry.is_regular_file() || entry.path().extension() != vs::g_VisualScriptExtension ||
				std::filesystem::equivalent(entry.path(), m_path, error))
				continue;
			const auto text = platform::fileToString(entry.path());
			const auto graph = vs::deserialize(text, entry.path().string());
			if (!graph || graph->functions.empty())
				continue;
			libraries.push_back({.path = entry.path().lexically_relative(directory).generic_string(),
								 .functions = graph->functions});
		}
	}
	for (const auto& [id, path]: extensions.findEntries(".lua")) {
		const auto bytes = extensions.readEntry(path);
		const std::string text = bytes ? std::string{bytes->begin(), bytes->end()} : std::string{};
		auto functions = vs::parseLuaFunctions(text);
		if (functions.empty())
			continue;
		auto module = std::filesystem::path{path}.replace_extension().generic_string();
		std::ranges::replace(module, '/', '.');
		std::erase_if(modules, [&module](const LuaModuleEntry& iEntry) -> bool { return iEntry.module == module; });
		modules.push_back({.module = std::move(module), .functions = std::move(functions)});
	}
	for (const auto& [id, path]: extensions.findEntries(std::string{vs::g_VisualScriptExtension})) {
		const auto bytes = extensions.readEntry(path);
		const std::string text = bytes ? std::string{bytes->begin(), bytes->end()} : std::string{};
		const auto graph = vs::deserialize(text, path);
		if (!graph || graph->functions.empty())
			continue;
		std::erase_if(libraries, [&path](const LibraryEntry& iEntry) -> bool { return iEntry.path == path; });
		libraries.push_back({.path = path, .functions = graph->functions});
	}
	m_libraries = std::move(libraries);
	m_luaModules = std::move(modules);
}

void VisualScriptDocument::setFunctionPure(const std::string& iName, const bool iPure) {
	auto next = m_script;
	const auto found = std::ranges::find(next.functions, iName, &vs::GraphFunction::name);
	if (found == next.functions.end() || found->macro)
		return;
	found->pure = iPure;
	std::set<uint64_t> calls;
	for (auto& node: next.nodes)
		if ((node.type == "func.call" || node.type == "func.pure") && valueOf(node, "function") == iName &&
			valueOf(node, "library").empty()) {
			node.type = iPure ? "func.pure" : "func.call";
			calls.insert(static_cast<uint64_t>(node.id));
		}
	// A pure call has no execution pins: the links of its old ones go.
	std::erase_if(next.links, [&](const vs::GraphLink& iLink) -> bool {
		const auto touches = [&](const core::UUID iNode, const std::string& iPin) -> bool {
			if (!calls.contains(static_cast<uint64_t>(iNode)))
				return false;
			const auto* node = next.findNode(iNode);
			const auto pins = vs::getNodePins(next, *node);
			const auto has = [&iPin](const std::vector<vs::PinSpec>& iPins) -> bool {
				return std::ranges::any_of(iPins,
										   [&iPin](const vs::PinSpec& iSpec) -> bool { return iSpec.name == iPin; });
			};
			return !has(pins.inputs) && !has(pins.outputs);
		};
		return touches(iLink.fromNode, iLink.fromPin) || touches(iLink.toNode, iLink.toPin);
	});
	commit(std::move(next), iPure ? "Make Function Pure" : "Make Function Not Pure");
}

void VisualScriptDocument::focusFunctionEntry(const std::string& iName) {
	for (const auto& node: m_script.nodes)
		if (node.type == "func.entry" && valueOf(node, "function") == iName) {
			m_view.setSelection({node.id});
			m_view.requestFocus(node.id);
		}
}

void VisualScriptDocument::renderFunctionMenu(const vs::GraphFunction& iFunction,
											  std::optional<std::string>& ioRemoved) {
	gui::widgets::menuHeader(iFunction.name.c_str(), iFunction.macro ? "Macro" : "Function");
	if (gui::widgets::menuItem({.glyph = gui::icon::focus, .label = "Go to Entry"}))
		focusFunctionEntry(iFunction.name);
	if (!iFunction.macro && app::Application::instanced() && !app::Application::get().getAssetDirectories().empty() &&
		ImGui::BeginMenu(std::format("{} Move to Library", gui::icon::bookOpen).c_str())) {
		if (m_libraryTarget.empty())
			m_libraryTarget = std::format("scripts/lib/{}.owlvs", m_path.stem().string() + "_lib");
		ImGui::SetNextItemWidth(260.f);
		ImGui::InputText("##libraryPath", &m_libraryTarget);
		ImGui::TextDisabled("Asset path of the library graph; any graph calls its functions.");
		if (gui::widgets::button("##moveLibrary", {.glyph = gui::icon::bookOpen, .label = "Move", .width = -1.f}) &&
			moveFunctionToLibrary(iFunction.name, assetDirectoryOf(m_path), m_libraryTarget))
			ImGui::CloseCurrentPopup();
		ImGui::EndMenu();
	}
	if (gui::widgets::menuItem({.glyph = gui::icon::trash2, .label = "Remove", .danger = true}))
		ioRemoved = iFunction.name;
}

void VisualScriptDocument::renderFunctionProperties(const vs::GraphFunction& iFunction) {
	if (gui::widgets::beginProperties("##function")) {
		auto name = iFunction.name;
		gui::widgets::propertyLabel("Name", "Name of the function; renaming updates its nodes.");
		if (ImGui::InputText("##name", &name, ImGuiInputTextFlags_EnterReturnsTrue) && vs::isValidName(name))
			renameFunction(iFunction.name, name);
		std::ignore = gui::widgets::propertyReset(false);
		if (auto exported = iFunction.exported;
			!iFunction.macro &&
			gui::widgets::propertyBool("Exported", exported, false,
									   "A global function the engine calls by its name and reads the "
									   "results of: a dialogue condition, a HUD callback.")) {
			auto edited = iFunction;
			edited.exported = exported;
			setFunction(iFunction.name, edited);
		}
		if (auto pure = iFunction.pure;
			!iFunction.macro && gui::widgets::propertyBool("Pure", pure, false,
														   "Called without execution pins, where its results "
														   "are read: its body changes nothing."))
			setFunctionPure(iFunction.name, pure);
		auto category = iFunction.category;
		gui::widgets::propertyLabel("Category", "Folder of the function in this panel and in the palette.");
		if (ImGui::InputText("##category", &category, ImGuiInputTextFlags_EnterReturnsTrue)) {
			auto edited = iFunction;
			edited.category = category;
			setFunction(iFunction.name, edited);
		}
		std::ignore = gui::widgets::propertyReset(false);
		gui::widgets::endProperties();
	}
	renderSignature(iFunction);
	gui::widgets::endSection();
}

void VisualScriptDocument::renderAddFunctionButtons() {
	const float half = (ImGui::GetContentRegionAvail().x - ImGui::GetStyle().ItemSpacing.x) * 0.5f;
	if (gui::widgets::button("##addFunction", {.glyph = gui::icon::plus,
											   .label = "Add Function",
											   .tooltip = "Add Function",
											   .description = "Parameters in, results out, one execution output.",
											   .width = half}))
		std::ignore = addFunction(false);
	ImGui::SameLine();
	if (gui::widgets::button("##addMacro", {.glyph = gui::icon::plus,
											.label = "Add Macro",
											.tooltip = "Add Macro",
											.description = "Like a function, with several execution outputs.",
											.width = half}))
		std::ignore = addFunction(true);
}

void VisualScriptDocument::renderFunctions() {
	std::optional<std::string> removed;
	std::vector<size_t> order(m_script.functions.size());
	std::iota(order.begin(), order.end(), size_t{0});
	std::ranges::stable_sort(order, {}, [this](const size_t iIndex) -> const std::string& {
		return m_script.functions[iIndex].category;
	});
	std::optional<std::string> folder;
	bool folderOpen = true;
	for (const size_t i: order) {
		if (const auto& category = m_script.functions[i].category; folder != category) {
			folder = category;
			folderOpen = category.empty() || gui::widgets::subHeader(category.c_str(), true);
		}
		if (!folderOpen)
			continue;
		ImGui::PushID(static_cast<int>(i));
		const auto function = m_script.functions[i];
		const auto section = gui::widgets::sectionHeader(function.name.c_str(),
														 function.macro ? "vs_node_flow" : "vs_node_call", true, false);
		if (ImGui::BeginDragDropSource()) {
			const auto payload = std::format("{}|{}", function.pure ? "func.pure" : "func.call", function.name);
			ImGui::SetDragDropPayload(g_VisualScriptNodePayload, payload.data(), payload.size());
			ImGui::Text("%s Call %s", gui::icon::component, function.name.c_str());
			ImGui::EndDragDropSource();
		}
		if (section.menuClicked)
			ImGui::OpenPopup("##functionMenu");
		if (ImGui::BeginPopup("##functionMenu")) {
			renderFunctionMenu(function, removed);
			ImGui::EndPopup();
		}
		if (section.open)
			renderFunctionProperties(function);
		ImGui::PopID();
	}
	if (removed.has_value())
		removeFunction(*removed);
	if (m_script.functions.empty())
		std::ignore =
				gui::widgets::emptyState(gui::icon::component, "No function",
										 "A function or a macro groups nodes reused by several events or graphs.");
	ImGui::Spacing();
	renderAddFunctionButtons();
}

void VisualScriptDocument::renderParameterList(const vs::GraphFunction& iFunction, const char* iTitle,
											   const bool iOutputs) {
	static constexpr std::array g_parameterTypes{vs::PinType::Number,    vs::PinType::Integer, vs::PinType::Boolean,
												 vs::PinType::String,    vs::PinType::Entity,  vs::PinType::Vector2,
												 vs::PinType::Vector3,   vs::PinType::Color,   vs::PinType::Table,
												 vs::PinType::Transform, vs::PinType::Matrix,  vs::PinType::Any};
	if (!gui::widgets::subHeader(iTitle, true))
		return;
	const auto& parameters = iOutputs ? iFunction.outputs : iFunction.inputs;
	std::optional<size_t> erased;
	for (size_t i = 0; i < parameters.size(); ++i) {
		ImGui::PushID(static_cast<int>(i));
		auto edited = iFunction;
		auto& parameter = (iOutputs ? edited.outputs : edited.inputs)[i];
		ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x * 0.45f);
		if (ImGui::InputText("##name", &parameter.name, ImGuiInputTextFlags_EnterReturnsTrue) &&
			vs::isValidName(parameter.name))
			setFunction(iFunction.name, edited);
		ImGui::SameLine();
		ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x - ImGui::GetFrameHeight() - 4.f);
		std::vector<TypedItem> types;
		std::optional<size_t> current;
		for (const auto type: g_parameterTypes) {
			if (type == parameters[i].type)
				current = types.size();
			types.push_back({.label = std::string{getPinTypeName(type)}, .type = type});
		}
		if (const auto picked = typedCombo("##type", types, current); picked.has_value()) {
			parameter.type = g_parameterTypes[*picked];
			setFunction(iFunction.name, edited);
		}
		ImGui::SameLine();
		if (gui::widgets::iconButton("##remove", {.glyph = gui::icon::x, .tooltip = "Remove"}))
			erased = i;
		ImGui::PopID();
	}
	if (erased.has_value()) {
		auto edited = iFunction;
		auto& side = iOutputs ? edited.outputs : edited.inputs;
		side.erase(side.begin() + static_cast<std::ptrdiff_t>(*erased));
		setFunction(iFunction.name, edited);
	}
	if (gui::widgets::button(iOutputs ? "##addOutput" : "##addInput",
							 {.glyph = gui::icon::plus, .label = iOutputs ? "Add Result" : "Add Parameter"})) {
		auto edited = iFunction;
		auto& side = iOutputs ? edited.outputs : edited.inputs;
		std::string name = iOutputs ? "result" : "value";
		const std::string base = name;
		for (uint32_t counter = 2; std::ranges::contains(side, name, &vs::GraphParameter::name); ++counter)
			name = std::format("{}_{}", base, counter);
		side.push_back({.name = name, .type = vs::PinType::Number});
		setFunction(iFunction.name, edited);
	}
}

void VisualScriptDocument::renderExits(const vs::GraphFunction& iFunction) {
	std::optional<size_t> erased;
	for (size_t i = 0; i < iFunction.exits.size(); ++i) {
		ImGui::PushID(static_cast<int>(i));
		auto edited = iFunction;
		ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x - ImGui::GetFrameHeight() - 4.f);
		if (ImGui::InputText("##exit", &edited.exits[i], ImGuiInputTextFlags_EnterReturnsTrue) &&
			!edited.exits[i].empty())
			setFunction(iFunction.name, edited);
		ImGui::SameLine();
		if (iFunction.exits.size() > 1 &&
			gui::widgets::iconButton("##remove", {.glyph = gui::icon::x, .tooltip = "Remove"}))
			erased = i;
		ImGui::PopID();
	}
	if (erased.has_value()) {
		auto edited = iFunction;
		edited.exits.erase(edited.exits.begin() + static_cast<std::ptrdiff_t>(*erased));
		setFunction(iFunction.name, edited);
	}
	if (gui::widgets::button("##addExit", {.glyph = gui::icon::plus, .label = "Add Exit"})) {
		auto edited = iFunction;
		edited.exits.push_back(std::format("Exit{}", edited.exits.size() + 1));
		setFunction(iFunction.name, edited);
	}
}

void VisualScriptDocument::renderSignature(const vs::GraphFunction& iFunction) {
	ImGui::PushID("inputs");
	renderParameterList(iFunction, "Parameters", false);
	ImGui::PopID();
	ImGui::PushID("outputs");
	renderParameterList(iFunction, "Results", true);
	ImGui::PopID();
	if (!iFunction.macro || !gui::widgets::subHeader("Exits", true))
		return;
	renderExits(iFunction);
}

void VisualScriptDocument::renderLua() {
	if (!m_diagnostics.empty())
		ImGui::TextColored(gui::vec(gui::UiLayer::getTheme().error), "%s The graph does not compile: last valid Lua.",
						   gui::icon::triangleAlert);
	if (!mp_luaView) {
		mp_luaView = mkUniq<TextEditor>();
		mp_luaView->SetReadOnlyEnabled(true);
		mp_luaView->SetShowWhitespacesEnabled(false);
		mp_luaView->SetShowLineNumbersEnabled(true);
		codeEditor::applyLanguage(*mp_luaView, codeEditor::Language::Lua);
		m_luaViewText.clear();
	}
	if (m_luaViewText != m_compiledLua) {
		m_luaViewText = m_compiledLua;
		mp_luaView->SetText(m_luaViewText);
	}
	gui::UiLayer::pushTextStyle(gui::TextStyle::Code);
	mp_luaView->Render("##vsLua", ImGui::GetContentRegionAvail());
	gui::UiLayer::popTextStyle();
}

}// namespace owl::nest
