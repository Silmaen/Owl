/**
 * @file PluginHostSupport.h
 * @author Silmaen
 * @date 15/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#pragma once

#include "EditorModule.h"
#include "PluginHost.h"

#include <script/ScriptConsole.h>

#include <array>
#include <cstddef>
#include <filesystem>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace owl::nest::session {

namespace pluginhostdetail {

using Fields = std::map<std::string, script::HostValue>;

inline constexpr std::array<std::string_view, 5> g_hostCommands{"plugin.list", "plugin.reload", "plugin.show_panel",
																"plugin.document_set", "asset.import"};

auto refuse(std::string iMessage) -> script::HostResult;

auto fail(commands::CommandError iError, std::string iMessage) -> unexpected<commands::CommandFailure>;

auto textOf(const Fields& iArgs, const std::string& iName, std::string iDefault = {}) -> std::string;

auto numberOf(const Fields& iArgs, const std::string& iName) -> std::optional<double>;

auto boolOf(const Fields& iArgs, const std::string& iName, bool iDefault = false) -> bool;

auto isIdentifier(std::string_view iName) -> bool;

auto split(std::string_view iList) -> std::vector<std::string>;

auto join(const std::vector<std::string>& iItems) -> std::string;

auto parseArgType(std::string_view iName) -> std::optional<commands::ArgType>;

auto resized(const script::HostValue& iValue, size_t iSize, double iFill) -> std::vector<double>;

// The value of a widget in the type its kind edits, whatever the script gave.
auto widgetValue(PluginWidgetKind iKind, const Fields& iArgs) -> script::HostValue;

auto toHostValue(const script::ScriptValue& iValue) -> script::HostValue;

auto toArgValue(const script::HostValue& iValue) -> std::optional<commands::ArgValue>;

// A YAML scalar as the value it spells: a quoted one stays a text.
auto scalarToHost(const core::YamlNode& iNode) -> script::HostValue;

// A YAML node as a Lua value: a scalar, a list of numbers or of texts, anything else as its YAML in one line.
auto yamlToHost(const core::YamlNode& iNode) -> script::HostValue;

// The fields of a component of an entity with their values, read through the serialisation of the scene.
auto componentValues(const scene::Entity& iEntity, const std::string& iKey)
		-> std::vector<std::pair<std::string, script::HostValue>>;

// The entity a script names (`entity` is its id or its name) in the scene of a context.
auto lookUp(const commands::CommandContext& iContext, const Fields& iArgs) -> std::optional<scene::Entity>;

auto resolveFile(const std::string& iPath, const std::filesystem::path& iBase) -> std::filesystem::path;

auto isInside(const std::filesystem::path& iPath, const std::filesystem::path& iFolder) -> bool;

}// namespace pluginhostdetail

struct PluginHost::State {
	script::ScriptConsole lua;
	uniq<EditorModule> editor;
	std::vector<commands::CommandSpec> commands;
	bool loading{false};
};

}// namespace owl::nest::session
