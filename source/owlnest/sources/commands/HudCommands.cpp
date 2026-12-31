/**
 * @file HudCommands.cpp
 * @author Silmaen
 * @date 15/10/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "HudCommands.h"

#include "../UndoManager.h"
#include "AppContext.h"
#include "CommandRegistry.h"
#include "EntityCommands.h"

#include <app/Application.h>
#include <cmath>
#include <core/utils/LookupTable.h>
#include <renderer/gpu/Texture.h>
#include <scene/Entity.h>
#include <scene/Scene.h>
#include <scene/SceneSerializer.h>
#include <scene/component/components.h>
#include <scene/ui/HudLayout.h>

#include <algorithm>
#include <array>
#include <cctype>
#include <charconv>
#include <cstdint>
#include <filesystem>
#include <format>
#include <functional>
#include <ranges>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

namespace owl::nest::commands {

namespace {

using scene::component::UiRect;
using Prepared = expected<PreparedCommand, CommandFailure>;

auto fail(const CommandError iError, std::string iMessage) -> unexpected<CommandFailure> {
	return unexpected<CommandFailure>{CommandFailure{.error = iError, .message = std::move(iMessage)}};
}

auto sameVec(const math::vec2& iA, const math::vec2& iB) -> bool { return iA == iB; }

auto sameRect(const UiRect& iA, const UiRect& iB) -> bool {
	return sameVec(iA.anchorMin, iB.anchorMin) && sameVec(iA.anchorMax, iB.anchorMax) && sameVec(iA.pivot, iB.pivot) &&
		   sameVec(iA.size, iB.size) && sameVec(iA.anchorOffset, iB.anchorOffset) && iA.sizeUnit == iB.sizeUnit &&
		   iA.offsetUnit == iB.offsetUnit;
}

auto entityArg(const scene::Scene& iScene, const CommandArgs& iArgs, const std::string& iName)
		-> expected<scene::Entity, CommandFailure> {
	const auto found = iArgs.getValues().find(iName);
	if (found == iArgs.getValues().end())
		return fail(CommandError::MissingArgument, std::format("argument `{}` is missing", iName));
	if (auto entity = CommandRegistry::resolveEntity(iScene, found->second); entity)
		return *entity;
	return fail(CommandError::UnknownEntity, std::format("no entity matches `{}`", iName));
}

auto widgetArg(const scene::Scene& iScene, const CommandArgs& iArgs, const std::string& iName)
		-> expected<scene::Entity, CommandFailure> {
	auto entity = entityArg(iScene, iArgs, iName);
	if (entity && !entity->hasComponent<UiRect>())
		return fail(CommandError::InvalidArgument, std::format("`{}` has no UI Rect", entity->getName()));
	return entity;
}

auto parseEntityList(const scene::Scene& iScene, const std::string& iText)
		-> expected<std::vector<scene::Entity>, CommandFailure> {
	std::vector<scene::Entity> entities;
	for (const auto word: std::views::split(iText, ',')) {
		std::string token{std::string_view{word.begin(), word.end()}};
		std::erase_if(token, [](const char iChar) -> bool { return std::isspace(static_cast<unsigned char>(iChar)); });
		if (token.empty())
			continue;
		ArgValue value = token;
		if (uint64_t number = 0;
			std::from_chars(token.data(), token.data() + token.size(), number).ptr == token.data() + token.size())
			value = static_cast<int64_t>(number);
		const auto entity = CommandRegistry::resolveEntity(iScene, value);
		if (!entity)
			return fail(CommandError::UnknownEntity, std::format("no entity matches `{}`", token));
		if (std::ranges::find(entities, *entity) == entities.end())
			entities.push_back(*entity);
	}
	if (entities.empty())
		return fail(CommandError::MissingArgument, "`entities` names no entity");
	return entities;
}

auto isDescendantOf(const scene::Scene& iScene, const scene::Entity& iEntity, const scene::Entity& iAncestor) -> bool {
	auto parent = iEntity.getComponent<scene::component::Hierarchy>().parentId;
	while (parent != core::UUID{0}) {
		if (parent == iAncestor.getUUID())
			return true;
		const auto above = iScene.findEntityByUUID(parent);
		if (!above)
			return false;
		parent = above.getComponent<scene::component::Hierarchy>().parentId;
	}
	return false;
}

auto topLevelOnly(const scene::Scene& iScene, const std::vector<scene::Entity>& iEntities)
		-> std::vector<scene::Entity> {
	std::vector<scene::Entity> kept;
	for (const auto& entity: iEntities) {
		const bool covered = std::ranges::any_of(iEntities, [&](const scene::Entity& iOther) -> bool {
			return iOther != entity && isDescendantOf(iScene, entity, iOther);
		});
		if (!covered)
			kept.push_back(entity);
	}
	return kept;
}

auto findCanvasAbove(const scene::Scene& iScene, scene::Entity iEntity) -> std::optional<scene::Entity> {
	while (iEntity) {
		if (iEntity.hasComponent<scene::component::Canvas>())
			return iEntity;
		const auto parent = iEntity.getComponent<scene::component::Hierarchy>().parentId;
		if (parent == core::UUID{0})
			return std::nullopt;
		iEntity = iScene.findEntityByUUID(parent);
	}
	return std::nullopt;
}

auto toPixels(const math::vec2& iSize) -> math::vec2ui {
	return {static_cast<uint32_t>(std::max(1.f, iSize.x())), static_cast<uint32_t>(std::max(1.f, iSize.y()))};
}

auto resolutionOf(const scene::Scene& iScene, const scene::Entity& iEntity, const CommandArgs& iArgs)
		-> expected<math::vec2ui, CommandFailure> {
	if (const auto given = iArgs.get<math::vec2>("resolution"); given)
		return toPixels(*given);
	if (const auto reference = getHudReferenceResolution(iScene, iEntity); reference)
		return *reference;
	return fail(CommandError::NotApplicable, std::format("`{}` is under no canvas", iEntity.getName()));
}

struct LaidOut {
	UiRect::Frame frame;// parent area and canvas size, in reference pixels
	UiRect::Bounds self;// rectangle of the widget, in reference pixels
};

auto layOut(scene::Scene& ioScene, const scene::Entity& iEntity, const math::vec2ui& iResolution)
		-> std::optional<LaidOut> {
	auto& layout = ioScene.getHudLayout();
	layout.compute(ioScene, iResolution, true);
	const auto* node = layout.findNode(static_cast<entt::entity>(iEntity));
	if (node == nullptr)
		return std::nullopt;
	const auto inReference = [&node](const UiRect::Bounds& iBounds) -> UiRect::Bounds {
		return {.position = iBounds.position / node->scale, .size = iBounds.size / node->scale};
	};
	LaidOut result{.frame = {}, .self = inReference(node->bounds)};
	const math::vec2 screen{static_cast<float>(iResolution.x()), static_cast<float>(iResolution.y())};
	result.frame.screen = screen / node->scale;
	if (node->parent == scene::ui::HudNode::noParent)
		result.frame.parent = {.position = {0.f, 0.f}, .size = result.frame.screen};
	else
		result.frame.parent = inReference(layout.getNodes()[node->parent].childArea());
	layout.invalidate();
	return result;
}

auto keepBounds(const shared<scene::Scene>& ioScene, const scene::Entity& iEntity, const UiRect& iNew,
				const CommandArgs& iArgs) -> expected<UiRect, CommandFailure> {
	const auto resolution = resolutionOf(*ioScene, iEntity, iArgs);
	if (!resolution)
		return unexpected<CommandFailure>{resolution.error()};
	const auto placed = layOut(*ioScene, iEntity, *resolution);
	if (!placed)
		return fail(CommandError::NotApplicable,
					std::format("`{}` is not laid out (hidden?), pass `keep_bounds` false", iEntity.getName()));
	return solveHudRect(iNew, placed->frame, placed->self);
}

auto describeRects(const std::vector<scene::Entity>& iEntities, const std::string_view iVerb) -> std::string {
	if (iEntities.size() == 1)
		return std::format("{} '{}'", iVerb, iEntities.front().getName());
	return std::format("{} {} widgets", iVerb, iEntities.size());
}

auto rectsCommand(const scene::Entity& iEntity, const UiRect& iAfter, std::string iDescription) -> Prepared {
	const HudRectChange change{.entity = iEntity.getUUID(), .before = iEntity.getComponent<UiRect>(), .after = iAfter};
	if (sameRect(change.before, change.after))
		return fail(CommandError::NotApplicable, std::format("`{}` already has this rectangle", iEntity.getName()));
	return PreparedCommand{.command = mkUniq<HudRectsCommand>(std::vector{change}, std::move(iDescription)),
						   .applied = false,
						   .entity = iEntity.getUUID()};
}

// One unit name for both axes, or two separated by a comma ("Pixels,ParentHeight").
auto parseUnits(const CommandArgs& iArgs, const char* iName) -> expected<std::optional<UiRect::Units>, CommandFailure> {
	if (!iArgs.has(iName))
		return std::optional<UiRect::Units>{};
	std::vector<UiRect::Unit> units;
	for (const auto word: std::views::split(iArgs.getText(iName), ',')) {
		std::string token{std::string_view{word.begin(), word.end()}};
		std::erase_if(token, [](const char iChar) -> bool { return std::isspace(static_cast<unsigned char>(iChar)); });
		const auto unit = UiRect::parseUnit(token);
		if (!unit)
			return fail(CommandError::InvalidArgument,
						std::format("`{}`: `{}` is not a unit (Pixels, ParentWidth, ParentHeight, ScreenWidth, "
									"ScreenHeight)",
									iName, token));
		units.push_back(*unit);
	}
	if (units.empty() || units.size() > 2)
		return fail(CommandError::InvalidArgument,
					std::format("`{}` takes one unit or two separated by a comma", iName));
	return std::optional<UiRect::Units>{UiRect::Units{.x = units.front(), .y = units.back()}};
}

auto setRect(const shared<scene::Scene>& ioScene, const CommandArgs& iArgs) -> Prepared {
	const auto entity = widgetArg(*ioScene, iArgs, "entity");
	if (!entity)
		return unexpected<CommandFailure>{entity.error()};
	UiRect rect = entity->getComponent<UiRect>();
	bool given = false;
	const auto assign = [&](const char* iName, math::vec2& oField) -> void {
		if (const auto value = iArgs.get<math::vec2>(iName); value) {
			oField = *value;
			given = true;
		}
	};
	assign("anchor_min", rect.anchorMin);
	assign("anchor_max", rect.anchorMax);
	assign("pivot", rect.pivot);
	assign("size", rect.size);
	assign("offset", rect.anchorOffset);
	const auto sizeUnit = parseUnits(iArgs, "size_unit");
	if (!sizeUnit)
		return unexpected<CommandFailure>{sizeUnit.error()};
	const auto offsetUnit = parseUnits(iArgs, "offset_unit");
	if (!offsetUnit)
		return unexpected<CommandFailure>{offsetUnit.error()};
	if (*sizeUnit) {
		rect.sizeUnit = **sizeUnit;
		given = true;
	}
	if (*offsetUnit) {
		rect.offsetUnit = **offsetUnit;
		given = true;
	}
	if (!given)
		return fail(CommandError::MissingArgument,
					"give `anchor_min`, `anchor_max`, `pivot`, `size`, `offset`, `size_unit` or `offset_unit`");
	return rectsCommand(*entity, rect, std::format("Edit rect of '{}'", entity->getName()));
}

auto setAnchors(const shared<scene::Scene>& ioScene, const CommandArgs& iArgs) -> Prepared {
	const auto entity = widgetArg(*ioScene, iArgs, "entity");
	if (!entity)
		return unexpected<CommandFailure>{entity.error()};
	const auto anchorMin = iArgs.get<math::vec2>("anchor_min");
	const auto anchorMax = iArgs.get<math::vec2>("anchor_max");
	if (!anchorMin && !anchorMax)
		return fail(CommandError::MissingArgument, "give `anchor_min` or `anchor_max`");
	UiRect rect = entity->getComponent<UiRect>();
	if (anchorMin) {
		rect.anchorMin = *anchorMin;
		if (!anchorMax)
			rect.anchorMax = *anchorMin;
	}
	if (anchorMax)
		rect.anchorMax = *anchorMax;
	if (iArgs.getBool("keep_bounds", true)) {
		const auto kept = keepBounds(ioScene, *entity, rect, iArgs);
		if (!kept)
			return unexpected<CommandFailure>{kept.error()};
		rect = *kept;
	}
	return rectsCommand(*entity, rect, std::format("Set anchors of '{}'", entity->getName()));
}

auto setPivot(const shared<scene::Scene>& ioScene, const CommandArgs& iArgs) -> Prepared {
	const auto entity = widgetArg(*ioScene, iArgs, "entity");
	if (!entity)
		return unexpected<CommandFailure>{entity.error()};
	const auto pivot = iArgs.get<math::vec2>("pivot");
	if (!pivot)
		return fail(CommandError::MissingArgument, "argument `pivot` is missing");
	UiRect rect = entity->getComponent<UiRect>();
	rect.pivot = *pivot;
	if (iArgs.getBool("keep_bounds", true)) {
		const auto kept = keepBounds(ioScene, *entity, rect, iArgs);
		if (!kept)
			return unexpected<CommandFailure>{kept.error()};
		rect = *kept;
	}
	return rectsCommand(*entity, rect, std::format("Set pivot of '{}'", entity->getName()));
}

auto moveWidgets(const shared<scene::Scene>& ioScene, const CommandArgs& iArgs) -> Prepared {
	const auto listed = parseEntityList(*ioScene, iArgs.getText("entities"));
	if (!listed)
		return unexpected<CommandFailure>{listed.error()};
	const auto delta = iArgs.get<math::vec2>("delta");
	if (!delta)
		return fail(CommandError::MissingArgument, "argument `delta` is missing");
	const auto moved = topLevelOnly(*ioScene, *listed);
	std::vector<HudRectChange> changes;
	for (const auto& entity: moved) {
		if (!entity.hasComponent<UiRect>())
			return fail(CommandError::InvalidArgument, std::format("`{}` has no UI Rect", entity.getName()));
		HudRectChange change{.entity = entity.getUUID(),
							 .before = entity.getComponent<UiRect>(),
							 .after = entity.getComponent<UiRect>()};
		if (change.after.offsetUnit.isPixels()) {
			change.after.anchorOffset += *delta;
		} else {
			// A ratio offset moves by the equivalent ratio, the unit kept.
			const auto resolution = resolutionOf(*ioScene, entity, iArgs);
			if (!resolution)
				return unexpected<CommandFailure>{resolution.error()};
			const auto placed = layOut(*ioScene, entity, *resolution);
			if (!placed)
				return fail(
						CommandError::NotApplicable,
						std::format("`{}` is not laid out (hidden?), cannot move a ratio offset", entity.getName()));
			change.after.moveBy(*delta, placed->frame);
		}
		changes.push_back(change);
	}
	if (*delta == math::vec2{0.f, 0.f})
		return fail(CommandError::NotApplicable, "the move is null");
	return PreparedCommand{.command = mkUniq<HudRectsCommand>(std::move(changes), describeRects(moved, "Move")),
						   .applied = false,
						   .entity = moved.front().getUUID(),
						   .data = {{"count", static_cast<int64_t>(moved.size())}}};
}

auto deleteWidgets(const shared<scene::Scene>& ioScene, const CommandArgs& iArgs) -> Prepared {
	const auto listed = parseEntityList(*ioScene, iArgs.getText("entities"));
	if (!listed)
		return unexpected<CommandFailure>{listed.error()};
	const auto removed = topLevelOnly(*ioScene, *listed);
	std::vector<uniq<SceneUndoCommand>> commands;
	commands.reserve(removed.size());
	for (const auto& entity: removed) commands.push_back(mkUniq<DeleteSubtreeCommand>(entity, *ioScene));
	ResultData data{{"count", static_cast<int64_t>(removed.size())}};
	if (commands.size() == 1)
		return PreparedCommand{.command = std::move(commands.front()), .applied = false, .data = std::move(data)};
	return PreparedCommand{
			.command = mkUniq<UndoGroupCommand<scene::Scene>>(std::move(commands), describeRects(removed, "Delete")),
			.applied = false,
			.data = std::move(data)};
}

auto reparentWidget(const shared<scene::Scene>& ioScene, const CommandArgs& iArgs) -> Prepared {
	const auto entity = widgetArg(*ioScene, iArgs, "entity");
	if (!entity)
		return unexpected<CommandFailure>{entity.error()};
	const auto parent = entityArg(*ioScene, iArgs, "parent");
	if (!parent)
		return unexpected<CommandFailure>{parent.error()};
	if (*parent == *entity || isDescendantOf(*ioScene, *parent, *entity))
		return fail(CommandError::NotApplicable, "a widget cannot go under itself or its own children");
	if (!parent->hasComponent<scene::component::Canvas>() && !parent->hasComponent<UiRect>())
		return fail(CommandError::InvalidArgument, std::format("`{}` is not a canvas nor a widget", parent->getName()));
	const auto resolution = resolutionOf(*ioScene, *entity, iArgs);
	if (!resolution)
		return unexpected<CommandFailure>{resolution.error()};

	const auto oldSlot = HierarchySlot::capture(*entity, *ioScene);
	const auto& siblings = parent->getComponent<scene::component::Hierarchy>().childrenIds;
	const bool sameParent = oldSlot.parentUuid == parent->getUUID();
	const size_t count = siblings.size() - (sameParent ? 1 : 0);
	const auto index = static_cast<size_t>(
			std::max<int64_t>(0, iArgs.get<int64_t>("index").value_or(static_cast<int64_t>(count))));
	const HierarchySlot newSlot{.parentUuid = parent->getUUID(), .siblingIndex = std::min(index, count)};
	const auto before = entity->getComponent<UiRect>();
	UiRect after = before;
	if (iArgs.getBool("keep_bounds", true)) {
		const auto placed = layOut(*ioScene, *entity, *resolution);
		if (!placed)
			return fail(CommandError::NotApplicable,
						std::format("`{}` is not laid out (hidden?), pass `keep_bounds` false", entity->getName()));
		newSlot.restore(*entity, *ioScene);
		const auto landed = layOut(*ioScene, *entity, *resolution);
		oldSlot.restore(*entity, *ioScene);
		if (!landed)
			return fail(CommandError::NotApplicable, "the new parent is not laid out (hidden?)");
		after = solveHudRect(before, landed->frame, placed->self);
	}
	if (oldSlot.parentUuid == newSlot.parentUuid && oldSlot.siblingIndex == newSlot.siblingIndex &&
		sameRect(before, after))
		return fail(CommandError::NotApplicable, "the widget is already there");
	return PreparedCommand{.command = mkUniq<HudReparentCommand>(
								   HudRectChange{.entity = entity->getUUID(), .before = before, .after = after},
								   oldSlot, newSlot, entity->getName()),
						   .applied = false,
						   .entity = entity->getUUID()};
}

struct KindDefaults {
	std::string_view name;
	math::vec2 size;
};

constexpr std::array<KindDefaults, 17> kindDefaults{{{"canvas", {0.f, 0.f}},
													 {"panel", {240.f, 160.f}},
													 {"label", {160.f, 32.f}},
													 {"image", {96.f, 96.f}},
													 {"button", {140.f, 40.f}},
													 {"slider", {200.f, 20.f}},
													 {"checkbox", {180.f, 24.f}},
													 {"dropdown", {180.f, 24.f}},
													 {"progress_bar", {200.f, 16.f}},
													 {"window", {320.f, 220.f}},
													 {"layout", {240.f, 160.f}},
													 {"scroll_view", {240.f, 160.f}},
													 {"list", {240.f, 200.f}},
													 {"table", {320.f, 220.f}},
													 {"tree", {200.f, 120.f}},
													 {"plot", {360.f, 220.f}},
													 {"line", {200.f, 80.f}}}};

// The serialized name of a texture given as a path of an asset folder (absolute or not) or already serialized.
auto textureName(const std::string& iTexture) -> std::string {
	for (const std::string_view prefix: {"gid:", "nam:", "pat:", "emp:"})
		if (iTexture.starts_with(prefix))
			return iTexture;
	const std::filesystem::path path{iTexture};
	if (!path.is_absolute())
		return std::format("nam:{}", path.generic_string());
	if (app::Application::instanced())
		for (const auto& [title, assetsPath]: app::Application::get().getAssetDirectories())
			if (const auto relative = path.lexically_relative(assetsPath);
				!relative.empty() && *relative.begin() != "..")
				return std::format("nam:{}", relative.generic_string());
	return std::format("pat:{}", path.generic_string());
}

void addKindComponents(scene::Entity& ioEntity, const std::string& iKind, const std::string& iTexture) {
	namespace comp = scene::component;
	if (iKind == "panel") {
		ioEntity.addComponent<comp::UiPanel>();
	} else if (iKind == "label") {
		ioEntity.addComponent<comp::UiText>().text = "Label";
	} else if (iKind == "image") {
		auto& image = ioEntity.addComponent<comp::UiImage>();
		if (!iTexture.empty())
			image.texture =
					renderer::gpu::Texture2D::createFromSerializedForDeserialize(appRenderer(), textureName(iTexture));
	} else if (iKind == "button") {
		ioEntity.addComponent<comp::UiButton>();
		auto& text = ioEntity.addComponent<comp::UiText>();
		text.text = "Button";
		text.horizontalAlignment = data::fonts::HorizontalAlignment::Center;
	} else if (iKind == "slider") {
		ioEntity.addComponent<comp::UiSlider>();
	} else if (iKind == "checkbox") {
		ioEntity.addComponent<comp::UiCheckbox>().label = "Checkbox";
	} else if (iKind == "dropdown") {
		ioEntity.addComponent<comp::UiDropdown>().options = {"Option 1", "Option 2"};
	} else if (iKind == "progress_bar") {
		ioEntity.addComponent<comp::UiProgressBar>();
	} else if (iKind == "window") {
		ioEntity.addComponent<comp::UiWindow>();
	} else if (iKind == "layout") {
		auto& panel = ioEntity.addComponent<comp::UiPanel>();
		panel.backgroundColor = {0.f, 0.f, 0.f, 0.f};
		ioEntity.addComponent<comp::UiLayout>();
	} else if (iKind == "scroll_view") {
		auto& panel = ioEntity.addComponent<comp::UiPanel>();
		panel.backgroundColor = {0.f, 0.f, 0.f, 0.f};
		ioEntity.addComponent<comp::UiScrollView>();
		ioEntity.addComponent<comp::UiLayout>();
	} else if (iKind == "list") {
		auto& list = ioEntity.addComponent<comp::UiList>();
		list.setCount(12);
	} else if (iKind == "plot") {
		auto& plot = ioEntity.addComponent<comp::UiPlot>();
		const auto line = plot.addSeries("Signal", {0.4f, 0.8f, 1.f, 1.f});
		for (int i = 0; i <= 20; ++i)
			plot.addPoint(line, {static_cast<float>(i), std::sin(static_cast<float>(i) * 0.5f)});
	} else if (iKind == "line") {
		auto& line = ioEntity.addComponent<comp::UiLine>();
		line.points = {{0.f, 80.f}, {100.f, 0.f}, {200.f, 40.f}};
		line.endArrow = true;
	} else if (iKind == "table") {
		auto& list = ioEntity.addComponent<comp::UiList>();
		auto& table = ioEntity.addComponent<comp::UiTable>();
		table.setRows({{"Iron", "12"}, {"Copper", "7"}, {"Gold", "3"}}, list);
	} else if (iKind == "tree") {
		auto& list = ioEntity.addComponent<comp::UiList>();
		auto& tree = ioEntity.addComponent<comp::UiTree>();
		tree.nodes = {{.text = "Items", .depth = 0, .expanded = true},
					  {.text = "Sword", .depth = 1, .expanded = true},
					  {.text = "Shield", .depth = 1, .expanded = true}};
		tree.rebuild(list);
	}
}

auto firstCanvas(const scene::Scene& iScene) -> std::optional<scene::Entity> {
	std::optional<scene::Entity> first;
	int32_t order = 0;
	for (const auto view = iScene.view<scene::component::Canvas>(); const auto handle: view) {
		if (const auto sortOrder = view.get<scene::component::Canvas>(handle).sortOrder; !first || sortOrder < order) {
			first = scene::Entity{handle, const_cast<scene::Scene*>(&iScene)};
			order = sortOrder;
		}
	}
	return first;
}

auto addWidget(const shared<scene::Scene>& ioScene, const CommandArgs& iArgs) -> Prepared {
	const auto kind = iArgs.getText("kind");
	const auto* const defaults = core::utils::findEntry(kindDefaults, kind, &KindDefaults::name);
	const auto name = iArgs.getText("name", kind);
	const auto sizeUnit = parseUnits(iArgs, "size_unit");
	if (!sizeUnit)
		return unexpected<CommandFailure>{sizeUnit.error()};
	const auto offsetUnit = parseUnits(iArgs, "offset_unit");
	if (!offsetUnit)
		return unexpected<CommandFailure>{offsetUnit.error()};
	std::vector<uniq<SceneUndoCommand>> commands;
	if (kind == "canvas") {
		auto canvas = ioScene->createEntity(name);
		canvas.addComponent<scene::component::Canvas>();
		return PreparedCommand{.command = mkUniq<CreateEntityCommand>(canvas),
							   .applied = true,
							   .entity = canvas.getUUID()};
	}
	std::optional<scene::Entity> parent;
	if (iArgs.has("parent")) {
		const auto found = entityArg(*ioScene, iArgs, "parent");
		if (!found)
			return unexpected<CommandFailure>{found.error()};
		if (!findCanvasAbove(*ioScene, *found))
			return fail(CommandError::InvalidArgument, std::format("`{}` is under no canvas", found->getName()));
		parent = *found;
	} else if (const auto canvas = firstCanvas(*ioScene); canvas) {
		parent = *canvas;
	}
	if (!parent) {
		auto canvas = ioScene->createEntity("HUD Canvas");
		canvas.addComponent<scene::component::Canvas>();
		commands.push_back(mkUniq<CreateEntityCommand>(canvas));
		parent = canvas;
	}
	auto widget = ioScene->createEntity(name);
	ioScene->setParent(widget, *parent);
	auto& rect = widget.addComponent<UiRect>();
	rect.size = iArgs.get<math::vec2>("size").value_or(defaults->size);
	if (const auto anchor = iArgs.get<math::vec2>("anchor"); anchor) {
		rect.anchorMin = *anchor;
		rect.anchorMax = *anchor;
	}
	rect.anchorOffset = iArgs.get<math::vec2>("offset").value_or(math::vec2{0.f, 0.f});
	rect.sizeUnit = sizeUnit->value_or(UiRect::Units{});
	rect.offsetUnit = offsetUnit->value_or(UiRect::Units{});
	addKindComponents(widget, kind, iArgs.getText("texture"));
	commands.push_back(mkUniq<CreateEntityCommand>(widget));
	if (commands.size() == 1)
		return PreparedCommand{.command = std::move(commands.front()), .applied = true, .entity = widget.getUUID()};
	return PreparedCommand{
			.command = mkUniq<UndoGroupCommand<scene::Scene>>(std::move(commands), std::format("Add {}", kind)),
			.applied = true,
			.entity = widget.getUUID()};
}

auto entitiesSpec(std::string iDescription) -> ArgSpec {
	return {.name = "entities", .type = ArgType::Text, .required = true, .description = std::move(iDescription)};
}

auto entitySpec(std::string iDescription) -> ArgSpec {
	return {.name = "entity", .type = ArgType::Entity, .required = true, .description = std::move(iDescription)};
}

auto keepBoundsSpec() -> ArgSpec {
	return {.name = "keep_bounds",
			.type = ArgType::Bool,
			.description = "Change the offset and the size so the widget stays where it is on screen.",
			.defaultValue = true};
}

auto unitSpec(std::string iName, const std::string_view iNumbers) -> ArgSpec {
	return {.name = std::move(iName),
			.type = ArgType::Text,
			.description =
					std::format("Unit of the {} numbers: Pixels, ParentWidth, ParentHeight, ScreenWidth or "
								"ScreenHeight (ratios, 0.25 = a quarter); two separated by a comma for X then Y.",
								iNumbers)};
}

auto resolutionSpec() -> ArgSpec {
	return {.name = "resolution",
			.type = ArgType::Vec2,
			.description = "Screen size in pixels the position is measured at (the reference resolution of the "
						   "canvas when absent)."};
}

}// namespace

HudRectsCommand::HudRectsCommand(std::vector<HudRectChange> iChanges, std::string iDescription)
	: m_changes{std::move(iChanges)}, m_description{std::move(iDescription)} {
	if (!m_changes.empty()) {
		m_selectAfterUndo = m_changes.front().entity;
		m_selectAfterRedo = m_changes.front().entity;
	}
}

HudRectsCommand::~HudRectsCommand() = default;

void HudRectsCommand::undo(scene::Scene& ioScene) {
	for (const auto& change: m_changes) {
		if (const auto entity = ioScene.findEntityByUUID(change.entity); entity && entity.hasComponent<UiRect>())
			entity.getComponent<UiRect>() = change.before;
	}
}

void HudRectsCommand::redo(scene::Scene& ioScene) {
	for (const auto& change: m_changes) {
		if (const auto entity = ioScene.findEntityByUUID(change.entity); entity && entity.hasComponent<UiRect>())
			entity.getComponent<UiRect>() = change.after;
	}
}

auto HudRectsCommand::mergeWith(const SceneUndoCommand& iOther) -> bool {
	const auto* other = dynamic_cast<const HudRectsCommand*>(&iOther);
	if (other == nullptr || other->m_changes.size() != m_changes.size())
		return false;
	for (size_t i = 0; i < m_changes.size(); ++i) {
		if (other->m_changes[i].entity != m_changes[i].entity)
			return false;
	}
	for (size_t i = 0; i < m_changes.size(); ++i) m_changes[i].after = other->m_changes[i].after;
	m_description = other->m_description;
	m_timestamp = other->m_timestamp;
	return true;
}

auto HudRectsCommand::typeId() const -> size_t {
	uint64_t hash = 0x48754452ULL;// "HuDR"
	for (const auto& change: m_changes)
		hash = (hash * 1099511628211ULL) ^ std::hash<uint64_t>{}(static_cast<uint64_t>(change.entity));
	return static_cast<size_t>(hash);
}

HudReparentCommand::HudReparentCommand(const HudRectChange& iChange, const HierarchySlot& iOldSlot,
									   const HierarchySlot& iNewSlot, std::string iName)
	: m_change{iChange}, m_oldSlot{iOldSlot}, m_newSlot{iNewSlot}, m_name{std::move(iName)} {
	m_selectAfterUndo = iChange.entity;
	m_selectAfterRedo = iChange.entity;
}

HudReparentCommand::~HudReparentCommand() = default;

void HudReparentCommand::undo(scene::Scene& ioScene) {
	const auto entity = ioScene.findEntityByUUID(m_change.entity);
	if (!entity)
		return;
	m_oldSlot.restore(entity, ioScene);
	entity.getComponent<UiRect>() = m_change.before;
}

void HudReparentCommand::redo(scene::Scene& ioScene) {
	const auto entity = ioScene.findEntityByUUID(m_change.entity);
	if (!entity)
		return;
	m_newSlot.restore(entity, ioScene);
	entity.getComponent<UiRect>() = m_change.after;
}

auto HudReparentCommand::description() const -> std::string { return std::format("Reparent '{}'", m_name); }

auto getHudWidgetKinds() -> const std::vector<std::string>& {
	static const std::vector<std::string> kinds = [] -> std::vector<std::string> {
		std::vector<std::string> names;
		names.reserve(kindDefaults.size());
		for (const auto& defaults: kindDefaults) names.emplace_back(defaults.name);
		return names;
	}();
	return kinds;
}

auto solveHudRect(const UiRect& iBase, const UiRect::Frame& iFrame, const UiRect::Bounds& iTarget) -> UiRect {
	const auto scaled = [](const math::vec2& iA, const math::vec2& iB) -> math::vec2 {
		return {iA.x() * iB.x(), iA.y() * iB.y()};
	};
	UiRect rect = iBase;
	const auto& parent = iFrame.parent;
	const math::vec2 cornerMin = parent.position + scaled(parent.size, iBase.anchorMin);
	const math::vec2 cornerMax = parent.position + scaled(parent.size, iBase.anchorMax);
	const math::vec2 span = cornerMax - cornerMin;
	// The solution is in reference pixels, written back in the units the widget uses.
	rect.setPixelSize(iTarget.size - span, iFrame);
	const math::vec2 pivotPoint = iTarget.position + scaled(iTarget.size, iBase.pivot);
	rect.setPixelOffset(pivotPoint - (cornerMin + scaled(span, iBase.pivot)), iFrame);
	return rect;
}

auto getHudParentBounds(scene::Scene& ioScene, const scene::Entity& iEntity, const math::vec2ui& iResolution)
		-> std::optional<UiRect::Bounds> {
	if (const auto placed = layOut(ioScene, iEntity, iResolution); placed)
		return placed->frame.parent;
	return std::nullopt;
}

auto getHudReferenceResolution(const scene::Scene& iScene, const scene::Entity& iEntity)
		-> std::optional<math::vec2ui> {
	if (const auto canvas = findCanvasAbove(iScene, iEntity); canvas)
		return toPixels(canvas->getComponent<scene::component::Canvas>().referenceResolution);
	return std::nullopt;
}

auto makeHudScene(scene::Scene& ioScene) -> scene::Entity {
	ioScene.setDocumentKind(scene::DocumentKind::Hud);
	ioScene.setHudPath(std::string{});
	auto canvas = ioScene.createEntity("HUD Canvas");
	canvas.addComponent<scene::component::Canvas>();
	return canvas;
}

namespace {

auto createHud(const CommandContext& /*iContext*/, const CommandArgs& iArgs)
		-> expected<CommandResult, CommandFailure> {
	const std::filesystem::path path{iArgs.getText("path")};
	if (path.extension() != ".owlhud")
		return fail(CommandError::InvalidArgument, "`path` must end with `.owlhud`");
	if (exists(path))
		return fail(CommandError::NotApplicable, std::format("{} already exists", path.generic_string()));
	const auto resolution = iArgs.get<math::vec2>("resolution").value_or(math::vec2{1280.f, 720.f});
	if (resolution.x() < 1.f || resolution.y() < 1.f)
		return fail(CommandError::InvalidArgument, "`resolution` must be at least one pixel wide and high");
	std::error_code error;
	if (path.has_parent_path())
		std::filesystem::create_directories(path.parent_path(), error);
	const auto hud = mkShared<scene::Scene>();
	makeHudScene(*hud).getComponent<scene::component::Canvas>().referenceResolution = resolution;
	if (const scene::SceneSerializer serializer{hud}; !serializer.serialize(path))
		return fail(CommandError::NotApplicable, std::format("cannot write {}", path.generic_string()));
	return CommandResult{.entity = core::UUID{0},
						 .description = std::format("Create HUD {}", path.filename().string()),
						 .data = {{"path", path.generic_string()}}};
}

}// namespace

void addHudCommands(CommandRegistry& ioRegistry) {
	ioRegistry.add({.name = "hud.create",
					.description = "Write a new HUD file holding its root canvas; `scene.open` opens it to add the "
								   "widgets (not an undo entry).",
					.args = {{.name = "path",
							  .type = ArgType::Text,
							  .required = true,
							  .description = "`.owlhud` file written, its folders created; it must not exist.",
							  .projectPath = true},
							 {.name = "resolution",
							  .type = ArgType::Vec2,
							  .description = "Reference resolution of the canvas, pixels (1280 x 720 when absent)."}},
					.factory = {},
					.run = createHud,
					.allowedInPlay = true,
					.needsScene = false});
	ioRegistry.add(
			{.name = "hud.add_widget",
			 .description = "Add a HUD widget (or a canvas) under a canvas or a widget; the first canvas is "
							"used, and created, when `parent` is absent.",
			 .args = {{.name = "kind",
					   .type = ArgType::Enum,
					   .required = true,
					   .description = "Kind of widget.",
					   .choices = getHudWidgetKinds()},
					  {.name = "name", .type = ArgType::Text, .description = "Tag (the kind when absent)."},
					  {.name = "parent",
					   .type = ArgType::Entity,
					   .description = "Canvas or widget it goes under (the first canvas when absent)."},
					  {.name = "size",
					   .type = ArgType::Vec2,
					   .description = "Size in `size_unit` (reference pixels by default; a default per kind when "
									  "absent)."},
					  {.name = "anchor",
					   .type = ArgType::Vec2,
					   .description = "Anchor point in the parent, (0, 0) top-left to (1, 1) bottom-right "
									  "(the centre when absent)."},
					  {.name = "offset",
					   .type = ArgType::Vec2,
					   .description = "Offset of the pivot from the anchor, in `offset_unit` (reference pixels "
									  "by default)."},
					  unitSpec("size_unit", "size"),
					  unitSpec("offset_unit", "offset"),
					  {.name = "texture",
					   .type = ArgType::Text,
					   .description = "Texture of an `image`, relative to an asset folder.",
					   .projectPath = true}},
			 .factory = addWidget});
	ioRegistry.add({.name = "hud.set_rect",
					.description =
							"Set the anchors, pivot, size, offset or their units of a widget, as given (the numbers "
							"are read in the units the widget ends with); nothing else moves.",
					.args = {entitySpec("Widget changed."),
							 {.name = "anchor_min", .type = ArgType::Vec2, .description = "Top-left anchor."},
							 {.name = "anchor_max", .type = ArgType::Vec2, .description = "Bottom-right anchor."},
							 {.name = "pivot", .type = ArgType::Vec2, .description = "Pivot in the widget."},
							 {.name = "size", .type = ArgType::Vec2, .description = "Size, in `size_unit`."},
							 {.name = "offset",
							  .type = ArgType::Vec2,
							  .description = "Offset of the pivot, in `offset_unit`."},
							 unitSpec("size_unit", "size"),
							 unitSpec("offset_unit", "offset")},
					.factory = setRect});
	ioRegistry.add({.name = "hud.set_anchors",
					.description = "Move the anchors of a widget; by default the widget stays where it is on screen.",
					.args = {entitySpec("Widget changed."),
							 {.name = "anchor_min",
							  .type = ArgType::Vec2,
							  .description = "Top-left anchor (both anchors when `anchor_max` is absent)."},
							 {.name = "anchor_max", .type = ArgType::Vec2, .description = "Bottom-right anchor."},
							 keepBoundsSpec(),
							 resolutionSpec()},
					.factory = setAnchors});
	ioRegistry.add({.name = "hud.set_pivot",
					.description = "Move the pivot of a widget; by default the widget stays where it is on screen.",
					.args = {entitySpec("Widget changed."),
							 {.name = "pivot",
							  .type = ArgType::Vec2,
							  .required = true,
							  .description = "Pivot in the widget, (0, 0) top-left to (1, 1) bottom-right."},
							 keepBoundsSpec(),
							 resolutionSpec()},
					.factory = setPivot});
	ioRegistry.add({.name = "hud.move",
					.description = "Move widgets by a distance in reference pixels, as one step (the offset of a "
								   "widget in ratio units moves by the equivalent ratio); a widget under another "
								   "moved one follows it.",
					.args = {entitiesSpec("UUIDs or tags of the widgets, separated by commas."),
							 {.name = "delta",
							  .type = ArgType::Vec2,
							  .required = true,
							  .description = "Distance in reference pixels (positive Y goes down)."},
							 resolutionSpec()},
					.factory = moveWidgets});
	ioRegistry.add({.name = "hud.delete",
					.description = "Delete widgets and their children, as one step.",
					.args = {entitiesSpec("UUIDs or tags of the widgets, separated by commas.")},
					.factory = deleteWidgets});
	ioRegistry.add({.name = "hud.reparent",
					.description = "Put a widget under a canvas or another widget, at an index among its children "
								   "(the last one, drawn on top, when absent).",
					.args = {entitySpec("Widget moved."),
							 {.name = "parent",
							  .type = ArgType::Entity,
							  .required = true,
							  .description = "New parent: a canvas or a widget."},
							 {.name = "index", .type = ArgType::Integer, .description = "Index among the children."},
							 keepBoundsSpec(),
							 resolutionSpec()},
					.factory = reparentWidget});
}

}// namespace owl::nest::commands
