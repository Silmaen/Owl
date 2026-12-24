/**
 * @file VisualScriptCommandsInternal.h
 * @author Silmaen
 * @date 23/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#pragma once

#include "CommandRegistry.h"
#include "VisualScriptCommands.h"

#include <script/visual/VisualScript.h>

#include <optional>
#include <string>
#include <string_view>
#include <vector>

// Helpers shared by the files of the `vs.*` commands.
namespace owl::nest::commands::vsc {

namespace vs = script::visual;

// What a command does to the graph: the description of its undo entry, or why it cannot.
struct Edit {
	// Description of the undo entry.
	std::string description;
	// Whether it merges with the previous entry of the same description.
	bool merge{false};
	// Fields given back to the caller (`node`).
	ResultData data{};// NOLINT(readability-redundant-member-init) most edits give nothing back
};

// Edits the graph given; the editor of the document gives what the graph does not hold (text widths).
using GraphEdit = auto (*)(vs::VisualScript&, const CommandArgs&, const VisualScriptEditor&)
		-> expected<Edit, CommandFailure>;

auto fail(CommandError iError, std::string iMessage) -> unexpected<CommandFailure>;

auto unchanged() -> unexpected<CommandFailure>;

auto parseId(std::string_view iText) -> std::optional<core::UUID>;

auto idText(core::UUID iId) -> std::string;

auto nodeArg(const vs::VisualScript& iScript, const CommandArgs& iArgs, const std::string& iName)
		-> expected<core::UUID, CommandFailure>;

auto nodesArg(const vs::VisualScript& iScript, const CommandArgs& iArgs, bool iRequired = true)
		-> expected<std::vector<core::UUID>, CommandFailure>;

// The pin `iName` of a node, on its outputs or its inputs.
auto findPin(const vs::VisualScript& iScript, core::UUID iNode, const std::string& iName, bool iOutput)
		-> std::optional<vs::PinSpec>;

auto text(const char* iName, const char* iDescription, bool iRequired = false) -> ArgSpec;

auto vec2(const char* iName, const char* iDescription) -> ArgSpec;

auto flag(const char* iName, const char* iDescription) -> ArgSpec;

// A command editing the graph of the `.owlvs` document of its `path` argument, put first.
void addGraphCommand(CommandRegistry& ioRegistry, const char* iName, const char* iDescription,
					 std::vector<ArgSpec> iArgs, GraphEdit iEdit);

// The `vs.*` commands of groups, links, functions, custom nodes and refactors.
void addStructureCommands(CommandRegistry& ioRegistry);

}// namespace owl::nest::commands::vsc
