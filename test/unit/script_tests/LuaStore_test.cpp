/**
 * @file LuaStore_test.cpp
 * @author Silmaen
 * @date 21/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "testHelper.h"

#include <app/EngineContext.h>
#include <core/Core.h>
#include <core/Log.h>
#include <platform/Storefront.h>
#include <scene/Scene.h>
#include <script/ScriptInstance.h>

#include <cstdint>
#include <map>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

using namespace owl;
using namespace owl::script;

namespace {

constexpr auto g_probe = "function on_create()\n"
						 "  name = store.get_name()\n"
						 "  available = store.is_available()\n"
						 "  unlocked = store.unlock_achievement('WIN')\n"
						 "  has = store.is_achievement_unlocked('WIN')\n"
						 "  stat = store.set_stat('kills', 7)\n"
						 "  kills = store.get_stat('kills')\n"
						 "  missingStat = store.get_stat('nothing') == nil\n"
						 "  wrote = store.write_cloud('slot1', 'abc')\n"
						 "  cloud = store.read_cloud('slot1')\n"
						 "  missingCloud = store.read_cloud('none') == nil\n"
						 "  presence = store.set_presence('status', 'In a level')\n"
						 "  opened = store.open_overlay('friends')\n"
						 "  overlay = store.is_overlay_active()\n"
						 "end\n";

// A store that keeps everything in memory.
OWL_DIAG_PUSH
OWL_DIAG_DISABLE_CLANG("-Wweak-vtables")
class MemoryStore final : public platform::Storefront {
public:
	[[nodiscard]] auto getName() const -> std::string override { return "Memory"; }

	[[nodiscard]] auto isAvailable() const -> bool override { return true; }

	auto unlockAchievement(const std::string_view iId) -> bool override {
		m_achievements[std::string{iId}] = true;
		return true;
	}

	[[nodiscard]] auto isAchievementUnlocked(const std::string_view iId) const -> bool override {
		return m_achievements.contains(std::string{iId});
	}

	auto setStat(const std::string_view iName, const double iValue) -> bool override {
		m_stats[std::string{iName}] = iValue;
		return true;
	}

	[[nodiscard]] auto getStat(const std::string_view iName) const -> std::optional<double> override {
		const auto found = m_stats.find(std::string{iName});
		return found == m_stats.end() ? std::nullopt : std::optional{found->second};
	}

	auto writeCloudFile(const std::string_view iName, const std::span<const uint8_t> iData) -> bool override {
		m_cloud[std::string{iName}] = std::vector<uint8_t>(iData.begin(), iData.end());
		return true;
	}

	[[nodiscard]] auto readCloudFile(const std::string_view iName) const
			-> std::optional<std::vector<uint8_t>> override {
		const auto found = m_cloud.find(std::string{iName});
		return found == m_cloud.end() ? std::nullopt : std::optional{found->second};
	}

	auto setPresence(const std::string_view iKey, const std::string_view iValue) -> bool override {
		m_presence[std::string{iKey}] = std::string{iValue};
		return true;
	}

	auto openOverlay(const std::string_view iPage) -> bool override {
		m_overlayPage = std::string{iPage};
		m_overlay = true;
		notifyOverlay(true);
		return true;
	}

	[[nodiscard]] auto isOverlayActive() const -> bool override { return m_overlay; }

	void closeOverlay() {
		m_overlay = false;
		notifyOverlay(false);
	}

	std::map<std::string, bool> m_achievements;
	std::map<std::string, double> m_stats;
	std::map<std::string, std::vector<uint8_t>> m_cloud;
	std::map<std::string, std::string> m_presence;
	std::string m_overlayPage;
	bool m_overlay{false};
};
OWL_DIAG_POP

auto run(const shared<scene::Scene>& iScene, const ScriptInstance& ioInstance) -> bool {
	ioInstance.setScene(iScene.get());
	const std::string source{g_probe};
	const std::vector<uint8_t> data{source.begin(), source.end()};
	if (!ioInstance.createFromBuffer(data, "store_test", 1))
		return false;
	ioInstance.onCreate();
	return true;
}

}// namespace

TEST(Storefront, TheDefaultStoreDoesNothing) {
	platform::Storefront store;
	EXPECT_TRUE(store.getName().empty());
	EXPECT_FALSE(store.isAvailable());
	EXPECT_FALSE(store.unlockAchievement("WIN"));
	EXPECT_FALSE(store.isAchievementUnlocked("WIN"));
	EXPECT_FALSE(store.setStat("kills", 1.0));
	EXPECT_FALSE(store.getStat("kills").has_value());
	EXPECT_FALSE(store.writeCloudFile("a", {}));
	EXPECT_FALSE(store.readCloudFile("a").has_value());
	EXPECT_FALSE(store.setPresence("k", "v"));
	EXPECT_FALSE(store.openOverlay("friends"));
	EXPECT_FALSE(store.isOverlayActive());
}

TEST(Storefront, TheContextStartsWithTheDefaultStoreAndTakesAnother) {
	app::EngineContext context;
	EXPECT_FALSE(context.getStorefront().isAvailable());
	auto store = mkUniq<MemoryStore>();
	const auto* raw = store.get();
	context.setStorefront(std::move(store));
	EXPECT_EQ(&context.getStorefront(), raw);
	EXPECT_TRUE(context.getStorefront().isAvailable());
	context.setStorefront(nullptr);
	EXPECT_FALSE(context.getStorefront().isAvailable());
}

TEST(Storefront, TheOverlayListenerIsToldEachChange) {
	MemoryStore store;
	std::vector<bool> seen;
	store.setOverlayListener([&seen](const bool iActive) -> void { seen.push_back(iActive); });
	EXPECT_TRUE(store.openOverlay("friends"));
	store.closeOverlay();
	store.setOverlayListener({});
	EXPECT_TRUE(store.openOverlay("friends"));
	EXPECT_EQ(seen, (std::vector<bool>{true, false}));
}

TEST(LuaBindings, storeCallsDoNothingByDefault) {
	core::Log::init(core::Log::Level::Off);
	const auto scn = mkShared<scene::Scene>();
	app::EngineContext context;
	scn->setEngineContext(&context);
	const ScriptInstance inst;
	ASSERT_TRUE(run(scn, inst));
	EXPECT_EQ(inst.getPropertyString("name").value_or("x"), "");
	EXPECT_FALSE(inst.getPropertyBool("available").value_or(true));
	EXPECT_FALSE(inst.getPropertyBool("unlocked").value_or(true));
	EXPECT_FALSE(inst.getPropertyBool("has").value_or(true));
	EXPECT_FALSE(inst.getPropertyBool("stat").value_or(true));
	EXPECT_TRUE(inst.getPropertyBool("missingStat").value_or(false));
	EXPECT_FALSE(inst.getPropertyBool("wrote").value_or(true));
	EXPECT_TRUE(inst.getPropertyBool("missingCloud").value_or(false));
	EXPECT_FALSE(inst.getPropertyBool("presence").value_or(true));
	EXPECT_FALSE(inst.getPropertyBool("opened").value_or(true));
	EXPECT_FALSE(inst.getPropertyBool("overlay").value_or(true));
	scn->setEngineContext(nullptr);
	core::Log::invalidate();
}

TEST(LuaBindings, storeCallsReachTheInstalledStore) {
	core::Log::init(core::Log::Level::Off);
	const auto scn = mkShared<scene::Scene>();
	app::EngineContext context;
	auto owned = mkUniq<MemoryStore>();
	auto* store = owned.get();
	context.setStorefront(std::move(owned));
	scn->setEngineContext(&context);
	const ScriptInstance inst;
	ASSERT_TRUE(run(scn, inst));
	EXPECT_EQ(inst.getPropertyString("name").value_or(""), "Memory");
	EXPECT_TRUE(inst.getPropertyBool("available").value_or(false));
	EXPECT_TRUE(inst.getPropertyBool("unlocked").value_or(false));
	EXPECT_TRUE(inst.getPropertyBool("has").value_or(false));
	EXPECT_NEAR(inst.getPropertyFloat("kills").value_or(0.f), 7.f, 1e-4f);
	EXPECT_TRUE(inst.getPropertyBool("missingStat").value_or(false));
	EXPECT_EQ(inst.getPropertyString("cloud").value_or(""), "abc");
	EXPECT_TRUE(inst.getPropertyBool("missingCloud").value_or(false));
	EXPECT_EQ(store->m_presence["status"], "In a level");
	EXPECT_EQ(store->m_overlayPage, "friends");
	EXPECT_TRUE(inst.getPropertyBool("overlay").value_or(false));
	scn->setEngineContext(nullptr);
	core::Log::invalidate();
}
