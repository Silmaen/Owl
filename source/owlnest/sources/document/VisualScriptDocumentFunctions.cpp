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
using vsdetail::nameList;
using vsdetail::parameterList;
using vsdetail::resultNode;
using vsdetail::resultText;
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
	const auto center = m_view.getViewCenter();
	const auto result =
			sendCommand("vs.add_function", {{"macro", iMacro}, {"position", math::vec2{center[0], center[1]}}});
	if (!result)
		return {};
	m_view.setSelection({resultNode(*result)});
	return resultText(*result, "name");
}

void VisualScriptDocument::removeFunction(const std::string& iName) {
	std::ignore = sendCommand("vs.remove_function", {{"name", iName}});
}

void VisualScriptDocument::renameFunction(const std::string& iName, const std::string& iNewName) {
	std::ignore = sendCommand("vs.set_function", {{"name", iName}, {"rename", iNewName}, {"merge", true}});
}

void VisualScriptDocument::setFunction(const std::string& iName, vs::GraphFunction iFunction, const bool iMerge) {
	std::ignore = sendCommand("vs.set_function", {{"name", iName},
												  {"inputs", parameterList(iFunction.inputs)},
												  {"outputs", parameterList(iFunction.outputs)},
												  {"exits", nameList(iFunction.exits)},
												  {"exported", iFunction.exported},
												  {"category", iFunction.category},
												  {"merge", iMerge}});
}

auto VisualScriptDocument::addCustomNode() -> std::string {
	const auto center = m_view.getViewCenter();
	const auto result = sendCommand("vs.add_custom_node", {{"position", math::vec2{center[0], center[1]}}});
	if (!result)
		return {};
	m_view.setSelection({resultNode(*result)});
	return resultText(*result, "name");
}

void VisualScriptDocument::removeCustomNode(const std::string& iName) {
	std::ignore = sendCommand("vs.remove_custom_node", {{"name", iName}});
}

void VisualScriptDocument::renameCustomNode(const std::string& iName, const std::string& iNewName) {
	std::ignore = sendCommand("vs.set_custom_node", {{"name", iName}, {"rename", iNewName}, {"merge", true}});
}

void VisualScriptDocument::setCustomNode(const std::string& iName, vs::CustomNode iCustom, const bool iMerge) {
	std::ignore = sendCommand("vs.set_custom_node", {{"name", iName},
													 {"title", iCustom.title},
													 {"inputs", parameterList(iCustom.inputs)},
													 {"outputs", parameterList(iCustom.outputs)},
													 {"code", iCustom.code},
													 {"pure", iCustom.pure},
													 {"merge", iMerge}});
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
	std::ignore = sendCommand("vs.set_function", {{"name", iName}, {"pure", iPure}});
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
