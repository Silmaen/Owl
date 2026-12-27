/**
 * @file CommandRegistry.cpp
 * @author Silmaen
 * @date 08/10/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "CommandRegistry.h"

#include "../UndoManager.h"
#include "AssetCommands.h"
#include "AssetEditCommands.h"
#include "BehaviourTreeCommands.h"
#include "BuiltinCommands.h"
#include "CommandJournal.h"
#include "CommandSupport.h"
#include "DataTableCommands.h"
#include "DialogueCommands.h"
#include "DocumentCommands.h"
#include "ExtensionCommands.h"
#include "HudCommands.h"
#include "HudThemeCommands.h"
#include "Macro.h"
#include "MaterialCommands.h"
#include "NavCommands.h"
#include "PcgGraphCommands.h"
#include "SequenceCommands.h"
#include "SplineCommands.h"
#include "VisualScriptCommands.h"
#include "VoxelCommands.h"
#include "WalkAreaCommands.h"
#include "core/Log.h"

#include <scene/component/components.h>

#include <algorithm>
#include <charconv>
#include <cstddef>
#include <format>
#include <optional>
#include <sstream>
#include <system_error>
#include <utility>

namespace owl::nest::commands {

namespace {

auto typeName(const ArgType iType) -> std::string_view {
	switch (iType) {
		case ArgType::Bool:
			return "a boolean";
		case ArgType::Integer:
			return "an integer";
		case ArgType::Number:
			return "a number";
		case ArgType::Text:
			return "a text";
		case ArgType::Entity:
			return "an entity UUID or tag";
		case ArgType::Vec3:
			return "three numbers";
		case ArgType::Vec2:
			return "two numbers";
		case ArgType::Vec4:
			return "four numbers";
		case ArgType::Color:
			return "a colour (three or four numbers, or #rrggbb[aa])";
		case ArgType::Enum:
			return "one of the declared choices";
	}
	return "";
}

auto fits(const ArgType iType, const ArgValue& iValue) -> bool {
	switch (iType) {
		case ArgType::Bool:
			return std::holds_alternative<bool>(iValue);
		case ArgType::Integer:
			return std::holds_alternative<int64_t>(iValue);
		case ArgType::Number:
			return std::holds_alternative<double>(iValue) || std::holds_alternative<int64_t>(iValue);
		case ArgType::Text:
			return std::holds_alternative<std::string>(iValue);
		case ArgType::Entity:
			return std::holds_alternative<int64_t>(iValue) || std::holds_alternative<std::string>(iValue);
		case ArgType::Vec3:
			return std::holds_alternative<math::vec3>(iValue);
		case ArgType::Vec2:
			return std::holds_alternative<math::vec2>(iValue);
		case ArgType::Vec4:
		case ArgType::Color:
			return std::holds_alternative<math::vec4>(iValue);
		case ArgType::Enum:
			return std::holds_alternative<std::string>(iValue);
	}
	return false;
}

auto joinChoices(const std::vector<std::string>& iChoices) -> std::string {
	std::string joined;
	for (const auto& choice: iChoices) joined += joined.empty() ? choice : std::format(", {}", choice);
	return joined;
}

auto parseNumbers(const std::string& iText) -> std::optional<std::vector<float>> {
	std::string spaced = iText;
	std::ranges::replace(spaced, ',', ' ');
	std::istringstream stream{spaced};
	std::vector<float> numbers;
	float value = 0.f;
	while (stream >> value) numbers.push_back(value);
	if (!stream.eof())
		return std::nullopt;
	return numbers;
}

auto parseHexColor(const std::string& iText) -> std::optional<math::vec4> {
	const auto digits = std::string_view{iText}.substr(1);
	if (digits.size() != 6 && digits.size() != 8)
		return std::nullopt;
	math::vec4 color{0.f, 0.f, 0.f, 1.f};
	for (size_t i = 0; i < digits.size() / 2; ++i) {
		uint32_t channel = 0;
		const auto* const first = digits.data() + (2 * i);
		if (const auto [ptr, ec] = std::from_chars(first, first + 2, channel, 16);
			ec != std::errc{} || ptr != first + 2)
			return std::nullopt;
		color[i] = static_cast<float>(channel) / 255.f;
	}
	return color;
}

}// namespace

auto getSourceName(const CommandSource iSource) -> std::string_view {
	switch (iSource) {
		case CommandSource::Gesture:
			return "gesture";
		case CommandSource::Console:
			return "console";
		case CommandSource::Palette:
			return "palette";
		case CommandSource::Mcp:
			return "mcp";
		case CommandSource::Replay:
			return "replay";
		case CommandSource::Scenario:
			return "scenario";
		case CommandSource::Script:
			return "script";
	}
	return "";
}

auto CommandArgs::getBool(const std::string& iName, const bool iDefault) const -> bool {
	const auto found = m_values.find(iName);
	if (found == m_values.end())
		return iDefault;
	const auto* value = std::get_if<bool>(&found->second);
	return value != nullptr ? *value : iDefault;
}

auto CommandArgs::getText(const std::string& iName, const std::string& iDefault) const -> std::string {
	const auto found = m_values.find(iName);
	if (found == m_values.end())
		return iDefault;
	const auto* value = std::get_if<std::string>(&found->second);
	return value != nullptr ? *value : iDefault;
}

auto CommandArgs::getVec3(const std::string& iName) const -> std::optional<math::vec3> {
	const auto found = m_values.find(iName);
	if (found == m_values.end())
		return std::nullopt;
	const auto* value = std::get_if<math::vec3>(&found->second);
	return value != nullptr ? std::optional{*value} : std::nullopt;
}

CommandRegistry::CommandRegistry() {
	registerEntityCommands(*this);
	registerGroupCommands(*this);
	registerPrefabCommands(*this);
	registerComponentCommands(*this);
	registerCreationCommands(*this);
	registerSceneCommands(*this);
	registerProjectCommands(*this);
	registerLuaScriptCommands(*this);
	registerActionMapCommands(*this);
	addHudCommands(*this);
	addSplineCommands(*this);
	addWalkAreaCommands(*this);
	addNavCommands(*this);
	addVoxelCommands(*this);
	addDataTableCommands(*this);
	addHudThemeCommands(*this);
	addMaterialCommands(*this);
	addDialogueCommands(*this);
	addSequenceCommands(*this);
	addAssetEditCommands(*this);
	addBehaviourTreeCommands(*this);
	addVisualScriptCommands(*this);
	addPcgGraphCommands(*this);
	addAssetCommands(*this);
	addExtensionCommands(*this);
	addDocumentCommands(*this);
	add(getMacroRunSpec());
}

void CommandRegistry::add(CommandSpec iSpec) {
	++m_revision;
	if (auto found = std::ranges::find(m_commands, iSpec.name, &CommandSpec::name); found != m_commands.end()) {
		*found = std::move(iSpec);
		return;
	}
	m_commands.push_back(std::move(iSpec));
}

auto CommandRegistry::remove(const std::string_view iName) -> bool {
	const auto found = std::ranges::find(m_commands, iName, &CommandSpec::name);
	if (found == m_commands.end())
		return false;
	m_commands.erase(found);
	++m_revision;
	return true;
}

auto CommandRegistry::find(const std::string_view iName) const -> const CommandSpec* {
	const auto found = std::ranges::find(m_commands, iName, &CommandSpec::name);
	return found == m_commands.end() ? nullptr : &*found;
}

auto CommandRegistry::validate(const CommandSpec& iSpec, const CommandArgs& iArgs) -> std::optional<CommandFailure> {
	for (const auto& [name, value]: iArgs.getValues()) {
		const auto spec = std::ranges::find(iSpec.args, name, &ArgSpec::name);
		if (spec == iSpec.args.end())
			return CommandFailure{.error = CommandError::UnknownArgument,
								  .message = std::format("{}: unknown argument `{}`", iSpec.name, name)};
		if (!fits(spec->type, value))
			return CommandFailure{.error = CommandError::WrongArgumentType,
								  .message =
										  std::format("{}: `{}` must be {}", iSpec.name, name, typeName(spec->type))};
		if (spec->type == ArgType::Enum && !std::ranges::contains(spec->choices, std::get<std::string>(value)))
			return CommandFailure{.error = CommandError::InvalidArgument,
								  .message = std::format("{}: `{}` must be one of: {}", iSpec.name, name,
														 joinChoices(spec->choices))};
	}
	for (const auto& arg: iSpec.args) {
		if (arg.required && !iArgs.has(arg.name))
			return CommandFailure{.error = CommandError::MissingArgument,
								  .message = std::format("{}: argument `{}` is missing", iSpec.name, arg.name)};
	}
	return std::nullopt;
}

auto CommandRegistry::execute(const std::string_view iName, const CommandArgs& iArgs,
							  const shared<scene::Scene>& ioScene, SceneUndoManager& ioUndo) const
		-> expected<CommandResult, CommandFailure> {
	return execute(iName, iArgs, CommandContext{.scene = ioScene, .undo = &ioUndo, .playing = false});
}

auto CommandRegistry::execute(const std::string_view iName, const CommandArgs& iArgs,
							  const CommandContext& iContext) const -> expected<CommandResult, CommandFailure> {
	CommandContext context = iContext;
	context.registry = this;
	const bool nested = m_depth > 0;
	++m_depth;
	auto result = run(iName, iArgs, context);
	--m_depth;
	if (mp_journal != nullptr)
		mp_journal->record(find(iName), iName, iArgs, iContext.source, result, nested);
	return result;
}

auto CommandRegistry::run(const std::string_view iName, const CommandArgs& iArgs, const CommandContext& iContext) const
		-> expected<CommandResult, CommandFailure> {
	const auto* spec = find(iName);
	if (spec == nullptr) {
		OWL_WARN("Command: Unknown command '{}'.", iName)
		return fail(CommandError::UnknownCommand, std::format("unknown command `{}`", iName));
	}
	if (iContext.playing && !spec->allowedInPlay) {
		OWL_WARN("Command: '{}' refused, the scene is playing.", spec->name)
		return fail(CommandError::RefusedDuringPlay,
					std::format("{}: the scene is playing, stop it to edit the scene", spec->name));
	}
	if (const auto failure = validate(*spec, iArgs); failure) {
		OWL_WARN("Command: Failed, {}.", failure->message)
		return unexpected<CommandFailure>{*failure};
	}
	if (spec->needsScene && (!iContext.scene || iContext.undo == nullptr)) {
		OWL_WARN("Command: '{}' needs a scene and its undo history.", spec->name)
		return fail(CommandError::NotApplicable, std::format("{}: no scene or undo history", spec->name));
	}
	CommandArgs args = iArgs;
	for (const auto& arg: spec->args) {
		if (arg.defaultValue && !args.has(arg.name))
			args.set(arg.name, *arg.defaultValue);
	}
	const auto withPrefix = [&spec](CommandFailure iFailure) -> unexpected<CommandFailure> {
		iFailure.message = std::format("{}: {}", spec->name, iFailure.message);
		OWL_WARN("Command: Failed, {}.", iFailure.message)
		return unexpected<CommandFailure>{std::move(iFailure)};
	};
	if (!spec->factory) {
		if (!spec->run)
			return withPrefix({.error = CommandError::NotApplicable, .message = "the command does nothing"});
		auto result = spec->run(iContext, args);
		if (!result)
			return withPrefix(result.error());
		return result;
	}
	auto prepared = spec->factory(iContext.scene, args);
	if (!prepared)
		return withPrefix(prepared.error());
	CommandResult result{.entity = prepared->entity,
						 .description = prepared->command->description(),
						 .data = std::move(prepared->data)};
	if (result.entity != core::UUID{0})
		result.data.insert_or_assign("entity", toArg(result.entity));
	if (prepared->applied)
		iContext.undo->push(std::move(prepared->command));
	else
		iContext.undo->execute(std::move(prepared->command), *iContext.scene);
	ensureEffectLayers(iContext);
	return result;
}

auto CommandRegistry::parseArg(const ArgType iType, const std::string& iText) -> std::optional<ArgValue> {
	const auto toInteger = [&iText]() -> std::optional<int64_t> {
		int64_t value = 0;
		const auto* const end = iText.data() + iText.size();
		if (const auto [ptr, ec] = std::from_chars(iText.data(), end, value); ec == std::errc{} && ptr == end)
			return value;
		return std::nullopt;
	};
	switch (iType) {
		case ArgType::Bool:
			if (iText == "true" || iText == "false")
				return iText == "true";
			return std::nullopt;
		case ArgType::Integer:
			if (const auto value = toInteger(); value)
				return *value;
			return std::nullopt;
		case ArgType::Number:
			{
				double value = 0.0;
				const auto* const end = iText.data() + iText.size();
				if (const auto [ptr, ec] = std::from_chars(iText.data(), end, value); ec == std::errc{} && ptr == end)
					return value;
				return std::nullopt;
			}
		case ArgType::Text:
			return iText;
		case ArgType::Entity:
			if (const auto value = toInteger(); value)
				return *value;
			return iText;
		case ArgType::Enum:
			return iText;
		case ArgType::Vec2:
		case ArgType::Vec3:
		case ArgType::Vec4:
		case ArgType::Color:
			break;
	}
	if (iType == ArgType::Color && iText.starts_with('#')) {
		if (const auto color = parseHexColor(iText); color)
			return *color;
		return std::nullopt;
	}
	const auto numbers = parseNumbers(iText);
	if (!numbers)
		return std::nullopt;
	const auto& n = *numbers;
	if (iType == ArgType::Vec2 && n.size() == 2)
		return math::vec2{n[0], n[1]};
	if (iType == ArgType::Vec3 && n.size() == 3)
		return math::vec3{n[0], n[1], n[2]};
	if (iType == ArgType::Vec4 && n.size() == 4)
		return math::vec4{n[0], n[1], n[2], n[3]};
	if (iType == ArgType::Color && (n.size() == 3 || n.size() == 4))
		return math::vec4{n[0], n[1], n[2], n.size() == 4 ? n[3] : 1.f};
	return std::nullopt;
}

auto CommandRegistry::resolveEntity(const scene::Scene& iScene, const ArgValue& iValue)
		-> std::optional<scene::Entity> {
	if (const auto* uuid = std::get_if<int64_t>(&iValue); uuid != nullptr) {
		if (auto entity = iScene.findEntityByUUID(core::UUID{static_cast<uint64_t>(*uuid)}); entity)
			return entity;
		return std::nullopt;
	}
	const auto* tag = std::get_if<std::string>(&iValue);
	if (tag == nullptr)
		return std::nullopt;
	for (const auto view = iScene.view<scene::component::Tag>(); const auto handle: view) {
		if (view.get<scene::component::Tag>(handle).tag == *tag)
			return scene::Entity{handle, const_cast<scene::Scene*>(&iScene)};
	}
	return std::nullopt;
}

auto CommandTarget::execute(const std::string_view iName, const CommandArgs& iArgs) const
		-> expected<CommandResult, CommandFailure> {
	if (!isValid()) {
		OWL_WARN("Command: '{}' ignored, no scene or undo history to run it on.", iName)
		return fail(CommandError::NotApplicable, std::format("{}: no scene or undo history", iName));
	}
	return registry->execute(iName, iArgs,
							 CommandContext{.scene = scene, .undo = undo, .playing = false, .source = source});
}

}// namespace owl::nest::commands
