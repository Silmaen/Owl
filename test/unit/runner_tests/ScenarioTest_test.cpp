/**
 * @file ScenarioTest_test.cpp
 * @author Silmaen
 * @date 08/10/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "testHelper.h"

#include "ScenarioTest.h"

#include <app/EngineContext.h>
#include <input/Gamepad.h>
#include <input/KeyCodes.h>
#include <input/MouseCode.h>
#include <renderer/gpu/RenderAPI.h>
#include <scene/Entity.h>
#include <scene/Replay.h>
#include <scene/Scene.h>
#include <scene/SettingsManager.h>
#include <scene/WorldHash.h>
#include <scene/component/components.h>

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <format>
#include <fstream>
#include <optional>
#include <string>
#include <vector>

using namespace owl;
using namespace owl::nest::runner;

namespace {

class ScenarioFile : public ::testing::Test {
protected:
	void SetUp() override {
		core::Log::init(core::Log::Level::Off);
		m_dir = std::filesystem::temp_directory_path() / "owl_scenario_test";
		std::filesystem::remove_all(m_dir);
		std::filesystem::create_directories(m_dir);
		std::ofstream(m_dir / "level.owl") << "Scene: untitled\n";
	}

	void TearDown() override {
		std::filesystem::remove_all(m_dir);
		core::Log::invalidate();
	}

	[[nodiscard]] auto write(const std::string& iBody) const -> std::filesystem::path {
		const auto file = m_dir / "case.owltest";
		std::ofstream(file) << "scene: level.owl\n" << iBody;
		return file;
	}

	std::filesystem::path m_dir;
};

auto makeCheck(const std::string& iField, const ScenarioCheck::Op iOp, const double iValue) -> ScenarioCheck {
	ScenarioCheck check;
	check.field = iField;
	check.op = iOp;
	check.number = iValue;
	return check;
}

}// namespace

TEST(ScenarioTest, ParseKeyNamesAndCodes) {
	EXPECT_EQ(ScenarioTest::parseKey("A"), input::key::A);
	EXPECT_EQ(ScenarioTest::parseKey("Z"), input::key::Z);
	EXPECT_EQ(ScenarioTest::parseKey("D7"), input::key::D7);
	EXPECT_EQ(ScenarioTest::parseKey("Right"), input::key::Right);
	EXPECT_EQ(ScenarioTest::parseKey("Escape"), input::key::Escape);
	EXPECT_EQ(ScenarioTest::parseKey("262"), 262u);
	EXPECT_FALSE(ScenarioTest::parseKey("Hyper").has_value());
	EXPECT_FALSE(ScenarioTest::parseKey("").has_value());
	EXPECT_FALSE(ScenarioTest::parseKey("a").has_value());
}

TEST_F(ScenarioFile, LoadsEveryStepKind) {
	const auto scenario = ScenarioTest::load(write(R"(timestep_ms: 10
steps:
  - frames: 3
  - input: {keys: [Right, Space], mouse: Left, mouse_pos: [10, 20], frames: 2}
  - expect: {player: true, translation.x: {greater: 1.5}, exists: true}
  - expect: {entity: Coin, translation.y: {equals: 2, tolerance: 0.5}}
  - expect: {gamestate: level, equals: castle}
  - expect: {setting: reduced_motion, equals: true}
)"));
	ASSERT_TRUE(scenario.has_value()) << scenario.error();
	EXPECT_EQ(scenario->getScene().filename(), "level.owl");
	EXPECT_NEAR(scenario->getTimeStep().getMilliseconds(), 10.0, 1e-3);
	const auto& steps = scenario->getSteps();
	ASSERT_EQ(steps.size(), 6u);
	EXPECT_EQ(steps[0].frames, 3u);
	EXPECT_EQ(steps[1].frames, 2u);
	EXPECT_EQ(steps[1].keys.size(), 2u);
	EXPECT_EQ(steps[1].mouseButtons.size(), 1u);
	ASSERT_TRUE(steps[1].mousePos.has_value());
	EXPECT_TRUE(steps[2].player);
	EXPECT_EQ(steps[2].checks.size(), 2u);
	EXPECT_EQ(steps[3].entity, "Coin");
	EXPECT_NEAR(steps[3].checks.front().tolerance, 0.5, 1e-9);
	EXPECT_EQ(steps[4].gameState, "level");
	EXPECT_EQ(steps[4].checks.front().text, std::optional<std::string>{"castle"});
	EXPECT_EQ(steps[5].setting, "reduced_motion");
	EXPECT_NEAR(steps[5].checks.front().number, 1.0, 1e-9);
}

TEST_F(ScenarioFile, ParsesTheWheelAndTheCaptureOfAStep) {
	const auto scenario = ScenarioTest::load(
			write("steps:\n  - input: {wheel: [0, -3], frames: 4}\n  - capture: shots/frame.png\n"), m_dir);
	ASSERT_TRUE(scenario.has_value()) << scenario.error();
	const auto& steps = scenario->getSteps();
	ASSERT_EQ(steps.size(), 2u);
	EXPECT_EQ(steps[0].frames, 4u);
	EXPECT_FLOAT_EQ(steps[0].wheel.x(), 0.f);
	EXPECT_FLOAT_EQ(steps[0].wheel.y(), -3.f);
	EXPECT_EQ(steps[1].frames, 0u);
	EXPECT_EQ(steps[1].capture, m_dir / "shots" / "frame.png");
}

TEST_F(ScenarioFile, RefusesAMalformedWheelOrCapture) {
	EXPECT_FALSE(ScenarioTest::load(write("steps:\n  - input: {wheel: 3}\n")).has_value());
	EXPECT_FALSE(ScenarioTest::load(write("steps:\n  - input: {wheel: [1, 2, 3]}\n")).has_value());
	EXPECT_FALSE(ScenarioTest::load(write("steps:\n  - input: {wheel: [a, 2]}\n")).has_value());
	EXPECT_FALSE(ScenarioTest::load(write("steps:\n  - capture: ''\n")).has_value());
}

TEST_F(ScenarioFile, TakesAProjectAndAssetFoldersForAFixture) {
	const auto project = m_dir / "game";
	std::filesystem::create_directories(project);
	std::ofstream(project / "owl_project.yml") << "Project:\n  Name: game\n";
	std::filesystem::create_directories(m_dir / "assets");
	const auto scenario = ScenarioTest::load(write("project: game\nassets: [assets]\nsteps:\n  - frames: 1\n"));
	ASSERT_TRUE(scenario.has_value()) << scenario.error();
	EXPECT_EQ(scenario->getProject(), std::filesystem::weakly_canonical(project));
	ASSERT_EQ(scenario->getAssets().size(), 1u);
	EXPECT_EQ(scenario->getAssets().front(), std::filesystem::weakly_canonical(m_dir / "assets"));
	EXPECT_FALSE(ScenarioTest::load(write("project: nowhere\nsteps:\n  - frames: 1\n")).has_value());
	EXPECT_FALSE(ScenarioTest::load(write("assets: nowhere\nsteps:\n  - frames: 1\n")).has_value());
}

TEST_F(ScenarioFile, RejectsBrokenFiles) {
	EXPECT_FALSE(ScenarioTest::load(m_dir / "missing.owltest").has_value());
	EXPECT_FALSE(ScenarioTest::load(write("steps: []\n")).has_value());
	EXPECT_FALSE(ScenarioTest::load(write("steps:\n  - input: {key: Hyper}\n")).has_value());
	EXPECT_FALSE(ScenarioTest::load(write("steps:\n  - expect: {translation.x: 1}\n")).has_value());
	EXPECT_FALSE(ScenarioTest::load(write("steps:\n  - expect: {entity: A, translation.x: {near: 1}}\n")).has_value());
	EXPECT_FALSE(ScenarioTest::load(write("steps:\n  - jump: 3\n")).has_value());
	std::ofstream(m_dir / "noscene.owltest") << "steps:\n  - frames: 1\n";
	EXPECT_FALSE(ScenarioTest::load(m_dir / "noscene.owltest").has_value());
	std::ofstream(m_dir / "badscene.owltest") << "scene: nowhere.owl\nsteps:\n  - frames: 1\n";
	EXPECT_FALSE(ScenarioTest::load(m_dir / "badscene.owltest").has_value());
}

TEST_F(ScenarioFile, ActionsStepHoldsTheBuiltInBindings) {
	const auto scenario = ScenarioTest::load(write(R"(steps:
  - actions: {frames: 4, jump: true, move: [1, -1], primary: true, sprint: false}
)"));
	ASSERT_TRUE(scenario.has_value()) << scenario.error();
	const auto& step = scenario->getSteps().front();
	EXPECT_EQ(step.frames, 4u);
	ASSERT_EQ(step.actions.size(), 4u);
	EXPECT_FLOAT_EQ(step.actions[1].value.y(), -1.f);
	EXPECT_EQ(step.keys.size(), 3u);// Space, D and W
	EXPECT_NE(std::ranges::find(step.keys, input::key::Space), step.keys.end());
	EXPECT_NE(std::ranges::find(step.keys, input::key::D), step.keys.end());
	EXPECT_NE(std::ranges::find(step.keys, input::key::W), step.keys.end());
	ASSERT_EQ(step.mouseButtons.size(), 1u);
	EXPECT_EQ(step.mouseButtons.front(), input::mouse::ButtonLeft);
	EXPECT_FALSE(step.gamepad.has_value());
}

TEST_F(ScenarioFile, ActionsStepUsesTheProjectMap) {
	std::ofstream(m_dir / "owl_project.yml") << "OwlProject:\n  name: Test\n";
	std::ofstream(m_dir / "input_actions.yml") << R"(actions:
  - name: steer
    type: axis
    bindings:
      - {gamepad_axis: left_x, dead_zone: 0.2}
  - name: brake
    type: button
    bindings:
      - {gamepad_button: B, pad: 2}
  - name: aim
    type: vector
    bindings:
      - {gamepad_stick: right, dead_zone: 0.1}
)";
	const auto scenario = ScenarioTest::load(write(R"(steps:
  - actions: {steer: -0.5, aim: [0.5, 0]}
  - actions: {brake: true}
)"));
	ASSERT_TRUE(scenario.has_value()) << scenario.error();
	const auto& first = scenario->getSteps()[0];
	ASSERT_TRUE(first.gamepad.has_value());
	EXPECT_EQ(first.gamepad->pad, 0u);
	EXPECT_TRUE(first.gamepad->state.connected);
	// The injected raw values read back as the held ones once the dead zone and the curve are applied.
	const auto steer =
			input::applyAxisResponse(first.gamepad->state.getAxis(input::gamepad::LeftX), {.deadZone = 0.2f});
	EXPECT_NEAR(steer, -0.5f, 1e-4f);
	const auto aim =
			input::applyStickResponse(first.gamepad->state.getStick(input::gamepad::Stick::Right), {.deadZone = 0.1f});
	EXPECT_NEAR(aim.x(), 0.5f, 1e-4f);
	EXPECT_NEAR(aim.y(), 0.f, 1e-4f);
	const auto& second = scenario->getSteps()[1];
	ASSERT_TRUE(second.gamepad.has_value());
	EXPECT_EQ(second.gamepad->pad, 2u);
	EXPECT_TRUE(second.gamepad->state.isButtonPressed(input::gamepad::B));
}

TEST_F(ScenarioFile, ActionsStepRejectsWhatItCannotHold) {
	EXPECT_FALSE(ScenarioTest::load(write("steps:\n  - actions: {fly: true}\n")).has_value());
	EXPECT_FALSE(ScenarioTest::load(write("steps:\n  - actions: [jump]\n")).has_value());
	EXPECT_FALSE(ScenarioTest::load(write("steps:\n  - actions: {move: [1]}\n")).has_value());
	EXPECT_FALSE(ScenarioTest::load(write("steps:\n  - actions: {frames: 0, jump: true}\n")).has_value());
	std::ofstream(m_dir / "owl_project.yml") << "OwlProject:\n  name: Test\n";
	std::ofstream(m_dir / "input_actions.yml") << "actions:\n  - {name: jump, bindings: []}\n";
	EXPECT_FALSE(ScenarioTest::load(write("steps:\n  - actions: {jump: true}\n")).has_value());
	std::ofstream(m_dir / "input_actions.yml") << "actions:\n  - {name: jump, type: slider}\n";
	EXPECT_FALSE(ScenarioTest::load(write("steps:\n  - frames: 1\n")).has_value());
}

TEST(ScenarioTest, ChecksEntitiesAndGameState) {
	core::Log::init(core::Log::Level::Off);
	scene::Scene scn;
	auto coin = scn.createEntity("Coin");
	coin.getComponent<scene::component::Transform>().transform.translation() = {2.f, 3.f, 0.f};
	scn.getGameState().set("score", int64_t{10});
	scn.getGameState().set("level", std::string{"castle"});
	const auto expect = [](const std::string& iEntity, const std::string& iField, const ScenarioCheck::Op iOp,
						   const double iValue) -> ScenarioStep {
		ScenarioStep step;
		step.entity = iEntity;
		step.checks.push_back(makeCheck(iField, iOp, iValue));
		return step;
	};
	EXPECT_EQ(ScenarioTest::check(expect("Coin", "translation.x", ScenarioCheck::Op::Equals, 2.0), scn), "");
	EXPECT_EQ(ScenarioTest::check(expect("Coin", "translation.y", ScenarioCheck::Op::Greater, 2.5), scn), "");
	EXPECT_EQ(ScenarioTest::check(expect("Coin", "exists", ScenarioCheck::Op::Equals, 1.0), scn), "");
	EXPECT_EQ(ScenarioTest::check(expect("Ghost", "exists", ScenarioCheck::Op::Equals, 0.0), scn), "");
	EXPECT_NE(ScenarioTest::check(expect("Coin", "translation.x", ScenarioCheck::Op::Less, 1.0), scn), "");
	EXPECT_NE(ScenarioTest::check(expect("Ghost", "translation.x", ScenarioCheck::Op::Equals, 0.0), scn), "");
	EXPECT_NE(ScenarioTest::check(expect("Coin", "colour.r", ScenarioCheck::Op::Equals, 0.0), scn), "");
	EXPECT_NE(ScenarioTest::check(expect("Nobody", "translation.x", ScenarioCheck::Op::Equals, 0.0), scn)
					  .find("not found"),
			  std::string::npos);

	ScenarioStep score;
	score.gameState = "score";
	score.checks.push_back(makeCheck("value", ScenarioCheck::Op::Equals, 10.0));
	EXPECT_EQ(ScenarioTest::check(score, scn), "");
	score.checks.front().op = ScenarioCheck::Op::Greater;
	EXPECT_NE(ScenarioTest::check(score, scn), "");
	ScenarioStep level;
	level.gameState = "level";
	level.checks.push_back(makeCheck("value", ScenarioCheck::Op::Equals, 0.0));
	level.checks.front().text = "castle";
	EXPECT_EQ(ScenarioTest::check(level, scn), "");
	level.checks.front().text = "dungeon";
	EXPECT_NE(ScenarioTest::check(level, scn), "");
	level.gameState = "unset";
	EXPECT_NE(ScenarioTest::check(level, scn), "");
	core::Log::invalidate();
}

TEST(ScenarioTest, ChecksTheSettingsOfTheEngineContext) {
	core::Log::init(core::Log::Level::Off);
	scene::Scene scn;
	ScenarioStep mode;
	mode.setting = "color_blind_mode";
	mode.checks.push_back(makeCheck("value", ScenarioCheck::Op::Equals, 0.0));
	mode.checks.front().text = "tritanopia";
	EXPECT_NE(ScenarioTest::check(mode, scn).find("not set"), std::string::npos);
	app::EngineContext context;
	scn.setEngineContext(&context);
	context.getSettings().set("color_blind_mode", std::string{"tritanopia"});
	EXPECT_EQ(ScenarioTest::check(mode, scn), "");
	context.getSettings().set("color_blind_mode", std::string{"none"});
	EXPECT_NE(ScenarioTest::check(mode, scn), "");
	core::Log::invalidate();
}

TEST_F(ScenarioFile, RunnerFailsOnABrokenExpectation) {
#ifndef OWL_RUNNER_EXECUTABLE
	GTEST_SKIP() << "OwlRunner is not built (OWL_BUILD_NEST=OFF).";
#else
	const auto scene = test::getRootPath() / "engine_demo" / "scenes" / "platformer_house.owl";
	const auto file = m_dir / "fail.owltest";
	std::ofstream(file) << std::format(
			"scene: {}\nsteps:\n  - frames: 2\n  - expect: {{entity: NoSuchEntity, exists: true}}\n",
			scene.generic_string());
	auto command = std::format(R"("{}" --scenario "{}")", OWL_RUNNER_EXECUTABLE, file.string());
#ifdef OWL_PLATFORM_WINDOWS
	command = std::format(R"("{}")", command);
#endif
	// NOLINTNEXTLINE(bugprone-command-processor) The scenario is played by the runner process itself.
	EXPECT_NE(std::system(command.c_str()), 0);
#endif
}

TEST_F(ScenarioFile, LoadsAReplayAndItsChecks) {
	scene::Replay replay;
	replay.frames.resize(3);
	ASSERT_TRUE(replay.saveFile(m_dir / "session.owlreplay"));
	const auto scenario = ScenarioTest::load(write("replay: session.owlreplay\n"
												   "steps:\n"
												   "  - frames: 4\n"
												   "  - expect: {replay: finished}\n"
												   "  - expect: {world_hash: 0x00000000000000ff}\n"));
	ASSERT_TRUE(scenario.has_value()) << scenario.error();
	ASSERT_NE(scenario->getReplay(), nullptr);
	EXPECT_EQ(scenario->getReplay()->frames.size(), 3u);
	EXPECT_EQ(scenario->getSteps()[1].replay, "finished");
	EXPECT_EQ(scenario->getSteps()[2].worldHash, 0xffu);
	EXPECT_FALSE(ScenarioTest::load(write("replay: missing.owlreplay\nsteps:\n  - frames: 1\n")).has_value());
	EXPECT_FALSE(ScenarioTest::load(write("steps:\n  - expect: {replay: maybe}\n")).has_value());
}

TEST(ScenarioTest, ChecksTheReplayAndTheWorldHash) {
	core::Log::init(core::Log::Level::Off);
	scene::Scene scn;
	ScenarioStep synced;
	synced.replay = "synced";
	EXPECT_NE(ScenarioTest::check(synced, scn).find("replays nothing"), std::string::npos);
	auto replay = mkShared<scene::Replay>();
	replay->frames.resize(2);
	replay->startHash = scene::computeWorldHash(scn);
	ASSERT_TRUE(scn.setPlaybackReplay(replay));
	scn.onStartRuntime();
	EXPECT_EQ(ScenarioTest::check(synced, scn), "");
	ScenarioStep finished;
	finished.replay = "finished";
	EXPECT_NE(ScenarioTest::check(finished, scn).find("frame 0 of 2"), std::string::npos);
	const core::Timestep step;
	scn.onUpdateRuntime(step, false);
	scn.onUpdateRuntime(step, false);
	EXPECT_EQ(ScenarioTest::check(finished, scn), "");
	ScenarioStep hash;
	hash.worldHash = scene::computeWorldHash(scn);
	EXPECT_EQ(ScenarioTest::check(hash, scn), "");
	hash.worldHash = *hash.worldHash ^ 1u;
	EXPECT_NE(ScenarioTest::check(hash, scn).find("world hash"), std::string::npos);
	scn.onEndRuntime();
	core::Log::invalidate();
}

TEST(ScenarioTest, backendOption) {
	using Type = owl::renderer::gpu::RenderAPI::Type;
	std::array<std::string, 5> storage{"OwlRunner", "--scenario", "a.owltest", "--backend", "opengl"};
	std::vector<char*> argv;
	for (auto& arg: storage) argv.push_back(arg.data());
	const auto parse = [&argv](const int iCount) -> owl::expected<Type, std::string> {
		return ScenarioTest::parseScenarioBackend(iCount, argv.data());
	};
	EXPECT_EQ(parse(5).value(), Type::OpenGL);
	EXPECT_EQ(parse(3).value(), Type::Null);
	EXPECT_FALSE(parse(4).has_value());
	storage[4] = "metal";
	argv[4] = storage[4].data();
	EXPECT_NE(parse(5).error().find("metal"), std::string::npos);
}
