/**
 * @file LuaRenderBindings_test.cpp
 * @author Silmaen
 * @date 20/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "testHelper.h"

#include <app/EngineContext.h>
#include <renderer/Renderer.h>
#include <renderer/gpu/Texture.h>

#include <core/Log.h>
#include <scene/Entity.h>
#include <scene/Scene.h>
#include <scene/component/components.h>
#include <script/EntityHandle.h>
#include <script/ScriptInstance.h>

#include <cstdint>
#include <format>
#include <string>
#include <tuple>
#include <vector>

using namespace owl;
using namespace owl::script;

namespace {

/// A scene with a light and a render target entity and a bare one, and a script running `iBody` on creation.
class LuaRender : public testing::Test {
protected:
	void SetUp() override {
		core::Log::init(core::Log::Level::Off);
		m_scene = mkShared<scene::Scene>();
		m_entity = m_scene->createEntity("Entity");
		m_entity.addComponent<scene::component::Light>();
		m_entity.addComponent<scene::component::RenderTarget>();
		m_other = m_scene->createEntity("Other");
	}

	void TearDown() override { core::Log::invalidate(); }

	auto run(const std::string& iBody) -> shared<ScriptInstance> {
		const std::string text = std::format("ent = {}\nother = {}\nfunction on_create()\n{}\nend\n",
											 static_cast<int64_t>(getEntityHandle(*m_scene, m_entity)),
											 static_cast<int64_t>(getEntityHandle(*m_scene, m_other)), iBody);
		const std::vector<uint8_t> data(text.begin(), text.end());
		auto instance = mkShared<ScriptInstance>();
		instance->setScene(m_scene.get());
		EXPECT_TRUE(instance->createFromBuffer(data, "render_test", static_cast<uint64_t>(m_entity.getUUID())));
		instance->onCreate();
		return instance;
	}

	shared<scene::Scene> m_scene;
	scene::Entity m_entity;
	scene::Entity m_other;
};

}// namespace

TEST_F(LuaRender, aRenderTargetIsIsolatedOnItsLayers) {
	const auto instance = run("a = entity.set_render_target_isolated(ent, 'navball', true)\n"
							  "b = entity.set_render_target_isolated(ent, 'navball', true)\n"
							  "c = entity.set_render_target_isolated(other, 'navball', true)");
	EXPECT_TRUE(instance->getPropertyBool("a").value_or(false));
	EXPECT_FALSE(instance->getPropertyBool("c").value_or(true));
	EXPECT_EQ(m_entity.getComponent<scene::component::RenderTarget>().isolatedLayers,
			  (std::vector<std::string>{"navball"}));
	std::ignore = run("entity.set_render_target_isolated(ent, 'navball', false)");
	EXPECT_FALSE(m_entity.getComponent<scene::component::RenderTarget>().isIsolated());
}

TEST_F(LuaRender, aStillRenderTargetIsRefreshedOnRequest) {
	auto& target = m_entity.getComponent<scene::component::RenderTarget>();
	target.update = scene::component::RenderTarget::Update::OnRequest;
	target.m_pendingFrames = 0;
	const auto instance = run("a = entity.refresh_render_target(ent)\n"
							  "b = entity.refresh_render_target(other)");
	EXPECT_TRUE(instance->getPropertyBool("a").value_or(false));
	EXPECT_FALSE(instance->getPropertyBool("b").value_or(true));
	EXPECT_EQ(target.m_pendingFrames, uint32_t{scene::component::RenderTarget::s_requestFrames});
}

TEST_F(LuaRender, theCascadesOfALightTakeExplicitSplits) {
	std::ignore = run("done = entity.set_light_cascade_splits(ent, {20, 200, 2000})");
	EXPECT_EQ(m_entity.getComponent<scene::component::Light>().cascadeSplits,
			  (std::vector<float>{20.f, 200.f, 2000.f}));
	std::ignore = run("entity.set_light_cascade_splits(ent, {})");
	EXPECT_TRUE(m_entity.getComponent<scene::component::Light>().cascadeSplits.empty());
}

TEST_F(LuaRender, severalEntitiesAreOutlined) {
	std::ignore = run("scene.set_outlines({ent, other}, 1, 0, 0, 1)");
	ASSERT_EQ(m_scene->getOutlines().size(), 2u);
	EXPECT_EQ(m_scene->getOutlines()[1].root, m_other.getUUID());
	EXPECT_NEAR(m_scene->getOutlines()[0].color.x(), 1.f, 1e-6f);
	EXPECT_NEAR(m_scene->getOutlines()[0].color.y(), 0.f, 1e-6f);
	std::ignore = run("scene.set_outlines({})");
	EXPECT_TRUE(m_scene->getOutlines().empty());
}

TEST_F(LuaRender, theDepthFadeOfAnEmitterIsSet) {
	const auto instance = run("a = entity.set_particle_soft_distance(ent, 1)");
	EXPECT_FALSE(instance->getPropertyBool("a").value_or(true));
	m_entity.addComponent<scene::component::ParticleEmitter>();
	std::ignore = run("entity.set_particle_soft_distance(ent, 0.5)");
	EXPECT_FLOAT_EQ(m_entity.getComponent<scene::component::ParticleEmitter>().settings.softDistance, 0.5f);
	std::ignore = run("entity.set_particle_soft_distance(ent, -3)");
	EXPECT_FLOAT_EQ(m_entity.getComponent<scene::component::ParticleEmitter>().settings.softDistance, 0.f);
}

TEST_F(LuaRender, theLightingOfAnEmitterIsSet) {
	const auto instance = run("a = entity.set_particle_lighting(ent, true, true)");
	EXPECT_FALSE(instance->getPropertyBool("a").value_or(true));
	m_entity.addComponent<scene::component::ParticleEmitter>();
	std::ignore = run("entity.set_particle_lighting(ent, true, false)");
	const auto& settings = m_entity.getComponent<scene::component::ParticleEmitter>().settings;
	EXPECT_TRUE(settings.lit);
	EXPECT_FALSE(settings.castShadows);
	std::ignore = run("entity.set_particle_lighting(ent, false, true)");
	EXPECT_FALSE(settings.lit);
	EXPECT_TRUE(settings.castShadows);
}

TEST_F(LuaRender, aDecalIsShownHiddenAndTinted) {
	const auto instance = run("a = entity.set_decal_tint(ent, 1, 0, 0)");
	EXPECT_FALSE(instance->getPropertyBool("a").value_or(true));
	m_entity.addComponent<scene::component::Decal>();
	std::ignore = run("entity.set_decal_tint(ent, 1, 0.5, 0, 0.25)\nentity.set_decal_enabled(ent, false)");
	const auto& decal = m_entity.getComponent<scene::component::Decal>();
	EXPECT_NEAR(decal.tint.y(), 0.5f, 1e-6f);
	EXPECT_NEAR(decal.tint.w(), 0.25f, 1e-6f);
	EXPECT_FALSE(decal.enabled);
	const auto read = run("shown = entity.is_decal_enabled(ent)");
	EXPECT_FALSE(read->getPropertyBool("shown").value_or(true));
}

TEST_F(LuaRender, aPlanetMapNeedsBothEntitiesAndARenderer) {
	m_entity.addComponent<scene::component::Planet>();
	m_other.addComponent<scene::component::UiImage>();
	const auto instance = run("a = planetmap.bake(ent, other, 'colors', 32)\n"
							  "b = planetmap.bake(ent, other, 'clouds', 32)\n"
							  "c = planetmap.bake(other, ent, 'heights')");
	EXPECT_FALSE(instance->getPropertyBool("a").value_or(true));
	EXPECT_FALSE(instance->getPropertyBool("b").value_or(true));
	EXPECT_FALSE(instance->getPropertyBool("c").value_or(true));
}

TEST_F(LuaRender, aRequestedPlanetMapIsASharedRuntimeTexture) {
	app::EngineContext context;
	m_scene->setEngineContext(&context);
	m_entity.addComponent<scene::component::Planet>();
	const auto instance =
			run("before = planetmap.is_ready('map')\n"
				"ref = planetmap.request(ent, 'map', {type = 'heights', width = 32, longitude = 90, stretch = true,\n"
				"  palette = {{0, 0, 0}, {1, 1, 1}}, sea = {0, 0, 1}})\n"
				"ready = planetmap.is_ready('map')\n"
				"unknown = planetmap.request(ent, 'map', {type = 'clouds'}) == nil\n"
				"none = planetmap.request(other, 'map') == nil");
	EXPECT_FALSE(instance->getPropertyBool("before").value_or(true));
	EXPECT_EQ(instance->getPropertyString("ref").value_or(""), "runtime://map");
	EXPECT_TRUE(instance->getPropertyBool("ready").value_or(false)) << "no scheduler: baked at once";
	EXPECT_TRUE(instance->getPropertyBool("unknown").value_or(false));
	EXPECT_TRUE(instance->getPropertyBool("none").value_or(false));
	const auto texture = context.getRenderer().getTexture("runtime://map");
	ASSERT_NE(texture, nullptr);
	EXPECT_EQ(texture->getSize(), (math::vec2ui{32, 16}));
	m_scene->setEngineContext(nullptr);
}

TEST_F(LuaRender, aRuntimeMeshNeedsAnEngineContext) {
	const auto instance = run("path = mesh.create('x', {0,0,0, 1,0,0, 0,1,0}, {1,2,3})\n"
							  "ok = mesh.update('x', {0,0,0}, {})");
	EXPECT_FALSE(instance->getPropertyBool("ok").value_or(true));
}

TEST_F(LuaRender, anImageTakesARuntimeTextureByItsField) {
	app::EngineContext context;
	m_scene->setEngineContext(&context);
	const auto& image = m_entity.addComponent<scene::component::UiImage>();
	const auto instance = run("local ref = texture.create('scan', 2, 2)\n"
							  "set = entity.set_field(ent, 'UiImage', 'texture', ref)\n"
							  "tinted = entity.set_field(ent, 'UiImage', 'tint', {r = 1, g = 0, b = 0})\n"
							  "name = entity.get_field(ent, 'UiImage', 'texture')");
	EXPECT_TRUE(instance->getPropertyBool("set").value_or(false));
	EXPECT_TRUE(instance->getPropertyBool("tinted").value_or(false));
	EXPECT_EQ(instance->getPropertyString("name").value_or(""), "runtime://scan");
	EXPECT_EQ(image.tint, (math::vec4{1.f, 0.f, 0.f, 1.f})) << "the alpha left out keeps its value";
	EXPECT_EQ(image.texture, context.getRenderer().getTexture("runtime://scan"));
	std::ignore = run("texture.create('scan', 4, 1)\nui.set_image(ent, 'runtime://scan')");
	ASSERT_NE(image.texture, nullptr);
	EXPECT_EQ(image.texture->getSize().x(), 4u) << "the name given to another texture";
	m_scene->setEngineContext(nullptr);
}

TEST_F(LuaRender, aRuntimeTextureIsCreatedAndRewritten) {
	app::EngineContext context;
	m_scene->setEngineContext(&context);
	const auto instance = run("ref = texture.create('scan', 2, 2, {255,0,0,255, 0,255,0,255, 0,0,255,255})\n"
							  "ok = texture.update('scan', {0,0,0,0})\n"
							  "missing = texture.update('nothing', {}) == false");
	EXPECT_EQ(instance->getPropertyString("ref").value_or(""), "runtime://scan");
	EXPECT_TRUE(instance->getPropertyBool("ok").value_or(false));
	EXPECT_TRUE(instance->getPropertyBool("missing").value_or(false));
	const auto texture = context.getRenderer().getTexture("runtime://scan");
	ASSERT_NE(texture, nullptr);
	EXPECT_EQ(texture->getSize().x(), 2u);
	std::ignore = run("texture.create('scan', 4, 1)");
	EXPECT_EQ(context.getRenderer().getTexture("runtime://scan")->getSize().x(), 4u) << "a new size replaces it";
	m_scene->setEngineContext(nullptr);
}
