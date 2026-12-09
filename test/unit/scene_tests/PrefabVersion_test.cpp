/**
 * @file PrefabVersion_test.cpp
 * @author Silmaen
 * @date 06/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "testHelper.h"
#include <core/Log.h>

#include <scene/Entity.h>
#include <scene/PrefabSerializer.h>
#include <scene/Scene.h>
#include <scene/SceneSerializer.h>
#include <scene/component/PrefabLink.h>
#include <scene/component/Transform.h>

#include <cstdint>
#include <filesystem>
#include <fstream>

using namespace owl;
using namespace owl::scene;

namespace {

class PrefabVersionTest : public testing::Test {
protected:
	void SetUp() override {
		core::Log::init(core::Log::Level::Off);
		m_dir = std::filesystem::temp_directory_path() / "owl_prefab_version";
		std::filesystem::create_directories(m_dir);
		m_file = m_dir / "crate.owlprefab";
	}

	void TearDown() override {
		std::filesystem::remove_all(m_dir);
		core::Log::invalidate();
	}

	[[nodiscard]] auto versionOnDisk() const -> uint32_t {
		const auto info = PrefabSerializer::readInfo(m_file);
		return info ? info->version : 0;
	}

	std::filesystem::path m_dir;
	std::filesystem::path m_file;
};

}// namespace

TEST_F(PrefabVersionTest, VersionGrowsOnlyWhenTheEntitiesChange) {
	Scene source;
	auto crate = source.createEntity("Crate");
	ASSERT_TRUE(PrefabSerializer::serialize(crate, source, m_file, "crate"));
	EXPECT_EQ(versionOnDisk(), 1U);
	ASSERT_TRUE(PrefabSerializer::serialize(crate, source, m_file, "crate"));
	EXPECT_EQ(versionOnDisk(), 1U);
	crate.getComponent<component::Transform>().transform.translation().x() = 4.f;
	ASSERT_TRUE(PrefabSerializer::serialize(crate, source, m_file, "crate"));
	EXPECT_EQ(versionOnDisk(), 2U);
	ASSERT_TRUE(PrefabSerializer::serialize(crate, source, m_file, "crate"));
	EXPECT_EQ(versionOnDisk(), 2U);
}

TEST_F(PrefabVersionTest, InstancesKnowTheyAreOutdated) {
	Scene source;
	auto crate = source.createEntity("Crate");
	ASSERT_TRUE(PrefabSerializer::serialize(crate, source, m_file, "crate"));
	const auto level = mkShared<Scene>();
	const auto instance = PrefabSerializer::instantiate(m_file, level, "crate.owlprefab");
	ASSERT_TRUE(instance);
	EXPECT_EQ(instance.getComponent<component::PrefabLink>().syncedVersion, 1U);
	EXPECT_FALSE(PrefabSerializer::isOutdated(m_file, instance.getComponent<component::PrefabLink>()));

	crate.getComponent<component::Transform>().transform.scale() = {2.f, 2.f, 2.f};
	ASSERT_TRUE(PrefabSerializer::serialize(crate, source, m_file, "crate"));
	EXPECT_TRUE(PrefabSerializer::isOutdated(m_file, instance.getComponent<component::PrefabLink>()));
	ASSERT_TRUE(PrefabSerializer::applyToInstance(m_file, instance, *level));
	EXPECT_EQ(instance.getComponent<component::PrefabLink>().syncedVersion, 2U);
	EXPECT_FALSE(PrefabSerializer::isOutdated(m_file, instance.getComponent<component::PrefabLink>()));
	EXPECT_FALSE(
			PrefabSerializer::isOutdated(m_dir / "missing.owlprefab", instance.getComponent<component::PrefabLink>()));
}

TEST_F(PrefabVersionTest, APrefabDocumentSavedWithChangesTakesTheNextVersion) {
	Scene source;
	auto crate = source.createEntity("Crate");
	ASSERT_TRUE(PrefabSerializer::serialize(crate, source, m_file, "crate"));
	const auto document = mkShared<Scene>();
	ASSERT_TRUE(SceneSerializer(document, DocumentKind::Prefab).deserialize(m_file));
	EXPECT_EQ(document->getPrefabVersion(), 1U);
	ASSERT_TRUE(SceneSerializer(document, DocumentKind::Prefab).serialize(m_file));
	EXPECT_EQ(versionOnDisk(), 1U);
	document->getAllEntities().front().getComponent<component::Transform>().transform.translation().y() = 3.f;
	ASSERT_TRUE(SceneSerializer(document, DocumentKind::Prefab).serialize(m_file));
	EXPECT_EQ(versionOnDisk(), 2U);
	EXPECT_EQ(document->getPrefabVersion(), 2U);
}

TEST_F(PrefabVersionTest, AnUnreadableFileStartsOver) {
	{
		std::ofstream broken(m_file);
		broken << "Prefab: [unterminated";
	}
	Scene source;
	auto crate = source.createEntity("Crate");
	ASSERT_TRUE(PrefabSerializer::serialize(crate, source, m_file, "crate"));
	EXPECT_EQ(versionOnDisk(), 1U);
}
