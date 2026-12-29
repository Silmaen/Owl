/**
 * @file GameSessionSubspace_test.cpp
 * @author Silmaen
 * @date 21/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "testHelper.h"

#include <app/EngineContext.h>
#include <core/Log.h>
#include <network/GameSession.h>
#include <network/LoopbackTransport.h>
#include <scene/Entity.h>
#include <scene/Scene.h>
#include <scene/WorldHash.h>
#include <scene/component/components.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <functional>
#include <numbers>
#include <utility>
#include <vector>

using namespace owl;
using namespace owl::network;

namespace {

constexpr uint64_t g_Marker = 70;
constexpr uint64_t g_BaseMarker = 71;
constexpr uint64_t g_Sun = 80;
constexpr uint64_t g_Ship = 90;

auto frame() -> core::Timestep {
	core::Timestep step;
	step.forceUpdate(std::chrono::milliseconds{16});
	return step;
}

struct Peer {
	app::EngineContext context;
	shared<scene::Scene> scene;

	auto session() -> GameSession& { return context.getNetworkSession(); }
};

class SubspaceSessionTest : public testing::Test {
protected:
	void SetUp() override { core::Log::init(core::Log::Level::Off); }

	void TearDown() override {
		m_peers.clear();
		core::Log::invalidate();
	}

	// A scene with a marker spinning in subspace 1, and what the test adds.
	void play(Peer& ioPeer, const std::function<void(scene::Scene&)>& iExtra) const {
		ioPeer.scene = mkShared<scene::Scene>();
		ioPeer.scene->setEngineContext(&ioPeer.context);
		if (m_marker) {
			ioPeer.scene->setSubspaceRate(1, 8.0);
			auto marker = ioPeer.scene->createEntityWithUUID(core::UUID{g_Marker}, "Marker");
			marker.addComponent<scene::component::Subspace>().id = 1;
			marker.addComponent<scene::component::Spin>().period = 1000.0;
		}
		if (iExtra)
			iExtra(*ioPeer.scene);
		ioPeer.scene->onStartRuntime();
	}

	auto addPeer(const MatchRules& iRules) -> Peer& {
		auto& peer = *m_peers.emplace_back(mkUniq<Peer>());
		peer.context.setNetworkRules(iRules);
		peer.context.setNetworkGame("test.subspace", 1);
		peer.session().setTransportType(Transport::Type::Loopback);
		play(peer, {});
		return peer;
	}

	void pump(const int iFrames = 6) const {
		for (int index = 0; index < iFrames; ++index) {
			for (const auto& peer: m_peers) peer->scene->onUpdateRuntime(frame(), false);
		}
	}

	auto lobby(const MatchRules& iRules) -> std::pair<Peer&, Peer&> {
		auto& host = addPeer(iRules);
		auto& client = addPeer(iRules);
		EXPECT_TRUE(host.session().host(0).has_value());
		EXPECT_TRUE(client.session().join("localhost", host.session().getPort()).has_value());
		pump();
		return {host, client};
	}

	void startMatch(Peer& ioHost, Peer& ioClient, const std::function<void(scene::Scene&)>& iExtra = {}) const {
		ioHost.session().setReady(true);
		ioClient.session().setReady(true);
		pump();
		ASSERT_TRUE(ioHost.session().startMatch("match.owl").has_value());
		pump(2);
		for (auto* peer: {&ioHost, &ioClient}) {
			ASSERT_TRUE(peer->scene->teleportRequest.pending);
			play(*peer, iExtra);
		}
		pump();
	}

	static auto lockstepRules() -> MatchRules {
		MatchRules rules;
		rules.model = NetModel::Lockstep;
		rules.inputDelay = 2;
		rules.hashInterval = 10;
		return rules;
	}

	std::vector<uniq<Peer>> m_peers;
	bool m_marker = true;
};

TEST_F(SubspaceSessionTest, TwoSubspacesRunAtTheirOwnRatesOnEveryPeer) {
	OWL_REQUIRE_MODULE(SCRIPT);
	auto [host, client] = lobby(lockstepRules());
	startMatch(host, client);
	pump(60);
	for (auto* peer: {&host, &client}) {
		const auto base = static_cast<double>(peer->scene->getSimulationClock().getTotalTickCount());
		const auto fast = static_cast<double>(peer->scene->getSubspaceClock(1).getTotalTickCount());
		EXPECT_GT(base, 30.0);
		EXPECT_GT(fast, 100.0);
		EXPECT_NEAR(fast / base, 8.0, 1.5);
	}
	const auto& hostClock = host.scene->getSubspaceClock(1);
	const auto& clientClock = client.scene->getSubspaceClock(1);
	EXPECT_LE(clientClock.getTotalTickCount(), hostClock.getTotalTickCount());
	EXPECT_FALSE(host.session().getStats().desyncTick.has_value());
	EXPECT_FALSE(client.session().getStats().desyncTick.has_value());
}

TEST_F(SubspaceSessionTest, TheMarkerOfAFastSubspaceTurnsFaster) {
	OWL_REQUIRE_MODULE(SCRIPT);
	auto [host, client] = lobby(lockstepRules());
	startMatch(host, client, [](scene::Scene& ioScene) -> void {
		auto base = ioScene.createEntityWithUUID(core::UUID{g_BaseMarker}, "BaseMarker");
		base.addComponent<scene::component::Spin>().period = 1000.0;
	});
	pump(60);
	const auto angleOf = [&host](const uint64_t iId) -> double {
		return host.scene->findEntityByUUID(core::UUID{iId}).getComponent<scene::component::Spin>().angle;
	};
	EXPECT_GT(angleOf(g_BaseMarker), 0.0);
	EXPECT_NEAR(angleOf(g_Marker) / angleOf(g_BaseMarker), 8.0, 1.5);
}

TEST_F(SubspaceSessionTest, AMoveLandsOnTheFurthestAheadClockAndAdvancesTheOrbit) {
	OWL_REQUIRE_MODULE(SCRIPT);
	auto [host, client] = lobby(lockstepRules());
	const PlayerId player = client.session().getLocalPlayer();
	const double axis = 1000.0;
	const double startAnomaly = 10.0;
	startMatch(host, client, [&](scene::Scene& ioScene) -> void {
		auto sun = ioScene.createEntityWithUUID(core::UUID{g_Sun}, "Sun");
		sun.addComponent<scene::component::WorldPosition>();
		auto& source = sun.addComponent<scene::component::GravitySource>();
		source.type = scene::component::GravitySource::Type::Spherical;
		source.strength = 9.81f;
		source.radius = 100.f;
		auto ship = ioScene.createEntityWithUUID(core::UUID{g_Ship}, "Ship");
		auto& orbit = ship.addComponent<scene::component::Orbit>();
		orbit.parent = sun.getUUID();
		orbit.semiMajorAxis = axis;
		orbit.meanAnomaly = startAnomaly;
		auto& subspace = ship.addComponent<scene::component::Subspace>();
		subspace.id = 0;
		subspace.player = player;
	});
	pump(20);
	const uint64_t hostBefore = host.scene->getSubspaceClock(1).getTotalTickCount();
	const uint64_t clientBefore = client.scene->getSubspaceClock(1).getTotalTickCount();
	ASSERT_TRUE(client.session().requestSubspace(*client.scene, 1));
	EXPECT_FALSE(client.session().requestSubspace(*client.scene, 2));
	pump(40);
	for (auto* peer: {&host, &client}) {
		EXPECT_EQ(peer->session().getPlayerSubspace(player), 1U);
		const auto ship = peer->scene->findEntityByUUID(core::UUID{g_Ship});
		EXPECT_EQ(peer->scene->getSubspaceOf(ship), 1U);
		ASSERT_TRUE(peer->session().getLastSubspaceMove().has_value());
		const auto& move = *peer->session().getLastSubspaceMove();
		EXPECT_EQ(move.player, player);
		EXPECT_EQ(move.from, 0U);
		EXPECT_EQ(move.to, 1U);
		EXPECT_GE(move.toTick, std::max(hostBefore, clientBefore));
		EXPECT_GE(move.toTick, hostBefore);
		const auto& orbit = ship.getComponent<scene::component::Orbit>();
		const double mu = 9.81 * 100.0 * 100.0;
		const double motion = std::sqrt(mu / (axis * axis * axis)) * 180.0 / std::numbers::pi;
		const double step = peer->scene->getSimulationClock().getStepSeconds();
		const auto ticks = static_cast<double>(peer->scene->getSubspaceClock(1).getTotalTickCount());
		const double expected = std::fmod(startAnomaly + motion * ticks * step, 360.0);
		double difference = std::fabs(std::fmod(orbit.meanAnomaly, 360.0) - expected);
		difference = std::min(difference, 360.0 - difference);
		EXPECT_LT(difference, 0.01);
	}
	EXPECT_EQ(host.session().getLastSubspaceMove()->toTick, client.session().getLastSubspaceMove()->toTick);
	EXPECT_FALSE(host.session().getStats().desyncTick.has_value());
	EXPECT_FALSE(client.session().getStats().desyncTick.has_value());
}

TEST_F(SubspaceSessionTest, AMovedPlayerPlaysInItsNewSubspaceAndTheWorldsAgree) {
	OWL_REQUIRE_MODULE(SCRIPT);
	auto [host, client] = lobby(lockstepRules());
	startMatch(host, client);
	pump(10);
	ASSERT_TRUE(client.session().requestSubspace(*client.scene, 1));
	pump(60);
	ASSERT_EQ(client.session().getPlayerSubspace(client.session().getLocalPlayer()), 1U);
	pump(60);
	const auto& hostBuffer = host.scene->getSubspaceClock(1);
	EXPECT_GT(hostBuffer.getTotalTickCount(), 200U);
	EXPECT_TRUE(host.session().getSubspaceTick(1).has_value());
	EXPECT_FALSE(host.session().getStats().desyncTick.has_value());
	EXPECT_FALSE(client.session().getStats().desyncTick.has_value());
	// The base subspace goes on with the host alone.
	const uint64_t baseBefore = host.scene->getSimulationClock().getTotalTickCount();
	pump(20);
	EXPECT_GT(host.scene->getSimulationClock().getTotalTickCount(), baseBefore + 5);
}

TEST_F(SubspaceSessionTest, ASessionWithoutSubspacesIsUnchanged) {
	OWL_REQUIRE_MODULE(SCRIPT);
	m_marker = false;
	auto [host, client] = lobby(lockstepRules());
	startMatch(host, client);
	pump(40);
	const uint64_t hostTicks = host.scene->getSimulationClock().getTotalTickCount();
	const uint64_t clientTicks = client.scene->getSimulationClock().getTotalTickCount();
	EXPECT_GT(hostTicks, 20U);
	EXPECT_LE(hostTicks > clientTicks ? hostTicks - clientTicks : clientTicks - hostTicks, 3U);
	EXPECT_FALSE(host.scene->usesSubspaces());
	EXPECT_EQ(scene::computeWorldHash(*host.scene, 0), scene::computeWorldHash(*host.scene));
	EXPECT_FALSE(host.session().getStats().desyncTick.has_value());
	EXPECT_FALSE(host.session().getLastSubspaceMove().has_value());
}

}// namespace

TEST_F(SubspaceSessionTest, AMergeOfASubspaceWithoutPlayerReachesEveryPeer) {
	OWL_REQUIRE_MODULE(SCRIPT);
	auto [host, client] = lobby(lockstepRules());
	startMatch(host, client);
	pump(20);
	EXPECT_FALSE(client.session().mergeSubspace(*client.scene, 1, 0));
	EXPECT_FALSE(host.session().mergeSubspace(*host.scene, 0, 1));
	ASSERT_TRUE(host.session().mergeSubspace(*host.scene, 1, 0));
	EXPECT_FALSE(host.session().mergeSubspace(*host.scene, 1, 0));
	pump(40);
	for (auto* peer: {&host, &client}) {
		const auto marker = peer->scene->findEntityByUUID(core::UUID{g_Marker});
		EXPECT_EQ(peer->scene->getSubspaceOf(marker), 0U);
	}
	pump(30);
	EXPECT_FALSE(host.session().getStats().desyncTick.has_value());
	EXPECT_FALSE(client.session().getStats().desyncTick.has_value());
}
