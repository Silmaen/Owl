/**
 * @file SceneRegistration.cpp
 * @author Silmaen
 * @date 15/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "BuiltinCommands.h"

#include "../EntitySnapshot.h"
#include "AppContext.h"
#include "CommandRegistry.h"
#include "CommandSupport.h"
#include "EntityCommands.h"
#include "HudCommands.h"
#include "HudThemeCommands.h"
#include "SceneSettingsCommands.h"

#include <scene/HudTheme.h>
#include <scene/SceneSerializer.h>
#include <scene/component/components.h>
#include <script/visual/VisualScript.h>
#include <sound/Bus.h>
#include <sound/SoundSystem.h>

#include <algorithm>
#include <cmath>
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

namespace {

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

auto setSceneLoadingScreen(const shared<scene::Scene>& ioScene, const CommandArgs& iArgs) -> Prepared {
	const auto path = iArgs.getText("path");
	if (const auto extension = std::filesystem::path{path}.extension();
		!path.empty() && extension != ".owl" && extension != ".owlhud")
		return fail(CommandError::InvalidArgument, std::format("`{}` is not an `.owl` nor an `.owlhud` file", path));
	if (path == ioScene->getLoadingScreen())
		return fail(CommandError::NotApplicable, "the scene already has this loading screen");
	return PreparedCommand{.command = mkUniq<SetSceneLoadingScreenCommand>(ioScene->getLoadingScreen(), path),
						   .applied = false};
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

auto setSubspaceRate(const shared<scene::Scene>& ioScene, const CommandArgs& iArgs) -> Prepared {
	const auto subspace = iArgs.get<int64_t>("subspace");
	if (!subspace || *subspace < 1 || *subspace > scene::component::Subspace::maxId)
		return fail(CommandError::InvalidArgument, "`subspace` must be an integer from 1 to 1023");
	const auto id = static_cast<uint32_t>(*subspace);
	std::optional<double> before;
	if (const auto& rates = ioScene->getSubspaceRates(); rates.contains(id))
		before = rates.at(id);
	std::optional<double> after;
	if (const auto rate = iArgs.get<double>("rate"); rate) {
		if (!std::isfinite(*rate))
			return fail(CommandError::InvalidArgument, "`rate` must be a finite number");
		after = std::clamp(*rate, 0.0, 64.0);
	}
	if (before == after)
		return fail(CommandError::NotApplicable, "the subspace already has this rate");
	return PreparedCommand{.command = mkUniq<SetSubspaceRateCommand>(id, before, after), .applied = false};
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
	if (const auto radius = iArgs.get<double>("region_radius"); radius)
		after.regionRadius = *radius;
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

auto setActiveFrame(const shared<scene::Scene>& ioScene, const CommandArgs& iArgs) -> Prepared {
	core::UUID frame{0};
	if (iArgs.has("entity")) {
		const auto entity = entityArg(*ioScene, iArgs, "entity");
		if (!entity)
			return unexpected<CommandFailure>{entity.error()};
		if (!entity->hasComponent<scene::component::Frame>())
			return fail(CommandError::InvalidArgument, std::format("`{}` has no Frame component", entity->getName()));
		frame = entity->getUUID();
	}
	if (frame == ioScene->getActiveFrame())
		return fail(CommandError::NotApplicable, "that frame is already the active one");
	const math::vec3d universe = ioScene->getFrameOrigin(ioScene->getActiveFrame()) + ioScene->getWorldOrigin();
	return PreparedCommand{.command =
								   mkUniq<SetActiveFrameCommand>(ioScene->getActiveFrame(), ioScene->getWorldOrigin(),
																 frame, universe - ioScene->getFrameOrigin(frame)),
						   .applied = false};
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

}// namespace

void registerSceneCommands(CommandRegistry& ioRegistry) {
	ioRegistry.add(
			{.name = "scene.set_hud",
			 .description =
					 "Choose the HUD asset (`.owlhud`) the scene draws: a path, none, or the project's default HUD.",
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
	ioRegistry.add(
			{.name = "scene.set_loading_screen",
			 .description = "Choose the loading screen of the transitions the scene starts (`scene.transition_to` "
							"naming none): a scene (`.owl`) or a HUD (`.owlhud`) drawn while the next scene loads.",
			 .args = {{.name = "path",
					   .type = ArgType::Text,
					   .description = "Scene or HUD asset, relative to an asset folder; empty for the plain cover.",
					   .defaultValue = std::string{},
					   .projectPath = true}},
			 .factory = setSceneLoadingScreen});
	ioRegistry.add(
			{.name = "scene.set_hud_theme",
			 .description =
					 "Choose the HUD theme (`.owlhudtheme`) of the widgets of the scene or HUD: a path, none, or "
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
	ioRegistry.add(
			{.name = "scene.set_renderers",
			 .description = "Replace the renderer-stack overrides of the scene (layer order, enabled flags, per-layer "
							"settings) by a YAML configuration; empty follows the project stack.",
			 .args = {{.name = "config",
					   .type = ArgType::Text,
					   .description =
							   "YAML of the scene `Renderers:` configuration, as `EnabledRenderersConfig::toYaml` "
							   "writes it.",
					   .defaultValue = std::string{}}},
			 .factory = setSceneRenderers});
	ioRegistry.add(
			{.name = "scene.set_mixer",
			 .description =
					 "Edit the mix of the scene, given to the mixer when it plays: volume, mute and solo of a bus, "
					 "Doppler factor.",
			 .args = {{.name = "bus",
					   .type = ArgType::Enum,
					   .description = "Bus edited by `volume`, `muted` and `solo`.",
					   .choices = {"Master", "Music", "SFX", "Ambient", "Voice"}},
					  {.name = "volume", .type = ArgType::Number, .description = "Volume of the bus, in [0, 2]."},
					  {.name = "muted", .type = ArgType::Bool, .description = "Whether the bus is silent."},
					  {.name = "solo",
					   .type = ArgType::Bool,
					   .description = "Whether only the soloed buses are heard."},
					  {.name = "doppler_factor",
					   .type = ArgType::Number,
					   .description = "Scale of the Doppler effect, in [0, 10] (0 disables it, 1 is physical)."}},
			 .factory = setMixer});
	ioRegistry.add(
			{.name = "sound.set_live_bus",
			 .description =
					 "Change a bus of the live mixer while the game plays (volume, mute, solo), not saved nor an "
					 "undo entry.",
			 .args = {{.name = "bus",
					   .type = ArgType::Enum,
					   .required = true,
					   .description = "The bus.",
					   .choices = {"Master", "Music", "SFX", "Ambient", "Voice"}},
					  {.name = "volume", .type = ArgType::Number, .description = "Volume of the bus, in [0, 2]."},
					  {.name = "muted", .type = ArgType::Bool, .description = "Whether the bus is silent."},
					  {.name = "solo",
					   .type = ArgType::Bool,
					   .description = "Whether only the soloed buses are heard."}},
			 .factory = {},
			 .run = setLiveBus,
			 .allowedInPlay = true,
			 .needsScene = false});
	ioRegistry.add(
			{.name = "scene.set_floating_origin",
			 .description =
					 "Edit the floating origin of the scene: at runtime the world origin follows the primary camera "
					 "once it is farther than the shift radius.",
			 .args = {{.name = "enabled",
					   .type = ArgType::Bool,
					   .description = "Move the world origin with the camera."},
					  {.name = "shift_radius",
					   .type = ArgType::Number,
					   .description = "Distance from the origin, in world units, beyond which the origin moves."}},
			 .factory = setFloatingOrigin});
	ioRegistry.add(
			{.name = "scene.set_world_partition",
			 .description =
					 "Edit the world partition of the scene: at runtime the cells nearer than the load radius to a "
					 "streaming source are merged into the scene, and leave it past the unload radius.",
			 .args = {{.name = "enabled", .type = ArgType::Bool, .description = "Stream the cells at runtime."},
					  {.name = "cell_size", .type = ArgType::Number, .description = "Side of a cell, in world units."},
					  {.name = "load_radius",
					   .type = ArgType::Number,
					   .description = "A cell loads once a source is nearer than this."},
					  {.name = "unload_radius",
					   .type = ArgType::Number,
					   .description =
							   "A cell unloads once every source is farther than this (at least the load radius)."}},
			 .factory = setWorldPartition});
	ioRegistry.add(
			{.name = "scene.add_world_cell",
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
	ioRegistry.add({.name = "scene.set_world_cell_scene",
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
	ioRegistry.add({.name = "scene.remove_world_cells",
					.description = "Remove cells from the world partition.",
					.args = {{.name = "cells",
							  .type = ArgType::Text,
							  .required = true,
							  .description = "Coordinates of the cells, `x y z; x y z`."}},
					.factory = removeWorldCells});
	ioRegistry.add(
			{.name = "scene.move_world_cells",
			 .description = "Move cells of the world partition by a whole number of cells, keeping their scenes.",
			 .args = {{.name = "cells",
					   .type = ArgType::Text,
					   .required = true,
					   .description = "Coordinates of the cells, `x y z; x y z`."},
					  {.name = "offset", .type = ArgType::Vec3, .required = true, .description = "Cells to move by."}},
			 .factory = moveWorldCells});
	ioRegistry.add(
			{.name = "scene.set_world_origin",
			 .description =
					 "Move the world origin of the scene; every root entity keeps its place in the world and its "
					 "transform is written again around the new origin.",
			 .args = {{.name = "x", .type = ArgType::Number, .description = "World x of the new origin."},
					  {.name = "y", .type = ArgType::Number, .description = "World y of the new origin."},
					  {.name = "z", .type = ArgType::Number, .description = "World z of the new origin."}},
			 .factory = setWorldOrigin});
	ioRegistry.add(
			{.name = "scene.set_random_seed",
			 .description =
					 "Set the seed of the random streams of the scene (`math.random`, the entities created in Play): "
					 "the same seed and the same inputs replay the same game.",
			 .args = {{.name = "seed",
					   .type = ArgType::Integer,
					   .required = true,
					   .description = "Seed, a positive integer."}},
			 .factory = setRandomSeed});
	ioRegistry.add(
			{.name = "scene.set_physics_settings",
			 .description =
					 "Change the physics settings of the scene, applied when Play starts; the fields not given keep "
					 "their value.",
			 .args = {{.name = "solver_sub_steps",
					   .type = ArgType::Integer,
					   .description = "Collision passes inside one physics step, 1 to 16."},
					  {.name = "worker_count",
					   .type = ArgType::Integer,
					   .description =
							   "Threads of the solver: 0 picks a count from the hardware, 1 is single-threaded."},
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
					   .description =
							   "Velocity iterations of the solver, 1 to 64: more keep long chains of joints stiff."},
					  {.name = "position_steps",
					   .type = ArgType::Integer,
					   .description = "Position iterations of the solver, 1 to 64, against the drift of the joints."},
					  {.name = "region_radius",
					   .type = ArgType::Number,
					   .description = "Distance in metres beyond which a body goes to a physics region of its own, 0 "
									  "for a single world."},
					  {.name = "gravity_model",
					   .type = ArgType::Text,
					   .description =
							   "`Sum` adds every gravity field; `Patched` keeps the uniform fields and the source "
							   "whose sphere of influence holds the body, as on rails."}},
			 .factory = setPhysicsSettings});
	ioRegistry.add({.name = "scene.set_subspace_rate",
					.description =
							"Set the rate of a subspace (the entities with a `Subspace` component of that id): its "
							"simulation clock runs that many times faster than the scene's; without a rate, forget it.",
					.args = {{.name = "subspace",
							  .type = ArgType::Integer,
							  .required = true,
							  .description = "Subspace, 1 to 1023."},
							 {.name = "rate",
							  .type = ArgType::Number,
							  .description = "Rate, 0 to 64; 1 is the scene's pace."}},
					.factory = setSubspaceRate});
	ioRegistry.add({.name = "scene.set_active_frame",
					.description =
							"Make a `Frame` entity the active reference frame of the scene: the world origin and "
							"the placement of every entity with a world position follow it; without an entity the "
							"universe is the active frame.",
					.args = {{.name = "entity",
							  .type = ArgType::Entity,
							  .required = false,
							  .description = "Entity with a Frame component; empty for the universe."}},
					.factory = setActiveFrame});
	ioRegistry.add(
			{.name = "scene.set_script",
			 .description = "Choose the script the scene owns (`SceneScript`), with its property values; empty removes "
							"it. It runs before the entity scripts and has no entity.",
			 .args = {{.name = "script",
					   .type = ArgType::Text,
					   .description = "YAML map `scriptPath` and `properties` (name, type, value), as the scene file "
									  "writes them; empty for no script.",
					   .defaultValue = std::string{}}},
			 .factory = setSceneScript});
	ioRegistry.add(
			{.name = "hud.extract_canvas",
			 .description =
					 "Write a canvas and its widgets to an `.owlhud` file, remove them from the scene and make the "
					 "scene draw that HUD.",
			 .args = {entitySpec("Root canvas extracted."),
					  {.name = "path",
					   .type = ArgType::Text,
					   .required = true,
					   .description = "`.owlhud` file written.",
					   .projectPath = true},
					  {.name = "asset_path",
					   .type = ArgType::Text,
					   .description =
							   "HUD path recorded in the scene (relative to the asset folder holding the file when "
							   "absent)."}},
			 .factory = extractCanvas});
}

}// namespace owl::nest::commands
