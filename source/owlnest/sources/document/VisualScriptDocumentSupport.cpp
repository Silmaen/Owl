/**
 * @file VisualScriptDocumentSupport.cpp
 * @author Silmaen
 * @date 15/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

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
#include <variant>
#include <vector>

namespace owl::nest::vsdetail {

// One checker for every graph: building it loads the declarations of the engine once.
auto typeChecker() -> script::ScriptTypeChecker& {
	static script::ScriptTypeChecker s_checker;
	return s_checker;
}

auto valueOf(const vs::GraphNode& iNode, const std::string& iKey) -> std::string {
	const auto it = iNode.values.find(iKey);
	return it == iNode.values.end() ? std::string{} : it->second;
}

auto containsNoCase(const std::string_view iText, const std::string_view iNeedle) -> bool {
	return std::ranges::search(iText, iNeedle, [](const char iLeft, const char iRight) -> bool {
			   return std::tolower(static_cast<unsigned char>(iLeft)) ==
					  std::tolower(static_cast<unsigned char>(iRight));
		   }).begin() != iText.end();
}

auto isSelected(const std::vector<core::UUID>& iSelection, const core::UUID iNode) -> bool {
	return std::ranges::find(iSelection, iNode) != iSelection.end();
}

auto categoryRank(const std::string& iCategory) -> size_t {
	const auto* const it = std::ranges::find(g_categoryOrder, iCategory);
	return static_cast<size_t>(std::distance(g_categoryOrder.begin(), it));
}

auto isLinked(const vs::VisualScript& iScript, const core::UUID iNode, const std::string& iPin, const bool iOutput)
		-> bool {
	return std::ranges::any_of(iScript.links, [&](const vs::GraphLink& iLink) -> bool {
		return iOutput ? iLink.fromNode == iNode && iLink.fromPin == iPin
					   : iLink.toNode == iNode && iLink.toPin == iPin;
	});
}

// The pin of iPins that takes a link from iFrom (or gives one to it), the same type first.
auto findCompatiblePin(const std::vector<vs::PinSpec>& iPins, const VisualScriptPinRef& iFrom) -> const vs::PinSpec* {
	const vs::PinSpec* found = nullptr;
	for (const auto& pin: iPins) {
		if (iFrom.output ? !vs::canConnect(iFrom.type, pin.type) : !vs::canConnect(pin.type, iFrom.type))
			continue;
		if (pin.type == iFrom.type)
			return &pin;
		if (found == nullptr)
			found = &pin;
	}
	return found;
}

void typedLabel(const TypedItem& iItem) {
	ImGui::PushStyleColor(ImGuiCol_Text, gui::vec(getPinColor(iItem.type)));
	ImGui::TextUnformatted(getPinGlyph(iItem.type));
	ImGui::SameLine(0.f, ImGui::GetStyle().ItemInnerSpacing.x);
	ImGui::TextUnformatted(iItem.label.c_str());
	ImGui::PopStyleColor();
}

// Combo of the inspector style whose entries show the glyph and colour of their type; returns the entry picked.
auto typedCombo(const char* iId, const std::vector<TypedItem>& iItems, const std::optional<size_t> iCurrent)
		-> std::optional<size_t> {
	std::optional<size_t> picked;
	if (gui::widgets::beginCombo(iId, "", ImGuiComboFlags_None)) {
		for (size_t i = 0; i < iItems.size(); ++i) {
			ImGui::PushID(static_cast<int>(i));
			const bool selected = iCurrent == i;
			const ImVec2 start = ImGui::GetCursorScreenPos();
			if (ImGui::Selectable("##entry", selected, ImGuiSelectableFlags_None, {0.f, ImGui::GetFrameHeight()}))
				picked = i;
			if (selected)
				ImGui::SetItemDefaultFocus();
			const ImVec2 end = ImGui::GetCursorScreenPos();
			ImGui::SetCursorScreenPos({start.x + ImGui::GetStyle().FramePadding.x,
									   start.y + (ImGui::GetFrameHeight() - ImGui::GetTextLineHeight()) * 0.5f});
			typedLabel(iItems[i]);
			ImGui::SetCursorScreenPos(end);
			ImGui::Dummy({0.f, 0.f});
			ImGui::PopID();
		}
		ImGui::EndCombo();
	}
	if (ImGui::BeginComboPreview()) {
		if (iCurrent.has_value() && *iCurrent < iItems.size())
			typedLabel(iItems[*iCurrent]);
		ImGui::EndComboPreview();
	}
	return picked;
}

// Edits a value typed as `a, b, c` with a colour or vector field; returns the new text when it changed.
auto componentField(const char* iId, const vs::PinType iType, const size_t iCount, const std::string& iValue)
		-> std::optional<std::string> {
	std::array<float, 4> values{};
	values.fill(iType == vs::PinType::Color ? 1.f : 0.f);
	size_t start = 0;
	for (size_t i = 0; i < iCount && start <= iValue.size(); ++i) {
		const auto end = std::min(iValue.find(',', start), iValue.size());
		try {
			values[i] = std::stof(iValue.substr(start, end - start));
		} catch (const std::exception&) { break; }
		start = end + 1;
	}
	bool changed = false;
	if (iType == vs::PinType::Color)
		changed = iCount < 4 ? ImGui::ColorEdit3(iId, values.data()) : ImGui::ColorEdit4(iId, values.data());
	else
		changed = gui::widgets::vectorField(iId, std::span{values}.first(std::min<size_t>(iCount, 3)), 0.05f);
	if (!changed)
		return std::nullopt;
	std::string out;
	for (size_t i = 0; i < iCount; ++i) out += std::format("{}{:.3g}", i == 0 ? "" : ", ", values[i]);
	return out;
}

// Numbers of a transform or a matrix typed as `a, b; c, d`: as many as asked, the identity where the text has none.
auto parseCompound(const std::string& iValue, const bool iMatrix) -> std::vector<float> {
	std::vector<float> values = iMatrix ? std::vector<float>{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1}
										: std::vector<float>{0, 0, 0, 0, 0, 0, 1, 1, 1};
	size_t index = 0;
	std::string part;
	for (size_t i = 0; i <= iValue.size() && index < values.size(); ++i) {
		if (i < iValue.size() && iValue[i] != ',' && iValue[i] != ';' && iValue[i] != ' ') {
			part += iValue[i];
			continue;
		}
		if (part.empty())
			continue;
		float value = 0.f;
		if (std::from_chars(part.data(), part.data() + part.size(), value).ec == std::errc{})
			values[index] = value;
		++index;
		part.clear();
	}
	return values;
}

// Edits a transform (position, rotation shown in degrees, scale) or a matrix, row by row; the new text when it changed.
auto compoundField(const char* iId, const bool iMatrix, const std::string& iValue) -> std::optional<std::string> {
	auto values = parseCompound(iValue, iMatrix);
	const size_t width = iMatrix ? 4 : 3;
	bool changed = false;
	ImGui::PushID(iId);
	for (size_t row = 0; row < values.size() / width; ++row) {
		ImGui::PushID(static_cast<int>(row));
		auto cells = std::span{values}.subspan(row * width, width);
		const bool degrees = !iMatrix && row == 1;
		std::array<float, 4> shown{};
		for (size_t i = 0; i < width; ++i) shown[i] = degrees ? cells[i] * 57.29578f : cells[i];
		if (!iMatrix)
			ImGui::TextDisabled("%s", std::array{"Position", "Rotation (deg)", "Scale"}[row]);
		if (gui::widgets::vectorField("##row", std::span{shown}.first(width), degrees ? 1.f : 0.05f)) {
			for (size_t i = 0; i < width; ++i) cells[i] = degrees ? shown[i] / 57.29578f : shown[i];
			changed = true;
		}
		ImGui::PopID();
	}
	if (iMatrix && ImGui::SmallButton("Identity")) {
		values = parseCompound({}, true);
		changed = true;
	}
	ImGui::PopID();
	if (!changed)
		return std::nullopt;
	std::string out;
	for (size_t i = 0; i < values.size(); ++i) {
		const char* separator = i % width == 0 ? "; " : ", ";
		out += std::format("{}{:.6g}", i == 0 ? "" : separator, values[i]);
	}
	return out;
}

// Items of a list typed as `a, b, "c, d"`: the commas outside quotes separate them, each item trimmed.
auto splitListItems(const std::string& iText) -> std::vector<std::string> {
	std::vector<std::string> items;
	std::string item;
	bool quoted = false;
	const auto flush = [&]() -> void {
		const auto first = item.find_first_not_of(' ');
		items.push_back(first == std::string::npos ? std::string{}
												   : item.substr(first, item.find_last_not_of(' ') - first + 1));
		item.clear();
	};
	for (const char character: iText) {
		if (character == '"')
			quoted = !quoted;
		if (character == ',' && !quoted) {
			flush();
			continue;
		}
		item += character;
	}
	if (!iText.empty())
		flush();
	return items;
}

// Edits a list one item per row: change, move up or down, remove, add at the end; the new text when it changed.
auto listField(const char* iId, const std::string& iValue) -> std::optional<std::string> {
	auto items = splitListItems(iValue);
	bool changed = false;
	std::optional<size_t> removed;
	std::optional<size_t> raised;
	ImGui::PushID(iId);
	for (size_t i = 0; i < items.size(); ++i) {
		ImGui::PushID(static_cast<int>(i));
		ImGui::AlignTextToFramePadding();
		ImGui::TextDisabled("%zu", i + 1);
		ImGui::SameLine();
		ImGui::SetNextItemWidth(-3.f * ImGui::GetFrameHeight());
		changed |= ImGui::InputText("##item", &items[i]);
		ImGui::SameLine();
		ImGui::BeginDisabled(i == 0);
		if (ImGui::SmallButton(gui::icon::arrowUp))
			raised = i;
		ImGui::EndDisabled();
		ImGui::SameLine();
		if (ImGui::SmallButton(gui::icon::minus))
			removed = i;
		ImGui::PopID();
	}
	if (gui::widgets::button("##addItem", {.glyph = gui::icon::plus, .label = "Add Item", .width = -1.f})) {
		items.emplace_back(items.empty() ? "0" : items.back());
		changed = true;
	}
	ImGui::PopID();
	if (raised.has_value()) {
		std::swap(items[*raised], items[*raised - 1]);
		changed = true;
	}
	if (removed.has_value()) {
		items.erase(items.begin() + static_cast<std::ptrdiff_t>(*removed));
		changed = true;
	}
	if (!changed)
		return std::nullopt;
	std::string out;
	for (const auto& item: items) out += (out.empty() ? "" : ", ") + item;
	return out;
}

// Value field of a typed input; returns the new text when it changed.
auto valueField(const char* iId, const vs::PinType iType, const size_t iCount, const std::string& iValue,
				const std::string& iDefault) -> std::optional<std::string> {
	switch (iType) {
		case vs::PinType::Boolean:
			{
				bool checked = (iValue.empty() ? iDefault : iValue) == "true";
				if (gui::widgets::toggle(iId, &checked))
					return checked ? "true" : "false";
				return std::nullopt;
			}
		case vs::PinType::Color:
		case vs::PinType::Vector2:
		case vs::PinType::Vector3:
			return componentField(iId, iType, iCount, iValue);
		case vs::PinType::Transform:
		case vs::PinType::Matrix:
			return compoundField(iId, iType == vs::PinType::Matrix, iValue);
		case vs::PinType::Exec:
			return std::nullopt;
		case vs::PinType::Table:
		case vs::PinType::Integer:
		case vs::PinType::Number:
		case vs::PinType::String:
		case vs::PinType::Entity:
		case vs::PinType::Any:
			break;
	}
	// A list is edited item by item; a table with fields (`key = value`) stays a text.
	if (iType == vs::PinType::Table && iValue.find('=') == std::string::npos)
		return listField(iId, iValue);
	auto text = iValue;
	const auto hint = iType == vs::PinType::Entity ? std::string{"self"} : iDefault;
	if (ImGui::InputTextWithHint(iId, hint.c_str(), &text))
		return text;
	return std::nullopt;
}

// A bound typed in a field: nullopt when the text is not a number.
auto parseBound(const std::string& iText) -> std::optional<float> {
	float value = 0.f;
	const auto [end, error] = std::from_chars(iText.data(), iText.data() + iText.size(), value);
	if (error != std::errc{} || end != iText.data() + iText.size())
		return std::nullopt;
	return value;
}

// Asset folder holding a file, the first one of the project when none does.
auto assetDirectoryOf(const std::filesystem::path& iFile) -> std::filesystem::path {
	const auto& directories = app::Application::get().getAssetDirectories();
	for (const auto& directory: directories)
		if (const auto relative = iFile.lexically_relative(directory.assetsPath);
			!relative.empty() && *relative.begin() != "..")
			return directory.assetsPath;
	return directories.front().assetsPath;
}

auto idText(const core::UUID iId) -> std::string { return std::format("{}", static_cast<uint64_t>(iId)); }

auto idList(const std::span<const core::UUID> iIds) -> std::string {
	std::string text;
	for (const auto id: iIds) text += (text.empty() ? "" : ",") + idText(id);
	return text;
}

auto parseUuid(const std::string_view iText) -> core::UUID {
	uint64_t id = 0;
	std::ignore = std::from_chars(iText.data(), iText.data() + iText.size(), id);
	return core::UUID{id};
}

auto resultText(const commands::CommandResult& iResult, const std::string& iKey) -> std::string {
	const auto found = iResult.data.find(iKey);
	const auto* text = found != iResult.data.end() ? std::get_if<std::string>(&found->second) : nullptr;
	return text != nullptr ? *text : std::string{};
}

auto resultNode(const commands::CommandResult& iResult, const std::string& iKey) -> core::UUID {
	return parseUuid(resultText(iResult, iKey));
}

auto resultCount(const commands::CommandResult& iResult) -> size_t {
	const auto found = iResult.data.find("count");
	const auto* count = found != iResult.data.end() ? std::get_if<int64_t>(&found->second) : nullptr;
	return count != nullptr ? static_cast<size_t>(*count) : 0;
}

auto parameterList(const std::vector<vs::GraphParameter>& iParameters) -> std::string {
	std::string text;
	for (const auto& parameter: iParameters)
		text += std::format("{}{}:{}", text.empty() ? "" : ",", parameter.name, vs::getPinTypeKey(parameter.type));
	return text;
}

auto nameList(const std::vector<std::string>& iNames) -> std::string {
	std::string text;
	for (const auto& name: iNames) text += (text.empty() ? "" : ",") + name;
	return text;
}

}// namespace owl::nest::vsdetail
