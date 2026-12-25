/**
 * @file ComponentRegistration.cpp
 * @author Silmaen
 * @date 15/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "BuiltinCommands.h"

#include "../EntitySnapshot.h"
#include "CommandRegistry.h"
#include "CommandSupport.h"
#include "ComponentCommands.h"
#include "PrefabCommands.h"

#include <app/EngineContext.h>
#include <core/YamlEmitter.h>
#include <renderer/MeshCache.h>
#include <scene/ComponentRegistry.h>
#include <scene/SceneSerializer.h>
#include <scene/component/components.h>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <filesystem>
#include <format>
#include <optional>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

namespace owl::nest::commands {

namespace {

// Most material slots a mesh renderer accepts.
constexpr size_t g_maxMaterialSlots = 64;

auto optionalComponent(const std::string& iName) -> const scene::ComponentDescriptor* {
	const auto* desc = scene::ComponentRegistry::find(iName);
	return desc != nullptr && desc->optional ? desc : nullptr;
}

auto addByName(scene::Entity& ioEntity, const std::string& iName) -> std::optional<std::string> {
	const auto* desc = optionalComponent(iName);
	if (desc == nullptr || desc->has(ioEntity))
		return std::nullopt;
	desc->add(ioEntity);
	return desc->name;
}

auto removeByName(scene::Entity& ioEntity, const std::string& iName) -> std::optional<std::string> {
	const auto* desc = optionalComponent(iName);
	if (desc == nullptr || !desc->has(ioEntity))
		return std::nullopt;
	desc->remove(ioEntity);
	return desc->name;
}

auto addComponent(const shared<scene::Scene>& ioScene, const CommandArgs& iArgs) -> Prepared {
	auto entity = entityArg(*ioScene, iArgs, "entity");
	if (!entity)
		return unexpected<CommandFailure>{entity.error()};
	const auto name = iArgs.getText("component");
	auto before = EntitySnapshot::capture(*entity);
	const auto added = addByName(*entity, name);
	if (!added)
		return fail(CommandError::InvalidArgument,
					std::format("`{}` is not an optional component, or the entity already has it", name));
	auto overrides = PrefabOverrideChange::record(*entity, *ioScene, before.yamlData);
	auto command = mkUniq<AddComponentCommand>(std::move(before), EntitySnapshot::capture(*entity), *added);
	command->setPrefabOverrides(std::move(overrides));
	return PreparedCommand{.command = std::move(command), .applied = true, .entity = entity->getUUID()};
}

auto removeComponent(const shared<scene::Scene>& ioScene, const CommandArgs& iArgs) -> Prepared {
	auto entity = entityArg(*ioScene, iArgs, "entity");
	if (!entity)
		return unexpected<CommandFailure>{entity.error()};
	const auto name = iArgs.getText("component");
	auto before = EntitySnapshot::capture(*entity);
	const auto removed = removeByName(*entity, name);
	if (!removed)
		return fail(CommandError::InvalidArgument,
					std::format("`{}` is not an optional component of the entity", name));
	auto overrides = PrefabOverrideChange::record(*entity, *ioScene, before.yamlData);
	auto command = mkUniq<RemoveComponentCommand>(std::move(before), EntitySnapshot::capture(*entity), *removed);
	command->setPrefabOverrides(std::move(overrides));
	return PreparedCommand{.command = std::move(command), .applied = true, .entity = entity->getUUID()};
}

void mergeYaml(const core::YamlRef& ioTarget, const core::YamlNode& iPatch) {
	std::vector<std::pair<core::YamlRef, core::YamlNode>> pending{{ioTarget, iPatch}};
	while (!pending.empty()) {
		const auto [target, patch] = pending.back();
		pending.pop_back();
		for (const auto item: patch) {
			if (const auto field = target[item.getKey()]; field.isMap() && item.isMap())
				pending.emplace_back(field, item);
			else
				target.getOrAdd(item.getKey()).assign(item);
		}
	}
}

auto unknownField(const core::YamlNode& iBefore, const core::YamlNode& iAfter, const core::YamlNode& iPatch)
		-> std::optional<std::string> {
	for (const auto item: iPatch) {
		auto key = std::string{item.getKey()};
		if (!iBefore[key] && !iAfter[key])
			return key;
	}
	return std::nullopt;
}

auto mergedComponentYaml(const std::string& iComponentYaml, const std::string& iKey, const std::string& iValues,
						 const bool iReplace) -> expected<std::string, CommandFailure> {
	try {
		const core::YamlDocument patchDocument{iValues};
		const auto patch = patchDocument.getRoot();
		if (!patch.isMap())
			return fail(CommandError::InvalidArgument, "`values` must be a YAML or JSON map of fields");
		core::YamlDocument rootDocument{iComponentYaml};
		const auto root = rootDocument.getEditableRoot();
		const auto fields = root[iKey];
		if (!fields.isMap())
			return fail(CommandError::NotApplicable, std::format("`{}` has no editable fields", iKey));
		if (iReplace)
			fields.assign(patch);
		else
			mergeYaml(fields, patch);
		return rootDocument.emit();
	} catch (const std::exception& e) {
		return fail(CommandError::InvalidArgument, std::format("`values` is not valid YAML: {}", e.what()));
	}
}

auto setComponent(const shared<scene::Scene>& ioScene, const CommandArgs& iArgs) -> Prepared {
	const auto entity = entityArg(*ioScene, iArgs, "entity");
	if (!entity)
		return unexpected<CommandFailure>{entity.error()};
	const auto name = iArgs.getText("component");
	const auto* desc = scene::ComponentRegistry::find(name);
	if (desc == nullptr || !desc->has(*entity))
		return fail(CommandError::InvalidArgument, std::format("the entity has no component `{}`", name));
	const auto componentYaml = scene::SceneSerializer::serializeComponentToString(*entity, desc->key);
	if (componentYaml.empty())
		return fail(CommandError::NotApplicable, std::format("`{}` is not serializable", desc->key));
	const auto merged =
			mergedComponentYaml(componentYaml, desc->key, iArgs.getText("values"), iArgs.getBool("replace"));
	if (!merged)
		return unexpected<CommandFailure>{merged.error()};
	const auto beforeYaml = scene::SceneSerializer::serializeEntityToString(*entity);
	const auto entityYaml = scene::SceneSerializer::replaceComponentInString(beforeYaml, desc->key, *merged);
	if (entityYaml.empty() || !scene::SceneSerializer::applyEntityFromString(*entity, entityYaml)) {
		std::ignore = scene::SceneSerializer::applyEntityFromString(*entity, beforeYaml);
		return fail(CommandError::InvalidArgument, std::format("`{}` refused the values", desc->key));
	}
	const auto afterYaml = scene::SceneSerializer::serializeComponentToString(*entity, desc->key);
	const core::YamlDocument patchDocument{iArgs.getText("values")};
	const auto patch = patchDocument.getRoot();
	const core::YamlDocument componentDocument{componentYaml};
	const core::YamlDocument afterDocument{afterYaml};
	if (const auto field =
				unknownField(componentDocument.getRoot()[desc->key], afterDocument.getRoot()[desc->key], patch);
		field) {
		std::ignore = scene::SceneSerializer::applyEntityFromString(*entity, beforeYaml);
		return fail(CommandError::InvalidArgument, std::format("`{}` has no field `{}`", desc->key, *field));
	}
	auto command = mkUniq<ModifyEntityCommand>(entity->getUUID(), EntitySnapshot{entity->getUUID(), beforeYaml},
											   std::format("Edit {} of '{}'", desc->name, entity->getName()));
	command->setPrefabOverrides(PrefabOverrideChange::record(*entity, *ioScene, beforeYaml));
	command->captureAfter(*entity);
	return PreparedCommand{.command = std::move(command),
						   .applied = true,
						   .entity = entity->getUUID(),
						   .data = {{"component", desc->key}}};
}

auto setComponentField(const shared<scene::Scene>& ioScene, const CommandArgs& iArgs) -> Prepared {
	const auto value = iArgs.getText("value");
	core::YamlEmitter values;
	values << core::yaml::Flow << core::yaml::BeginMap << core::yaml::Key << iArgs.getText("field")
		   << core::yaml::Value;
	// A list or a map is given as YAML; anything else is one scalar, quoted so a text keeps its punctuation.
	if (value.starts_with('[') || value.starts_with('{'))
		values << core::YamlDocument{value}.getRoot();
	else
		values << core::yaml::DoubleQuoted << value;
	values << core::yaml::EndMap;
	const CommandArgs args{{"entity", iArgs.getValues().at("entity")},
						   {"component", iArgs.getText("component")},
						   {"values", std::string{values.str()}},
						   {"replace", false}};
	return setComponent(ioScene, args);
}

auto assignMaterial(const shared<scene::Scene>& ioScene, const CommandArgs& iArgs) -> Prepared {
	const auto entity = entityArg(*ioScene, iArgs, "entity");
	if (!entity)
		return unexpected<CommandFailure>{entity.error()};
	if (!entity->hasComponent<scene::component::MeshRenderer>())
		return fail(CommandError::InvalidArgument, "the entity has no `MeshRenderer`");
	const auto slot = iArgs.get<int64_t>("slot").value_or(-1);
	const auto material = iArgs.getText("material");
	if (!material.empty() && std::filesystem::path{material}.extension() != ".owlmat")
		return fail(CommandError::InvalidArgument, "`material` must be a `.owlmat` file or empty");
	auto& meshRenderer = entity->getComponent<scene::component::MeshRenderer>();
	// The renderer loads the mesh at its first frame; a session that draws none (headless) loads it here.
	if (auto* context = ioScene->getEngineContext(); !meshRenderer.mesh && context != nullptr)
		meshRenderer.mesh = context->getMeshCache().get(meshRenderer.meshPath);
	const size_t loaded = meshRenderer.mesh ? meshRenderer.mesh->getSubmeshes().size() : 0;
	const size_t known = std::max(meshRenderer.materials.size(), loaded);
	if (slot < -1 || (slot >= 0 && loaded != 0 && static_cast<size_t>(slot) >= loaded) ||
		(slot >= 0 && static_cast<size_t>(slot) >= g_maxMaterialSlots))
		return fail(CommandError::InvalidArgument, std::format("slot {} does not exist", slot));
	if (slot < 0 && known == 0)
		return fail(CommandError::NotApplicable, "the mesh has no material slot yet");
	const auto beforeYaml = scene::SceneSerializer::serializeEntityToString(*entity);
	const size_t first = slot < 0 ? 0 : static_cast<size_t>(slot);
	const size_t end = slot < 0 ? known : first + 1;
	if (meshRenderer.materials.size() < end)
		meshRenderer.materials.resize(end);
	for (size_t index = first; index < end; ++index) {
		meshRenderer.materials[index].material = material;
		meshRenderer.materials[index].invalidate();
	}
	auto command = mkUniq<ModifyEntityCommand>(entity->getUUID(), EntitySnapshot{entity->getUUID(), beforeYaml},
											   std::format("Assign material to '{}'", entity->getName()));
	command->setPrefabOverrides(PrefabOverrideChange::record(*entity, *ioScene, beforeYaml));
	command->captureAfter(*entity);
	return PreparedCommand{.command = std::move(command),
						   .applied = true,
						   .entity = entity->getUUID(),
						   .data = {{"slot", slot}, {"material", material}}};
}

}// namespace

void registerComponentCommands(CommandRegistry& ioRegistry) {
	ioRegistry.add({.name = "component.add",
					.description = "Add an optional component, with its default values, to an entity.",
					.args = {entitySpec("Entity changed."),
							 {.name = "component",
							  .type = ArgType::Text,
							  .required = true,
							  .description = "Component name (`Sprite Renderer`) or file key (`SpriteRenderer`)."}},
					.factory = addComponent});
	ioRegistry.add({.name = "component.remove",
					.description = "Remove an optional component from an entity.",
					.args = {entitySpec("Entity changed."),
							 {.name = "component",
							  .type = ArgType::Text,
							  .required = true,
							  .description = "Component name or file key."}},
					.factory = removeComponent});
	ioRegistry.add(
			{.name = "component.set",
			 .description = "Change fields of a component of an entity: the values are merged into its current state.",
			 .args = {entitySpec("Entity changed."),
					  {.name = "component",
					   .type = ArgType::Text,
					   .required = true,
					   .description = "Component name or file key."},
					  {.name = "values",
					   .type = ArgType::Text,
					   .required = true,
					   .description = "YAML or JSON map of the fields to change, as in the scene file "
									  "(`{color: [1, 0, 0, 1]}`)."},
					  {.name = "replace",
					   .type = ArgType::Bool,
					   .description = "Replace every field by `values` instead of merging them (the inspector edits).",
					   .defaultValue = false}},
			 .factory = setComponent});
	ioRegistry.add(
			{.name = "component.set_field",
			 .description = "Change one field of a component of an entity, without writing YAML.",
			 .args = {entitySpec("Entity changed."),
					  {.name = "component",
					   .type = ArgType::Text,
					   .required = true,
					   .description = "Component name or file key."},
					  {.name = "field", .type = ArgType::Text, .required = true, .description = "Name of the field."},
					  {.name = "value",
					   .type = ArgType::Text,
					   .required = true,
					   .description =
							   "The value: a number, `true` / `false` or a text as they are, a vector or a colour "
							   "as a list (`[1, 0, 0, 1]`)."}},
			 .factory = setComponentField});
	ioRegistry.add(
			{.name = "material.assign",
			 .description =
					 "Give a submesh slot of a `MeshRenderer` a `.owlmat` material, or the file's own material when "
					 "empty.",
			 .args = {entitySpec("Entity with a `MeshRenderer`."),
					  {.name = "slot",
					   .type = ArgType::Integer,
					   .description = "Submesh slot, from 0; -1 for every slot.",
					   .defaultValue = int64_t{-1}},
					  {.name = "material",
					   .type = ArgType::Text,
					   .description = "Asset path of the `.owlmat`; empty to clear.",
					   .defaultValue = std::string{}}},
			 .factory = assignMaterial});
}

}// namespace owl::nest::commands
