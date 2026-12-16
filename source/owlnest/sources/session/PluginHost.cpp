/**
 * @file PluginHost.cpp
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

using commands::CommandError;
using commands::CommandFailure;
using commands::CommandResult;
using pluginhostdetail::componentValues;
using pluginhostdetail::fail;
using pluginhostdetail::Fields;
using pluginhostdetail::g_hostCommands;
using pluginhostdetail::textOf;
using pluginhostdetail::toArgValue;
using pluginhostdetail::toHostValue;

PluginUi::~PluginUi() = default;


auto getContributionKindName(const PluginContributionKind iKind) -> std::string_view {
	switch (iKind) {
		case PluginContributionKind::Command:
			return "command";
		case PluginContributionKind::Panel:
			return "panel";
		case PluginContributionKind::Drawer:
			return "drawer";
		case PluginContributionKind::DocumentType:
			return "document";
		case PluginContributionKind::Importer:
			return "importer";
	}
	return "";
}

PluginHost::PluginHost(commands::CommandRegistry& ioRegistry) : m_registry{ioRegistry} { addHostCommands(); }

PluginHost::~PluginHost() {
	unload();
	for (const auto name: g_hostCommands) std::ignore = m_registry.remove(name);
}

void PluginHost::unload() {
	for (const auto& plugin: m_plugins)
		for (const auto& contribution: plugin.contributions)
			if (contribution.kind == PluginContributionKind::Command)
				std::ignore = m_registry.remove(contribution.id);
	m_plugins.clear();
	m_states.clear();
}

auto PluginHost::load(const data::assets::pack::ExtensionRegistry& iExtensions) -> size_t {
	mp_extensions = &iExtensions;
	if (m_depth > 0) {
		m_reloadPending = true;
		return 0;
	}
	std::vector<std::string> shown;
	for (const auto* panel: getContributions(PluginContributionKind::Panel))
		if (panel->visible)
			shown.push_back(panel->id);
	unload();
	size_t loaded = 0;
	for (const auto* pack: iExtensions.getPacks()) {
		if (pack->getManifest().editorScript.empty())
			continue;
		if (loadPlugin(*pack))
			++loaded;
	}
	for (const auto& id: shown) std::ignore = setPanelVisible(id, true);
	if (!m_plugins.empty())
		OWL_INFO("Plugins: {} Owl Nest plugin(s) loaded, {} with errors.", loaded, m_plugins.size() - loaded)
	return loaded;
}

auto PluginHost::loadPlugin(const data::assets::pack::ExtensionPack& iPack) -> bool {
	const auto& manifest = iPack.getManifest();
	const size_t index = m_plugins.size();
	m_plugins.push_back({.id = manifest.id,
						 .name = manifest.getDisplayName(),
						 .script = manifest.editorScript,
						 .source = iPack.getSource(),
						 .contributions = {},
						 .errors = {}});
	m_states.push_back(mkUniq<State>());
	auto& state = *m_states.back();
	const auto bytes = iPack.readEntry(manifest.editorScript);
	if (!bytes) {
		report(index,
			   std::format("the pack holds no `{}` (only a Script pack mounts its scripts)", manifest.editorScript));
		return false;
	}
	state.editor =
			mkUniq<EditorModule>(state.lua, m_registry,
								 [this](const std::string_view iName,
										const commands::CommandArgs& iArgs) -> expected<CommandResult, CommandFailure> {
									 return executeFromScript(iName, iArgs);
								 });
	state.editor->sync();
	bindModules(index);
	state.loading = true;
	++m_depth;
	const auto result = state.lua.run(std::string_view{reinterpret_cast<const char*>(bytes->data()), bytes->size()},
									  manifest.editorScript);
	--m_depth;
	state.loading = false;
	if (result.status == script::ScriptConsole::Status::Error) {
		report(index, result.output.empty() ? std::string{"the entry script failed"} : result.output.back());
		m_plugins[index].contributions.clear();
		return false;
	}
	for (auto& contribution: m_plugins[index].contributions) {
		contribution.line = state.lua.getFunctionLine(contribution.handler);
		if (contribution.line == 0)
			report(index,
				   std::format("{} `{}`: the script defines no function `{}`",
							   getContributionKindName(contribution.kind), contribution.id, contribution.handler));
	}
	for (auto& spec: state.commands) m_registry.add(std::move(spec));
	state.commands.clear();
	return m_plugins[index].errors.empty();
}

auto PluginHost::invoke(const size_t iIndex, const std::string& iHandler, const Fields& iArgs,
						const commands::CommandContext* iContext, PluginUi* ioUi) -> script::ScriptConsole::CallResult {
	auto& state = *m_states[iIndex];
	const auto* outerContext = mp_context;
	auto* outerUi = mp_ui;
	const bool outerSection = m_sectionOpen;
	mp_context = iContext;
	mp_ui = ioUi;
	m_sectionOpen = true;
	++m_depth;
	state.editor->sync();
	auto result = state.lua.call(iHandler, iArgs);
	--m_depth;
	mp_context = outerContext;
	mp_ui = outerUi;
	m_sectionOpen = outerSection;
	if (!result.ok)
		report(iIndex, std::format("{}: {}", iHandler, result.error));
	if (m_depth == 0 && m_reloadPending && mp_extensions != nullptr) {
		m_reloadPending = false;
		std::ignore = load(*mp_extensions);
	}
	return result;
}

auto PluginHost::runCommand(const std::string& iPlugin, const std::string& iCommand,
							const commands::CommandContext& iContext, const commands::CommandArgs& iArgs)
		-> expected<CommandResult, CommandFailure> {
	const auto [index, contribution] = locate(PluginContributionKind::Command, iCommand);
	if (contribution == nullptr || m_plugins[index].id != iPlugin) {
		OWL_WARN("Plugins: Command '{}' has no loaded plugin.", iCommand)
		return fail(CommandError::NotApplicable, std::format("the plugin `{}` is not loaded", iPlugin));
	}
	Fields fields;
	for (const auto& [name, value]: iArgs.getValues()) fields.emplace(name, session::toHostValue(value));
	CommandResult out{.entity = core::UUID{0}, .description = contribution->title, .data = {}};
	const std::string handler = contribution->handler;
	if (iContext.undo != nullptr)
		iContext.undo->beginGroup(out.description);
	const auto result = invoke(index, handler, fields, &iContext, nullptr);
	if (!result.ok) {
		if (iContext.undo != nullptr && iContext.scene)
			iContext.undo->cancelGroup(*iContext.scene);
		OWL_WARN("Plugins: Command '{}' failed: {}.", iCommand, result.error)
		return fail(CommandError::NotApplicable, result.error);
	}
	if (iContext.undo != nullptr)
		iContext.undo->endGroup();
	for (const auto& [name, value]: result.fields) {
		if (name == "description" && std::holds_alternative<std::string>(value)) {
			out.description = std::get<std::string>(value);
			continue;
		}
		if (const auto id = name == "entity" ? toEntityId(value) : std::nullopt; id.has_value()) {
			out.entity = *id;
			out.data.insert_or_assign(name, static_cast<int64_t>(static_cast<uint64_t>(*id)));
			continue;
		}
		if (auto converted = toArgValue(value); converted)
			out.data.insert_or_assign(name, std::move(*converted));
	}
	return out;
}

auto PluginHost::currentContext() const -> commands::CommandContext {
	commands::CommandContext context;
	if (mp_context != nullptr)
		context = *mp_context;
	else if (m_contextProvider)
		context = m_contextProvider();
	context.source = commands::CommandSource::Script;
	return context;
}

auto PluginHost::executeFromScript(const std::string_view iName, const commands::CommandArgs& iArgs) const
		-> expected<CommandResult, CommandFailure> {
	if (std::ranges::any_of(m_states, [](const uniq<State>& iState) -> bool { return iState->loading; })) {
		OWL_WARN("Plugins: Command '{}' refused while a plugin loads.", iName)
		return fail(CommandError::NotApplicable, "a plugin runs no command while it loads");
	}
	return m_registry.execute(iName, iArgs, currentContext());
}

void PluginHost::report(const size_t iIndex, const std::string& iMessage) {
	auto& errors = m_plugins[iIndex].errors;
	if (std::ranges::contains(errors, iMessage))
		return;
	OWL_WARN("Plugins: '{}': {}.", m_plugins[iIndex].id, iMessage)
	if (errors.size() < maxErrors)
		errors.push_back(iMessage);
}

auto PluginHost::find(const std::string_view iId) const -> const PluginInfo* {
	const auto found = std::ranges::find(m_plugins, iId, &PluginInfo::id);
	return found == m_plugins.end() ? nullptr : &*found;
}

auto PluginHost::locate(const PluginContributionKind iKind, const std::string_view iId)
		-> std::pair<size_t, PluginContribution*> {
	for (size_t index = 0; index < m_plugins.size(); ++index)
		for (auto& contribution: m_plugins[index].contributions)
			if (contribution.kind == iKind && contribution.id == iId)
				return {index, &contribution};
	return {0, nullptr};
}

auto PluginHost::findContribution(const PluginContributionKind iKind, const std::string_view iId) const
		-> const PluginContribution* {
	for (const auto& plugin: m_plugins)
		for (const auto& contribution: plugin.contributions)
			if (contribution.kind == iKind && contribution.id == iId)
				return &contribution;
	return nullptr;
}

auto PluginHost::getContributions(const PluginContributionKind iKind) const -> std::vector<const PluginContribution*> {
	std::vector<const PluginContribution*> found;
	for (const auto& plugin: m_plugins)
		for (const auto& contribution: plugin.contributions)
			if (contribution.kind == iKind)
				found.push_back(&contribution);
	return found;
}

auto PluginHost::setPanelVisible(const std::string_view iId, const bool iVisible) -> bool {
	auto* panel = locate(PluginContributionKind::Panel, iId).second;
	if (panel == nullptr)
		return false;
	panel->visible = iVisible;
	return true;
}

auto PluginHost::drawPanel(const std::string_view iId, PluginUi& ioUi) -> bool {
	const auto [index, panel] = locate(PluginContributionKind::Panel, iId);
	if (panel == nullptr)
		return false;
	const auto context = currentContext();
	Fields args{{"playing", context.playing},
				{"entity_count", static_cast<int64_t>(context.scene ? context.scene->getEntityCount() : 0)}};
	if (const auto selected = m_selectionProvider ? m_selectionProvider() : core::UUID{0};
		context.scene && selected != core::UUID{0}) {
		if (const auto entity = context.scene->findEntityByUUID(selected); entity) {
			args.emplace("selection", toHostEntity(selected));
			args.emplace("selection_name", entity.getName());
		}
	}
	const auto result = invoke(index, std::string{panel->handler}, args, nullptr, &ioUi);
	if (!result.ok)
		std::ignore = ioUi.draw({.kind = PluginWidgetKind::Text,
								 .label = std::format("The plugin failed: {}", result.error),
								 .emphasis = true});
	return result.ok;
}

auto PluginHost::drawComponent(const scene::Entity& iEntity, const std::string& iKey, PluginUi& ioUi) -> bool {
	const auto [index, drawer] = locate(PluginContributionKind::Drawer, iKey);
	if (drawer == nullptr)
		return false;
	Fields args{{"entity", toHostEntity(iEntity.getUUID())}, {"name", iEntity.getName()}, {"component", iKey}};
	// The fields of the component, built-in or declared in Lua; the three keys above keep their meaning.
	if (const auto* scripted = scene::ScriptedComponents::get(iEntity, iKey); scripted != nullptr)
		for (const auto& field: scripted->fields) args.emplace(field.name, toHostValue(field.value));
	else
		for (auto& [name, value]: componentValues(iEntity, iKey))
			if (!std::holds_alternative<std::monostate>(value))
				args.emplace(name, std::move(value));
	if (const auto result = invoke(index, std::string{drawer->handler}, args, nullptr, &ioUi); !result.ok)
		std::ignore = ioUi.draw({.kind = PluginWidgetKind::Text,
								 .label = std::format("The plugin failed: {}", result.error),
								 .emphasis = true});
	return true;
}

auto PluginHost::findDocumentType(const std::filesystem::path& iPath) const -> const PluginContribution* {
	const auto extension = iPath.extension().string();
	for (const auto* type: getContributions(PluginContributionKind::DocumentType))
		if (type->extension == extension)
			return type;
	return nullptr;
}

auto PluginHost::drawDocument(const std::string_view iType, const std::filesystem::path& iPath,
							  const std::string& iText, PluginUi& ioUi) -> bool {
	const auto [index, type] = locate(PluginContributionKind::DocumentType, iType);
	if (type == nullptr)
		return false;
	const auto result =
			invoke(index, std::string{type->handler},
				   {{"path", iPath.string()}, {"name", iPath.stem().string()}, {"text", iText}}, nullptr, &ioUi);
	if (!result.ok)
		std::ignore = ioUi.draw({.kind = PluginWidgetKind::Text,
								 .label = std::format("The plugin failed: {}", result.error),
								 .emphasis = true});
	return result.ok;
}

auto PluginHost::findImporter(const std::filesystem::path& iPath, const std::string_view iId) const
		-> const PluginContribution* {
	const auto extension = iPath.extension().string();
	for (const auto* importer: getContributions(PluginContributionKind::Importer))
		if (importer->extension == extension && (iId.empty() || importer->id == iId))
			return importer;
	return nullptr;
}

auto PluginHost::runImporter(const std::string_view iId, const std::filesystem::path& iSource, const std::string& iText)
		-> expected<PluginImport, std::string> {
	const auto [index, importer] = locate(PluginContributionKind::Importer, iId);
	if (importer == nullptr) {
		OWL_WARN("Plugins: No importer '{}'.", iId)
		return unexpected<std::string>{std::format("no importer `{}`", iId)};
	}
	const auto result =
			invoke(index, std::string{importer->handler},
				   {{"path", iSource.string()}, {"name", iSource.stem().string()}, {"text", iText}}, nullptr, nullptr);
	if (!result.ok) {
		OWL_WARN("Plugins: Importer '{}' failed: {}.", iId, result.error)
		return unexpected<std::string>{result.error};
	}
	PluginImport output{.path = textOf(result.fields, "path"), .text = textOf(result.fields, "text")};
	if (output.path.empty()) {
		OWL_WARN("Plugins: Importer '{}' returned no path.", iId)
		return unexpected<std::string>{"the importer returned no `path`"};
	}
	return output;
}

}// namespace owl::nest::session
