/**
 * @file McpHeadless_test.cpp
 * @author Silmaen
 * @date 24/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "testHelper.h"

#include "mcp/McpHeadless.h"

#include <app/Application.h>
#include <core/Timestep.h>
#include <scene/Scene.h>
#include <scene/SceneSerializer.h>

#include <filesystem>
#include <fstream>
#include <string>

using namespace owl;
using namespace owl::nest::mcp;

namespace {

OWL_DIAG_PUSH
OWL_DIAG_DISABLE_CLANG("-Wweak-vtables")
class McpHeadlessTest : public ::testing::Test {
protected:
	void SetUp() override {
		core::Log::init(core::Log::Level::Off);
		m_app = mkShared<app::Application>(app::AppParams{.args = nullptr,
														  .frameLogFrequency = 0,
														  .name = "mcpHeadlessTest",
														  .assetsPattern = "",
														  .icon = "",
														  .width = 0,
														  .height = 0,
														  .argCount = 0,
														  .renderer = renderer::gpu::RenderAPI::Type::Null,
														  .hasGui = false,
														  .useDebugging = false,
														  .isDummy = true});
		std::filesystem::remove_all(m_project);
		std::filesystem::create_directories(m_project / "scenes");
		const scene::SceneSerializer serializer{mkShared<scene::Scene>()};
		ASSERT_TRUE(serializer.serialize(m_project / "scenes" / "main.owl"));
	}

	void TearDown() override {
		std::filesystem::remove_all(m_project);
		app::Application::invalidate();
		m_app.reset();
		core::Log::invalidate();
	}

	void writeProject(const std::string& iFirstScene) const {
		std::ofstream file{m_project / "owl_project.yml"};
		file << "OwlProject:\n  name: Headless\n";
		if (!iFirstScene.empty())
			file << "  firstScene: " << iFirstScene << "\n";
	}

	[[nodiscard]] auto options() const -> McpHeadlessOptions {
		return {.project = m_project, .scene = {}, .port = 0, .tokenFile = m_project / "token"};
	}

	/// Dummy application on the Null renderer.
	shared<app::Application> m_app;
	/// Project served.
	std::filesystem::path m_project = std::filesystem::temp_directory_path() / "owl_mcp_headless_test";
};
OWL_DIAG_POP

}// namespace

TEST_F(McpHeadlessTest, ServesTheFirstSceneOfTheProject) {
	writeProject("scenes/main.owl");
	EXPECT_EQ(findStartScene(m_project), m_project / "scenes" / "main.owl");
	McpHeadlessLayer layer{options()};
	layer.onAttach();
	EXPECT_TRUE(layer.getError().empty()) << layer.getError();
	EXPECT_TRUE(layer.getServer().isRunning());
	EXPECT_TRUE(exists(m_project / "token"));
	EXPECT_EQ(layer.getSession().getSessionScenePath().filename(), "main.owl");
	layer.onUpdate(core::Timestep{});
	layer.onDetach();
	EXPECT_FALSE(layer.getServer().isRunning());
}

TEST_F(McpHeadlessTest, TakesTheSceneGivenAndRefusesAProjectWithout) {
	writeProject("");
	EXPECT_TRUE(findStartScene(m_project).empty());
	{
		McpHeadlessLayer layer{options()};
		layer.onAttach();
		EXPECT_FALSE(layer.getError().empty());
		EXPECT_FALSE(layer.getServer().isRunning());
	}
	auto given = options();
	given.scene = "scenes/main.owl";
	McpHeadlessLayer layer{given};
	layer.onAttach();
	EXPECT_TRUE(layer.getError().empty()) << layer.getError();
	EXPECT_TRUE(layer.getServer().isRunning());
	layer.onDetach();
}
