/**
 * @file SceneLuaEngineFields_test.cpp
 * @author Silmaen
 * @date 27/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "testHelper.h"

#include <core/Log.h>
#include <core/task/Scheduler.h>
#include <scene/Entity.h>
#include <scene/PrefabSerializer.h>
#include <scene/Scene.h>
#include <scene/component/components.h>
#include <script/EntityHandle.h>
#include <script/ScriptInstance.h>

#include <cmath>
#include <cstdint>
#include <filesystem>
#include <format>
#include <fstream>
#include <numbers>
#include <string>
#include <system_error>
#include <tuple>
#include <vector>

using namespace owl;
using namespace owl::scene;

namespace {

class SceneLuaEngineFields : public testing::Test {
protected:
	void SetUp() override {
		core::Log::init(core::Log::Level::Off);
		OWL_REQUIRE_MODULE(SCRIPT);
		m_dir = std::filesystem::temp_directory_path() / "owl_scene_lua_engine_fields_test";
		std::filesystem::remove_all(m_dir);
		std::filesystem::create_directories(m_dir);
		m_scene = mkShared<Scene>();
	}

	void TearDown() override {
		if (m_scene)
			m_scene->onEndRuntime();
		m_scene.reset();
		std::error_code error;
		std::filesystem::remove_all(m_dir, error);
		core::Log::invalidate();
	}

	[[nodiscard]] auto write(const std::string& iName, const std::string& iText) const -> std::string {
		const auto path = m_dir / iName;
		std::ofstream{path} << iText;
		return path.generic_string();
	}

	[[nodiscard]] auto run(const std::string& iBody) const -> shared<script::ScriptInstance> {
		const std::string text = std::format("function on_create()\n{}\nend\n", iBody);
		const std::vector<uint8_t> data(text.begin(), text.end());
		auto instance = mkShared<script::ScriptInstance>();
		instance->setScene(m_scene.get());
		EXPECT_TRUE(instance->createFromBuffer(data, "engine_fields_test", 0));
		instance->onCreate();
		return instance;
	}

	[[nodiscard]] auto luaId(const Entity& iEntity) const -> int64_t {
		return static_cast<int64_t>(script::getEntityHandle(*m_scene, iEntity));
	}

	core::task::Scheduler m_scheduler;
	std::filesystem::path m_dir;
	shared<Scene> m_scene;
};

}// namespace

TEST_F(SceneLuaEngineFields, gravitySourceFieldsAreReadAndWritten) {
	auto body = m_scene->createEntity("Body");
	body.addComponent<component::GravitySource>();
	const auto bare = m_scene->createEntity("Bare");
	const auto instance = run(std::format(R"(
strength = entity.set_field({0}, "GravitySource", "strength", 3.5)
radius = entity.set_field({0}, "GravitySource", "radius", 120)
kind = entity.set_field({0}, "GravitySource", "type", "point")
direction = entity.set_field({0}, "GravitySource", "direction", {{x = 1, y = 0, z = 0}})
range = entity.set_field({0}, "GravitySource", "range", -4)
wrong_type = entity.set_field({0}, "GravitySource", "strength", "strong")
wrong_kind = entity.set_field({0}, "GravitySource", "type", "Square")
unknown = entity.set_field({0}, "GravitySource", "mass", 1)
missing = entity.set_field({1}, "GravitySource", "strength", 1)
read_strength = entity.get_field({0}, "GravitySource", "strength")
read_kind = entity.get_field({0}, "GravitySource", "type")
read_dir_x = entity.get_field({0}, "GravitySource", "direction").x
read_missing = entity.get_field({1}, "GravitySource", "strength") == nil
)",
										  luaId(body), luaId(bare)));
	for (const auto* name: {"strength", "radius", "kind", "direction", "range"})
		EXPECT_TRUE(instance->getPropertyBool(name).value_or(false)) << name;
	for (const auto* name: {"wrong_type", "wrong_kind", "unknown", "missing"})
		EXPECT_FALSE(instance->getPropertyBool(name).value_or(true)) << name;
	EXPECT_NEAR(instance->getPropertyFloat("read_strength").value_or(0.f), 3.5f, 1e-6f);
	EXPECT_EQ(instance->getPropertyString("read_kind").value_or(""), "Point");
	EXPECT_NEAR(instance->getPropertyFloat("read_dir_x").value_or(0.f), 1.f, 1e-6f);
	EXPECT_TRUE(instance->getPropertyBool("read_missing").value_or(false));
	const auto& source = body.getComponent<component::GravitySource>();
	EXPECT_NEAR(source.strength, 3.5f, 1e-6f);
	EXPECT_NEAR(source.radius, 120.f, 1e-6f);
	EXPECT_EQ(source.type, component::GravitySource::Type::Point);
	EXPECT_NEAR(source.direction.x(), 1.f, 1e-6f);
	EXPECT_NEAR(source.range, 0.f, 1e-6f);
}

TEST_F(SceneLuaEngineFields, environmentSunDiscAndStarsAreReadAndWritten) {
	auto sky = m_scene->createEntity("Sky");
	sky.addComponent<component::Environment>();
	const auto instance = run(std::format(R"(
disc = entity.set_field({0}, "Environment", "sunDisc", 0.25)
stars = entity.set_field({0}, "Environment", "stars", 0.5)
ambient = entity.set_field({0}, "Environment", "ambient", {{r = 0, g = 0, b = 1, a = 1}})
negative = entity.set_field({0}, "Environment", "intensity", -3)
wrong_type = entity.set_field({0}, "Environment", "stars", true)
hdri = entity.set_field({0}, "Environment", "hdri", "sky.hdr")
read_disc = entity.get_field({0}, "Environment", "sunDisc")
read_blue = entity.get_field({0}, "Environment", "ambient").b
)",
										  luaId(sky)));
	for (const auto* name: {"disc", "stars", "ambient", "negative", "hdri"})
		EXPECT_TRUE(instance->getPropertyBool(name).value_or(false)) << name;
	EXPECT_FALSE(instance->getPropertyBool("wrong_type").value_or(true));
	EXPECT_NEAR(instance->getPropertyFloat("read_disc").value_or(0.f), 0.25f, 1e-6f);
	EXPECT_NEAR(instance->getPropertyFloat("read_blue").value_or(0.f), 1.f, 1e-6f);
	const auto& environment = sky.getComponent<component::Environment>();
	EXPECT_NEAR(environment.sunDisc, 0.25f, 1e-6f);
	EXPECT_NEAR(environment.stars, 0.5f, 1e-6f);
	EXPECT_NEAR(environment.ambient.z(), 1.f, 1e-6f);
	EXPECT_NEAR(environment.intensity, 0.f, 1e-6f);
}

TEST_F(SceneLuaEngineFields, planetSizeAndColoursChangeWithoutANewHeightMap) {
	auto body = m_scene->createEntity("Planet");
	auto& planet = body.addComponent<component::Planet>();
	const auto before = planet.getSurface();
	ASSERT_TRUE(before);
	const auto instance = run(std::format(R"(
radius = entity.set_field({0}, "Planet", "radius", 2500)
color = entity.set_field({0}, "Planet", "lowColor", {{r = 1, g = 0, b = 0, a = 1}})
atmosphere = entity.set_field({0}, "Planet", "atmosphere", false)
veil = entity.set_field({0}, "Planet", "atmosphereVeilObjects", true)
read_radius = entity.get_field({0}, "Planet", "radius")
read_red = entity.get_field({0}, "Planet", "lowColor").r
read_graph = entity.get_field({0}, "Planet", "graph")
)",
										  luaId(body)));
	EXPECT_TRUE(instance->getPropertyBool("radius").value_or(false));
	EXPECT_TRUE(instance->getPropertyBool("color").value_or(false));
	EXPECT_TRUE(instance->getPropertyBool("atmosphere").value_or(false));
	EXPECT_TRUE(instance->getPropertyBool("veil").value_or(false));
	EXPECT_NEAR(instance->getPropertyFloat("read_radius").value_or(0.f), 2500.f, 1e-3f);
	EXPECT_NEAR(instance->getPropertyFloat("read_red").value_or(0.f), 1.f, 1e-6f);
	EXPECT_EQ(instance->getPropertyString("read_graph").value_or("x"), "");
	EXPECT_FALSE(planet.isSurfaceBuilding());
	EXPECT_NEAR(planet.settings.radius, 2500.0, 1e-3);
	EXPECT_FALSE(planet.settings.atmosphere);
	EXPECT_TRUE(planet.settings.atmosphereVeilObjects);
	const auto& after = planet.getSurface();
	ASSERT_TRUE(after);
	EXPECT_NEAR(after->getSettings().radius, 2500.0, 1e-3);
	EXPECT_EQ(after->getHeights(), before->getHeights());
}

TEST_F(SceneLuaEngineFields, newPlanetSeedBuildsOnTheWorkersKeepingTheOldGround) {
	m_scene->setTaskScheduler(&m_scheduler);
	auto body = m_scene->createEntity("Planet");
	auto& planet = body.addComponent<component::Planet>();
	const auto before = planet.getSurface();
	ASSERT_TRUE(before);
	const auto instance = run(std::format(R"(seeded = entity.set_field({0}, "Planet", "seed", 7)
resolution = entity.set_field({0}, "Planet", "heightResolution", 4)
read_seed = entity.get_field({0}, "Planet", "seed"))",
										  luaId(body)));
	EXPECT_TRUE(instance->getPropertyBool("seeded").value_or(false));
	EXPECT_TRUE(instance->getPropertyBool("resolution").value_or(false));
	EXPECT_EQ(instance->getPropertyInt("read_seed").value_or(0), 7);
	EXPECT_EQ(planet.heightResolution, component::Planet::minHeightResolution);
	// The tasks start at the next frame of the scheduler: the planet keeps its ground until then.
	EXPECT_TRUE(planet.isSurfaceBuilding());
	EXPECT_EQ(planet.getSurface(), before);
	EXPECT_TRUE(planet.hasSurface());
	m_scheduler.waitEmptyQueue();
	EXPECT_FALSE(planet.isSurfaceBuilding());
	const auto& after = planet.getSurface();
	ASSERT_TRUE(after);
	EXPECT_NE(after, before);
	EXPECT_EQ(after->getSeed(), 7u);
	EXPECT_EQ(planet.m_runtime.surfaceKey, planet.getSurfaceKey());
}

TEST_F(SceneLuaEngineFields, spawnedPlanetIsDrawnOnceItsHeightMapIsBuilt) {
	m_scene->setTaskScheduler(&m_scheduler);
	const auto source = mkShared<Scene>();
	const auto system = source->createEntity("System");
	auto world = source->createEntity("World");
	world.addComponent<component::Planet>().settings.radius = 800.0;
	source->setParent(world, system);
	const auto prefab = write("system.owlprefab", PrefabSerializer::serializeToString(system, *source, "System"));
	m_scene->onStartRuntime();
	std::ignore = run(std::format("scene.spawn_prefab('{}')", prefab));
	Entity spawned;
	for (const auto [handle, planet]: m_scene->view<component::Planet>().each())
		spawned = Entity{handle, m_scene.get()};
	ASSERT_TRUE(spawned);
	auto& planet = spawned.getComponent<component::Planet>();
	EXPECT_TRUE(planet.isSurfaceBuilding());
	EXPECT_FALSE(planet.hasSurface());
	// The ground of a planet still building is its sea sphere.
	const auto ground = component::getPlanetGround(spawned, {0.0, 2000.0, 0.0});
	ASSERT_TRUE(ground.has_value());
	EXPECT_NEAR(ground->point.y(), 800.0, 1e-6);
	m_scheduler.waitEmptyQueue();
	EXPECT_FALSE(planet.isSurfaceBuilding());
	EXPECT_TRUE(planet.hasSurface());
	EXPECT_NEAR(planet.getSurface()->getSettings().radius, 800.0, 1e-6);
}

TEST_F(SceneLuaEngineFields, lightFlareAndCameraPostProcessAreReadAndWritten) {
	auto sun = m_scene->createEntity("Sun");
	sun.addComponent<component::Light>();
	auto eye = m_scene->createEntity("Eye");
	eye.addComponent<component::Camera>();
	const auto instance = run(std::format(R"(
flare = entity.set_field({0}, "Light", "flare", 0.25)
negative = entity.set_field({0}, "Light", "intensity", -5)
size = entity.set_field({0}, "Light", "size", {{x = 2, y = 0}})
color = entity.set_field({0}, "Light", "color", {{r = 1, g = 0.5, b = 0, a = 1}})
cascades = entity.set_field({0}, "Light", "cascadeCount", 9)
lens = entity.set_field({1}, "Camera", "lensFlare", true)
lens_intensity = entity.set_field({1}, "Camera", "lensFlareIntensity", 0.1)
vignette = entity.set_field({1}, "Camera", "vignetteColor", {{r = 0, g = 1, b = 0, a = 1}})
wrong_type = entity.set_field({1}, "Camera", "lensFlareIntensity", "bright")
unknown = entity.set_field({1}, "Camera", "lut", "grade.png")
no_camera = entity.set_field({0}, "Camera", "bloom", true)
read_flare = entity.get_field({0}, "Light", "flare")
read_size_y = entity.get_field({0}, "Light", "size").y
read_lens = entity.get_field({1}, "Camera", "lensFlareIntensity")
read_green = entity.get_field({1}, "Camera", "vignetteColor").g
)",
										  luaId(sun), luaId(eye)));
	for (const auto* name: {"flare", "negative", "size", "color", "cascades", "lens", "lens_intensity", "vignette"})
		EXPECT_TRUE(instance->getPropertyBool(name).value_or(false)) << name;
	for (const auto* name: {"wrong_type", "unknown", "no_camera"})
		EXPECT_FALSE(instance->getPropertyBool(name).value_or(true)) << name;
	EXPECT_NEAR(instance->getPropertyFloat("read_flare").value_or(0.f), 0.25f, 1e-6f);
	EXPECT_NEAR(instance->getPropertyFloat("read_size_y").value_or(0.f), component::g_minAreaSize, 1e-6f);
	EXPECT_NEAR(instance->getPropertyFloat("read_lens").value_or(0.f), 0.1f, 1e-6f);
	EXPECT_NEAR(instance->getPropertyFloat("read_green").value_or(0.f), 1.f, 1e-6f);
	const auto& light = sun.getComponent<component::Light>();
	EXPECT_NEAR(light.flare, 0.25f, 1e-6f);
	EXPECT_NEAR(light.intensity, 0.f, 1e-6f);
	EXPECT_NEAR(light.size.x(), 2.f, 1e-6f);
	EXPECT_NEAR(light.color.y(), 0.5f, 1e-6f);
	EXPECT_EQ(light.cascadeCount, 4u);
	const auto& post = eye.getComponent<component::Camera>().camera.getPostProcess();
	EXPECT_TRUE(post.lensFlare);
	EXPECT_NEAR(post.lensFlareIntensity, 0.1f, 1e-6f);
	EXPECT_NEAR(post.vignetteColor.y(), 1.f, 1e-6f);
}

TEST_F(SceneLuaEngineFields, spinAngleAndPeriodAreReadAndWritten) {
	auto body = m_scene->createEntity("Body");
	auto& spin = body.addComponent<component::Spin>();
	spin.m_ticked = true;
	spin.m_angle = 30.0;
	spin.angle = 29.5;
	const auto instance = run(std::format(R"(
read_angle = entity.get_field({0}, "Spin", "angle")
period = entity.set_field({0}, "Spin", "period", 0.25)
angle = entity.set_field({0}, "Spin", "angle", 450)
axis = entity.set_field({0}, "Spin", "axis", {{x = 1, y = 0, z = 0}})
wrong_type = entity.set_field({0}, "Spin", "enabled", 3)
read_period = entity.get_field({0}, "Spin", "period")
)",
										  luaId(body)));
	for (const auto* name: {"period", "angle", "axis"})
		EXPECT_TRUE(instance->getPropertyBool(name).value_or(false)) << name;
	EXPECT_FALSE(instance->getPropertyBool("wrong_type").value_or(true));
	EXPECT_NEAR(instance->getPropertyFloat("read_angle").value_or(0.f), 30.f, 1e-4f);
	EXPECT_NEAR(instance->getPropertyFloat("read_period").value_or(0.f), 1.f, 1e-6f);
	EXPECT_NEAR(spin.period, component::Spin::minPeriod, 1e-9);
	EXPECT_NEAR(spin.angle, 90.0, 1e-9);
	EXPECT_NEAR(spin.m_angle, 90.0, 1e-9);
	EXPECT_NEAR(spin.m_previousAngle, 90.0, 1e-9);
	EXPECT_NEAR(spin.axis.x(), 1.f, 1e-6f);
	const auto rotation = body.getComponent<component::Transform>().transform.rotation();
	const auto expected = spin.getEulerAngles();
	EXPECT_NEAR(rotation.x(), expected.x(), 1e-6f);
	EXPECT_NEAR(rotation.y(), expected.y(), 1e-6f);
	EXPECT_NEAR(rotation.z(), expected.z(), 1e-6f);
}

TEST_F(SceneLuaEngineFields, aVectorGivenAsAListIsWrittenAndAnEmptyOneRefused) {
	auto body = m_scene->createEntity("Body");
	auto& spin = body.addComponent<component::Spin>();
	spin.axis = {0.f, 1.f, 0.f};
	const auto instance = run(std::format(R"(
listed = entity.set_field({0}, "Spin", "axis", {{0, 0, 1}})
empty = entity.set_field({0}, "Spin", "axis", {{}})
unnamed = entity.set_field({0}, "Spin", "axis", {{a = 1}})
)",
										  luaId(body)));
	EXPECT_TRUE(instance->getPropertyBool("listed").value_or(false));
	EXPECT_FALSE(instance->getPropertyBool("empty").value_or(true));
	EXPECT_FALSE(instance->getPropertyBool("unnamed").value_or(true));
	EXPECT_NEAR(spin.axis.x(), 0.f, 1e-6f);
	EXPECT_NEAR(spin.axis.z(), 1.f, 1e-6f);
}

TEST_F(SceneLuaEngineFields, aStampIsAddedToAPlanetFromLua) {
	auto body = m_scene->createEntity("Body");
	auto& planet = body.addComponent<component::Planet>();
	planet.settings.detailAmplitude = 0.f;
	planet.requestSurface(nullptr);
	const auto instance = run(std::format(R"(
pad = scene.planet_stamp({0}, 10, 20, 30)
pit = scene.planet_stamp({0}, 10, 20, 4, "dig", 3, 1)
)",
										  luaId(body)));
	EXPECT_EQ(instance->getPropertyInt("pad").value_or(0), 1);
	EXPECT_EQ(instance->getPropertyInt("pit").value_or(0), 2);
	const auto& stamps = body.getComponent<component::Planet>().settings.stamps;
	ASSERT_EQ(stamps.size(), 2u);
	EXPECT_EQ(stamps[1].kind, renderer::PlanetStampKind::Dig);
	EXPECT_FLOAT_EQ(stamps[1].height, 3.f);
	EXPECT_NEAR(stamps[0].direction.y(), std::sin(10.0 * std::numbers::pi / 180.0), 1e-5);
	EXPECT_FLOAT_EQ(stamps[0].falloff, 15.f);
}

TEST_F(SceneLuaEngineFields, boundFieldsReadAndWriteLikeTheLookupDoes) {
	auto body = m_scene->createEntity("Body");
	body.addComponent<component::GravitySource>().strength = 2.f;
	body.addComponent<component::ParticleEmitter>().playOnStart = true;
	const auto instance = run(std::format(R"(
strength = entity.bind_field({0}, "GravitySource", "strength")
radius = entity.bind_field({0}, "GravitySource", "radius")
play = entity.bind_field({0}, "ParticleEmitter", "playOnStart")
read_strength = entity.read_bound(strength)
plain_strength = entity.get_field({0}, "GravitySource", "strength")
written = entity.write_bound(strength, 3.5)
radius_set = entity.write_bound(radius, 120)
wrong_type = entity.write_bound(radius, "far")
play_set = entity.write_bound(play, false)
read_play = entity.read_bound(play)
plain_play = entity.get_field({0}, "ParticleEmitter", "playOnStart")
refused_entity = entity.bind_field(0, "GravitySource", "strength") == nil
refused_component = entity.bind_field({0}, "Nope", "strength") == nil
refused_field = entity.bind_field({0}, "GravitySource", "mass") == nil
refused_path = entity.bind_field({0}, "ParticleEmitter", "playOnStart.x") == nil
nil_read = entity.read_bound(nil) == nil
nil_write = entity.write_bound(nil, 1)
)",
										  luaId(body)));
	EXPECT_NEAR(instance->getPropertyFloat("read_strength").value_or(0.f), 2.f, 1e-6f);
	EXPECT_NEAR(instance->getPropertyFloat("plain_strength").value_or(0.f), 2.f, 1e-6f);
	EXPECT_TRUE(instance->getPropertyBool("written").value_or(false));
	EXPECT_TRUE(instance->getPropertyBool("radius_set").value_or(false));
	EXPECT_FALSE(instance->getPropertyBool("wrong_type").value_or(true));
	EXPECT_TRUE(instance->getPropertyBool("play_set").value_or(false));
	EXPECT_FALSE(instance->getPropertyBool("read_play").value_or(true));
	EXPECT_EQ(instance->getPropertyBool("read_play"), instance->getPropertyBool("plain_play"));
	for (const auto* name: {"refused_entity", "refused_component", "refused_field", "refused_path", "nil_read"})
		EXPECT_TRUE(instance->getPropertyBool(name).value_or(false)) << name;
	EXPECT_FALSE(instance->getPropertyBool("nil_write").value_or(true));
	const auto& source = body.getComponent<component::GravitySource>();
	EXPECT_NEAR(source.strength, 3.5f, 1e-6f);
	EXPECT_NEAR(source.radius, 120.f, 1e-6f);
	EXPECT_FALSE(body.getComponent<component::ParticleEmitter>().playOnStart);
}

TEST_F(SceneLuaEngineFields, aBoundFieldResolvesToNothingOnceItsEntityComponentOrSceneIsGone) {
	auto body = m_scene->createEntity("Body");
	body.addComponent<component::GravitySource>().strength = 2.f;
	const auto strengthOf = [&body]() -> float { return body.getComponent<component::GravitySource>().strength; };
	const std::string text = std::format(R"(
handle = nil
function on_create()
  handle = entity.bind_field({0}, "GravitySource", "strength")
end
function on_update(dt)
  read = entity.read_bound(handle)
  wrote = entity.write_bound(handle, 9)
  read_nil = read == nil
end
)",
										 luaId(body));
	const std::vector<uint8_t> data(text.begin(), text.end());
	const auto instance = mkShared<script::ScriptInstance>();
	instance->setScene(m_scene.get());
	ASSERT_TRUE(instance->createFromBuffer(data, "bound_fields_lifetime_test", 0));
	instance->onCreate();

	instance->onUpdate(0.f);
	EXPECT_NEAR(instance->getPropertyFloat("read").value_or(0.f), 2.f, 1e-6f);
	EXPECT_TRUE(instance->getPropertyBool("wrote").value_or(false));
	EXPECT_NEAR(strengthOf(), 9.f, 1e-6f);

	body.removeComponent<component::GravitySource>();
	instance->onUpdate(0.f);
	EXPECT_TRUE(instance->getPropertyBool("read_nil").value_or(false));
	EXPECT_FALSE(instance->getPropertyBool("wrote").value_or(true));

	// The component comes back, and the crowd of components after it moves the storage in memory.
	body.addComponent<component::GravitySource>().strength = 5.f;
	for (int index = 0; index < 300; ++index) m_scene->createEntity("Filler").addComponent<component::GravitySource>();
	instance->onUpdate(0.f);
	EXPECT_NEAR(instance->getPropertyFloat("read").value_or(0.f), 5.f, 1e-6f);
	EXPECT_NEAR(strengthOf(), 9.f, 1e-6f);

	m_scene->destroyEntity(body);
	instance->onUpdate(0.f);
	EXPECT_TRUE(instance->getPropertyBool("read_nil").value_or(false));
	EXPECT_FALSE(instance->getPropertyBool("wrote").value_or(true));

	// A new entity may take the slot of the destroyed one: the handle still names nothing, the new entity is kept.
	auto fresh = m_scene->createEntity("Fresh");
	fresh.addComponent<component::GravitySource>().strength = 42.f;
	instance->onUpdate(0.f);
	EXPECT_TRUE(instance->getPropertyBool("read_nil").value_or(false));
	EXPECT_FALSE(instance->getPropertyBool("wrote").value_or(true));
	EXPECT_NEAR(fresh.getComponent<component::GravitySource>().strength, 42.f, 1e-6f);

	instance->setScene(nullptr);
	instance->onUpdate(0.f);
	EXPECT_TRUE(instance->getPropertyBool("read_nil").value_or(false));
	EXPECT_FALSE(instance->getPropertyBool("wrote").value_or(true));

	// Binding the scene again starts a new generation: a handle of the previous one still resolves to nothing.
	instance->setScene(m_scene.get());
	instance->onUpdate(0.f);
	EXPECT_TRUE(instance->getPropertyBool("read_nil").value_or(false));
	EXPECT_FALSE(instance->getPropertyBool("wrote").value_or(true));
	instance->onDestroy();
}
