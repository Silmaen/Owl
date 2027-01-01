/**
 * @file componentsRoundTrip_test.cpp
 * @author Silmaen
 * @date 07/05/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "DummyApp.h"
#include "testHelper.h"

#include <app/Application.h>
#include <core/Log.h>
#include <renderer/gpu/Framebuffer.h>
#include <scene/Entity.h>
#include <scene/Scene.h>
#include <scene/SceneSerializer.h>
#include <scene/component/components.h>

#include <cstdint>

#include <filesystem>
#include <optional>
#include <string>
#include <vector>

using namespace owl;

namespace {

auto makeApp(const char* iName) -> shared<app::Application> { return test::makeDummyApp(iName); }

template<typename Mutate, typename Verify>
void roundTrip(const char* iCaseName, Mutate&& iMutate, Verify&& iVerify) {
	core::Log::init(core::Log::Level::Off);
	auto app = makeApp(iCaseName);
	const auto sc = mkShared<scene::Scene>();
	auto ent = sc->createEntityWithUUID(42, "TestEntity");
	iMutate(ent);
	const scene::SceneSerializer saver(sc);
	const auto fs = std::filesystem::temp_directory_path() / (std::string("owl_rt_") + iCaseName + ".yml");
	EXPECT_TRUE(saver.serialize(fs));
	ASSERT_TRUE(exists(fs));
	const auto sc2 = mkShared<scene::Scene>();
	const scene::SceneSerializer loader(sc2);
	EXPECT_TRUE(loader.deserialize(fs));
	const auto entities = sc2->getAllEntities();
	ASSERT_EQ(entities.size(), 1u);
	iVerify(entities[0]);
	std::filesystem::remove(fs);
	app::Application::invalidate();
	app.reset();
	core::Log::invalidate();
}

}// namespace

TEST(ComponentRoundTrip, UiRect) {
	roundTrip(
			"UiRect",
			[](scene::Entity& iEnt) -> void {
				auto& rect = iEnt.addComponent<scene::component::UiRect>();
				rect.anchorMin = {0.1f, 0.2f};
				rect.anchorMax = {0.9f, 0.8f};
				rect.pivot = {0.25f, 0.75f};
				rect.size = {200.f, 50.f};
				rect.anchorOffset = {-10.f, 5.f};
			},
			[](const scene::Entity& iEnt) -> void {
				const auto& rect = iEnt.getComponent<scene::component::UiRect>();
				EXPECT_NEAR(rect.anchorMin.x(), 0.1f, 0.001f);
				EXPECT_NEAR(rect.anchorMin.y(), 0.2f, 0.001f);
				EXPECT_NEAR(rect.anchorMax.x(), 0.9f, 0.001f);
				EXPECT_NEAR(rect.anchorMax.y(), 0.8f, 0.001f);
				EXPECT_FALSE(rect.getAnchor().has_value());
				EXPECT_NEAR(rect.pivot.x(), 0.25f, 0.001f);
				EXPECT_NEAR(rect.pivot.y(), 0.75f, 0.001f);
				EXPECT_NEAR(rect.size.x(), 200.f, 0.001f);
				EXPECT_NEAR(rect.size.y(), 50.f, 0.001f);
				EXPECT_NEAR(rect.anchorOffset.x(), -10.f, 0.001f);
				EXPECT_NEAR(rect.anchorOffset.y(), 5.f, 0.001f);
			});
}

TEST(ComponentRoundTrip, UiText) {
	roundTrip(
			"UiText",
			[](scene::Entity& iEnt) -> void {
				auto& uiText = iEnt.addComponent<scene::component::UiText>();
				uiText.text = "hello";
				uiText.textKey = "menu.hello";
				uiText.color = {0.1f, 0.2f, 0.3f, 0.4f};
				uiText.fontSize = 24.f;
				uiText.horizontalAlignment = data::fonts::HorizontalAlignment::Right;
				uiText.verticalAlignment = data::fonts::VerticalAlignment::Baseline;
				uiText.wrap = true;
				uiText.fit = data::fonts::TextFit::Shrink;
				uiText.minFontSize = 10.f;
				uiText.kerning = 1.5f;
				uiText.lineSpacing = 2.f;
				uiText.outlineColor = {0.2f, 0.3f, 0.4f, 0.5f};
				uiText.outlineWidth = 2.5f;
				uiText.backgroundColor = {0.6f, 0.7f, 0.8f, 0.9f};
				uiText.backgroundPadding = 6.f;
			},
			[](const scene::Entity& iEnt) -> void {
				const auto& t = iEnt.getComponent<scene::component::UiText>();
				EXPECT_EQ(t.text, "hello");
				EXPECT_EQ(t.textKey, "menu.hello");
				EXPECT_NEAR(t.color.x(), 0.1f, 0.01f);
				EXPECT_NEAR(t.fontSize, 24.f, 0.01f);
				EXPECT_EQ(t.horizontalAlignment, data::fonts::HorizontalAlignment::Right);
				EXPECT_EQ(t.verticalAlignment, data::fonts::VerticalAlignment::Baseline);
				EXPECT_TRUE(t.wrap);
				EXPECT_EQ(t.fit, data::fonts::TextFit::Shrink);
				EXPECT_NEAR(t.minFontSize, 10.f, 0.01f);
				EXPECT_NEAR(t.kerning, 1.5f, 0.01f);
				EXPECT_NEAR(t.lineSpacing, 2.f, 0.01f);
				EXPECT_NEAR(t.outlineColor.y(), 0.3f, 0.01f);
				EXPECT_NEAR(t.outlineWidth, 2.5f, 0.01f);
				EXPECT_NEAR(t.backgroundColor.w(), 0.9f, 0.01f);
				EXPECT_NEAR(t.backgroundPadding, 6.f, 0.01f);
			});
}

TEST(ComponentRoundTrip, UiTextWithoutOutlineOrBox) {
	roundTrip(
			"UiText", [](scene::Entity& iEnt) -> void { iEnt.addComponent<scene::component::UiText>().text = "plain"; },
			[](const scene::Entity& iEnt) -> void {
				const auto& t = iEnt.getComponent<scene::component::UiText>();
				EXPECT_FLOAT_EQ(t.outlineWidth, 0.f);
				EXPECT_FLOAT_EQ(t.backgroundColor.w(), 0.f);
			});
}

TEST(ComponentRoundTrip, TextRendererOutlineAndBox) {
	roundTrip(
			"TextRenderer",
			[](scene::Entity& iEnt) -> void {
				auto& text = iEnt.addComponent<scene::component::Text>();
				text.text = "world";
				text.outlineColor = {0.1f, 0.2f, 0.3f, 0.4f};
				text.outlineWidth = 0.07f;
				text.backgroundColor = {0.5f, 0.6f, 0.7f, 0.8f};
				text.backgroundPadding = 0.3f;
			},
			[](const scene::Entity& iEnt) -> void {
				const auto& t = iEnt.getComponent<scene::component::Text>();
				EXPECT_NEAR(t.outlineColor.z(), 0.3f, 0.01f);
				EXPECT_NEAR(t.outlineWidth, 0.07f, 0.001f);
				EXPECT_NEAR(t.backgroundColor.y(), 0.6f, 0.01f);
				EXPECT_NEAR(t.backgroundPadding, 0.3f, 0.001f);
			});
}

TEST(ComponentRoundTrip, UiButton) {
	roundTrip(
			"UiButton",
			[](scene::Entity& iEnt) -> void {
				auto& b = iEnt.addComponent<scene::component::UiButton>();
				b.normalColor = {0.1f, 0.2f, 0.3f, 1.f};
				b.hoverColor = {0.2f, 0.3f, 0.4f, 1.f};
				b.pressedColor = {0.3f, 0.4f, 0.5f, 1.f};
				b.disabledColor = {0.0f, 0.0f, 0.0f, 0.5f};
				b.onClickCallback = "do_thing";
				b.clickSound = "sounds/ui/click.owlsound";
			},
			[](const scene::Entity& iEnt) -> void {
				const auto& b = iEnt.getComponent<scene::component::UiButton>();
				EXPECT_NEAR(b.normalColor.x(), 0.1f, 0.01f);
				EXPECT_NEAR(b.hoverColor.x(), 0.2f, 0.01f);
				EXPECT_NEAR(b.pressedColor.x(), 0.3f, 0.01f);
				EXPECT_NEAR(b.disabledColor.w(), 0.5f, 0.01f);
				EXPECT_EQ(b.onClickCallback, "do_thing");
				EXPECT_EQ(b.clickSound, "sounds/ui/click.owlsound");
				EXPECT_EQ(b.state, scene::component::UiButton::State::Normal);
			});
}

TEST(ComponentRoundTrip, UiSlider) {
	roundTrip(
			"UiSlider",
			[](scene::Entity& iEnt) -> void {
				auto& s = iEnt.addComponent<scene::component::UiSlider>();
				s.value = 0.6f;
				s.minValue = -1.f;
				s.maxValue = 2.f;
				s.trackColor = {0.1f, 0.1f, 0.1f, 1.f};
				s.fillColor = {0.2f, 0.2f, 0.2f, 1.f};
				s.handleColor = {0.3f, 0.3f, 0.3f, 1.f};
				s.onValueChangedCallback = "value_cb";
				s.clickSound = "sounds/ui/tick.wav";
			},
			[](const scene::Entity& iEnt) -> void {
				const auto& s = iEnt.getComponent<scene::component::UiSlider>();
				EXPECT_NEAR(s.value, 0.6f, 0.001f);
				EXPECT_NEAR(s.minValue, -1.f, 0.001f);
				EXPECT_NEAR(s.maxValue, 2.f, 0.001f);
				EXPECT_NEAR(s.trackColor.x(), 0.1f, 0.01f);
				EXPECT_EQ(s.onValueChangedCallback, "value_cb");
				EXPECT_EQ(s.clickSound, "sounds/ui/tick.wav");
			});
}

TEST(ComponentRoundTrip, UiCheckbox) {
	roundTrip(
			"UiCheckbox",
			[](scene::Entity& iEnt) -> void {
				auto& c = iEnt.addComponent<scene::component::UiCheckbox>();
				c.label = "Music";
				c.checked = true;
				c.enabled = false;
				c.group = "quality";
				c.boxSize = 22.f;
				c.spacing = 4.f;
				c.fontSize = 12.f;
				c.boxColor = {0.1f, 0.1f, 0.1f, 1.f};
				c.checkedColor = {0.3f, 0.4f, 0.5f, 1.f};
				c.markColor = {0.9f, 0.9f, 0.9f, 1.f};
				c.disabledTint = {0.4f, 0.4f, 0.4f, 1.f};
				c.onChangeCallback = "music_cb";
				c.hovered = true;
			},
			[](const scene::Entity& iEnt) -> void {
				const auto& c = iEnt.getComponent<scene::component::UiCheckbox>();
				EXPECT_EQ(c.label, "Music");
				EXPECT_TRUE(c.checked);
				EXPECT_FALSE(c.enabled);
				EXPECT_EQ(c.group, "quality");
				EXPECT_NEAR(c.boxSize, 22.f, 0.001f);
				EXPECT_NEAR(c.spacing, 4.f, 0.001f);
				EXPECT_NEAR(c.fontSize, 12.f, 0.001f);
				EXPECT_NEAR(c.boxColor.x(), 0.1f, 0.01f);
				EXPECT_NEAR(c.checkedColor.z(), 0.5f, 0.01f);
				EXPECT_NEAR(c.markColor.x(), 0.9f, 0.01f);
				EXPECT_NEAR(c.disabledTint.x(), 0.4f, 0.01f);
				EXPECT_EQ(c.onChangeCallback, "music_cb");
				EXPECT_FALSE(c.hovered);
			});
}

TEST(ComponentRoundTrip, UiTree) {
	roundTrip(
			"UiTree",
			[](scene::Entity& iEnt) -> void {
				auto& c = iEnt.addComponent<scene::component::UiTree>();
				c.nodes = {{.text = "Root", .depth = 0, .expanded = false},
						   {.text = "Leaf", .depth = 1, .expanded = true}};
				c.indent = 20.f;
				c.arrowColor = {0.1f, 0.2f, 0.3f, 1.f};
				c.onToggleCallback = "tree_cb";
			},
			[](const scene::Entity& iEnt) -> void {
				const auto& c = iEnt.getComponent<scene::component::UiTree>();
				ASSERT_EQ(c.nodes.size(), 2u);
				EXPECT_EQ(c.nodes[0].text, "Root");
				EXPECT_EQ(c.nodes[0].depth, 0);
				EXPECT_FALSE(c.nodes[0].expanded);
				EXPECT_EQ(c.nodes[1].text, "Leaf");
				EXPECT_EQ(c.nodes[1].depth, 1);
				EXPECT_TRUE(c.nodes[1].expanded);
				EXPECT_NEAR(c.indent, 20.f, 0.001f);
				EXPECT_NEAR(c.arrowColor.z(), 0.3f, 0.01f);
				EXPECT_EQ(c.onToggleCallback, "tree_cb");
			});
}

TEST(ComponentRoundTrip, UiTreeNodeDetailIconAndColour) {
	roundTrip(
			"UiTree",
			[](scene::Entity& iEnt) -> void {
				auto& c = iEnt.addComponent<scene::component::UiTree>();
				c.nodes = {{.text = "Root", .depth = 0, .expanded = true},
						   {.text = "Leaf",
							.depth = 1,
							.expanded = true,
							.detail = "12",
							.icon = "icons/leaf.png",
							.color = math::vec4{0.25f, 0.5f, 0.75f, 1.f},
							.iconFrame = 2,
							.iconColor = math::vec4{0.f, 1.f, 0.f, 0.5f}}};
			},
			[](const scene::Entity& iEnt) -> void {
				const auto& c = iEnt.getComponent<scene::component::UiTree>();
				ASSERT_EQ(c.nodes.size(), 2u);
				EXPECT_TRUE(c.nodes[0].detail.empty());
				EXPECT_TRUE(c.nodes[0].icon.empty());
				EXPECT_FALSE(c.nodes[0].color.has_value());
				EXPECT_EQ(c.nodes[1].detail, "12");
				EXPECT_EQ(c.nodes[1].icon, "icons/leaf.png");
				ASSERT_TRUE(c.nodes[1].color.has_value());
				EXPECT_NEAR(c.nodes[1].color->y(), 0.5f, 0.001f);
				EXPECT_NEAR(c.nodes[1].color->w(), 1.f, 0.001f);
				EXPECT_EQ(c.nodes[0].iconFrame, 0u);
				EXPECT_FALSE(c.nodes[0].iconColor.has_value());
				EXPECT_EQ(c.nodes[1].iconFrame, 2u);
				ASSERT_TRUE(c.nodes[1].iconColor.has_value());
				EXPECT_NEAR(c.nodes[1].iconColor->y(), 1.f, 0.001f);
				EXPECT_NEAR(c.nodes[1].iconColor->w(), 0.5f, 0.001f);
			});
}

TEST(ComponentRoundTrip, UiListIconGrid) {
	roundTrip(
			"UiList",
			[](scene::Entity& iEnt) -> void {
				auto& c = iEnt.addComponent<scene::component::UiList>();
				c.iconColumns = 4;
				c.iconRows = 3;
			},
			[](const scene::Entity& iEnt) -> void {
				const auto& c = iEnt.getComponent<scene::component::UiList>();
				EXPECT_EQ(c.iconColumns, 4u);
				EXPECT_EQ(c.iconRows, 3u);
			});
}

TEST(ComponentRoundTrip, UiDropdown) {
	roundTrip(
			"UiDropdown",
			[](scene::Entity& iEnt) -> void {
				auto& c = iEnt.addComponent<scene::component::UiDropdown>();
				c.options = {"Low", "High"};
				c.selectedIndex = 1;
				c.placeholder = "Pick";
				c.enabled = false;
				c.maxVisible = 4;
				c.fontSize = 12.f;
				c.listColor = {0.1f, 0.1f, 0.1f, 1.f};
				c.listHoverColor = {0.4f, 0.5f, 0.6f, 1.f};
				c.disabledTint = {0.4f, 0.4f, 0.4f, 1.f};
				c.onChangeCallback = "quality_cb";
				c.hovered = true;
			},
			[](const scene::Entity& iEnt) -> void {
				const auto& c = iEnt.getComponent<scene::component::UiDropdown>();
				EXPECT_EQ(c.options, (std::vector<std::string>{"Low", "High"}));
				EXPECT_EQ(c.selectedIndex, 1);
				EXPECT_EQ(c.placeholder, "Pick");
				EXPECT_FALSE(c.enabled);
				EXPECT_EQ(c.maxVisible, 4);
				EXPECT_NEAR(c.fontSize, 12.f, 0.001f);
				EXPECT_NEAR(c.listColor.x(), 0.1f, 0.01f);
				EXPECT_NEAR(c.listHoverColor.z(), 0.6f, 0.01f);
				EXPECT_NEAR(c.disabledTint.x(), 0.4f, 0.01f);
				EXPECT_EQ(c.onChangeCallback, "quality_cb");
				EXPECT_FALSE(c.hovered);
			});
}

TEST(ComponentRoundTrip, UiProgressBar) {
	roundTrip(
			"UiProgressBar",
			[](scene::Entity& iEnt) -> void {
				auto& p = iEnt.addComponent<scene::component::UiProgressBar>();
				p.value = 0.42f;
				p.backgroundColor = {0.05f, 0.05f, 0.05f, 1.f};
				p.fillColor = {0.5f, 0.7f, 0.5f, 1.f};
			},
			[](const scene::Entity& iEnt) -> void {
				const auto& p = iEnt.getComponent<scene::component::UiProgressBar>();
				EXPECT_NEAR(p.value, 0.42f, 0.001f);
				EXPECT_NEAR(p.backgroundColor.x(), 0.05f, 0.01f);
				EXPECT_NEAR(p.fillColor.y(), 0.7f, 0.01f);
			});
}

TEST(ComponentRoundTrip, UiImage) {
	roundTrip(
			"UiImage",
			[](scene::Entity& iEnt) -> void {
				auto& img = iEnt.addComponent<scene::component::UiImage>();
				img.tint = {0.5f, 0.6f, 0.7f, 1.f};
			},
			[](const scene::Entity& iEnt) -> void {
				const auto& img = iEnt.getComponent<scene::component::UiImage>();
				EXPECT_NEAR(img.tint.x(), 0.5f, 0.01f);
				EXPECT_NEAR(img.tint.y(), 0.6f, 0.01f);
			});
}

TEST(ComponentRoundTrip, UiPanel) {
	roundTrip(
			"UiPanel",
			[](scene::Entity& iEnt) -> void {
				auto& p = iEnt.addComponent<scene::component::UiPanel>();
				p.backgroundColor = {0.4f, 0.4f, 0.4f, 0.9f};
				p.box.borderColor = {1.f, 0.8f, 0.f, 1.f};
				p.box.borderWidth = 2.5f;
				p.box.cornerRadius = 6.f;
				p.box.bottomTint = {0.5f, 0.5f, 0.5f, 1.f};
				p.box.shadowColor = {0.f, 0.f, 0.f, 0.5f};
				p.box.shadowOffset = {1.f, 3.f};
				p.box.shadowBlur = 5.f;
				p.box.sliceInsets = {1.f, 2.f, 3.f, 4.f};
				p.style.name = "panel";
				p.style.overrides = scene::component::styleBit(scene::component::UiStyleProperty::Shadow);
				p.clipChildren = true;
			},
			[](const scene::Entity& iEnt) -> void {
				const auto& p = iEnt.getComponent<scene::component::UiPanel>();
				EXPECT_NEAR(p.backgroundColor.w(), 0.9f, 0.01f);
				EXPECT_NEAR(p.box.borderColor.y(), 0.8f, 0.01f);
				EXPECT_NEAR(p.box.borderWidth, 2.5f, 0.01f);
				EXPECT_NEAR(p.box.cornerRadius, 6.f, 0.01f);
				EXPECT_NEAR(p.box.bottomTint.x(), 0.5f, 0.01f);
				EXPECT_NEAR(p.box.shadowColor.w(), 0.5f, 0.01f);
				EXPECT_NEAR(p.box.shadowOffset.y(), 3.f, 0.01f);
				EXPECT_NEAR(p.box.shadowBlur, 5.f, 0.01f);
				EXPECT_EQ(p.style.name, "panel");
				EXPECT_EQ(p.style.overrides, scene::component::styleBit(scene::component::UiStyleProperty::Shadow));
				EXPECT_TRUE(p.clipChildren);
			});
}

TEST(ComponentRoundTrip, Trigger) {
	roundTrip(
			"Trigger",
			[](scene::Entity& iEnt) -> void {
				auto& trig = iEnt.addComponent<scene::component::Trigger>();
				trig.trigger.type = scene::SceneTrigger::TriggerType::Timer;
				trig.trigger.timerDuration = 1.5f;
				trig.trigger.timerRepeating = true;
				trig.trigger.callbackName = "on_tick";
			},
			[](const scene::Entity& iEnt) -> void {
				const auto& t = iEnt.getComponent<scene::component::Trigger>();
				EXPECT_EQ(t.trigger.type, scene::SceneTrigger::TriggerType::Timer);
				EXPECT_NEAR(t.trigger.timerDuration, 1.5f, 0.001f);
				EXPECT_TRUE(t.trigger.timerRepeating);
				EXPECT_EQ(t.trigger.callbackName, "on_tick");
			});
}

TEST(ComponentRoundTrip, TriggerInteraction) {
	roundTrip(
			"TriggerInteraction",
			[](scene::Entity& iEnt) -> void {
				auto& trig = iEnt.addComponent<scene::component::Trigger>();
				trig.trigger.type = scene::SceneTrigger::TriggerType::Interaction;
				trig.trigger.interactionRange = 3.5f;
			},
			[](const scene::Entity& iEnt) -> void {
				const auto& t = iEnt.getComponent<scene::component::Trigger>();
				EXPECT_EQ(t.trigger.type, scene::SceneTrigger::TriggerType::Interaction);
				EXPECT_NEAR(t.trigger.interactionRange, 3.5f, 0.001f);
			});
}

TEST(ComponentRoundTrip, TriggerTeleport) {
	roundTrip(
			"TriggerTeleport",
			[](scene::Entity& iEnt) -> void {
				auto& trig = iEnt.addComponent<scene::component::Trigger>();
				trig.trigger.type = scene::SceneTrigger::TriggerType::Teleport;
				trig.trigger.levelName = "level_2";
				trig.trigger.targetName = "spawn_a";
			},
			[](const scene::Entity& iEnt) -> void {
				const auto& t = iEnt.getComponent<scene::component::Trigger>();
				EXPECT_EQ(t.trigger.levelName, "level_2");
				EXPECT_EQ(t.trigger.targetName, "spawn_a");
			});
}

TEST(ComponentRoundTrip, SoundSource) {
	roundTrip(
			"SoundSource",
			[](scene::Entity& iEnt) -> void {
				auto& [sound] = iEnt.addComponent<scene::component::SoundSource>();
				sound.soundAsset = "music/intro.wav";
				sound.category = scene::SceneSound::Category::Music;
				sound.volume = 0.7f;
				sound.pitch = 1.2f;
				sound.loop = true;
				sound.spatial = true;
				sound.playOnStart = true;
				sound.maxDistance = 25.f;
				sound.rolloff = 0.8f;
			},
			[](const scene::Entity& iEnt) -> void {
				const auto& [sound] = iEnt.getComponent<scene::component::SoundSource>();
				EXPECT_EQ(sound.soundAsset, "music/intro.wav");
				EXPECT_EQ(sound.category, scene::SceneSound::Category::Music);
				EXPECT_NEAR(sound.volume, 0.7f, 0.01f);
				EXPECT_NEAR(sound.pitch, 1.2f, 0.01f);
				EXPECT_TRUE(sound.loop);
				EXPECT_TRUE(sound.spatial);
				EXPECT_TRUE(sound.playOnStart);
				EXPECT_NEAR(sound.maxDistance, 25.f, 0.01f);
				EXPECT_NEAR(sound.rolloff, 0.8f, 0.01f);
			});
}

TEST(ComponentRoundTrip, BackgroundTexture) {
	roundTrip(
			"BackgroundTexture",
			[](scene::Entity& iEnt) -> void {
				auto& bg = iEnt.addComponent<scene::component::BackgroundTexture>();
				bg.mode = scene::component::BackgroundTexture::Mode::Skybox;
				bg.type = scene::component::BackgroundTexture::Type::Gradient;
				bg.color = {0.1f, 0.2f, 0.3f, 1.f};
				bg.topColor = {0.4f, 0.5f, 0.6f, 1.f};
			},
			[](const scene::Entity& iEnt) -> void {
				const auto& bg = iEnt.getComponent<scene::component::BackgroundTexture>();
				EXPECT_EQ(bg.mode, scene::component::BackgroundTexture::Mode::Skybox);
				EXPECT_EQ(bg.type, scene::component::BackgroundTexture::Type::Gradient);
				EXPECT_NEAR(bg.color.x(), 0.1f, 0.01f);
				EXPECT_NEAR(bg.topColor.z(), 0.6f, 0.01f);
			});
}

TEST(ComponentRoundTrip, PrefabLink) {
	roundTrip(
			"PrefabLink",
			[](scene::Entity& iEnt) -> void {
				auto& link = iEnt.addComponent<scene::component::PrefabLink>();
				link.prefabAssetPath = "prefabs/enemy.owlprefab";
				link.syncedVersion = 5;
				link.uuidMapping.push_back({.instanceUuid = 1001, .canonicalUuid = 2001});
				link.uuidMapping.push_back({.instanceUuid = 1002, .canonicalUuid = 2002});
				link.overriddenComponents.emplace_back("2001:Transform");
				link.overriddenComponents.emplace_back("2002:Tag");
			},
			[](const scene::Entity& iEnt) -> void {
				const auto& link = iEnt.getComponent<scene::component::PrefabLink>();
				EXPECT_EQ(link.prefabAssetPath, "prefabs/enemy.owlprefab");
				EXPECT_EQ(link.syncedVersion, 5u);
				ASSERT_EQ(link.uuidMapping.size(), 2u);
				EXPECT_EQ(link.uuidMapping[0].instanceUuid, 1001u);
				EXPECT_EQ(link.uuidMapping[0].canonicalUuid, 2001u);
				ASSERT_EQ(link.overriddenComponents.size(), 2u);
				EXPECT_EQ(link.overriddenComponents[0], "2001:Transform");
			});
}

TEST(ComponentRoundTrip, PhysicBody) {
	roundTrip(
			"PhysicBody",
			[](scene::Entity& iEnt) -> void {
				auto& [body] = iEnt.addComponent<scene::component::PhysicBody>();
				body.type = scene::SceneBody::BodyType::Kinematic;
				body.density = 2.f;
				body.friction = 0.4f;
				body.restitution = 0.7f;
				body.fixedRotation = true;
				body.colliderSize = {2.f, 1.f, 1.f};
			},
			[](const scene::Entity& iEnt) -> void {
				const auto& [body] = iEnt.getComponent<scene::component::PhysicBody>();
				EXPECT_EQ(body.type, scene::SceneBody::BodyType::Kinematic);
				EXPECT_NEAR(body.density, 2.f, 0.01f);
				EXPECT_NEAR(body.friction, 0.4f, 0.01f);
				EXPECT_NEAR(body.restitution, 0.7f, 0.01f);
				EXPECT_TRUE(body.fixedRotation);
				EXPECT_NEAR(body.colliderSize.x(), 2.f, 0.01f);
				EXPECT_NEAR(body.colliderSize.y(), 1.f, 0.01f);
			});
}

TEST(UiRect, ComputeBoundsAcrossAllAnchors) {
	using A = scene::component::UiRect::Anchor;
	const scene::component::UiRect::Bounds parent{.position = {10.f, 20.f}, .size = {200.f, 100.f}};
	scene::component::UiRect rect;
	rect.size = {0.f, 0.f};
	struct Expected {
		A anchor;
		math::vec2 point;
	};
	for (const auto& [anchor, point]:
		 {Expected{A::TopLeft, {10.f, 20.f}}, Expected{A::TopCenter, {110.f, 20.f}},
		  Expected{A::TopRight, {210.f, 20.f}}, Expected{A::MiddleLeft, {10.f, 70.f}},
		  Expected{A::Center, {110.f, 70.f}}, Expected{A::MiddleRight, {210.f, 70.f}},
		  Expected{A::BottomLeft, {10.f, 120.f}}, Expected{A::BottomCenter, {110.f, 120.f}},
		  Expected{A::BottomRight, {210.f, 120.f}}}) {
		rect.setAnchor(anchor);
		EXPECT_EQ(rect.getAnchor(), anchor);
		const auto bounds = rect.computeBounds(parent);
		EXPECT_NEAR(bounds.position.x(), point.x(), 0.001f);
		EXPECT_NEAR(bounds.position.y(), point.y(), 0.001f);
	}
}

TEST(UiRect, ComputeBoundsWithPivotAndOffset) {
	scene::component::UiRect rect;
	rect.setAnchor(scene::component::UiRect::Anchor::TopLeft);
	rect.pivot = {1.f, 1.f};
	rect.size = {40.f, 20.f};
	rect.anchorOffset = {50.f, 30.f};
	const auto bounds = rect.computeBounds({.position = {0.f, 0.f}, .size = {100.f, 100.f}});
	// The bottom-right corner (pivot 1, 1) sits on the anchor plus the offset.
	EXPECT_NEAR(bounds.position.x(), 10.f, 0.001f);
	EXPECT_NEAR(bounds.position.y(), 10.f, 0.001f);
	EXPECT_NEAR(bounds.size.x(), 40.f, 0.001f);
	EXPECT_NEAR(bounds.size.y(), 20.f, 0.001f);
}

TEST(UiRect, StretchedAnchorsFollowTheParent) {
	scene::component::UiRect rect;
	rect.anchorMin = {0.f, 0.f};
	rect.anchorMax = {1.f, 0.f};
	rect.pivot = {0.5f, 0.f};
	rect.size = {-20.f, 30.f};
	rect.anchorOffset = {0.f, 5.f};
	EXPECT_FALSE(rect.getAnchor().has_value());
	for (const float width: {200.f, 640.f}) {
		const auto bounds = rect.computeBounds({.position = {0.f, 0.f}, .size = {width, 100.f}});
		EXPECT_NEAR(bounds.position.x(), 10.f, 0.001f);
		EXPECT_NEAR(bounds.position.y(), 5.f, 0.001f);
		EXPECT_NEAR(bounds.size.x(), width - 20.f, 0.001f);
		EXPECT_NEAR(bounds.size.y(), 30.f, 0.001f);
	}
	const scene::component::UiRect::Bounds square{.position = {0.f, 0.f}, .size = {10.f, 10.f}};
	EXPECT_TRUE(square.contains({10.f, 0.f}));
	EXPECT_FALSE(square.contains({10.1f, 0.f}));
}

TEST(ComponentRoundTrip, VoxelWorld) {
	roundTrip(
			"VoxelWorld",
			[](scene::Entity& iEnt) -> void {
				auto& vw = iEnt.addComponent<scene::component::VoxelWorld>();
				data::voxel::BlockType stone;
				stone.name = "stone";
				stone.renderKind = data::voxel::BlockRenderKind::Opaque;
				stone.solid = true;
				stone.setAllFaces(1);
				stone.surface.roughness = 0.8f;
				stone.surface.emissive = 1.5f;
				const data::voxel::BlockId stoneId = vw.registry.registerBlock(stone);
				vw.world.setBlock(math::vec3i{1, 2, 3}, stoneId);
				vw.world.setBlock(math::vec3i{-1, 0, 0}, stoneId);
				vw.tilesetPath = "tilesets/world_platform.owltileset";
				vw.sunDirection = math::vec3{0.1f, -0.9f, 0.2f};
				vw.ambient = math::vec3{0.2f, 0.3f, 0.4f};
				vw.ambientOcclusion = false;
				vw.editorStreamRadius = 12;
				vw.editorStreamHeight = 5;
			},
			[](const scene::Entity& iEnt) -> void {
				ASSERT_TRUE(iEnt.hasComponent<scene::component::VoxelWorld>());
				const auto& vw = iEnt.getComponent<scene::component::VoxelWorld>();
				ASSERT_EQ(vw.registry.count(), 2u);// air + stone
				EXPECT_EQ(vw.registry.get(1).name, "stone");
				EXPECT_FLOAT_EQ(vw.registry.get(1).surface.roughness, 0.8f);
				EXPECT_FLOAT_EQ(vw.registry.get(1).surface.emissive, 1.5f);
				EXPECT_EQ(vw.world.getBlock(math::vec3i{1, 2, 3}), 1u);
				EXPECT_EQ(vw.world.getBlock(math::vec3i{-1, 0, 0}), 1u);
				EXPECT_EQ(vw.world.getBlock(math::vec3i{5, 5, 5}), data::voxel::g_AirBlock);
				EXPECT_EQ(vw.tilesetPath.generic_string(), "tilesets/world_platform.owltileset");
				EXPECT_FLOAT_EQ(vw.sunDirection.y(), -0.9f);
				EXPECT_FLOAT_EQ(vw.ambient.z(), 0.4f);
				EXPECT_FALSE(vw.ambientOcclusion);
				EXPECT_EQ(vw.editorStreamRadius, 12);
				EXPECT_EQ(vw.editorStreamHeight, 5);
			});
}

TEST(ComponentRoundTrip, CameraPostProcess) {
	roundTrip(
			"CameraPostProcess",
			[](scene::Entity& iEnt) -> void {
				auto& cam = iEnt.addComponent<scene::component::Camera>();
				renderer::PostProcessSettings settings;
				settings.exposure = 1.5f;
				settings.bloom = true;
				settings.bloomThreshold = 0.8f;
				settings.bloomKnee = 0.25f;
				settings.bloomIntensity = 0.4f;
				settings.bloomScatter = 0.9f;
				settings.vignette = true;
				settings.vignetteIntensity = 0.6f;
				settings.vignetteSmoothness = 0.2f;
				settings.vignetteColor = {0.1f, 0.2f, 0.3f};
				settings.lut = "luts/warm.cube";
				settings.lutContribution = 0.5f;
				settings.chromaticAberration = true;
				settings.chromaticAberrationIntensity = 0.7f;
				settings.filmGrain = true;
				settings.filmGrainIntensity = 0.4f;
				settings.filmGrainSize = 2.5f;
				settings.depthOfField = true;
				settings.focusDistance = 7.5f;
				settings.focusRange = 2.5f;
				settings.bokehRadius = 12.f;
				settings.motionBlur = true;
				settings.motionBlurIntensity = 0.75f;
				settings.lensFlare = true;
				settings.lensFlareIntensity = 2.5f;
				settings.lensFlareGhosts = 6;
				settings.lensFlareSpacing = 0.3f;
				settings.lensFlareHalo = 0.5f;
				settings.lensFlareSize = 0.2f;
				settings.antiAliasing = true;
				settings.antiAliasingThreshold = 0.2f;
				settings.antiAliasingSubpixel = 0.4f;
				cam.camera.setPostProcess(settings);
			},
			[](const scene::Entity& iEnt) -> void {
				ASSERT_TRUE(iEnt.hasComponent<scene::component::Camera>());
				const auto& settings = iEnt.getComponent<scene::component::Camera>().camera.getPostProcess();
				EXPECT_FLOAT_EQ(settings.exposure, 1.5f);
				EXPECT_TRUE(settings.bloom);
				EXPECT_FLOAT_EQ(settings.bloomThreshold, 0.8f);
				EXPECT_FLOAT_EQ(settings.bloomKnee, 0.25f);
				EXPECT_FLOAT_EQ(settings.bloomIntensity, 0.4f);
				EXPECT_FLOAT_EQ(settings.bloomScatter, 0.9f);
				EXPECT_TRUE(settings.vignette);
				EXPECT_FLOAT_EQ(settings.vignetteIntensity, 0.6f);
				EXPECT_FLOAT_EQ(settings.vignetteSmoothness, 0.2f);
				EXPECT_FLOAT_EQ(settings.vignetteColor.y(), 0.2f);
				EXPECT_EQ(settings.lut, "luts/warm.cube");
				EXPECT_FLOAT_EQ(settings.lutContribution, 0.5f);
				EXPECT_TRUE(settings.chromaticAberration);
				EXPECT_FLOAT_EQ(settings.chromaticAberrationIntensity, 0.7f);
				EXPECT_TRUE(settings.filmGrain);
				EXPECT_FLOAT_EQ(settings.filmGrainIntensity, 0.4f);
				EXPECT_FLOAT_EQ(settings.filmGrainSize, 2.5f);
				EXPECT_TRUE(settings.depthOfField);
				EXPECT_FLOAT_EQ(settings.focusDistance, 7.5f);
				EXPECT_FLOAT_EQ(settings.focusRange, 2.5f);
				EXPECT_FLOAT_EQ(settings.bokehRadius, 12.f);
				EXPECT_TRUE(settings.motionBlur);
				EXPECT_FLOAT_EQ(settings.motionBlurIntensity, 0.75f);
				EXPECT_TRUE(settings.lensFlare);
				EXPECT_FLOAT_EQ(settings.lensFlareIntensity, 2.5f);
				EXPECT_EQ(settings.lensFlareGhosts, 6u);
				EXPECT_FLOAT_EQ(settings.lensFlareSpacing, 0.3f);
				EXPECT_FLOAT_EQ(settings.lensFlareHalo, 0.5f);
				EXPECT_FLOAT_EQ(settings.lensFlareSize, 0.2f);
				EXPECT_TRUE(settings.antiAliasing);
				EXPECT_FLOAT_EQ(settings.antiAliasingThreshold, 0.2f);
				EXPECT_FLOAT_EQ(settings.antiAliasingSubpixel, 0.4f);
			});
}

TEST(ComponentRoundTrip, CameraWithoutPostProcessKeepsTheDefaults) {
	roundTrip(
			"CameraDefaultPostProcess",
			[](scene::Entity& iEnt) -> void { iEnt.addComponent<scene::component::Camera>(); },
			[](const scene::Entity& iEnt) -> void {
				const auto& settings = iEnt.getComponent<scene::component::Camera>().camera.getPostProcess();
				const renderer::PostProcessSettings defaults;
				EXPECT_FLOAT_EQ(settings.exposure, defaults.exposure);
				EXPECT_EQ(settings.bloom, defaults.bloom);
				EXPECT_TRUE(settings.lut.empty());
			});
}

TEST(ComponentRoundTrip, Environment) {
	roundTrip(
			"Environment",
			[](scene::Entity& iEnt) -> void {
				auto& env = iEnt.addComponent<scene::component::Environment>();
				env.hdri = "hdri/studio.hdr";
				env.intensity = 1.75f;
				env.rotation = 0.5f;
				env.showSky = false;
				env.ambient = math::vec3{0.1f, 0.2f, 0.3f};
				env.filterSky = true;
				env.sunDisc = 0.6f;
				env.stars = 0.25f;
			},
			[](const scene::Entity& iEnt) -> void {
				ASSERT_TRUE(iEnt.hasComponent<scene::component::Environment>());
				const auto& env = iEnt.getComponent<scene::component::Environment>();
				EXPECT_EQ(env.hdri.generic_string(), "hdri/studio.hdr");
				EXPECT_FLOAT_EQ(env.intensity, 1.75f);
				EXPECT_FLOAT_EQ(env.rotation, 0.5f);
				EXPECT_FALSE(env.showSky);
				EXPECT_FLOAT_EQ(env.ambient.z(), 0.3f);
				EXPECT_TRUE(env.filterSky);
				EXPECT_FLOAT_EQ(env.sunDisc, 0.6f);
				EXPECT_FLOAT_EQ(env.stars, 0.25f);
			});
}

TEST(ComponentRoundTrip, FlyCamera) {
	roundTrip(
			"FlyCamera",
			[](scene::Entity& iEnt) -> void {
				auto& fly = iEnt.addComponent<scene::component::FlyCamera>();
				fly.moveSpeed = 12.5f;
				fly.lookSpeed = 2.25f;
			},
			[](const scene::Entity& iEnt) -> void {
				ASSERT_TRUE(iEnt.hasComponent<scene::component::FlyCamera>());
				const auto& fly = iEnt.getComponent<scene::component::FlyCamera>();
				EXPECT_FLOAT_EQ(fly.moveSpeed, 12.5f);
				EXPECT_FLOAT_EQ(fly.lookSpeed, 2.25f);
			});
}

TEST(ComponentRoundTrip, ShipController) {
	roundTrip(
			"ShipController",
			[](scene::Entity& iEnt) -> void {
				auto& ship = iEnt.addComponent<scene::component::ShipController>();
				ship.enabled = false;
				ship.thrust = 20.5f;
				ship.strafeThrust = 4.25f;
				ship.maxSpeed = 80.f;
				ship.turnRate = 0.9f;
				ship.rollRate = 2.f;
				ship.mouseSensitivity = 0.003f;
				ship.angularResponse = 4.f;
				ship.assistDamping = 0.75f;
				ship.flightAssist = false;
				ship.captureCursor = false;
				ship.mouseSteer = false;
				ship.invertPitch = true;
				ship.levelRate = 1.5f;
				ship.maxPitch = 1.1f;
				ship.throttleRate = 0.6f;
				ship.minThrottle = -0.4f;
				ship.m_velocity = {1.f, 2.f, 3.f};
				ship.m_throttle = 0.5f;
			},
			[](const scene::Entity& iEnt) -> void {
				ASSERT_TRUE(iEnt.hasComponent<scene::component::ShipController>());
				const auto& ship = iEnt.getComponent<scene::component::ShipController>();
				EXPECT_FALSE(ship.enabled);
				EXPECT_FLOAT_EQ(ship.thrust, 20.5f);
				EXPECT_FLOAT_EQ(ship.strafeThrust, 4.25f);
				EXPECT_FLOAT_EQ(ship.maxSpeed, 80.f);
				EXPECT_FLOAT_EQ(ship.turnRate, 0.9f);
				EXPECT_FLOAT_EQ(ship.rollRate, 2.f);
				EXPECT_FLOAT_EQ(ship.mouseSensitivity, 0.003f);
				EXPECT_FLOAT_EQ(ship.angularResponse, 4.f);
				EXPECT_FLOAT_EQ(ship.assistDamping, 0.75f);
				EXPECT_FALSE(ship.flightAssist);
				EXPECT_FALSE(ship.captureCursor);
				EXPECT_FALSE(ship.mouseSteer);
				EXPECT_TRUE(ship.invertPitch);
				EXPECT_FLOAT_EQ(ship.levelRate, 1.5f);
				EXPECT_FLOAT_EQ(ship.maxPitch, 1.1f);
				EXPECT_FLOAT_EQ(ship.throttleRate, 0.6f);
				EXPECT_FLOAT_EQ(ship.minThrottle, -0.4f);
				EXPECT_FLOAT_EQ(ship.getSpeed(), 0.f);
				EXPECT_FLOAT_EQ(ship.m_throttle, 0.f);
			});
}

TEST(ComponentRoundTrip, ShipControllerWithoutRotationalInertia) {
	roundTrip(
			"ShipController",
			[](scene::Entity& iEnt) -> void {
				iEnt.addComponent<scene::component::ShipController>().angularResponse = 0.f;
			},
			[](const scene::Entity& iEnt) -> void {
				const auto& ship = iEnt.getComponent<scene::component::ShipController>();
				EXPECT_FLOAT_EQ(ship.angularResponse, 0.f);
				EXPECT_TRUE(ship.mouseSteer);
			});
}

TEST(ComponentRoundTrip, LightCascadeSplits) {
	roundTrip(
			"LightCascadeSplits",
			[](scene::Entity& iEnt) -> void {
				auto& light = iEnt.addComponent<scene::component::Light>();
				light.type = scene::component::Light::Type::Directional;
				light.cascadeSplits = {20.f, 200.f, 2000.f};
				light.cascadeSplitBlend = 0.4f;
			},
			[](const scene::Entity& iEnt) -> void {
				const auto& light = iEnt.getComponent<scene::component::Light>();
				EXPECT_EQ(light.cascadeSplits, (std::vector<float>{20.f, 200.f, 2000.f}));
				EXPECT_NEAR(light.cascadeSplitBlend, 0.4f, 1e-6f);
			});
}

TEST(ComponentRoundTrip, LightFlicker) {
	roundTrip(
			"LightFlicker",
			[](scene::Entity& iEnt) -> void {
				auto& flicker = iEnt.addComponent<scene::component::LightFlicker>();
				flicker.style = scene::component::LightFlicker::Style::Candle;
				flicker.enabled = false;
				flicker.amplitude = 0.35f;
				flicker.speed = 1.5f;
				flicker.seed = 913.f;
				flicker.colorShift = {0.f, 0.06f, 0.04f};
				flicker.positionJitter = {0.004f, 0.f, 0.004f};
				flicker.dipRate = 0.55f;
				flicker.dipDepth = 0.4f;
				flicker.follow = core::UUID{77};
				flicker.scaleResponse = {0.1f, 0.35f, 0.1f};
			},
			[](const scene::Entity& iEnt) -> void {
				ASSERT_TRUE(iEnt.hasComponent<scene::component::LightFlicker>());
				const auto& flicker = iEnt.getComponent<scene::component::LightFlicker>();
				EXPECT_EQ(flicker.style, scene::component::LightFlicker::Style::Candle);
				EXPECT_FALSE(flicker.enabled);
				EXPECT_FLOAT_EQ(flicker.amplitude, 0.35f);
				EXPECT_FLOAT_EQ(flicker.speed, 1.5f);
				EXPECT_FLOAT_EQ(flicker.seed, 913.f);
				EXPECT_FLOAT_EQ(flicker.colorShift.y(), 0.06f);
				EXPECT_FLOAT_EQ(flicker.positionJitter.z(), 0.004f);
				EXPECT_FLOAT_EQ(flicker.dipRate, 0.55f);
				EXPECT_FLOAT_EQ(flicker.dipDepth, 0.4f);
				EXPECT_EQ(flicker.follow, core::UUID{77});
				EXPECT_FLOAT_EQ(flicker.scaleResponse.y(), 0.35f);
			});
}

TEST(ComponentRoundTrip, ParticleEmitter) {
	roundTrip(
			"ParticleEmitter",
			[](scene::Entity& iEnt) -> void {
				auto& emitter = iEnt.addComponent<scene::component::ParticleEmitter>();
				emitter.playOnStart = false;
				auto& settings = emitter.settings;
				settings.maxParticles = 300;
				settings.rate = 12.5f;
				settings.burst = 7;
				settings.duration = 3.f;
				settings.loop = false;
				settings.lifetimeMin = 0.5f;
				settings.lifetimeMax = 1.5f;
				settings.shape = renderer::ParticleShape::Box;
				settings.shapeSize = {1.f, 2.f, 3.f};
				settings.coneAngle = 0.7f;
				settings.speedMin = 0.25f;
				settings.speedMax = 0.75f;
				settings.velocity = {0.f, 1.f, 0.f};
				settings.gravity = {0.f, -2.f, 0.f};
				settings.drag = 0.3f;
				settings.sizeMin = 0.05f;
				settings.sizeMax = 0.5f;
				settings.sizeOverLife.addKey({0.f, 1.f});
				settings.sizeOverLife.addKey({1.f, 0.25f});
				settings.spinMin = -1.f;
				settings.spinMax = 2.f;
				settings.color = {1.f, 0.5f, 0.25f, 0.8f};
				settings.colorOverLife.addKey({.time = 0.5f, .color = {0.f, 1.f, 0.f, 0.5f}});
				settings.emissive = 1200.f;
				settings.blend = renderer::ParticleBlend::Alpha;
				settings.space = renderer::ParticleSpace::Local;
				settings.trailLength = 5;
				settings.trailInterval = 0.02f;
				settings.trailWidth = 0.9f;
				settings.seed = 42;
			},
			[](const scene::Entity& iEnt) -> void {
				ASSERT_TRUE(iEnt.hasComponent<scene::component::ParticleEmitter>());
				const auto& emitter = iEnt.getComponent<scene::component::ParticleEmitter>();
				const auto& settings = emitter.settings;
				EXPECT_FALSE(emitter.playOnStart);
				EXPECT_EQ(settings.maxParticles, 300u);
				EXPECT_FLOAT_EQ(settings.rate, 12.5f);
				EXPECT_EQ(settings.burst, 7u);
				EXPECT_FLOAT_EQ(settings.duration, 3.f);
				EXPECT_FALSE(settings.loop);
				EXPECT_FLOAT_EQ(settings.lifetimeMin, 0.5f);
				EXPECT_FLOAT_EQ(settings.lifetimeMax, 1.5f);
				EXPECT_EQ(settings.shape, renderer::ParticleShape::Box);
				EXPECT_FLOAT_EQ(settings.shapeSize.z(), 3.f);
				EXPECT_FLOAT_EQ(settings.coneAngle, 0.7f);
				EXPECT_FLOAT_EQ(settings.speedMax, 0.75f);
				EXPECT_FLOAT_EQ(settings.velocity.y(), 1.f);
				EXPECT_FLOAT_EQ(settings.gravity.y(), -2.f);
				EXPECT_FLOAT_EQ(settings.drag, 0.3f);
				EXPECT_FLOAT_EQ(settings.sizeMax, 0.5f);
				ASSERT_EQ(settings.sizeOverLife.keyCount(), 2u);
				EXPECT_FLOAT_EQ(settings.sizeOverLife.key(1).value, 0.25f);
				EXPECT_FLOAT_EQ(settings.spinMax, 2.f);
				EXPECT_FLOAT_EQ(settings.color.w(), 0.8f);
				ASSERT_EQ(settings.colorOverLife.keys.size(), 1u);
				EXPECT_FLOAT_EQ(settings.colorOverLife.keys[0].color.y(), 1.f);
				EXPECT_FLOAT_EQ(settings.emissive, 1200.f);
				EXPECT_EQ(settings.blend, renderer::ParticleBlend::Alpha);
				EXPECT_EQ(settings.space, renderer::ParticleSpace::Local);
				EXPECT_EQ(settings.trailLength, 5u);
				EXPECT_FLOAT_EQ(settings.trailInterval, 0.02f);
				EXPECT_FLOAT_EQ(settings.trailWidth, 0.9f);
				EXPECT_EQ(settings.seed, 42u);
			});
}

TEST(ComponentRoundTrip, Trail) {
	roundTrip(
			"Trail",
			[](scene::Entity& iEnt) -> void {
				auto& trail = iEnt.addComponent<scene::component::Trail>();
				trail.enabled = false;
				trail.lifetime = 1.25f;
				trail.minDistance = 0.2f;
				trail.maxPoints = 64;
				trail.width = 0.4f;
				trail.widthOverLength.addKey({0.f, 1.f});
				trail.color = {0.2f, 0.4f, 1.f, 1.f};
				trail.colorOverLength.addKey({.time = 1.f, .color = {1.f, 1.f, 1.f, 0.f}});
				trail.emissive = 500.f;
				trail.blend = renderer::ParticleBlend::Alpha;
			},
			[](const scene::Entity& iEnt) -> void {
				ASSERT_TRUE(iEnt.hasComponent<scene::component::Trail>());
				const auto& trail = iEnt.getComponent<scene::component::Trail>();
				EXPECT_FALSE(trail.enabled);
				EXPECT_FLOAT_EQ(trail.lifetime, 1.25f);
				EXPECT_FLOAT_EQ(trail.minDistance, 0.2f);
				EXPECT_EQ(trail.maxPoints, 64u);
				EXPECT_FLOAT_EQ(trail.width, 0.4f);
				EXPECT_EQ(trail.widthOverLength.keyCount(), 1u);
				EXPECT_FLOAT_EQ(trail.color.z(), 1.f);
				ASSERT_EQ(trail.colorOverLength.keys.size(), 1u);
				EXPECT_FLOAT_EQ(trail.emissive, 500.f);
				EXPECT_EQ(trail.blend, renderer::ParticleBlend::Alpha);
			});
}

TEST(ComponentRoundTrip, Oscillator) {
	roundTrip(
			"Oscillator",
			[](scene::Entity& iEnt) -> void {
				auto& oscillator = iEnt.addComponent<scene::component::Oscillator>();
				oscillator.enabled = false;
				oscillator.offset = {0.f, 3.f, 0.5f};
				oscillator.period = 6.f;
				oscillator.phase = 0.25f;
				oscillator.easing = scene::component::Oscillator::Easing::Smooth;
			},
			[](const scene::Entity& iEnt) -> void {
				ASSERT_TRUE(iEnt.hasComponent<scene::component::Oscillator>());
				const auto& oscillator = iEnt.getComponent<scene::component::Oscillator>();
				EXPECT_FALSE(oscillator.enabled);
				EXPECT_FLOAT_EQ(oscillator.offset.y(), 3.f);
				EXPECT_FLOAT_EQ(oscillator.offset.z(), 0.5f);
				EXPECT_FLOAT_EQ(oscillator.period, 6.f);
				EXPECT_FLOAT_EQ(oscillator.phase, 0.25f);
				EXPECT_EQ(oscillator.easing, scene::component::Oscillator::Easing::Smooth);
			});
}

TEST(ComponentRoundTrip, Patrol) {
	roundTrip(
			"Patrol",
			[](scene::Entity& iEnt) -> void {
				auto& patrol = iEnt.addComponent<scene::component::Patrol>();
				patrol.waypoints = {{1.f, 2.f, 0.f}, {3.f, 4.f, 0.f}, {5.f, 6.f, 0.f}};
				patrol.mode = scene::component::Patrol::Mode::Loop;
				patrol.speed = 2.5f;
				patrol.waitTime = 0.75f;
				patrol.wanderRadius = 3.f;
				patrol.seed = 9.f;
				patrol.faceDirection = true;
				patrol.hopHeight = 0.06f;
				patrol.hopRate = 7.f;
			},
			[](const scene::Entity& iEnt) -> void {
				ASSERT_TRUE(iEnt.hasComponent<scene::component::Patrol>());
				const auto& patrol = iEnt.getComponent<scene::component::Patrol>();
				ASSERT_EQ(patrol.waypoints.size(), 3u);
				EXPECT_FLOAT_EQ(patrol.waypoints[1].y(), 4.f);
				EXPECT_EQ(patrol.mode, scene::component::Patrol::Mode::Loop);
				EXPECT_FLOAT_EQ(patrol.speed, 2.5f);
				EXPECT_FLOAT_EQ(patrol.waitTime, 0.75f);
				EXPECT_FLOAT_EQ(patrol.wanderRadius, 3.f);
				EXPECT_FLOAT_EQ(patrol.seed, 9.f);
				EXPECT_TRUE(patrol.faceDirection);
				EXPECT_FLOAT_EQ(patrol.hopHeight, 0.06f);
				EXPECT_FLOAT_EQ(patrol.hopRate, 7.f);
			});
}

TEST(ComponentRoundTrip, WorldPosition) {
	roundTrip(
			"WorldPosition",
			[](scene::Entity& iEnt) -> void {
				iEnt.addComponent<scene::component::WorldPosition>().position = {1.5e11 + 0.25, -7.0e8, 3.0};
			},
			[](const scene::Entity& iEnt) -> void {
				ASSERT_TRUE(iEnt.hasComponent<scene::component::WorldPosition>());
				const auto& world = iEnt.getComponent<scene::component::WorldPosition>();
				EXPECT_DOUBLE_EQ(world.position.x(), 1.5e11 + 0.25);
				EXPECT_DOUBLE_EQ(world.position.y(), -7.0e8);
				EXPECT_DOUBLE_EQ(world.position.z(), 3.0);
				EXPECT_FALSE(world.m_synced);
			});
}

TEST(ComponentRoundTrip, Drift) {
	roundTrip(
			"Drift",
			[](scene::Entity& iEnt) -> void {
				auto& drift = iEnt.addComponent<scene::component::Drift>();
				drift.enabled = false;
				drift.velocity = {0.3f, 0.1f, 0.f};
				drift.range = {20.f, 5.f, 0.f};
				drift.cameraFollow = 0.6f;
			},
			[](const scene::Entity& iEnt) -> void {
				ASSERT_TRUE(iEnt.hasComponent<scene::component::Drift>());
				const auto& drift = iEnt.getComponent<scene::component::Drift>();
				EXPECT_FALSE(drift.enabled);
				EXPECT_FLOAT_EQ(drift.velocity.y(), 0.1f);
				EXPECT_FLOAT_EQ(drift.range.x(), 20.f);
				EXPECT_FLOAT_EQ(drift.cameraFollow, 0.6f);
			});
}

TEST(ComponentRoundTrip, GravitySource) {
	roundTrip(
			"GravitySource",
			[](scene::Entity& iEnt) -> void {
				auto& source = iEnt.addComponent<scene::component::GravitySource>();
				source.type = scene::component::GravitySource::Type::Point;
				source.enabled = false;
				source.strength = 3.5f;
				source.radius = 12.f;
				source.range = 80.f;
				source.direction = {0.f, 0.f, -1.f};
			},
			[](const scene::Entity& iEnt) -> void {
				ASSERT_TRUE(iEnt.hasComponent<scene::component::GravitySource>());
				const auto& source = iEnt.getComponent<scene::component::GravitySource>();
				EXPECT_EQ(source.type, scene::component::GravitySource::Type::Point);
				EXPECT_FALSE(source.enabled);
				EXPECT_FLOAT_EQ(source.strength, 3.5f);
				EXPECT_FLOAT_EQ(source.radius, 12.f);
				EXPECT_FLOAT_EQ(source.range, 80.f);
				EXPECT_FLOAT_EQ(source.direction.z(), -1.f);
			});
}

TEST(ComponentRoundTrip, Spin) {
	roundTrip(
			"Spin",
			[](scene::Entity& iEnt) -> void {
				auto& spin = iEnt.addComponent<scene::component::Spin>();
				spin.enabled = false;
				spin.axis = {0.f, 0.8f, 0.6f};
				spin.period = -86'164.1;
				spin.angle = 123.25;
			},
			[](const scene::Entity& iEnt) -> void {
				ASSERT_TRUE(iEnt.hasComponent<scene::component::Spin>());
				const auto& spin = iEnt.getComponent<scene::component::Spin>();
				EXPECT_FALSE(spin.enabled);
				EXPECT_FLOAT_EQ(spin.axis.y(), 0.8f);
				EXPECT_FLOAT_EQ(spin.axis.z(), 0.6f);
				EXPECT_DOUBLE_EQ(spin.period, -86'164.1);
				EXPECT_DOUBLE_EQ(spin.angle, 123.25);
			});
}

TEST(ComponentRoundTrip, SixDofJoint) {
	roundTrip(
			"PhysicJoint",
			[](scene::Entity& iEnt) -> void {
				auto& joint = iEnt.addComponent<scene::component::PhysicJoint>().joint;
				joint.type = scene::SceneJoint::Type::SixDof;
				joint.linearMode = {scene::SceneJoint::AxisMode::Free, scene::SceneJoint::AxisMode::Limited,
									scene::SceneJoint::AxisMode::Locked};
				joint.angularMode = {scene::SceneJoint::AxisMode::Locked, scene::SceneJoint::AxisMode::Limited,
									 scene::SceneJoint::AxisMode::Free};
				joint.linearLower = {0.f, -0.25f, 0.f};
				joint.linearUpper = {0.f, 0.5f, 0.f};
				joint.angularLower = {0.f, -0.5f, 0.f};
				joint.angularUpper = {0.f, 0.75f, 0.f};
				joint.springFrequency = 2.5f;
				joint.springDamping = 0.3f;
				joint.breakForce = 900.f;
			},
			[](const scene::Entity& iEnt) -> void {
				ASSERT_TRUE(iEnt.hasComponent<scene::component::PhysicJoint>());
				const auto& joint = iEnt.getComponent<scene::component::PhysicJoint>().joint;
				EXPECT_EQ(joint.type, scene::SceneJoint::Type::SixDof);
				EXPECT_EQ(joint.linearMode[0], scene::SceneJoint::AxisMode::Free);
				EXPECT_EQ(joint.linearMode[1], scene::SceneJoint::AxisMode::Limited);
				EXPECT_EQ(joint.linearMode[2], scene::SceneJoint::AxisMode::Locked);
				EXPECT_EQ(joint.angularMode[1], scene::SceneJoint::AxisMode::Limited);
				EXPECT_EQ(joint.angularMode[2], scene::SceneJoint::AxisMode::Free);
				EXPECT_FLOAT_EQ(joint.linearLower.y(), -0.25f);
				EXPECT_FLOAT_EQ(joint.linearUpper.y(), 0.5f);
				EXPECT_FLOAT_EQ(joint.angularLower.y(), -0.5f);
				EXPECT_FLOAT_EQ(joint.angularUpper.y(), 0.75f);
				EXPECT_FLOAT_EQ(joint.springFrequency, 2.5f);
				EXPECT_FLOAT_EQ(joint.springDamping, 0.3f);
				EXPECT_FLOAT_EQ(joint.breakForce, 900.f);
			});
}

TEST(ComponentRoundTrip, WheeledVehicle) {
	roundTrip(
			"WheeledVehicle",
			[](scene::Entity& iEnt) -> void {
				auto& vehicle = iEnt.addComponent<scene::component::WheeledVehicle>();
				vehicle.up = {0.f, 0.f, 1.f};
				vehicle.forward = {1.f, 0.f, 0.f};
				vehicle.engineTorque = 320.f;
				vehicle.brakeTorque = 900.f;
				vehicle.maxSteerAngle = 25.f;
				scene::component::WheeledVehicle::Wheel wheel;
				wheel.attachment = {1.f, -0.5f, 2.f};
				wheel.radius = 0.4f;
				wheel.width = 0.3f;
				wheel.suspensionLength = 0.5f;
				wheel.suspensionTravel = 0.2f;
				wheel.suspensionFrequency = 2.f;
				wheel.suspensionDamping = 0.7f;
				wheel.steerable = true;
				wheel.driven = true;
				wheel.braked = false;
				vehicle.wheels.push_back(wheel);
				vehicle.wheels.emplace_back();
			},
			[](const scene::Entity& iEnt) -> void {
				ASSERT_TRUE(iEnt.hasComponent<scene::component::WheeledVehicle>());
				const auto& vehicle = iEnt.getComponent<scene::component::WheeledVehicle>();
				EXPECT_FLOAT_EQ(vehicle.up.z(), 1.f);
				EXPECT_FLOAT_EQ(vehicle.forward.x(), 1.f);
				EXPECT_FLOAT_EQ(vehicle.engineTorque, 320.f);
				EXPECT_FLOAT_EQ(vehicle.brakeTorque, 900.f);
				EXPECT_FLOAT_EQ(vehicle.maxSteerAngle, 25.f);
				ASSERT_EQ(vehicle.wheels.size(), 2u);
				const auto& wheel = vehicle.wheels[0];
				EXPECT_FLOAT_EQ(wheel.attachment.z(), 2.f);
				EXPECT_FLOAT_EQ(wheel.radius, 0.4f);
				EXPECT_FLOAT_EQ(wheel.width, 0.3f);
				EXPECT_FLOAT_EQ(wheel.suspensionLength, 0.5f);
				EXPECT_FLOAT_EQ(wheel.suspensionTravel, 0.2f);
				EXPECT_FLOAT_EQ(wheel.suspensionFrequency, 2.f);
				EXPECT_FLOAT_EQ(wheel.suspensionDamping, 0.7f);
				EXPECT_TRUE(wheel.steerable);
				EXPECT_TRUE(wheel.driven);
				EXPECT_FALSE(wheel.braked);
				EXPECT_TRUE(vehicle.wheels[1].braked);
			});
}

TEST(ComponentRoundTrip, Orbit) {
	roundTrip(
			"Orbit",
			[](scene::Entity& iEnt) -> void {
				auto& orbit = iEnt.addComponent<scene::component::Orbit>();
				orbit.enabled = false;
				orbit.parent = core::UUID{4242};
				orbit.semiMajorAxis = 12'000'000.5;
				orbit.eccentricity = 0.25;
				orbit.inclination = 12.5;
				orbit.ascendingNode = 40.0;
				orbit.periapsisArgument = 90.0;
				orbit.meanAnomaly = 180.0;
			},
			[](const scene::Entity& iEnt) -> void {
				ASSERT_TRUE(iEnt.hasComponent<scene::component::Orbit>());
				const auto& orbit = iEnt.getComponent<scene::component::Orbit>();
				EXPECT_FALSE(orbit.enabled);
				EXPECT_EQ(orbit.parent, core::UUID{4242});
				EXPECT_DOUBLE_EQ(orbit.semiMajorAxis, 12'000'000.5);
				EXPECT_DOUBLE_EQ(orbit.eccentricity, 0.25);
				EXPECT_DOUBLE_EQ(orbit.inclination, 12.5);
				EXPECT_DOUBLE_EQ(orbit.ascendingNode, 40.0);
				EXPECT_DOUBLE_EQ(orbit.periapsisArgument, 90.0);
				EXPECT_DOUBLE_EQ(orbit.meanAnomaly, 180.0);
			});
}

TEST(ComponentRoundTrip, SimulationLod) {
	roundTrip(
			"SimulationLod",
			[](scene::Entity& iEnt) -> void {
				auto& lod = iEnt.addComponent<scene::component::SimulationLod>();
				lod.enabled = false;
				lod.radius = 350.f;
				lod.hysteresis = 25.f;
				lod.coarseInterval = 30;
				lod.model = scene::component::SimulationLod::Model::Hold;
				lod.m_demoted = true;
			},
			[](const scene::Entity& iEnt) -> void {
				ASSERT_TRUE(iEnt.hasComponent<scene::component::SimulationLod>());
				const auto& lod = iEnt.getComponent<scene::component::SimulationLod>();
				EXPECT_FALSE(lod.enabled);
				EXPECT_FLOAT_EQ(lod.radius, 350.f);
				EXPECT_FLOAT_EQ(lod.hysteresis, 25.f);
				EXPECT_EQ(lod.coarseInterval, 30u);
				EXPECT_EQ(lod.model, scene::component::SimulationLod::Model::Hold);
				EXPECT_FALSE(lod.m_demoted);
			});
}

TEST(ComponentRoundTrip, VoxelPlayer) {
	roundTrip(
			"VoxelPlayer",
			[](scene::Entity& iEnt) -> void {
				auto& vp = iEnt.addComponent<scene::component::VoxelPlayer>();
				vp.walkSpeed = 6.5f;
				vp.runSpeed = 11.f;
				vp.jumpSpeed = 9.25f;
				vp.gravity = 22.f;
				vp.lookSpeed = 2.f;
				vp.halfExtents = {0.35f, 0.95f, 0.35f};
				vp.reach = 7.5f;
				vp.placeBlock = 4;
				vp.captureCursor = true;
			},
			[](const scene::Entity& iEnt) -> void {
				ASSERT_TRUE(iEnt.hasComponent<scene::component::VoxelPlayer>());
				const auto& vp = iEnt.getComponent<scene::component::VoxelPlayer>();
				EXPECT_FLOAT_EQ(vp.walkSpeed, 6.5f);
				EXPECT_FLOAT_EQ(vp.runSpeed, 11.f);
				EXPECT_FLOAT_EQ(vp.jumpSpeed, 9.25f);
				EXPECT_FLOAT_EQ(vp.gravity, 22.f);
				EXPECT_FLOAT_EQ(vp.lookSpeed, 2.f);
				EXPECT_NEAR(vp.halfExtents.y(), 0.95f, 0.001f);
				EXPECT_FLOAT_EQ(vp.reach, 7.5f);
				EXPECT_EQ(vp.placeBlock, 4u);
				EXPECT_TRUE(vp.captureCursor);
			});
}

TEST(ComponentRoundTrip, IsometricObject) {
	roundTrip(
			"IsometricObject",
			[](scene::Entity& iEnt) -> void {
				auto& object = iEnt.addComponent<scene::component::IsometricObject>();
				object.atlasPath = "textures/iso/buildings.json";
				object.building = "townhouse";
				object.color = {0.5f, 0.25f, 1.f, 1.f};
			},
			[](const scene::Entity& iEnt) -> void {
				const auto& object = iEnt.getComponent<scene::component::IsometricObject>();
				EXPECT_EQ(object.atlasPath.generic_string(), "textures/iso/buildings.json");
				EXPECT_EQ(object.building, "townhouse");
				EXPECT_NEAR(object.color.x(), 0.5f, 0.001f);
				EXPECT_NEAR(object.color.y(), 0.25f, 0.001f);
				EXPECT_EQ(object.atlas, nullptr);
			});
}

TEST(ComponentRoundTrip, FollowTarget) {
	roundTrip(
			"FollowTarget",
			[](scene::Entity& iEnt) -> void {
				auto& follow = iEnt.addComponent<scene::component::FollowTarget>();
				follow.enabled = false;
				follow.target = core::UUID{77};
				follow.offset = {1.f, 25.f, -3.f};
				follow.followYaw = false;
			},
			[](const scene::Entity& iEnt) -> void {
				const auto& follow = iEnt.getComponent<scene::component::FollowTarget>();
				EXPECT_FALSE(follow.enabled);
				EXPECT_EQ(static_cast<uint64_t>(follow.target), 77u);
				EXPECT_NEAR(follow.offset.y(), 25.f, 1e-6f);
				EXPECT_NEAR(follow.offset.z(), -3.f, 1e-6f);
				EXPECT_FALSE(follow.followYaw);
			});
}

TEST(ComponentRoundTrip, Decal) {
	roundTrip(
			"Decal",
			[](scene::Entity& iEnt) -> void {
				auto& decal = iEnt.addComponent<scene::component::Decal>();
				decal.enabled = false;
				decal.tint = {1.f, 0.5f, 0.25f, 0.75f};
				decal.depthFade = 0.4f;
				decal.angleFade = 0.6f;
			},
			[](const scene::Entity& iEnt) -> void {
				const auto& decal = iEnt.getComponent<scene::component::Decal>();
				EXPECT_FALSE(decal.enabled);
				EXPECT_EQ(decal.texture, nullptr);
				EXPECT_NEAR(decal.tint.y(), 0.5f, 1e-6f);
				EXPECT_NEAR(decal.tint.w(), 0.75f, 1e-6f);
				EXPECT_NEAR(decal.depthFade, 0.4f, 1e-6f);
				EXPECT_NEAR(decal.angleFade, 0.6f, 1e-6f);
			});
}

TEST(ComponentRoundTrip, Star) {
	roundTrip(
			"Star",
			[](scene::Entity& iEnt) -> void {
				auto& star = iEnt.addComponent<scene::component::Star>();
				star.referenceDistance = 2.5e10;
				star.radius = 3.e8;
				star.temperature = 3500.f;
			},
			[](const scene::Entity& iEnt) -> void {
				const auto& star = iEnt.getComponent<scene::component::Star>();
				EXPECT_DOUBLE_EQ(star.referenceDistance, 2.5e10);
				EXPECT_DOUBLE_EQ(star.radius, 3.e8);
				EXPECT_NEAR(star.temperature, 3500.f, 1e-3f);
			});
}

TEST(ComponentRoundTrip, RenderTarget) {
	roundTrip(
			"RenderTarget",
			[](scene::Entity& iEnt) -> void {
				auto& target = iEnt.addComponent<scene::component::RenderTarget>();
				target.enabled = false;
				target.targetName = "mirror";
				target.size = {320, 180};
				target.clearColor = {0.1f, 0.2f, 0.3f, 1.f};
				target.hiddenLayers = {"marks", "overlay"};
				target.isolatedLayers = {"navball"};
				iEnt.addComponent<scene::component::UiImage>().renderTarget = "mirror";
			},
			[](const scene::Entity& iEnt) -> void {
				const auto& target = iEnt.getComponent<scene::component::RenderTarget>();
				EXPECT_FALSE(target.enabled);
				EXPECT_EQ(target.targetName, "mirror");
				EXPECT_EQ(target.size.x(), 320u);
				EXPECT_EQ(target.size.y(), 180u);
				EXPECT_NEAR(target.clearColor.z(), 0.3f, 1e-6f);
				EXPECT_EQ(target.hiddenLayers, (std::vector<std::string>{"marks", "overlay"}));
				EXPECT_FALSE(target.drawsLayer("marks"));
				EXPECT_EQ(target.isolatedLayers, (std::vector<std::string>{"navball"}));
				EXPECT_TRUE(target.isIsolated());
				EXPECT_TRUE(target.drawsLayer("navball"));
				EXPECT_FALSE(target.drawsLayer("world"));
				EXPECT_EQ(iEnt.getComponent<scene::component::UiImage>().renderTarget, "mirror");
			});
}

TEST(RenderTarget, AnIsolatedViewDrawsOnlyItsOwnLayers) {
	scene::component::RenderTarget target;
	EXPECT_FALSE(target.isIsolated());
	EXPECT_TRUE(target.drawsLayer("world"));
	EXPECT_FALSE(target.ownsLayer("navball"));
	target.isolatedLayers = {"navball"};
	target.hiddenLayers = {"hidden"};
	EXPECT_TRUE(target.ownsLayer("navball"));
	EXPECT_TRUE(target.drawsLayer("navball"));
	EXPECT_FALSE(target.drawsLayer("world"));
	target.hiddenLayers = {"navball"};
	EXPECT_FALSE(target.drawsLayer("navball"));
}

TEST(RenderTarget, TheSceneDrawsEachEnabledTargetIntoItsImage) {
	core::Log::init(core::Log::Level::Off);
	auto app = makeApp("RenderTargetDraw");
	const auto sc = mkShared<scene::Scene>();
	auto main = sc->createEntity("Main");
	main.addComponent<scene::component::Camera>().primary = true;
	auto top = sc->createEntity("Top");
	top.addComponent<scene::component::Camera>().primary = false;
	auto& target = top.addComponent<scene::component::RenderTarget>();
	target.size = {128, 64};
	auto spare = sc->createEntity("Spare");
	spare.addComponent<scene::component::Camera>().primary = false;
	auto& off = spare.addComponent<scene::component::RenderTarget>();
	off.targetName = "off";
	off.enabled = false;
	EXPECT_EQ(sc->getRenderTarget("minimap"), nullptr);
	sc->onViewportResize({640, 360});
	sc->onStartRuntime();
	sc->onRenderRuntime();
	const auto image = sc->getRenderTarget("minimap");
	ASSERT_NE(image, nullptr);
	EXPECT_EQ(image->getSpecification().size, (math::vec2ui{128, 64}));
	EXPECT_EQ(sc->getRenderTarget("off"), nullptr);
	EXPECT_EQ(sc->getRenderTarget("unknown"), nullptr);
	target.size = {64, 64};
	sc->onRenderRuntime();
	EXPECT_EQ(sc->getRenderTarget("minimap")->getSpecification().size, (math::vec2ui{64, 64}));
	sc->onEndRuntime();
	app::Application::invalidate();
	app.reset();
	core::Log::invalidate();
}

TEST(ComponentRoundTrip, RenderTargetUpdateOnRequest) {
	roundTrip(
			"RenderTargetUpdate",
			[](scene::Entity& iEnt) -> void {
				iEnt.addComponent<scene::component::RenderTarget>().update =
						scene::component::RenderTarget::Update::OnRequest;
			},
			[](const scene::Entity& iEnt) -> void {
				EXPECT_EQ(iEnt.getComponent<scene::component::RenderTarget>().update,
						  scene::component::RenderTarget::Update::OnRequest);
			});
}

TEST(ComponentRoundTrip, RenderTargetDefaultUpdateIsEveryFrame) {
	roundTrip(
			"RenderTargetDefaultUpdate",
			[](scene::Entity& iEnt) -> void { iEnt.addComponent<scene::component::RenderTarget>(); },
			[](const scene::Entity& iEnt) -> void {
				EXPECT_EQ(iEnt.getComponent<scene::component::RenderTarget>().update,
						  scene::component::RenderTarget::Update::EveryFrame);
			});
}

TEST(RenderTarget, AStillImageIsDrawnOnlyWhileRequested) {
	core::Log::init(core::Log::Level::Off);
	auto app = makeApp("RenderTargetOnRequest");
	const auto sc = mkShared<scene::Scene>();
	auto main = sc->createEntity("Main");
	main.addComponent<scene::component::Camera>().primary = true;
	auto top = sc->createEntity("Top");
	top.addComponent<scene::component::Camera>().primary = false;
	auto& target = top.addComponent<scene::component::RenderTarget>();
	target.size = {128, 64};
	target.update = scene::component::RenderTarget::Update::OnRequest;
	sc->onViewportResize({640, 360});
	sc->onStartRuntime();
	for (int frame = 0; frame < 12; ++frame) sc->onRenderRuntime();
	EXPECT_EQ(target.m_pendingFrames, 0u);
	EXPECT_FALSE(target.needsUpdate());
	const auto image = sc->getRenderTarget("minimap");
	ASSERT_NE(image, nullptr);
	target.requestUpdate();
	EXPECT_TRUE(target.needsUpdate());
	sc->onRenderRuntime();
	EXPECT_EQ(target.m_pendingFrames, scene::component::RenderTarget::s_requestFrames - 1u);
	target.size = {64, 64};
	sc->onRenderRuntime();
	EXPECT_EQ(image->getSpecification().size, (math::vec2ui{64, 64}));
	EXPECT_EQ(target.m_pendingFrames, scene::component::RenderTarget::s_requestFrames - 1u);
	target.enabled = false;
	EXPECT_FALSE(target.needsUpdate());
	sc->onEndRuntime();
	app::Application::invalidate();
	app.reset();
	core::Log::invalidate();
}

TEST(ComponentRoundTrip, ProceduralSkyAndDayNightCycle) {
	roundTrip(
			"ProceduralSky",
			[](scene::Entity& iEnt) -> void {
				auto& sky = iEnt.addComponent<scene::component::ProceduralSky>();
				sky.enabled = false;
				sky.turbidity = 6.f;
				sky.nightBrightness = 0.03f;
				sky.stars = 0.5f;
				sky.discSize = 3.f;
				sky.resolution = 256;
				auto& cycle = iEnt.addComponent<scene::component::DayNightCycle>();
				cycle.timeOfDay = 19.5f;
				cycle.dayLength = 90.f;
				cycle.azimuth = 45.f;
				cycle.maxElevation = 30.f;
				cycle.sun = core::UUID{99};
				cycle.moonIlluminance = 1200.f;
				cycle.nightExposure = 2.f;
			},
			[](const scene::Entity& iEnt) -> void {
				const auto& sky = iEnt.getComponent<scene::component::ProceduralSky>();
				EXPECT_FALSE(sky.enabled);
				EXPECT_NEAR(sky.turbidity, 6.f, 1e-6f);
				EXPECT_NEAR(sky.nightBrightness, 0.03f, 1e-6f);
				EXPECT_NEAR(sky.stars, 0.5f, 1e-6f);
				EXPECT_NEAR(sky.discSize, 3.f, 1e-6f);
				EXPECT_EQ(sky.resolution, 256u);
				const auto& cycle = iEnt.getComponent<scene::component::DayNightCycle>();
				EXPECT_NEAR(cycle.timeOfDay, 19.5f, 1e-5f);
				EXPECT_NEAR(cycle.dayLength, 90.f, 1e-5f);
				EXPECT_NEAR(cycle.azimuth, 45.f, 1e-5f);
				EXPECT_NEAR(cycle.maxElevation, 30.f, 1e-5f);
				EXPECT_EQ(static_cast<uint64_t>(cycle.sun), 99u);
				EXPECT_NEAR(cycle.moonIlluminance, 1200.f, 1e-3f);
				EXPECT_NEAR(cycle.nightExposure, 2.f, 1e-6f);
			});
}

TEST(Outline, SeveralOutlinesAreKeptAndDrawn) {
	core::Log::init(core::Log::Level::Off);
	auto app = makeApp("OutlineSeveral");
	const auto sc = mkShared<scene::Scene>();
	auto first = sc->createEntity("First");
	auto second = sc->createEntity("Second");
	EXPECT_TRUE(sc->getOutlines().empty());
	sc->setOutlines({{.root = first.getUUID(), .color = {1.f, 0.f, 0.f, 1.f}}, {.root = second.getUUID()}});
	ASSERT_EQ(sc->getOutlines().size(), 2u);
	EXPECT_EQ(sc->getOutlines()[0].root, first.getUUID());
	EXPECT_NEAR(sc->getOutlines()[0].color.x(), 1.f, 1e-6f);
	EXPECT_EQ(sc->getOutlines()[1].root, second.getUUID());
	EXPECT_FALSE(sc->getOutline().has_value());
	auto main = sc->createEntity("Main");
	main.addComponent<scene::component::Camera>().primary = true;
	sc->onViewportResize({320, 180});
	sc->onStartRuntime();
	EXPECT_NO_THROW(sc->onRenderRuntime());
	sc->setOutlines({});
	EXPECT_TRUE(sc->getOutlines().empty());
	sc->onEndRuntime();
	app::Application::invalidate();
	app.reset();
	core::Log::invalidate();
}

TEST(Outline, ASubtreeHoldsItsRootAndItsDescendantsOnly) {
	core::Log::init(core::Log::Level::Off);
	auto app = makeApp("OutlineSubtree");
	const auto sc = mkShared<scene::Scene>();
	auto root = sc->createEntity("Root");
	auto child = sc->createEntity("Child");
	auto grandChild = sc->createEntity("GrandChild");
	auto other = sc->createEntity("Other");
	sc->setParent(child, root);
	sc->setParent(grandChild, child);
	const auto rootHandle = static_cast<entt::entity>(root);
	EXPECT_TRUE(sc->isInSubtree(static_cast<entt::entity>(root), rootHandle));
	EXPECT_TRUE(sc->isInSubtree(static_cast<entt::entity>(grandChild), rootHandle));
	EXPECT_FALSE(sc->isInSubtree(static_cast<entt::entity>(other), rootHandle));
	EXPECT_FALSE(sc->isInSubtree(rootHandle, static_cast<entt::entity>(child)));
	EXPECT_FALSE(sc->getOutline().has_value());
	sc->setOutline(scene::Scene::Outline{.root = child.getUUID()});
	ASSERT_TRUE(sc->getOutline().has_value());
	EXPECT_EQ(sc->getOutline()->root, child.getUUID());
	auto main = sc->createEntity("Main");
	main.addComponent<scene::component::Camera>().primary = true;
	sc->onViewportResize({320, 180});
	sc->onStartRuntime();
	EXPECT_NO_THROW(sc->onRenderRuntime());
	sc->setOutline(std::nullopt);
	EXPECT_FALSE(sc->getOutline().has_value());
	sc->onEndRuntime();
	app::Application::invalidate();
	app.reset();
	core::Log::invalidate();
}

TEST(ComponentRoundTrip, HudMarker) {
	roundTrip(
			"HudMarker",
			[](scene::Entity& iEnt) -> void {
				auto& marker = iEnt.addComponent<scene::component::HudMarker>();
				marker.enabled = false;
				marker.color = {0.1f, 0.2f, 0.3f, 0.4f};
				marker.size = {40.f, 20.f};
				marker.offset = {0.f, 1.5f, 2.f};
				marker.label = "Exit";
				marker.labelColor = {0.5f, 0.6f, 0.7f, 1.f};
				marker.fontSize = 18.f;
				marker.showDistance = true;
				marker.maxDistance = 50.f;
				marker.offscreenIndicator = false;
				marker.edgeMargin = 12.f;
			},
			[](const scene::Entity& iEnt) -> void {
				const auto& marker = iEnt.getComponent<scene::component::HudMarker>();
				EXPECT_FALSE(marker.enabled);
				EXPECT_NEAR(marker.color.z(), 0.3f, 1e-6f);
				EXPECT_NEAR(marker.size.x(), 40.f, 1e-6f);
				EXPECT_NEAR(marker.offset.z(), 2.f, 1e-6f);
				EXPECT_EQ(marker.label, "Exit");
				EXPECT_NEAR(marker.labelColor.y(), 0.6f, 1e-6f);
				EXPECT_NEAR(marker.fontSize, 18.f, 1e-6f);
				EXPECT_TRUE(marker.showDistance);
				EXPECT_NEAR(marker.maxDistance, 50.f, 1e-6f);
				EXPECT_FALSE(marker.offscreenIndicator);
				EXPECT_NEAR(marker.edgeMargin, 12.f, 1e-6f);
			});
}

TEST(ComponentRoundTrip, FairPlayBounds) {
	roundTrip(
			"FairPlayBounds",
			[](scene::Entity& iEnt) -> void {
				iEnt.addComponent<scene::component::Camera>().camera.setMaxAspectRatio(16.f / 9.f);
				iEnt.getComponent<scene::component::Visibility>().gameplay = true;
			},
			[](const scene::Entity& iEnt) -> void {
				EXPECT_NEAR(iEnt.getComponent<scene::component::Camera>().camera.getMaxAspectRatio(), 16.f / 9.f,
							1e-5f);
				EXPECT_TRUE(iEnt.getComponent<scene::component::Visibility>().gameplay);
			});
}

TEST(ComponentRoundTrip, Persistent) {
	roundTrip(
			"Persistent",
			[](scene::Entity& iEnt) -> void { iEnt.addComponent<scene::component::Persistent>().enabled = false; },
			[](const scene::Entity& iEnt) -> void {
				ASSERT_TRUE(iEnt.hasComponent<scene::component::Persistent>());
				EXPECT_FALSE(iEnt.getComponent<scene::component::Persistent>().enabled);
			});
}

TEST(ComponentRoundTrip, Polyline) {
	roundTrip(
			"Polyline",
			[](scene::Entity& iEnt) -> void {
				auto& line = iEnt.addComponent<scene::component::Polyline>();
				line.enabled = false;
				line.space = scene::component::Polyline::Space::Local;
				line.closed = true;
				line.color = {0.2f, 0.4f, 1.f, 0.5f};
				line.width = 3.f;
				line.screenWidth = true;
				line.dashLength = 12.f;
				line.gapLength = 6.f;
				line.emissive = 200.f;
				line.points = {{1.0e7 + 0.125, -2.0, 3.0}, {4.0, 5.0, 6.0}, {7.0, 8.0, 9.0}};
			},
			[](const scene::Entity& iEnt) -> void {
				ASSERT_TRUE(iEnt.hasComponent<scene::component::Polyline>());
				const auto& line = iEnt.getComponent<scene::component::Polyline>();
				EXPECT_FALSE(line.enabled);
				EXPECT_EQ(line.space, scene::component::Polyline::Space::Local);
				EXPECT_TRUE(line.closed);
				EXPECT_FLOAT_EQ(line.color.w(), 0.5f);
				EXPECT_FLOAT_EQ(line.width, 3.f);
				EXPECT_TRUE(line.screenWidth);
				EXPECT_FLOAT_EQ(line.dashLength, 12.f);
				EXPECT_FLOAT_EQ(line.gapLength, 6.f);
				EXPECT_FLOAT_EQ(line.emissive, 200.f);
				ASSERT_EQ(line.points.size(), 3u);
				EXPECT_DOUBLE_EQ(line.points[0].x(), 1.0e7 + 0.125);
				EXPECT_DOUBLE_EQ(line.points[2].z(), 9.0);
				EXPECT_EQ(line.segmentCount(), 3u);
			});
}

TEST(ComponentRoundTrip, AeroSurface) {
	roundTrip(
			"AeroSurface",
			[](scene::Entity& ioEnt) -> void {
				auto& surface = ioEnt.addComponent<scene::component::AeroSurface>();
				surface.enabled = false;
				surface.drag = 0.25f;
				surface.lift = -1.5f;
				surface.liftArea = 12.f;
				surface.normal = {0.f, 0.f, 1.f};
				surface.centre = {0.5f, -0.25f, 2.f};
				surface.liftByAngle.setInterpolation(math::CurveInterpolation::Smooth);
				surface.liftByAngle.addKey({-20.f, -1.f});
				surface.liftByAngle.addKey({15.f, 1.25f});
				surface.dragByMach.addKey({1.f, 2.f});
			},
			[](const scene::Entity& iEnt) -> void {
				ASSERT_TRUE(iEnt.hasComponent<scene::component::AeroSurface>());
				const auto& surface = iEnt.getComponent<scene::component::AeroSurface>();
				EXPECT_FALSE(surface.enabled);
				EXPECT_FLOAT_EQ(surface.drag, 0.25f);
				EXPECT_FLOAT_EQ(surface.lift, -1.5f);
				EXPECT_FLOAT_EQ(surface.liftArea, 12.f);
				EXPECT_FLOAT_EQ(surface.normal.z(), 1.f);
				EXPECT_FLOAT_EQ(surface.centre.y(), -0.25f);
				EXPECT_EQ(surface.liftByAngle.getInterpolation(), math::CurveInterpolation::Smooth);
				ASSERT_EQ(surface.liftByAngle.keyCount(), 2u);
				EXPECT_FLOAT_EQ(surface.liftByAngle.key(1).value, 1.25f);
				ASSERT_EQ(surface.dragByMach.keyCount(), 1u);
				EXPECT_TRUE(surface.dragByAngle.empty());
				EXPECT_TRUE(surface.liftByMach.empty());
			});
}

TEST(ComponentRoundTrip, ThermalPart) {
	roundTrip(
			"ThermalPart",
			[](scene::Entity& ioEnt) -> void {
				auto& thermal = ioEnt.addComponent<scene::component::ThermalPart>();
				thermal.enabled = false;
				thermal.temperature = 1234.567890123;
				thermal.capacity = 900.f;
				thermal.conductance = 2.5f;
				thermal.link = core::UUID{77};
				thermal.linkConductance = 30.f;
				thermal.emissivity = 0.1f;
				thermal.radiatingArea = 6.f;
				thermal.airTransfer = 0.02f;
				thermal.power = -150.f;
			},
			[](const scene::Entity& iEnt) -> void {
				ASSERT_TRUE(iEnt.hasComponent<scene::component::ThermalPart>());
				const auto& thermal = iEnt.getComponent<scene::component::ThermalPart>();
				EXPECT_FALSE(thermal.enabled);
				EXPECT_DOUBLE_EQ(thermal.temperature, 1234.567890123);
				EXPECT_FLOAT_EQ(thermal.capacity, 900.f);
				EXPECT_FLOAT_EQ(thermal.conductance, 2.5f);
				EXPECT_EQ(thermal.link, core::UUID{77});
				EXPECT_FLOAT_EQ(thermal.linkConductance, 30.f);
				EXPECT_FLOAT_EQ(thermal.emissivity, 0.1f);
				EXPECT_FLOAT_EQ(thermal.radiatingArea, 6.f);
				EXPECT_FLOAT_EQ(thermal.airTransfer, 0.02f);
				EXPECT_FLOAT_EQ(thermal.power, -150.f);
			});
}

TEST(ComponentRoundTrip, PartLook) {
	roundTrip(
			"PartLook",
			[](scene::Entity& ioEnt) -> void {
				auto& look = ioEnt.addComponent<scene::component::PartLook>();
				look.glow = 0.25f;
				look.soot = 0.5f;
				look.frost = 0.75f;
				look.heatGlow = true;
				look.glowStart = 600.f;
				look.glowFull = 1200.f;
			},
			[](const scene::Entity& iEnt) -> void {
				ASSERT_TRUE(iEnt.hasComponent<scene::component::PartLook>());
				const auto& look = iEnt.getComponent<scene::component::PartLook>();
				EXPECT_FLOAT_EQ(look.glow, 0.25f);
				EXPECT_FLOAT_EQ(look.soot, 0.5f);
				EXPECT_FLOAT_EQ(look.frost, 0.75f);
				EXPECT_TRUE(look.heatGlow);
				EXPECT_FLOAT_EQ(look.glowAt(600.0), 0.f);
				EXPECT_FLOAT_EQ(look.glowAt(900.0), 0.5f);
				EXPECT_FLOAT_EQ(look.glowAt(5000.0), 1.f);
			});
}

TEST(ComponentRoundTrip, PlasmaGlow) {
	roundTrip(
			"PlasmaGlow",
			[](scene::Entity& ioEnt) -> void {
				auto& glow = ioEnt.addComponent<scene::component::PlasmaGlow>();
				glow.enabled = false;
				glow.automatic = false;
				glow.strength = 0.5f;
				glow.heading = {1.f, 0.f, 0.f};
				glow.startHeating = 10.f;
				glow.fullHeating = 1000.f;
				glow.look.frontColor = {0.1f, 0.2f, 0.3f};
				glow.look.wakeColor = {0.4f, 0.5f, 0.6f};
				glow.look.standoff = 0.3f;
				glow.look.wakeLength = 2.f;
				glow.look.turbulence = 0.25f;
				glow.preview = true;
			},
			[](const scene::Entity& iEnt) -> void {
				ASSERT_TRUE(iEnt.hasComponent<scene::component::PlasmaGlow>());
				const auto& glow = iEnt.getComponent<scene::component::PlasmaGlow>();
				EXPECT_FALSE(glow.enabled);
				EXPECT_FALSE(glow.automatic);
				EXPECT_FLOAT_EQ(glow.strength, 0.5f);
				EXPECT_FLOAT_EQ(glow.heading.x(), 1.f);
				EXPECT_FLOAT_EQ(glow.heading.z(), 0.f);
				EXPECT_FLOAT_EQ(glow.startHeating, 10.f);
				EXPECT_FLOAT_EQ(glow.fullHeating, 1000.f);
				EXPECT_FLOAT_EQ(glow.look.frontColor.y(), 0.2f);
				EXPECT_FLOAT_EQ(glow.look.wakeColor.y(), 0.5f);
				EXPECT_FLOAT_EQ(glow.look.standoff, 0.3f);
				EXPECT_FLOAT_EQ(glow.look.wakeLength, 2.f);
				EXPECT_FLOAT_EQ(glow.look.turbulence, 0.25f);
				EXPECT_TRUE(glow.preview);
			});
}

TEST(ComponentRoundTrip, PartLookWritesOnlyWhatDiffersFromTheDefaults) {
	const auto sc = mkShared<scene::Scene>();
	auto entity = sc->createEntity("Part");
	entity.addComponent<scene::component::PartLook>().soot = 0.5f;
	const auto yaml = scene::SceneSerializer::serializeEntityToString(entity);
	EXPECT_NE(yaml.find("soot"), std::string::npos);
	EXPECT_EQ(yaml.find("frost"), std::string::npos);
	EXPECT_EQ(yaml.find("glow"), std::string::npos);
}

TEST(Polyline, SegmentCountFollowsThePointsAndTheClosure) {
	scene::component::Polyline line;
	EXPECT_EQ(line.segmentCount(), 0u);
	line.points = {{0.0, 0.0, 0.0}, {1.0, 0.0, 0.0}};
	EXPECT_EQ(line.segmentCount(), 1u);
	line.closed = true;
	// Two points close onto the same segment.
	EXPECT_EQ(line.segmentCount(), 1u);
	line.points = {{0.0, 0.0, 0.0}, {1.0, 0.0, 0.0}, {1.0, 1.0, 0.0}};
	EXPECT_EQ(line.segmentCount(), 3u);
}
