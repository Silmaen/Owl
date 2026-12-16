/**
 * @file PluginHostScript.cpp
 * @author Silmaen
 * @date 15/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "PluginHost.h"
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

using commands::CommandFailure;
using commands::CommandResult;
using pluginhostdetail::boolOf;
using pluginhostdetail::componentValues;
using pluginhostdetail::Fields;
using pluginhostdetail::isIdentifier;
using pluginhostdetail::lookUp;
using pluginhostdetail::numberOf;
using pluginhostdetail::parseArgType;
using pluginhostdetail::refuse;
using pluginhostdetail::split;
using pluginhostdetail::textOf;
using pluginhostdetail::widgetValue;

void PluginHost::bindModules(const size_t iIndex) {
	auto& lua = m_states[iIndex]->lua;
	const auto declaration = [this, iIndex](const PluginContributionKind iKind) -> script::HostFunction {
		return [this, iIndex, iKind](const Fields& iArgs) -> script::HostResult {
			return declare(iIndex, iKind, iArgs);
		};
	};
	lua.addFunction("nest.command",
					"Add a command: name (starts with the pack id), description, handler, play (allowed in Play), "
					"scene (needs a scene, true by default).",
					declaration(PluginContributionKind::Command));
	lua.addFunction(
			"nest.argument",
			"Add an argument to a command: command, name, type (bool, integer, number, text, entity, vec2, "
			"vec3, vec4, color, enum), description, required, default, choices (`a,b,c`).",
			[this, iIndex](const Fields& iArgs) -> script::HostResult { return declareArgument(iIndex, iArgs); });
	lua.addFunction("nest.panel", "Add a panel: id (starts with the pack id), title, handler (draws it with ui.*).",
					declaration(PluginContributionKind::Panel));
	lua.addFunction("nest.drawer", "Draw a component in the inspector: component (its key), handler.",
					declaration(PluginContributionKind::Drawer));
	lua.addFunction("nest.document",
					"Add a document type: id (starts with the pack id), extension (`.owlnote`), title, handler.",
					declaration(PluginContributionKind::DocumentType));
	lua.addFunction("nest.importer",
					"Add an importer: id (starts with the pack id), extension of the source (`.txt`), description, "
					"handler (returns the path and the text of the asset).",
					declaration(PluginContributionKind::Importer));
	lua.addFunction("nest.entity",
					"Look an entity up by UUID or name: exists, entity, name; with component (a name or key), has.",
					[this](const Fields& iArgs) -> script::HostResult {
						script::HostResult result{.ok = true, .error = {}, .fields = {{"exists", false}}};
						if (const auto entity = lookUp(currentContext(), iArgs); entity) {
							result.fields["exists"] = true;
							result.fields["entity"] = toHostEntity(entity->getUUID());
							result.fields["name"] = entity->getName();
							if (const auto* component = scene::ComponentRegistry::find(textOf(iArgs, "component"));
								iArgs.contains("component"))
								result.fields["has"] = component != nullptr && component->has(*entity);
						}
						return result;
					});
	lua.addFunction("nest.entities",
					"List the entities of the scene, read only: count, ids, names (lists, at most max, 1000 by "
					"default) and, with a selection, selection and selection_name. With component (a name or key), "
					"only the entities that have it.",
					[this](const Fields& iArgs) -> script::HostResult { return listEntities(iArgs); });
	lua.addFunction("nest.components",
					"The components an entity has, read only: exists, keys (the keys of the component list).",
					[this](const Fields& iArgs) -> script::HostResult {
						script::HostResult result{.ok = true, .error = {}, .fields = {{"exists", false}}};
						if (const auto entity = lookUp(currentContext(), iArgs); entity) {
							std::vector<std::string> keys;
							for (const auto& descriptor: scene::ComponentRegistry::getAll())
								if (descriptor.has(*entity))
									keys.push_back(descriptor.key);
							result.fields["exists"] = true;
							result.fields["keys"] = std::move(keys);
						}
						return result;
					});
	lua.addFunction("nest.fields",
					"The fields of a component of an entity, read only: exists, has, names (their names, in the order "
					"of the component). Needs entity and component.",
					[this](const Fields& iArgs) -> script::HostResult { return readFields(iArgs, false); });
	lua.addFunction("nest.field",
					"The value of one field of a component of an entity, read only: exists, has, found, value. Needs "
					"entity, component and field; a vector or a colour is a list, a map or a list of maps its YAML.",
					[this](const Fields& iArgs) -> script::HostResult { return readFields(iArgs, true); });
	constexpr std::array<std::tuple<std::string_view, PluginWidgetKind, std::string_view>, 11> widgets{
			{{"ui.section", PluginWidgetKind::Section, "Start a section: label. Returns open."},
			 {"ui.text", PluginWidgetKind::Text, "A paragraph: text, dim."},
			 {"ui.value", PluginWidgetKind::Value, "A read-only row: label, value."},
			 {"ui.button", PluginWidgetKind::Button, "A button: label, tooltip, primary. Returns clicked."},
			 {"ui.checkbox", PluginWidgetKind::Checkbox, "A check box row: label, value. Returns value, changed."},
			 {"ui.number", PluginWidgetKind::Number,
			  "A number row: label, value, min, max, step. Returns value, changed."},
			 {"ui.integer", PluginWidgetKind::Integer,
			  "An integer row: label, value, min, max, step. Returns value, changed."},
			 {"ui.input", PluginWidgetKind::Input, "A text row: label, value. Returns value, changed."},
			 {"ui.vec3", PluginWidgetKind::Vec3, "An X / Y / Z row: label, value {x, y, z}. Returns value, changed."},
			 {"ui.color", PluginWidgetKind::Color, "A colour row: label, value {r, g, b, a}. Returns value, changed."},
			 {"ui.choice", PluginWidgetKind::Choice,
			  "A drop-down row: label, value, choices (`a,b,c`). Returns value, changed."}}};
	for (const auto& [path, kind, description]: widgets)
		lua.addFunction(path, description, [this, widget = kind](const Fields& iArgs) -> script::HostResult {
			return drawWidget(widget, iArgs);
		});
}

auto PluginHost::listEntities(const Fields& iArgs) const -> script::HostResult {
	script::HostResult result{.ok = true, .error = {}, .fields = {{"count", int64_t{0}}}};
	const auto context = currentContext();
	if (!context.scene)
		return result;
	const scene::ComponentDescriptor* filter = nullptr;
	if (iArgs.contains("component")) {
		filter = scene::ComponentRegistry::find(textOf(iArgs, "component"));
		if (filter == nullptr)
			return refuse(std::format("nest.entities: no component `{}`", textOf(iArgs, "component")));
	}
	const auto limit = static_cast<size_t>(std::max(0.0, numberOf(iArgs, "max").value_or(1000.0)));
	std::vector<std::string> ids;
	std::vector<std::string> names;
	int64_t count = 0;
	for (const auto& entity: context.scene->getAllEntities()) {
		if (filter != nullptr && !filter->has(entity))
			continue;
		++count;
		if (ids.size() >= limit)
			continue;
		ids.push_back(std::to_string(static_cast<uint64_t>(entity.getUUID())));
		names.push_back(entity.getName());
	}
	result.fields["count"] = count;
	result.fields["ids"] = std::move(ids);
	result.fields["names"] = std::move(names);
	if (const auto selected = m_selectionProvider ? m_selectionProvider() : core::UUID{0}; selected != core::UUID{0}) {
		if (const auto entity = context.scene->findEntityByUUID(selected); entity) {
			result.fields["selection"] = toHostEntity(selected);
			result.fields["selection_name"] = entity.getName();
		}
	}
	return result;
}

auto PluginHost::readFields(const Fields& iArgs, const bool iOneField) const -> script::HostResult {
	script::HostResult result{.ok = true, .error = {}, .fields = {{"exists", false}, {"has", false}}};
	const auto entity = lookUp(currentContext(), iArgs);
	if (!entity)
		return result;
	result.fields["exists"] = true;
	const auto* component = scene::ComponentRegistry::find(textOf(iArgs, "component"));
	if (component == nullptr || !component->has(*entity))
		return result;
	result.fields["has"] = true;
	const auto values = componentValues(*entity, component->key);
	if (!iOneField) {
		std::vector<std::string> names;
		names.reserve(values.size());
		for (const auto& [name, value]: values) names.push_back(name);
		result.fields["names"] = std::move(names);
		return result;
	}
	const auto wanted = textOf(iArgs, "field");
	const auto found = std::ranges::find(values, wanted, &std::pair<std::string, script::HostValue>::first);
	result.fields["found"] = found != values.end();
	if (found != values.end() && !std::holds_alternative<std::monostate>(found->second))
		result.fields["value"] = found->second;
	return result;
}

auto PluginHost::declare(const size_t iIndex, const PluginContributionKind iKind, const Fields& iArgs)
		-> script::HostResult {
	auto& plugin = m_plugins[iIndex];
	auto& state = *m_states[iIndex];
	const auto kindName = getContributionKindName(iKind);
	if (!state.loading)
		return refuse(std::format("nest.{}: declarations are read when the plugin loads only", kindName));
	std::string idField = "id";
	if (iKind == PluginContributionKind::Command)
		idField = "name";
	else if (iKind == PluginContributionKind::Drawer)
		idField = "component";
	PluginContribution contribution{.kind = iKind,
									.id = textOf(iArgs, idField),
									.title = textOf(iArgs, "title", textOf(iArgs, "description")),
									.extension = textOf(iArgs, "extension"),
									.handler = textOf(iArgs, "handler")};
	if (contribution.id.empty())
		return refuse(std::format("nest.{}: `{}` is missing", kindName, idField));
	if (iKind != PluginContributionKind::Drawer && !contribution.id.starts_with(plugin.id + "."))
		return refuse(std::format("nest.{}: `{}` must start with `{}.`", kindName, contribution.id, plugin.id));
	if (!isIdentifier(contribution.handler))
		return refuse(std::format("nest.{}: `handler` must name a global function", kindName));
	if (findContribution(iKind, contribution.id) != nullptr)
		return refuse(std::format("nest.{}: `{}` is already declared", kindName, contribution.id));
	const bool hasExtension =
			iKind == PluginContributionKind::DocumentType || iKind == PluginContributionKind::Importer;
	if (hasExtension && (contribution.extension.size() < 2 || contribution.extension.front() != '.'))
		return refuse(std::format("nest.{}: `extension` must be a file extension with its dot", kindName));
	if (iKind == PluginContributionKind::DocumentType)
		for (const auto* other: getContributions(iKind))
			if (other->extension == contribution.extension)
				return refuse(
						std::format("nest.document: `{}` already opens `{}` files", other->id, contribution.extension));
	if (contribution.title.empty())
		contribution.title = contribution.id;
	if (iKind == PluginContributionKind::Command) {
		if (m_registry.find(contribution.id) != nullptr)
			return refuse(std::format("nest.command: `{}` is already a command", contribution.id));
		state.commands.push_back(
				{.name = contribution.id,
				 .description = contribution.title,
				 .args = {},
				 .factory = {},
				 .run = [this, pluginId = plugin.id, name = contribution.id](
								const commands::CommandContext& iContext,
								const commands::CommandArgs& iCommandArgs) -> expected<CommandResult, CommandFailure> {
					 return runCommand(pluginId, name, iContext, iCommandArgs);
				 },
				 .allowedInPlay = boolOf(iArgs, "play"),
				 .needsScene = boolOf(iArgs, "scene", true)});
	}
	plugin.contributions.push_back(std::move(contribution));
	return {.ok = true, .error = {}, .fields = {}};
}

auto PluginHost::declareArgument(const size_t iIndex, const Fields& iArgs) -> script::HostResult {
	auto& state = *m_states[iIndex];
	if (!state.loading)
		return refuse("nest.argument: declarations are read when the plugin loads only");
	const auto command = std::ranges::find(state.commands, textOf(iArgs, "command"), &commands::CommandSpec::name);
	if (command == state.commands.end())
		return refuse(std::format("nest.argument: `{}` is no command of this plugin", textOf(iArgs, "command")));
	const auto type = parseArgType(textOf(iArgs, "type", "text"));
	if (!type)
		return refuse(std::format("nest.argument: `{}` is no argument type", textOf(iArgs, "type")));
	commands::ArgSpec spec{.name = textOf(iArgs, "name"),
						   .type = *type,
						   .required = boolOf(iArgs, "required"),
						   .description = textOf(iArgs, "description"),
						   .defaultValue = {},
						   .choices = split(textOf(iArgs, "choices")),
						   .projectPath = false};
	if (!isIdentifier(spec.name) || std::ranges::contains(command->args, spec.name, &commands::ArgSpec::name))
		return refuse(std::format("nest.argument: `{}` is no new argument name", spec.name));
	if (const auto value = iArgs.find("default"); value != iArgs.end()) {
		auto converted = session::toArgValue(spec, value->second);
		if (!converted)
			return refuse(std::format("nest.argument: default of {}", converted.error()));
		spec.defaultValue = std::move(*converted);
	}
	command->args.push_back(std::move(spec));
	return {.ok = true, .error = {}, .fields = {}};
}

auto PluginHost::drawWidget(const PluginWidgetKind iKind, const Fields& iArgs) -> script::HostResult {
	if (mp_ui == nullptr)
		return refuse("ui.*: widgets are drawn from the handler of a panel, a drawer or a document only");
	const PluginWidget widget{.kind = iKind,
							  .label = textOf(iArgs, iKind == PluginWidgetKind::Text ? "text" : "label"),
							  .tooltip = textOf(iArgs, "tooltip"),
							  .value = widgetValue(iKind, iArgs),
							  .min = numberOf(iArgs, "min"),
							  .max = numberOf(iArgs, "max"),
							  .step = numberOf(iArgs, "step"),
							  .choices = split(textOf(iArgs, "choices")),
							  .emphasis = boolOf(iArgs, "dim") || boolOf(iArgs, "primary")};
	script::HostResult out{.ok = true, .error = {}, .fields = {}};
	if (iKind == PluginWidgetKind::Section) {
		m_sectionOpen = mp_ui->draw(widget).changed;
		out.fields.emplace("open", m_sectionOpen);
		return out;
	}
	const auto result =
			m_sectionOpen ? mp_ui->draw(widget) : PluginWidgetResult{.value = widget.value, .changed = false};
	if (!std::holds_alternative<std::monostate>(result.value))
		out.fields.emplace("value", result.value);
	out.fields.emplace(iKind == PluginWidgetKind::Button ? "clicked" : "changed", result.changed);
	return out;
}

}// namespace owl::nest::session
