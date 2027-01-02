/**
 * @file LuaBindings_test.cpp
 * @author Silmaen
 * @date 09/04/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "testHelper.h"

#include <app/EngineContext.h>
#include <core/Core.h>
#include <core/Log.h>
#include <physics/PhysicCommand.h>
#include <scene/Entity.h>
#include <scene/GameState.h>
#include <scene/Scene.h>
#include <scene/SceneSerializer.h>
#include <scene/ScreenTransition.h>
#include <scene/SettingsManager.h>
#include <scene/UiInputSystem.h>
#include <scene/component/Transform.h>
#include <scene/component/components.h>
#include <scene/ui/HudPopup.h>
#include <script/EntityHandle.h>
#include <script/ScriptEngine.h>
#include <script/ScriptInstance.h>
#include <sound/SoundSystem.h>
#include <sound/null/SoundAPI.h>

#include <cstdint>
#include <filesystem>
#include <format>
#include <numbers>
#include <optional>
#include <string>
#include <tuple>
#include <variant>
#include <vector>

using namespace owl;
using namespace owl::script;

TEST(LuaBindings, transformGetSetPosition) {
	core::Log::init(core::Log::Level::Off);
	const auto scn = mkShared<scene::Scene>();
	const auto entity = scn->createEntity("TestEntity");
	auto& [transform] = entity.getComponent<scene::component::Transform>();
	transform.translation() = {1.0f, 2.0f, 3.0f};


	const auto uuid = static_cast<uint64_t>(entity.getUUID());
	// Use entity_id global (set by ScriptInstance::create*) to avoid uint64 literal precision issues.
	const std::string script = "px = 0\npy = 0\npz = 0\n"
							   "function on_create()\n"
							   "  px, py, pz = transform.get_position(entity_id)\n"
							   "  transform.set_position(entity_id, 10.0, 20.0, 30.0)\n"
							   "end\n";
	const std::vector<uint8_t> data(script.begin(), script.end());

	const ScriptInstance inst;
	inst.setScene(scn.get());
	ASSERT_TRUE(inst.createFromBuffer(data, "transform_test", uuid));
	inst.onCreate();

	// Verify Lua read the original position.
	EXPECT_NEAR(inst.getPropertyFloat("px").value_or(0), 1.0f, 0.01f);
	EXPECT_NEAR(inst.getPropertyFloat("py").value_or(0), 2.0f, 0.01f);
	EXPECT_NEAR(inst.getPropertyFloat("pz").value_or(0), 3.0f, 0.01f);

	// Verify Lua wrote back to the component.
	EXPECT_NEAR(transform.translation().x(), 10.0f, 0.01f);
	EXPECT_NEAR(transform.translation().y(), 20.0f, 0.01f);
	EXPECT_NEAR(transform.translation().z(), 30.0f, 0.01f);

	core::Log::invalidate();
}

TEST(LuaBindings, sceneFindEntity) {
	core::Log::init(core::Log::Level::Off);
	auto scn = mkShared<scene::Scene>();
	auto entity = scn->createEntity("MyTarget");
	const auto expectedHandle = getEntityHandle(*scn, entity);


	const std::string script = "found_id = 0\n"
							   "function on_create()\n"
							   "  found_id = scene.find_entity('MyTarget')\n"
							   "end\n";
	const std::vector<uint8_t> data(script.begin(), script.end());

	const ScriptInstance inst;
	inst.setScene(scn.get());
	ASSERT_TRUE(inst.createFromBuffer(data, "find_test", 1));
	inst.onCreate();

	const auto foundId = inst.getPropertyInt("found_id");
	ASSERT_TRUE(foundId.has_value());
	EXPECT_EQ(static_cast<uint64_t>(foundId.value()), expectedHandle);

	core::Log::invalidate();
}

TEST(LuaBindings, sceneFindEntities) {
	core::Log::init(core::Log::Level::Off);
	auto scn = mkShared<scene::Scene>();
	scn->createEntity("Tree");
	scn->createEntity("Tree");
	scn->createEntity("Rock");

	const std::string script = "tree_count = 0\n"
							   "none_count = -1\n"
							   "function on_create()\n"
							   "  tree_count = #scene.find_entities('Tree')\n"
							   "  none_count = #scene.find_entities('Nothing')\n"
							   "end\n";
	const std::vector<uint8_t> data(script.begin(), script.end());

	const ScriptInstance inst;
	inst.setScene(scn.get());
	ASSERT_TRUE(inst.createFromBuffer(data, "find_all_test", 1));
	inst.onCreate();

	EXPECT_EQ(inst.getPropertyInt("tree_count").value_or(-1), 2);
	EXPECT_EQ(inst.getPropertyInt("none_count").value_or(-1), 0);

	core::Log::invalidate();
}

TEST(LuaBindings, sceneFindEntityNotFound) {
	core::Log::init(core::Log::Level::Off);
	auto scn = mkShared<scene::Scene>();

	const std::string script = "found_id = -1\n"
							   "function on_create()\n"
							   "  found_id = scene.find_entity('NonExistent')\n"
							   "end\n";
	const std::vector<uint8_t> data(script.begin(), script.end());

	const ScriptInstance inst;
	inst.setScene(scn.get());
	ASSERT_TRUE(inst.createFromBuffer(data, "notfound_test", 1));
	inst.onCreate();

	const auto foundId = inst.getPropertyInt("found_id");
	ASSERT_TRUE(foundId.has_value());
	EXPECT_EQ(foundId.value(), 0);

	core::Log::invalidate();
}

TEST(LuaBindings, entityHasComponent) {
	core::Log::init(core::Log::Level::Off);
	auto scn = mkShared<scene::Scene>();
	auto entity = scn->createEntity("CompTest");
	// Entity has Transform by default, no PhysicBody.


	const auto uuid = static_cast<uint64_t>(entity.getUUID());
	const std::string script = "has_transform = false\n"
							   "has_physic = false\n"
							   "function on_create()\n"
							   "  has_transform = entity.has_component(entity_id, 'Transform')\n"
							   "  has_physic = entity.has_component(entity_id, 'PhysicBody')\n"
							   "end\n";
	const std::vector<uint8_t> data(script.begin(), script.end());

	const ScriptInstance inst;
	inst.setScene(scn.get());
	ASSERT_TRUE(inst.createFromBuffer(data, "comp_test", uuid));
	inst.onCreate();

	EXPECT_TRUE(inst.getPropertyBool("has_transform").value_or(false));
	EXPECT_FALSE(inst.getPropertyBool("has_physic").value_or(true));

	core::Log::invalidate();
}

TEST(LuaBindings, entityGetName) {
	core::Log::init(core::Log::Level::Off);
	auto scn = mkShared<scene::Scene>();
	auto entity = scn->createEntity("NamedEntity");


	const auto uuid = static_cast<uint64_t>(entity.getUUID());
	const std::string script = "ent_name = ''\n"
							   "function on_create()\n"
							   "  ent_name = entity.get_name(entity_id)\n"
							   "end\n";
	const std::vector<uint8_t> data(script.begin(), script.end());

	const ScriptInstance inst;
	inst.setScene(scn.get());
	ASSERT_TRUE(inst.createFromBuffer(data, "name_test", uuid));
	inst.onCreate();

	EXPECT_EQ(inst.getPropertyString("ent_name").value_or(""), "NamedEntity");

	core::Log::invalidate();
}

TEST(LuaBindings, entityGetLink) {
	core::Log::init(core::Log::Level::Off);
	auto scn = mkShared<scene::Scene>();
	const auto target = scn->createEntity("Gate");
	auto lever = scn->createEntity("Lever");
	lever.addComponent<scene::component::EntityLink>().linkedEntityName = "Gate";
	const auto loose = scn->createEntity("Loose");

	const std::string script = "linked = -1\n"
							   "function on_create()\n"
							   "  linked = entity.get_link(entity_id)\n"
							   "end\n";
	const std::vector<uint8_t> data(script.begin(), script.end());

	const ScriptInstance linked;
	linked.setScene(scn.get());
	ASSERT_TRUE(linked.createFromBuffer(data, "link_test", static_cast<uint64_t>(lever.getUUID())));
	linked.onCreate();
	const ScriptInstance unlinked;
	unlinked.setScene(scn.get());
	ASSERT_TRUE(unlinked.createFromBuffer(data, "no_link_test", static_cast<uint64_t>(loose.getUUID())));
	unlinked.onCreate();

	EXPECT_EQ(linked.getPropertyInt("linked").value_or(-1), static_cast<int64_t>(getEntityHandle(*scn, target)));
	EXPECT_EQ(unlinked.getPropertyInt("linked").value_or(-1), 0);
	core::Log::invalidate();
}

TEST(LuaBindings, entityTintOfSprites) {
	core::Log::init(core::Log::Level::Off);
	auto scn = mkShared<scene::Scene>();
	auto animated = scn->createEntity("Animated");
	animated.addComponent<scene::component::AnimatedSpriteRenderer>();
	auto plain = scn->createEntity("Plain");
	plain.addComponent<scene::component::SpriteRenderer>();
	auto bare = scn->createEntity("Bare");

	const std::string script = std::format("function on_create()\n"
										   "start_r, start_g, start_b, start_a = entity.get_tint({0})\n"
										   "set_animated = entity.set_tint({0}, 1, 0.5, 0.25, 0.75)\n"
										   "r, g, b, a = entity.get_tint({0})\n"
										   "set_plain = entity.set_tint({1}, 0.1, 0.2, 0.3)\n"
										   "pr, pg, pb, pa = entity.get_tint({1})\n"
										   "set_bare = entity.set_tint({2}, 1, 1, 1)\n"
										   "bare_has = entity.get_tint({2}) ~= nil\n"
										   "missing = entity.set_tint(12345, 1, 1, 1)\n"
										   "end\n",
										   static_cast<int64_t>(getEntityHandle(*scn, animated)),
										   static_cast<int64_t>(getEntityHandle(*scn, plain)),
										   static_cast<int64_t>(getEntityHandle(*scn, bare)));
	const std::vector<uint8_t> data(script.begin(), script.end());
	const ScriptInstance inst;
	inst.setScene(scn.get());
	ASSERT_TRUE(inst.createFromBuffer(data, "tint_test", static_cast<uint64_t>(bare.getUUID())));
	inst.onCreate();

	EXPECT_FLOAT_EQ(inst.getPropertyFloat("start_r").value_or(-1.f), 1.f);
	EXPECT_FLOAT_EQ(inst.getPropertyFloat("start_a").value_or(-1.f), 1.f);
	EXPECT_TRUE(inst.getPropertyBool("set_animated").value_or(false));
	EXPECT_FLOAT_EQ(inst.getPropertyFloat("g").value_or(-1.f), 0.5f);
	EXPECT_FLOAT_EQ(inst.getPropertyFloat("b").value_or(-1.f), 0.25f);
	EXPECT_FLOAT_EQ(inst.getPropertyFloat("a").value_or(-1.f), 0.75f);
	EXPECT_FLOAT_EQ(animated.getComponent<scene::component::AnimatedSpriteRenderer>().color.z(), 0.25f);
	EXPECT_TRUE(inst.getPropertyBool("set_plain").value_or(false));
	EXPECT_FLOAT_EQ(inst.getPropertyFloat("pb").value_or(-1.f), 0.3f);
	EXPECT_FLOAT_EQ(inst.getPropertyFloat("pa").value_or(-1.f), 1.f) << "the alpha defaults to opaque";
	EXPECT_FLOAT_EQ(plain.getComponent<scene::component::SpriteRenderer>().color.y(), 0.2f);
	EXPECT_FALSE(inst.getPropertyBool("set_bare").value_or(true));
	EXPECT_FALSE(inst.getPropertyBool("bare_has").value_or(true));
	EXPECT_FALSE(inst.getPropertyBool("missing").value_or(true));

	core::Log::invalidate();
}

TEST(LuaBindings, entityMeshRenderer) {
	core::Log::init(core::Log::Level::Off);
	auto scn = mkShared<scene::Scene>();
	auto crate = scn->createEntity("Crate");
	crate.addComponent<scene::component::MeshRenderer>().setMeshPath("meshes/crate.glb");
	auto bare = scn->createEntity("Bare");

	const std::string script = std::format("function on_create()\n"
										   "has = entity.has_component({0}, 'MeshRenderer')\n"
										   "bare_has = entity.has_component({1}, 'MeshRenderer')\n"
										   "path = entity.get_mesh({0})\n"
										   "swapped = entity.set_mesh({0}, 'meshes/barrel.gltf')\n"
										   "bare_swapped = entity.set_mesh({1}, 'meshes/barrel.gltf')\n"
										   "bare_path = entity.get_mesh({1}) ~= nil\n"
										   "tinted = entity.set_tint({0}, 1, 0, 0, 0.5)\n"
										   "r, g, b, a = entity.get_tint({0})\n"
										   "end\n",
										   static_cast<int64_t>(getEntityHandle(*scn, crate)),
										   static_cast<int64_t>(getEntityHandle(*scn, bare)));
	const std::vector<uint8_t> data(script.begin(), script.end());
	const ScriptInstance inst;
	inst.setScene(scn.get());
	ASSERT_TRUE(inst.createFromBuffer(data, "mesh_test", static_cast<uint64_t>(bare.getUUID())));
	inst.onCreate();

	EXPECT_TRUE(inst.getPropertyBool("has").value_or(false));
	EXPECT_FALSE(inst.getPropertyBool("bare_has").value_or(true));
	EXPECT_EQ(inst.getPropertyString("path").value_or(""), "meshes/crate.glb");
	EXPECT_TRUE(inst.getPropertyBool("swapped").value_or(false));
	EXPECT_EQ(crate.getComponent<scene::component::MeshRenderer>().meshPath.generic_string(), "meshes/barrel.gltf");
	EXPECT_FALSE(inst.getPropertyBool("bare_swapped").value_or(true));
	EXPECT_FALSE(inst.getPropertyBool("bare_path").value_or(true));
	EXPECT_TRUE(inst.getPropertyBool("tinted").value_or(false));
	EXPECT_FLOAT_EQ(inst.getPropertyFloat("a").value_or(-1.f), 0.5f);
	EXPECT_FLOAT_EQ(crate.getComponent<scene::component::MeshRenderer>().color.g(), 0.f);

	core::Log::invalidate();
}

TEST(LuaBindings, entityMaterial) {
	core::Log::init(core::Log::Level::Off);
	auto scn = mkShared<scene::Scene>();
	auto crate = scn->createEntity("Crate");
	auto& meshRenderer = crate.addComponent<scene::component::MeshRenderer>();
	meshRenderer.materials.resize(2);
	meshRenderer.materials[1].resolved = mkShared<const renderer::Material>();
	auto bare = scn->createEntity("Bare");

	const std::string script = std::format("function on_create()\n"
										   "set_one = entity.set_material({0}, 1, 'materials/gold.owlmat')\n"
										   "one = entity.get_material({0}, 1)\n"
										   "zero = entity.get_material({0}, 0)\n"
										   "set_all = entity.set_material({0}, -1, 'materials/wood.owlmat')\n"
										   "last = entity.get_material({0}, 1)\n"
										   "cleared = entity.set_material({0}, 0, '')\n"
										   "bad_slot = entity.set_material({0}, -2, 'x.owlmat')\n"
										   "bare_set = entity.set_material({1}, 0, 'x.owlmat')\n"
										   "bare_get = entity.get_material({1}, 0) ~= nil\n"
										   "end\n",
										   static_cast<int64_t>(getEntityHandle(*scn, crate)),
										   static_cast<int64_t>(getEntityHandle(*scn, bare)));
	const std::vector<uint8_t> data(script.begin(), script.end());
	const ScriptInstance inst;
	inst.setScene(scn.get());
	ASSERT_TRUE(inst.createFromBuffer(data, "material_test", static_cast<uint64_t>(bare.getUUID())));
	inst.onCreate();

	EXPECT_TRUE(inst.getPropertyBool("set_one").value_or(false));
	EXPECT_EQ(inst.getPropertyString("one").value_or("?"), "materials/gold.owlmat");
	EXPECT_EQ(inst.getPropertyString("zero").value_or("?"), "");
	EXPECT_TRUE(inst.getPropertyBool("set_all").value_or(false));
	EXPECT_EQ(inst.getPropertyString("last").value_or("?"), "materials/wood.owlmat");
	EXPECT_TRUE(inst.getPropertyBool("cleared").value_or(false));
	EXPECT_TRUE(meshRenderer.materials[0].material.empty());
	EXPECT_EQ(meshRenderer.materials[1].material.generic_string(), "materials/wood.owlmat");
	EXPECT_EQ(meshRenderer.materials[1].resolved, nullptr);
	EXPECT_FALSE(inst.getPropertyBool("bad_slot").value_or(true));
	EXPECT_FALSE(inst.getPropertyBool("bare_set").value_or(true));
	EXPECT_FALSE(inst.getPropertyBool("bare_get").value_or(true));

	core::Log::invalidate();
}

TEST(LuaBindings, entityLight) {
	core::Log::init(core::Log::Level::Off);
	auto scn = mkShared<scene::Scene>();
	auto lamp = scn->createEntity("Lamp");
	lamp.addComponent<scene::component::Light>();
	auto bare = scn->createEntity("Bare");

	const std::string script = std::format("function on_create()\n"
										   "has = entity.has_component({0}, 'Light')\n"
										   "bare_has = entity.has_component({1}, 'Light')\n"
										   "set_color = entity.set_light_color({0}, 1, 0.5, 0.25)\n"
										   "r, g, b = entity.get_light_color({0})\n"
										   "set_intensity = entity.set_light_intensity({0}, 4.5)\n"
										   "intensity = entity.get_light_intensity({0})\n"
										   "set_range = entity.set_light_range({0}, 25)\n"
										   "set_off = entity.set_light_enabled({0}, false)\n"
										   "enabled = entity.is_light_enabled({0})\n"
										   "bare_enabled = entity.set_light_enabled({1}, true)\n"
										   "bare_color = entity.set_light_color({1}, 1, 1, 1)\n"
										   "bare_intensity = entity.set_light_intensity({1}, 1)\n"
										   "bare_range = entity.set_light_range({1}, 1)\n"
										   "bare_get = entity.get_light_intensity({1}) ~= nil\n"
										   "end\n",
										   static_cast<int64_t>(getEntityHandle(*scn, lamp)),
										   static_cast<int64_t>(getEntityHandle(*scn, bare)));
	const std::vector<uint8_t> data(script.begin(), script.end());
	const ScriptInstance inst;
	inst.setScene(scn.get());
	ASSERT_TRUE(inst.createFromBuffer(data, "light_test", static_cast<uint64_t>(bare.getUUID())));
	inst.onCreate();

	EXPECT_TRUE(inst.getPropertyBool("has").value_or(false));
	EXPECT_FALSE(inst.getPropertyBool("bare_has").value_or(true));
	EXPECT_TRUE(inst.getPropertyBool("set_color").value_or(false));
	EXPECT_FLOAT_EQ(inst.getPropertyFloat("r").value_or(-1.f), 1.f);
	EXPECT_FLOAT_EQ(inst.getPropertyFloat("g").value_or(-1.f), 0.5f);
	EXPECT_FLOAT_EQ(inst.getPropertyFloat("b").value_or(-1.f), 0.25f);
	EXPECT_TRUE(inst.getPropertyBool("set_intensity").value_or(false));
	EXPECT_FLOAT_EQ(inst.getPropertyFloat("intensity").value_or(-1.f), 4.5f);
	EXPECT_TRUE(inst.getPropertyBool("set_range").value_or(false));
	const auto& light = lamp.getComponent<scene::component::Light>();
	EXPECT_FLOAT_EQ(light.color.y(), 0.5f);
	EXPECT_FLOAT_EQ(light.intensity, 4.5f);
	EXPECT_FLOAT_EQ(light.range, 25.f);
	EXPECT_TRUE(inst.getPropertyBool("set_off").value_or(false));
	EXPECT_FALSE(inst.getPropertyBool("enabled").value_or(true));
	EXPECT_FALSE(light.enabled);
	EXPECT_FALSE(inst.getPropertyBool("bare_enabled").value_or(true));
	EXPECT_FALSE(inst.getPropertyBool("bare_color").value_or(true));
	EXPECT_FALSE(inst.getPropertyBool("bare_intensity").value_or(true));
	EXPECT_FALSE(inst.getPropertyBool("bare_range").value_or(true));
	EXPECT_FALSE(inst.getPropertyBool("bare_get").value_or(true));

	core::Log::invalidate();
}

TEST(LuaBindings, entityParticles) {
	core::Log::init(core::Log::Level::Off);
	app::EngineContext context;
	auto scn = mkShared<scene::Scene>();
	scn->setEngineContext(&context);
	auto fire = scn->createEntity("Fire");
	fire.addComponent<scene::component::ParticleEmitter>().playOnStart = false;
	fire.addComponent<scene::component::Trail>();
	auto bare = scn->createEntity("Bare");

	const std::string script = std::format("function on_create()\n"
										   "idle = entity.particles_is_emitting({0})\n"
										   "played = entity.particles_play({0})\n"
										   "emitting = entity.particles_is_emitting({0})\n"
										   "burst = entity.particles_emit({0}, 12)\n"
										   "stopped = entity.particles_stop({0})\n"
										   "after_stop = entity.particles_is_emitting({0})\n"
										   "restarted = entity.particles_restart({0})\n"
										   "paused = entity.particles_pause({0})\n"
										   "trail_off = entity.set_trail_enabled({0}, false)\n"
										   "bare_play = entity.particles_play({1})\n"
										   "bare_emit = entity.particles_emit({1}, 3)\n"
										   "bare_emitting = entity.particles_is_emitting({1}) ~= nil\n"
										   "end\n",
										   static_cast<int64_t>(getEntityHandle(*scn, fire)),
										   static_cast<int64_t>(getEntityHandle(*scn, bare)));
	const std::vector<uint8_t> data(script.begin(), script.end());
	const ScriptInstance inst;
	inst.setScene(scn.get());
	ASSERT_TRUE(inst.createFromBuffer(data, "particles_test", static_cast<uint64_t>(bare.getUUID())));
	inst.onCreate();

	EXPECT_FALSE(inst.getPropertyBool("idle").value_or(true));
	EXPECT_TRUE(inst.getPropertyBool("played").value_or(false));
	EXPECT_TRUE(inst.getPropertyBool("emitting").value_or(false));
	EXPECT_TRUE(inst.getPropertyBool("burst").value_or(false));
	EXPECT_TRUE(inst.getPropertyBool("stopped").value_or(false));
	EXPECT_FALSE(inst.getPropertyBool("after_stop").value_or(true));
	EXPECT_TRUE(inst.getPropertyBool("restarted").value_or(false));
	EXPECT_TRUE(inst.getPropertyBool("paused").value_or(false));
	EXPECT_TRUE(inst.getPropertyBool("trail_off").value_or(false));
	EXPECT_FALSE(inst.getPropertyBool("bare_play").value_or(true));
	EXPECT_FALSE(inst.getPropertyBool("bare_emit").value_or(true));
	EXPECT_FALSE(inst.getPropertyBool("bare_emitting").value_or(true));
	const auto& system = fire.getComponent<scene::component::ParticleEmitter>().m_slot.system;
	ASSERT_NE(system, nullptr);
	EXPECT_FALSE(system->isPlaying());
	EXPECT_TRUE(system->isEmitting());
	EXPECT_FALSE(fire.getComponent<scene::component::Trail>().enabled);

	core::Log::invalidate();
}

// A field set while the emitter runs keeps its particles, a refused value too.
TEST(LuaBindings, entityFieldKeepsTheParticlesInFlight) {
	core::Log::init(core::Log::Level::Off);
	app::EngineContext context;
	auto scn = mkShared<scene::Scene>();
	scn->setEngineContext(&context);
	auto smoke = scn->createEntity("Smoke");
	smoke.addComponent<scene::component::ParticleEmitter>();
	const std::string script = "function on_create() played = entity.particles_play(entity_id) end\n"
							   "function on_update()\n"
							   "  set = entity.set_field(entity_id, 'ParticleEmitter', 'velocity', {3, 0, 1})\n"
							   "  refused = entity.set_field(entity_id, 'ParticleEmitter', 'rate', 'fast') == false\n"
							   "end\n";
	const std::vector<uint8_t> data(script.begin(), script.end());
	const ScriptInstance inst;
	inst.setScene(scn.get());
	ASSERT_TRUE(inst.createFromBuffer(data, "particles_kept_test", static_cast<uint64_t>(smoke.getUUID())));
	inst.onCreate();
	const auto system = smoke.getComponent<scene::component::ParticleEmitter>().m_slot.system;
	ASSERT_NE(system, nullptr);
	inst.onUpdate(0.016f);
	EXPECT_TRUE(inst.getPropertyBool("set").value_or(false));
	EXPECT_TRUE(inst.getPropertyBool("refused").value_or(false));
	const auto& emitter = smoke.getComponent<scene::component::ParticleEmitter>();
	EXPECT_EQ(emitter.m_slot.system, system);
	EXPECT_FLOAT_EQ(emitter.settings.velocity.x(), 3.f);
	core::Log::invalidate();
}

TEST(LuaBindings, entityTintReachesAParticleEmitter) {
	core::Log::init(core::Log::Level::Off);
	auto scn = mkShared<scene::Scene>();
	auto burst = scn->createEntity("Burst");
	burst.addComponent<scene::component::ParticleEmitter>();

	const std::string script = std::format("function on_create()\n"
										   "tinted = entity.set_tint({0}, 0.9, 0.3, 0.1)\n"
										   "r, g, b, a = entity.get_tint({0})\n"
										   "end\n",
										   static_cast<int64_t>(getEntityHandle(*scn, burst)));
	const std::vector<uint8_t> data(script.begin(), script.end());
	const ScriptInstance inst;
	inst.setScene(scn.get());
	ASSERT_TRUE(inst.createFromBuffer(data, "particle_tint_test", static_cast<uint64_t>(burst.getUUID())));
	inst.onCreate();

	EXPECT_TRUE(inst.getPropertyBool("tinted").value_or(false));
	EXPECT_NEAR(inst.getPropertyFloat("r").value_or(0.f), 0.9f, 1e-5f);
	EXPECT_NEAR(inst.getPropertyFloat("b").value_or(0.f), 0.1f, 1e-5f);
	EXPECT_NEAR(inst.getPropertyFloat("a").value_or(0.f), 1.f, 1e-5f);
	const auto& color = burst.getComponent<scene::component::ParticleEmitter>().settings.color;
	EXPECT_NEAR(color.x(), 0.9f, 1e-5f);
	EXPECT_NEAR(color.y(), 0.3f, 1e-5f);

	core::Log::invalidate();
}

TEST(LuaBindings, entityLight2DSharesTheLightBindings) {
	core::Log::init(core::Log::Level::Off);
	auto scn = mkShared<scene::Scene>();
	auto torch = scn->createEntity("Torch");
	torch.addComponent<scene::component::Light2D>();

	const std::string script = std::format("function on_create()\n"
										   "has = entity.has_component({0}, 'Light2D')\n"
										   "set_color = entity.set_light_color({0}, 1, 0.5, 0.25)\n"
										   "set_intensity = entity.set_light_intensity({0}, 2)\n"
										   "set_range = entity.set_light_range({0}, 7)\n"
										   "set_off = entity.set_light_enabled({0}, false)\n"
										   "intensity = entity.get_light_intensity({0})\n"
										   "end\n",
										   static_cast<int64_t>(getEntityHandle(*scn, torch)));
	const std::vector<uint8_t> data(script.begin(), script.end());
	const ScriptInstance inst;
	inst.setScene(scn.get());
	ASSERT_TRUE(inst.createFromBuffer(data, "light2d_test", static_cast<uint64_t>(torch.getUUID())));
	inst.onCreate();

	EXPECT_TRUE(inst.getPropertyBool("has").value_or(false));
	EXPECT_TRUE(inst.getPropertyBool("set_color").value_or(false));
	EXPECT_TRUE(inst.getPropertyBool("set_intensity").value_or(false));
	EXPECT_TRUE(inst.getPropertyBool("set_range").value_or(false));
	EXPECT_TRUE(inst.getPropertyBool("set_off").value_or(false));
	EXPECT_FLOAT_EQ(inst.getPropertyFloat("intensity").value_or(-1.f), 2.f);
	const auto& light = torch.getComponent<scene::component::Light2D>();
	EXPECT_FLOAT_EQ(light.color.z(), 0.25f);
	EXPECT_FLOAT_EQ(light.intensity, 2.f);
	EXPECT_FLOAT_EQ(light.radius, 7.f);
	EXPECT_FALSE(light.enabled);

	core::Log::invalidate();
}

TEST(LuaBindings, logDoesNotCrash) {
	core::Log::init(core::Log::Level::Off);
	auto scn = mkShared<scene::Scene>();

	const std::string script = "function on_create()\n"
							   "  log.trace('trace msg')\n"
							   "  log.info('info msg')\n"
							   "  log.warn('warn msg')\n"
							   "  log.error('error msg')\n"
							   "end\n";
	const std::vector<uint8_t> data(script.begin(), script.end());

	const ScriptInstance inst;
	inst.setScene(scn.get());
	ASSERT_TRUE(inst.createFromBuffer(data, "log_test", 1));
	inst.onCreate();// Should not crash.

	core::Log::invalidate();
}

TEST(LuaBindings, timeDelta) {
	core::Log::init(core::Log::Level::Off);
	auto scn = mkShared<scene::Scene>();

	const std::string script = "dt_val = 0\n"
							   "function on_update(dt)\n"
							   "  dt_val = time.delta()\n"
							   "end\n";
	const std::vector<uint8_t> data(script.begin(), script.end());

	const ScriptInstance inst;
	inst.setScene(scn.get());
	ASSERT_TRUE(inst.createFromBuffer(data, "time_test", 1));
	inst.onUpdate(0.033f);

	const auto dt = inst.getPropertyFloat("dt_val");
	ASSERT_TRUE(dt.has_value());
	EXPECT_NEAR(dt.value(), 0.033f, 0.001f);

	core::Log::invalidate();
}

TEST(LuaBindings, timeNowIsMonotonicWithinACall) {
	core::Log::init(core::Log::Level::Off);
	const std::string script = "function on_create()\n"
							   "  local first = time.now()\n"
							   "  local spin = 0\n"
							   "  for i = 1, 200000 do spin = spin + i end\n"
							   "  local second = time.now()\n"
							   "  elapsed = second - first\n"
							   "  ordered = second >= first and first >= 0\n"
							   "end\n";
	const std::vector<uint8_t> data(script.begin(), script.end());
	const ScriptInstance inst;
	ASSERT_TRUE(inst.createFromBuffer(data, "time_now_test", 1));
	inst.onCreate();
	EXPECT_TRUE(inst.getPropertyBool("ordered").value_or(false));
	const auto elapsed = inst.getPropertyFloat("elapsed").value_or(-1.f);
	EXPECT_GT(elapsed, 0.f);
	EXPECT_LT(elapsed, 5.f);
	core::Log::invalidate();
}

TEST(LuaBindings, engineVersion) {
	core::Log::init(core::Log::Level::Off);
	const std::string script = "version = ''\n"
							   "function on_create()\n"
							   "  version = engine.version()\n"
							   "end\n";
	const std::vector<uint8_t> data(script.begin(), script.end());

	const ScriptInstance inst;
	ASSERT_TRUE(inst.createFromBuffer(data, "engine_version_test", 1));
	inst.onCreate();
	EXPECT_EQ(inst.getPropertyString("version").value_or(""), getVersionString());

	core::Log::invalidate();
}

TEST(LuaBindings, transformRotationScaleRoundTrip) {
	core::Log::init(core::Log::Level::Off);
	const auto scn = mkShared<scene::Scene>();
	const auto entity = scn->createEntity("RotScale");
	auto& [transform] = entity.getComponent<scene::component::Transform>();
	transform.rotation() = {0.1f, 0.2f, 0.3f};
	transform.scale() = {2.f, 3.f, 4.f};

	const auto uuid = static_cast<uint64_t>(entity.getUUID());
	const std::string script = "rx, ry, rz = 0, 0, 0\n"
							   "sx, sy, sz = 0, 0, 0\n"
							   "function on_create()\n"
							   "  rx, ry, rz = transform.get_rotation(entity_id)\n"
							   "  sx, sy, sz = transform.get_scale(entity_id)\n"
							   "  transform.set_rotation(entity_id, 0.5, 0.6, 0.7)\n"
							   "  transform.set_scale(entity_id, 5.0, 6.0, 7.0)\n"
							   "end\n";
	const std::vector<uint8_t> data(script.begin(), script.end());
	const ScriptInstance inst;
	inst.setScene(scn.get());
	ASSERT_TRUE(inst.createFromBuffer(data, "rot_scale_test", uuid));
	inst.onCreate();

	EXPECT_NEAR(inst.getPropertyFloat("rx").value_or(0), 0.1f, 0.01f);
	EXPECT_NEAR(inst.getPropertyFloat("sx").value_or(0), 2.f, 0.01f);
	EXPECT_NEAR(transform.rotation().x(), 0.5f, 0.01f);
	EXPECT_NEAR(transform.rotation().z(), 0.7f, 0.01f);
	EXPECT_NEAR(transform.scale().x(), 5.f, 0.01f);
	EXPECT_NEAR(transform.scale().z(), 7.f, 0.01f);

	core::Log::invalidate();
}

// When the entity is missing we expect the safe fallbacks: position=0, scale=1.
TEST(LuaBindings, transformGettersFallbackOnMissingEntity) {
	core::Log::init(core::Log::Level::Off);
	const auto scn = mkShared<scene::Scene>();
	const std::string script = "px, py, pz = 9, 9, 9\n"
							   "rx, ry, rz = 9, 9, 9\n"
							   "sx, sy, sz = 9, 9, 9\n"
							   "function on_create()\n"
							   "  px, py, pz = transform.get_position(99999)\n"
							   "  rx, ry, rz = transform.get_rotation(99999)\n"
							   "  sx, sy, sz = transform.get_scale(99999)\n"
							   "end\n";
	const std::vector<uint8_t> data(script.begin(), script.end());
	const ScriptInstance inst;
	inst.setScene(scn.get());
	ASSERT_TRUE(inst.createFromBuffer(data, "fallback_test", 1));
	inst.onCreate();
	EXPECT_NEAR(inst.getPropertyFloat("px").value_or(-1), 0.f, 0.001f);
	EXPECT_NEAR(inst.getPropertyFloat("rz").value_or(-1), 0.f, 0.001f);
	EXPECT_NEAR(inst.getPropertyFloat("sx").value_or(-1), 1.f, 0.001f);
	EXPECT_NEAR(inst.getPropertyFloat("sz").value_or(-1), 1.f, 0.001f);
	core::Log::invalidate();
}

TEST(LuaBindings, sceneCreateAndDestroyEntity) {
	core::Log::init(core::Log::Level::Off);
	auto scn = mkShared<scene::Scene>();
	const std::string script = "id = 0\n"
							   "function on_create()\n"
							   "  id = scene.create_entity('NewEnt')\n"
							   "  scene.destroy_entity(id)\n"
							   "end\n";
	const std::vector<uint8_t> data(script.begin(), script.end());
	const ScriptInstance inst;
	inst.setScene(scn.get());
	ASSERT_TRUE(inst.createFromBuffer(data, "create_destroy_test", 1));
	inst.onCreate();
	const auto created = inst.getPropertyInt("id");
	ASSERT_TRUE(created.has_value());
	EXPECT_NE(created.value(), 0);
	const core::UUID createdUuid = getEntityHandleUuid(*scn, static_cast<uint64_t>(created.value()));
	// Destruction is deferred to the next flush point.
	EXPECT_TRUE(scn->isPendingDestruction(scn->findEntityByUUID(createdUuid)));
	scn->flushPendingDestructions();
	EXPECT_FALSE(scn->findEntityByUUID(createdUuid));
	core::Log::invalidate();
}

TEST(LuaBindings, sceneLoadAndQuit) {
	core::Log::init(core::Log::Level::Off);
	auto scn = mkShared<scene::Scene>();
	const std::string script = "function on_create()\n"
							   "  scene.load_scene('Other')\n"
							   "  scene.quit()\n"
							   "end\n";
	const std::vector<uint8_t> data(script.begin(), script.end());
	const ScriptInstance inst;
	inst.setScene(scn.get());
	ASSERT_TRUE(inst.createFromBuffer(data, "load_quit_test", 1));
	inst.onCreate();
	EXPECT_TRUE(scn->teleportRequest.pending);
	EXPECT_EQ(scn->teleportRequest.levelName, "Other");
	EXPECT_TRUE(scn->quitRequested);
	core::Log::invalidate();
}

TEST(LuaBindings, sceneTransitionToParsesTypes) {
	core::Log::init(core::Log::Level::Off);
	auto scn = mkShared<scene::Scene>();
	// Default (no type) → fade pair.
	const std::string script = "function on_create()\n"
							   "  scene.transition_to('next.scene')\n"
							   "  scene.transition_to('next2.scene', 'wipe_left')\n"
							   "  scene.transition_to('next3.scene', 0.5)\n"
							   "  scene.transition_to('next4.scene', 'fade_out', 0.25)\n"
							   "end\n";
	const std::vector<uint8_t> data(script.begin(), script.end());
	const ScriptInstance inst;
	inst.setScene(scn.get());
	ASSERT_TRUE(inst.createFromBuffer(data, "transition_test", 1));
	inst.onCreate();// must not crash; ScreenTransition request paths exercised.
	core::Log::invalidate();
}

TEST(LuaBindings, sceneTransitionToTakesAColour) {
	core::Log::init(core::Log::Level::Off);
	auto scn = mkShared<scene::Scene>();
	app::EngineContext context;
	scn->setEngineContext(&context);
	const std::string script = "function on_create()\n"
							   "  scene.transition_to('next.scene', 'wipe_up', 0.4, 0.9, 0.1, 0.6)\n"
							   "end\n";
	const std::vector<uint8_t> data(script.begin(), script.end());
	const ScriptInstance inst;
	inst.setScene(scn.get());
	ASSERT_TRUE(inst.createFromBuffer(data, "transition_colour_test", 1));
	inst.onCreate();
	const auto& transition = context.getScreenTransition();
	EXPECT_TRUE(transition.isActive());
	EXPECT_EQ(transition.getType(), scene::ScreenTransition::Type::WipeUp);
	EXPECT_NEAR(transition.getColor().r(), 0.9f, 1e-5f);
	EXPECT_NEAR(transition.getColor().g(), 0.1f, 1e-5f);
	EXPECT_NEAR(transition.getColor().b(), 0.6f, 1e-5f);
	EXPECT_NEAR(transition.getColor().a(), 1.f, 1e-5f);
	scn->setEngineContext(nullptr);
	core::Log::invalidate();
}

TEST(LuaBindings, uiTextReachesAWorldTextRenderer) {
	core::Log::init(core::Log::Level::Off);
	auto scn = mkShared<scene::Scene>();
	auto ent = scn->createEntity("Price");
	auto& text = ent.addComponent<scene::component::Text>();
	text.text = "70";
	const auto uuid = static_cast<uint64_t>(ent.getUUID());
	const std::string script = "txt = ''\n"
							   "function on_create()\n"
							   "  ui.set_text(entity_id, '112')\n"
							   "  txt = ui.get_text(entity_id)\n"
							   "end\n";
	const std::vector<uint8_t> data(script.begin(), script.end());
	const ScriptInstance inst;
	inst.setScene(scn.get());
	ASSERT_TRUE(inst.createFromBuffer(data, "world_text", uuid));
	inst.onCreate();
	EXPECT_EQ(text.text, "112");
	EXPECT_EQ(inst.getPropertyString("txt").value_or(""), "112");
	core::Log::invalidate();
}

TEST(LuaBindings, uiTextSetGetAndVisibility) {
	core::Log::init(core::Log::Level::Off);
	auto scn = mkShared<scene::Scene>();
	auto ent = scn->createEntity("Ui");
	auto& uiText = ent.addComponent<scene::component::UiText>();
	uiText.text = "before";
	auto& slider = ent.addComponent<scene::component::UiSlider>();
	slider.value = 0.25f;
	ent.addComponent<scene::component::UiProgressBar>();
	auto& button = ent.addComponent<scene::component::UiButton>();
	button.state = scene::component::UiButton::State::Normal;

	const auto uuid = static_cast<uint64_t>(ent.getUUID());
	const std::string script = "txt = ''\n"
							   "sv = -1\n"
							   "function on_create()\n"
							   "  ui.set_text(entity_id, 'after')\n"
							   "  txt = ui.get_text(entity_id)\n"
							   "  ui.set_visible(entity_id, false)\n"
							   "  ui.set_progress(entity_id, 0.7)\n"
							   "  ui.set_slider_value(entity_id, 0.9)\n"
							   "  sv = ui.get_slider_value(entity_id)\n"
							   "  ui.set_button_enabled(entity_id, false)\n"
							   "end\n";
	const std::vector<uint8_t> data(script.begin(), script.end());
	const ScriptInstance inst;
	inst.setScene(scn.get());
	ASSERT_TRUE(inst.createFromBuffer(data, "ui_test", uuid));
	inst.onCreate();

	EXPECT_EQ(uiText.text, "after");
	EXPECT_EQ(inst.getPropertyString("txt").value_or(""), "after");
	EXPECT_FALSE(ent.getComponent<scene::component::Visibility>().gameVisible);
	EXPECT_NEAR(ent.getComponent<scene::component::UiProgressBar>().value, 0.7f, 0.01f);
	EXPECT_NEAR(slider.value, 0.9f, 0.01f);
	EXPECT_NEAR(inst.getPropertyFloat("sv").value_or(0), 0.9f, 0.01f);
	EXPECT_EQ(button.state, scene::component::UiButton::State::Disabled);
	core::Log::invalidate();
}

TEST(LuaBindings, uiCheckboxSetAndIsChecked) {
	core::Log::init(core::Log::Level::Off);
	auto scn = mkShared<scene::Scene>();
	auto owner = scn->createEntity("Owner");
	auto first = scn->createEntity("First");
	first.addComponent<scene::component::UiCheckbox>().group = "mode";
	auto second = scn->createEntity("Second");
	second.addComponent<scene::component::UiCheckbox>().group = "mode";

	const auto uuid = static_cast<uint64_t>(owner.getUUID());
	const std::string script = "firstOn = -1\n"
							   "secondOn = -1\n"
							   "applied = -1\n"
							   "none = -1\n"
							   "function on_create()\n"
							   "  local a = scene.find_entity('First')\n"
							   "  local b = scene.find_entity('Second')\n"
							   "  ui.set_checked(a, true)\n"
							   "  applied = ui.set_checked(b, true) and 1 or 0\n"
							   "  firstOn = ui.is_checked(a) and 1 or 0\n"
							   "  secondOn = ui.is_checked(b) and 1 or 0\n"
							   "  ui.set_text(b, 'Hi')\n"
							   "  none = ui.is_checked(entity_id) == nil and 1 or 0\n"
							   "end\n";
	const std::vector<uint8_t> data(script.begin(), script.end());
	const ScriptInstance inst;
	inst.setScene(scn.get());
	ASSERT_TRUE(inst.createFromBuffer(data, "checkbox_test", uuid));
	inst.onCreate();
	EXPECT_EQ(inst.getPropertyInt("firstOn").value_or(-1), 0);
	EXPECT_EQ(inst.getPropertyInt("secondOn").value_or(-1), 1);
	EXPECT_EQ(inst.getPropertyInt("applied").value_or(-1), 1);
	EXPECT_EQ(inst.getPropertyInt("none").value_or(-1), 1);
	EXPECT_EQ(second.getComponent<scene::component::UiCheckbox>().label, "Hi");
	core::Log::invalidate();
}

TEST(LuaBindings, uiTreeSetAndSelect) {
	core::Log::init(core::Log::Level::Off);
	auto scn = mkShared<scene::Scene>();
	auto owner = scn->createEntity("Owner");
	auto tree = scn->createEntity("Tree");
	tree.addComponent<scene::component::UiTree>();

	const auto uuid = static_cast<uint64_t>(owner.getUUID());
	const std::string script = "folded = -1\n"
							   "selected = -1\n"
							   "expandedAfter = -1\n"
							   "count = -1\n"
							   "function on_create()\n"
							   "  local t = scene.find_entity('Tree')\n"
							   "  ui.set_tree(t, {{text='A', depth=0}, {text='B', depth=1},\n"
							   "                  {text='C', depth=0, expanded=false}})\n"
							   "  ui.set_tree_selected(t, 2)\n"
							   "  selected = ui.get_tree_selected(t)\n"
							   "  ui.set_tree_expanded(t, 1, false)\n"
							   "  folded = ui.is_tree_expanded(t, 1) and 0 or 1\n"
							   "  expandedAfter = ui.get_tree_selected(t)\n"
							   "  ui.set_tree_selected(t, 3)\n"
							   "  selected = ui.get_tree_selected(t)\n"
							   "  count = ui.list_get_count(t)\n"
							   "end\n";
	const std::vector<uint8_t> data(script.begin(), script.end());
	const ScriptInstance inst;
	inst.setScene(scn.get());
	ASSERT_TRUE(inst.createFromBuffer(data, "tree_test", uuid));
	inst.onCreate();
	EXPECT_EQ(inst.getPropertyInt("selected").value_or(-1), 3);
	EXPECT_EQ(inst.getPropertyInt("folded").value_or(-1), 1);
	EXPECT_EQ(inst.getPropertyInt("expandedAfter").value_or(-1), 1);
	EXPECT_EQ(inst.getPropertyInt("count").value_or(-1), 2);
	EXPECT_EQ(tree.getComponent<scene::component::UiTree>().nodes.size(), 3u);
	core::Log::invalidate();
}

TEST(LuaBindings, uiTreeNodeFieldsSetAndChangedOneAtATime) {
	core::Log::init(core::Log::Level::Off);
	auto scn = mkShared<scene::Scene>();
	auto owner = scn->createEntity("Owner");
	auto tree = scn->createEntity("Tree");
	tree.addComponent<scene::component::UiTree>();

	const auto uuid = static_cast<uint64_t>(owner.getUUID());
	const std::string script = "function on_create()\n"
							   "  local t = scene.find_entity('Tree')\n"
							   "  ui.set_tree(t, {{text='A', depth=0, detail='7', icon='a.png', color={1, 0, 0}},\n"
							   "                  {text='B', depth=1}})\n"
							   "  ui.set_tree_node(t, 2, {detail='9', color={0, 1, 0, 0.5}})\n"
							   "  ui.set_tree_node(t, 9, {text='lost'})\n"
							   "  ui.set_tree_node(t, 1, {text='A2', color=false})\n"
							   "end\n";
	const std::vector<uint8_t> data(script.begin(), script.end());
	const ScriptInstance inst;
	inst.setScene(scn.get());
	ASSERT_TRUE(inst.createFromBuffer(data, "tree_node_test", uuid));
	inst.onCreate();
	const auto& c = tree.getComponent<scene::component::UiTree>();
	const auto& list = tree.getComponent<scene::component::UiList>();
	ASSERT_EQ(c.nodes.size(), 2u);
	EXPECT_EQ(c.nodes[0].text, "A2");
	EXPECT_EQ(c.nodes[0].detail, "7");
	EXPECT_EQ(c.nodes[0].icon, "a.png");
	EXPECT_FALSE(c.nodes[0].color.has_value());
	EXPECT_EQ(c.nodes[1].text, "B");
	EXPECT_EQ(c.nodes[1].detail, "9");
	EXPECT_TRUE(c.nodes[1].icon.empty());
	ASSERT_TRUE(c.nodes[1].color.has_value());
	EXPECT_NEAR(c.nodes[1].color->y(), 1.f, 0.001f);
	EXPECT_NEAR(c.nodes[1].color->w(), 0.5f, 0.001f);
	ASSERT_EQ(list.rows.size(), 2u);
	EXPECT_EQ(list.rows[1].detail, "9");
	core::Log::invalidate();
}

TEST(LuaBindings, uiIconFrameAndColourOfTreeNodesAndListRows) {
	core::Log::init(core::Log::Level::Off);
	auto scn = mkShared<scene::Scene>();
	auto owner = scn->createEntity("Owner");
	auto tree = scn->createEntity("Tree");
	tree.addComponent<scene::component::UiTree>();

	const auto uuid = static_cast<uint64_t>(owner.getUUID());
	const std::string script = "function on_create()\n"
							   "  local t = scene.find_entity('Tree')\n"
							   "  ui.list_set_icon_grid(t, 4, 2)\n"
							   "  ui.set_tree(t, {{text='A', icon='a.png', icon_frame=5, icon_color={1, 0, 0}},\n"
							   "                  {text='B', icon_frame=3}})\n"
							   "  ui.set_tree_node(t, 2, {icon_frame=1, icon_color=false})\n"
							   "  ui.list_set_row(t, 1, 'Row', '', 'b.png', 6, {0, 1, 0})\n"
							   "end\n";
	const std::vector<uint8_t> data(script.begin(), script.end());
	const ScriptInstance inst;
	inst.setScene(scn.get());
	ASSERT_TRUE(inst.createFromBuffer(data, "icon_frame_test", uuid));
	inst.onCreate();
	const auto& c = tree.getComponent<scene::component::UiTree>();
	const auto& list = tree.getComponent<scene::component::UiList>();
	ASSERT_EQ(c.nodes.size(), 2u);
	EXPECT_EQ(c.nodes[0].iconFrame, 5u);
	ASSERT_TRUE(c.nodes[0].iconColor.has_value());
	EXPECT_NEAR(c.nodes[0].iconColor->x(), 1.f, 0.001f);
	EXPECT_EQ(c.nodes[1].iconFrame, 1u);
	EXPECT_FALSE(c.nodes[1].iconColor.has_value());
	EXPECT_EQ(list.iconColumns, 4u);
	EXPECT_EQ(list.iconRows, 2u);
	ASSERT_EQ(list.rows.size(), 2u);
	EXPECT_EQ(list.rows[0].iconFrame, 6u);
	ASSERT_TRUE(list.rows[0].iconColor.has_value());
	EXPECT_NEAR(list.rows[0].iconColor->y(), 1.f, 0.001f);
	core::Log::invalidate();
}

TEST(LuaBindings, uiMenuRowWidthAndRootFitFromText) {
	core::Log::init(core::Log::Level::Off);
	auto scn = mkShared<scene::Scene>();
	auto owner = scn->createEntity("Owner");

	const auto uuid = static_cast<uint64_t>(owner.getUUID());
	const std::string script =
			"function on_create()\n"
			"  ui.open_menu({{text = 'Open', width = 300, items = {'a'}},\n"
			"                'A row of a menu whose text is long enough to widen it'}, 10, 20, 'pick')\n"
			"end\n";
	const std::vector<uint8_t> data(script.begin(), script.end());
	const ScriptInstance inst;
	inst.setScene(scn.get());
	ASSERT_TRUE(inst.createFromBuffer(data, "menu_width_test", uuid));
	inst.onCreate();
	const auto& popup = scn->getUiInputState().popup;
	ASSERT_EQ(popup.rows.size(), 2U);
	EXPECT_FLOAT_EQ(popup.rows[0].width, 300.f);
	EXPECT_FLOAT_EQ(popup.rows[1].width, 0.f);
	EXPECT_GE(popup.size.x(), 14.f * 14.f);
	EXPECT_GE(popup.size.x(), scene::ui::fittedPopupWidth(popup));
	core::Log::invalidate();
}

TEST(LuaBindings, uiDropdownOptionsAndMenu) {
	core::Log::init(core::Log::Level::Off);
	auto scn = mkShared<scene::Scene>();
	auto owner = scn->createEntity("Owner");
	auto drop = scn->createEntity("Drop");
	drop.addComponent<scene::component::UiDropdown>();

	const auto uuid = static_cast<uint64_t>(owner.getUUID());
	const std::string script = "index = -1\n"
							   "afterSet = -1\n"
							   "opened = -1\n"
							   "closed = -1\n"
							   "function on_create()\n"
							   "  local d = scene.find_entity('Drop')\n"
							   "  ui.set_dropdown_options(d, {'a', 'b', 'c'})\n"
							   "  ui.set_dropdown_index(d, 2)\n"
							   "  index = ui.get_dropdown_index(d)\n"
							   "  ui.set_dropdown_index(d, 9)\n"
							   "  afterSet = ui.get_dropdown_index(d)\n"
							   "  opened = ui.open_menu({'x', {text = 'y', enabled = false}}, 10, 20, 'pick') and 1 "
							   "or 0\n"
							   "  closed = ui.is_menu_open() and 1 or 0\n"
							   "  ui.close_menu()\n"
							   "end\n";
	const std::vector<uint8_t> data(script.begin(), script.end());
	const ScriptInstance inst;
	inst.setScene(scn.get());
	ASSERT_TRUE(inst.createFromBuffer(data, "dropdown_test", uuid));
	inst.onCreate();
	EXPECT_EQ(inst.getPropertyInt("index").value_or(-1), 2);
	EXPECT_EQ(inst.getPropertyInt("afterSet").value_or(-1), 0);
	EXPECT_EQ(inst.getPropertyInt("opened").value_or(-1), 1);
	EXPECT_EQ(inst.getPropertyInt("closed").value_or(-1), 1);
	EXPECT_FALSE(scn->getUiInputState().popup.open);
	EXPECT_EQ(drop.getComponent<scene::component::UiDropdown>().options.size(), 3U);
	core::Log::invalidate();
}

TEST(LuaBindings, uiMenuCallsTheScriptOfTheEntityThatOpenedIt) {
	core::Log::init(core::Log::Level::Off);
	auto scn = mkShared<scene::Scene>();
	scn->status = scene::Scene::Status::Playing;
	auto owner = scn->createEntity("Owner");
	const std::string script = "picked = 0\n"
							   "none = -1\n"
							   "function on_create()\n"
							   "  none = ui.open_menu({}, 10, 20, 'pick') and 1 or 0\n"
							   "  ui.open_menu({'x', 'y'}, 10, 20, 'pick', {width = 100, font_size = 20})\n"
							   "end\n"
							   "function pick() picked = _menu_index end\n";
	const std::vector<uint8_t> data(script.begin(), script.end());
	auto& instance = owner.addComponent<scene::component::LuaScript>().instance;
	instance = mkUniq<ScriptInstance>();
	instance->setScene(scn.get());
	ASSERT_TRUE(instance->createFromBuffer(data, "menu_test", static_cast<uint64_t>(owner.getUUID())));
	instance->onCreate();
	EXPECT_EQ(instance->getPropertyInt("none").value_or(-1), 0);
	const auto& popup = scn->getUiInputState().popup;
	ASSERT_TRUE(popup.open);
	EXPECT_FLOAT_EQ(popup.size.x(), 100.f);
	const math::vec2 secondRow{popup.position.x() + 5.f, popup.position.y() + popup.rowHeight * 1.5f};
	scene::UiInputSystem::update(scn.get(), {800u, 600u}, secondRow, false);
	scene::UiInputSystem::update(scn.get(), {800u, 600u}, secondRow, true);
	EXPECT_FALSE(scn->getUiInputState().popup.open);
	EXPECT_EQ(instance->getPropertyInt("picked").value_or(-1), 2);
	core::Log::invalidate();
}

TEST(LuaBindings, uiMenuRowsKeepTheirFieldsSubmenusAndColours) {
	core::Log::init(core::Log::Level::Off);
	auto scn = mkShared<scene::Scene>();
	scn->status = scene::Scene::Status::Playing;
	auto owner = scn->createEntity("Owner");
	const std::string script = "function on_create()\n"
							   "  ui.open_menu({\n"
							   "    {text = 'Head', header = true},\n"
							   "    {text = 'Sound', id = 'snd', checked = true, keep_open = true},\n"
							   "    {text = 'Quality', items = {{text = 'Low', items = {'deep'}}, 'High'}},\n"
							   "    'plain'\n"
							   "  }, 10, 20, 'pick', {background_color = {1, 0, 0}, border_color = {0, 1, 0, 0.5}})\n"
							   "end\n"
							   "function pick() end\n";
	const std::vector<uint8_t> data(script.begin(), script.end());
	auto& instance = owner.addComponent<scene::component::LuaScript>().instance;
	instance = mkUniq<ScriptInstance>();
	instance->setScene(scn.get());
	ASSERT_TRUE(instance->createFromBuffer(data, "menu_rows_test", static_cast<uint64_t>(owner.getUUID())));
	instance->onCreate();
	const auto& popup = scn->getUiInputState().popup;
	ASSERT_EQ(popup.rows.size(), 4U);
	EXPECT_TRUE(popup.rows[0].header);
	EXPECT_EQ(popup.rows[1].id, "snd");
	ASSERT_TRUE(popup.rows[1].checked.has_value());
	EXPECT_TRUE(*popup.rows[1].checked);
	EXPECT_TRUE(popup.rows[1].keepOpen);
	EXPECT_FALSE(popup.rows[2].checked.has_value());
	ASSERT_NE(popup.rows[2].items, nullptr);
	const auto& submenu = *popup.rows[2].items;
	ASSERT_EQ(submenu.size(), 2U);
	ASSERT_NE(submenu[0].items, nullptr);
	ASSERT_EQ(submenu[0].items->size(), 1U);
	EXPECT_EQ(submenu[0].items->front().text, "deep");
	EXPECT_EQ(popup.rows[3].text, "plain");
	EXPECT_FLOAT_EQ(popup.backgroundColor.x(), 1.f);
	EXPECT_FLOAT_EQ(popup.borderColor.w(), 0.5f);
	core::Log::invalidate();
}

TEST(LuaBindings, uiIsDropdownOpenTellsTheListOfEachDropdown) {
	core::Log::init(core::Log::Level::Off);
	auto scn = mkShared<scene::Scene>();
	scn->status = scene::Scene::Status::Playing;
	auto owner = scn->createEntity("Owner");
	auto drop = scn->createEntity("Drop");
	drop.addComponent<scene::component::UiDropdown>();
	auto& popup = scn->getUiInputState().popup;
	popup.open = true;
	popup.owner = static_cast<entt::entity>(drop);
	const std::string script = "any = -1\n"
							   "own = -1\n"
							   "other = -1\n"
							   "function on_create()\n"
							   "  local d = scene.find_entity('Drop')\n"
							   "  local o = scene.find_entity('Owner')\n"
							   "  any = ui.is_dropdown_open() and 1 or 0\n"
							   "  own = ui.is_dropdown_open(d) and 1 or 0\n"
							   "  other = ui.is_dropdown_open(o) and 1 or 0\n"
							   "end\n";
	const std::vector<uint8_t> data(script.begin(), script.end());
	const ScriptInstance inst;
	inst.setScene(scn.get());
	ASSERT_TRUE(inst.createFromBuffer(data, "dropdown_open_test", static_cast<uint64_t>(owner.getUUID())));
	inst.onCreate();
	EXPECT_EQ(inst.getPropertyInt("any").value_or(-1), 1);
	EXPECT_EQ(inst.getPropertyInt("own").value_or(-1), 1);
	EXPECT_EQ(inst.getPropertyInt("other").value_or(-1), 0);
	core::Log::invalidate();
}

TEST(LuaBindings, uiWindowTooltipAndToolCursor) {
	core::Log::init(core::Log::Level::Off);
	auto scn = mkShared<scene::Scene>();
	auto canvas = scn->createEntity("Canvas");
	canvas.addComponent<scene::component::Canvas>();
	auto first = scn->createEntity("First");
	first.addComponent<scene::component::UiWindow>();
	scn->setParent(first, canvas);
	auto second = scn->createEntity("Second");
	second.addComponent<scene::component::UiWindow>();
	scn->setParent(second, canvas);
	auto& tooltip = first.addComponent<scene::component::UiTooltip>();
	auto& cursor = first.addComponent<scene::component::UiToolCursor>();
	const std::string script =
			"has = false\n"
			"function on_create()\n"
			"  has = entity.has_component(entity_id, 'UiWindow') and entity.has_component(entity_id, 'UiTooltip')"
			" and entity.has_component(entity_id, 'UiToolCursor')\n"
			"  ui.set_window_title(entity_id, 'Depot')\n"
			"  ui.set_window_collapsed(entity_id, true)\n"
			"  has = has and ui.is_window_collapsed(entity_id)\n"
			"  ui.set_tooltip(entity_id, 'Hint')\n"
			"  ui.set_tool_cursor(entity_id, true)\n"
			"  ui.raise_window(entity_id)\n"
			"end\n";
	const std::vector<uint8_t> data(script.begin(), script.end());
	const ScriptInstance inst;
	inst.setScene(scn.get());
	ASSERT_TRUE(inst.createFromBuffer(data, "ui_window_test", static_cast<uint64_t>(first.getUUID())));
	inst.onCreate();
	EXPECT_EQ(inst.getPropertyBool("has").value_or(false), true);
	EXPECT_EQ(first.getComponent<scene::component::UiWindow>().title, "Depot");
	EXPECT_EQ(tooltip.text, "Hint");
	EXPECT_TRUE(cursor.active);
	EXPECT_EQ(canvas.getComponent<scene::component::Hierarchy>().childrenIds.back(), first.getUUID());
	core::Log::invalidate();
}

TEST(LuaBindings, uiGettersFallbackWhenComponentMissing) {
	core::Log::init(core::Log::Level::Off);
	auto scn = mkShared<scene::Scene>();
	auto ent = scn->createEntity("noUi");
	const auto uuid = static_cast<uint64_t>(ent.getUUID());
	const std::string script = "txt = 'init'\n"
							   "sv = 99\n"
							   "function on_create()\n"
							   "  txt = ui.get_text(entity_id)\n"
							   "  sv = ui.get_slider_value(entity_id)\n"
							   "end\n";
	const std::vector<uint8_t> data(script.begin(), script.end());
	const ScriptInstance inst;
	inst.setScene(scn.get());
	ASSERT_TRUE(inst.createFromBuffer(data, "ui_fallback_test", uuid));
	inst.onCreate();
	EXPECT_EQ(inst.getPropertyString("txt").value_or("?"), "");
	EXPECT_NEAR(inst.getPropertyFloat("sv").value_or(-1), 0.f, 0.001f);
	core::Log::invalidate();
}

TEST(LuaBindings, uiTransitionsAndIsActive) {
	core::Log::init(core::Log::Level::Off);
	auto scn = mkShared<scene::Scene>();
	app::EngineContext context;
	scn->setEngineContext(&context);
	const std::string script = "active1 = true\n"
							   "function on_create()\n"
							   "  active1 = ui.is_transition_active()\n"
							   "  ui.transition_fade_in(0.3)\n"
							   "  ui.transition_fade_out(0.3)\n"
							   "  ui.transition_play('wipe_up', 0.4)\n"
							   "  ui.transition_play('wipe_down', 0.4, 1.0, 0.5, 0.0)\n"
							   "  ui.transition_play('fade_in', 0.4, 0.1, 0.2, 0.3, 0.5)\n"
							   "  ui.transition_play('not_a_real_type', 0.4)\n"
							   "end\n";
	const std::vector<uint8_t> data(script.begin(), script.end());
	const ScriptInstance inst;
	inst.setScene(scn.get());
	ASSERT_TRUE(inst.createFromBuffer(data, "ui_trans_test", 1));
	inst.onCreate();
	EXPECT_FALSE(inst.getPropertyBool("active1").value_or(true));
	// The bindings drive the transition of the scene's engine context.
	EXPECT_TRUE(context.getScreenTransition().isActive());
	core::Log::invalidate();
}

TEST(LuaBindings, uiShowsAndClearsSubtitles) {
	core::Log::init(core::Log::Level::Off);
	auto scn = mkShared<scene::Scene>();
	const std::string script = "function on_create()\n"
							   "  ui.show_subtitle('[Thunder]')\n"
							   "  ui.show_subtitle('Hello', 0.5)\n"
							   "end\n"
							   "function on_update(dt)\n"
							   "  ui.clear_subtitles()\n"
							   "end\n";
	const std::vector<uint8_t> data(script.begin(), script.end());
	const ScriptInstance inst;
	inst.setScene(scn.get());
	ASSERT_TRUE(inst.createFromBuffer(data, "ui_subtitle_test", 1));
	inst.onCreate();
	const auto lines = scn->getSubtitles().getLines();
	ASSERT_EQ(lines.size(), 2u);
	EXPECT_EQ(lines[0].text, "[Thunder]");
	EXPECT_FLOAT_EQ(lines[0].remaining, 3.f);
	EXPECT_FLOAT_EQ(lines[1].remaining, 0.5f);
	inst.onUpdate(0.016f);
	EXPECT_TRUE(scn->getSubtitles().getLines().empty());
	core::Log::invalidate();
}

TEST(LuaBindings, gamestateSetGetRemoveClear) {
	core::Log::init(core::Log::Level::Off);
	auto scn = mkShared<scene::Scene>();
	const std::string script = "vbool = nil\n"
							   "vint = nil\n"
							   "vnum = nil\n"
							   "vstr = nil\n"
							   "vmiss = 'kept'\n"
							   "vmissdefault = nil\n"
							   "function on_create()\n"
							   "  gamestate.set('flag', true)\n"
							   "  gamestate.set('count', 42)\n"
							   "  gamestate.set('hp', 1.5)\n"
							   "  gamestate.set('name', 'arthur')\n"
							   "  vbool = gamestate.get('flag')\n"
							   "  vint = gamestate.get('count')\n"
							   "  vnum = gamestate.get('hp')\n"
							   "  vstr = gamestate.get('name')\n"
							   "  vmiss = gamestate.get('absent')\n"
							   "  vmissdefault = gamestate.get('absent', 'fallback')\n"
							   "  gamestate.remove('flag')\n"
							   "  gamestate.clear()\n"
							   "end\n";
	const std::vector<uint8_t> data(script.begin(), script.end());
	const ScriptInstance inst;
	inst.setScene(scn.get());
	ASSERT_TRUE(inst.createFromBuffer(data, "gs_test", 1));
	inst.onCreate();
	EXPECT_TRUE(inst.getPropertyBool("vbool").value_or(false));
	EXPECT_EQ(inst.getPropertyInt("vint").value_or(0), 42);
	EXPECT_NEAR(inst.getPropertyFloat("vnum").value_or(-1), 1.5f, 0.01f);
	EXPECT_EQ(inst.getPropertyString("vstr").value_or(""), "arthur");
	EXPECT_EQ(inst.getPropertyString("vmissdefault").value_or(""), "fallback");
	EXPECT_TRUE(scn->getGameState().get("flag") == std::nullopt);// removed + cleared
	core::Log::invalidate();
}

TEST(LuaBindings, inputBindings) {
	core::Log::init(core::Log::Level::Off);
	auto scn = mkShared<scene::Scene>();
	const std::string script = "kp = nil\n"
							   "mp = nil\n"
							   "mx = nil\n"
							   "my = nil\n"
							   "function on_create()\n"
							   "  kp = input.is_key_pressed(65)\n"
							   "  mp = input.is_mouse_button_pressed(0)\n"
							   "  mx = input.get_mouse_x()\n"
							   "  my = input.get_mouse_y()\n"
							   "end\n";
	const std::vector<uint8_t> data(script.begin(), script.end());
	const ScriptInstance inst;
	inst.setScene(scn.get());
	ASSERT_TRUE(inst.createFromBuffer(data, "input_test", 1));
	inst.onCreate();
	// In headless tests no input device is registered → all return false / 0.
	EXPECT_FALSE(inst.getPropertyBool("kp").value_or(true));
	EXPECT_FALSE(inst.getPropertyBool("mp").value_or(true));
	EXPECT_NEAR(inst.getPropertyFloat("mx").value_or(-1), 0.f, 0.001f);
	EXPECT_NEAR(inst.getPropertyFloat("my").value_or(-1), 0.f, 0.001f);
	core::Log::invalidate();
}

TEST(LuaBindings, soundBindingsWithoutSoundSystem) {
	core::Log::init(core::Log::Level::Off);
	auto scn = mkShared<scene::Scene>();
	// SoundSystem is not running → play returns invalidSoundHandle but does not crash.
	const std::string script = "h = nil\n"
							   "function on_create()\n"
							   "  h = sound.play('missing.wav')\n"
							   "  sound.stop(h)\n"
							   "  sound.pause(h)\n"
							   "  sound.resume(h)\n"
							   "  sound.set_volume(h, 0.5)\n"
							   "end\n";
	const std::vector<uint8_t> data(script.begin(), script.end());
	const ScriptInstance inst;
	inst.setScene(scn.get());
	ASSERT_TRUE(inst.createFromBuffer(data, "sound_test", 1));
	inst.onCreate();
	const auto h = inst.getPropertyInt("h");
	ASSERT_TRUE(h.has_value());
	// Invalid handle (sound system off) is 0.
	EXPECT_EQ(h.value(), 0);
	core::Log::invalidate();
}

TEST(LuaBindings, soundMixerBindings) {
	core::Log::init(core::Log::Level::Off);
	app::EngineContext context;
	context.getSound().init();
	auto scn = mkShared<scene::Scene>();
	scn->setEngineContext(&context);
	const std::string script = "music = 0\n"
							   "sfx_muted = false\n"
							   "known = true\n"
							   "state = 'x'\n"
							   "function on_create()\n"
							   "  sound.set_bus_volume('music', 0.5)\n"
							   "  music = sound.get_bus_volume('Music')\n"
							   "  sound.set_bus_muted('SFX', true)\n"
							   "  sfx_muted = sound.is_bus_muted('sfx')\n"
							   "  sound.set_bus_volume('nowhere', 0.1)\n"
							   "  known = sound.set_music_state('combat')\n"
							   "  state = sound.get_music_state()\n"
							   "  sound.crossfade(0, 0, 1.0)\n"
							   "  sound.stop_music(0.5)\n"
							   "end\n";
	const std::vector<uint8_t> data(script.begin(), script.end());
	const ScriptInstance inst;
	inst.setScene(scn.get());
	ASSERT_TRUE(inst.createFromBuffer(data, "mixer_test", 1));
	inst.onCreate();
	EXPECT_NEAR(inst.getPropertyFloat("music").value_or(0.f), 0.5f, 1e-5f);
	EXPECT_TRUE(inst.getPropertyBool("sfx_muted").value_or(false));
	EXPECT_FALSE(inst.getPropertyBool("known").value_or(true));
	EXPECT_EQ(inst.getPropertyString("state").value_or("x"), "");
	ASSERT_NE(context.getSound().getMixer(), nullptr);
	EXPECT_FLOAT_EQ(context.getSound().getMixer()->getBusGain(sound::Bus::SFX), 0.f);
	core::Log::invalidate();
}

TEST(LuaBindings, sceneFunctionsWithoutActiveScene) {
	core::Log::init(core::Log::Level::Off);
	// The instance is bound to no scene: the scene bindings return their neutral value.

	const std::string script = "found = 99\n"
							   "created = 99\n"
							   "function on_create()\n"
							   "  found = scene.find_entity('x')\n"
							   "  created = scene.create_entity('x')\n"
							   "  scene.destroy_entity(123)\n"
							   "  scene.load_scene('y')\n"
							   "  scene.quit()\n"
							   "end\n";
	const std::vector<uint8_t> data(script.begin(), script.end());
	const ScriptInstance inst;
	ASSERT_TRUE(inst.createFromBuffer(data, "no_scene_test", 1));
	inst.onCreate();
	EXPECT_EQ(inst.getPropertyInt("found").value_or(-1), 0);
	EXPECT_EQ(inst.getPropertyInt("created").value_or(-1), 0);
	core::Log::invalidate();
}

TEST(LuaBindings, gamestateOpsWithoutActiveScene) {
	core::Log::init(core::Log::Level::Off);
	const std::string script = "v = 'kept'\n"
							   "function on_create()\n"
							   "  gamestate.set('a', 1)\n"
							   "  v = gamestate.get('a')\n"
							   "  gamestate.remove('a')\n"
							   "  gamestate.clear()\n"
							   "end\n";
	const std::vector<uint8_t> data(script.begin(), script.end());
	const ScriptInstance inst;
	ASSERT_TRUE(inst.createFromBuffer(data, "gs_no_scene_test", 1));
	inst.onCreate();
	// Without a scene, set is a no-op and get returns nil → property unchanged.
	core::Log::invalidate();
}

TEST(LuaBindings, settingsBindings) {
	core::Log::init(core::Log::Level::Off);
	auto scn = mkShared<scene::Scene>();
	app::EngineContext context;
	scn->setEngineContext(&context);
	context.getSettings().resetAllToDefaults();
	context.getSettings().set("flag", true);
	const std::string script = "vbool = nil\n"
							   "vint = nil\n"
							   "vstr = nil\n"
							   "vmiss = nil\n"
							   "function on_create()\n"
							   "  settings.set('count', 7)\n"
							   "  settings.set('name', 'arthur')\n"
							   "  vbool = settings.get('flag')\n"
							   "  vint = settings.get('count')\n"
							   "  vstr = settings.get('name')\n"
							   "  vmiss = settings.get('absent', 'def')\n"
							   "  settings.reset('flag')\n"
							   "  settings.save()\n"
							   "  settings.load()\n"
							   "  settings.reset_all()\n"
							   "  settings.apply()\n"
							   "end\n";
	const std::vector<uint8_t> data(script.begin(), script.end());
	const ScriptInstance inst;
	inst.setScene(scn.get());
	ASSERT_TRUE(inst.createFromBuffer(data, "settings_test", 1));
	inst.onCreate();
	EXPECT_TRUE(inst.getPropertyBool("vbool").value_or(false));
	EXPECT_EQ(inst.getPropertyInt("vint").value_or(0), 7);
	EXPECT_EQ(inst.getPropertyString("vstr").value_or(""), "arthur");
	EXPECT_EQ(inst.getPropertyString("vmiss").value_or(""), "def");
	core::Log::invalidate();
}

TEST(LuaBindings, graphicsQualityIsReadAndWrittenThroughTheSettings) {
	core::Log::init(core::Log::Level::Off);
	auto scn = mkShared<scene::Scene>();
	app::EngineContext context;
	scn->setEngineContext(&context);
	context.getSettings().resetAllToDefaults();
	const std::string script = "first = nil\n"
							   "second = nil\n"
							   "shadow = nil\n"
							   "missing = 'x'\n"
							   "refused = true\n"
							   "function on_create()\n"
							   "  first = settings.get_quality_preset()\n"
							   "  settings.set_quality_preset('low')\n"
							   "  shadow = settings.get_quality('shadow_scale')\n"
							   "  settings.set_quality('lod_bias', 0.5)\n"
							   "  second = settings.get_quality_preset()\n"
							   "  missing = settings.get_quality('nothing')\n"
							   "  refused = settings.set_quality_preset('potato')\n"
							   "end\n";
	const std::vector<uint8_t> data(script.begin(), script.end());
	const ScriptInstance inst;
	inst.setScene(scn.get());
	ASSERT_TRUE(inst.createFromBuffer(data, "quality_test", 1));
	inst.onCreate();
	EXPECT_EQ(inst.getPropertyString("first").value_or(""), "high");
	EXPECT_NEAR(inst.getPropertyFloat("shadow").value_or(0.f), 0.25f, 1e-6f);
	EXPECT_EQ(inst.getPropertyString("second").value_or(""), "custom");
	EXPECT_FALSE(inst.getPropertyBool("refused").value_or(true));
	EXPECT_FLOAT_EQ(context.getSettings().readQuality().lodBias, 0.5f);
	EXPECT_EQ(context.getSettings().readQuality().maxCascades, 2u);
	core::Log::invalidate();
}

TEST(LuaBindings, temporalAntiAliasingIsAQualityValueThePresetsKeep) {
	core::Log::init(core::Log::Level::Off);
	auto scn = mkShared<scene::Scene>();
	app::EngineContext context;
	scn->setEngineContext(&context);
	context.getSettings().resetAllToDefaults();
	const std::string script = "before = nil\n"
							   "after = nil\n"
							   "preset = nil\n"
							   "function on_create()\n"
							   "  before = settings.get_quality('temporal')\n"
							   "  settings.set_quality('temporal', 1)\n"
							   "  settings.set_quality_preset('medium')\n"
							   "  after = settings.get_quality('temporal')\n"
							   "  preset = settings.get_quality_preset()\n"
							   "end\n";
	const std::vector<uint8_t> data(script.begin(), script.end());
	const ScriptInstance inst;
	inst.setScene(scn.get());
	ASSERT_TRUE(inst.createFromBuffer(data, "temporal_test", 1));
	inst.onCreate();
	EXPECT_FLOAT_EQ(inst.getPropertyFloat("before").value_or(-1.f), 0.f);
	EXPECT_FLOAT_EQ(inst.getPropertyFloat("after").value_or(-1.f), 1.f);
	EXPECT_EQ(inst.getPropertyString("preset").value_or(""), "medium");
	EXPECT_TRUE(context.getSettings().readQuality().temporalAntiAliasing);
	core::Log::invalidate();
}

TEST(LuaBindings, settingsKeepAStringReadingAsANumber) {
	core::Log::init(core::Log::Level::Off);
	auto scn = mkShared<scene::Scene>();
	app::EngineContext context;
	scn->setEngineContext(&context);
	context.getSettings().resetAllToDefaults();
	const std::string script = "function on_create()\n"
							   "  settings.set('code', '007')\n"
							   "  settings.set('ratio', 0.5)\n"
							   "end\n";
	const std::vector<uint8_t> data(script.begin(), script.end());
	const ScriptInstance inst;
	inst.setScene(scn.get());
	ASSERT_TRUE(inst.createFromBuffer(data, "settings_digits_test", 1));
	inst.onCreate();
	const auto code = context.getSettings().get("code");
	ASSERT_TRUE(code.has_value());
	ASSERT_TRUE(std::holds_alternative<std::string>(code.value()));
	EXPECT_EQ(std::get<std::string>(code.value()), "007");
	const auto ratio = context.getSettings().get("ratio");
	ASSERT_TRUE(ratio.has_value());
	EXPECT_TRUE(std::holds_alternative<float>(ratio.value()));
	context.getSettings().resetAllToDefaults();
	scn->setEngineContext(nullptr);
	core::Log::invalidate();
}

TEST(LuaBindings, triggerTimerBindings) {
	core::Log::init(core::Log::Level::Off);
	auto scn = mkShared<scene::Scene>();
	auto ent = scn->createEntity("trig");
	auto& trig = ent.addComponent<scene::component::Trigger>();
	trig.trigger.type = scene::SceneTrigger::TriggerType::Timer;
	trig.trigger.timerDuration = 1.0f;

	const auto uuid = static_cast<uint64_t>(ent.getUUID());
	const std::string script = "function on_create()\n"
							   "  trigger.start_timer(entity_id)\n"
							   "  trigger.reset_timer(entity_id)\n"
							   "  trigger.stop_timer(entity_id)\n"
							   "end\n";
	const std::vector<uint8_t> data(script.begin(), script.end());
	const ScriptInstance inst;
	inst.setScene(scn.get());
	ASSERT_TRUE(inst.createFromBuffer(data, "trigger_test", uuid));
	inst.onCreate();
	core::Log::invalidate();
}

TEST(LuaBindings, triggerOnEntityWithoutTriggerIsNoOp) {
	core::Log::init(core::Log::Level::Off);
	auto scn = mkShared<scene::Scene>();
	auto ent = scn->createEntity("noTrig");
	const auto uuid = static_cast<uint64_t>(ent.getUUID());
	const std::string script = "function on_create()\n"
							   "  trigger.start_timer(entity_id)\n"
							   "  trigger.stop_timer(entity_id)\n"
							   "  trigger.reset_timer(entity_id)\n"
							   "end\n";
	const std::vector<uint8_t> data(script.begin(), script.end());
	const ScriptInstance inst;
	inst.setScene(scn.get());
	ASSERT_TRUE(inst.createFromBuffer(data, "trig_notrig_test", uuid));
	inst.onCreate();
	core::Log::invalidate();
}

TEST(LuaBindings, triggerWithNullSceneIsNoOp) {
	core::Log::init(core::Log::Level::Off);
	const std::string script = "function on_create()\n"
							   "  trigger.start_timer(123)\n"
							   "  trigger.stop_timer(123)\n"
							   "  trigger.reset_timer(123)\n"
							   "end\n";
	const std::vector<uint8_t> data(script.begin(), script.end());
	const ScriptInstance inst;
	ASSERT_TRUE(inst.createFromBuffer(data, "trig_null_test", 1));
	inst.onCreate();
	core::Log::invalidate();
}

TEST(LuaBindings, saveQueriesAndDeferredRequests) {
	core::Log::init(core::Log::Level::Off);
	auto scn = mkShared<scene::Scene>();
	const std::string script = "has = nil\n"
							   "saves = nil\n"
							   "function on_create()\n"
							   "  save.save_game(7)\n"
							   "  has = save.has_save(99999)\n"
							   "  save.delete_save(99999)\n"
							   "  saves = save.list_saves()\n"
							   "  save.load_game(7)\n"
							   "end\n";
	const std::vector<uint8_t> data(script.begin(), script.end());
	const ScriptInstance inst;
	inst.setScene(scn.get());
	ASSERT_TRUE(inst.createFromBuffer(data, "save_test", 1));
	// Listing the saves reads the disk: under qemu it overruns the time quota, which this test does not check.
	inst.setQuotas({.memoryBytes = inst.getQuotas().memoryBytes, .timePerCallMs = 0});
	inst.onCreate();
	EXPECT_TRUE(scn->saveLoadRequest.pending);
	EXPECT_TRUE(scn->saveLoadRequest.isLoad);
	EXPECT_EQ(scn->saveLoadRequest.slot, 7u);
	EXPECT_FALSE(inst.getPropertyBool("has").value_or(true));
	core::Log::invalidate();
}

TEST(LuaBindings, doorActivateTransitionsIdleToOpening) {
	core::Log::init(core::Log::Level::Off);
	const auto scn = mkShared<scene::Scene>();
	auto entity = scn->createEntity("Door");
	entity.addComponent<scene::component::RaycastDoor>();
	const auto uuid = static_cast<uint64_t>(entity.getUUID());
	const auto signedUuid = static_cast<int64_t>(getEntityHandle(*scn, entity));

	const std::string script = std::format("state = \"\"\n"
										   "function on_create()\n"
										   "  door.activate({})\n"
										   "  state = door.get_state({})\n"
										   "end\n",
										   signedUuid, signedUuid);
	const std::vector<uint8_t> data(script.begin(), script.end());
	const ScriptInstance inst;
	inst.setScene(scn.get());
	ASSERT_TRUE(inst.createFromBuffer(data, "door_test", uuid));
	inst.onCreate();
	EXPECT_EQ(entity.getComponent<scene::component::RaycastDoor>().state,
			  scene::component::RaycastDoor::State::Opening);
	const auto reported = inst.getPropertyString("state");
	ASSERT_TRUE(reported.has_value());
	EXPECT_EQ(reported.value(), "opening");
	core::Log::invalidate();
}

TEST(LuaBindings, doorIsOpenAndCloseSwitchesState) {
	core::Log::init(core::Log::Level::Off);
	const auto scn = mkShared<scene::Scene>();
	auto entity = scn->createEntity("Door");
	auto& door = entity.addComponent<scene::component::RaycastDoor>();
	door.state = scene::component::RaycastDoor::State::Open;
	door.holdTimer = 10.f;
	door.currentOffset = 1.f;
	const auto uuid = static_cast<uint64_t>(entity.getUUID());
	const auto signedUuid = static_cast<int64_t>(getEntityHandle(*scn, entity));

	const std::string script = std::format("opened = false\n"
										   "function on_create()\n"
										   "  opened = door.is_open({})\n"
										   "  door.close({})\n"
										   "end\n",
										   signedUuid, signedUuid);
	const std::vector<uint8_t> data(script.begin(), script.end());
	const ScriptInstance inst;
	inst.setScene(scn.get());
	ASSERT_TRUE(inst.createFromBuffer(data, "door_close_test", uuid));
	inst.onCreate();
	EXPECT_TRUE(inst.getPropertyBool("opened").value_or(false));
	EXPECT_EQ(entity.getComponent<scene::component::RaycastDoor>().state,
			  scene::component::RaycastDoor::State::Closing);
	EXPECT_FLOAT_EQ(entity.getComponent<scene::component::RaycastDoor>().holdTimer, 0.f);
	core::Log::invalidate();
}

TEST(LuaBindings, pushwallActivateAndHasMoved) {
	core::Log::init(core::Log::Level::Off);
	const auto scn = mkShared<scene::Scene>();
	auto entity = scn->createEntity("Push");
	entity.addComponent<scene::component::RaycastPushWall>();
	const auto uuid = static_cast<uint64_t>(entity.getUUID());
	const auto signedUuid = static_cast<int64_t>(getEntityHandle(*scn, entity));

	const std::string script = std::format("before = false\n"
										   "state = \"\"\n"
										   "function on_create()\n"
										   "  before = pushwall.has_moved({})\n"
										   "  pushwall.activate({})\n"
										   "  state = pushwall.get_state({})\n"
										   "end\n",
										   signedUuid, signedUuid, signedUuid);
	const std::vector<uint8_t> data(script.begin(), script.end());
	const ScriptInstance inst;
	inst.setScene(scn.get());
	ASSERT_TRUE(inst.createFromBuffer(data, "push_test", uuid));
	inst.onCreate();
	EXPECT_FALSE(inst.getPropertyBool("before").value_or(true));
	EXPECT_EQ(entity.getComponent<scene::component::RaycastPushWall>().state,
			  scene::component::RaycastPushWall::State::Moving);
	EXPECT_EQ(inst.getPropertyString("state").value_or(""), "moving");
	core::Log::invalidate();
}

TEST(LuaBindings, doorPushwallApisHandleMissingEntity) {
	// Calling activate/close/get_state/is_open/has_moved with an unknown UUID must
	// not crash or mutate state — Lua errors silently fall back to default returns.
	core::Log::init(core::Log::Level::Off);
	const auto scn = mkShared<scene::Scene>();
	const std::string script = "door.activate(0)\n"
							   "door.close(0)\n"
							   "open = door.is_open(0)\n"
							   "door_state = door.get_state(0)\n"
							   "pushwall.activate(0)\n"
							   "moved = pushwall.has_moved(0)\n"
							   "push_state = pushwall.get_state(0)\n";
	const std::vector<uint8_t> data(script.begin(), script.end());
	const ScriptInstance inst;
	inst.setScene(scn.get());
	ASSERT_TRUE(inst.createFromBuffer(data, "missing_test", 1));
	EXPECT_EQ(inst.getPropertyBool("open").value_or(true), false);
	EXPECT_EQ(inst.getPropertyBool("moved").value_or(true), false);
	EXPECT_EQ(inst.getPropertyString("door_state").value_or(""), "idle");
	EXPECT_EQ(inst.getPropertyString("push_state").value_or(""), "idle");
	core::Log::invalidate();
}

TEST(LuaBindings, transformWorldPositionKeepsDoublePrecision) {
	core::Log::init(core::Log::Level::Off);
	const auto scn = mkShared<scene::Scene>();
	scn->shiftWorldOrigin({1.5e11, 0.0, 0.0});
	const auto entity = scn->createEntity("Station");
	const auto uuid = static_cast<uint64_t>(entity.getUUID());
	const std::string script = "fine = 0\nheight = 0\norigin = 0\n"
							   "function on_create()\n"
							   "  transform.set_world_position(entity_id, 150000000000.25, -2.0, 0.5)\n"
							   "  local x, y = transform.get_world_position(entity_id)\n"
							   "  fine = x - 150000000000.0\n"
							   "  height = y\n"
							   "  origin = scene.get_world_origin()\n"
							   "end\n";
	const std::vector<uint8_t> data(script.begin(), script.end());
	const ScriptInstance inst;
	inst.setScene(scn.get());
	ASSERT_TRUE(inst.createFromBuffer(data, "world_position_test", uuid));
	inst.onCreate();
	EXPECT_NEAR(inst.getPropertyFloat("fine").value_or(0), 0.25f, 1e-4f);
	EXPECT_NEAR(inst.getPropertyFloat("height").value_or(0), -2.f, 1e-6f);
	EXPECT_NEAR(inst.getPropertyFloat("origin").value_or(0), 1.5e11f, 1e5f);
	ASSERT_TRUE(entity.hasComponent<scene::component::WorldPosition>());
	EXPECT_NEAR(entity.getComponent<scene::component::Transform>().transform.translation().x(), 0.25f, 1e-4f);
	core::Log::invalidate();
}

TEST(LuaBindings, transformWorldPositionOfAChildFollowsItsParent) {
	core::Log::init(core::Log::Level::Off);
	const auto scn = mkShared<scene::Scene>();
	scn->shiftWorldOrigin({1.5e11, 0.0, 0.0});
	auto planet = scn->createEntity("Planet");
	planet.addComponent<scene::component::WorldPosition>().position = {1.5e11, 10.0, 0.0};
	auto outpost = scn->createEntity("Outpost");
	outpost.addComponent<scene::component::WorldPosition>().position = {1.5e11, 0.0, 0.0};
	outpost.getComponent<scene::component::Hierarchy>().parentId = planet.getUUID();
	outpost.getComponent<scene::component::Transform>().transform.translation() = {2.f, 0.f, 0.f};
	const std::string script = "function on_create()\n"
							   "  local x, y = transform.get_world_position(entity_id)\n"
							   "  along = x - 150000000000.0\n"
							   "  height = y\n"
							   "end\n";
	const std::vector<uint8_t> data(script.begin(), script.end());
	const auto read = [&](const float iAlong, const float iHeight) -> void {
		const ScriptInstance inst;
		inst.setScene(scn.get());
		ASSERT_TRUE(inst.createFromBuffer(data, "child_position_test", static_cast<uint64_t>(outpost.getUUID())));
		inst.onCreate();
		EXPECT_NEAR(inst.getPropertyFloat("along").value_or(-1.f), iAlong, 1e-4f);
		EXPECT_NEAR(inst.getPropertyFloat("height").value_or(-1.f), iHeight, 1e-4f);
	};
	read(2.f, 10.f);
	planet.getComponent<scene::component::Transform>().transform.rotation() = {0.f, 0.f,
																			   std::numbers::pi_v<float> / 2.f};
	read(0.f, 12.f);
	core::Log::invalidate();
}

TEST(LuaBindings, localeTranslatesAndSwitchesLanguage) {
	core::Log::init(core::Log::Level::Off);
	auto scn = mkShared<scene::Scene>();
	app::EngineContext context;
	scn->setEngineContext(&context);
	context.getSettings().resetAllToDefaults();
	context.setLocalisation(
			{.languages = {{.code = "en", .name = "English", .font = {}, .exported = true},
						   {.code = "fr", .name = "Français", .font = {}, .exported = true}},
			 .fallback = "en",
			 .strings = {{.key = "menu.start", .table = "menu", .values = {{"en", "Start"}, {"fr", "Démarrer"}}},
						 {.key = "menu.quit", .table = "menu", .values = {{"en", "Quit"}}}}});
	const std::string script = "first = nil\n"
							   "french = nil\n"
							   "fallback = nil\n"
							   "unknown = nil\n"
							   "code = nil\n"
							   "count = 0\n"
							   "function on_create()\n"
							   "  first = tr('menu.start')\n"
							   "  locale.set_language('fr')\n"
							   "  french = locale.tr('menu.start')\n"
							   "  fallback = tr('menu.quit')\n"
							   "  unknown = tr('menu.nothing')\n"
							   "  code = locale.get_language()\n"
							   "  count = #locale.get_languages()\n"
							   "end\n";
	const std::vector<uint8_t> data(script.begin(), script.end());
	const ScriptInstance inst;
	inst.setScene(scn.get());
	ASSERT_TRUE(inst.createFromBuffer(data, "locale_test", 1));
	inst.onCreate();
	EXPECT_EQ(inst.getPropertyString("first").value_or(""), "Start");
	EXPECT_EQ(inst.getPropertyString("french").value_or(""), "Démarrer");
	EXPECT_EQ(inst.getPropertyString("fallback").value_or(""), "Quit");
	EXPECT_EQ(inst.getPropertyString("unknown").value_or(""), "menu.nothing");
	EXPECT_EQ(inst.getPropertyString("code").value_or(""), "fr");
	EXPECT_EQ(inst.getPropertyInt("count").value_or(0), 2);
	EXPECT_EQ(context.getSettings().getAs<std::string>(scene::SettingsManager::KeyLanguage).value_or(""), "fr");
	scn->setEngineContext(nullptr);
	core::Log::invalidate();
}

TEST(LuaBindings, sceneReadsTheWorldPartitionAndThePlanetAltitude) {
	core::Log::init(core::Log::Level::Off);
	const auto scn = mkShared<scene::Scene>();
	auto planet = scn->createEntity("Planet");
	auto& body = planet.addComponent<scene::component::Planet>();
	body.settings.radius = 1000.0;
	body.settings.detailAmplitude = 0.f;
	body.settings.seaLevel = 0.5f;
	const auto probe = scn->createEntity("Probe");
	probe.getComponent<scene::component::Transform>().transform.translation() = {0.f, 1250.f, 0.f};
	const std::string script = std::format("altitude = 0\nloaded = 1\ncells = 9\n"
										   "function on_create()\n"
										   "  altitude = scene.get_planet_altitude({}, {})\n"
										   "  loaded = scene.is_world_cell_loaded(0, 0, 0) and 1 or 0\n"
										   "  cells = scene.get_loaded_world_cells()\n"
										   "  scene.set_world_streaming(true)\n"
										   "end\n",
										   static_cast<int64_t>(getEntityHandle(*scn, planet)),
										   static_cast<int64_t>(getEntityHandle(*scn, probe)));
	const std::vector<uint8_t> data(script.begin(), script.end());
	const ScriptInstance inst;
	inst.setScene(scn.get());
	ASSERT_TRUE(inst.createFromBuffer(data, "planet_test", static_cast<uint64_t>(probe.getUUID())));
	inst.onCreate();
	EXPECT_NEAR(inst.getPropertyFloat("altitude").value_or(0), 250.f, 1e-3f);
	EXPECT_NEAR(inst.getPropertyFloat("loaded").value_or(1), 0.f, 1e-6f);
	EXPECT_NEAR(inst.getPropertyFloat("cells").value_or(9), 0.f, 1e-6f);
	EXPECT_TRUE(scn->getWorldPartitionSettings().enabled);
	core::Log::invalidate();
}

TEST(LuaBindings, sceneReadsTheGroundOfAPlanet) {
	core::Log::init(core::Log::Level::Off);
	const auto scn = mkShared<scene::Scene>();
	auto planet = scn->createEntity("Planet");
	auto& body = planet.addComponent<scene::component::Planet>();
	body.settings.radius = 1000.0;
	body.settings.detailAmplitude = 0.f;
	body.settings.seaLevel = 0.25f;
	body.settings.heightScale = 40.f;
	const std::string script = std::format("gy = 0\nny = 0\nheight = 0\nmissing = 1\n"
										   "function on_create()\n"
										   "  local x, y, z, nx, n, nz, h = scene.get_planet_ground({}, 0, 1500, 0)\n"
										   "  gy = y\n"
										   "  ny = n\n"
										   "  height = h\n"
										   "  missing = select('#', scene.get_planet_ground(0, 0, 1500, 0))\n"
										   "end\n",
										   static_cast<int64_t>(getEntityHandle(*scn, planet)));
	const std::vector<uint8_t> data(script.begin(), script.end());
	const ScriptInstance inst;
	inst.setScene(scn.get());
	ASSERT_TRUE(inst.createFromBuffer(data, "planet_ground_test", static_cast<uint64_t>(planet.getUUID())));
	inst.onCreate();
	// Without a height map the value is 0.5: 0.25 above the sea, 10 m of ground.
	EXPECT_NEAR(inst.getPropertyFloat("gy").value_or(0), 1010.f, 1e-3f);
	EXPECT_NEAR(inst.getPropertyFloat("ny").value_or(0), 1.f, 1e-4f);
	EXPECT_NEAR(inst.getPropertyFloat("height").value_or(0), 10.f, 1e-3f);
	EXPECT_NEAR(inst.getPropertyFloat("missing").value_or(1), 0.f, 1e-6f);
	core::Log::invalidate();
}

TEST(LuaBindings, hudMarkerSwitchAndLabel) {
	core::Log::init(core::Log::Level::Off);
	auto scn = mkShared<scene::Scene>();
	auto waypoint = scn->createEntity("Waypoint");
	auto& marker = waypoint.addComponent<scene::component::HudMarker>();
	const std::string script = "has = false\n"
							   "was = true\n"
							   "function on_create()\n"
							   "  has = entity.has_component(entity_id, 'HudMarker')\n"
							   "  entity.set_hud_marker_enabled(entity_id, false)\n"
							   "  was = entity.is_hud_marker_enabled(entity_id)\n"
							   "  entity.set_hud_marker_label(entity_id, 'Exit')\n"
							   "end\n";
	const std::vector<uint8_t> data(script.begin(), script.end());
	const ScriptInstance inst;
	inst.setScene(scn.get());
	ASSERT_TRUE(inst.createFromBuffer(data, "hud_marker_test", static_cast<uint64_t>(waypoint.getUUID())));
	inst.onCreate();
	EXPECT_TRUE(inst.getPropertyBool("has").value_or(false));
	EXPECT_FALSE(inst.getPropertyBool("was").value_or(true));
	EXPECT_FALSE(marker.enabled);
	EXPECT_EQ(marker.label, "Exit");
	core::Log::invalidate();
}

TEST(LuaBindings, aScriptSetsTheOrbitClockOfADebrisFieldInDoublePrecision) {
	core::Log::init(core::Log::Level::Off);
	const auto scn = mkShared<scene::Scene>();
	auto ring = scn->createEntity("Ring");
	auto& field = ring.addComponent<scene::component::DebrisField>();
	field.ownClock = true;
	const std::string script = "function on_create()\n"
							   "  set = entity.set_field(entity_id, 'DebrisField', 'time', 123456789.125)\n"
							   "end\n";
	const std::vector<uint8_t> data(script.begin(), script.end());
	const ScriptInstance inst;
	inst.setScene(scn.get());
	ASSERT_TRUE(inst.createFromBuffer(data, "debris_clock_test", static_cast<uint64_t>(ring.getUUID())));
	inst.onCreate();
	EXPECT_TRUE(inst.getPropertyBool("set").value_or(false));
	EXPECT_DOUBLE_EQ(ring.getComponent<scene::component::DebrisField>().time, 123456789.125);
	core::Log::invalidate();
}

TEST(LuaBindings, aScriptReadsAndWritesSpinFieldsInDoublePrecision) {
	core::Log::init(core::Log::Level::Off);
	const auto scn = mkShared<scene::Scene>();
	auto turning = scn->createEntity("Turning");
	auto& spin = turning.addComponent<scene::component::Spin>();
	std::ignore = scn->createEntity("Still");
	const std::string script = "function on_create()\n"
							   "  absent = entity.get_field(scene.find_entity('Still'), 'Spin', 'angle') == nil\n"
							   "  set_angle = entity.set_field(entity_id, 'Spin', 'angle', 123.456789012)\n"
							   "  same_angle = entity.get_field(entity_id, 'Spin', 'angle') == 123.456789012\n"
							   "  set_period = entity.set_field(entity_id, 'Spin', 'period', 21600.000000001)\n"
							   "  same_period = entity.get_field(entity_id, 'Spin', 'period') == 21600.000000001\n"
							   "  refused = entity.set_field(entity_id, 'Spin', 'angle', 'fast') == false\n"
							   "end\n";
	const std::vector<uint8_t> data(script.begin(), script.end());
	const ScriptInstance inst;
	inst.setScene(scn.get());
	ASSERT_TRUE(inst.createFromBuffer(data, "spin_precision_test", static_cast<uint64_t>(turning.getUUID())));
	inst.onCreate();
	EXPECT_TRUE(inst.getPropertyBool("set_angle").value_or(false));
	EXPECT_TRUE(inst.getPropertyBool("same_angle").value_or(false));
	EXPECT_TRUE(inst.getPropertyBool("set_period").value_or(false));
	EXPECT_TRUE(inst.getPropertyBool("same_period").value_or(false));
	EXPECT_TRUE(inst.getPropertyBool("refused").value_or(false));
	EXPECT_TRUE(inst.getPropertyBool("absent").value_or(false)) << "an entity without a Spin";
	EXPECT_DOUBLE_EQ(spin.angle, 123.456789012);
	EXPECT_DOUBLE_EQ(spin.period, 21600.000000001);
	core::Log::invalidate();
}

TEST(LuaBindings, entityFieldsReachEveryComponentByItsSceneKeys) {
	core::Log::init(core::Log::Level::Off);
	const auto scn = mkShared<scene::Scene>();
	auto plume = scn->createEntity("Plume");
	plume.addComponent<scene::component::ParticleEmitter>().settings.rate = 40.f;
	auto& planet = plume.addComponent<scene::component::Planet>();
	planet.settings.shells.push_back({});
	const std::string script =
			"function on_create()\n"
			"  rate = entity.get_field(entity_id, 'ParticleEmitter', 'rate')\n"
			"  set_rate = entity.set_field(entity_id, 'ParticleEmitter', 'rate', 120)\n"
			"  set_shape = entity.set_field(entity_id, 'ParticleEmitter', 'shape', 'Sphere')\n"
			"  same_rate = entity.set_field(entity_id, 'ParticleEmitter', 'rate', 120)\n"
			"  bad_rate = entity.set_field(entity_id, 'ParticleEmitter', 'rate', 'fast') == false\n"
			"  bad_key = entity.set_field(entity_id, 'ParticleEmitter', 'noSuchField', 3) == false\n"
			"  bad_component = entity.get_field(entity_id, 'Decal', 'size') == nil\n"
			"  local shell = entity.get_field(entity_id, 'Planet', 'shells.1')\n"
			"  shell_opacity = shell.opacity\n"
			"  set_opacity = entity.set_field(entity_id, 'Planet', 'shells.1.opacity', 0.25)\n"
			"  grown = entity.set_field(entity_id, 'Planet', 'shells.2', {kind = 'Ring', opacity = 0.5})\n"
			"  far = entity.set_field(entity_id, 'Planet', 'shells.5.opacity', 1) == false\n"
			"  shells = #entity.get_field(entity_id, 'Planet', 'shells')\n"
			"  laid = entity.set_field(entity_id, 'Planet', 'overlay', 'runtime://scan')\n"
			"  cleared = entity.set_field(entity_id, 'Planet', 'overlay', '') and "
			"entity.get_field(entity_id, 'Planet', 'overlay') == nil\n"
			"end\n";
	const std::vector<uint8_t> data(script.begin(), script.end());
	const ScriptInstance inst;
	inst.setScene(scn.get());
	ASSERT_TRUE(inst.createFromBuffer(data, "yaml_fields_test", static_cast<uint64_t>(plume.getUUID())));
	inst.onCreate();
	EXPECT_FLOAT_EQ(inst.getPropertyFloat("rate").value_or(0.f), 40.f);
	EXPECT_TRUE(inst.getPropertyBool("set_rate").value_or(false));
	EXPECT_TRUE(inst.getPropertyBool("set_shape").value_or(false));
	EXPECT_TRUE(inst.getPropertyBool("same_rate").value_or(false));
	EXPECT_TRUE(inst.getPropertyBool("bad_rate").value_or(false));
	EXPECT_TRUE(inst.getPropertyBool("bad_key").value_or(false));
	EXPECT_TRUE(inst.getPropertyBool("bad_component").value_or(false));
	EXPECT_FLOAT_EQ(inst.getPropertyFloat("shell_opacity").value_or(0.f), 0.8f);
	EXPECT_TRUE(inst.getPropertyBool("set_opacity").value_or(false));
	EXPECT_TRUE(inst.getPropertyBool("grown").value_or(false));
	EXPECT_TRUE(inst.getPropertyBool("far").value_or(false));
	EXPECT_FLOAT_EQ(inst.getPropertyFloat("shells").value_or(0.f), 2.f);
	EXPECT_TRUE(inst.getPropertyBool("laid").value_or(false));
	EXPECT_TRUE(inst.getPropertyBool("cleared").value_or(false));
	const auto& emitter = plume.getComponent<scene::component::ParticleEmitter>().settings;
	EXPECT_FLOAT_EQ(emitter.rate, 120.f);
	EXPECT_EQ(emitter.shape, renderer::ParticleShape::Sphere);
	const auto& shells = plume.getComponent<scene::component::Planet>().settings.shells;
	ASSERT_EQ(shells.size(), 2u);
	EXPECT_FLOAT_EQ(shells[0].opacity, 0.25f);
	EXPECT_EQ(shells[1].kind, renderer::PlanetShellKind::Ring);
	EXPECT_FLOAT_EQ(shells[1].opacity, 0.5f);
	core::Log::invalidate();
}

TEST(LuaBindings, physicsCreateJointAddsJointsHeldByChildren) {
	core::Log::init(core::Log::Level::Off);
	OWL_REQUIRE_MODULE(PHYSICS);
	const auto scn = mkShared<scene::Scene>();
	const auto addBody = [&scn](const char* iName, const float iX) -> scene::Entity {
		auto entity = scn->createEntity(iName);
		entity.getComponent<scene::component::Transform>().transform.translation() = {iX, 0.f, 0.f};
		auto& [body] = entity.addComponent<scene::component::PhysicBody>();
		body.type = scene::SceneBody::BodyType::Dynamic;
		body.dimension = scene::SceneBody::Dimension::Space;
		return entity;
	};
	auto hub = addBody("Hub", 0.f);
	const auto portA = addBody("PortA", 2.f);
	const auto portB = addBody("PortB", -2.f);
	physics::PhysicCommand::init(*scn);
	const std::string script = std::format("function on_create()\n"
										   "  a = physics.create_joint(entity_id, {}, 'fixed', 1, 0, 0)\n"
										   "  b = physics.create_joint(entity_id, {}, 'fixed', -1, 0, 0)\n"
										   "  removed = physics.remove_joint(a)\n"
										   "end\n",
										   getEntityHandle(*scn, portA), getEntityHandle(*scn, portB));
	const std::vector<uint8_t> data(script.begin(), script.end());
	const ScriptInstance inst;
	inst.setScene(scn.get());
	ASSERT_TRUE(inst.createFromBuffer(data, "create_joint_test", static_cast<uint64_t>(hub.getUUID())));
	inst.onCreate();
	EXPECT_TRUE(inst.getPropertyBool("removed").value_or(false));
	physics::PhysicCommand::step(*scn);
	scn->flushPendingDestructions();
	const auto children = scn->getChildren(hub);
	ASSERT_EQ(children.size(), 1u);
	EXPECT_EQ(children.front().getComponent<scene::component::PhysicJoint>().joint.connected, portB.getUUID());
	EXPECT_NE(children.front().getComponent<scene::component::PhysicJoint>().joint.jointId, 0u);
	physics::PhysicCommand::destroy(*scn);
	core::Log::invalidate();
}

TEST(LuaBindings, entitySetMaterialParamOverridesFieldsAndGraphValues) {
	core::Log::init(core::Log::Level::Off);
	const auto scn = mkShared<scene::Scene>();
	auto part = scn->createEntity("Part");
	part.addComponent<scene::component::MeshRenderer>().materials.resize(2);
	const std::string script = "function on_create()\n"
							   "  glow = entity.set_material_param(entity_id, 0, 'emissive', {1, 0.4, 0})\n"
							   "  bright = entity.set_material_param(entity_id, 0, 'emissiveLuminance', 5000)\n"
							   "  heat = entity.set_material_param(entity_id, -1, 'heat', 0.75)\n"
							   "  bad = entity.set_material_param(entity_id, -2, 'heat', 1) == false\n"
							   "end\n";
	const std::vector<uint8_t> data(script.begin(), script.end());
	const ScriptInstance inst;
	inst.setScene(scn.get());
	ASSERT_TRUE(inst.createFromBuffer(data, "material_param_test", static_cast<uint64_t>(part.getUUID())));
	inst.onCreate();
	EXPECT_TRUE(inst.getPropertyBool("glow").value_or(false));
	EXPECT_TRUE(inst.getPropertyBool("bright").value_or(false));
	EXPECT_TRUE(inst.getPropertyBool("heat").value_or(false));
	EXPECT_TRUE(inst.getPropertyBool("bad").value_or(false));
	const auto& slots = part.getComponent<scene::component::MeshRenderer>().materials;
	EXPECT_TRUE(slots[0].overrides.has(renderer::MaterialField::Emissive));
	EXPECT_TRUE(slots[0].overrides.has(renderer::MaterialField::EmissiveLuminance));
	EXPECT_FLOAT_EQ(slots[0].overrides.values.emissive.y(), 0.4f);
	EXPECT_FLOAT_EQ(slots[0].overrides.values.emissiveLuminance, 5000.f);
	EXPECT_FALSE(slots[1].overrides.has(renderer::MaterialField::Emissive));
	EXPECT_EQ(slots[1].graphValues.at("heat"), "0.75");
	const auto text = scene::SceneSerializer::serializeComponentToString(part, "MeshRenderer");
	EXPECT_NE(text.find("graphValues"), std::string::npos);
	core::Log::invalidate();
}

TEST(LuaBindings, physicsSetVehicleWheelsBuildsAVehicle) {
	core::Log::init(core::Log::Level::Off);
	OWL_REQUIRE_MODULE(PHYSICS);
	const auto scn = mkShared<scene::Scene>();
	auto rover = scn->createEntity("Rover");
	auto& [body] = rover.addComponent<scene::component::PhysicBody>();
	body.type = scene::SceneBody::BodyType::Dynamic;
	body.dimension = scene::SceneBody::Dimension::Space;
	body.colliderSize = {2.f, 0.5f, 3.f};
	physics::PhysicCommand::init(*scn);
	const std::string script =
			"function on_create()\n"
			"  local wheels = {}\n"
			"  for i, x in ipairs({-1, 1, -1, 1}) do\n"
			"    wheels[i] = {attachment = {x, -0.25, i < 3 and -1 or 1}, radius = 0.4, driven = i > 2, steerable = i "
			"< 3}\n"
			"  end\n"
			"  done = physics.set_vehicle_wheels(entity_id, wheels, {engineTorque = 800, maxSteerAngle = 120})\n"
			"  count = physics.get_wheel_count(entity_id)\n"
			"  shared = physics.set_wheel(entity_id, 1, {brake = 0.25, steer = -0.5})\n"
			"  missing = physics.set_wheel(entity_id, 9, {brake = 0}) == false\n"
			"end\n";
	const std::vector<uint8_t> data(script.begin(), script.end());
	const ScriptInstance inst;
	inst.setScene(scn.get());
	ASSERT_TRUE(inst.createFromBuffer(data, "vehicle_wheels_test", static_cast<uint64_t>(rover.getUUID())));
	inst.onCreate();
	EXPECT_TRUE(inst.getPropertyBool("done").value_or(false));
	EXPECT_FLOAT_EQ(inst.getPropertyFloat("count").value_or(0.f), 4.f);
	const auto& vehicle = rover.getComponent<scene::component::WheeledVehicle>();
	EXPECT_FLOAT_EQ(vehicle.engineTorque, 800.f);
	EXPECT_FLOAT_EQ(vehicle.maxSteerAngle, 89.f);
	EXPECT_FLOAT_EQ(vehicle.wheels[3].attachment.z(), 1.f);
	EXPECT_TRUE(vehicle.wheels[3].driven);
	EXPECT_FALSE(vehicle.wheels[3].steerable);
	EXPECT_TRUE(inst.getPropertyBool("shared").value_or(false));
	EXPECT_TRUE(inst.getPropertyBool("missing").value_or(false));
	EXPECT_FLOAT_EQ(vehicle.wheels[0].brakeShare, 0.25f);
	EXPECT_FLOAT_EQ(vehicle.wheels[0].steerShare, -0.5f);
	physics::PhysicCommand::step(*scn);
	EXPECT_NE(rover.getComponent<scene::component::WheeledVehicle>().vehicleId, 0u);
	physics::PhysicCommand::destroy(*scn);
	core::Log::invalidate();
}

TEST(LuaBindings, transformWorldPositionTeleportsADynamicBody) {
	core::Log::init(core::Log::Level::Off);
	OWL_REQUIRE_MODULE(PHYSICS);
	const auto scn = mkShared<scene::Scene>();
	scn->getPhysicsSettings().gravity = {0.f, 0.f, 0.f};
	scn->getPhysicsSettings().interpolate = false;
	auto entity = scn->createEntity("Crate");
	auto& [body] = entity.addComponent<scene::component::PhysicBody>();
	body.type = scene::SceneBody::BodyType::Dynamic;
	body.dimension = scene::SceneBody::Dimension::Space;
	body.shape = scene::SceneBody::Shape::Sphere;
	body.colliderSize = {0.5f, 0.5f, 0.5f};
	physics::PhysicCommand::init(*scn);
	const std::string script = "function on_create()\n"
							   "  transform.set_world_position(entity_id, 40.0, 5.0, -3.0)\n"
							   "end\n";
	const std::vector<uint8_t> data(script.begin(), script.end());
	const ScriptInstance inst;
	inst.setScene(scn.get());
	ASSERT_TRUE(inst.createFromBuffer(data, "teleport_body_test", static_cast<uint64_t>(entity.getUUID())));
	inst.onCreate();
	for (int step = 0; step < 5; ++step) {
		physics::PhysicCommand::step(*scn);
		physics::PhysicCommand::writeFrameTransforms(*scn);
	}
	const auto position = scn->getEntityWorldPosition(entity);
	EXPECT_NEAR(position.x(), 40.0, 1e-3);
	EXPECT_NEAR(position.y(), 5.0, 1e-3);
	EXPECT_NEAR(position.z(), -3.0, 1e-3);
	physics::PhysicCommand::destroy(*scn);
	core::Log::invalidate();
}

TEST(LuaBindings, skyAndExposureCanBeSetFromAScript) {
	core::Log::init(core::Log::Level::Off);
	const auto scn = mkShared<scene::Scene>();
	auto entity = scn->createEntity("Sky");
	entity.addComponent<scene::component::Environment>();
	entity.addComponent<scene::component::Camera>();
	const std::string script = "ok_sky = false\nok_exposure = false\nsky = 0\nexposure = 0\nclamped = 0\n"
							   "function on_create()\n"
							   "  ok_sky = entity.set_environment_intensity(entity_id, 4000)\n"
							   "  ok_exposure = entity.set_camera_exposure(entity_id, -1.5)\n"
							   "  sky = entity.get_environment_intensity(entity_id)\n"
							   "  exposure = entity.get_camera_exposure(entity_id)\n"
							   "  entity.set_camera_exposure(entity_id, 100)\n"
							   "  clamped = entity.get_camera_exposure(entity_id)\n"
							   "end\n";
	const std::vector<uint8_t> data(script.begin(), script.end());
	const ScriptInstance inst;
	inst.setScene(scn.get());
	ASSERT_TRUE(inst.createFromBuffer(data, "sky_exposure_test", static_cast<uint64_t>(entity.getUUID())));
	inst.onCreate();
	EXPECT_TRUE(inst.getPropertyBool("ok_sky").value_or(false));
	EXPECT_TRUE(inst.getPropertyBool("ok_exposure").value_or(false));
	EXPECT_NEAR(inst.getPropertyFloat("sky").value_or(0), 4000.f, 1e-3f);
	EXPECT_NEAR(inst.getPropertyFloat("exposure").value_or(0), -1.5f, 1e-6f);
	EXPECT_NEAR(inst.getPropertyFloat("clamped").value_or(0), 16.f, 1e-6f);
	EXPECT_NEAR(entity.getComponent<scene::component::Environment>().intensity, 4000.f, 1e-3f);
	EXPECT_NEAR(entity.getComponent<scene::component::Camera>().camera.getPostProcess().exposure, 16.f, 1e-6f);
	core::Log::invalidate();
}

TEST(LuaBindings, soundControlOfAPlayback) {
	core::Log::init(core::Log::Level::Off);
	app::EngineContext context;
	context.getSound().init();
	const auto* backend = dynamic_cast<const sound::null::SoundAPI*>(context.getSound().getBackend());
	ASSERT_NE(backend, nullptr);
	const auto handle = context.getSound().play(context.getSound().createData(std::filesystem::path{}),
												sound::PlayParams{.loop = true});
	auto scn = mkShared<scene::Scene>();
	scn->setEngineContext(&context);
	const std::string script = "h = 0\n"
							   "function on_create()\n"
							   "  sound.set_pitch(h, 1.5)\n"
							   "  sound.set_position(h, 4.0, 5.0, 6.0)\n"
							   "  sound.set_filter(h, 0.5, 0.25, 2.0)\n"
							   "end\n";
	const std::vector<uint8_t> data(script.begin(), script.end());
	const ScriptInstance inst;
	inst.setScene(scn.get());
	ASSERT_TRUE(inst.createFromBuffer(data, "sound_control_test", 1));
	inst.setProperty("h", static_cast<int64_t>(handle));
	inst.onCreate();
	const auto* source = backend->getSource(handle);
	ASSERT_NE(source, nullptr);
	EXPECT_FLOAT_EQ(source->params.pitch, 1.5f);
	EXPECT_TRUE(source->params.spatial);
	EXPECT_FLOAT_EQ(source->params.position.x(), 4.f);
	EXPECT_FLOAT_EQ(source->params.position.z(), 6.f);
	EXPECT_FLOAT_EQ(source->params.filter.gain, 0.5f);
	EXPECT_FLOAT_EQ(source->params.filter.gainLow, 0.25f);
	// The gains are held in [0, 1].
	EXPECT_FLOAT_EQ(source->params.filter.gainHigh, 1.f);
	core::Log::invalidate();
}

TEST(LuaBindings, soundControlWithoutSoundSystem) {
	core::Log::init(core::Log::Level::Off);
	auto scn = mkShared<scene::Scene>();
	const std::string script = "done = false\n"
							   "function on_create()\n"
							   "  sound.set_pitch(7, 2.0)\n"
							   "  sound.set_position(7, 1, 2, 3)\n"
							   "  sound.set_filter(7, 1, 1, 0.1)\n"
							   "  done = true\n"
							   "end\n";
	const std::vector<uint8_t> data(script.begin(), script.end());
	const ScriptInstance inst;
	inst.setScene(scn.get());
	ASSERT_TRUE(inst.createFromBuffer(data, "sound_control_off_test", 1));
	inst.onCreate();
	EXPECT_TRUE(inst.getPropertyBool("done").value_or(false));
	core::Log::invalidate();
}

TEST(LuaBindings, entitySoundPlayAndStop) {
	core::Log::init(core::Log::Level::Off);
	app::EngineContext context;
	auto& audio = context.getSound();
	audio.init();
	auto stub = audio.createData(std::filesystem::path{});
	audio.getSoundLibrary().add("engine.wav", stub);
	const auto* backend = dynamic_cast<const sound::null::SoundAPI*>(audio.getBackend());
	ASSERT_NE(backend, nullptr);
	auto scn = mkShared<scene::Scene>();
	scn->setEngineContext(&context);
	auto entity = scn->createEntity("Engine");
	auto& source = entity.addComponent<scene::component::SoundSource>();
	source.sound.soundAsset = "engine.wav";
	source.sound.loop = true;
	const auto uuid = static_cast<uint64_t>(entity.getUUID());
	const std::string script = "played = 0\n"
							   "function on_create()\n"
							   "  played = entity.sound_play(entity_id)\n"
							   "end\n"
							   "function stop_it()\n"
							   "  entity.sound_stop(entity_id)\n"
							   "end\n";
	const std::vector<uint8_t> data(script.begin(), script.end());
	const ScriptInstance inst;
	inst.setScene(scn.get());
	ASSERT_TRUE(inst.createFromBuffer(data, "entity_sound_test", uuid));
	inst.onCreate();
	const auto played = static_cast<sound::SoundHandle>(inst.getPropertyInt("played").value_or(0));
	ASSERT_NE(played, sound::invalidSoundHandle);
	EXPECT_EQ(source.sound.runtimeHandle, played);
	EXPECT_NE(backend->getSource(played), nullptr);
	EXPECT_TRUE(inst.callFunction("stop_it"));
	EXPECT_EQ(source.sound.runtimeHandle, sound::invalidSoundHandle);
	EXPECT_EQ(backend->getSource(played), nullptr);
	core::Log::invalidate();
}
