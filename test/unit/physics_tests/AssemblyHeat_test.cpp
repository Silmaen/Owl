/**
 * @file AssemblyHeat_test.cpp
 * @author Silmaen
 * @date 01/01/2027
 * Copyright (c) 2027 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "testHelper.h"

#include <core/Log.h>
#include <physics/AssemblyHeat.h>
#include <physics/PhysicCommand.h>
#include <scene/Entity.h>
#include <scene/Scene.h>
#include <scene/component/components.h>

#include <array>
#include <cmath>
#include <cstddef>
#include <limits>
#include <string>
#include <vector>

using namespace owl;
using namespace owl::physics;
using namespace owl::scene;

namespace {

auto heatOf(const std::vector<HeatNode>& iNodes) -> double {
	double heat = 0.0;
	for (const auto& node: iNodes) heat += node.capacity * node.temperature;
	return heat;
}

auto twoParts() -> std::vector<HeatNode> {
	return {{.temperature = 400.0, .capacity = 100.0}, {.temperature = 300.0, .capacity = 300.0}};
}

auto addBox(Scene& ioScene, const std::string& iName, const math::vec3f& iPosition, const math::vec3f& iSize)
		-> Entity {
	auto entity = ioScene.createEntity(iName);
	entity.getComponent<component::Transform>().transform.translation() = iPosition;
	auto& [body] = entity.addComponent<component::PhysicBody>();
	body.type = SceneBody::BodyType::Dynamic;
	body.dimension = SceneBody::Dimension::Space;
	body.colliderSize = iSize;
	body.density = 1000.f;
	return entity;
}

// A root, a part without heat in the middle and a part at the end: the heat skips the middle one.
struct Craft {
	Entity root;
	Entity middle;
	Entity tip;
};

auto addCraft(Scene& ioScene) -> Craft {
	ioScene.getPhysicsSettings().gravity = {0.f, 0.f, 0.f};
	Craft craft{.root = addBox(ioScene, "root", {0.f, 0.f, 0.f}, {1.f, 1.f, 1.f}),
				.middle = addBox(ioScene, "middle", {1.f, 0.f, 0.f}, {0.5f, 0.5f, 0.5f}),
				.tip = addBox(ioScene, "tip", {1.f, 0.f, 0.f}, {0.2f, 3.f, 3.f})};
	craft.middle.getComponent<component::PhysicBody>().body.part = true;
	craft.tip.getComponent<component::PhysicBody>().body.part = true;
	ioScene.setParent(craft.middle, craft.root);
	ioScene.setParent(craft.tip, craft.middle);
	for (auto* part: {&craft.root, &craft.tip}) {
		auto& thermal = part->addComponent<component::ThermalPart>();
		thermal.emissivity = 0.f;
		thermal.temperature = part == &craft.root ? 400.0 : 300.0;
	}
	return craft;
}

auto temperatureOf(const Entity& iPart) -> double { return iPart.getComponent<component::ThermalPart>().temperature; }

class AssemblyHeatTest : public testing::Test {
protected:
	void SetUp() override {
		core::Log::init(core::Log::Level::Off);
		OWL_REQUIRE_MODULE(PHYSICS);
	}

	void TearDown() override { core::Log::invalidate(); }
};

}// namespace

TEST(HeatSolver, TwoPartsExchangeHeatAsTheExactSolution) {
	auto nodes = twoParts();
	constexpr std::array links{HeatLink{.first = 0, .second = 1, .conductance = 5.0}};
	HeatSolver solver;
	constexpr int steps = 10000;
	for (int step = 0; step < steps; ++step) solver.solve(nodes, links, 10.0 / steps);
	// The gap closes at the rate g (1/C1 + 1/C2) around the mean temperature.
	const double decay = std::exp(-5.0 * (1.0 / 100.0 + 1.0 / 300.0) * 10.0);
	EXPECT_NEAR(nodes[0].temperature, 325.0 + 75.0 * decay, 0.01);
	EXPECT_NEAR(nodes[1].temperature, 325.0 - 25.0 * decay, 0.01);
	EXPECT_NEAR(heatOf(nodes), heatOf(twoParts()), 1e-3);
}

TEST(HeatSolver, AHugeStepGoesToTheEquilibrium) {
	auto nodes = twoParts();
	constexpr std::array links{HeatLink{.first = 0, .second = 1, .conductance = 5.0}};
	HeatSolver solver;
	solver.solve(nodes, links, 1.e9);
	EXPECT_NEAR(nodes[0].temperature, 325.0, 1e-3);
	EXPECT_NEAR(nodes[1].temperature, 325.0, 1e-3);
	// A heated part that radiates settles where both powers are equal.
	constexpr double radiation = 5.670374419e-8;
	std::vector<HeatNode> lamp{{.temperature = 3.0, .capacity = 10.0, .power = 1000.0, .radiation = radiation}};
	solver.solve(lamp, {}, 1.e12);
	EXPECT_NEAR(lamp[0].temperature, std::sqrt(std::sqrt(1000.0 / radiation)), 1e-3);
	// A cold part in hot air takes its temperature, and never a negative one under a power it cannot give.
	std::vector<HeatNode> cold{{.temperature = 3.0, .airConductance = 50.0, .airTemperature = 900.0}};
	solver.solve(cold, {}, 1.e12);
	EXPECT_NEAR(cold[0].temperature, 900.0, 1e-3);
	std::vector<HeatNode> drained{{.temperature = 3.0, .power = -1.e6}};
	solver.solve(drained, {}, 100.0);
	EXPECT_DOUBLE_EQ(drained[0].temperature, 0.0);
}

TEST(HeatSolver, LoopsOfPartsBalance) {
	// A ring of six parts with two chords: eliminating a part links its neighbours.
	constexpr std::array links{HeatLink{.first = 0, .second = 1, .conductance = 3.0},
							   HeatLink{.first = 1, .second = 2, .conductance = 1.0},
							   HeatLink{.first = 2, .second = 3, .conductance = 7.0},
							   HeatLink{.first = 3, .second = 4, .conductance = 2.0},
							   HeatLink{.first = 4, .second = 5, .conductance = 5.0},
							   HeatLink{.first = 5, .second = 0, .conductance = 4.0},
							   HeatLink{.first = 0, .second = 3, .conductance = 6.0},
							   HeatLink{.first = 4, .second = 1, .conductance = 8.0}};
	std::vector<HeatNode> nodes(6);
	for (size_t node = 0; node < nodes.size(); ++node) {
		nodes[node].temperature = 200.0 + 50.0 * static_cast<double>(node);
		nodes[node].capacity = 10.0 + static_cast<double>(node);
	}
	const auto before = nodes;
	HeatSolver solver;
	constexpr double seconds = 3.0;
	solver.solve(nodes, links, seconds);
	std::array<double, 6> received{};
	for (const auto& link: links) {
		const double flow = link.conductance * (nodes[link.second].temperature - nodes[link.first].temperature);
		received[link.first] += flow;
		received[link.second] -= flow;
	}
	for (size_t node = 0; node < nodes.size(); ++node)
		EXPECT_NEAR(nodes[node].capacity * (nodes[node].temperature - before[node].temperature) / seconds,
					received[node], 1e-6);
	EXPECT_NEAR(heatOf(nodes), heatOf(before), 1e-6);
}

TEST_F(AssemblyHeatTest, ThePartsOfAnAssemblyExchangeHeat) {
	Scene scene;
	const auto craft = addCraft(scene);
	PhysicCommand::init(scene);
	for (int tick = 0; tick < 60; ++tick) PhysicCommand::step(scene);
	EXPECT_LT(temperatureOf(craft.root), 399.9);
	EXPECT_NEAR(temperatureOf(craft.root) + temperatureOf(craft.tip), 700.0, 1e-6);

	std::vector<PhysicCommand::PartHeat> heats;
	PhysicCommand::readHeat(craft.tip, heats);
	const auto parts = PhysicCommand::getAssemblyParts(craft.root);
	ASSERT_EQ(heats.size(), 3u);
	std::vector<double> temperatures(3, 0.0);
	std::vector<double> powers(3, std::numeric_limits<double>::quiet_NaN());
	for (size_t index = 0; index < parts.size(); ++index) {
		EXPECT_EQ(heats[index].part, parts[index]);
		EXPECT_EQ(heats[index].thermal, parts[index] != craft.middle);
		if (parts[index] == craft.tip) {
			temperatures[index] = 250.0;
			powers[index] = 42.0;
		}
	}
	const double kept = temperatureOf(craft.root);
	PhysicCommand::setTemperatures(craft.root, temperatures);
	PhysicCommand::setHeatPowers(craft.root, powers);
	EXPECT_DOUBLE_EQ(temperatureOf(craft.tip), 250.0);
	EXPECT_DOUBLE_EQ(temperatureOf(craft.root), kept);
	EXPECT_FLOAT_EQ(craft.tip.getComponent<component::ThermalPart>().power, 42.f);
	EXPECT_FLOAT_EQ(craft.root.getComponent<component::ThermalPart>().power, 0.f);
}

TEST_F(AssemblyHeatTest, TheLinkOfAPartIsAnotherWayForTheHeat) {
	Scene scene;
	auto craft = addCraft(scene);
	auto& thermal = craft.tip.getComponent<component::ThermalPart>();
	thermal.conductance = 0.f;
	PhysicCommand::init(scene);
	PhysicCommand::step(scene);
	EXPECT_NEAR(temperatureOf(craft.tip), 300.0, 1e-9);
	thermal.link = craft.root.getUUID();
	thermal.linkConductance = 1000.f;
	PhysicCommand::step(scene);
	EXPECT_GT(temperatureOf(craft.tip), 300.5);
}

TEST_F(AssemblyHeatTest, TheAirWarmsTheShieldAlone) {
	Scene scene;
	const auto craft = addCraft(scene);
	for (const auto& part: {craft.root, craft.tip}) {
		auto& thermal = part.getComponent<component::ThermalPart>();
		thermal.temperature = 200.0;
		thermal.conductance = 0.f;
	}
	auto world = scene.createEntity("world");
	auto& air = world.addComponent<component::Atmosphere>();
	air.scaleHeight = 1.e9f;
	air.height = 1.e6f;
	PhysicCommand::init(scene);
	PhysicCommand::setVelocity3D(craft.root, {300.f, 0.f, 0.f});
	for (int tick = 0; tick < 10; ++tick) PhysicCommand::step(scene);
	EXPECT_GT(temperatureOf(craft.tip), 300.0);
	EXPECT_NEAR(temperatureOf(craft.root), 200.0, 1e-6);
}
