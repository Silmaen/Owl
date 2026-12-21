/**
 * @file LuaHierarchy_test.cpp
 * @author Silmaen
 * @date 21/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "testHelper.h"

#include <core/Log.h>
#include <core/Timestep.h>
#include <scene/Entity.h>
#include <scene/PrefabSerializer.h>
#include <scene/Scene.h>
#include <scene/component/components.h>
#include <script/EntityHandle.h>
#include <script/ScriptInstance.h>

#include <chrono>
#include <cstdint>
#include <filesystem>
#include <format>
#include <fstream>
#include <string>
#include <system_error>
#include <tuple>
#include <vector>

using namespace owl;
using namespace owl::scene;

namespace {

class LuaHierarchy : public testing::Test {
protected:
	void SetUp() override {
		core::Log::init(core::Log::Level::Off);
		m_dir = std::filesystem::temp_directory_path() / "owl_lua_hierarchy_test";
		std::filesystem::remove_all(m_dir);
		std::filesystem::create_directories(m_dir);
		m_scene = mkShared<Scene>();
	}

	void TearDown() override {
		m_scene->onEndRuntime();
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
		EXPECT_TRUE(instance->createFromBuffer(data, "hierarchy_test", 0));
		instance->onCreate();
		return instance;
	}

	void step() const {
		core::Timestep timeStep;
		timeStep.forceUpdate(std::chrono::milliseconds(16));
		m_scene->onUpdateRuntime(timeStep, false);
	}

	std::filesystem::path m_dir;
	shared<Scene> m_scene;
};

auto luaId(const Entity& iEntity) -> int64_t {
	return static_cast<int64_t>(script::getEntityHandle(*iEntity.getScene(), iEntity));
}

}// namespace

TEST_F(LuaHierarchy, readsTheChildrenAndTheParent) {
	const auto root = m_scene->createEntity("Root");
	const auto first = m_scene->createEntity("First");
	const auto second = m_scene->createEntity("Second");
	m_scene->setParent(first, root);
	m_scene->setParent(second, root);
	const auto instance =
			run(std::format("local children = entity.get_children({0})\ncount = #children\n"
							"first = entity.get_name(children[1])\nsecond = entity.get_name(children[2])\n"
							"parent = entity.get_name(entity.get_parent({1}))\n"
							"root_parent = entity.get_parent({0}) == nil\n"
							"leaf_children = #entity.get_children({1})",
							luaId(root), luaId(first)));
	EXPECT_EQ(instance->getPropertyInt("count").value_or(0), 2);
	EXPECT_EQ(instance->getPropertyString("first").value_or(""), "First");
	EXPECT_EQ(instance->getPropertyString("second").value_or(""), "Second");
	EXPECT_EQ(instance->getPropertyString("parent").value_or(""), "Root");
	EXPECT_TRUE(instance->getPropertyBool("root_parent").value_or(false));
	EXPECT_EQ(instance->getPropertyInt("leaf_children").value_or(-1), 0);
}

TEST_F(LuaHierarchy, setParentKeepsTheWorldPlaceAndRefusesACycle) {
	auto root = m_scene->createEntity("Root");
	root.getComponent<component::Transform>().transform.translation() = {10.f, 0.f, 0.f};
	auto child = m_scene->createEntity("Child");
	child.getComponent<component::Transform>().transform.translation() = {3.f, 4.f, 0.f};
	const auto instance = run(std::format("moved = entity.set_parent({1}, {0})\ncycle = entity.set_parent({0}, {1})\n"
										  "itself = entity.set_parent({0}, {0})",
										  luaId(root), luaId(child)));
	EXPECT_TRUE(instance->getPropertyBool("moved").value_or(false));
	EXPECT_FALSE(instance->getPropertyBool("cycle").value_or(true));
	EXPECT_FALSE(instance->getPropertyBool("itself").value_or(true));
	EXPECT_EQ(child.getComponent<component::Hierarchy>().parentId, root.getUUID());
	EXPECT_EQ(root.getComponent<component::Hierarchy>().parentId, core::UUID{0});
	EXPECT_NEAR(child.getComponent<component::Transform>().transform.translation().x(), -7.f, 1e-4f);
	EXPECT_NEAR(m_scene->getWorldTransform(child).translation().x(), 3.f, 1e-4f);
	EXPECT_NEAR(m_scene->getWorldTransform(child).translation().y(), 4.f, 1e-4f);
	const auto again = run(std::format("unparented = entity.set_parent({})", luaId(child)));
	EXPECT_TRUE(again->getPropertyBool("unparented").value_or(false));
	EXPECT_EQ(child.getComponent<component::Hierarchy>().parentId, core::UUID{0});
	EXPECT_NEAR(child.getComponent<component::Transform>().transform.translation().x(), 3.f, 1e-4f);
}

TEST_F(LuaHierarchy, everyEntityOfASpawnedPrefabReachesTheSceneScript) {
	const auto source = mkShared<Scene>();
	const auto rocket = source->createEntity("Rocket");
	const auto tank = source->createEntity("Tank");
	const auto engine = source->createEntity("Engine");
	source->setParent(tank, rocket);
	source->setParent(engine, tank);
	const auto prefab = write("rocket.owlprefab", PrefabSerializer::serializeToString(rocket, *source, "Rocket"));
	auto camera = m_scene->createEntity("Camera");
	camera.addComponent<component::Camera>().primary = true;
	m_scene->getSceneScript().scriptPath = write("scene.lua", R"(
spawned = 0
names = ""
function on_entity_spawn(id, root_id)
    spawned = spawned + 1
    names = names .. entity.get_name(id) .. "<" .. entity.get_name(root_id) .. " "
    if id == root_id then
        attached = entity.set_parent(scene.find_entity("Camera"), root_id)
    end
end
)");
	m_scene->onStartRuntime();
	std::ignore = run(std::format("scene.spawn_prefab('{}', 5, 0, 0)", prefab));
	step();
	const auto* instance = m_scene->getSceneScript().instance.get();
	ASSERT_NE(instance, nullptr);
	EXPECT_EQ(instance->getPropertyInt("spawned").value_or(0), 3);
	EXPECT_EQ(instance->getPropertyString("names").value_or(""), "Rocket<Rocket Tank<Rocket Engine<Rocket ");
	EXPECT_TRUE(instance->getPropertyBool("attached").value_or(false));
	const auto parent = m_scene->findEntityByUUID(camera.getComponent<component::Hierarchy>().parentId);
	ASSERT_TRUE(parent);
	EXPECT_EQ(parent.getName(), "Rocket");
}
