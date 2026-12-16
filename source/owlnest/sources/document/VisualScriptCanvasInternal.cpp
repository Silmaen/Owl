/**
 * @file VisualScriptCanvasInternal.cpp
 * @author Silmaen
 * @date 15/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "VisualScriptCanvasInternal.h"

#include <gui/IconFont.h>
#include <gui/UiLayer.h>
#include <gui/utils.h>
#include <gui/widgets/Menu.h>
#include <gui/widgets/NodeStyle.h>

OWL_DIAG_PUSH
OWL_DIAG_DISABLE_CLANG("-Wreserved-identifier")
#include <imgui.h>
#include <imgui_internal.h>
#include <imgui_stdlib.h>
OWL_DIAG_POP

#include <algorithm>
#include <array>
#include <cctype>
#include <cfloat>
#include <charconv>
#include <cmath>
#include <cstddef>
#include <format>
#include <iterator>
#include <limits>
#include <map>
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

namespace owl::nest::vscdetail {

auto rgb(const float iRed, const float iGreen, const float iBlue) -> math::vec4 { return {iRed, iGreen, iBlue, 1.f}; }

auto toU32(const math::vec4& iColor, const float iAlpha) -> ImU32 {
	return ImGui::ColorConvertFloat4ToU32({iColor.x(), iColor.y(), iColor.z(), iColor.w() * iAlpha});
}

auto scaled(const math::vec4& iColor, const float iFactor) -> math::vec4 {
	return {iColor.x() * iFactor, iColor.y() * iFactor, iColor.z() * iFactor, iColor.w()};
}

auto lighter(const math::vec4& iColor, const float iAmount) -> math::vec4 {
	return {iColor.x() + (1.f - iColor.x()) * iAmount, iColor.y() + (1.f - iColor.y()) * iAmount,
			iColor.z() + (1.f - iColor.z()) * iAmount, iColor.w()};
}

auto valueOf(const vs::GraphNode& iNode, const std::string& iKey) -> std::string {
	const auto it = iNode.values.find(iKey);
	return it == iNode.values.end() ? std::string{} : it->second;
}

auto isCompactNode(const vs::GraphNode& iNode) -> bool {
	return iNode.type == vs::g_RerouteNode || iNode.type == "var.get";
}

// `get_position` reads `Get Position`.
auto humanize(const std::string_view iName) -> std::string {
	std::string out;
	bool upper = true;
	for (const char c: iName) {
		if (c == '_') {
			out += ' ';
			upper = true;
			continue;
		}
		out += upper ? static_cast<char>(std::toupper(static_cast<unsigned char>(c))) : c;
		upper = false;
	}
	return out;
}

auto isDefaultExec(const vs::PinSpec& iPin) -> bool {
	return iPin.type == vs::PinType::Exec && (iPin.name == "Exec" || iPin.name == "Then");
}

// Width of the inline value field of an unlinked input, 0 for a type typed nowhere.
auto fieldWidth(const vs::PinType iType) -> float {
	switch (iType) {
		case vs::PinType::Boolean:
			return 18.f;
		case vs::PinType::Integer:
		case vs::PinType::Number:
		case vs::PinType::Entity:
			return 56.f;
		case vs::PinType::String:
		case vs::PinType::Table:
			return 96.f;
		case vs::PinType::Color:
			return 36.f;
		case vs::PinType::Vector2:
			return 104.f;
		case vs::PinType::Vector3:
			return 156.f;
		case vs::PinType::Any:
			return 64.f;
		case vs::PinType::Exec:
		case vs::PinType::Transform:
		case vs::PinType::Matrix:
			break;
	}
	return 0.f;
}

auto parseFloats(const std::string& iText, std::span<float> oValues) -> bool {
	size_t start = 0;
	for (auto& value: oValues) {
		if (start > iText.size())
			return false;
		const auto end = std::min(iText.find(',', start), iText.size());
		auto part = iText.substr(start, end - start);
		std::erase(part, ' ');
		const auto* last = part.c_str() + part.size();
		if (const auto [ptr, ec] = std::from_chars(part.c_str(), last, value); ec != std::errc{} || ptr != last)
			return false;
		start = end + 1;
	}
	return true;
}

auto joinFloats(const std::span<const float> iValues) -> std::string {
	std::string out;
	for (const float value: iValues) {
		if (!out.empty())
			out += ", ";
		out += std::format("{:.3g}", value);
	}
	return out;
}

auto componentCount(const vs::PinSpec& iPin) -> size_t {
	const auto all = vs::getPinComponents(iPin.type).size();
	return iPin.group == iPin.name && !iPin.components.empty() ? std::min(iPin.components.size(), all) : all;
}

// Inline value field of an unlinked input, at the cursor; returns the new text when it changed.
auto editField(const vs::PinSpec& iPin, const std::string& iValue) -> std::optional<std::string> {
	std::optional<std::string> edited;
	switch (iPin.type) {
		case vs::PinType::Boolean:
			{
				bool checked = (iValue.empty() ? iPin.defaultValue : iValue) == "true";
				if (ImGui::Checkbox("##v", &checked))
					edited = checked ? "true" : "false";
			}
			break;
		case vs::PinType::Color:
			{
				std::array<float, 4> rgba{1.f, 1.f, 1.f, 1.f};
				const auto count = componentCount(iPin);
				if (!iValue.empty())
					std::ignore = parseFloats(iValue, std::span{rgba}.first(count));
				const auto flags = ImGuiColorEditFlags_NoInputs | ImGuiColorEditFlags_NoLabel |
								   ImGuiColorEditFlags_AlphaPreviewHalf |
								   (count < 4 ? ImGuiColorEditFlags_NoAlpha : ImGuiColorEditFlags_None);
				if (ImGui::ColorEdit4("##v", rgba.data(), flags))
					edited = joinFloats(std::span{rgba}.first(count));
			}
			break;
		case vs::PinType::Vector2:
		case vs::PinType::Vector3:
			{
				std::array<float, 3> xyz{0.f, 0.f, 0.f};
				const auto count = std::min<size_t>(componentCount(iPin), 3);
				if (!iValue.empty())
					std::ignore = parseFloats(iValue, std::span{xyz}.first(count));
				const bool changed = count == 2 ? ImGui::DragFloat2("##v", xyz.data(), 0.05f, 0.f, 0.f, "%.2f")
												: ImGui::DragFloat3("##v", xyz.data(), 0.05f, 0.f, 0.f, "%.2f");
				if (changed)
					edited = joinFloats(std::span{xyz}.first(count));
			}
			break;
		case vs::PinType::Integer:
		case vs::PinType::Number:
		case vs::PinType::String:
		case vs::PinType::Entity:
		case vs::PinType::Table:
		case vs::PinType::Any:
			{
				auto text = iValue;
				auto hint = iPin.defaultValue;
				if (iPin.type == vs::PinType::Entity)
					hint = "self";
				else if (iPin.type == vs::PinType::Table)
					hint = "a, b, key = c";
				if (ImGui::InputTextWithHint("##v", hint.c_str(), &text))
					edited = text;
			}
			break;
		case vs::PinType::Exec:
		case vs::PinType::Transform:
		case vs::PinType::Matrix:
			break;
	}
	if (ImGui::IsItemHovered() && !ImGui::IsItemActive())
		ImGui::SetTooltip("%s: %s%s", iPin.name.c_str(), std::string{getPinTypeName(iPin.type)}.c_str(),
						  iPin.optional ? ", optional" : "");
	return edited;
}

auto toVec(const ImVec2& iPoint) -> math::vec2f { return {iPoint.x, iPoint.y}; }

auto measureWithImGui(const std::string_view iText) -> float {
	return ImGui::CalcTextSize(iText.data(), iText.data() + iText.size()).x;
}

}// namespace owl::nest::vscdetail
