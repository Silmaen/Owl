/**
 * @file extensionRenderLayers_test.cpp
 * @author Silmaen
 * @date 22/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "testHelper.h"

#include <core/Log.h>
#include <data/assets/pack/ExtensionManifest.h>
#include <data/assets/pack/ExtensionRegistry.h>
#include <renderer/RenderLayer.h>
#include <renderer/RenderLayerFactory.h>
#include <renderer/RenderStack.h>

#include <gtest/gtest.h>

#include <filesystem>
#include <fstream>
#include <string>
#include <utility>
#include <vector>

using namespace owl;
using namespace owl::data::assets::pack;

namespace {

// A layer family of the tests: draws nothing.
class TestLayer final : public renderer::RenderLayer {
public:
	explicit TestLayer(std::string iName) : m_name{std::move(iName)} {}
	~TestLayer() override = default;
	[[nodiscard]] auto getName() const -> const std::string& override { return m_name; }
	[[nodiscard]] auto getTypeKey() const -> const char* override { return "TestFamily"; }
	void onBeginFrame(renderer::Renderer& /*ioRenderer*/, const renderer::Camera& /*iCamera*/) override {}
	void onRender(renderer::Renderer& /*ioRenderer*/, scene::Scene& /*ioScene*/) override {}
	void onEndFrame(renderer::Renderer& /*ioRenderer*/) override {}
	void applyConfig(const std::string& /*iConfig*/) override {}

private:
	std::string m_name;
};

class ExtensionRenderLayers : public testing::Test {
protected:
	void SetUp() override {
		core::Log::init(core::Log::Level::Off);
		renderer::RenderLayerFactory::registerType(
				"TestFamily",
				[](const std::string& iName) -> shared<renderer::RenderLayer> { return mkShared<TestLayer>(iName); });
		m_dir = std::filesystem::temp_directory_path() / "owl_extension_render_layers_test";
		std::filesystem::remove_all(m_dir);
	}

	void TearDown() override {
		std::ignore = renderer::RenderLayerFactory::unregisterType("TestFamily");
		std::filesystem::remove_all(m_dir);
		core::Log::invalidate();
	}

	void writePack(const std::string& iId, const std::string& iExtra) const {
		const auto folder = m_dir / iId;
		std::filesystem::create_directories(folder);
		std::ofstream file(folder / "extension.yml", std::ios::binary);
		file << "OwlExtension:\n  id: " << iId << "\n" << iExtra;
	}

	std::filesystem::path m_dir;
};

auto namesOf(const renderer::RendererStackConfig& iStack) -> std::vector<std::string> {
	std::vector<std::string> names;
	for (const auto& entry: iStack.entries) names.push_back(entry.name);
	return names;
}

auto gameStack() -> renderer::RendererStackConfig {
	renderer::RendererStackConfig stack;
	stack.entries.push_back({.typeKey = "TestFamily", .name = "world", .defaultConfig = {}});
	stack.entries.push_back({.typeKey = "TestFamily", .name = "overlay", .defaultConfig = {}});
	return stack;
}

}// namespace

TEST_F(ExtensionRenderLayers, manifestRoundTripsLayersAndPermissions) {
	const auto parsed =
			ExtensionManifest::parse("OwlExtension:\n"
									 "  id: sparks\n"
									 "  renderLayers:\n"
									 "    - {type: TestFamily, name: sparks, after: world, config: {Size: 3}}\n"
									 "    - {type: TestFamily, name: under, before: world}\n"
									 "    - {type: TestFamily, name: first, before: \"\"}\n"
									 "    - {type: TestFamily, name: last}\n"
									 "    - {name: no_type}\n"
									 "    - {type: TestFamily, name: both, before: a, after: b}\n"
									 "  permissions: [network, userFiles, teleport]\n",
									 "test");
	ASSERT_TRUE(parsed.has_value());
	ASSERT_EQ(parsed->renderLayers.size(), 4u);
	EXPECT_EQ(parsed->renderLayers[0].anchor, "world");
	EXPECT_EQ(parsed->renderLayers[0].placement, LayerPlacement::After);
	EXPECT_NE(parsed->renderLayers[0].config.find("Size"), std::string::npos);
	EXPECT_EQ(parsed->renderLayers[1].placement, LayerPlacement::Before);
	EXPECT_EQ(parsed->renderLayers[2].placement, LayerPlacement::Before);
	EXPECT_TRUE(parsed->renderLayers[2].anchor.empty());
	EXPECT_EQ(parsed->renderLayers[3].placement, LayerPlacement::After);
	EXPECT_TRUE(parsed->permissions.has(ExtensionPermission::Network));
	EXPECT_TRUE(parsed->permissions.has(ExtensionPermission::UserFiles));
	EXPECT_FALSE(parsed->permissions.has(ExtensionPermission::Store));
	EXPECT_EQ(parsed->permissions.toString(), "network, userFiles");
	const auto again = ExtensionManifest::parse(parsed->serialize(), "again");
	ASSERT_TRUE(again.has_value());
	EXPECT_EQ(*again, *parsed);
	const auto layers = renderLayersFromYaml(renderLayersToYaml(parsed->renderLayers), "list");
	ASSERT_TRUE(layers.has_value());
	EXPECT_EQ(*layers, parsed->renderLayers);
	EXPECT_TRUE(renderLayersFromYaml("", "empty").value_or(parsed->renderLayers).empty());
	EXPECT_FALSE(renderLayersFromYaml("{a: 1}", "map").has_value());
}

TEST_F(ExtensionRenderLayers, permissionNamesAndSets) {
	for (const auto permission: g_extensionPermissions)
		EXPECT_EQ(parsePermission(getPermissionName(permission)), permission);
	EXPECT_FALSE(parsePermission("Network").has_value());
	auto set = PermissionSet::fromNames({"store", "hostFunctions", "bogus"}, "test");
	EXPECT_EQ(set.getNames(), (std::vector<std::string>{"store", "hostFunctions"}));
	set.remove(ExtensionPermission::Store);
	EXPECT_EQ(set.toString(), "hostFunctions");
	EXPECT_TRUE(PermissionSet::all().without(PermissionSet::all()).isEmpty());
	EXPECT_EQ(PermissionSet::all().getNames().size(), g_extensionPermissions.size());
}

TEST_F(ExtensionRenderLayers, layersGoNextToTheirAnchorAndBadOnesAreSkipped) {
	auto stack = gameStack();
	ExtensionManifest manifest;
	manifest.id = "sparks";
	manifest.renderLayers = {
			{.type = "TestFamily",
			 .name = "sparks",
			 .placement = LayerPlacement::After,
			 .anchor = "world",
			 .config = {}},
			{.type = "TestFamily", .name = "sky", .placement = LayerPlacement::Before, .anchor = {}, .config = {}},
			{.type = "TestFamily",
			 .name = "hud2",
			 .placement = LayerPlacement::After,
			 .anchor = {},
			 .config = "{A: 1}"},
			{.type = "TestFamily",
			 .name = "under",
			 .placement = LayerPlacement::Before,
			 .anchor = "overlay",
			 .config = {}},
			{.type = "NoSuchFamily", .name = "lost", .placement = LayerPlacement::After, .anchor = {}, .config = {}},
			{.type = "TestFamily",
			 .name = "orphan",
			 .placement = LayerPlacement::After,
			 .anchor = "absent",
			 .config = {}},
			{.type = "TestFamily", .name = "world", .placement = LayerPlacement::After, .anchor = {}, .config = {}}};
	EXPECT_EQ(insertRenderLayers(stack, manifest), 4u);
	EXPECT_EQ(namesOf(stack), (std::vector<std::string>{"sky", "world", "sparks", "under", "overlay", "hud2"}));
	EXPECT_EQ(stack.find("hud2")->defaultConfig, "{A: 1}");
}

TEST_F(ExtensionRenderLayers, registryExtendsTheStackInLoadOrderUntilUnmounted) {
	writePack("first", "  loadOrder: 0\n  renderLayers: [{type: TestFamily, name: a, after: world}]\n");
	writePack("second", "  loadOrder: 1\n  renderLayers: [{type: TestFamily, name: b, after: world}]\n"
						"  permissions: [network, store]\n");
	ExtensionRegistry registry;
	const auto base = gameStack();
	EXPECT_EQ(namesOf(registry.extendRendererStack(base)), namesOf(base));
	EXPECT_TRUE(registry.extendRendererStack({}).isEmpty());
	ASSERT_EQ(registry.mountFolder(m_dir), 2u);
	EXPECT_EQ(namesOf(registry.extendRendererStack(base)), (std::vector<std::string>{"world", "b", "a", "overlay"}));
	EXPECT_TRUE(registry.extendRendererStack({}).isEmpty());

	// The scene order keeps a pack layer next to its anchor; an unlisted layer still goes after the listed ones.
	renderer::EnabledRenderersConfig scene;
	scene.entries.push_back({.name = "overlay", .enabled = true, .overrides = {}});
	scene.entries.push_back({.name = "world", .enabled = true, .overrides = {}});
	const auto built = registry.buildRenderStack(base, scene);
	std::vector<std::string> layers;
	for (const auto& layer: built.getLayers()) layers.push_back(layer->getName());
	EXPECT_EQ(layers, (std::vector<std::string>{"overlay", "world", "b", "a"}));

	// Next to a disabled anchor of the scene, a pack layer keeps its place in the project order, not the lead.
	renderer::EnabledRenderersConfig hidden;
	hidden.entries.push_back({.name = "world", .enabled = false, .overrides = {}});
	layers.clear();
	for (const auto& layer: registry.buildRenderStack(base, hidden).getLayers()) layers.push_back(layer->getName());
	EXPECT_EQ(layers, (std::vector<std::string>{"b", "a", "overlay"}));

	EXPECT_EQ(registry.getGrantedPermissions("second").toString(), "network, store");
	EXPECT_TRUE(registry.getGrantedPermissions("first").isEmpty());
	EXPECT_TRUE(registry.getGrantedPermissions("absent").isEmpty());
	registry.setRefusedPermissions(PermissionSet::fromNames({"network"}, "test"));
	EXPECT_EQ(registry.getGrantedPermissions("second").toString(), "store");

	registry.clear();
	EXPECT_EQ(registry.getRefusedPermissions().toString(), "network");
	EXPECT_EQ(namesOf(registry.extendRendererStack(base)), namesOf(base));
}
