/**
 * @file EntityGroupCommands_test.cpp
 * @author Silmaen
 * @date 15/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "UndoManager.h"
#include "commands/CommandRegistry.h"
#include "testHelper.h"

#include <scene/Entity.h>
#include <scene/Scene.h>
#include <scene/component/CircleRenderer.h>
#include <scene/component/Hierarchy.h>
#include <scene/component/Tag.h>

#include <gtest/gtest.h>

#include <cstddef>
#include <cstdint>
#include <format>
#include <string>
#include <variant>

using namespace owl;
using namespace owl::nest;
using namespace owl::nest::commands;

namespace {

OWL_DIAG_PUSH
OWL_DIAG_DISABLE_CLANG("-Wweak-vtables")
class EntityGroupCommandsTest : public ::testing::Test {
protected:
	void SetUp() override { core::Log::init(core::Log::Level::Off); }

	void TearDown() override { core::Log::invalidate(); }

	auto run(const std::string& iName, const CommandArgs& iArgs) -> expected<CommandResult, CommandFailure> {
		return m_registry.execute(iName, iArgs, m_scene, m_undo);
	}

	static auto idOf(const scene::Entity& iEntity) -> std::string {
		return std::format("{}", static_cast<uint64_t>(iEntity.getUUID()));
	}

	static auto argOf(const scene::Entity& iEntity) -> int64_t {
		return static_cast<int64_t>(static_cast<uint64_t>(iEntity.getUUID()));
	}

	static auto idsOf(const scene::Entity& iFirst, const scene::Entity& iSecond) -> std::string {
		return idOf(iFirst) + " " + idOf(iSecond);
	}

	[[nodiscard]] auto count() const -> size_t { return m_scene->view<scene::component::Tag>().size(); }

	CommandRegistry m_registry;
	shared<scene::Scene> m_scene = mkShared<scene::Scene>();
	SceneUndoManager m_undo;
};
OWL_DIAG_POP

}// namespace

TEST_F(EntityGroupCommandsTest, DeclaresTheGroupCommands) {
	for (const auto* name: {"entity.delete_many", "entity.reparent_many", "entity.copy", "entity.paste"}) {
		const auto* spec = m_registry.find(name);
		ASSERT_NE(spec, nullptr) << name;
		EXPECT_FALSE(spec->description.empty()) << name;
	}
}

TEST_F(EntityGroupCommandsTest, DeleteManyIsOneUndoStep) {
	const auto a = m_scene->createEntity("A");
	const auto b = m_scene->createEntity("B");
	const auto c = m_scene->createEntity("C");
	// The handles of deleted entities are invalid: their UUIDs find the restored ones.
	const auto idA = a.getUUID();
	const auto idC = c.getUUID();
	const auto result = run("entity.delete_many", {{"entities", idsOf(a, c)}});
	ASSERT_TRUE(result.has_value());
	EXPECT_EQ(std::get<int64_t>(result->data.at("count")), 2);
	EXPECT_EQ(count(), 1u);
	EXPECT_TRUE(m_scene->findEntityByUUID(b.getUUID()));

	m_undo.undo(*m_scene);
	EXPECT_EQ(count(), 3u);
	EXPECT_TRUE(m_scene->findEntityByUUID(idA));
	EXPECT_TRUE(m_scene->findEntityByUUID(idC));
	EXPECT_FALSE(m_undo.canUndo());

	m_undo.redo(*m_scene);
	EXPECT_EQ(count(), 1u);
}

TEST_F(EntityGroupCommandsTest, DeleteManyOfAParentAndItsChildKeepsTheHierarchyOnUndo) {
	const auto parent = m_scene->createEntity("Parent");
	const auto child = m_scene->createEntity("Child");
	m_scene->setParent(child, parent);
	const auto parentId = parent.getUUID();
	const auto childId = child.getUUID();
	ASSERT_TRUE(run("entity.delete_many", {{"entities", idsOf(parent, child)}}).has_value());
	EXPECT_EQ(count(), 0u);

	m_undo.undo(*m_scene);
	ASSERT_EQ(count(), 2u);
	const auto restored = m_scene->findEntityByUUID(childId);
	ASSERT_TRUE(restored);
	EXPECT_EQ(restored.getComponent<scene::component::Hierarchy>().parentId, parentId);
}

TEST_F(EntityGroupCommandsTest, DeleteManyWithChildrenTakesTheBranches) {
	const auto parent = m_scene->createEntity("Parent");
	const auto child = m_scene->createEntity("Child");
	m_scene->setParent(child, parent);
	const auto other = m_scene->createEntity("Other");
	ASSERT_TRUE(run("entity.delete_many", {{"entities", idsOf(parent, child)}, {"children", true}}).has_value());
	EXPECT_EQ(count(), 1u);
	EXPECT_TRUE(m_scene->findEntityByUUID(other.getUUID()));
	m_undo.undo(*m_scene);
	EXPECT_EQ(count(), 3u);
}

TEST_F(EntityGroupCommandsTest, DeleteManyRefusesAnUnknownEntity) {
	const auto a = m_scene->createEntity("A");
	const auto failed = run("entity.delete_many", {{"entities", idOf(a) + " 424242"}});
	ASSERT_FALSE(failed.has_value());
	EXPECT_EQ(failed.error().error, CommandError::UnknownEntity);
	EXPECT_EQ(count(), 1u);
	EXPECT_FALSE(m_undo.canUndo());
}

TEST_F(EntityGroupCommandsTest, ReparentManyMovesTheGroupInOneStep) {
	const auto parent = m_scene->createEntity("Parent");
	const auto a = m_scene->createEntity("A");
	const auto b = m_scene->createEntity("B");
	ASSERT_TRUE(run("entity.reparent_many", {{"entities", idsOf(a, b)}, {"parent", argOf(parent)}}).has_value());
	EXPECT_EQ(a.getComponent<scene::component::Hierarchy>().parentId, parent.getUUID());
	EXPECT_EQ(b.getComponent<scene::component::Hierarchy>().parentId, parent.getUUID());

	m_undo.undo(*m_scene);
	EXPECT_EQ(a.getComponent<scene::component::Hierarchy>().parentId, core::UUID{0});
	EXPECT_EQ(b.getComponent<scene::component::Hierarchy>().parentId, core::UUID{0});
	EXPECT_FALSE(m_undo.canUndo());

	m_undo.redo(*m_scene);
	EXPECT_EQ(a.getComponent<scene::component::Hierarchy>().parentId, parent.getUUID());
}

TEST_F(EntityGroupCommandsTest, ReparentManyWithoutParentMovesToTheRoot) {
	const auto parent = m_scene->createEntity("Parent");
	const auto a = m_scene->createEntity("A");
	const auto b = m_scene->createEntity("B");
	m_scene->setParent(a, parent);
	m_scene->setParent(b, parent);
	ASSERT_TRUE(run("entity.reparent_many", {{"entities", idsOf(a, b)}}).has_value());
	EXPECT_EQ(a.getComponent<scene::component::Hierarchy>().parentId, core::UUID{0});
	EXPECT_EQ(b.getComponent<scene::component::Hierarchy>().parentId, core::UUID{0});
	EXPECT_FALSE(run("entity.reparent_many", {{"entities", idsOf(a, b)}}).has_value());
}

TEST_F(EntityGroupCommandsTest, ReparentManyRefusesADescendantAsParent) {
	const auto parent = m_scene->createEntity("Parent");
	const auto child = m_scene->createEntity("Child");
	m_scene->setParent(child, parent);
	const auto failed = run("entity.reparent_many", {{"entities", idOf(parent)}, {"parent", argOf(child)}});
	ASSERT_FALSE(failed.has_value());
	EXPECT_EQ(failed.error().error, CommandError::NotApplicable);
}

TEST_F(EntityGroupCommandsTest, CopyDoesNotChangeTheScene) {
	const auto a = m_scene->createEntity("A");
	const auto result = run("entity.copy", {{"entities", idOf(a)}});
	ASSERT_TRUE(result.has_value());
	EXPECT_NE(std::get<std::string>(result->data.at("text")).find("OwlCopy"), std::string::npos);
	EXPECT_EQ(count(), 1u);
	EXPECT_FALSE(m_undo.canUndo());
}

TEST_F(EntityGroupCommandsTest, PasteRecreatesTheBranchWithNewUuidsInOneStep) {
	auto parent = m_scene->createEntity("Parent");
	parent.addComponent<scene::component::CircleRenderer>().thickness = 0.4f;
	const auto child = m_scene->createEntity("Child");
	m_scene->setParent(child, parent);
	const auto other = m_scene->createEntity("Other");
	const auto copied = run("entity.copy", {{"entities", idsOf(parent, other)}});
	ASSERT_TRUE(copied.has_value());
	const auto text = std::get<std::string>(copied->data.at("text"));

	const auto pasted = run("entity.paste", {{"text", text}});
	ASSERT_TRUE(pasted.has_value());
	EXPECT_EQ(std::get<int64_t>(pasted->data.at("count")), 2);
	EXPECT_EQ(count(), 6u);
	const auto root = m_scene->findEntityByUUID(pasted->entity);
	ASSERT_TRUE(root);
	EXPECT_NE(root.getUUID(), parent.getUUID());
	EXPECT_EQ(root.getName(), "Parent");
	EXPECT_FLOAT_EQ(root.getComponent<scene::component::CircleRenderer>().thickness, 0.4f);
	ASSERT_EQ(m_scene->getChildren(root).size(), 1u);
	EXPECT_NE(m_scene->getChildren(root).front().getUUID(), child.getUUID());

	m_undo.undo(*m_scene);
	EXPECT_EQ(count(), 3u);
	m_undo.redo(*m_scene);
	EXPECT_EQ(count(), 6u);
}

TEST_F(EntityGroupCommandsTest, PasteUnderAParent) {
	const auto a = m_scene->createEntity("A");
	const auto holder = m_scene->createEntity("Holder");
	const auto copied = run("entity.copy", {{"entities", idOf(a)}});
	ASSERT_TRUE(copied.has_value());
	const auto pasted =
			run("entity.paste", {{"text", std::get<std::string>(copied->data.at("text"))},
								 {"parent", static_cast<int64_t>(static_cast<uint64_t>(holder.getUUID()))}});
	ASSERT_TRUE(pasted.has_value());
	const auto root = m_scene->findEntityByUUID(pasted->entity);
	ASSERT_TRUE(root);
	EXPECT_EQ(root.getComponent<scene::component::Hierarchy>().parentId, holder.getUUID());
}

TEST_F(EntityGroupCommandsTest, PasteRefusesTextThatIsNotACopy) {
	const auto failed = run("entity.paste", {{"text", "hello"}});
	ASSERT_FALSE(failed.has_value());
	EXPECT_EQ(failed.error().error, CommandError::InvalidArgument);
	EXPECT_EQ(count(), 0u);
}
