/**
 * @file RailsEvents_test.cpp
 * @author Silmaen
 * @date 01/01/2027
 * Copyright (c) 2027 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "testHelper.h"

#include <core/Log.h>
#include <math/Orbit.h>
#include <physics/PhysicCommand.h>
#include <renderer/SunOcclusion.h>
#include <scene/Entity.h>
#include <scene/RailsLedger.h>
#include <scene/RailsSchedule.h>
#include <scene/Scene.h>
#include <scene/SceneSerializer.h>
#include <scene/component/components.h>
#include <script/EntityHandle.h>

#include <array>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <numbers>
#include <optional>
#include <set>
#include <string>
#include <system_error>
#include <variant>
#include <vector>

using namespace owl;
using namespace owl::physics;
using namespace owl::scene;

namespace {

using Type = RailsEvent::Type;

constexpr double g_Mu = 1e6;
constexpr double g_Pi = std::numbers::pi;

auto meanMotion(const double iAxis) -> double { return std::sqrt(g_Mu / (iAxis * iAxis * iAxis)); }

void expectSame(const std::vector<RailsEvent>& iA, const std::vector<RailsEvent>& iB, const double iTolerance) {
	ASSERT_EQ(iA.size(), iB.size());
	for (size_t index = 0; index < iA.size(); ++index) {
		EXPECT_EQ(iA[index].id, iB[index].id) << index;
		EXPECT_EQ(iA[index].type, iB[index].type) << index;
		EXPECT_NEAR(iA[index].time, iB[index].time, iTolerance) << index;
		EXPECT_EQ(iA[index].resource, iB[index].resource) << index;
	}
}

class RailsEventsTest : public testing::Test {
protected:
	void SetUp() override {
		core::Log::init(core::Log::Level::Off);
		OWL_REQUIRE_MODULE(PHYSICS);
		mp_scene = mkShared<Scene>();
		m_planet = addSource("planet", {0.f, 0.f, 0.f}, 100.f, 100.f);
		// Without a rotation the light comes from +Z.
		mp_scene->createEntity("sun").addComponent<component::Light>().type = component::Light::Type::Directional;
	}

	void TearDown() override {
		mp_scene.reset();
		core::Log::invalidate();
	}

	auto addSource(const std::string& iName, const math::vec3f& iPosition, const float iStrength, const float iRadius)
			-> Entity {
		auto entity = mp_scene->createEntity(iName);
		entity.getComponent<component::Transform>().transform.translation() = iPosition;
		auto& source = entity.addComponent<component::GravitySource>();
		source.type = component::GravitySource::Type::Point;
		source.strength = iStrength;
		source.radius = iRadius;
		return entity;
	}

	void addOrbit(const uint64_t iId, const double iAxis, const double iAnomaly = 0.0) {
		ASSERT_TRUE(PhysicCommand::setRailsOrbit(
				*mp_scene, iId,
				{.reference = m_planet.getUUID(), .elements = {.semiMajorAxis = iAxis, .meanAnomaly = iAnomaly}}));
	}

	// Moves the clock to an end by steps, taking every event; a charge is emptied and filled in turn.
	static auto play(Scene& ioScene, const double iEnd, const uint32_t iSteps) -> std::vector<RailsEvent> {
		std::vector<RailsEvent> events;
		const double start = ioScene.getRailsTime();
		for (uint32_t step = 1; step <= iSteps; ++step) {
			ioScene.setRailsTime(step == iSteps ? iEnd : start + (iEnd - start) * step / iSteps);
			for (auto& record: ioScene.getRailsOrbits()) record.second.advanceThrust(g_Mu, ioScene.getRailsTime());
			while (const auto event = PhysicCommand::takeRailsEvent(ioScene)) {
				if (event->type == Type::ResourceEmpty) {
					EXPECT_TRUE(PhysicCommand::setRailsResourceRate(ioScene, event->id, "charge", 2.0, event->time));
				}
				if (event->type == Type::ResourceFull) {
					EXPECT_TRUE(PhysicCommand::setRailsResourceRate(ioScene, event->id, "charge", -3.0, event->time));
				}
				events.push_back(*event);
			}
		}
		return events;
	}

	// Two craft with a charge in the shadow of the planet, one burning, and an alarm.
	void fillScene() {
		for (const uint64_t id: {1U, 2U}) {
			addOrbit(id, 200.0, static_cast<double>(id));
			ASSERT_TRUE(PhysicCommand::setRailsResource(*mp_scene, id, "charge",
														{.amount = 10.0, .capacity = 20.0, .rate = -3.0}));
			ASSERT_TRUE(PhysicCommand::watchRailsShadow(*mp_scene, id, m_planet.getUUID()));
		}
		ASSERT_TRUE(PhysicCommand::setRailsThrust(*mp_scene, 2, {0.5, 0.0, 0.0}, 30.0));
		ASSERT_TRUE(PhysicCommand::setRailsAlarm(*mp_scene, 1, 50.0));
	}

	shared<Scene> mp_scene;
	Entity m_planet;
};

}// namespace

TEST_F(RailsEventsTest, AnAmountIsReadInClosedForm) {
	addOrbit(1, 200.0);
	ASSERT_TRUE(PhysicCommand::setRailsResource(*mp_scene, 1, "fuel",
												{.amount = 10.0, .capacity = 20.0, .rate = -0.5, .epoch = 4.0}));
	const std::array<uint64_t, 2> ids{1, 9};
	std::vector<std::optional<RailsResource>> read;
	PhysicCommand::readRailsResources(*mp_scene, ids, "fuel", 10.0, read);
	ASSERT_EQ(read.size(), 2U);
	ASSERT_TRUE(read[0].has_value());
	EXPECT_DOUBLE_EQ(read[0]->amount, 7.0);
	EXPECT_FALSE(read[1].has_value());
	PhysicCommand::readRailsResources(*mp_scene, ids, "fuel", 1e6, read);
	EXPECT_DOUBLE_EQ(read[0]->amount, 0.0);
	const auto next = PhysicCommand::getNextRailsEvent(*mp_scene, 1);
	ASSERT_TRUE(next.has_value());
	EXPECT_EQ(next->type, Type::ResourceEmpty);
	EXPECT_DOUBLE_EQ(next->time, 24.0);
	ASSERT_TRUE(PhysicCommand::setRailsResourceRate(*mp_scene, 1, "fuel", 1.0, 14.0));
	const auto full = PhysicCommand::getNextRailsEvent(*mp_scene, 1);
	ASSERT_TRUE(full.has_value());
	EXPECT_EQ(full->type, Type::ResourceFull);
	EXPECT_DOUBLE_EQ(full->time, 29.0);
	EXPECT_FALSE(PhysicCommand::setRailsResource(*mp_scene, 9, "fuel", {.amount = 1.0}));
	EXPECT_TRUE(PhysicCommand::removeRailsResource(*mp_scene, 1, "fuel"));
	EXPECT_TRUE(mp_scene->getRailsLedgers().empty());
}

TEST_F(RailsEventsTest, OneHugeStepGivesTheEventsOfManySmallOnes) {
	fillScene();
	const auto other = Scene::copy(mp_scene);
	const auto huge = play(*mp_scene, 100.0, 1);
	expectSame(huge, play(*other, 100.0, 997), 1e-9);
	EXPECT_GT(huge.size(), 20U);
	for (size_t index = 1; index < huge.size(); ++index) EXPECT_LE(huge[index - 1].time, huge[index].time);
}

TEST_F(RailsEventsTest, TheEventsGoOnAfterASaveAndLoad) {
	fillScene();
	mp_scene->setRailsTime(20.0);
	for (auto& record: mp_scene->getRailsOrbits()) record.second.advanceThrust(g_Mu, 20.0);
	// An event is left waiting: the loaded scene gives it again.
	ASSERT_TRUE(PhysicCommand::takeRailsEvent(*mp_scene).has_value());
	ASSERT_LE(PhysicCommand::getNextRailsEvent(*mp_scene, 2).value_or(RailsEvent{.time = 99.0}).time, 20.0);
	const auto text = SceneSerializer(mp_scene).serializeToString();
	const auto loaded = mkShared<Scene>();
	ASSERT_TRUE(
			SceneSerializer(loaded).deserializeFromBuffer(std::vector<uint8_t>(text.begin(), text.end())).has_value());
	expectSame(play(*mp_scene, 100.0, 1), play(*loaded, 100.0, 1), 1e-9);
}

TEST_F(RailsEventsTest, AnEclipseComesAtItsAnalyticDate) {
	// Lit from +Z, the orbit goes behind the planet at a quarter turn, from 60 to 120 degrees at twice its radius.
	addOrbit(1, 200.0);
	ASSERT_TRUE(PhysicCommand::watchRailsShadow(*mp_scene, 1, m_planet.getUUID()));
	const double motion = meanMotion(200.0);
	const auto events = play(*mp_scene, g_Pi / motion, 1);
	ASSERT_EQ(events.size(), 2U);
	EXPECT_EQ(events[0].type, Type::EnterShadow);
	EXPECT_EQ(events[0].body, m_planet.getUUID());
	EXPECT_NEAR(events[0].time, g_Pi / 3.0 / motion, 1e-9);
	EXPECT_EQ(events[1].type, Type::LeaveShadow);
	EXPECT_NEAR(events[1].time, 2.0 * g_Pi / 3.0 / motion, 1e-9);
	// The renderer sees the sun hidden there too.
	const std::array<renderer::SunOccluder, 1> planet{{{.centre = {0.0, 0.0, 0.0}, .radius = 100.0}}};
	const auto visibility = [&](const double iTime) -> float {
		const auto elements = math::advanceOrbit({.semiMajorAxis = 200.0}, g_Mu, iTime);
		return renderer::computeSunVisibility(math::toOrbitState(elements, g_Mu).position, {0.0, 0.0, 1.0}, 0.0,
											  planet);
	};
	EXPECT_GT(visibility(events[0].time - 1e-3), 0.5f);
	EXPECT_LT(visibility(events[0].time + 1e-3), 0.5f);
}

TEST_F(RailsEventsTest, ASphereOfInfluenceIsEnteredAndLeftAtItsAnalyticDate) {
	const auto moon = addSource("moon", {1000.f, 0.f, 0.f}, 1.f, 100.f);
	addOrbit(1, 900.0, g_Pi);
	ASSERT_TRUE(PhysicCommand::watchRailsInfluence(*mp_scene, 1, true));
	const double radius = math::sphereOfInfluence(1000.0, 1e4, g_Mu);
	const double angle = std::acos((900.0 * 900.0 + 1000.0 * 1000.0 - radius * radius) / (2.0 * 900.0 * 1000.0));
	const double motion = meanMotion(900.0);
	const auto events = play(*mp_scene, 2.0 * g_Pi / motion, 1);
	ASSERT_EQ(events.size(), 2U);
	EXPECT_EQ(events[0].type, Type::EnterInfluence);
	EXPECT_EQ(events[0].body, moon.getUUID());
	EXPECT_NEAR(events[0].time, (g_Pi - angle) / motion, 1e-6);
	EXPECT_EQ(events[1].type, Type::LeaveInfluence);
	EXPECT_NEAR(events[1].time, (g_Pi + angle) / motion, 1e-6);
}

TEST_F(RailsEventsTest, AChangeWorksOutItsOwnRecordOnly) {
	addOrbit(1, 200.0);
	addOrbit(2, 200.0);
	for (const uint64_t id: {1U, 2U}) {
		ASSERT_TRUE(PhysicCommand::setRailsAlarm(*mp_scene, id, 100.0));
		ASSERT_TRUE(PhysicCommand::watchRailsShadow(*mp_scene, id, m_planet.getUUID()));
	}
	EXPECT_FALSE(PhysicCommand::takeRailsEvent(*mp_scene).has_value());
	auto& schedule = mp_scene->getRailsSchedule();
	EXPECT_TRUE(schedule.getChanged().empty());
	ASSERT_TRUE(PhysicCommand::setRailsAlarm(*mp_scene, 1, 1.0));
	EXPECT_EQ(schedule.getChanged(), (std::set<uint64_t>{1}));
	EXPECT_TRUE(schedule.getEntry(1).found.has_value());
	addOrbit(1, 300.0);
	EXPECT_FALSE(schedule.getEntry(1).found.has_value());
	EXPECT_TRUE(schedule.getEntry(2).date.has_value());
	EXPECT_TRUE(PhysicCommand::removeRailsOrbit(*mp_scene, 1));
	EXPECT_EQ(mp_scene->getRailsLedgers().size(), 1U);
	EXPECT_FALSE(PhysicCommand::takeRailsEvent(*mp_scene).has_value());
	// Nothing due: a new time of the clock searches nothing, its whole count is left.
	mp_scene->setRailsTime(0.1);
	EXPECT_FALSE(PhysicCommand::takeRailsEvent(*mp_scene).has_value());
	for (uint32_t count = 0; count < RailsSchedule::maxSearches; ++count) EXPECT_TRUE(schedule.spendSearch());
}

TEST_F(RailsEventsTest, TheEventsPastTheCountOfATickWaitWithTheirDates) {
	constexpr uint32_t extra = 10;
	constexpr uint32_t total = RailsSchedule::maxEvents + extra;
	for (uint32_t id = 1; id <= total; ++id) {
		addOrbit(id, 200.0);
		ASSERT_TRUE(PhysicCommand::setRailsAlarm(*mp_scene, id, static_cast<double>(id)));
	}
	EXPECT_EQ(play(*mp_scene, 1000.0, 1).size(), static_cast<size_t>(total - extra));
	const auto rest = play(*mp_scene, 1001.0, 1);
	ASSERT_EQ(rest.size(), static_cast<size_t>(extra));
	EXPECT_DOUBLE_EQ(rest.front().time, static_cast<double>(total - extra + 1));
}

TEST_F(RailsEventsTest, ALoopAtOneDateLetsTheOthersPass) {
	addOrbit(1, 200.0);
	addOrbit(2, 200.0);
	ASSERT_TRUE(PhysicCommand::setRailsAlarm(*mp_scene, 1, 1.0));
	ASSERT_TRUE(PhysicCommand::setRailsAlarm(*mp_scene, 2, 2.0));
	const auto takeAll = [this]() -> std::array<uint32_t, 2> {
		std::array<uint32_t, 2> counts{0, 0};
		while (const auto event = PhysicCommand::takeRailsEvent(*mp_scene)) {
			++counts[event->id == 1 ? size_t{0} : size_t{1}];
			if (event->id == 1) {
				EXPECT_TRUE(PhysicCommand::setRailsAlarm(*mp_scene, 1, event->time));
			}
		}
		return counts;
	};
	mp_scene->setRailsTime(3.0);
	EXPECT_EQ(takeAll(), (std::array<uint32_t, 2>{RailsSchedule::maxEventsAtDate, 1}));
	mp_scene->setRailsTime(4.0);
	EXPECT_EQ(takeAll(), (std::array<uint32_t, 2>{RailsSchedule::maxEventsAtDate, 0}));
}

TEST_F(RailsEventsTest, LuaKeepsResourcesAndTakesEvents) {
	OWL_REQUIRE_MODULE(SCRIPT);
	const auto dir = std::filesystem::temp_directory_path() / "owl_rails_events_lua";
	std::filesystem::create_directories(dir);
	std::ofstream{dir / "probe.lua"} << R"(
function on_tick(dt)
	if gamestate.get('types') ~= nil then return end
	local now = physics.get_rails_time()
	physics.set_rails_orbit(5, gamestate.get('planet'), 200, 0)
	physics.set_rails_resource(5, 'air', 10, 20, -1, now - 20)
	physics.set_rails_alarm(5, now - 5)
	gamestate.set('shadow', physics.watch_rails_shadow(5, gamestate.get('planet')))
	local types = ''
	local event = physics.take_rails_event()
	while event ~= nil do
		types = types .. event.type .. (event.resource or '') .. ' '
		if event.type == 'empty' then
			physics.set_rails_resource_rate(5, 'air', 0.5, event.time)
		end
		event = physics.take_rails_event()
	end
	gamestate.set('types', types)
	gamestate.set('next', physics.get_next_rails_event(5).type)
	local amount, capacity = physics.get_rails_resource(5, 'air', now)
	gamestate.set('amount', amount + capacity)
	local out = physics.read_rails_resources({5, 6}, 'air', nil, now)
	gamestate.set('valid', out.valid[1] * 10 + out.valid[2] + out.amount[1] * 100)
end
)";
	mp_scene->createEntity("probe").addComponent<component::LuaScript>().scriptPath =
			(dir / "probe.lua").generic_string();
	mp_scene->onStartRuntime();
	mp_scene->getGameState().set("planet", static_cast<int64_t>(script::getEntityHandle(*mp_scene, m_planet)));
	core::Timestep ts;
	ts.forceUpdate(std::chrono::microseconds(16'667));
	mp_scene->onUpdateRuntime(ts, false);
	const auto& state = mp_scene->getGameState();
	EXPECT_TRUE(std::get<bool>(state.get("shadow").value_or(false)));
	EXPECT_EQ(std::get<std::string>(state.get("types").value_or(std::string{})), "emptyair alarm ");
	EXPECT_EQ(std::get<std::string>(state.get("next").value_or(std::string{})), "enter_shadow");
	const auto number = [&state](const char* iKey) -> double {
		const auto value = state.get(iKey);
		if (value && std::holds_alternative<int64_t>(*value))
			return static_cast<double>(std::get<int64_t>(*value));
		return value && std::holds_alternative<float>(*value) ? static_cast<double>(std::get<float>(*value)) : -1.0;
	};
	// Empty ten seconds ago, then filled at 0.5 per second.
	EXPECT_NEAR(number("amount"), 25.0, 1e-4);
	EXPECT_NEAR(number("valid"), 510.0, 1e-4);
	mp_scene->onEndRuntime();
	std::error_code error;
	std::filesystem::remove_all(dir, error);
}
