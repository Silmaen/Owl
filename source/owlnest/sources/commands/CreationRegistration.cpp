/**
 * @file CreationRegistration.cpp
 * @author Silmaen
 * @date 15/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "BuiltinCommands.h"

#include "CommandRegistry.h"
#include "CommandSupport.h"
#include "EntityCommands.h"

#include <core/utils/LookupTable.h>
#include <data/geometry/MeshLoader.h>
#include <scene/component/components.h>
#include <sound/AudioEffects.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <filesystem>
#include <format>
#include <numbers>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace owl::nest::commands {

namespace {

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

// A river is five spline points across the +Y pole of the planet, a lake one point at the pole.
auto createPlanetRiver(const shared<scene::Scene>& ioScene, const CommandArgs& iArgs) -> Prepared {
	auto found = entityArg(*ioScene, iArgs, "planet");
	if (!found)
		return unexpected<CommandFailure>{found.error()};
	const scene::Entity planetEntity = *found;
	if (!planetEntity.hasComponent<scene::component::Planet>())
		return fail(CommandError::InvalidArgument, "`planet` has no Planet component");
	const auto& settings = planetEntity.getComponent<scene::component::Planet>().settings;
	const double length = iArgs.get<double>("length").value_or(120.0);
	if (!std::isfinite(length) || length <= 0.0)
		return fail(CommandError::InvalidArgument, "`length` must be positive");
	const bool lake = iArgs.get<bool>("lake").value_or(false);
	auto entity = ioScene->createEntity(iArgs.getText("name", lake ? "Lake" : "River"));
	auto& spline = entity.addComponent<scene::component::Spline>();
	std::vector<math::SplinePoint> points;
	const double radius = settings.radius + static_cast<double>(settings.heightScale);
	for (int index = lake ? 0 : -2; index <= (lake ? 0 : 2); ++index) {
		const double along = length * 0.25 * static_cast<double>(index) / settings.radius;
		const double across =
				0.15 * length * 0.25 * (index % 2 == 0 ? 0.0 : static_cast<double>(index)) / settings.radius;
		const math::vec3d direction = math::vec3d{along, 1.0, across}.normalized() * radius;
		points.push_back({.position = {static_cast<float>(direction.x()), static_cast<float>(direction.y()),
									   static_cast<float>(direction.z())},
						  .tangentIn = {},
						  .tangentOut = {}});
	}
	spline.curve.setPoints(std::move(points));
	auto& river = entity.addComponent<scene::component::PlanetRiver>();
	river.liquid = iArgs.getText("liquid", settings.getSeaLiquid().name);
	if (lake) {
		river.lake = true;
		river.width = static_cast<float>(length * 0.8);
		river.falloff = static_cast<float>(length * 0.2);
		river.shoreNoise = static_cast<float>(length * 0.05);
	}
	ioScene->setParent(entity, planetEntity);
	return PreparedCommand{.command = mkUniq<CreateEntityCommand>(entity), .applied = true, .entity = entity.getUUID()};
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

}// namespace

void registerCreationCommands(CommandRegistry& ioRegistry) {
	ioRegistry.add(
			{.name = "mesh.create",
			 .description = "Create an entity drawing a mesh file (`.gltf`, `.glb`, `.obj`) with a `MeshRenderer`.",
			 .args = {{.name = "path",
					   .type = ArgType::Text,
					   .required = true,
					   .description = "Mesh file.",
					   .projectPath = true},
					  {.name = "asset_path",
					   .type = ArgType::Text,
					   .description =
							   "Path recorded in the component (relative to the asset folder holding the file when "
							   "absent)."},
					  {.name = "name",
					   .type = ArgType::Text,
					   .description = "Tag of the entity (the file name when absent)."},
					  {.name = "translation", .type = ArgType::Vec3, .description = "World position of the entity."},
					  {.name = "parent", .type = ArgType::Entity, .description = "Parent entity (root when absent)."},
					  {.name = "layer",
					   .type = ArgType::Text,
					   .description =
							   "Render-stack layer of the entity, recorded in a `RendererTag` (none when empty)."}},
			 .factory = createMesh});
	ioRegistry.add(
			{.name = "entity.create_light",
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
	ioRegistry.add(
			{.name = "entity.create_reflection_probe",
			 .description = "Create an entity with a `ReflectionProbe` (a 4 m box of influence) above the origin.",
			 .args = {{.name = "name",
					   .type = ArgType::Text,
					   .description = "Tag of the entity (`Reflection Probe` when absent)."},
					  {.name = "translation", .type = ArgType::Vec3, .description = "World position of the entity."},
					  {.name = "parent", .type = ArgType::Entity, .description = "Parent entity (root when absent)."}},
			 .factory = createReflectionProbe});
	ioRegistry.add({.name = "scene.capture_reflection_probes",
					.description =
							"Capture every reflection probe of the scene again, after its geometry or lighting changed "
							"(not an undo entry).",
					.args = {},
					.factory = {},
					.run = captureReflectionProbes,
					.allowedInPlay = true});
	ioRegistry.add(
			{.name = "entity.create_particle_emitter",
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
	ioRegistry.add(
			{.name = "entity.create_planet",
			 .description = "Create an entity with a `Planet` drawn by the first `RendererPlanet` layer of the render "
							"stack (one is added to the project when it has none).",
			 .args = {{.name = "name",
					   .type = ArgType::Text,
					   .description = "Tag of the entity (`Planet` when absent)."},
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
	ioRegistry.add(
			{.name = "entity.create_planet_river",
			 .description = "Create a river of a planet: a child entity whose `Spline` (five points across the +Y pole "
							"of the planet) carves the bed of a `PlanetRiver` filled with the liquid of the sea.",
			 .args = {{.name = "planet",
					   .type = ArgType::Entity,
					   .required = true,
					   .description = "The planet entity."},
					  {.name = "name",
					   .type = ArgType::Text,
					   .description = "Tag of the entity (`River` when absent)."},
					  {.name = "length",
					   .type = ArgType::Number,
					   .description = "Length of the river in metres (120 when absent)."},
					  {.name = "liquid",
					   .type = ArgType::Text,
					   .description = "Liquid of the bed, a liquid of the planet; empty for a dry canyon (the liquid "
									  "of the sea when absent)."},
					  {.name = "lake",
					   .type = ArgType::Bool,
					   .description = "A round lake with a level surface, `length` metres wide, instead of a river."}},
			 .factory = createPlanetRiver});
	ioRegistry.add(
			{.name = "particles.preview",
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
	ioRegistry.add(
			{.name = "entity.create_light2d",
			 .description =
					 "Create an entity with a `Light2D`: an ambient light (dim, the night tint), or a point or spot "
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
	ioRegistry.add(
			{.name = "entity.create_reverb_zone",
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
	ioRegistry.add(
			{.name = "entity.create_adaptive_music",
			 .description =
					 "Create an entity with an `AdaptiveMusic` holding the states calm, danger and combat, no layer.",
			 .args = {{.name = "name",
					   .type = ArgType::Text,
					   .description = "Tag of the entity (`Adaptive Music` when absent)."},
					  {.name = "translation", .type = ArgType::Vec3, .description = "Position of the entity."},
					  {.name = "parent", .type = ArgType::Entity, .description = "Parent entity (root when absent)."}},
			 .factory = createAdaptiveMusic});
}

}// namespace owl::nest::commands
