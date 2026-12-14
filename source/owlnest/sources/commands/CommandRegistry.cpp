/**
 * @file CommandRegistry.cpp
 * @author Silmaen
 * @date 08/10/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "CommandRegistry.h"

#include "../EntitySnapshot.h"
#include "../UndoManager.h"
#include "AppContext.h"
#include "AssetCommands.h"
#include "BehaviourTreeCommands.h"
#include "CommandJournal.h"
#include "ComponentCommands.h"
#include "DataTableCommands.h"
#include "DialogueCommands.h"
#include "DocumentCommands.h"
#include "EntityCommands.h"
#include "ExtensionCommands.h"
#include "HierarchyCommands.h"
#include "HudCommands.h"
#include "HudThemeCommands.h"
#include "Macro.h"
#include "MaterialCommands.h"
#include "NavCommands.h"
#include "PrefabCommands.h"
#include "SceneSettingsCommands.h"
#include "SequenceCommands.h"
#include "SplineCommands.h"
#include "WalkAreaCommands.h"
#include "core/Log.h"

#include <app/EngineContext.h>
#include <core/utils/LookupTable.h>
#include <data/geometry/MeshLoader.h>
#include <renderer/Material.h>
#include <renderer/MeshCache.h>
#include <renderer/RenderLayerFactory.h>
#include <renderer/RenderStack.h>
#include <renderer/Renderer.h>
#include <scene/ComponentRegistry.h>
#include <scene/HudLibrary.h>
#include <scene/HudTheme.h>
#include <scene/PrefabSerializer.h>
#include <scene/SceneSerializer.h>
#include <scene/component/components.h>
#include <script/visual/VisualScript.h>
#include <sound/AudioEffects.h>
#include <sound/Bus.h>
#include <sound/SoundCue.h>
#include <sound/SoundSystem.h>

#include <core/YamlEmitter.h>

#include <algorithm>
#include <array>
#include <cctype>
#include <charconv>
#include <cmath>
#include <cstddef>
#include <exception>
#include <filesystem>
#include <format>
#include <iterator>
#include <limits>
#include <numbers>
#include <optional>
#include <sstream>
#include <system_error>
#include <tuple>
#include <utility>

namespace owl::nest::commands {

namespace {

using Prepared = expected<PreparedCommand, CommandFailure>;

// Most material slots a mesh renderer accepts.
constexpr size_t g_maxMaterialSlots = 64;

auto fail(const CommandError iError, std::string iMessage) -> unexpected<CommandFailure> {
	return unexpected<CommandFailure>{CommandFailure{.error = iError, .message = std::move(iMessage)}};
}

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

auto entityArg(const scene::Scene& iScene, const CommandArgs& iArgs, const std::string& iName)
		-> expected<scene::Entity, CommandFailure> {
	const auto& values = iArgs.getValues();
	const auto found = values.find(iName);
	if (found == values.end())
		return fail(CommandError::MissingArgument, std::format("argument `{}` is missing", iName));
	if (auto entity = CommandRegistry::resolveEntity(iScene, found->second); entity)
		return *entity;
	return fail(CommandError::UnknownEntity, std::format("no entity matches `{}`", iName));
}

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

auto createEntity(const shared<scene::Scene>& ioScene, const CommandArgs& iArgs) -> Prepared {
	std::optional<scene::Entity> parent;
	if (iArgs.has("parent")) {
		auto found = entityArg(*ioScene, iArgs, "parent");
		if (!found)
			return unexpected<CommandFailure>{found.error()};
		parent = *found;
	}
	auto entity = ioScene->createEntity(iArgs.getText("name", "Empty Entity"));
	if (parent)
		ioScene->setParent(entity, *parent);
	return PreparedCommand{.command = mkUniq<CreateEntityCommand>(entity), .applied = true, .entity = entity.getUUID()};
}

auto deleteEntity(const shared<scene::Scene>& ioScene, const CommandArgs& iArgs) -> Prepared {
	const auto entity = entityArg(*ioScene, iArgs, "entity");
	if (!entity)
		return unexpected<CommandFailure>{entity.error()};
	if (iArgs.getBool("children"))
		return PreparedCommand{.command = mkUniq<DeleteSubtreeCommand>(*entity, *ioScene), .applied = false};
	return PreparedCommand{.command = mkUniq<DeleteEntityCommand>(*entity, *ioScene), .applied = false};
}

auto duplicateEntity(const shared<scene::Scene>& ioScene, const CommandArgs& iArgs) -> Prepared {
	const auto entity = entityArg(*ioScene, iArgs, "entity");
	if (!entity)
		return unexpected<CommandFailure>{entity.error()};
	if (iArgs.getBool("children")) {
		const auto copy = ioScene->duplicateSubtree(*entity);
		return PreparedCommand{.command = mkUniq<DuplicateSubtreeCommand>(*entity, copy, *ioScene),
							   .applied = true,
							   .entity = copy.getUUID()};
	}
	const auto copy = ioScene->duplicateEntity(*entity);
	return PreparedCommand{.command = mkUniq<DuplicateEntityCommand>(*entity, copy),
						   .applied = true,
						   .entity = copy.getUUID()};
}

auto reparentEntity(const shared<scene::Scene>& ioScene, const CommandArgs& iArgs) -> Prepared {
	const auto entity = entityArg(*ioScene, iArgs, "entity");
	if (!entity)
		return unexpected<CommandFailure>{entity.error()};
	if (!iArgs.has("parent"))
		return PreparedCommand{.command = mkUniq<UnparentCommand>(*entity, *ioScene),
							   .applied = false,
							   .entity = entity->getUUID()};
	const auto parent = entityArg(*ioScene, iArgs, "parent");
	if (!parent)
		return unexpected<CommandFailure>{parent.error()};
	if (*parent == *entity)
		return fail(CommandError::NotApplicable, "an entity cannot be its own parent");
	return PreparedCommand{.command = mkUniq<ReparentCommand>(*entity, parent->getUUID(), *ioScene),
						   .applied = false,
						   .entity = entity->getUUID()};
}

auto attachSocket(const shared<scene::Scene>& ioScene, const CommandArgs& iArgs) -> Prepared {
	const auto entity = entityArg(*ioScene, iArgs, "entity");
	if (!entity)
		return unexpected<CommandFailure>{entity.error()};
	const auto owner = entityArg(*ioScene, iArgs, "owner");
	if (!owner)
		return unexpected<CommandFailure>{owner.error()};
	const auto socket = iArgs.getText("socket");
	if (*owner == *entity ||
		ioScene->isInSubtree(static_cast<entt::entity>(*owner), static_cast<entt::entity>(*entity)))
		return fail(CommandError::NotApplicable, "an entity cannot be attached to itself or to one of its children");
	if (!ioScene->getSocketTransform(*owner, socket))
		return fail(CommandError::InvalidArgument, std::format("`{}` has no socket `{}`", owner->getName(), socket));
	return PreparedCommand{.command = mkUniq<SocketCommand>(*entity, owner->getUUID(), socket, *ioScene),
						   .applied = false,
						   .entity = entity->getUUID()};
}

auto detachSocket(const shared<scene::Scene>& ioScene, const CommandArgs& iArgs) -> Prepared {
	const auto entity = entityArg(*ioScene, iArgs, "entity");
	if (!entity)
		return unexpected<CommandFailure>{entity.error()};
	if (!entity->hasComponent<scene::component::SocketAttachment>())
		return fail(CommandError::NotApplicable, std::format("`{}` is attached to no socket", entity->getName()));
	return PreparedCommand{.command = mkUniq<SocketCommand>(*entity, core::UUID{0}, std::string{}, *ioScene),
						   .applied = false,
						   .entity = entity->getUUID()};
}

template<typename Edit>
auto modifyEntity(const shared<scene::Scene>& ioScene, scene::Entity iEntity, const std::string& iDescription,
				  Edit&& iEdit) -> Prepared;

auto setSocket(const shared<scene::Scene>& ioScene, const CommandArgs& iArgs) -> Prepared {
	const auto entity = entityArg(*ioScene, iArgs, "entity");
	if (!entity)
		return unexpected<CommandFailure>{entity.error()};
	const auto name = iArgs.getText("socket");
	if (!entity->hasComponent<scene::component::MeshSockets>() ||
		entity->getComponent<scene::component::MeshSockets>().find(name) == nullptr)
		return fail(CommandError::NotApplicable,
					std::format("`{}` has no socket `{}` in its Mesh Sockets", entity->getName(), name));
	return modifyEntity(ioScene, *entity, std::format("Move socket {} of '{}'", name, entity->getName()),
						[&iArgs, &name](scene::Entity& ioEntity) -> void {
							auto& sockets = ioEntity.getComponent<scene::component::MeshSockets>().sockets;
							const auto found =
									std::ranges::find(sockets, name, &scene::component::MeshSockets::Socket::name);
							if (const auto translation = iArgs.getVec3("translation"); translation)
								found->offset.translation() = *translation;
							if (const auto rotation = iArgs.getVec3("rotation"); rotation)
								found->offset.rotation() = *rotation;
							if (const auto scale = iArgs.getVec3("scale"); scale)
								found->offset.scale() = *scale;
							if (iArgs.has("bone"))
								found->bone = iArgs.getText("bone");
						});
}

template<typename Edit>
auto modifyEntity(const shared<scene::Scene>& ioScene, scene::Entity iEntity, const std::string& iDescription,
				  Edit&& iEdit) -> Prepared {
	auto before = EntitySnapshot::capture(iEntity);
	const auto beforeYaml = before.yamlData;
	std::forward<Edit>(iEdit)(iEntity);
	auto command = mkUniq<ModifyEntityCommand>(iEntity.getUUID(), std::move(before), iDescription);
	command->setPrefabOverrides(PrefabOverrideChange::record(iEntity, *ioScene, beforeYaml));
	command->captureAfter(iEntity);
	return PreparedCommand{.command = std::move(command), .applied = true, .entity = iEntity.getUUID()};
}

auto renameEntity(const shared<scene::Scene>& ioScene, const CommandArgs& iArgs) -> Prepared {
	const auto entity = entityArg(*ioScene, iArgs, "entity");
	if (!entity)
		return unexpected<CommandFailure>{entity.error()};
	const auto name = iArgs.getText("name");
	return modifyEntity(
			ioScene, *entity, std::format("Rename '{}'", entity->getName()),
			[&name](scene::Entity& ioEntity) -> void { ioEntity.getComponent<scene::component::Tag>().tag = name; });
}

auto setTransform(const shared<scene::Scene>& ioScene, const CommandArgs& iArgs) -> Prepared {
	const auto entity = entityArg(*ioScene, iArgs, "entity");
	if (!entity)
		return unexpected<CommandFailure>{entity.error()};
	const auto translation = iArgs.getVec3("translation");
	const auto rotation = iArgs.getVec3("rotation");
	const auto scale = iArgs.getVec3("scale");
	if (!translation && !rotation && !scale)
		return fail(CommandError::MissingArgument, "give `translation`, `rotation` or `scale`");
	return modifyEntity(ioScene, *entity, std::format("Move '{}'", entity->getName()),
						[&](scene::Entity& ioEntity) -> void {
							auto& transform = ioEntity.getComponent<scene::component::Transform>().transform;
							if (translation)
								transform.translation() = *translation;
							if (rotation)
								transform.rotation() = *rotation;
							if (scale)
								transform.scale() = *scale;
						});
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

auto assetRelativePath(const std::filesystem::path& iPath) -> std::string {
	if (!app::Application::instanced())
		return {};
	for (const auto& [title, assetsPath]: app::Application::get().getAssetDirectories()) {
		if (const auto rel = iPath.lexically_relative(assetsPath); !rel.empty() && *rel.begin() != "..")
			return rel.generic_string();
	}
	return {};
}

auto instantiatePrefab(const shared<scene::Scene>& ioScene, const CommandArgs& iArgs) -> Prepared {
	const std::filesystem::path path = iArgs.getText("path");
	if (!exists(path))
		return fail(CommandError::InvalidArgument, std::format("prefab {} not found", path.string()));
	const auto assetPath = iArgs.has("asset_path") ? iArgs.getText("asset_path") : assetRelativePath(path);
	const auto root = scene::PrefabSerializer::instantiate(path, ioScene, assetPath);
	if (!root)
		return fail(CommandError::NotApplicable, std::format("prefab {} could not be instantiated", path.string()));
	const auto info = scene::PrefabSerializer::readInfo(path);
	const auto name = info.has_value() ? info->name : path.stem().string();
	return PreparedCommand{.command = mkUniq<InstantiatePrefabCommand>(root, *ioScene, name),
						   .applied = true,
						   .entity = root.getUUID()};
}

auto createMesh(const shared<scene::Scene>& ioScene, const CommandArgs& iArgs) -> Prepared {
	const std::filesystem::path path = iArgs.getText("path");
	if (!data::geometry::MeshLoader::isMeshAsset(path))
		return fail(CommandError::InvalidArgument,
					std::format("`{}` is not a mesh file (.gltf, .glb, .obj)", path.string()));
	if (!exists(path))
		return fail(CommandError::InvalidArgument, std::format("mesh {} not found", path.string()));
	std::optional<scene::Entity> parent;
	if (iArgs.has("parent")) {
		auto found = entityArg(*ioScene, iArgs, "parent");
		if (!found)
			return unexpected<CommandFailure>{found.error()};
		parent = *found;
	}
	const auto assetPath = iArgs.has("asset_path") ? iArgs.getText("asset_path") : assetRelativePath(path);
	auto entity = ioScene->createEntity(iArgs.getText("name", path.stem().string()));
	if (const auto translation = iArgs.getVec3("translation"); translation)
		entity.getComponent<scene::component::Transform>().transform.translation() = *translation;
	entity.addComponent<scene::component::MeshRenderer>().setMeshPath(
			assetPath.empty() ? path : std::filesystem::path{assetPath});
	if (const auto layer = iArgs.getText("layer"); !layer.empty())
		entity.addComponent<scene::component::RendererTag>().rendererName = layer;
	if (parent)
		ioScene->setParent(entity, *parent);
	return PreparedCommand{.command = mkUniq<CreateEntityCommand>(entity), .applied = true, .entity = entity.getUUID()};
}

auto createLight(const shared<scene::Scene>& ioScene, const CommandArgs& iArgs) -> Prepared {
	const auto kind = iArgs.getText("type");
	using LightType = scene::component::Light::Type;
	std::optional<LightType> type;
	if (kind == "Directional")
		type = LightType::Directional;
	else if (kind == "Point")
		type = LightType::Point;
	else if (kind == "Spot")
		type = LightType::Spot;
	else if (kind == "Rectangle")
		type = LightType::Rectangle;
	else if (kind == "Disc")
		type = LightType::Disc;
	else if (kind == "Sphere")
		type = LightType::Sphere;
	if (!type)
		return fail(CommandError::InvalidArgument, std::format("`{}` is not a light type", kind));
	constexpr float degree = std::numbers::pi_v<float> / 180.f;
	std::optional<scene::Entity> parent;
	if (iArgs.has("parent")) {
		auto found = entityArg(*ioScene, iArgs, "parent");
		if (!found)
			return unexpected<CommandFailure>{found.error()};
		parent = *found;
	}
	auto entity = ioScene->createEntity(iArgs.getText("name", kind + " Light"));
	auto& transform = entity.getComponent<scene::component::Transform>().transform;
	if (const auto translation = iArgs.getVec3("translation"); translation)
		transform.translation() = *translation;
	else if (*type != LightType::Directional)
		transform.translation() = {0.f, 3.f, 0.f};
	// A sun starts tilted down, so that it lights a default scene.
	if (*type == LightType::Directional)
		transform.rotation() = {-50.f * degree, 30.f * degree, 0.f};
	else if (*type == LightType::Spot || *type == LightType::Rectangle || *type == LightType::Disc)
		transform.rotation() = {-90.f * degree, 0.f, 0.f};
	entity.addComponent<scene::component::Light>().type = *type;
	if (parent)
		ioScene->setParent(entity, *parent);
	return PreparedCommand{.command = mkUniq<CreateEntityCommand>(entity), .applied = true, .entity = entity.getUUID()};
}

auto createReflectionProbe(const shared<scene::Scene>& ioScene, const CommandArgs& iArgs) -> Prepared {
	std::optional<scene::Entity> parent;
	if (iArgs.has("parent")) {
		auto found = entityArg(*ioScene, iArgs, "parent");
		if (!found)
			return unexpected<CommandFailure>{found.error()};
		parent = *found;
	}
	auto entity = ioScene->createEntity(iArgs.getText("name", "Reflection Probe"));
	auto& transform = entity.getComponent<scene::component::Transform>().transform;
	transform.translation() = iArgs.getVec3("translation").value_or(math::vec3{0.f, 1.5f, 0.f});
	entity.addComponent<scene::component::ReflectionProbe>();
	if (parent)
		ioScene->setParent(entity, *parent);
	return PreparedCommand{.command = mkUniq<CreateEntityCommand>(entity), .applied = true, .entity = entity.getUUID()};
}

auto captureReflectionProbes(const CommandContext& iContext, const CommandArgs& /*iArgs*/)
		-> expected<CommandResult, CommandFailure> {
	iContext.scene->requestReflectionProbeCapture();
	const auto count = iContext.scene->view<scene::component::ReflectionProbe>().size();
	return CommandResult{.entity = core::UUID{0},
						 .description = std::format("Capture {} reflection probes", count),
						 .data = {{"count", std::to_string(count)}}};
}

auto createParticleEmitter(const shared<scene::Scene>& ioScene, const CommandArgs& iArgs) -> Prepared {
	const auto kind = iArgs.getText("type", "Fire");
	using Preset = renderer::ParticlePreset;
	constexpr std::array<std::pair<std::string_view, Preset>, 5> presets{{{"Fire", Preset::Fire},
																		  {"Smoke", Preset::Smoke},
																		  {"Sparks", Preset::Sparks},
																		  {"Magic", Preset::Magic},
																		  {"Snow", Preset::Snow}}};
	const auto* const match = core::utils::findEntry(presets, kind, &decltype(presets)::value_type::first);
	const auto preset = match == nullptr ? std::nullopt : std::optional{match->second};
	if (!preset)
		return unexpected<CommandFailure>{
				CommandFailure{.error = CommandError::InvalidArgument,
							   .message = std::format("Unknown particle preset '{}'.", kind)}};
	std::optional<scene::Entity> parent;
	if (iArgs.has("parent")) {
		auto found = entityArg(*ioScene, iArgs, "parent");
		if (!found)
			return unexpected<CommandFailure>{found.error()};
		parent = *found;
	}
	auto entity = ioScene->createEntity(iArgs.getText("name", std::format("{} Particles", kind)));
	entity.getComponent<scene::component::Transform>().transform.translation() =
			iArgs.getVec3("translation").value_or(math::vec3{0.f, 0.f, 0.f});
	entity.addComponent<scene::component::ParticleEmitter>().settings = renderer::makeParticlePreset(*preset);
	if (parent)
		ioScene->setParent(entity, *parent);
	return PreparedCommand{.command = mkUniq<CreateEntityCommand>(entity), .applied = true, .entity = entity.getUUID()};
}

auto createPlanet(const shared<scene::Scene>& ioScene, const CommandArgs& iArgs) -> Prepared {
	std::optional<scene::Entity> parent;
	if (iArgs.has("parent")) {
		auto found = entityArg(*ioScene, iArgs, "parent");
		if (!found)
			return unexpected<CommandFailure>{found.error()};
		parent = *found;
	}
	const double radius = iArgs.get<double>("radius").value_or(renderer::PlanetSettings{}.radius);
	if (!std::isfinite(radius) || radius < 1.0)
		return fail(CommandError::InvalidArgument, "`radius` must be at least 1");
	auto entity = ioScene->createEntity(iArgs.getText("name", "Planet"));
	entity.getComponent<scene::component::Transform>().transform.translation() =
			iArgs.getVec3("translation").value_or(math::vec3{0.f, 0.f, 0.f});
	auto& planet = entity.addComponent<scene::component::Planet>();
	planet.settings.radius = radius;
	planet.settings.heightScale = static_cast<float>(radius * 0.03);
	planet.settings.atmosphereHeight = static_cast<float>(radius * 0.08);
	planet.graph = iArgs.getText("graph");
	if (parent)
		ioScene->setParent(entity, *parent);
	return PreparedCommand{.command = mkUniq<CreateEntityCommand>(entity), .applied = true, .entity = entity.getUUID()};
}

// Cell coordinates written `x y z`, several separated by `;`.
auto parseCells(const std::string& iText) -> std::optional<std::vector<math::vec3i>> {
	std::vector<math::vec3i> cells;
	std::string normalised = iText;
	std::ranges::replace(normalised, ',', ' ');
	size_t start = 0;
	while (start <= normalised.size()) {
		const size_t end = std::min(normalised.find(';', start), normalised.size());
		const std::string item = normalised.substr(start, end - start);
		start = end + 1;
		if (item.find_first_not_of(" \t") == std::string::npos)
			continue;
		std::istringstream stream{item};
		math::vec3i cell{0, 0, 0};
		if (!(stream >> cell.x() >> cell.y() >> cell.z()))
			return std::nullopt;
		if (std::string rest; stream >> rest)
			return std::nullopt;
		cells.push_back(cell);
	}
	return cells;
}

auto toCell(const math::vec3& iVector) -> math::vec3i {
	return {static_cast<int32_t>(std::lround(iVector.x())), static_cast<int32_t>(std::lround(iVector.y())),
			static_cast<int32_t>(std::lround(iVector.z()))};
}

auto partitionEdit(const shared<scene::Scene>& ioScene, const scene::WorldPartitionSettings& iAfter,
				   std::string iDescription) -> Prepared {
	const auto& before = ioScene->getWorldPartitionSettings();
	const auto after = iAfter.clamped();
	if (after == before)
		return fail(CommandError::NotApplicable, "the world partition already has these settings");
	return PreparedCommand{.command = mkUniq<SetWorldPartitionCommand>(before, after, std::move(iDescription)),
						   .applied = false};
}

auto setWorldPartition(const shared<scene::Scene>& ioScene, const CommandArgs& iArgs) -> Prepared {
	auto after = ioScene->getWorldPartitionSettings();
	after.enabled = iArgs.getBool("enabled", after.enabled);
	for (const auto& [name, field]: {std::pair{"cell_size", &scene::WorldPartitionSettings::cellSize},
									 std::pair{"load_radius", &scene::WorldPartitionSettings::loadRadius},
									 std::pair{"unload_radius", &scene::WorldPartitionSettings::unloadRadius}}) {
		if (const auto value = iArgs.get<double>(name); value) {
			if (!std::isfinite(*value) || *value < 0.0)
				return fail(CommandError::InvalidArgument, std::format("`{}` must be a positive number", name));
			after.*field = *value;
		}
	}
	if (iArgs.has("load_radius") && !iArgs.has("unload_radius"))
		after.unloadRadius = std::max(after.unloadRadius, after.loadRadius);
	return partitionEdit(ioScene, after, "Edit the world partition");
}

auto addWorldCell(const shared<scene::Scene>& ioScene, const CommandArgs& iArgs) -> Prepared {
	const auto cell = toCell(iArgs.getVec3("cell").value_or(math::vec3{0.f, 0.f, 0.f}));
	const auto scenePath = iArgs.getText("scene");
	if (scenePath.empty())
		return fail(CommandError::MissingArgument, "give the `scene` of the cell");
	auto after = ioScene->getWorldPartitionSettings();
	if (after.findCell(cell) != nullptr)
		return fail(CommandError::NotApplicable,
					std::format("the cell {} {} {} already has a scene", cell.x(), cell.y(), cell.z()));
	after.cells.push_back({.coords = cell, .scene = scenePath});
	return partitionEdit(ioScene, after, std::format("Add the world cell {} {} {}", cell.x(), cell.y(), cell.z()));
}

auto setWorldCellScene(const shared<scene::Scene>& ioScene, const CommandArgs& iArgs) -> Prepared {
	const auto cell = toCell(iArgs.getVec3("cell").value_or(math::vec3{0.f, 0.f, 0.f}));
	auto after = ioScene->getWorldPartitionSettings();
	const auto found =
			std::ranges::find_if(after.cells, [&](const auto& iCell) -> bool { return iCell.coords == cell; });
	if (found == after.cells.end())
		return fail(CommandError::InvalidArgument,
					std::format("no world cell at {} {} {}", cell.x(), cell.y(), cell.z()));
	found->scene = iArgs.getText("scene");
	if (found->scene.empty())
		return fail(CommandError::MissingArgument, "give the `scene` of the cell");
	return partitionEdit(ioScene, after, "Change the scene of a world cell");
}

auto selectedCells(const scene::WorldPartitionSettings& iSettings, const CommandArgs& iArgs)
		-> expected<std::vector<math::vec3i>, CommandFailure> {
	const auto cells = parseCells(iArgs.getText("cells"));
	if (!cells)
		return fail(CommandError::InvalidArgument, "`cells` must read `x y z; x y z`");
	if (cells->empty())
		return fail(CommandError::MissingArgument, "give the `cells`");
	for (const auto& cell: *cells)
		if (iSettings.findCell(cell) == nullptr)
			return fail(CommandError::InvalidArgument,
						std::format("no world cell at {} {} {}", cell.x(), cell.y(), cell.z()));
	return *cells;
}

auto removeWorldCells(const shared<scene::Scene>& ioScene, const CommandArgs& iArgs) -> Prepared {
	auto after = ioScene->getWorldPartitionSettings();
	const auto cells = selectedCells(after, iArgs);
	if (!cells)
		return unexpected<CommandFailure>{cells.error()};
	std::erase_if(after.cells, [&](const auto& iCell) -> bool { return std::ranges::contains(*cells, iCell.coords); });
	return partitionEdit(ioScene, after, std::format("Remove {} world cell(s)", cells->size()));
}

auto moveWorldCells(const shared<scene::Scene>& ioScene, const CommandArgs& iArgs) -> Prepared {
	auto after = ioScene->getWorldPartitionSettings();
	const auto cells = selectedCells(after, iArgs);
	if (!cells)
		return unexpected<CommandFailure>{cells.error()};
	const auto offset = toCell(iArgs.getVec3("offset").value_or(math::vec3{0.f, 0.f, 0.f}));
	if (offset == math::vec3i{0, 0, 0})
		return fail(CommandError::NotApplicable, "the offset is zero");
	for (auto& cell: after.cells) {
		if (std::ranges::contains(*cells, cell.coords))
			cell.coords = cell.coords + offset;
		else if (std::ranges::contains(*cells, cell.coords - offset))
			return fail(CommandError::NotApplicable, std::format("the cell {} {} {} is in the way", cell.coords.x(),
																 cell.coords.y(), cell.coords.z()));
	}
	return partitionEdit(ioScene, after, std::format("Move {} world cell(s)", cells->size()));
}

auto previewParticles(const CommandContext& iContext, const CommandArgs& iArgs)
		-> expected<CommandResult, CommandFailure> {
	const auto action = iArgs.getText("action", "Restart");
	std::optional<scene::Entity> only;
	if (iArgs.has("entity")) {
		auto found = entityArg(*iContext.scene, iArgs, "entity");
		if (!found)
			return unexpected<CommandFailure>{found.error()};
		only = *found;
	}
	size_t count = 0;
	for (const auto [handle, emitter]: iContext.scene->view<scene::component::ParticleEmitter>().each()) {
		if (only && only->operator entt::entity() != handle)
			continue;
		auto& system = emitter.m_slot.system;
		if (!system)
			continue;
		if (action == "Play")
			system->play();
		else if (action == "Pause")
			system->pause();
		else if (action == "Stop")
			system->stop();
		else if (action == "Burst")
			system->emit(std::max(emitter.settings.burst, 10u));
		else
			system->restart();
		++count;
	}
	return CommandResult{.entity = only ? only->getUUID() : core::UUID{0},
						 .description = std::format("{} {} particle emitters", action, count),
						 .data = {{"count", std::to_string(count)}}};
}

auto createLight2D(const shared<scene::Scene>& ioScene, const CommandArgs& iArgs) -> Prepared {
	const auto kind = iArgs.getText("type");
	using LightType = scene::component::Light2D::Type;
	std::optional<LightType> type;
	if (kind == "Ambient")
		type = LightType::Ambient;
	else if (kind == "Point")
		type = LightType::Point;
	else if (kind == "Spot")
		type = LightType::Spot;
	if (!type)
		return fail(CommandError::InvalidArgument, std::format("`{}` is not a 2D light type", kind));
	std::optional<scene::Entity> parent;
	if (iArgs.has("parent")) {
		auto found = entityArg(*ioScene, iArgs, "parent");
		if (!found)
			return unexpected<CommandFailure>{found.error()};
		parent = *found;
	}
	auto entity = ioScene->createEntity(iArgs.getText("name", kind + " Light 2D"));
	if (const auto translation = iArgs.getVec3("translation"); translation)
		entity.getComponent<scene::component::Transform>().transform.translation() = *translation;
	auto& light = entity.addComponent<scene::component::Light2D>();
	light.type = *type;
	// An ambient light starts as a dim night, so that a first point light shows.
	if (*type == LightType::Ambient)
		light.intensity = 0.3f;
	if (parent)
		ioScene->setParent(entity, *parent);
	return PreparedCommand{.command = mkUniq<CreateEntityCommand>(entity), .applied = true, .entity = entity.getUUID()};
}

auto setSceneHud(const shared<scene::Scene>& ioScene, const CommandArgs& iArgs) -> Prepared {
	std::optional<std::string> path;
	if (!iArgs.getBool("use_default"))
		path = iArgs.getText("path");
	if (path && !path->empty() && std::filesystem::path{*path}.extension() != ".owlhud")
		return fail(CommandError::InvalidArgument, std::format("`{}` is not an `.owlhud` file", *path));
	if (path == ioScene->getHudPath())
		return fail(CommandError::NotApplicable, "the scene already has this HUD");
	return PreparedCommand{.command = mkUniq<SetSceneHudCommand>(ioScene->getHudPath(), path), .applied = false};
}

auto setSceneHudTheme(const shared<scene::Scene>& ioScene, const CommandArgs& iArgs) -> Prepared {
	std::optional<std::string> path;
	if (!iArgs.getBool("use_default"))
		path = iArgs.getText("path");
	if (path && !path->empty() && !scene::HudTheme::isTheme(*path))
		return fail(CommandError::InvalidArgument, std::format("`{}` is not an `.owlhudtheme` file", *path));
	if (path == ioScene->getHudThemePath())
		return fail(CommandError::NotApplicable, "the scene already has this HUD theme");
	return PreparedCommand{.command = mkUniq<SetSceneHudThemeCommand>(ioScene->getHudThemePath(), path),
						   .applied = false};
}

auto setSceneRenderers(const shared<scene::Scene>& ioScene, const CommandArgs& iArgs) -> Prepared {
	const auto text = iArgs.getText("config");
	const auto after =
			text.empty() ? renderer::EnabledRenderersConfig{} : renderer::EnabledRenderersConfig::fromYaml(text);
	const auto& current = ioScene->getEnabledRenderers();
	const auto before = current.isEmpty() ? std::string{} : current.toYaml();
	const auto afterYaml = after.isEmpty() ? std::string{} : after.toYaml();
	if (before == afterYaml)
		return fail(CommandError::NotApplicable, "the scene already has this renderer configuration");
	return PreparedCommand{.command = mkUniq<ModifyEnabledRenderersCommand>(before, afterYaml), .applied = false};
}

auto createAudioEntity(const shared<scene::Scene>& ioScene, const CommandArgs& iArgs, const std::string& iName)
		-> expected<scene::Entity, CommandFailure> {
	std::optional<scene::Entity> parent;
	if (iArgs.has("parent")) {
		auto found = entityArg(*ioScene, iArgs, "parent");
		if (!found)
			return unexpected<CommandFailure>{found.error()};
		parent = *found;
	}
	auto entity = ioScene->createEntity(iArgs.getText("name", iName));
	entity.getComponent<scene::component::Transform>().transform.translation() =
			iArgs.getVec3("translation").value_or(math::vec3{0.f, 0.f, 0.f});
	if (parent)
		ioScene->setParent(entity, *parent);
	return entity;
}

auto createReverbZone(const shared<scene::Scene>& ioScene, const CommandArgs& iArgs) -> Prepared {
	std::optional<sound::ReverbPreset> preset;
	if (iArgs.has("preset")) {
		const auto name = iArgs.getText("preset");
		preset = sound::parseReverbPreset(name);
		if (!preset)
			return fail(CommandError::InvalidArgument, std::format("unknown reverb preset `{}`", name));
	}
	auto entity = createAudioEntity(ioScene, iArgs, "Reverb Zone");
	if (!entity)
		return unexpected<CommandFailure>{entity.error()};
	auto& zone = entity->addComponent<scene::component::ReverbZone>();
	if (preset)
		zone.preset = *preset;
	return PreparedCommand{.command = mkUniq<CreateEntityCommand>(*entity),
						   .applied = true,
						   .entity = entity->getUUID()};
}

auto createAdaptiveMusic(const shared<scene::Scene>& ioScene, const CommandArgs& iArgs) -> Prepared {
	auto entity = createAudioEntity(ioScene, iArgs, "Adaptive Music");
	if (!entity)
		return unexpected<CommandFailure>{entity.error()};
	auto& music = entity->addComponent<scene::component::AdaptiveMusic>();
	for (const char* state: {"calm", "danger", "combat"})
		music.music.states.push_back({.name = state, .layers = {}, .stinger = {}});
	return PreparedCommand{.command = mkUniq<CreateEntityCommand>(*entity),
						   .applied = true,
						   .entity = entity->getUUID()};
}

auto setMixer(const shared<scene::Scene>& ioScene, const CommandArgs& iArgs) -> Prepared {
	const auto before = ioScene->getMixSettings();
	auto after = before;
	if (const auto factor = iArgs.get<double>("doppler_factor"); factor) {
		if (!std::isfinite(*factor) || *factor < 0.0 || *factor > 10.0)
			return fail(CommandError::InvalidArgument, "`doppler_factor` must be in [0, 10]");
		after.dopplerFactor = static_cast<float>(*factor);
	}
	const bool editsBus = iArgs.has("volume") || iArgs.has("muted") || iArgs.has("solo");
	if (editsBus && !iArgs.has("bus"))
		return fail(CommandError::MissingArgument, "`bus` names the bus `volume`, `muted` or `solo` edit");
	if (iArgs.has("bus")) {
		const auto bus = sound::parseBus(iArgs.getText("bus"));
		if (!bus)
			return fail(CommandError::InvalidArgument, std::format("unknown bus `{}`", iArgs.getText("bus")));
		auto& settings = after.getBus(*bus);
		if (const auto volume = iArgs.get<double>("volume"); volume) {
			if (!std::isfinite(*volume) || *volume < 0.0 || *volume > 2.0)
				return fail(CommandError::InvalidArgument, "`volume` must be in [0, 2]");
			settings.volume = static_cast<float>(*volume);
		}
		settings.muted = iArgs.getBool("muted", settings.muted);
		if (iArgs.has("solo")) {
			if (*bus == sound::Bus::Master)
				return fail(CommandError::InvalidArgument, "the Master bus cannot be soloed");
			settings.solo = iArgs.getBool("solo");
		}
	}
	if (after == before)
		return fail(CommandError::NotApplicable, "the scene already has this mix");
	return PreparedCommand{.command = mkUniq<SetMixCommand>(before, after), .applied = false};
}

auto setLiveBus(const CommandContext& /*iContext*/, const CommandArgs& iArgs)
		-> expected<CommandResult, CommandFailure> {
	auto* mixer = appSound().getMixer();
	if (mixer == nullptr)
		return unexpected<CommandFailure>{CommandFailure{.error = CommandError::NotApplicable,
														 .message = "sound.set_live_bus: no sound backend"}};
	const auto bus = sound::parseBus(iArgs.getText("bus"));
	if (!bus)
		return unexpected<CommandFailure>{
				CommandFailure{.error = CommandError::InvalidArgument,
							   .message = std::format("sound.set_live_bus: unknown bus `{}`", iArgs.getText("bus"))}};
	if (const auto volume = iArgs.get<double>("volume"); volume)
		mixer->setBusVolume(*bus, static_cast<float>(*volume));
	if (iArgs.has("muted"))
		mixer->setBusMuted(*bus, iArgs.getBool("muted"));
	if (iArgs.has("solo"))
		mixer->setBusSolo(*bus, iArgs.getBool("solo"));
	return CommandResult{.entity = core::UUID{0},
						 .description = std::format("Set the live {} bus", sound::getBusName(*bus)),
						 .data = {{"gain", static_cast<double>(mixer->getBusGain(*bus))}}};
}

auto setFloatingOrigin(const shared<scene::Scene>& ioScene, const CommandArgs& iArgs) -> Prepared {
	const auto before = ioScene->getFloatingOriginSettings();
	auto after = before;
	after.enabled = iArgs.getBool("enabled", before.enabled);
	if (const auto radius = iArgs.get<double>("shift_radius"); radius) {
		if (!std::isfinite(*radius) || *radius < scene::FloatingOriginSettings::minShiftRadius)
			return fail(CommandError::InvalidArgument, std::format("`shift_radius` must be at least {}",
																   scene::FloatingOriginSettings::minShiftRadius));
		after.shiftRadius = *radius;
	}
	if (after == before)
		return fail(CommandError::NotApplicable, "the scene already has these floating origin settings");
	return PreparedCommand{.command = mkUniq<SetFloatingOriginCommand>(before, after), .applied = false};
}

auto setWorldOrigin(const shared<scene::Scene>& ioScene, const CommandArgs& iArgs) -> Prepared {
	const auto before = ioScene->getWorldOrigin();
	const math::vec3d after{iArgs.get<double>("x").value_or(before.x()), iArgs.get<double>("y").value_or(before.y()),
							iArgs.get<double>("z").value_or(before.z())};
	if (!std::isfinite(after.x()) || !std::isfinite(after.y()) || !std::isfinite(after.z()))
		return fail(CommandError::InvalidArgument, "the world origin must be finite");
	if (after == before)
		return fail(CommandError::NotApplicable, "the world origin is already there");
	return PreparedCommand{.command = mkUniq<SetWorldOriginCommand>(before, after), .applied = false};
}

auto setRandomSeed(const shared<scene::Scene>& ioScene, const CommandArgs& iArgs) -> Prepared {
	const auto seed = iArgs.get<int64_t>("seed");
	if (!seed || *seed < 0)
		return fail(CommandError::InvalidArgument, "`seed` must be a positive integer");
	const auto before = ioScene->getRandomSeed();
	const auto after = static_cast<uint64_t>(*seed);
	if (after == before)
		return fail(CommandError::NotApplicable, "the scene already has this seed");
	return PreparedCommand{.command = mkUniq<SetRandomSeedCommand>(before, after), .applied = false};
}

auto setPhysicsSettings(const shared<scene::Scene>& ioScene, const CommandArgs& iArgs) -> Prepared {
	const auto before = ioScene->getPhysicsSettings();
	auto after = before;
	if (const auto steps = iArgs.get<int64_t>("solver_sub_steps"); steps)
		after.solverSubSteps = static_cast<uint32_t>(std::max<int64_t>(*steps, 0));
	if (const auto workers = iArgs.get<int64_t>("worker_count"); workers)
		after.workerCount = static_cast<uint32_t>(std::max<int64_t>(*workers, 0));
	if (const auto interpolate = iArgs.get<bool>("interpolate"); interpolate)
		after.interpolate = *interpolate;
	if (const auto gravity = iArgs.get<math::vec3>("gravity"); gravity)
		after.gravity = *gravity;
	if (const auto rails = iArgs.get<double>("rails_time_scale"); rails)
		after.railsTimeScale = static_cast<float>(*rails);
	if (const auto steps = iArgs.get<int64_t>("velocity_steps"); steps)
		after.velocitySteps = static_cast<uint32_t>(std::max<int64_t>(*steps, 0));
	if (const auto steps = iArgs.get<int64_t>("position_steps"); steps)
		after.positionSteps = static_cast<uint32_t>(std::max<int64_t>(*steps, 0));
	if (const auto model = iArgs.getText("gravity_model"); !model.empty()) {
		if (model == "Sum")
			after.gravityModel = scene::PhysicsSettings::GravityModel::Sum;
		else if (model == "Patched")
			after.gravityModel = scene::PhysicsSettings::GravityModel::Patched;
		else
			return fail(CommandError::InvalidArgument, "`gravity_model` must be `Sum` or `Patched`");
	}
	after = after.clamped();
	if (after == before)
		return fail(CommandError::NotApplicable, "the scene already has these physics settings");
	return PreparedCommand{.command = mkUniq<ModifyPhysicsSettingsCommand>(before, after), .applied = false};
}

auto setSceneScript(const shared<scene::Scene>& ioScene, const CommandArgs& iArgs) -> Prepared {
	const auto text = iArgs.getText("script");
	if (!text.empty()) {
		const auto script = scene::component::LuaScript::fromYaml(text);
		if (!script || script->scriptPath.empty())
			return fail(CommandError::InvalidArgument, "`script` is not a YAML map with a `scriptPath`");
		if (const auto extension = std::filesystem::path{script->scriptPath}.extension();
			extension != ".lua" && extension != script::visual::g_VisualScriptExtension)
			return fail(CommandError::InvalidArgument,
						std::format("`{}` is not a `.lua` file nor a visual script", script->scriptPath));
	}
	const auto& current = ioScene->getSceneScript();
	const auto before = current.scriptPath.empty() ? std::string{} : current.toYaml();
	const auto after = text.empty() ? std::string{} : scene::component::LuaScript::fromYaml(text)->toYaml();
	if (before == after)
		return fail(CommandError::NotApplicable, "the scene already has this script");
	return PreparedCommand{.command = mkUniq<SetSceneScriptCommand>(before, after), .applied = false};
}

auto extractCanvas(const shared<scene::Scene>& ioScene, const CommandArgs& iArgs) -> Prepared {
	auto canvas = entityArg(*ioScene, iArgs, "entity");
	if (!canvas)
		return unexpected<CommandFailure>{canvas.error()};
	if (!canvas->hasComponent<scene::component::Canvas>())
		return fail(CommandError::InvalidArgument, std::format("`{}` is not a canvas", canvas->getName()));
	if (canvas->getComponent<scene::component::Hierarchy>().parentId != core::UUID{0})
		return fail(CommandError::InvalidArgument, std::format("`{}` is not a root entity", canvas->getName()));
	const std::filesystem::path path = iArgs.getText("path");
	if (path.extension() != ".owlhud")
		return fail(CommandError::InvalidArgument, std::format("`{}` is not an `.owlhud` file", path.string()));
	const auto hudPath = iArgs.has("asset_path") ? iArgs.getText("asset_path") : assetRelativePath(path);
	if (hudPath.empty())
		return fail(CommandError::InvalidArgument,
					std::format("`{}` is not in an asset folder, pass `asset_path`", path.string()));
	const auto hud = mkShared<scene::Scene>();
	if (!SubtreeSnapshot::capture(*canvas, *ioScene).restore(*hud) ||
		!scene::SceneSerializer(hud, scene::DocumentKind::Hud).serialize(path))
		return fail(CommandError::NotApplicable, std::format("`{}` could not be written", path.string()));
	std::vector<uniq<SceneUndoCommand>> commands;
	commands.push_back(mkUniq<DeleteSubtreeCommand>(*canvas, *ioScene));
	commands.push_back(mkUniq<SetSceneHudCommand>(ioScene->getHudPath(), std::optional<std::string>{hudPath}));
	return PreparedCommand{.command = mkUniq<UndoGroupCommand<scene::Scene>>(
								   std::move(commands), std::format("Extract '{}' to {}", canvas->getName(), hudPath)),
						   .applied = false,
						   .data = {{"hud", hudPath}}};
}

auto toArg(const core::UUID iUuid) -> ArgValue { return static_cast<int64_t>(static_cast<uint64_t>(iUuid)); }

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

auto createMaterial(const CommandContext& /*iContext*/, const CommandArgs& iArgs)
		-> expected<CommandResult, CommandFailure> {
	const std::filesystem::path path{iArgs.getText("path")};
	if (path.extension() != ".owlmat")
		return fail(CommandError::InvalidArgument, "`path` must end with `.owlmat`");
	if (std::filesystem::exists(path))
		return fail(CommandError::InvalidArgument, std::format("{} already exists", path.string()));
	renderer::MaterialAsset asset;
	if (const auto parent = iArgs.getText("parent"); !parent.empty()) {
		if (std::filesystem::path{parent}.extension() != ".owlmat")
			return fail(CommandError::InvalidArgument, "`parent` must be a `.owlmat` file");
		asset.parent = parent;
		asset.overrides = 0;
	} else if (iArgs.getBool("graph")) {
		asset.graph = renderer::getParameterMaterialGraph();
	}
	std::error_code error;
	std::filesystem::create_directories(path.parent_path(), error);
	if (!asset.save(path))
		return fail(CommandError::NotApplicable, std::format("cannot write {}", path.string()));
	return CommandResult{.entity = core::UUID{0},
						 .description = std::format("Create material {}", path.filename().string()),
						 .data = {{"path", path.generic_string()}}};
}

auto createSoundCue(const CommandContext& /*iContext*/, const CommandArgs& iArgs)
		-> expected<CommandResult, CommandFailure> {
	const std::filesystem::path path{iArgs.getText("path")};
	if (path.extension() != sound::SoundCue::fileExtension())
		return fail(CommandError::InvalidArgument, "`path` must end with `.owlsound`");
	if (std::filesystem::exists(path))
		return fail(CommandError::InvalidArgument, std::format("{} already exists", path.string()));
	sound::SoundCue cue;
	if (const auto file = iArgs.getText("file"); !file.empty()) {
		if (sound::SoundCue::isCue(file))
			return fail(CommandError::InvalidArgument, "`file` must be an audio file");
		cue.variants.push_back(
				{.file = file, .trimStart = 0.f, .trimEnd = 0.f, .loopStart = 0.f, .loopEnd = 0.f, .weight = 1.f});
	}
	std::error_code error;
	std::filesystem::create_directories(path.parent_path(), error);
	if (!cue.saveToFile(path))
		return fail(CommandError::NotApplicable, std::format("cannot write {}", path.string()));
	return CommandResult{.entity = core::UUID{0},
						 .description = std::format("Create sound cue {}", path.filename().string()),
						 .data = {{"path", path.generic_string()}}};
}

auto addRenderLayer(const CommandContext& iContext, const CommandArgs& iArgs)
		-> expected<CommandResult, CommandFailure> {
	if (iContext.projectStack == nullptr)
		return fail(CommandError::NotApplicable, "no project is open");
	const auto type = iArgs.getText("type");
	if (!renderer::RenderLayerFactory::hasType(type))
		return fail(CommandError::InvalidArgument, std::format("unknown layer type `{}`", type));
	const auto name = iArgs.getText("name", type);
	auto& stack = *iContext.projectStack;
	// An empty project stack stands for the default one: keep its layer when the first entry is added.
	if (stack.isEmpty())
		stack = renderer::RendererStackConfig::makeDefault();
	if (stack.find(name) != nullptr)
		return fail(CommandError::InvalidArgument, std::format("the project stack already has a layer `{}`", name));
	const auto position = std::clamp<int64_t>(iArgs.get<int64_t>("position").value_or(1), 0,
											  static_cast<int64_t>(stack.entries.size()));
	stack.entries.insert(stack.entries.begin() + static_cast<std::ptrdiff_t>(position),
						 {.typeKey = type, .name = name, .defaultConfig = {}});
	if (iContext.onProjectStackChanged)
		iContext.onProjectStackChanged();
	return CommandResult{.entity = core::UUID{0},
						 .description = std::format("Add the {} layer {} to the project", type, name),
						 .data = {{"name", name}, {"position", position}}};
}

// Append a layer of a type to the project stack when it has none.
void ensureLayer(const CommandContext& iContext, const std::string& iType, const int64_t iPosition,
				 const std::string_view iReason) {
	if (std::ranges::any_of(iContext.projectStack->entries, [&](const renderer::RendererStackEntry& iEntry) -> bool {
			return iEntry.typeKey == iType;
		}))
		return;
	if (!renderer::RenderLayerFactory::hasType(iType))
		return;
	CommandArgs args;
	args.set("type", iType);
	args.set("position", iPosition);
	if (const auto added = addRenderLayer(iContext, args); added)
		OWL_INFO("Render stack: {}, for the {} of the scene.", added->description, iReason)
}

// A scene holding particles, trails or planets needs their layer: append one to the project stack when it has none.
void ensureEffectLayers(const CommandContext& iContext) {
	if (iContext.projectStack == nullptr || !iContext.scene)
		return;
	const auto& activeScene = *iContext.scene;
	if (!activeScene.view<scene::component::ParticleEmitter>().empty() ||
		!activeScene.view<scene::component::Trail>().empty())
		ensureLayer(iContext, "RendererParticles", std::numeric_limits<int64_t>::max(), "particles");
	if (!activeScene.view<scene::component::Planet>().empty())
		ensureLayer(iContext, "RendererPlanet", std::numeric_limits<int64_t>::max(), "planets");
}

auto saveScene(const CommandContext& iContext, const CommandArgs& iArgs) -> expected<CommandResult, CommandFailure> {
	const std::filesystem::path path =
			iArgs.has("path") ? std::filesystem::path{iArgs.getText("path")} : iContext.scenePath;
	if (path.empty())
		return fail(CommandError::MissingArgument, "the scene was never saved, give `path`");
	if (const scene::SceneSerializer serializer{iContext.scene}; !serializer.serialize(path))
		return fail(CommandError::NotApplicable, std::format("cannot write {}", path.string()));
	iContext.undo->markSaved();
	// The scenes drawing a HUD that was just saved read it again from the file.
	if (iContext.scene->getDocumentKind() == scene::DocumentKind::Hud && iContext.scene->getEngineContext() != nullptr)
		iContext.scene->getEngineContext()->getHudLibrary().clear();
	if (iContext.onSaved)
		iContext.onSaved(path);
	return CommandResult{.entity = core::UUID{0},
						 .description = std::format("Save {}", path.filename().string()),
						 .data = {{"path", path.generic_string()}}};
}

auto historyResult(const SceneUndoManager& iUndo, std::string iDescription) -> CommandResult {
	CommandResult result{.entity = iUndo.lastSelectionHint(), .description = std::move(iDescription), .data = {}};
	result.data = {{"can_undo", iUndo.canUndo()}, {"can_redo", iUndo.canRedo()}};
	if (result.entity != core::UUID{0})
		result.data.emplace("entity", toArg(result.entity));
	return result;
}

auto undoEdit(const CommandContext& iContext, const CommandArgs& /*iArgs*/) -> expected<CommandResult, CommandFailure> {
	if (!iContext.undo->canUndo())
		return fail(CommandError::NotApplicable, "nothing to undo");
	auto description = iContext.undo->undoDescription();
	iContext.undo->undo(*iContext.scene);
	return historyResult(*iContext.undo, std::move(description));
}

auto redoEdit(const CommandContext& iContext, const CommandArgs& /*iArgs*/) -> expected<CommandResult, CommandFailure> {
	if (!iContext.undo->canRedo())
		return fail(CommandError::NotApplicable, "nothing to redo");
	auto description = iContext.undo->redoDescription();
	iContext.undo->redo(*iContext.scene);
	return historyResult(*iContext.undo, std::move(description));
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

// The navigation profile of the tilemap of an entity, or the failure when it has none.
auto navigationOf(const scene::Entity& iEntity) -> expected<scene::nav::NavProfile*, CommandFailure> {
	if (!iEntity.hasComponent<scene::component::Tilemap>())
		return fail(CommandError::InvalidArgument, "the entity has no Tilemap component");
	auto& profile = iEntity.getComponent<scene::component::Tilemap>().navigation;
	if (profile.isEmpty())
		return fail(CommandError::NotApplicable, "navigation is not enabled on this tilemap");
	return &profile;
}

auto cellOf(const CommandArgs& iArgs) -> std::optional<std::pair<uint32_t, uint32_t>> {
	const auto x = iArgs.get<int64_t>("x");
	const auto y = iArgs.get<int64_t>("y");
	if (!x || !y || *x < 0 || *y < 0)
		return std::nullopt;
	return std::pair{static_cast<uint32_t>(*x), static_cast<uint32_t>(*y)};
}

auto setNavEdge(const shared<scene::Scene>& ioScene, const CommandArgs& iArgs) -> Prepared {
	const auto entity = entityArg(*ioScene, iArgs, "entity");
	if (!entity)
		return unexpected<CommandFailure>{entity.error()};
	const auto cell = cellOf(iArgs);
	const auto side = scene::nav::parseDirection(iArgs.getText("side"));
	const auto stateName = iArgs.getText("state");
	const auto* const state = core::utils::findEntry(scene::nav::sideStateNames, stateName, std::identity{});
	if (!cell || !side || state == nullptr)
		return fail(CommandError::InvalidArgument, "give a cell (`x`, `y`), a `side` and a `state`");
	const auto profile = navigationOf(*entity);
	if (!profile)
		return unexpected<CommandFailure>{profile.error()};
	const auto value = static_cast<scene::nav::SideState>(std::distance(scene::nav::sideStateNames.data(), state));
	return modifyEntity(ioScene, *entity, std::format("Set side of cell ({}, {})", cell->first, cell->second),
						[&](scene::Entity& ioEntity) -> void {
							ioEntity.getComponent<scene::component::Tilemap>().navigation.setEdgeState(
									cell->first, cell->second, *side, value);
						});
}

auto setNavCellCost(const shared<scene::Scene>& ioScene, const CommandArgs& iArgs) -> Prepared {
	const auto entity = entityArg(*ioScene, iArgs, "entity");
	if (!entity)
		return unexpected<CommandFailure>{entity.error()};
	const auto cell = cellOf(iArgs);
	if (!cell)
		return fail(CommandError::InvalidArgument, "give a cell (`x`, `y`)");
	const auto profile = navigationOf(*entity);
	if (!profile)
		return unexpected<CommandFailure>{profile.error()};
	const double cost = iArgs.get<double>("cost").value_or(static_cast<double>(iArgs.get<int64_t>("cost").value_or(0)));
	return modifyEntity(ioScene, *entity, std::format("Set cost of cell ({}, {})", cell->first, cell->second),
						[&](scene::Entity& ioEntity) -> void {
							ioEntity.getComponent<scene::component::Tilemap>().navigation.setCellCost(
									cell->first, cell->second, static_cast<float>(cost));
						});
}

auto clearNavCell(const shared<scene::Scene>& ioScene, const CommandArgs& iArgs) -> Prepared {
	const auto entity = entityArg(*ioScene, iArgs, "entity");
	if (!entity)
		return unexpected<CommandFailure>{entity.error()};
	const auto cell = cellOf(iArgs);
	if (!cell)
		return fail(CommandError::InvalidArgument, "give a cell (`x`, `y`)");
	const auto profile = navigationOf(*entity);
	if (!profile)
		return unexpected<CommandFailure>{profile.error()};
	return modifyEntity(ioScene, *entity, std::format("Clear cell ({}, {})", cell->first, cell->second),
						[&](scene::Entity& ioEntity) -> void {
							auto& navigation = ioEntity.getComponent<scene::component::Tilemap>().navigation;
							for (const auto side: scene::nav::directions)
								navigation.setEdgeState(cell->first, cell->second, side, scene::nav::SideState::TwoWay);
							navigation.setCellCost(cell->first, cell->second, 0.f);
						});
}

auto entitySpec(std::string iDescription) -> ArgSpec {
	return {.name = "entity", .type = ArgType::Entity, .required = true, .description = std::move(iDescription)};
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
	add({.name = "entity.create",
		 .description = "Create an empty entity, at the root or under a parent.",
		 .args = {{.name = "name",
				   .type = ArgType::Text,
				   .description = "Tag of the entity.",
				   .defaultValue = std::string{"Empty Entity"}},
				  {.name = "parent", .type = ArgType::Entity, .description = "Parent entity (root when absent)."}},
		 .factory = createEntity});
	add({.name = "entity.delete",
		 .description = "Delete an entity; its children move to its parent unless `children` is true.",
		 .args = {entitySpec("Entity to delete."),
				  {.name = "children",
				   .type = ArgType::Bool,
				   .description = "Delete the children too.",
				   .defaultValue = false}},
		 .factory = deleteEntity});
	add({.name = "entity.duplicate",
		 .description = "Duplicate an entity next to it, with its children when `children` is true.",
		 .args = {entitySpec("Entity to duplicate."),
				  {.name = "children",
				   .type = ArgType::Bool,
				   .description = "Duplicate the children too.",
				   .defaultValue = false}},
		 .factory = duplicateEntity});
	add({.name = "entity.reparent",
		 .description = "Move an entity under another one, or to the root without `parent`; the world position "
						"is kept.",
		 .args = {entitySpec("Entity to move."),
				  {.name = "parent", .type = ArgType::Entity, .description = "New parent (root when absent)."}},
		 .factory = reparentEntity});
	add({.name = "entity.attach_socket",
		 .description = "Snap an entity on a socket of another one: it becomes its child and follows the socket "
						"(and its bone).",
		 .args = {entitySpec("Entity to attach."),
				  {.name = "owner",
				   .type = ArgType::Entity,
				   .required = true,
				   .description = "Entity owning the socket."},
				  {.name = "socket", .type = ArgType::Text, .required = true, .description = "Name of the socket."}},
		 .factory = attachSocket});
	add({.name = "entity.detach_socket",
		 .description = "Release an entity from its socket: it keeps its parent and stays where it is.",
		 .args = {entitySpec("Entity to release.")},
		 .factory = detachSocket});
	add({.name = "entity.set_socket",
		 .description = "Move, turn or rebind a socket of the Mesh Sockets of an entity, relative to its bone (or to "
						"the entity without bone).",
		 .args = {entitySpec("Entity owning the socket."),
				  {.name = "socket", .type = ArgType::Text, .required = true, .description = "Name of the socket."},
				  {.name = "translation", .type = ArgType::Vec3, .description = "Offset from the bone."},
				  {.name = "rotation", .type = ArgType::Vec3, .description = "Rotation from the bone, in radians."},
				  {.name = "scale", .type = ArgType::Vec3, .description = "Scale."},
				  {.name = "bone", .type = ArgType::Text, .description = "Bone followed, empty for the entity."}},
		 .factory = setSocket});
	add({.name = "entity.rename",
		 .description = "Change the tag of an entity.",
		 .args = {entitySpec("Entity to rename."),
				  {.name = "name", .type = ArgType::Text, .required = true, .description = "New tag."}},
		 .factory = renameEntity});
	add({.name = "entity.set_transform",
		 .description = "Set the local translation, rotation (radians) or scale of an entity.",
		 .args = {entitySpec("Entity to move."),
				  {.name = "translation", .type = ArgType::Vec3, .description = "Local translation."},
				  {.name = "rotation", .type = ArgType::Vec3, .description = "Local rotation, in radians."},
				  {.name = "scale", .type = ArgType::Vec3, .description = "Local scale."}},
		 .factory = setTransform});
	add({.name = "nav.set_edge",
		 .description = "Set how one side of a road cell can be crossed (the edge to its neighbour): two ways, exit "
						"only, enter only or closed. The neighbour cell is updated to agree.",
		 .args = {entitySpec("Tilemap entity."),
				  {.name = "x", .type = ArgType::Integer, .required = true, .description = "Cell column."},
				  {.name = "y", .type = ArgType::Integer, .required = true, .description = "Cell row."},
				  {.name = "side",
				   .type = ArgType::Enum,
				   .required = true,
				   .description = "Side of the cell, towards its neighbour.",
				   .choices = {"east", "south", "west", "north"}},
				  {.name = "state",
				   .type = ArgType::Enum,
				   .required = true,
				   .description = "Movers leave and enter (two_way), only leave (exit_only), only enter "
								  "(enter_only) or neither (closed) the cell by this side.",
				   .choices = {"two_way", "exit_only", "enter_only", "closed"}}},
		 .factory = setNavEdge});
	add({.name = "nav.set_cell_cost",
		 .description = "Give a cell of the navigation graph its own crossing cost (0 keeps the cost of its tile).",
		 .args = {entitySpec("Tilemap entity."),
				  {.name = "x", .type = ArgType::Integer, .required = true, .description = "Cell column."},
				  {.name = "y", .type = ArgType::Integer, .required = true, .description = "Cell row."},
				  {.name = "cost", .type = ArgType::Number, .required = true, .description = "Cost in cells."}},
		 .factory = setNavCellCost});
	add({.name = "nav.clear_cell",
		 .description = "Remove the navigation exceptions of a cell: its closed sides and its own cost.",
		 .args = {entitySpec("Tilemap entity."),
				  {.name = "x", .type = ArgType::Integer, .required = true, .description = "Cell column."},
				  {.name = "y", .type = ArgType::Integer, .required = true, .description = "Cell row."}},
		 .factory = clearNavCell});
	add({.name = "component.add",
		 .description = "Add an optional component, with its default values, to an entity.",
		 .args = {entitySpec("Entity changed."),
				  {.name = "component",
				   .type = ArgType::Text,
				   .required = true,
				   .description = "Component name (`Sprite Renderer`) or file key (`SpriteRenderer`)."}},
		 .factory = addComponent});
	add({.name = "component.remove",
		 .description = "Remove an optional component from an entity.",
		 .args = {entitySpec("Entity changed."),
				  {.name = "component",
				   .type = ArgType::Text,
				   .required = true,
				   .description = "Component name or file key."}},
		 .factory = removeComponent});
	add({.name = "prefab.instantiate",
		 .description = "Instantiate a prefab file in the scene.",
		 .args = {{.name = "path",
				   .type = ArgType::Text,
				   .required = true,
				   .description = "Prefab file.",
				   .projectPath = true},
				  {.name = "asset_path",
				   .type = ArgType::Text,
				   .description = "Path recorded in the instance link (relative to the asset folder holding the "
								  "file when absent)."}},
		 .factory = instantiatePrefab});
	add({.name = "mesh.create",
		 .description = "Create an entity drawing a mesh file (`.gltf`, `.glb`, `.obj`) with a `MeshRenderer`.",
		 .args = {{.name = "path",
				   .type = ArgType::Text,
				   .required = true,
				   .description = "Mesh file.",
				   .projectPath = true},
				  {.name = "asset_path",
				   .type = ArgType::Text,
				   .description = "Path recorded in the component (relative to the asset folder holding the file when "
								  "absent)."},
				  {.name = "name",
				   .type = ArgType::Text,
				   .description = "Tag of the entity (the file name when absent)."},
				  {.name = "translation", .type = ArgType::Vec3, .description = "World position of the entity."},
				  {.name = "parent", .type = ArgType::Entity, .description = "Parent entity (root when absent)."},
				  {.name = "layer",
				   .type = ArgType::Text,
				   .description = "Render-stack layer of the entity, recorded in a `RendererTag` (none when empty)."}},
		 .factory = createMesh});
	add({.name = "material.assign",
		 .description = "Give a submesh slot of a `MeshRenderer` a `.owlmat` material, or the file's own material when "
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
	add({.name = "material.create",
		 .description = "Create a `.owlmat` material file: a root material with the default values (or a material "
						"graph), or an "
						"instance of `parent` inheriting everything.",
		 .args = {{.name = "path",
				   .type = ArgType::Text,
				   .required = true,
				   .description = "Material file to write (`.owlmat`, must not exist).",
				   .projectPath = true},
				  {.name = "parent",
				   .type = ArgType::Text,
				   .description = "Asset path of the parent `.owlmat` (a root material when empty)."},
				  {.name = "graph",
				   .type = ArgType::Bool,
				   .description = "Give a root material a graph (its parameter surface linked to the surface node).",
				   .defaultValue = ArgValue{false}}},
		 .factory = {},
		 .run = createMaterial,
		 .allowedInPlay = true});
	add({.name = "sound.create",
		 .description = "Create a `.owlsound` sound cue, empty or with one take playing a whole audio file.",
		 .args = {{.name = "path",
				   .type = ArgType::Text,
				   .required = true,
				   .description = "Sound cue file to write (`.owlsound`, must not exist).",
				   .projectPath = true},
				  {.name = "file",
				   .type = ArgType::Text,
				   .description = "Asset path of the audio file of the first take (none when empty)."}},
		 .factory = {},
		 .run = createSoundCue,
		 .allowedInPlay = true,
		 .needsScene = false});
	add({.name = "entity.create_light",
		 .description = "Create an entity with a `Light`: a directional light (sun) tilted down, or a point, spot, "
						"rectangle, disc or sphere light above the origin (spot, rectangle and disc facing down).",
		 .args = {{.name = "type",
				   .type = ArgType::Enum,
				   .required = true,
				   .description = "Kind of light.",
				   .choices = {"Directional", "Point", "Spot", "Rectangle", "Disc", "Sphere"}},
				  {.name = "name",
				   .type = ArgType::Text,
				   .description = "Tag of the entity (`<Type> Light` when absent)."},
				  {.name = "translation", .type = ArgType::Vec3, .description = "World position of the entity."},
				  {.name = "parent", .type = ArgType::Entity, .description = "Parent entity (root when absent)."}},
		 .factory = createLight});
	add({.name = "entity.create_reflection_probe",
		 .description = "Create an entity with a `ReflectionProbe` (a 4 m box of influence) above the origin.",
		 .args = {{.name = "name",
				   .type = ArgType::Text,
				   .description = "Tag of the entity (`Reflection Probe` when absent)."},
				  {.name = "translation", .type = ArgType::Vec3, .description = "World position of the entity."},
				  {.name = "parent", .type = ArgType::Entity, .description = "Parent entity (root when absent)."}},
		 .factory = createReflectionProbe});
	add({.name = "scene.capture_reflection_probes",
		 .description = "Capture every reflection probe of the scene again, after its geometry or lighting changed "
						"(not an undo entry).",
		 .args = {},
		 .factory = {},
		 .run = captureReflectionProbes,
		 .allowedInPlay = true});
	add({.name = "entity.create_particle_emitter",
		 .description = "Create an entity with a `ParticleEmitter` from a preset, on the first `RendererParticles` "
						"layer of the render stack.",
		 .args = {{.name = "type",
				   .type = ArgType::Enum,
				   .description = "Preset of the emitter (`Fire` when absent).",
				   .choices = {"Fire", "Smoke", "Sparks", "Magic", "Snow"}},
				  {.name = "name",
				   .type = ArgType::Text,
				   .description = "Tag of the entity (`<Type> Particles` when absent)."},
				  {.name = "translation", .type = ArgType::Vec3, .description = "World position of the entity."},
				  {.name = "parent", .type = ArgType::Entity, .description = "Parent entity (root when absent)."}},
		 .factory = createParticleEmitter});
	add({.name = "entity.create_planet",
		 .description = "Create an entity with a `Planet` drawn by the first `RendererPlanet` layer of the render "
						"stack (one is added to the project when it has none).",
		 .args = {{.name = "name", .type = ArgType::Text, .description = "Tag of the entity (`Planet` when absent)."},
				  {.name = "radius",
				   .type = ArgType::Number,
				   .description = "Radius of the sea surface in metres; the relief and the atmosphere follow it."},
				  {.name = "graph",
				   .type = ArgType::Text,
				   .description = "The `.owlpcg` graph of the heights (none when absent).",
				   .projectPath = true},
				  {.name = "translation", .type = ArgType::Vec3, .description = "Position of the centre."},
				  {.name = "parent", .type = ArgType::Entity, .description = "Parent entity (root when absent)."}},
		 .factory = createPlanet});
	add({.name = "particles.preview",
		 .description =
				 "Play, pause, stop, restart or burst the particle emitters of the scene (one with `entity`), in "
				 "the viewport preview or in Play (not an undo entry).",
		 .args = {{.name = "action",
				   .type = ArgType::Enum,
				   .description = "What to do (`Restart` when absent).",
				   .choices = {"Play", "Pause", "Stop", "Restart", "Burst"}},
				  {.name = "entity", .type = ArgType::Entity, .description = "Only this emitter."}},
		 .factory = {},
		 .run = previewParticles,
		 .allowedInPlay = true});
	add({.name = "entity.create_light2d",
		 .description = "Create an entity with a `Light2D`: an ambient light (dim, the night tint), or a point or spot "
						"light of the 2D layers.",
		 .args = {{.name = "type",
				   .type = ArgType::Enum,
				   .required = true,
				   .description = "Kind of 2D light.",
				   .choices = {"Ambient", "Point", "Spot"}},
				  {.name = "name",
				   .type = ArgType::Text,
				   .description = "Tag of the entity (`<Type> Light 2D` when absent)."},
				  {.name = "translation", .type = ArgType::Vec3, .description = "World position of the entity."},
				  {.name = "parent", .type = ArgType::Entity, .description = "Parent entity (root when absent)."}},
		 .factory = createLight2D});
	add({.name = "component.set",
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
	add({.name = "component.set_field",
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
				   .description = "The value: a number, `true` / `false` or a text as they are, a vector or a colour "
								  "as a list (`[1, 0, 0, 1]`)."}},
		 .factory = setComponentField});
	add({.name = "scene.set_hud",
		 .description = "Choose the HUD asset (`.owlhud`) the scene draws: a path, none, or the project's default HUD.",
		 .args = {{.name = "path",
				   .type = ArgType::Text,
				   .description = "HUD asset, relative to an asset folder; empty for no HUD.",
				   .defaultValue = std::string{},
				   .projectPath = true},
				  {.name = "use_default",
				   .type = ArgType::Bool,
				   .description = "Use the project's `DefaultHud` (the scene then names no HUD).",
				   .defaultValue = false}},
		 .factory = setSceneHud});
	add({.name = "scene.set_hud_theme",
		 .description = "Choose the HUD theme (`.owlhudtheme`) of the widgets of the scene or HUD: a path, none, or "
						"the project's default theme.",
		 .args = {{.name = "path",
				   .type = ArgType::Text,
				   .description = "Theme asset, relative to an asset folder; empty for no theme.",
				   .defaultValue = std::string{},
				   .projectPath = true},
				  {.name = "use_default",
				   .type = ArgType::Bool,
				   .description = "Use the project's `DefaultHudTheme` (the scene then names no theme).",
				   .defaultValue = false}},
		 .factory = setSceneHudTheme});
	add({.name = "scene.set_renderers",
		 .description = "Replace the renderer-stack overrides of the scene (layer order, enabled flags, per-layer "
						"settings) by a YAML configuration; empty follows the project stack.",
		 .args = {{.name = "config",
				   .type = ArgType::Text,
				   .description = "YAML of the scene `Renderers:` configuration, as `EnabledRenderersConfig::toYaml` "
								  "writes it.",
				   .defaultValue = std::string{}}},
		 .factory = setSceneRenderers});
	add({.name = "entity.create_reverb_zone",
		 .description = "Create an entity with a `ReverbZone` (a 4 m box, Cave reverb, fading over 1 m).",
		 .args = {{.name = "name",
				   .type = ArgType::Text,
				   .description = "Tag of the entity (`Reverb Zone` when absent)."},
				  {.name = "preset",
				   .type = ArgType::Text,
				   .description = "Reverb preset (`Cave`, `Hall`, `Forest`, `Underwater`...; Cave when absent)."},
				  {.name = "translation", .type = ArgType::Vec3, .description = "Position of the entity."},
				  {.name = "parent", .type = ArgType::Entity, .description = "Parent entity (root when absent)."}},
		 .factory = createReverbZone});
	add({.name = "entity.create_adaptive_music",
		 .description =
				 "Create an entity with an `AdaptiveMusic` holding the states calm, danger and combat, no layer.",
		 .args = {{.name = "name",
				   .type = ArgType::Text,
				   .description = "Tag of the entity (`Adaptive Music` when absent)."},
				  {.name = "translation", .type = ArgType::Vec3, .description = "Position of the entity."},
				  {.name = "parent", .type = ArgType::Entity, .description = "Parent entity (root when absent)."}},
		 .factory = createAdaptiveMusic});
	add({.name = "scene.set_mixer",
		 .description = "Edit the mix of the scene, given to the mixer when it plays: volume, mute and solo of a bus, "
						"Doppler factor.",
		 .args = {{.name = "bus",
				   .type = ArgType::Enum,
				   .description = "Bus edited by `volume`, `muted` and `solo`.",
				   .choices = {"Master", "Music", "SFX", "Ambient", "Voice"}},
				  {.name = "volume", .type = ArgType::Number, .description = "Volume of the bus, in [0, 2]."},
				  {.name = "muted", .type = ArgType::Bool, .description = "Whether the bus is silent."},
				  {.name = "solo", .type = ArgType::Bool, .description = "Whether only the soloed buses are heard."},
				  {.name = "doppler_factor",
				   .type = ArgType::Number,
				   .description = "Scale of the Doppler effect, in [0, 10] (0 disables it, 1 is physical)."}},
		 .factory = setMixer});
	add({.name = "sound.set_live_bus",
		 .description = "Change a bus of the live mixer while the game plays (volume, mute, solo), not saved nor an "
						"undo entry.",
		 .args = {{.name = "bus",
				   .type = ArgType::Enum,
				   .required = true,
				   .description = "The bus.",
				   .choices = {"Master", "Music", "SFX", "Ambient", "Voice"}},
				  {.name = "volume", .type = ArgType::Number, .description = "Volume of the bus, in [0, 2]."},
				  {.name = "muted", .type = ArgType::Bool, .description = "Whether the bus is silent."},
				  {.name = "solo", .type = ArgType::Bool, .description = "Whether only the soloed buses are heard."}},
		 .factory = {},
		 .run = setLiveBus,
		 .allowedInPlay = true,
		 .needsScene = false});
	add({.name = "scene.set_floating_origin",
		 .description = "Edit the floating origin of the scene: at runtime the world origin follows the primary camera "
						"once it is farther than the shift radius.",
		 .args = {{.name = "enabled", .type = ArgType::Bool, .description = "Move the world origin with the camera."},
				  {.name = "shift_radius",
				   .type = ArgType::Number,
				   .description = "Distance from the origin, in world units, beyond which the origin moves."}},
		 .factory = setFloatingOrigin});
	add({.name = "scene.set_world_partition",
		 .description = "Edit the world partition of the scene: at runtime the cells nearer than the load radius to a "
						"streaming source are merged into the scene, and leave it past the unload radius.",
		 .args = {{.name = "enabled", .type = ArgType::Bool, .description = "Stream the cells at runtime."},
				  {.name = "cell_size", .type = ArgType::Number, .description = "Side of a cell, in world units."},
				  {.name = "load_radius",
				   .type = ArgType::Number,
				   .description = "A cell loads once a source is nearer than this."},
				  {.name = "unload_radius",
				   .type = ArgType::Number,
				   .description = "A cell unloads once every source is farther than this (at least the load radius)."}},
		 .factory = setWorldPartition});
	add({.name = "scene.add_world_cell",
		 .description = "Give a scene to a cell of the world partition.",
		 .args = {{.name = "cell",
				   .type = ArgType::Vec3,
				   .required = true,
				   .description = "Integer coordinates of the cell."},
				  {.name = "scene",
				   .type = ArgType::Text,
				   .required = true,
				   .description = "The `.owl` scene of the cell, its roots placed from the corner of the cell.",
				   .projectPath = true}},
		 .factory = addWorldCell});
	add({.name = "scene.set_world_cell_scene",
		 .description = "Change the scene of a cell of the world partition.",
		 .args = {{.name = "cell",
				   .type = ArgType::Vec3,
				   .required = true,
				   .description = "Integer coordinates of the cell."},
				  {.name = "scene",
				   .type = ArgType::Text,
				   .required = true,
				   .description = "The new `.owl` scene of the cell.",
				   .projectPath = true}},
		 .factory = setWorldCellScene});
	add({.name = "scene.remove_world_cells",
		 .description = "Remove cells from the world partition.",
		 .args = {{.name = "cells",
				   .type = ArgType::Text,
				   .required = true,
				   .description = "Coordinates of the cells, `x y z; x y z`."}},
		 .factory = removeWorldCells});
	add({.name = "scene.move_world_cells",
		 .description = "Move cells of the world partition by a whole number of cells, keeping their scenes.",
		 .args = {{.name = "cells",
				   .type = ArgType::Text,
				   .required = true,
				   .description = "Coordinates of the cells, `x y z; x y z`."},
				  {.name = "offset", .type = ArgType::Vec3, .required = true, .description = "Cells to move by."}},
		 .factory = moveWorldCells});
	add({.name = "scene.set_world_origin",
		 .description = "Move the world origin of the scene; every root entity keeps its place in the world and its "
						"transform is written again around the new origin.",
		 .args = {{.name = "x", .type = ArgType::Number, .description = "World x of the new origin."},
				  {.name = "y", .type = ArgType::Number, .description = "World y of the new origin."},
				  {.name = "z", .type = ArgType::Number, .description = "World z of the new origin."}},
		 .factory = setWorldOrigin});
	add({.name = "scene.set_random_seed",
		 .description =
				 "Set the seed of the random streams of the scene (`math.random`, the entities created in Play): "
				 "the same seed and the same inputs replay the same game.",
		 .args = {{.name = "seed",
				   .type = ArgType::Integer,
				   .required = true,
				   .description = "Seed, a positive integer."}},
		 .factory = setRandomSeed});
	add({.name = "scene.set_physics_settings",
		 .description = "Change the physics settings of the scene, applied when Play starts; the fields not given keep "
						"their value.",
		 .args = {{.name = "solver_sub_steps",
				   .type = ArgType::Integer,
				   .description = "Collision passes inside one physics step, 1 to 16."},
				  {.name = "worker_count",
				   .type = ArgType::Integer,
				   .description = "Threads of the solver: 0 picks a count from the hardware, 1 is single-threaded."},
				  {.name = "interpolate",
				   .type = ArgType::Bool,
				   .description = "Blend the drawn positions between the last two physics steps."},
				  {.name = "gravity",
				   .type = ArgType::Vec3,
				   .description = "World gravity, summed with the gravity sources, in units per second squared."},
				  {.name = "rails_time_scale",
				   .type = ArgType::Number,
				   .description = "Time scale above which the bodies go on rails (time warp), 1 to 64."},
				  {.name = "velocity_steps",
				   .type = ArgType::Integer,
				   .description = "Velocity iterations of the solver, 1 to 64: more keep long chains of joints stiff."},
				  {.name = "position_steps",
				   .type = ArgType::Integer,
				   .description = "Position iterations of the solver, 1 to 64, against the drift of the joints."},
				  {.name = "gravity_model",
				   .type = ArgType::Text,
				   .description = "`Sum` adds every gravity field; `Patched` keeps the uniform fields and the source "
								  "whose sphere of influence holds the body, as on rails."}},
		 .factory = setPhysicsSettings});
	add({.name = "scene.set_script",
		 .description = "Choose the script the scene owns (`SceneScript`), with its property values; empty removes "
						"it. It runs before the entity scripts and has no entity.",
		 .args = {{.name = "script",
				   .type = ArgType::Text,
				   .description = "YAML map `scriptPath` and `properties` (name, type, value), as the scene file "
								  "writes them; empty for no script.",
				   .defaultValue = std::string{}}},
		 .factory = setSceneScript});
	add({.name = "hud.extract_canvas",
		 .description = "Write a canvas and its widgets to an `.owlhud` file, remove them from the scene and make the "
						"scene draw that HUD.",
		 .args = {entitySpec("Root canvas extracted."),
				  {.name = "path",
				   .type = ArgType::Text,
				   .required = true,
				   .description = "`.owlhud` file written.",
				   .projectPath = true},
				  {.name = "asset_path",
				   .type = ArgType::Text,
				   .description = "HUD path recorded in the scene (relative to the asset folder holding the file when "
								  "absent)."}},
		 .factory = extractCanvas});
	add({.name = "scene.save",
		 .description = "Save the scene to its file, or to `path`.",
		 .args = {{.name = "path",
				   .type = ArgType::Text,
				   .description = "File written (the scene file when absent).",
				   .projectPath = true}},
		 .factory = {},
		 .run = saveScene});
	add({.name = "project.add_render_layer",
		 .description = "Add a layer to the render stack of the project and save the project (not an undo entry).",
		 .args = {{.name = "type",
				   .type = ArgType::Text,
				   .required = true,
				   .description = "Layer type (`RendererMesh`, `RendererVoxel`...)."},
				  {.name = "name", .type = ArgType::Text, .description = "Layer name (the type when absent)."},
				  {.name = "position",
				   .type = ArgType::Integer,
				   .description = "Index in the stack (after the first layer when absent, clamped to the stack)."}},
		 .factory = {},
		 .run = addRenderLayer});
	add({.name = "edit.undo",
		 .description = "Undo the last change of the scene.",
		 .args = {},
		 .factory = {},
		 .run = undoEdit});
	add({.name = "edit.redo",
		 .description = "Redo the last change undone.",
		 .args = {},
		 .factory = {},
		 .run = redoEdit});
	addHudCommands(*this);
	addSplineCommands(*this);
	addWalkAreaCommands(*this);
	addNavCommands(*this);
	addDataTableCommands(*this);
	addHudThemeCommands(*this);
	addMaterialCommands(*this);
	addDialogueCommands(*this);
	addSequenceCommands(*this);
	addBehaviourTreeCommands(*this);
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
