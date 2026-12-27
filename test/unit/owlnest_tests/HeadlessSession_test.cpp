/**
 * @file HeadlessSession_test.cpp
 * @author Silmaen
 * @date 14/10/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "testHelper.h"

#include "nestTestHelper.h"
#include "scene/RegistryAccess.h"
#include "session/HeadlessSession.h"

#include <app/Application.h>
#include <core/YamlNode.h>
#include <data/sequence/Sequence.h>
#include <data/table/DataTable.h>
#include <input/KeyCodes.h>
#include <renderer/RenderStack.h>
#include <renderer/Renderer.h>
#include <renderer/TextureDecoder.h>
#include <renderer/gpu/Texture.h>
#include <scene/Entity.h>
#include <scene/TilemapAsset.h>
#include <scene/component/Canvas.h>
#include <scene/component/SpriteRenderer.h>
#include <scene/component/Tag.h>
#include <scene/component/Transform.h>
#include <scene/pcg/PcgGraph.h>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <format>
#include <fstream>
#include <sstream>
#include <string>
#include <string_view>
#include <tuple>
#include <variant>
#include <vector>

using namespace owl;
using namespace owl::nest;
using namespace owl::nest::session;

namespace {

OWL_DIAG_PUSH
OWL_DIAG_DISABLE_CLANG("-Wweak-vtables")
class HeadlessSessionTest : public ::testing::Test {
protected:
	void SetUp() override {
		core::Log::init(core::Log::Level::Off);
		m_app = mkShared<app::Application>(app::AppParams{.args = nullptr,
														  .frameLogFrequency = 0,
														  .name = "headlessSessionTest",
														  .assetsPattern = "",
														  .icon = "",
														  .width = 0,
														  .height = 0,
														  .argCount = 0,
														  .renderer = renderer::gpu::RenderAPI::Type::Null,
														  .hasGui = false,
														  .useDebugging = false,
														  .isDummy = true});
	}

	void TearDown() override {
		app::Application::invalidate();
		m_app.reset();
		core::Log::invalidate();
	}

	static auto samplePath() -> std::filesystem::path {
		return owl::test::getRootPath() / "engine_demo" / "scenes" / "platformer_house.owl";
	}

	static auto playerX(const EditorSession& iSession) -> float {
		const auto scene = iSession.getSessionScene();
		return scene->getWorldTransform(scene->getPrimaryPlayer()).translation().x();
	}

	/// Dummy application on the Null renderer.
	shared<app::Application> m_app;
};
OWL_DIAG_POP

}// namespace

TEST_F(HeadlessSessionTest, LoadsASampleScene) {
	HeadlessSession session;
	EXPECT_FALSE(session.getSessionScene());
	EXPECT_EQ(session.getSessionUndo(), nullptr);
	ASSERT_TRUE(session.loadScene(samplePath()).has_value());
	ASSERT_TRUE(session.getSessionScene());
	EXPECT_EQ(session.getSessionScenePath(), std::filesystem::weakly_canonical(samplePath()));
	EXPECT_EQ(session.getProjectDirectory(),
			  std::filesystem::weakly_canonical(owl::test::getRootPath() / "engine_demo"));
	EXPECT_FALSE(session.isScenePlaying());
	ASSERT_NE(session.getSessionUndo(), nullptr);
	EXPECT_FALSE(session.getSessionUndo()->canUndo());
	EXPECT_GT(session.getStatistics().entityCount, 0u);
	EXPECT_TRUE(session.getSessionScene()->getPrimaryPlayer());
	EXPECT_EQ(session.getRegistry().find("entity.create")->name, "entity.create");

	const auto missing = session.loadScene(owl::test::getRootPath() / "engine_demo" / "scenes" / "missing.owl");
	ASSERT_FALSE(missing.has_value());
	EXPECT_EQ(missing.error().error, SessionError::LoadFailed);
	EXPECT_EQ(session.getSessionScenePath(), std::filesystem::weakly_canonical(samplePath()));
}

TEST_F(HeadlessSessionTest, RunsCommandsAndUndoesThem) {
	HeadlessSession session;
	ASSERT_TRUE(session.loadScene(samplePath()).has_value());
	const auto before = nest::test::sceneState(*session.getSessionScene());

	const auto created = session.execute("entity.create", {{"name", std::string{"Crate"}}});
	ASSERT_TRUE(created.has_value());
	const auto crate = session.getSessionScene()->findEntityByUUID(created->entity);
	ASSERT_TRUE(crate);
	const auto moved = session.execute("entity.set_transform",
									   {{"entity", std::string{"Crate"}}, {"translation", math::vec3{2.f, 3.f, 0.f}}});
	ASSERT_TRUE(moved.has_value());
	EXPECT_FLOAT_EQ(nest::test::localX(crate), 2.f);
	EXPECT_TRUE(session.getSessionUndo()->isDirty());

	ASSERT_TRUE(session.execute("edit.undo", {}).has_value());
	ASSERT_TRUE(session.execute("edit.undo", {}).has_value());
	EXPECT_EQ(nest::test::sceneState(*session.getSessionScene()), before);
	EXPECT_FALSE(session.execute("edit.undo", {}).has_value());
	ASSERT_TRUE(session.execute("edit.redo", {}).has_value());
	EXPECT_TRUE(session.getSessionScene()->findEntityByUUID(created->entity));

	const auto unknown = session.execute("entity.teleport", {});
	ASSERT_FALSE(unknown.has_value());
	EXPECT_EQ(unknown.error().error, commands::CommandError::UnknownCommand);
}

TEST_F(HeadlessSessionTest, SavesThroughTheSceneCommand) {
	HeadlessSession session;
	session.newScene();
	EXPECT_TRUE(session.getSessionScenePath().empty());
	ASSERT_TRUE(session.execute("entity.create", {{"name", std::string{"Lonely"}}}).has_value());
	EXPECT_FALSE(session.execute("scene.save", {}).has_value());
	const auto file = std::filesystem::temp_directory_path() / "owl_headless_session_save.owl";
	std::filesystem::remove(file);
	const auto saved = session.execute("scene.save", {{"path", file.string()}});
	ASSERT_TRUE(saved.has_value());
	EXPECT_EQ(session.getSessionScenePath(), file);
	EXPECT_FALSE(session.getSessionUndo()->isDirty());
	EXPECT_TRUE(exists(file));
	std::filesystem::remove(file);
}

TEST_F(HeadlessSessionTest, BuildsAHudFromNewToOpen) {
	HeadlessSession session;
	ASSERT_TRUE(session.execute("scene.new", {{"kind", std::string{"hud"}}}).has_value());
	EXPECT_EQ(session.getSessionScene()->getDocumentKind(), scene::DocumentKind::Hud);
	EXPECT_EQ(session.getSessionScene()->view<scene::component::Canvas>().size(), 1u);
	ASSERT_TRUE(session.execute("hud.add_widget", {{"kind", std::string{"label"}}, {"name", std::string{"Score"}}})
						.has_value());
	const auto file = std::filesystem::temp_directory_path() / "owl_headless_session_hud.owlhud";
	std::filesystem::remove(file);
	ASSERT_TRUE(session.execute("scene.save", {{"path", file.string()}}).has_value());
	ASSERT_TRUE(session.execute("scene.new", {}).has_value());
	EXPECT_EQ(session.getSessionScene()->getDocumentKind(), scene::DocumentKind::Scene);
	EXPECT_FALSE(session.execute("scene.open", {{"path", (file.parent_path() / "none.owlhud").string()}}).has_value());
	ASSERT_TRUE(session.execute("scene.open", {{"path", file.string()}}).has_value());
	const auto tags = session.getSessionScene()->view<scene::component::Tag>();
	EXPECT_TRUE(std::ranges::any_of(tags, [&tags](const auto iEntity) -> bool {
		return tags.get<scene::component::Tag>(iEntity).tag == "Score";
	}));
	std::filesystem::remove(file);
}

TEST_F(HeadlessSessionTest, PlaysTicksDeterministically) {
	OWL_REQUIRE_MODULE(PHYSICS);
	HeadlessSession session;
	ASSERT_TRUE(session.loadScene(samplePath()).has_value());
	const float editX = playerX(session);

	ASSERT_TRUE(session.startPlay({.frames = 0, .ticks = 30, .stopAtEnd = false}).has_value());
	EXPECT_TRUE(session.isScenePlaying());
	EXPECT_FALSE(session.isPlayRunning());
	const auto report = session.takePlayReport();
	ASSERT_TRUE(report.has_value());
	EXPECT_EQ(report->frames, 30u);
	EXPECT_EQ(report->ticks, 30u);
	EXPECT_FALSE(report->interrupted);
	EXPECT_GT(report->entityCount, 0u);
	EXPECT_FALSE(report->capture.has_value());
	EXPECT_FALSE(session.takePlayReport().has_value());
	EXPECT_EQ(session.getStatistics().tickCount, 30u);
	const float firstRun = playerX(session);
	EXPECT_NEAR(firstRun, 4.5f, 0.01f);

	// Held keys apply to the frames of the play; a playing scene goes on from where it is.
	ASSERT_TRUE(session.startPlay({.frames = 20, .keys = {input::key::Right}, .stopAtEnd = false}).has_value());
	EXPECT_GT(playerX(session), 5.f);

	const auto refused = session.execute("entity.create", {});
	ASSERT_FALSE(refused.has_value());
	EXPECT_EQ(refused.error().error, commands::CommandError::RefusedDuringPlay);

	ASSERT_TRUE(session.stopPlay().has_value());
	EXPECT_FALSE(session.isScenePlaying());
	EXPECT_FLOAT_EQ(playerX(session), editX);
	EXPECT_EQ(session.getStatistics().tickCount, 0u);

	ASSERT_TRUE(session.startPlay({.ticks = 30, .stopAtEnd = false}).has_value());
	EXPECT_FLOAT_EQ(playerX(session), firstRun);
	ASSERT_TRUE(session.stopPlay().has_value());
}

TEST_F(HeadlessSessionTest, PlaysAndStopsEveryDemoScene) {
	OWL_REQUIRE_MODULE(PHYSICS);
	for (const auto& entry: std::filesystem::directory_iterator(owl::test::getRootPath() / "engine_demo" / "scenes")) {
		if (entry.path().extension() != ".owl")
			continue;
		SCOPED_TRACE(entry.path().filename().string());
		HeadlessSession session;
		ASSERT_TRUE(session.loadScene(entry.path()).has_value());
		ASSERT_TRUE(session.startPlay({.frames = 0, .ticks = 30, .stopAtEnd = false}).has_value());
		ASSERT_TRUE(session.startPlay({.frames = 10, .keys = {input::key::Tab}, .stopAtEnd = false}).has_value());
		ASSERT_TRUE(session.stopPlay().has_value());
		EXPECT_FALSE(session.isScenePlaying());
	}
}

TEST_F(HeadlessSessionTest, BoundsAPlayByTicksAtALargerStep) {
	HeadlessSession session;
	ASSERT_TRUE(session.loadScene(samplePath()).has_value());
	const double tickMs = 1000.0 / static_cast<double>(m_app->getEngineContext().getSimulationSettings().tickRate);
	ASSERT_TRUE(session.startPlay({.frames = 100, .ticks = 10, .timestepMs = 2.0 * tickMs}).has_value());
	const auto report = session.takePlayReport();
	ASSERT_TRUE(report.has_value());
	EXPECT_EQ(report->ticks, 10u);
	EXPECT_EQ(report->frames, 5u);
	EXPECT_NEAR(report->timestepMs, 2.0 * tickMs, 0.01);
	EXPECT_FALSE(session.isScenePlaying());
}

TEST_F(HeadlessSessionTest, RefusesInvalidRequests) {
	HeadlessSession session;
	const auto noScene = session.startPlay({.frames = 1});
	ASSERT_FALSE(noScene.has_value());
	EXPECT_EQ(noScene.error().error, SessionError::NoScene);
	EXPECT_EQ(session.captureFrame().error().error, SessionError::NoScene);
	session.newScene();
	EXPECT_EQ(session.startPlay({}).error().error, SessionError::InvalidRequest);
	EXPECT_EQ(session.startPlay({.frames = PlayRequest::maxCount + 1}).error().error, SessionError::InvalidRequest);
	EXPECT_EQ(session.startPlay({.frames = 1, .timestepMs = -1.0}).error().error, SessionError::InvalidRequest);
	EXPECT_EQ(session.stopPlay().error().error, SessionError::NotPlaying);
	EXPECT_FALSE(session.isScenePlaying());
}

TEST_F(HeadlessSessionTest, CapturesABlankFrameOnTheNullRenderer) {
	HeadlessSession session{{64, 48}};
	ASSERT_TRUE(session.loadScene(samplePath()).has_value());
	const auto frame = session.captureFrame();
	ASSERT_TRUE(frame.has_value());
	EXPECT_EQ(frame->size, (math::vec2ui{64, 48}));
	ASSERT_TRUE(frame->isValid());
	size_t unexpectedBytes = 0;
	for (size_t i = 0; i < frame->rgba.size(); ++i)
		if (frame->rgba[i] != (i % 4 == 3 ? 255 : 0))
			++unexpectedBytes;
	EXPECT_EQ(unexpectedBytes, 0u);
	const auto png = frame->encodePng();
	ASSERT_FALSE(png.empty());
	const auto decoded = renderer::decodeImageBytes(png, 4);
	ASSERT_TRUE(decoded.valid);
	EXPECT_EQ(decoded.size, (math::vec2ui{64, 48}));
	EXPECT_TRUE(FrameCapture{}.encodePng().empty());

	ASSERT_TRUE(session.startPlay({.frames = 3, .capture = true}).has_value());
	const auto report = session.takePlayReport();
	ASSERT_TRUE(report.has_value());
	ASSERT_TRUE(report->capture.has_value());
	EXPECT_TRUE(report->capture->isValid());
	EXPECT_EQ(report->capture->size, (math::vec2ui{64, 48}));
}

TEST_F(HeadlessSessionTest, MeasuresTheFrames) {
	HeadlessSession session;
	ASSERT_TRUE(session.loadScene(samplePath()).has_value());
	EXPECT_EQ(session.getStatistics().frameCount, 0u);
	ASSERT_TRUE(session.startPlay({.frames = 10}).has_value());
	const auto statistics = session.getStatistics();
	EXPECT_EQ(statistics.frameCount, 10u);
	EXPECT_GE(statistics.meanFrameMs, 0.0);
	EXPECT_GE(statistics.lastFrameMs, 0.0);
	EXPECT_GT(statistics.entityCount, 0u);
	const auto report = session.takePlayReport();
	ASSERT_TRUE(report.has_value());
	EXPECT_GE(report->totalMs, report->maxFrameMs);
	EXPECT_GE(report->getMeanFrameMs(), 0.0);
	EXPECT_GT(report->drawCalls, 0u);
}

TEST(SessionStatistics, AveragesTheFrames) {
	SessionStatistics statistics;
	statistics.addFrame(2.0, 3);
	statistics.addFrame(4.0, 5);
	EXPECT_EQ(statistics.frameCount, 2u);
	EXPECT_DOUBLE_EQ(statistics.meanFrameMs, 3.0);
	EXPECT_DOUBLE_EQ(statistics.lastFrameMs, 4.0);
	EXPECT_EQ(statistics.lastDrawCalls, 5u);
	EXPECT_DOUBLE_EQ(PlayReport{}.getMeanFrameMs(), 0.0);
}

TEST_F(HeadlessSessionTest, ProjectSwitchDrawsTheTexturesOfTheNewProject) {
	const auto root = std::filesystem::temp_directory_path() / "owl_session_project_switch";
	std::filesystem::remove_all(root);
	const auto makeProject = [&root](const std::string& iName, const uint32_t iSide) -> std::filesystem::path {
		const auto dir = root / iName;
		std::filesystem::create_directories(dir / "textures");
		std::filesystem::create_directories(dir / "scenes");
		std::ofstream{dir / "owl_project.yml"} << std::format("OwlProject:\n  name: {}\n", iName);
		std::ofstream{dir / "scenes" / "main.owl"}
				<< "Scene: main\nEntities:\n  - Entity: 42\n    Tag:\n      tag: Crate\n"
				   "    Transform:\n      translation: [0, 0, 0]\n"
				   "    SpriteRenderer:\n      color: [1, 1, 1, 1]\n"
				   "      texture: nam:textures/crate.png\n";
		const std::vector<uint8_t> pixels(static_cast<size_t>(iSide) * iSide * 4, 0xff);
		std::ignore = renderer::writeImagePng(dir / "textures" / "crate.png", {iSide, iSide}, pixels);
		return dir;
	};
	const auto spriteSide = [](const EditorSession& iSession) -> uint32_t {
		const auto scene = iSession.getSessionScene();
		for (const auto entity: scene->view<scene::component::SpriteRenderer>()) {
			if (const auto& texture =
						scene::RegistryAccess::get(*scene).get<scene::component::SpriteRenderer>(entity).texture;
				texture)
				return texture->getSize().x();
		}
		return 0;
	};
	const auto first = makeProject("first", 2);
	const auto second = makeProject("second", 4);
	{
		HeadlessSession session;
		ASSERT_TRUE(session.loadScene(first / "scenes" / "main.owl").has_value());
		EXPECT_EQ(spriteSide(session), 2u);
		ASSERT_TRUE(session.loadScene(second / "scenes" / "main.owl").has_value());
		EXPECT_EQ(session.getProjectDirectory(), std::filesystem::weakly_canonical(second));
		EXPECT_EQ(spriteSide(session), 4u);
	}
	EXPECT_FALSE(m_app->getRenderer().getTextureLibrary().exists("nam:textures/crate.png"));
	std::filesystem::remove_all(root);
}

TEST(SessionProject, FindsTheProjectOfAScene) {
	const auto root = owl::test::getRootPath();
	EXPECT_EQ(findProjectDirectory(root / "engine_demo" / "scenes" / "main_menu.owl"), root / "engine_demo");
	EXPECT_TRUE(findProjectDirectory(std::filesystem::path{"/no_such_dir/scene.owl"}).empty());
}

TEST_F(HeadlessSessionTest, AddedRenderLayerIsSavedInTheProject) {
	const auto root = std::filesystem::temp_directory_path() / "owl_session_add_layer";
	std::filesystem::remove_all(root);
	std::filesystem::create_directories(root / "scenes");
	std::ofstream{root / "owl_project.yml"} << "OwlProject:\n  name: Layers\n  firstScene: scenes/main.owl\n";
	std::ofstream{root / "scenes" / "main.owl"} << "Scene: main\nEntities: []\n";
	{
		HeadlessSession session;
		ASSERT_TRUE(session.loadScene(root / "scenes" / "main.owl").has_value());
		EXPECT_FALSE(session.execute("project.add_render_layer", {{"type", std::string{"RendererMesh"}},
																  {"name", std::string{"props"}},
																  {"config", std::string{"[1, 2]"}}})
							 .has_value());
		ASSERT_TRUE(
				session.execute("project.add_render_layer", {{"type", std::string{"RendererMesh"}},
															 {"name", std::string{"props"}},
															 {"config", std::string{"{Projection: Raycast, Fov: 66}"}}})
						.has_value());
	}
	const auto project = core::YamlDocument::fromFile(root / "owl_project.yml");
	const auto stack =
			renderer::RendererStackConfig::fromYaml(project->getRoot()["OwlProject"]["RendererStack"].emit());
	const auto* props = stack.find("props");
	ASSERT_NE(props, nullptr);
	EXPECT_EQ(props->typeKey, "RendererMesh");
	EXPECT_NE(props->defaultConfig.find("Raycast"), std::string::npos);
	EXPECT_EQ(project->getRoot()["OwlProject"]["name"].as<std::string>(std::string{}), "Layers");
	std::filesystem::remove_all(root);
}

TEST_F(HeadlessSessionTest, EditsSequencesAndScriptsInTheirFiles) {
	const auto root = std::filesystem::temp_directory_path() / "owl_session_documents";
	std::filesystem::remove_all(root);
	std::filesystem::create_directories(root / "scenes");
	std::ofstream{root / "owl_project.yml"} << "OwlProject:\n  name: Documents\n";
	std::ofstream{root / "scenes" / "main.owl"} << "Scene: main\nEntities: []\n";
	{
		HeadlessSession session;
		ASSERT_TRUE(session.loadScene(root / "scenes" / "main.owl").has_value());
		ASSERT_TRUE(session.execute("sequence.create", {{"path", (root / "ride.owlseq").string()}}).has_value());
		const auto longer = session.execute("sequence.set_duration",
											{{"path", (root / "ride.owlseq").string()}, {"duration", 7.5}});
		ASSERT_TRUE(longer.has_value()) << longer.error().message;
		ASSERT_TRUE(session.execute("vs.create", {{"path", (root / "ride.owlvs").string()}}).has_value());
		const auto added = session.execute(
				"vs.add_node", {{"path", (root / "ride.owlvs").string()}, {"type", std::string{"event.on_update"}}});
		ASSERT_TRUE(added.has_value()) << added.error().message;
		EXPECT_FALSE(
				session.execute("sequence.set_duration", {{"path", (root / "none.owlseq").string()}, {"duration", 2.0}})
						.has_value());
	}
	const auto sequence = data::sequence::Sequence::loadFile(root / "ride.owlseq");
	ASSERT_TRUE(sequence.has_value());
	EXPECT_FLOAT_EQ(sequence->duration, 7.5f);
	std::string script;
	{
		const std::ifstream file{root / "ride.owlvs"};
		std::stringstream content;
		content << file.rdbuf();
		script = content.str();
	}
	EXPECT_NE(script.find("event.on_update"), std::string::npos);
	std::filesystem::remove_all(root);
}

TEST_F(HeadlessSessionTest, EditsTilesetsInTheirFiles) {
	const auto root = std::filesystem::temp_directory_path() / "owl_session_tilesets";
	std::filesystem::remove_all(root);
	std::filesystem::create_directories(root / "scenes");
	std::ofstream{root / "owl_project.yml"} << "OwlProject:\n  name: Tilesets\n";
	std::ofstream{root / "scenes" / "main.owl"} << "Scene: main\nEntities: []\n";
	const auto path = (root / "blocks.owltileset").string();
	{
		HeadlessSession session;
		ASSERT_TRUE(session.loadScene(root / "scenes" / "main.owl").has_value());
		ASSERT_TRUE(session.execute("tileset.create", {{"path", path}, {"columns", int64_t{2}}, {"rows", int64_t{2}}})
							.has_value());
		const auto named = session.execute("tileset.set_tile_meta",
										   {{"path", path}, {"tile", int64_t{1}}, {"name", std::string{"stone"}}});
		ASSERT_TRUE(named.has_value()) << named.error().message;
		const auto filtered =
				session.execute("tileset.set_filter", {{"path", path}, {"filter", std::string{"PixelArt"}}});
		ASSERT_TRUE(filtered.has_value()) << filtered.error().message;
		EXPECT_FALSE(session.execute("tileset.clear_tiles", {{"path", path}, {"tiles", std::string{"1"}}}).has_value());
	}
	const auto text = platform::fileToString(path);
	EXPECT_NE(text.find("stone"), std::string::npos);
	EXPECT_NE(text.find("PixelArt"), std::string::npos);
	std::filesystem::remove_all(root);
}

TEST_F(HeadlessSessionTest, EditsPcgGraphsInTheirFiles) {
	const auto root = std::filesystem::temp_directory_path() / "owl_session_pcg";
	std::filesystem::remove_all(root);
	std::filesystem::create_directories(root / "scenes");
	std::ofstream{root / "owl_project.yml"} << "OwlProject:\n  name: Pcg\n";
	std::ofstream{root / "scenes" / "main.owl"} << "Scene: main\nEntities: []\n";
	const auto path = (root / "pcg" / "caves.owlpcg").string();
	const auto text = [](const commands::CommandResult& iResult, const std::string& iKey) -> std::string {
		return std::get<std::string>(iResult.data.at(iKey));
	};
	{
		HeadlessSession session;
		ASSERT_TRUE(session.loadScene(root / "scenes" / "main.owl").has_value());
		ASSERT_TRUE(session.execute("pcg.create", {{"path", path}, {"empty", true}}).has_value());
		EXPECT_FALSE(session.execute("pcg.create", {{"path", path}}).has_value());
		// The graph is an asset at once: its sidecar gives it a GUID.
		EXPECT_TRUE(std::filesystem::exists(path + ".owlmeta"));
		const auto random = session.execute("pcg.add_node", {{"path", path}, {"type", std::string{"source.random"}}});
		ASSERT_TRUE(random.has_value()) << random.error().message;
		const auto cave = session.execute(
				"pcg.add_node",
				{{"path", path}, {"type", std::string{"field.cellular"}}, {"position", math::vec2{220.f, 0.f}}});
		ASSERT_TRUE(cave.has_value());
		const auto out = session.execute("pcg.add_node", {{"path", path}, {"type", std::string{"output.tiles"}}});
		ASSERT_TRUE(out.has_value());
		EXPECT_FALSE(
				session.execute("pcg.add_node", {{"path", path}, {"type", std::string{"source.none"}}}).has_value());
		const auto randomId = text(*random, "node");
		const auto caveId = text(*cave, "node");
		const auto outId = text(*out, "node");
		const auto link = [&](const std::string& iFrom, const std::string& iFromPin, const std::string& iTo,
							  const std::string& iToPin) -> bool {
			return session
					.execute("pcg.link", {{"path", path},
										  {"from_node", iFrom},
										  {"from_pin", iFromPin},
										  {"to_node", iTo},
										  {"to_pin", iToPin}})
					.has_value();
		};
		EXPECT_TRUE(link(randomId, "Field", caveId, "Mask"));
		EXPECT_TRUE(link(caveId, "Mask", outId, "Mask"));
		EXPECT_FALSE(link(caveId, "Mask", caveId, "Mask"));
		EXPECT_FALSE(link(randomId, "Points", outId, "Mask"));
		EXPECT_TRUE(session.execute("pcg.set_value", {{"path", path},
													  {"node", caveId},
													  {"key", std::string{"iterations"}},
													  {"value", std::string{"6"}}})
							.has_value());
		EXPECT_FALSE(session.execute("pcg.set_value", {{"path", path},
													   {"node", caveId},
													   {"key", std::string{"iterations"}},
													   {"value", std::string{"99"}}})
							 .has_value());
		EXPECT_FALSE(session.execute("pcg.set_value", {{"path", path},
													   {"node", caveId},
													   {"key", std::string{"edges"}},
													   {"value", std::string{"wavy"}}})
							 .has_value());
		EXPECT_TRUE(session.execute("pcg.move_nodes",
									{{"path", path}, {"nodes", outId}, {"offset", math::vec2{440.f, 20.f}}})
							.has_value());
		EXPECT_TRUE(session.execute("pcg.set_link_waypoints", {{"path", path},
															   {"to_node", outId},
															   {"to_pin", std::string{"Mask"}},
															   {"points", std::string{"300,10; 400,20"}}})
							.has_value());
		const auto graph = scene::pcg::loadFromFile(path);
		ASSERT_TRUE(graph.has_value());
		ASSERT_EQ(graph->nodes.size(), 3u);
		EXPECT_EQ(graph->links.size(), 2u);
		const auto* moved = graph->findNode(core::UUID{std::stoull(outId)});
		ASSERT_NE(moved, nullptr);
		EXPECT_FLOAT_EQ(moved->position[0], 440.f);
		EXPECT_EQ(graph->findNode(core::UUID{std::stoull(caveId)})->values.at("iterations"), "6");
		EXPECT_EQ(std::ranges::count_if(graph->links,
										[](const auto& iLink) -> bool { return iLink.waypoints.size() == 2; }),
				  1);
		EXPECT_TRUE(session.execute("pcg.unlink", {{"path", path}, {"to_node", outId}}).has_value());
		EXPECT_TRUE(session.execute("pcg.remove_nodes", {{"path", path}, {"nodes", randomId}}).has_value());
	}
	const auto graph = scene::pcg::loadFromFile(path);
	ASSERT_TRUE(graph.has_value());
	EXPECT_EQ(graph->nodes.size(), 2u);
	EXPECT_TRUE(graph->links.empty());
	std::filesystem::remove_all(root);
}

TEST_F(HeadlessSessionTest, EditsDataTablesInTheirFiles) {
	const auto root = std::filesystem::temp_directory_path() / "owl_session_tables";
	std::filesystem::remove_all(root);
	std::filesystem::create_directories(root / "scenes");
	std::ofstream{root / "owl_project.yml"} << "OwlProject:\n  name: Tables\n";
	std::ofstream{root / "scenes" / "main.owl"} << "Scene: main\nEntities: []\n";
	const auto path = (root / "tables" / "monsters.owltable").string();
	{
		HeadlessSession session;
		ASSERT_TRUE(session.loadScene(root / "scenes" / "main.owl").has_value());
		ASSERT_TRUE(session.execute("table.create", {{"path", path}}).has_value());
		const auto column = session.execute(
				"table.add_column", {{"path", path}, {"name", std::string{"hp"}}, {"type", std::string{"Integer"}}});
		ASSERT_TRUE(column.has_value()) << column.error().message;
		for (const auto* key: {"rat", "bat", "goblin"})
			ASSERT_TRUE(session.execute("table.add_row", {{"path", path}, {"key", std::string{key}}}).has_value());
		const auto cell = session.execute("table.set_cell", {{"path", path},
															 {"key", std::string{"goblin"}},
															 {"column", std::string{"hp"}},
															 {"value", std::string{"7"}}});
		ASSERT_TRUE(cell.has_value()) << cell.error().message;
		EXPECT_TRUE(
				session.execute("table.duplicate_rows", {{"path", path}, {"keys", std::string{"rat"}}}).has_value());
		EXPECT_TRUE(session.execute("table.move_rows", {{"path", path}, {"keys", std::string{"goblin"}}}).has_value());
		EXPECT_TRUE(session.execute("table.remove_rows", {{"path", path}, {"keys", std::string{"bat"}}}).has_value());
	}
	const auto table = data::table::DataTable::loadFile(path);
	ASSERT_TRUE(table.has_value());
	ASSERT_EQ(table->rows.size(), 4u);
	EXPECT_EQ(table->rows[1].key, "rat");
	EXPECT_EQ(table->rows[2].key, "rat_2");
	EXPECT_EQ(table->rows[3].key, "goblin");
	std::filesystem::remove_all(root);
}

TEST_F(HeadlessSessionTest, AHudImageTakesTheTextureOfItsPath) {
	const auto root = std::filesystem::temp_directory_path() / "owl_session_hud_image";
	std::filesystem::remove_all(root);
	std::filesystem::create_directories(root / "scenes");
	std::filesystem::create_directories(root / "textures");
	std::ofstream{root / "owl_project.yml"} << "OwlProject:\n  name: Images\n";
	std::ofstream{root / "scenes" / "main.owl"} << "Scene: main\nEntities: []\n";
	std::filesystem::copy_file(owl::test::getRootPath() / "engine_assets" / "logo" / "logo_owl_low.png",
							   root / "textures" / "logo.png");
	const auto file = root / "status.owlhud";
	{
		HeadlessSession session;
		ASSERT_TRUE(session.loadScene(root / "scenes" / "main.owl").has_value());
		ASSERT_TRUE(session.execute("scene.new", {{"kind", std::string{"hud"}}}).has_value());
		for (const auto& path: {(root / "textures" / "logo.png").string(), std::string{"textures/logo.png"}}) {
			const auto image = session.execute("hud.add_widget", {{"kind", std::string{"image"}}, {"texture", path}});
			ASSERT_TRUE(image.has_value()) << image.error().message;
		}
		ASSERT_TRUE(session.execute("scene.save", {{"path", file.string()}}).has_value());
	}
	const auto text = platform::fileToString(file);
	size_t found = 0;
	for (auto at = text.find("textures/logo.png"); at != std::string::npos; at = text.find("textures/logo.png", at + 1))
		++found;
	EXPECT_EQ(found, 2u) << text;
	EXPECT_EQ(text.find(root.string()), std::string::npos) << text;
	std::filesystem::remove_all(root);
}

TEST_F(HeadlessSessionTest, PaintsTilemapsInTheirFiles) {
	const auto root = std::filesystem::temp_directory_path() / "owl_session_tilemaps";
	std::filesystem::remove_all(root);
	std::filesystem::create_directories(root / "scenes");
	std::ofstream{root / "owl_project.yml"} << "OwlProject:\n  name: Tilemaps\n";
	std::ofstream{root / "scenes" / "main.owl"} << "Scene: main\nEntities: []\n";
	const auto path = (root / "ground.owltilemap").string();
	{
		HeadlessSession session;
		ASSERT_TRUE(session.loadScene(root / "scenes" / "main.owl").has_value());
		const auto created =
				session.execute("tilemap.create", {{"path", path}, {"width", int64_t{4}}, {"height", int64_t{4}}});
		ASSERT_TRUE(created.has_value()) << created.error().message;
		const auto painted =
				session.execute("tilemap.set_cells", {{"path", path}, {"cells", std::string{"0 1 2 5;0 3 3 7"}}});
		ASSERT_TRUE(painted.has_value()) << painted.error().message;
		const auto raised =
				session.execute("tilemap.set_corner_heights", {{"path", path}, {"corners", std::string{"2 2 3"}}});
		ASSERT_TRUE(raised.has_value()) << raised.error().message;
		EXPECT_FALSE(session.execute("tilemap.set_cells",
									 {{"path", (root / "none.owltilemap").string()}, {"cells", std::string{"0 0 0 1"}}})
							 .has_value());
	}
	scene::TilemapAsset tilemap;
	ASSERT_TRUE(tilemap.loadFromFile(path));
	ASSERT_EQ(tilemap.layers.size(), 1u);
	EXPECT_EQ(tilemap.layers[0].getCell(1, 2).terrain, 5);
	EXPECT_EQ(tilemap.layers[0].getCell(3, 3).terrain, 7);
	EXPECT_EQ(tilemap.getCornerHeight(2, 2), 3);
	std::filesystem::remove_all(root);
}
