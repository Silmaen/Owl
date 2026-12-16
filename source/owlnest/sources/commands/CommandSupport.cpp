/**
 * @file CommandSupport.cpp
 * @author Silmaen
 * @date 15/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "CommandSupport.h"

#include <scene/component/Hierarchy.h>

#include <algorithm>
#include <charconv>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <format>
#include <optional>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

namespace owl::nest::commands {

auto fail(const CommandError iError, std::string iMessage) -> unexpected<CommandFailure> {
	return unexpected<CommandFailure>{CommandFailure{.error = iError, .message = std::move(iMessage)}};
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

auto entitiesArg(const scene::Scene& iScene, const CommandArgs& iArgs, const std::string& iName)
		-> expected<std::vector<scene::Entity>, CommandFailure> {
	if (!iArgs.has(iName))
		return fail(CommandError::MissingArgument, std::format("argument `{}` is missing", iName));
	auto text = iArgs.getText(iName);
	std::ranges::replace(text, ',', ' ');
	std::vector<scene::Entity> entities;
	std::istringstream items{text};
	for (std::string item; items >> item;) {
		// A UUID spans the whole unsigned 64 bits: it is carried by an integer argument as its two's complement.
		uint64_t uuid = 0;
		const auto* const end = item.data() + item.size();
		const bool isUuid = std::from_chars(item.data(), end, uuid).ptr == end;
		const ArgValue value = isUuid ? ArgValue{static_cast<int64_t>(uuid)} : ArgValue{item};
		const auto entity = CommandRegistry::resolveEntity(iScene, value);
		if (!entity)
			return fail(CommandError::UnknownEntity, std::format("no entity matches `{}` of `{}`", item, iName));
		if (!std::ranges::contains(entities, *entity))
			entities.push_back(*entity);
	}
	if (entities.empty())
		return fail(CommandError::InvalidArgument, std::format("`{}` lists no entity", iName));
	return entities;
}

auto topLevelOf(const scene::Scene& iScene, const std::vector<scene::Entity>& iEntities) -> std::vector<scene::Entity> {
	std::vector<scene::Entity> roots;
	for (const auto& entity: iEntities) {
		bool covered = false;
		auto parentId = entity.getComponent<scene::component::Hierarchy>().parentId;
		for (size_t depth = 0; parentId != core::UUID{0} && depth <= iEntities.size() + iScene.getEntityCount();
			 ++depth) {
			if (std::ranges::any_of(iEntities, [parentId](const scene::Entity& iOther) -> bool {
					return iOther.getUUID() == parentId;
				})) {
				covered = true;
				break;
			}
			const auto parent = iScene.findEntityByUUID(parentId);
			if (!parent)
				break;
			parentId = parent.getComponent<scene::component::Hierarchy>().parentId;
		}
		if (!covered)
			roots.push_back(entity);
	}
	return roots;
}

auto entitySpec(std::string iDescription) -> ArgSpec {
	return {.name = "entity", .type = ArgType::Entity, .required = true, .description = std::move(iDescription)};
}

auto toArg(const core::UUID iUuid) -> ArgValue { return static_cast<int64_t>(static_cast<uint64_t>(iUuid)); }

auto assetRelativePath(const std::filesystem::path& iPath) -> std::string {
	if (!app::Application::instanced())
		return {};
	for (const auto& [title, assetsPath]: app::Application::get().getAssetDirectories()) {
		if (const auto rel = iPath.lexically_relative(assetsPath); !rel.empty() && *rel.begin() != "..")
			return rel.generic_string();
	}
	return {};
}

}// namespace owl::nest::commands
