/**
 * @file RenderStack_test.cpp
 * @author Silmaen
 * @date 30/04/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "testHelper.h"

#include <renderer/Renderer.h>

#include "core/YamlEmitter.h"

#include "renderer/RendererMeshLayer.h"
#include <renderer/CameraOrtho.h>
#include <renderer/RenderLayerFactory.h>
#include <renderer/RenderStack.h>

#include <memory>
#include <string>
#include <utility>

namespace {
class TrackingLayer final : public owl::renderer::RenderLayer {
public:
	explicit TrackingLayer(std::string iName) : m_name{std::move(iName)} {}
	~TrackingLayer() override = default;

	[[nodiscard]] auto getName() const -> const std::string& override { return m_name; }
	[[nodiscard]] auto getTypeKey() const -> const char* override { return "Tracking"; }

	void onBeginFrame(owl::renderer::Renderer&, const owl::renderer::Camera&) override { ++beginCount; }
	void onRender(owl::renderer::Renderer&, owl::scene::Scene&) override { ++renderCount; }
	void onEndFrame(owl::renderer::Renderer&) override { ++endCount; }
	void applyConfig(const std::string& iConfig) override {
		lastConfig = owl::mkShared<owl::core::YamlDocument>(iConfig);
	}

	[[nodiscard]] auto config() const -> owl::core::YamlNode {
		return lastConfig ? lastConfig->getRoot() : owl::core::YamlNode{};
	}

	int beginCount = 0;
	int renderCount = 0;
	int endCount = 0;
	owl::shared<owl::core::YamlDocument> lastConfig;

private:
	std::string m_name;
};

void registerTrackingFactory() {
	owl::renderer::RenderLayerFactory::registerType(
			"Tracking", [](const std::string& iName) -> owl::shared<owl::renderer::RenderLayer> {
				return owl::mkShared<TrackingLayer>(iName);
			});
}

}// namespace

using owl::renderer::EnabledRenderersConfig;
using owl::renderer::RendererStackConfig;
using owl::renderer::RenderLayerFactory;
using owl::renderer::RenderStack;

TEST(RendererStackConfig, makeDefault) {
	const auto cfg = RendererStackConfig::makeDefault();
	ASSERT_EQ(cfg.entries.size(), 1u);
	EXPECT_EQ(cfg.entries[0].typeKey, "Renderer2D");
	EXPECT_EQ(cfg.entries[0].name, "default");
}

TEST(RendererStackConfig, yamlRoundTrip) {
	RendererStackConfig cfg;
	cfg.entries.push_back({.typeKey = "Renderer2D", .name = "world", .defaultConfig = {}});
	cfg.entries.push_back({.typeKey = "Renderer2D", .name = "hud", .defaultConfig = "Order: 10\n"});

	const auto yaml = cfg.toYaml();
	const auto round = RendererStackConfig::fromYaml(yaml);

	ASSERT_EQ(round.entries.size(), 2u);
	EXPECT_EQ(round.entries[0].typeKey, "Renderer2D");
	EXPECT_EQ(round.entries[0].name, "world");
	EXPECT_EQ(round.entries[1].name, "hud");
	ASSERT_FALSE(round.entries[1].defaultConfig.empty());
	EXPECT_EQ(owl::core::YamlDocument{round.entries[1].defaultConfig}.getRoot()["Order"].as<int>(), 10);
}

TEST(RendererStackConfig, fromYamlSkipsInvalid) {
	owl::core::Log::init(owl::core::Log::Level::Off);
	const auto cfg = RendererStackConfig::fromYaml("- {Type: Renderer2D, Name: world}\n"
												   "- {Name: broken}\n"
												   "- {Type: Renderer2D, Name: world}\n");
	ASSERT_EQ(cfg.entries.size(), 1u);
	EXPECT_EQ(cfg.entries[0].name, "world");
	owl::core::Log::invalidate();
}

TEST(RendererStackConfig, find) {
	RendererStackConfig cfg;
	cfg.entries.push_back({.typeKey = "Renderer2D", .name = "world", .defaultConfig = {}});
	cfg.entries.push_back({.typeKey = "Renderer2D", .name = "hud", .defaultConfig = {}});

	const auto* hud = cfg.find("hud");
	ASSERT_NE(hud, nullptr);
	EXPECT_EQ(hud->name, "hud");
	EXPECT_EQ(cfg.find("missing"), nullptr);
}

TEST(EnabledRenderersConfig, yamlRoundTrip) {
	EnabledRenderersConfig cfg;
	cfg.entries.push_back({.name = "world", .enabled = true, .overrides = "Fov: 90\n"});
	cfg.entries.push_back({.name = "hud", .enabled = false, .overrides = {}});

	const auto yaml = cfg.toYaml();
	const auto round = EnabledRenderersConfig::fromYaml(yaml);

	ASSERT_EQ(round.entries.size(), 2u);
	EXPECT_EQ(round.entries[0].name, "world");
	EXPECT_TRUE(round.entries[0].enabled);
	ASSERT_FALSE(round.entries[0].overrides.empty());
	EXPECT_EQ(owl::core::YamlDocument{round.entries[0].overrides}.getRoot()["Fov"].as<int>(), 90);
	EXPECT_FALSE(round.entries[1].enabled);
}

TEST(EnabledRenderersConfig, isEmptyOnDefault) {
	const EnabledRenderersConfig cfg;
	EXPECT_TRUE(cfg.isEmpty());
}

TEST(RenderStack, buildFromEmptyProjectFallsBack) {
	owl::core::Log::init(owl::core::Log::Level::Off);
	RenderLayerFactory::clear();
	registerTrackingFactory();
	// Map default Renderer2D type to Tracking so we can observe construction.
	RenderLayerFactory::registerType("Renderer2D",
									 [](const std::string& iName) -> owl::shared<owl::renderer::RenderLayer> {
										 return owl::mkShared<TrackingLayer>(iName);
									 });

	const auto stack = RenderStack::buildFromConfig(RendererStackConfig{}, EnabledRenderersConfig{});
	ASSERT_FALSE(stack.isEmpty());
	ASSERT_EQ(stack.getLayers().size(), 1u);
	EXPECT_EQ(stack.getLayers()[0]->getName(), "default");

	RenderLayerFactory::clear();
	owl::core::Log::invalidate();
}

TEST(RenderStack, buildAppliesSceneOverrides) {
	owl::core::Log::init(owl::core::Log::Level::Off);
	RenderLayerFactory::clear();
	registerTrackingFactory();

	RendererStackConfig project;
	project.entries.push_back({.typeKey = "Tracking", .name = "world", .defaultConfig = "Fov: 60\nRange: 100\n"});
	project.entries.push_back({.typeKey = "Tracking", .name = "hud", .defaultConfig = {}});

	EnabledRenderersConfig scene;
	scene.entries.push_back({.name = "world", .enabled = true, .overrides = "Fov: 90\n"});
	scene.entries.push_back({.name = "hud", .enabled = false, .overrides = {}});

	const auto stack = RenderStack::buildFromConfig(project, scene);
	ASSERT_EQ(stack.getLayers().size(), 1u);// hud disabled
	const auto worldLayer = std::dynamic_pointer_cast<TrackingLayer>(stack.getLayers()[0]);
	ASSERT_NE(worldLayer, nullptr);
	EXPECT_EQ(worldLayer->getName(), "world");
	ASSERT_TRUE(worldLayer->lastConfig);
	EXPECT_EQ(worldLayer->config()["Fov"].as<int>(), 90);// override wins
	EXPECT_EQ(worldLayer->config()["Range"].as<int>(), 100);// default preserved

	RenderLayerFactory::clear();
	owl::core::Log::invalidate();
}

TEST(RenderStack, sceneOverrideAppliedWhenProjectHasNoDefault) {
	// A project layer without `DefaultConfig` still gets the scene override: `buildFromConfig` starts `merged` as an empty Map.
	owl::core::Log::init(owl::core::Log::Level::Off);
	RenderLayerFactory::clear();
	registerTrackingFactory();

	RendererStackConfig project;
	// Note: NO defaultConfig on `world`.
	project.entries.push_back({.typeKey = "Tracking", .name = "world", .defaultConfig = {}});

	EnabledRenderersConfig scene;
	scene.entries.push_back({.name = "world", .enabled = true, .overrides = "Space: Screen\n"});

	const auto stack = RenderStack::buildFromConfig(project, scene);
	ASSERT_EQ(stack.getLayers().size(), 1u);
	const auto worldLayer = std::dynamic_pointer_cast<TrackingLayer>(stack.getLayers()[0]);
	ASSERT_NE(worldLayer, nullptr);
	ASSERT_TRUE(worldLayer->lastConfig);
	ASSERT_TRUE(worldLayer->config().isMap());
	EXPECT_EQ(worldLayer->config()["Space"].as<std::string>(), "Screen");

	RenderLayerFactory::clear();
	owl::core::Log::invalidate();
}

TEST(RenderStack, frameCallbackOrder) {
	owl::core::Log::init(owl::core::Log::Level::Off);
	RenderLayerFactory::clear();
	registerTrackingFactory();

	RendererStackConfig project;
	project.entries.push_back({.typeKey = "Tracking", .name = "a", .defaultConfig = {}});
	project.entries.push_back({.typeKey = "Tracking", .name = "b", .defaultConfig = {}});

	auto stack = RenderStack::buildFromConfig(project, EnabledRenderersConfig{});
	ASSERT_EQ(stack.getLayers().size(), 2u);
	const owl::renderer::CameraOrtho cam(0, 0, 100, 100);
	owl::renderer::Renderer renderer{owl::renderer::gpu::RenderAPI::Type::Null};
	stack.beginFrame(renderer, cam);
	stack.endFrame(renderer);

	const auto a = std::dynamic_pointer_cast<TrackingLayer>(stack.getLayers()[0]);
	const auto b = std::dynamic_pointer_cast<TrackingLayer>(stack.getLayers()[1]);
	ASSERT_NE(a, nullptr);
	ASSERT_NE(b, nullptr);
	EXPECT_EQ(a->beginCount, 1);
	EXPECT_EQ(b->beginCount, 1);
	EXPECT_EQ(a->endCount, 1);
	EXPECT_EQ(b->endCount, 1);

	RenderLayerFactory::clear();
	owl::core::Log::invalidate();
}

TEST(RenderStack, defaultLayerSkipsAPerspectiveBackdrop) {
	owl::core::Log::init(owl::core::Log::Level::Off);
	RenderLayerFactory::clear();
	registerTrackingFactory();
	owl::renderer::RendererMeshLayer::registerWithFactory();

	RendererStackConfig project;
	project.entries.push_back(
			{.typeKey = "RendererMesh", .name = "depths", .defaultConfig = "{Projection: Perspective, Fov: 50}"});
	project.entries.push_back({.typeKey = "Tracking", .name = "world", .defaultConfig = {}});
	const auto stack = RenderStack::buildFromConfig(project, EnabledRenderersConfig{});
	ASSERT_EQ(stack.getLayers().size(), 2u);
	EXPECT_FALSE(stack.getLayers().front()->takesUntaggedEntities());
	EXPECT_EQ(stack.getDefaultLayer()->getName(), "world");

	RendererStackConfig scene;
	scene.entries.push_back({.typeKey = "RendererMesh", .name = "props", .defaultConfig = "{Projection: Scene}"});
	scene.entries.push_back({.typeKey = "Tracking", .name = "world", .defaultConfig = {}});
	EXPECT_EQ(RenderStack::buildFromConfig(scene, EnabledRenderersConfig{}).getDefaultLayer()->getName(), "props");
	RenderLayerFactory::clear();
	owl::core::Log::invalidate();
}

TEST(RenderStack, findByName) {
	owl::core::Log::init(owl::core::Log::Level::Off);
	RenderLayerFactory::clear();
	registerTrackingFactory();

	RendererStackConfig project;
	project.entries.push_back({.typeKey = "Tracking", .name = "world", .defaultConfig = {}});
	project.entries.push_back({.typeKey = "Tracking", .name = "hud", .defaultConfig = {}});

	const auto stack = RenderStack::buildFromConfig(project, EnabledRenderersConfig{});
	EXPECT_EQ(stack.getDefaultLayer()->getName(), "world");
	const auto hud = stack.findByName("hud");
	ASSERT_NE(hud, nullptr);
	EXPECT_EQ(hud->getName(), "hud");
	EXPECT_EQ(stack.findByName("missing"), nullptr);

	RenderLayerFactory::clear();
	owl::core::Log::invalidate();
}

TEST(RenderStack, sceneOverridesLayerOrder) {
	owl::core::Log::init(owl::core::Log::Level::Off);
	RenderLayerFactory::clear();
	registerTrackingFactory();

	RendererStackConfig project;
	project.entries.push_back({.typeKey = "Tracking", .name = "world", .defaultConfig = {}});
	project.entries.push_back({.typeKey = "Tracking", .name = "fx", .defaultConfig = {}});
	project.entries.push_back({.typeKey = "Tracking", .name = "ui", .defaultConfig = {}});

	// Scene reorders to ui, world (fx is not mentioned and must append at the end).
	EnabledRenderersConfig scene;
	scene.entries.push_back({.name = "ui", .enabled = true, .overrides = {}});
	scene.entries.push_back({.name = "world", .enabled = true, .overrides = {}});

	const auto stack = RenderStack::buildFromConfig(project, scene);
	ASSERT_EQ(stack.getLayers().size(), 3u);
	EXPECT_EQ(stack.getLayers()[0]->getName(), "ui");
	EXPECT_EQ(stack.getLayers()[1]->getName(), "world");
	EXPECT_EQ(stack.getLayers()[2]->getName(), "fx");

	RenderLayerFactory::clear();
	owl::core::Log::invalidate();
}

TEST(RenderStack, sceneSilenceKeepsProjectOrder) {
	owl::core::Log::init(owl::core::Log::Level::Off);
	RenderLayerFactory::clear();
	registerTrackingFactory();

	RendererStackConfig project;
	project.entries.push_back({.typeKey = "Tracking", .name = "world", .defaultConfig = {}});
	project.entries.push_back({.typeKey = "Tracking", .name = "ui", .defaultConfig = {}});

	const auto stack = RenderStack::buildFromConfig(project, EnabledRenderersConfig{});
	ASSERT_EQ(stack.getLayers().size(), 2u);
	EXPECT_EQ(stack.getLayers()[0]->getName(), "world");
	EXPECT_EQ(stack.getLayers()[1]->getName(), "ui");

	RenderLayerFactory::clear();
	owl::core::Log::invalidate();
}

TEST(RenderStack, sceneIgnoresUnknownLayerName) {
	owl::core::Log::init(owl::core::Log::Level::Off);
	RenderLayerFactory::clear();
	registerTrackingFactory();

	RendererStackConfig project;
	project.entries.push_back({.typeKey = "Tracking", .name = "world", .defaultConfig = {}});

	EnabledRenderersConfig scene;
	scene.entries.push_back({.name = "ghost", .enabled = true, .overrides = {}});
	scene.entries.push_back({.name = "world", .enabled = true, .overrides = {}});

	const auto stack = RenderStack::buildFromConfig(project, scene);
	ASSERT_EQ(stack.getLayers().size(), 1u);
	EXPECT_EQ(stack.getLayers()[0]->getName(), "world");

	RenderLayerFactory::clear();
	owl::core::Log::invalidate();
}
