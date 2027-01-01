/**
 * @file ScriptBench.cpp
 * @author Silmaen
 * @date 05/10/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "cases/Cases.h"

#include <physics/PhysicCommand.h>
#include <scene/Entity.h>
#include <scene/component/components.h>
#include <script/ScriptEngine.h>
#include <script/ScriptInstance.h>

#include <cstddef>
#include <cstdint>
#include <format>
#include <map>
#include <string>
#include <tuple>
#include <utility>
#include <variant>
#include <vector>

namespace owl::bench {

namespace {

auto toBuffer(const std::string& iText) -> std::vector<uint8_t> { return {iText.begin(), iText.end()}; }

const std::string g_EmptyScript = "function on_update(dt)\nend\n";
const std::string g_MoveScript = "function on_update(dt)\n"
								 "  local x, y, z = transform.get_position(entity_id)\n"
								 "  transform.set_position(entity_id, x + dt, y, z)\n"
								 "end\n";
const std::string g_ArithScript = "function on_update(dt)\n"
								  "  local s = 0\n"
								  "  for i = 1, 100 do s = s + i * dt end\n"
								  "  acc = s\n"
								  "end\n";

void runInstances(Runner& ioRunner, const shared<scene::Scene>& iScene) {
	const auto entities = iScene->getAllEntities();
	const auto uuid = static_cast<uint64_t>(entities.front().getUUID());
	const auto emptyBuffer = toBuffer(g_EmptyScript);
	ioRunner.measure("script/create_instance/empty_script", 1, [&]() -> void {
		const script::ScriptInstance inst;
		inst.setScene(iScene.get());
		doNotOptimize(inst.createFromBuffer(emptyBuffer, "bench_empty", uuid));
	});
	if (ioRunner.wants("script/memory")) {
		std::vector<script::ScriptInstance> pool(1000);
		const size_t before = allocatedBytes();
		for (auto& inst: pool) {
			inst.setScene(iScene.get());
			doNotOptimize(inst.createFromBuffer(emptyBuffer, "bench_empty", uuid));
		}
		ioRunner.metric("script/memory/bytes_per_instance", static_cast<double>(allocatedBytes() - before) / 1000.0,
						"B/instance (lua_State + bindings)");
	}
	for (const auto& [label, source]: {std::pair{"empty", &g_EmptyScript}, std::pair{"get_set_position", &g_MoveScript},
									   std::pair{"arith_100", &g_ArithScript}}) {
		const auto buffer = toBuffer(*source);
		const script::ScriptInstance single;
		single.setScene(iScene.get());
		std::ignore = single.createFromBuffer(buffer, label, uuid);
		ioRunner.measure(std::format("script/on_update/{}/1_instance", label), 1,
						 [&]() -> void { single.onUpdate(0.016f); });
		const script::ScriptInstance unbounded;
		unbounded.setScene(iScene.get());
		unbounded.setQuotas({.memoryBytes = 0, .timePerCallMs = 0});
		std::ignore = unbounded.createFromBuffer(buffer, label, uuid);
		ioRunner.measure(std::format("script/on_update/{}/1_instance_no_quota", label), 1,
						 [&]() -> void { unbounded.onUpdate(0.016f); });
		if (!ioRunner.wants(std::format("script/on_update/{}/1000_instances", label)))
			continue;
		std::vector<script::ScriptInstance> pool(1000);
		for (size_t i = 0; i < pool.size(); ++i) {
			pool[i].setScene(iScene.get());
			std::ignore = pool[i].createFromBuffer(buffer, label, static_cast<uint64_t>(entities[i].getUUID()));
		}
		ioRunner.measure(std::format("script/on_update/{}/1000_instances", label), pool.size(), [&]() -> void {
			for (const auto& inst: pool) inst.onUpdate(0.016f);
		});
	}
}


// Per-part aerodynamics of an assembly in Lua: one call per part and value, against one read and one write per frame.
const std::string g_PerPartAeroScript = "local parts = nil\n"
										"function on_update(dt)\n"
										"  parts = parts or physics.get_parts(entity_id)\n"
										"  for i = 1, #parts do\n"
										"    local p = parts[i]\n"
										"    local x, y, z = transform.get_world_position(p)\n"
										"    local vx, vy, vz = physics.get_velocity(p)\n"
										"    local rho = physics.get_atmosphere(x, y, z) or 0\n"
										"    local wx, wy, wz = physics.get_wind(x, y, z)\n"
										"    local q = rho * ((vx - wx) ^ 2 + (vy - wy) ^ 2 + (vz - wz) ^ 2)\n"
										"    physics.add_force_at_world(p, 0, q * 0.001, 0, x, y, z)\n"
										"  end\n"
										"end\n";
const std::string g_BatchAeroScript =
		"local s, fx, fy, fz = nil, {}, {}, {}\n"
		"function on_update(dt)\n"
		"  s = physics.read_parts(entity_id, s, true)\n"
		"  local vx, vy, vz, rho = s.vx, s.vy, s.vz, s.density\n"
		"  local wx, wy, wz = s.wind_x, s.wind_y, s.wind_z\n"
		"  for i = 1, s.count do\n"
		"    local q = rho[i] * ((vx[i] - wx[i]) ^ 2 + (vy[i] - wy[i]) ^ 2 + (vz[i] - wz[i]) ^ 2)\n"
		"    fx[i], fy[i], fz[i] = 0, q * 0.001, 0\n"
		"  end\n"
		"  physics.add_part_forces(entity_id, fx, fy, fz)\n"
		"end\n";

// The same without the air: the pose and the velocity of each part, a force at each part.
const std::string g_PerPartPoseScript = "local parts = nil\n"
										"function on_update(dt)\n"
										"  parts = parts or physics.get_parts(entity_id)\n"
										"  for i = 1, #parts do\n"
										"    local p = parts[i]\n"
										"    local x, y, z = transform.get_world_position(p)\n"
										"    local vx, vy, vz = physics.get_velocity(p)\n"
										"    physics.add_force_at_world(p, 0, -vy * 0.01, 0, x, y, z)\n"
										"  end\n"
										"end\n";
const std::string g_BatchPoseScript = "local s, fx, fy, fz = nil, {}, {}, {}\n"
									  "function on_update(dt)\n"
									  "  s = physics.read_parts(entity_id, s)\n"
									  "  local vy = s.vy\n"
									  "  for i = 1, s.count do\n"
									  "    fx[i], fy[i], fz[i] = 0, -vy[i] * 0.01, 0\n"
									  "  end\n"
									  "  physics.add_part_forces(entity_id, fx, fy, fz)\n"
									  "end\n";

constexpr uint32_t g_AssemblyParts = 500;

// A hull and 499 parts in the air of a large world, its physics running.
auto makeAeroScene() -> std::pair<shared<scene::Scene>, scene::Entity> {
	auto scn = mkShared<scene::Scene>();
	auto planet = scn->createEntity("planet");
	planet.addComponent<scene::component::WorldPosition>().position = {0.0, -100'000.0, 0.0};
	auto& source = planet.addComponent<scene::component::GravitySource>();
	source.strength = 0.f;
	source.radius = 100'000.f;
	auto& air = planet.addComponent<scene::component::Atmosphere>();
	air.surfaceDensity = 1.2f;
	air.height = 50'000.f;
	const auto addBody = [&scn](const math::vec3f& iPlace) -> scene::Entity {
		auto entity = scn->createEntity("part");
		entity.getComponent<scene::component::Transform>().transform.translation() = iPlace;
		auto& [body] = entity.addComponent<scene::component::PhysicBody>();
		body.type = scene::SceneBody::BodyType::Dynamic;
		body.dimension = scene::SceneBody::Dimension::Space;
		body.colliderSize = {0.5f, 0.5f, 0.5f};
		return entity;
	};
	auto hull = addBody({0.f, 1000.f, 0.f});
	for (uint32_t p = 1; p < g_AssemblyParts; ++p) {
		auto part = addBody({0.5f * static_cast<float>(p % 10), 1000.5f + 0.5f * static_cast<float>(p / 100),
							 0.5f * static_cast<float>((p / 10) % 10)});
		part.getComponent<scene::component::PhysicBody>().body.part = true;
		scn->setParent(part, hull);
	}
	physics::PhysicCommand::init(*scn);
	physics::PhysicCommand::setVelocity3D(hull, {30.f, 0.f, 5.f});
	return {scn, hull};
}

void runAssemblyScripts(Runner& ioRunner) {
	if (!ioRunner.wants("script/assembly"))
		return;
	const auto [scn, hull] = makeAeroScene();
	const auto uuid = static_cast<uint64_t>(hull.getUUID());
	for (const auto& [label, source]:
		 {std::pair{"aero_per_part", &g_PerPartAeroScript}, std::pair{"aero_batch", &g_BatchAeroScript},
		  std::pair{"pose_per_part", &g_PerPartPoseScript}, std::pair{"pose_batch", &g_BatchPoseScript}}) {
		const auto name = std::format("script/assembly/{}/{}_parts", label, g_AssemblyParts);
		if (!ioRunner.wants(name))
			continue;
		const script::ScriptInstance inst;
		inst.setScene(scn.get());
		inst.setQuotas({.memoryBytes = 0, .timePerCallMs = 0});
		std::ignore = inst.createFromBuffer(toBuffer(*source), label, uuid);
		ioRunner.measure(name, g_AssemblyParts, [&]() -> void { inst.onUpdate(0.016f); });
	}
	physics::PhysicCommand::destroy(*scn);
}

// An engine field and a YAML field, read and written each frame by the plain calls, then by a handle bound once.
const std::string g_EnginePlainScript = R"(function on_update(dt)
  local s = entity.get_field(entity_id, "GravitySource", "strength")
  entity.set_field(entity_id, "GravitySource", "strength", s + dt)
end
)";
const std::string g_EngineBoundScript = R"(local h = nil
function on_create()
  h = entity.bind_field(entity_id, "GravitySource", "strength")
end
function on_update(dt)
  entity.write_bound(h, entity.read_bound(h) + dt)
end
)";
const std::string g_YamlPlainScript = R"(function on_update(dt)
  local b = entity.get_field(entity_id, "ParticleEmitter", "playOnStart")
  entity.set_field(entity_id, "ParticleEmitter", "playOnStart", not b)
end
)";
const std::string g_YamlBoundScript = R"(local h = nil
function on_create()
  h = entity.bind_field(entity_id, "ParticleEmitter", "playOnStart")
end
function on_update(dt)
  entity.write_bound(h, not entity.read_bound(h))
end
)";

void runBoundFieldBenches(Runner& ioRunner) {
	if (!ioRunner.wants("script/bound_field"))
		return;
	auto scn = mkShared<scene::Scene>();
	auto body = scn->createEntity("body");
	body.addComponent<scene::component::GravitySource>();
	body.addComponent<scene::component::ParticleEmitter>();
	const auto uuid = static_cast<uint64_t>(body.getUUID());
	for (const auto& [label, source]:
		 {std::pair{"engine_plain", &g_EnginePlainScript}, std::pair{"engine_bound", &g_EngineBoundScript},
		  std::pair{"yaml_plain", &g_YamlPlainScript}, std::pair{"yaml_bound", &g_YamlBoundScript}}) {
		const auto name = std::format("script/bound_field/{}", label);
		if (!ioRunner.wants(name))
			continue;
		const script::ScriptInstance inst;
		inst.setScene(scn.get());
		inst.setQuotas({.memoryBytes = 0, .timePerCallMs = 0});
		std::ignore = inst.createFromBuffer(toBuffer(*source), label, uuid);
		inst.onCreate();
		ioRunner.measure(name, 1, [&]() -> void { inst.onUpdate(0.016f); });
	}
}

// 10 000 doubles handed to a host function and back each frame, copied as a list or written in place as a buffer.
constexpr uint32_t g_HostArrayLength = 10000;
const std::string g_HostListScript = "local values = nil\n"
									 "function on_create()\n"
									 "  values = {}\n"
									 "  for i = 1, 10000 do values[i] = i * 0.5 end\n"
									 "end\n"
									 "function on_update(dt)\n"
									 "  values = bench_host.scale_list{values = values}.values\n"
									 "end\n";
const std::string g_HostBufferScript = "local values = nil\n"
									   "function on_create()\n"
									   "  values = buffer.create(10000 * 8)\n"
									   "  for i = 0, 9999 do buffer.writef64(values, i * 8, (i + 1) * 0.5) end\n"
									   "end\n"
									   "function on_update(dt)\n"
									   "  bench_host.scale_buffer{values = values}\n"
									   "end\n";

void runHostArrayBenches(Runner& ioRunner) {
	if (!ioRunner.wants("script/host_array"))
		return;
	script::ScriptEngine::registerHostFunction(
			"bench_host.scale_list", [](const std::map<std::string, script::HostValue>& iArgs) -> script::HostResult {
				auto values = std::get<std::vector<double>>(iArgs.at("values"));
				for (auto& value: values) value = value * 0.5 + 1.0;
				return {.ok = true, .error = {}, .fields = {{"values", values}}};
			});
	script::ScriptEngine::registerHostFunction(
			"bench_host.scale_buffer", [](const std::map<std::string, script::HostValue>& iArgs) -> script::HostResult {
				const auto values = script::asBufferSpan<double>(iArgs.at("values"));
				if (!values)
					return {.ok = false, .error = "values: not a buffer of doubles", .fields = {}};
				for (auto& value: *values) value = value * 0.5 + 1.0;
				return {.ok = true, .error = {}, .fields = {}};
			});
	auto scn = mkShared<scene::Scene>();
	const auto uuid = static_cast<uint64_t>(scn->createEntity("host_array").getUUID());
	const auto variants = {std::pair{"list", &g_HostListScript}, std::pair{"buffer", &g_HostBufferScript}};
	for (const auto& [label, source]: variants) {
		const auto name = std::format("script/host_array/{}_{}", label, g_HostArrayLength);
		if (!ioRunner.wants(name))
			continue;
		const script::ScriptInstance inst;
		inst.setScene(scn.get());
		inst.setQuotas({.memoryBytes = 0, .timePerCallMs = 0});
		std::ignore = inst.createFromBuffer(toBuffer(*source), label, uuid);
		inst.onCreate();
		ioRunner.measure(name, g_HostArrayLength, [&]() -> void { inst.onUpdate(0.016f); });
	}
	script::ScriptEngine::unregisterHostFunction("bench_host.scale_list");
	script::ScriptEngine::unregisterHostFunction("bench_host.scale_buffer");
}

}// namespace

void runScriptBenches(Runner& ioRunner) {
	if (!ioRunner.wants("script"))
		return;
	const auto scn = makeSpriteScene(10000, Shape::Flat);
	runInstances(ioRunner, scn);
	runAssemblyScripts(ioRunner);
	runBoundFieldBenches(ioRunner);
	runHostArrayBenches(ioRunner);
}

}// namespace owl::bench
