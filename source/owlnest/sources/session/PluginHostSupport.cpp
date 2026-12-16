/**
 * @file PluginHostSupport.cpp
 * @author Silmaen
 * @date 15/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "PluginHostSupport.h"

#include "../commands/DocumentCommands.h"
#include "../commands/PluginCommands.h"
#include "EditorModule.h"

#include <core/Log.h>
#include <data/assets/pack/ExtensionPack.h>
#include <platform/AtomicFile.h>
#include <platform/FileUtils.h>
#include <scene/ComponentRegistry.h>
#include <scene/SceneSerializer.h>
#include <scene/ScriptedComponents.h>

#include <algorithm>
#include <array>
#include <cctype>
#include <charconv>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <filesystem>
#include <format>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <system_error>
#include <tuple>
#include <type_traits>
#include <utility>
#include <variant>
#include <vector>

#include <core/YamlEmitter.h>

namespace owl::nest::session {

using commands::CommandError;
using commands::CommandFailure;

namespace pluginhostdetail {

auto refuse(std::string iMessage) -> script::HostResult {
	return {.ok = false, .error = std::move(iMessage), .fields = {}};
}

auto fail(const CommandError iError, std::string iMessage) -> unexpected<CommandFailure> {
	return unexpected<CommandFailure>{CommandFailure{.error = iError, .message = std::move(iMessage)}};
}

auto textOf(const Fields& iArgs, const std::string& iName, std::string iDefault) -> std::string {
	const auto found = iArgs.find(iName);
	if (found == iArgs.end())
		return iDefault;
	return std::visit(
			[&iDefault]<typename T>(const T& iItem) -> std::string {
				if constexpr (std::is_same_v<T, std::string>)
					return iItem;
				else if constexpr (std::is_same_v<T, bool>)
					return iItem ? "true" : "false";
				else if constexpr (std::is_same_v<T, int64_t> || std::is_same_v<T, double>)
					return std::format("{}", iItem);
				else
					return iDefault;
			},
			found->second);
}

auto numberOf(const Fields& iArgs, const std::string& iName) -> std::optional<double> {
	const auto found = iArgs.find(iName);
	if (found == iArgs.end())
		return std::nullopt;
	if (const auto* value = std::get_if<double>(&found->second))
		return *value;
	if (const auto* value = std::get_if<int64_t>(&found->second))
		return static_cast<double>(*value);
	return std::nullopt;
}

auto boolOf(const Fields& iArgs, const std::string& iName, const bool iDefault) -> bool {
	const auto found = iArgs.find(iName);
	if (found == iArgs.end())
		return iDefault;
	const auto* value = std::get_if<bool>(&found->second);
	return value != nullptr ? *value : iDefault;
}

auto isIdentifier(const std::string_view iName) -> bool {
	return !iName.empty() && std::isdigit(static_cast<unsigned char>(iName.front())) == 0 &&
		   std::ranges::all_of(iName, [](const char iChar) -> bool {
			   return std::isalnum(static_cast<unsigned char>(iChar)) != 0 || iChar == '_';
		   });
}

auto split(const std::string_view iList) -> std::vector<std::string> {
	std::vector<std::string> items;
	size_t start = 0;
	while (start <= iList.size()) {
		const auto comma = std::min(iList.find(',', start), iList.size());
		auto item = iList.substr(start, comma - start);
		while (!item.empty() && item.front() == ' ') item.remove_prefix(1);
		while (!item.empty() && item.back() == ' ') item.remove_suffix(1);
		if (!item.empty())
			items.emplace_back(item);
		start = comma + 1;
	}
	return items;
}

auto join(const std::vector<std::string>& iItems) -> std::string {
	std::string text;
	for (const auto& item: iItems) text += std::format("{}{}", text.empty() ? "" : ",", item);
	return text;
}

auto parseArgType(const std::string_view iName) -> std::optional<commands::ArgType> {
	constexpr std::array<std::pair<std::string_view, commands::ArgType>, 10> types{
			{{"bool", commands::ArgType::Bool},
			 {"integer", commands::ArgType::Integer},
			 {"number", commands::ArgType::Number},
			 {"text", commands::ArgType::Text},
			 {"entity", commands::ArgType::Entity},
			 {"vec2", commands::ArgType::Vec2},
			 {"vec3", commands::ArgType::Vec3},
			 {"vec4", commands::ArgType::Vec4},
			 {"color", commands::ArgType::Color},
			 {"enum", commands::ArgType::Enum}}};
	// NOLINTNEXTLINE(readability-qualified-auto): array iterator is a pointer on libstdc++, a class on Web libc++.
	const auto found = std::ranges::find(types, iName, &std::pair<std::string_view, commands::ArgType>::first);
	return found == types.end() ? std::nullopt : std::optional{found->second};
}

auto resized(const script::HostValue& iValue, const size_t iSize, const double iFill) -> std::vector<double> {
	std::vector<double> numbers;
	if (const auto* list = std::get_if<std::vector<double>>(&iValue))
		numbers = *list;
	numbers.resize(iSize, iFill);
	return numbers;
}

// The value of a widget in the type its kind edits, whatever the script gave.
auto widgetValue(const PluginWidgetKind iKind, const Fields& iArgs) -> script::HostValue {
	const auto found = iArgs.find("value");
	const script::HostValue given = found != iArgs.end() ? found->second : script::HostValue{};
	switch (iKind) {
		case PluginWidgetKind::Section:
		case PluginWidgetKind::Text:
		case PluginWidgetKind::Button:
			return {};
		case PluginWidgetKind::Checkbox:
			return boolOf(iArgs, "value");
		case PluginWidgetKind::Number:
			return numberOf(iArgs, "value").value_or(0.0);
		case PluginWidgetKind::Integer:
			return static_cast<int64_t>(numberOf(iArgs, "value").value_or(0.0));
		case PluginWidgetKind::Value:
		case PluginWidgetKind::Input:
		case PluginWidgetKind::Choice:
			return textOf(iArgs, "value");
		case PluginWidgetKind::Vec3:
			return resized(given, 3, 0.0);
		case PluginWidgetKind::Color:
			return resized(given, 4, 1.0);
	}
	return {};
}

auto toHostValue(const script::ScriptValue& iValue) -> script::HostValue {
	return std::visit(
			[]<typename T>(const T& iItem) -> script::HostValue {
				if constexpr (std::is_same_v<T, float>)
					return static_cast<double>(iItem);
				else if constexpr (std::is_same_v<T, uint64_t>)
					return static_cast<int64_t>(iItem);
				else if constexpr (std::is_same_v<T, std::vector<std::string>>)
					return join(iItem);
				else if constexpr (std::is_same_v<T, int64_t> || std::is_same_v<T, std::string> ||
								   std::is_same_v<T, bool> || std::is_same_v<T, std::vector<double>>)
					return iItem;
				else
					return std::vector<double>(iItem.begin(), iItem.end());
			},
			iValue);
}

auto toArgValue(const script::HostValue& iValue) -> std::optional<commands::ArgValue> {
	return std::visit(
			[]<typename T>(const T& iItem) -> std::optional<commands::ArgValue> {
				if constexpr (std::is_same_v<T, std::monostate>)
					return std::nullopt;
				else if constexpr (std::is_same_v<T, std::vector<std::string>>)
					return join(iItem);
				else if constexpr (std::is_same_v<T, std::vector<double>>) {
					const auto at = [&iItem](const size_t iIndex) -> float {
						return static_cast<float>(iItem[iIndex]);
					};
					if (iItem.size() == 2)
						return math::vec2{at(0), at(1)};
					if (iItem.size() == 3)
						return math::vec3{at(0), at(1), at(2)};
					if (iItem.size() == 4)
						return math::vec4{at(0), at(1), at(2), at(3)};
					return std::nullopt;
				} else
					return iItem;
			},
			iValue);
}

// A YAML scalar as the value it spells: a quoted one stays a text.
auto scalarToHost(const core::YamlNode& iNode) -> script::HostValue {
	std::string text{iNode.getScalar()};
	if (iNode.isQuoted())
		return text;
	if (text == "true" || text == "false")
		return text == "true";
	const auto* const end = text.data() + text.size();
	if (int64_t whole = 0; !text.empty()) {
		if (const auto [ptr, ec] = std::from_chars(text.data(), end, whole); ec == std::errc{} && ptr == end)
			return whole;
	}
	if (double real = 0.0; !text.empty()) {
		if (const auto [ptr, ec] = std::from_chars(text.data(), end, real); ec == std::errc{} && ptr == end)
			return real;
	}
	return text;
}

// A YAML node as a Lua value: a scalar, a list of numbers or of texts, anything else as its YAML in one line.
auto yamlToHost(const core::YamlNode& iNode) -> script::HostValue {
	if (iNode.isScalar())
		return scalarToHost(iNode);
	if (iNode.isSequence()) {
		std::vector<double> numbers;
		std::vector<std::string> texts;
		bool plain = true;
		for (const auto item: iNode) {
			if (!item.isScalar()) {
				plain = false;
				break;
			}
			const auto value = scalarToHost(item);
			if (const auto* whole = std::get_if<int64_t>(&value))
				numbers.push_back(static_cast<double>(*whole));
			else if (const auto* real = std::get_if<double>(&value))
				numbers.push_back(*real);
			else
				texts.emplace_back(item.getScalar());
		}
		if (plain && (texts.empty() || numbers.empty()))
			return texts.empty() ? script::HostValue{std::move(numbers)} : script::HostValue{std::move(texts)};
	}
	if (iNode.isNull() || !iNode.isDefined())
		return {};
	core::YamlEmitter out;
	out << core::yaml::Flow << iNode;
	return std::string{out.str()};
}

// The fields of a component of an entity with their values, read through the serialisation of the scene.
auto componentValues(const scene::Entity& iEntity, const std::string& iKey)
		-> std::vector<std::pair<std::string, script::HostValue>> {
	std::vector<std::pair<std::string, script::HostValue>> values;
	const auto text = scene::SceneSerializer::serializeComponentToString(iEntity, iKey);
	if (text.empty())
		return values;
	try {
		const core::YamlDocument fieldsDocument{text};
		const auto fields = fieldsDocument.getRoot()[iKey];
		if (!fields.isMap())
			return values;
		for (const auto item: fields) values.emplace_back(std::string{item.getKey()}, yamlToHost(item));
	} catch (const std::exception& e) { OWL_WARN("Plugins: Component '{}' not readable: {}.", iKey, e.what()) }
	return values;
}

// The entity a script names (`entity` is its id or its name) in the scene of a context.
auto lookUp(const commands::CommandContext& iContext, const Fields& iArgs) -> std::optional<scene::Entity> {
	const auto value = iArgs.find("entity");
	if (!iContext.scene || value == iArgs.end())
		return std::nullopt;
	std::optional<scene::Entity> entity;
	if (const auto id = toEntityId(value->second); id.has_value())
		entity = commands::CommandRegistry::resolveEntity(
				*iContext.scene, commands::ArgValue{static_cast<int64_t>(static_cast<uint64_t>(*id))});
	if (const auto* name = std::get_if<std::string>(&value->second); !entity && name != nullptr)
		entity = commands::CommandRegistry::resolveEntity(*iContext.scene, commands::ArgValue{*name});
	return entity;
}

auto resolveFile(const std::string& iPath, const std::filesystem::path& iBase) -> std::filesystem::path {
	std::filesystem::path path{iPath};
	if (path.is_relative() && !iBase.empty())
		path = iBase / path;
	return path.lexically_normal();
}

auto isInside(const std::filesystem::path& iPath, const std::filesystem::path& iFolder) -> bool {
	const auto relative = iPath.lexically_relative(iFolder.lexically_normal());
	return !relative.empty() && *relative.begin() != "..";
}

}// namespace pluginhostdetail

}// namespace owl::nest::session
