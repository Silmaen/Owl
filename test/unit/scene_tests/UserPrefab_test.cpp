/**
 * @file UserPrefab_test.cpp
 * @author Silmaen
 * @date 13/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "testHelper.h"

#include <core/Log.h>
#include <scene/Entity.h>
#include <scene/PrefabSerializer.h>
#include <scene/SaveManager.h>
#include <scene/Scene.h>
#include <scene/component/EntityLink.h>
#include <scene/component/Hierarchy.h>
#include <scene/component/PrefabLink.h>
#include <scene/component/Transform.h>

#include <algorithm>
#include <string>
#include <tuple>
#include <vector>

using namespace owl;
using namespace owl::scene;

namespace {
struct UserPrefabFixture : testing::Test {
	void SetUp() override {
		core::Log::init(core::Log::Level::Off);
		SaveManager::setGameName("OwlUserPrefabTest");
		for (const auto& name: SaveManager::listPrefabs()) std::ignore = SaveManager::deletePrefab(name);
	}
	void TearDown() override {
		for (const auto& name: SaveManager::listPrefabs()) std::ignore = SaveManager::deletePrefab(name);
		SaveManager::setGameName("");
		core::Log::invalidate();
	}
};
}// namespace

TEST(UserPrefab, NamesStayInsideThePrefabDirectory) {
	EXPECT_TRUE(SaveManager::isValidPrefabName("tower_2-b"));
	EXPECT_FALSE(SaveManager::isValidPrefabName(""));
	EXPECT_FALSE(SaveManager::isValidPrefabName("../saves/save_1"));
	EXPECT_FALSE(SaveManager::isValidPrefabName("a/b"));
	EXPECT_FALSE(SaveManager::isValidPrefabName("dot.name"));
	EXPECT_FALSE(SaveManager::isValidPrefabName(std::string(65, 'a')));
	EXPECT_TRUE(SaveManager::isUserPrefabPath("user://prefabs/tower.owlprefab"));
	EXPECT_FALSE(SaveManager::isUserPrefabPath("prefabs/tower.owlprefab"));
	EXPECT_FALSE(SaveManager::readUserPrefab("user://prefabs/../saves/save_1").has_value());
}

TEST_F(UserPrefabFixture, WrittenSubtreeSpawnsBackAtItsWorldPlace) {
	const auto running = mkShared<Scene>();
	auto base = running->createEntity("Base");
	base.getComponent<component::Transform>().transform.translation() = {10.f, 0.f, 0.f};
	auto tower = running->createEntity("Tower");
	running->setParent(tower, base);
	tower.getComponent<component::Transform>().transform.translation() = {1.f, 2.f, 0.f};
	auto gun = running->createEntity("Gun");
	running->setParent(gun, tower);
	auto& link = tower.addComponent<component::EntityLink>();
	link.linkedEntityId = gun.getUUID();
	link.linkedEntityName = "Gun";

	const auto path = SaveManager::writePrefab(tower, *running, "tower");
	ASSERT_TRUE(path.has_value());
	EXPECT_EQ(*path, "user://prefabs/tower.owlprefab");
	EXPECT_EQ(SaveManager::listPrefabs(), std::vector<std::string>{"tower"});
	EXPECT_FALSE(SaveManager::writePrefab(tower, *running, "bad name").has_value());

	const auto text = SaveManager::readUserPrefab(*path);
	ASSERT_TRUE(text.has_value());
	const auto level = mkShared<Scene>();
	const auto root = PrefabSerializer::instantiateFromString(*text, *level, *path);
	ASSERT_TRUE(root);
	EXPECT_EQ(root.getName(), "Tower");
	EXPECT_EQ(root.getComponent<component::Hierarchy>().parentId, core::UUID{0});
	EXPECT_NEAR(root.getComponent<component::Transform>().transform.translation().x(), 11.f, 1e-5f);
	const auto children = level->getChildren(root);
	ASSERT_EQ(children.size(), 1u);
	EXPECT_EQ(children.front().getName(), "Gun");
	// The link between members points at the copy.
	EXPECT_EQ(root.getComponent<component::EntityLink>().linkedEntityId, children.front().getUUID());
	EXPECT_EQ(root.getComponent<component::PrefabLink>().prefabAssetPath, *path);

	EXPECT_TRUE(SaveManager::deletePrefab("tower"));
	EXPECT_FALSE(SaveManager::deletePrefab("tower"));
	EXPECT_TRUE(SaveManager::listPrefabs().empty());
}

TEST_F(UserPrefabFixture, AnInstanceIsWrittenWithoutItsPrefabLink) {
	const auto running = mkShared<Scene>();
	auto crate = running->createEntity("Crate");
	crate.addComponent<component::PrefabLink>().prefabAssetPath = "prefabs/crate.owlprefab";
	ASSERT_TRUE(SaveManager::writePrefab(crate, *running, "crate").has_value());
	const auto text = SaveManager::readUserPrefab("user://prefabs/crate");
	ASSERT_TRUE(text.has_value());
	const auto level = mkShared<Scene>();
	const auto root = PrefabSerializer::instantiateFromString(*text, *level, "user://prefabs/crate.owlprefab");
	ASSERT_TRUE(root);
	EXPECT_EQ(root.getComponent<component::PrefabLink>().prefabAssetPath, "user://prefabs/crate.owlprefab");
	EXPECT_TRUE(root.getComponent<component::PrefabLink>().uuidMapping.size() == 1);
}
