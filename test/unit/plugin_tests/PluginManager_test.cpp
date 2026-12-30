/**
 * @file PluginManager_test.cpp
 * @author Silmaen
 * @date 24/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "testHelper.h"

#include <app/plugin/PluginManager.h>
#include <core/Log.h>
#include <data/assets/pack/ExtensionManifest.h>
#include <data/assets/pack/ExtensionRegistry.h>
#include <renderer/RenderLayerFactory.h>
#include <scene/Entity.h>
#include <scene/PhysicsSteps.h>
#include <scene/Scene.h>
#include <scene/ScriptedComponents.h>
#include <scene/component/Transform.h>
#include <script/ScriptEngine.h>
#include <script/ScriptInstance.h>

#include <gtest/gtest.h>

#include <cstdint>
#include <filesystem>
#include <fstream>
#include <string>
#include <tuple>
#include <variant>
#include <vector>

using namespace owl;
using namespace owl::app::plugin;
using namespace owl::data::assets::pack;

namespace {

class PluginManagerTest : public testing::Test {
protected:
	void SetUp() override {
		core::Log::init(core::Log::Level::Off);
		m_dir = std::filesystem::temp_directory_path() / "owl_plugin_manager_test";
		std::filesystem::remove_all(m_dir);
		std::filesystem::create_directories(m_dir);
		m_manager = mkUniq<PluginManager>();
	}

	void TearDown() override {
		m_manager.reset();
		PluginManager::clearStaticPlugins();
		scene::PhysicsSteps::clear();
		std::filesystem::remove_all(m_dir);
		core::Log::invalidate();
	}

#if defined(OWL_TEST_PLUGIN)
	/// Writes a pack `iId` carrying the test plugin as its binary of this platform.
	void writePack(const std::string& iId, const std::string& iName = "test_native") const {
		const auto folder = m_dir / iId;
		std::filesystem::create_directories(folder / "plugins");
		std::filesystem::copy_file(OWL_TEST_PLUGIN, folder / "plugins" / "plugin.bin",
								   std::filesystem::copy_options::overwrite_existing);
		std::ofstream file(folder / "extension.yml", std::ios::binary);
		file << "OwlExtension:\n  id: " << iId << "\n  plugins:\n    - name: " << iName << "\n      binaries:\n        "
			 << getPluginPlatform() << ": plugins/plugin.bin\n";
	}

	[[nodiscard]] auto run(const std::string& iSource) const -> shared<script::ScriptInstance> {
		auto instance = mkShared<script::ScriptInstance>();
		scene = mkShared<scene::Scene>();
		instance->setScene(scene.get());
		const std::vector<uint8_t> data{iSource.begin(), iSource.end()};
		EXPECT_TRUE(instance->createFromBuffer(data, "plugin_test", 1));
		instance->onCreate();
		return instance;
	}
#endif

	std::filesystem::path m_dir;
	uniq<PluginManager> m_manager;
	mutable shared<scene::Scene> scene;
};

}// namespace

TEST(PluginApi, VersionRules) {
	EXPECT_TRUE(checkApiVersion(OWL_PLUGIN_API_MAJOR, OWL_PLUGIN_API_MINOR));
	EXPECT_EQ(checkApiVersion(OWL_PLUGIN_API_MAJOR + 1, 0).error(), PluginError::OtherMajor);
	EXPECT_EQ(checkApiVersion(OWL_PLUGIN_API_MAJOR, OWL_PLUGIN_API_MINOR + 1).error(), PluginError::NewerMinor);
	EXPECT_FALSE(describe(PluginError::NotAllowed).empty());
	EXPECT_NE(describe(PluginError::NewerMinor), describe(PluginError::OtherMajor));
	EXPECT_NE(getPluginPlatform(), "unknown");
}

TEST(PluginApi, ManifestPluginsAskForThePermission) {
	const auto manifest = ExtensionManifest::parse("OwlExtension:\n"
												   "  id: demo.p\n"
												   "  plugins:\n"
												   "    - name: p\n"
												   "      binaries: {linux-x64: a.so, windows-x64: a.dll}\n",
												   "test");
	ASSERT_TRUE(manifest.has_value());
	ASSERT_EQ(manifest->plugins.size(), 1u);
	EXPECT_EQ(manifest->plugins.front().binaries.at("windows-x64"), "a.dll");
	EXPECT_TRUE(manifest->getRequestedPermissions().has(ExtensionPermission::NativePlugins));
	const auto again = ExtensionManifest::parse(manifest->serialize(), "test");
	ASSERT_TRUE(again.has_value());
	EXPECT_EQ(again->plugins, manifest->plugins);
	const auto plain = ExtensionManifest::parse("OwlExtension:\n  id: demo.q\n", "test");
	ASSERT_TRUE(plain.has_value());
	EXPECT_FALSE(plain->getRequestedPermissions().has(ExtensionPermission::NativePlugins));
}

TEST(PhysicsSteps, RunInRegistrationOrderAndReplace) {
	scene::PhysicsSteps::clear();
	std::string order;
	EXPECT_FALSE(scene::PhysicsSteps::add("", [](scene::Scene&, double) -> void {}));
	EXPECT_FALSE(scene::PhysicsSteps::add("empty", nullptr));
	EXPECT_TRUE(scene::PhysicsSteps::add("a", [&](scene::Scene&, double) -> void { order += "a"; }));
	EXPECT_TRUE(scene::PhysicsSteps::add("b", [&](scene::Scene&, double) -> void { order += "b"; }));
	EXPECT_TRUE(scene::PhysicsSteps::add("a", [&](scene::Scene&, double) -> void { order += "A"; }));
	EXPECT_EQ(scene::PhysicsSteps::getNames(), (std::vector<std::string>{"a", "b"}));
	scene::Scene scene;
	scene::PhysicsSteps::run(scene, 0.01);
	EXPECT_EQ(order, "Ab");
	EXPECT_TRUE(scene::PhysicsSteps::has("b"));
	EXPECT_TRUE(scene::PhysicsSteps::remove("b"));
	EXPECT_FALSE(scene::PhysicsSteps::remove("b"));
	scene::PhysicsSteps::clear();
	EXPECT_TRUE(scene::PhysicsSteps::getNames().empty());
}

// The plugin binaries are not built on the Web, which loads static plugins only.
#if defined(OWL_TEST_PLUGIN)
TEST_F(PluginManagerTest, ReadsTheInfoWithoutLoading) {
	const auto info = PluginManager::readInfo(OWL_TEST_PLUGIN);
	ASSERT_TRUE(info.has_value());
	EXPECT_EQ(info->name, "test_native");
	EXPECT_EQ(info->apiMajor, static_cast<uint32_t>(OWL_PLUGIN_API_MAJOR));
	EXPECT_EQ(m_manager->getLoadedCount(), 0u);
	EXPECT_FALSE(PluginManager::readInfo(m_dir / "missing.so").has_value());
}

TEST_F(PluginManagerTest, LoadRegistersAndUnloadRemoves) {
	ASSERT_TRUE(m_manager->load("test.native", "test_native", OWL_TEST_PLUGIN).has_value());
	EXPECT_EQ(m_manager->getLoadedCount(), 1u);
	EXPECT_EQ(m_manager->load("test.native", "test_native", OWL_TEST_PLUGIN).error(), PluginError::AlreadyLoaded);

	const auto plugins = m_manager->getPlugins("test.native");
	ASSERT_EQ(plugins.size(), 1u);
	EXPECT_TRUE(plugins.front().loaded);
	EXPECT_EQ(plugins.front().luaFunctions, (std::vector<std::string>{"test_native.add"}));
	EXPECT_EQ(plugins.front().components, (std::vector<std::string>{"test.native.Spin"}));
	EXPECT_EQ(plugins.front().renderLayers, (std::vector<std::string>{"RendererTestNative"}));
	EXPECT_EQ(plugins.front().physicsSteps.size(), 1u);
	EXPECT_NE(scene::ScriptedComponents::findType("test.native.Spin"), nullptr);
	EXPECT_TRUE(renderer::RenderLayerFactory::hasType("RendererTestNative"));
	EXPECT_FALSE(scene::PhysicsSteps::getNames().empty());

	EXPECT_EQ(m_manager->unload("test.native"), 1u);
	EXPECT_EQ(m_manager->getLoadedCount(), 0u);
	EXPECT_EQ(scene::ScriptedComponents::findType("test.native.Spin"), nullptr);
	EXPECT_FALSE(renderer::RenderLayerFactory::hasType("RendererTestNative"));
	EXPECT_TRUE(scene::PhysicsSteps::getNames().empty());
}

TEST_F(PluginManagerTest, ALuaFunctionOfThePluginIsCallableFromAScript) {
	OWL_REQUIRE_MODULE(SCRIPT);
	ASSERT_TRUE(m_manager->load("test.native", "test_native", OWL_TEST_PLUGIN).has_value());
	const auto instance = run("function on_create()\n"
							  "  local r = test_native.add{a = 2, b = 3.5}\n"
							  "  game_sum = r.sum\n"
							  "  game_from = r.plugin\n"
							  "end\n");
	ASSERT_NE(instance, nullptr);
	EXPECT_DOUBLE_EQ(instance->getPropertyFloat("game_sum").value_or(0.f), 5.5);
	EXPECT_EQ(instance->getPropertyString("game_from").value_or(""), "test_native");
}

TEST_F(PluginManagerTest, APhysicsStepMovesTheEntitiesOfItsComponent) {
	ASSERT_TRUE(m_manager->load("test.native", "test_native", OWL_TEST_PLUGIN).has_value());
	scene::Scene world;
	auto spinner = world.createEntity("Spinner");
	auto other = world.createEntity("Other");
	ASSERT_NE(scene::ScriptedComponents::add(spinner, "test.native.Spin"), nullptr);
	scene::PhysicsSteps::run(world, 0.5);
	scene::PhysicsSteps::run(world, 0.5);
	const auto* values = scene::ScriptedComponents::get(spinner, "test.native.Spin");
	ASSERT_NE(values, nullptr);
	EXPECT_EQ(std::get<int64_t>(values->find("turns")->value), 2);
	EXPECT_NEAR(spinner.getComponent<scene::component::Transform>().transform.rotation().z(), 2.0f, 1e-4f);
	EXPECT_NEAR(other.getComponent<scene::component::Transform>().transform.rotation().z(), 0.0f, 1e-6f);
}

TEST_F(PluginManagerTest, ANewerPluginIsRefused) {
	const auto result = m_manager->load("test.newer", "test_newer", OWL_TEST_PLUGIN_NEWER);
	ASSERT_FALSE(result.has_value());
	EXPECT_EQ(result.error(), PluginError::NewerMinor);
	EXPECT_EQ(m_manager->getLoadedCount(), 0u);
}

TEST_F(PluginManagerTest, ErrorsOfABadBinary) {
	EXPECT_EQ(m_manager->load("x", "x", m_dir / "missing.so").error(), PluginError::OpenFailed);
	EXPECT_EQ(m_manager->load("x", "other_name", OWL_TEST_PLUGIN).error(), PluginError::NameMismatch);
	EXPECT_EQ(m_manager->getLoadedCount(), 0u);
}

TEST_F(PluginManagerTest, SyncLoadsOnlyWhenTheGameAllows) {
	writePack("test.native");
	ExtensionRegistry registry;
	ASSERT_EQ(registry.mountFolder(m_dir), 1u);

	EXPECT_FALSE(registry.areNativePluginsAllowed());
	EXPECT_FALSE(registry.getGrantedPermissions("test.native").has(ExtensionPermission::NativePlugins));
	EXPECT_EQ(m_manager->sync(registry), 0u);
	const auto refused = m_manager->getPlugins("test.native");
	ASSERT_EQ(refused.size(), 1u);
	EXPECT_FALSE(refused.front().loaded);
	EXPECT_FALSE(refused.front().issue.empty());

	registry.setNativePluginsAllowed(true);
	EXPECT_TRUE(registry.getGrantedPermissions("test.native").has(ExtensionPermission::NativePlugins));
	EXPECT_EQ(m_manager->sync(registry), 1u);
	EXPECT_EQ(m_manager->sync(registry), 1u);
	ASSERT_EQ(m_manager->getPlugins().size(), 1u);
	EXPECT_TRUE(m_manager->getPlugins().front().loaded);

	registry.setNativePluginsAllowed(false);
	EXPECT_EQ(m_manager->sync(registry), 0u);
	EXPECT_EQ(scene::ScriptedComponents::findType("test.native.Spin"), nullptr);
}

TEST_F(PluginManagerTest, ARefusedPermissionBlocksThePlugin) {
	writePack("test.native");
	ExtensionRegistry registry;
	registry.setNativePluginsAllowed(true);
	registry.setRefusedPermissions({.bits = 0});
	ASSERT_EQ(registry.mountFolder(m_dir), 1u);
	EXPECT_EQ(m_manager->sync(registry), 1u);
	ExtensionRegistry refusing;
	refusing.setNativePluginsAllowed(true);
	PermissionSet refused;
	refused.add(ExtensionPermission::NativePlugins);
	refusing.setRefusedPermissions(refused);
	ASSERT_EQ(refusing.mountFolder(m_dir), 1u);
	m_manager->unloadAll();
	EXPECT_EQ(m_manager->sync(refusing), 0u);
}
#endif

TEST_F(PluginManagerTest, APackWithoutABinaryForThisPlatformIsLeftOut) {
	const auto folder = m_dir / "test.other";
	std::filesystem::create_directories(folder);
	std::ofstream(folder / "extension.yml", std::ios::binary)
			<< "OwlExtension:\n  id: test.other\n  plugins:\n    - name: test_native\n      binaries: {nowhere-x1: "
			   "a.bin}\n";
	ExtensionRegistry registry;
	registry.setNativePluginsAllowed(true);
	ASSERT_EQ(registry.mountFolder(m_dir), 1u);
	EXPECT_EQ(m_manager->sync(registry), 0u);
	const auto plugins = m_manager->getPlugins("test.other");
	ASSERT_EQ(plugins.size(), 1u);
	EXPECT_FALSE(plugins.front().loaded);
}

TEST_F(PluginManagerTest, AStaticPluginLoadsWithoutABinary) {
	const auto folder = m_dir / "test.static";
	std::filesystem::create_directories(folder);
	std::ofstream(folder / "extension.yml", std::ios::binary)
			<< "OwlExtension:\n  id: test.static\n  plugins:\n    - name: linked\n";
	static int loads = 0;
	static int unloads = 0;
	loads = 0;
	unloads = 0;
	static const OwlPluginInfo info{OWL_PLUGIN_API_MAJOR, OWL_PLUGIN_API_MINOR, "linked", "1.0.0", "Linked."};
	const OwlPluginEntryPoints entry{.info = []() -> const OwlPluginInfo* { return &info; },
									 .load = [](const OwlPluginHost*) -> int { return ++loads; },
									 .unload = [](const OwlPluginHost*) -> void { ++unloads; }};
	PluginManager::registerStaticPlugin("linked", entry);
	ExtensionRegistry registry;
	registry.setNativePluginsAllowed(true);
	ASSERT_EQ(registry.mountFolder(m_dir), 1u);
	EXPECT_EQ(m_manager->sync(registry), 1u);
	EXPECT_EQ(loads, 1);
	m_manager->unloadAll();
	EXPECT_EQ(unloads, 1);
}
