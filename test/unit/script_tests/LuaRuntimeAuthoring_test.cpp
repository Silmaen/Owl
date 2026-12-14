/**
 * @file LuaRuntimeAuthoring_test.cpp
 * @author Silmaen
 * @date 13/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "testHelper.h"

#include <core/Core.h>
#include <core/Log.h>
#include <scene/Entity.h>
#include <scene/SaveManager.h>
#include <scene/Scene.h>
#include <scene/component/Hierarchy.h>
#include <scene/component/MeshSockets.h>
#include <scene/component/Persistent.h>
#include <scene/component/Polyline.h>
#include <scene/component/Transform.h>
#include <script/ScriptInstance.h>

#include <cstdint>
#include <string>
#include <vector>

using namespace owl;
using namespace owl::script;

namespace {
auto runOnCreate(const shared<scene::Scene>& iScene, const scene::Entity& iEntity, const std::string& iScript)
		-> uniq<ScriptInstance> {
	auto instance = mkUniq<ScriptInstance>();
	instance->setScene(iScene.get());
	const std::vector<uint8_t> data(iScript.begin(), iScript.end());
	if (!instance->createFromBuffer(data, "authoring_test", static_cast<uint64_t>(iEntity.getUUID())))
		return nullptr;
	instance->onCreate();
	return instance;
}
}// namespace

TEST(LuaRuntimeAuthoring, SetPersistentAddsAndSwitchesTheComponent) {
	core::Log::init(core::Log::Level::Off);
	const auto scn = mkShared<scene::Scene>();
	const auto hero = scn->createEntity("Hero");
	const auto instance = runOnCreate(scn, hero,
									  "before = true\nafter = false\noff = true\n"
									  "function on_create()\n"
									  "  before = entity.is_persistent(entity_id)\n"
									  "  entity.set_persistent(entity_id, true)\n"
									  "  after = entity.is_persistent(entity_id)\n"
									  "  entity.set_persistent(entity_id, false)\n"
									  "  off = entity.is_persistent(entity_id)\n"
									  "end\n");
	ASSERT_NE(instance, nullptr);
	EXPECT_FALSE(instance->getPropertyBool("before").value_or(true));
	EXPECT_TRUE(instance->getPropertyBool("after").value_or(false));
	EXPECT_FALSE(instance->getPropertyBool("off").value_or(true));
	ASSERT_TRUE(hero.hasComponent<scene::component::Persistent>());
	EXPECT_FALSE(hero.getComponent<scene::component::Persistent>().enabled);
	core::Log::invalidate();
}

TEST(LuaRuntimeAuthoring, WritePrefabListsAndSpawnsItBack) {
	core::Log::init(core::Log::Level::Off);
	scene::SaveManager::setGameName("OwlLuaPrefabTest");
	const auto scn = mkShared<scene::Scene>();
	const auto tower = scn->createEntity("Tower");
	const auto instance = runOnCreate(scn, tower,
									  "path = ''\nbad = 'x'\ncount = 0\nlisted = ''\nspawned = 0\ndeleted = false\n"
									  "function on_create()\n"
									  "  path = save.write_prefab(entity_id, 'my_tower')\n"
									  "  bad = save.write_prefab(entity_id, '../escape') or 'refused'\n"
									  "  local list = save.list_prefabs()\n"
									  "  count = #list\n"
									  "  listed = list[1].path\n"
									  "  spawned = scene.spawn_prefab(path, 5, 0, 0)\n"
									  "  deleted = save.delete_prefab('my_tower')\n"
									  "end\n");
	ASSERT_NE(instance, nullptr);
	EXPECT_EQ(instance->getPropertyString("path").value_or(""), "user://prefabs/my_tower.owlprefab");
	EXPECT_EQ(instance->getPropertyString("bad").value_or(""), "refused");
	EXPECT_EQ(instance->getPropertyInt("count").value_or(0), 1);
	EXPECT_EQ(instance->getPropertyString("listed").value_or(""), "user://prefabs/my_tower.owlprefab");
	EXPECT_NE(instance->getPropertyInt("spawned").value_or(0), 0);
	EXPECT_TRUE(instance->getPropertyBool("deleted").value_or(false));
	EXPECT_EQ(scn->getEntityCount(), 2u);
	scene::SaveManager::setGameName("");
	core::Log::invalidate();
}

TEST(LuaRuntimeAuthoring, PolylinePointsAreRewrittenWithoutAllocating) {
	core::Log::init(core::Log::Level::Off);
	const auto scn = mkShared<scene::Scene>();
	auto path = scn->createEntity("Path");
	path.addComponent<scene::component::Polyline>();
	const auto instance = runOnCreate(scn, path,
									  "count = 0\nx = 0\nfar = 0\nmissing = true\n"
									  "local coords = {}\n"
									  "function on_create()\n"
									  "  for i = 0, 299 do\n"
									  "    coords[i * 3 + 1] = 1.0e7 + i\n"
									  "    coords[i * 3 + 2] = 0\n"
									  "    coords[i * 3 + 3] = 0.5\n"
									  "  end\n"
									  "  polyline.set_points(entity_id, coords)\n"
									  "  polyline.set_point(entity_id, 2, 1.0e7 + 0.25, 1, 2)\n"
									  "  polyline.set_point(entity_id, 301, 0, 0, 0)\n"
									  "  count = polyline.get_count(entity_id)\n"
									  "  x = polyline.get_point(entity_id, 2)\n"
									  "  far = polyline.get_point(entity_id, 300)\n"
									  "  missing = polyline.set_point(entity_id, 400, 0, 0, 0)\n"
									  "  polyline.set_color(entity_id, 1, 0, 0)\n"
									  "  polyline.set_width(entity_id, 2, true)\n"
									  "  polyline.set_closed(entity_id, true)\n"
									  "end\n"
									  "function on_update(dt)\n"
									  "  coords[1] = coords[1] + 1\n"
									  "  polyline.set_points(entity_id, coords)\n"
									  "end\n");
	ASSERT_NE(instance, nullptr);
	EXPECT_EQ(instance->getPropertyInt("count").value_or(0), 301);
	const auto& line = path.getComponent<scene::component::Polyline>();
	ASSERT_EQ(line.points.size(), 301u);
	EXPECT_DOUBLE_EQ(line.points[1].x(), 1.0e7 + 0.25);
	EXPECT_DOUBLE_EQ(line.points[299].x(), 1.0e7 + 299.0);
	EXPECT_FALSE(instance->getPropertyBool("missing").value_or(true));
	EXPECT_FLOAT_EQ(line.color.y(), 0.f);
	EXPECT_FLOAT_EQ(line.width, 2.f);
	EXPECT_TRUE(line.screenWidth);
	EXPECT_TRUE(line.closed);
	// Rewriting the points each frame keeps the storage of the line.
	const auto* storage = line.points.data();
	instance->onUpdate(0.016f);
	instance->onUpdate(0.016f);
	EXPECT_EQ(line.points.data(), storage);
	EXPECT_EQ(line.points.size(), 300u);
	EXPECT_DOUBLE_EQ(line.points[0].x(), 1.0e7 + 2.0);
	core::Log::invalidate();
}

TEST(LuaRuntimeAuthoring, ScriptSnapsAnEntityOnTheSocketOfAnother) {
	core::Log::init(core::Log::Level::Off);
	const auto scn = mkShared<scene::Scene>();
	auto dock = scn->createEntity("Dock");
	dock.getComponent<scene::component::Transform>().transform.translation() = {10.f, 0.f, 0.f};
	scene::component::MeshSockets::Socket port{.name = "port", .bone = {}, .offset = {}};
	port.offset.translation() = {0.f, 2.f, 0.f};
	dock.addComponent<scene::component::MeshSockets>().sockets.push_back(port);
	auto pod = scn->createEntity("Pod");
	const auto instance = runOnCreate(scn, pod,
									  "snapped = false\nmissing = true\nsx = 0\n"
									  "function on_create()\n"
									  "  local dock = scene.find_entity('Dock')\n"
									  "  missing = socket.attach(entity_id, dock, 'nowhere')\n"
									  "  snapped = socket.attach(entity_id, dock, 'port')\n"
									  "  sx = socket.get_position(dock, 'port')\n"
									  "end\n");
	ASSERT_NE(instance, nullptr);
	EXPECT_FALSE(instance->getPropertyBool("missing").value_or(true));
	EXPECT_TRUE(instance->getPropertyBool("snapped").value_or(false));
	EXPECT_NEAR(instance->getPropertyFloat("sx").value_or(0.f), 10.f, 1e-4f);
	EXPECT_EQ(pod.getComponent<scene::component::Hierarchy>().parentId, dock.getUUID());
	EXPECT_NEAR(scn->getWorldTransform(pod).translation().y(), 2.f, 1e-4f);
	core::Log::invalidate();
}
