/**
 * @file VisualScriptDocumentSupport.h
 * @author Silmaen
 * @date 15/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#pragma once

#include "VisualScriptCanvas.h"

#include "../commands/CommandText.h"
#include "../commands/VisualScriptEdits.h"

#include <script/ScriptTypeChecker.h>
#include <script/visual/VisualScript.h>

#include <array>
#include <cstddef>
#include <filesystem>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace owl::nest {

namespace vs = script::visual;

// Helpers shared by the files of `VisualScriptDocument`.
namespace vsdetail {

// One checker for every graph: building it loads the declarations of the engine once.
auto typeChecker() -> script::ScriptTypeChecker&;

auto valueOf(const vs::GraphNode& iNode, const std::string& iKey) -> std::string;

auto containsNoCase(std::string_view iText, std::string_view iNeedle) -> bool;

auto isSelected(const std::vector<core::UUID>& iSelection, core::UUID iNode) -> bool;

inline constexpr std::array<script::ScriptPropertyType, 10> g_variableTypes{
		script::ScriptPropertyType::Float,  script::ScriptPropertyType::Int,    script::ScriptPropertyType::String,
		script::ScriptPropertyType::Bool,   script::ScriptPropertyType::Entity, script::ScriptPropertyType::Vec2,
		script::ScriptPropertyType::Vec3,   script::ScriptPropertyType::Color,  script::ScriptPropertyType::Numbers,
		script::ScriptPropertyType::Strings};

// Palette groups in reading order; the binding tables follow.
inline constexpr std::array<std::string_view, 11> g_categoryOrder{
		"Events", "Flow", "Variables", "Constant", "Math", "Vector", "Color", "Compare", "Logic", "Text", "Table"};

auto categoryRank(const std::string& iCategory) -> size_t;

auto isLinked(const vs::VisualScript& iScript, core::UUID iNode, const std::string& iPin, bool iOutput) -> bool;

// The pin of iPins that takes a link from iFrom (or gives one to it), the same type first.
auto findCompatiblePin(const std::vector<vs::PinSpec>& iPins, const VisualScriptPinRef& iFrom) -> const vs::PinSpec*;

using vsedit::componentNames;

// An entry of a typed combo: its text and the type giving its glyph and colour.
struct TypedItem {
	// Text of the entry.
	std::string label;
	// Type of the entry.
	vs::PinType type{vs::PinType::Any};
};

void typedLabel(const TypedItem& iItem);

// Combo of the inspector style whose entries show the glyph and colour of their type; returns the entry picked.
auto typedCombo(const char* iId, const std::vector<TypedItem>& iItems, std::optional<size_t> iCurrent)
		-> std::optional<size_t>;

// Edits a value typed as `a, b, c` with a colour or vector field; returns the new text when it changed.
auto componentField(const char* iId, vs::PinType iType, size_t iCount, const std::string& iValue)
		-> std::optional<std::string>;

// Numbers of a transform or a matrix typed as `a, b; c, d`: as many as asked, the identity where the text has none.
auto parseCompound(const std::string& iValue, bool iMatrix) -> std::vector<float>;

// Edits a transform (position, rotation shown in degrees, scale) or a matrix, row by row; the new text when it changed.
auto compoundField(const char* iId, bool iMatrix, const std::string& iValue) -> std::optional<std::string>;

// Items of a list typed as `a, b, "c, d"`: the commas outside quotes separate them, each item trimmed.
auto splitListItems(const std::string& iText) -> std::vector<std::string>;

// Edits a list one item per row: change, move up or down, remove, add at the end; the new text when it changed.
auto listField(const char* iId, const std::string& iValue) -> std::optional<std::string>;

// Value field of a typed input; returns the new text when it changed.
auto valueField(const char* iId, vs::PinType iType, size_t iCount, const std::string& iValue,
				const std::string& iDefault) -> std::optional<std::string>;

// A bound typed in a field: nullopt when the text is not a number.
auto parseBound(const std::string& iText) -> std::optional<float>;

// Asset folder holding a file, the first one of the project when none does.
auto assetDirectoryOf(const std::filesystem::path& iFile) -> std::filesystem::path;

// A node or group identifier as the `vs.*` commands take it, and a list of them separated by commas.
using commands::idText;

auto idList(std::span<const core::UUID> iIds) -> std::string;

// An identifier written by `idText`, 0 when the text is none.
auto parseUuid(std::string_view iText) -> core::UUID;

// A text field of the result of a command, empty when it has none.
auto resultText(const commands::CommandResult& iResult, const std::string& iKey) -> std::string;

// The node (or group) a command gives back.
auto resultNode(const commands::CommandResult& iResult, const std::string& iKey = "node") -> core::UUID;

// The `count` a command gives back.
auto resultCount(const commands::CommandResult& iResult) -> size_t;

// Typed parameters as the `vs.*` commands take them: `name:type` separated by commas.
auto parameterList(const std::vector<vs::GraphParameter>& iParameters) -> std::string;

auto nameList(const std::vector<std::string>& iNames) -> std::string;

}// namespace vsdetail

}// namespace owl::nest
