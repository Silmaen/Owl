/**
 * @file ExtensionCommands_test.cpp
 * @author Silmaen
 * @date 15/11/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "commands/ExtensionCommands.h"
#include "Project.h"
#include "UndoManager.h"
#include "commands/CommandRegistry.h"
#include "panel/ExtensionPanel.h"
#include "testHelper.h"

#include <app/Application.h>
#include <data/assets/pack/ExtensionManifest.h>
#include <data/assets/pack/ExtensionPack.h>
#include <data/assets/pack/ExtensionRegistry.h>
#include <gui/UiLayer.h>
#include <platform/FileUtils.h>
#include <renderer/Material.h>
#include <scene/Scene.h>
#include <script/visual/VisualScript.h>

#include <imgui.h>
#include <imgui_internal.h>

#include <gtest/gtest.h>

#include <algorithm>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <string>
#include <tuple>
#include <variant>
#include <vector>

using namespace owl;
using namespace owl::nest;
using namespace owl::nest::commands;
using data::assets::pack::ExtensionKind;
using data::assets::pack::ExtensionManifest;

namespace {

OWL_DIAG_PUSH
OWL_DIAG_DISABLE_CLANG("-Wweak-vtables")
class ExtensionCommandsTest : public ::testing::Test {
protected:
	void SetUp() override {
		core::Log::init(core::Log::Level::Off);
		m_app = mkShared<app::Application>(app::AppParams{.name = "extension commands",
														  .renderer = renderer::gpu::RenderAPI::Type::Null,
														  .hasGui = false,
														  .isDummy = true});
		m_root = std::filesystem::temp_directory_path() / "owl_extension_commands";
		std::filesystem::remove_all(m_root);
		std::filesystem::create_directories(m_root);
		m_app->addAssetDirectory({.title = "project", .assetsPath = m_root});
	}

	void TearDown() override {
		m_app->removeAssetDirectory(m_root);
		std::filesystem::remove_all(m_root);
		app::Application::invalidate();
		m_app.reset();
		core::Log::invalidate();
	}

	auto run(const std::string& iName, const CommandArgs& iArgs) -> expected<CommandResult, CommandFailure> {
		return m_registry.execute(
				iName, iArgs,
				CommandContext{.scene = m_scene, .undo = &m_undo, .playing = false, .projectDirectory = m_root});
	}

	[[nodiscard]] auto manifestOf(const std::string& iId) const -> ExtensionManifest {
		const auto folder = getExtensionsFolder(m_root) / iId;
		return data::assets::pack::ExtensionPack::readManifest(folder).value_or(ExtensionManifest{});
	}

	/// The application owning the asset directories.
	shared<app::Application> m_app;
	/// Temporary project.
	std::filesystem::path m_root;
	/// Registry under test.
	CommandRegistry m_registry;
	/// Scene whose history records the changes.
	shared<scene::Scene> m_scene = mkShared<scene::Scene>();
	/// Undo history of the scene.
	SceneUndoManager m_undo;
};
OWL_DIAG_POP

}// namespace

TEST_F(ExtensionCommandsTest, ProjectFolders) {
	EXPECT_EQ(getExtensionsFolder("/p"), std::filesystem::path("/p/extensions"));
	EXPECT_EQ(getExtensionExportFile("/p", "a.b"), std::filesystem::path("/p/exports/a.b.owlmod"));
}

TEST_F(ExtensionCommandsTest, CreateAndList) {
	const auto empty = run("extension.list", {});
	ASSERT_TRUE(empty.has_value());
	EXPECT_EQ(std::get<int64_t>(empty->data.at("count")), 0);
	ASSERT_TRUE(run("extension.create", {{"id", std::string{"demo.recolour"}},
										 {"name", std::string{"Recolour"}},
										 {"kind", std::string{"Script"}}}));
	EXPECT_EQ(manifestOf("demo.recolour").name, "Recolour");
	EXPECT_EQ(manifestOf("demo.recolour").kind, ExtensionKind::Script);
	ASSERT_TRUE(run("extension.create", {{"id", std::string{"other"}}}));
	const auto listed = run("extension.list", {});
	ASSERT_TRUE(listed.has_value());
	EXPECT_EQ(std::get<int64_t>(listed->data.at("count")), 2);
	EXPECT_EQ(std::get<std::string>(listed->data.at("ids")), "demo.recolour,other");
	EXPECT_EQ(run("extension.create", {{"id", std::string{"other"}}}).error().error, CommandError::NotApplicable);
	EXPECT_EQ(run("extension.create", {{"id", std::string{"Bad Id"}}}).error().error, CommandError::InvalidArgument);
	EXPECT_EQ(run("extension.create", {{"id", std::string{"v"}}, {"version", std::string{"x"}}}).error().error,
			  CommandError::InvalidArgument);
	const auto noProject = m_registry.execute("extension.list", {}, CommandContext{});
	EXPECT_EQ(noProject.error().error, CommandError::NotApplicable);
	EXPECT_EQ(m_registry.execute("extension.create", {{"id", std::string{"x"}}}, CommandContext{}).error().error,
			  CommandError::NotApplicable);
}

TEST_F(ExtensionCommandsTest, SetIsUndoable) {
	ASSERT_TRUE(run("extension.create", {{"id", std::string{"mod"}}}));
	ASSERT_TRUE(run("extension.create", {{"id", std::string{"base"}}}));
	const auto set = run("extension.set", {{"path", std::string{"mod"}},
										   {"version", std::string{"2.1"}},
										   {"load_order", int64_t{3}},
										   {"author", std::string{"Me"}},
										   {"description", std::string{"A mod."}},
										   {"dependencies", std::string{"base@1.0, extra"}}});
	ASSERT_TRUE(set.has_value());
	EXPECT_EQ(std::get<std::string>(set->data.at("dependencies")), "base@1.0.0, extra@0.0.0");
	auto manifest = manifestOf("mod");
	EXPECT_EQ(manifest.version.toString(), "2.1.0");
	EXPECT_EQ(manifest.loadOrder, 3);
	EXPECT_EQ(manifest.author, "Me");
	EXPECT_EQ(manifest.description, "A mod.");
	ASSERT_EQ(manifest.dependencies.size(), 2u);
	m_undo.undo(*m_scene);
	EXPECT_EQ(manifestOf("mod").version.toString(), "1.0.0");
	EXPECT_TRUE(manifestOf("mod").dependencies.empty());
	m_undo.redo(*m_scene);
	EXPECT_EQ(manifestOf("mod").loadOrder, 3);
	const auto absolute = (getExtensionsFolder(m_root) / "mod" / "extension.yml").string();
	ASSERT_TRUE(run("extension.set", {{"path", absolute}, {"name", std::string{"Named"}}}));
	EXPECT_EQ(manifestOf("mod").name, "Named");
	ASSERT_TRUE(run("extension.set", {{"path", std::string{"extensions/mod"}}, {"dependencies", std::string{}}}));
	EXPECT_TRUE(manifestOf("mod").dependencies.empty());
	EXPECT_EQ(run("extension.set", {{"path", std::string{"mod"}}, {"name", std::string{"Named"}}}).error().error,
			  CommandError::NotApplicable);
	EXPECT_EQ(run("extension.set", {{"path", std::string{"missing"}}}).error().error, CommandError::InvalidArgument);
	EXPECT_EQ(run("extension.set", {{"path", std::string{"mod"}}, {"version", std::string{"no"}}}).error().error,
			  CommandError::InvalidArgument);
	EXPECT_EQ(run("extension.set", {{"path", std::string{"mod"}}, {"dependencies", std::string{"a@x"}}}).error().error,
			  CommandError::InvalidArgument);
	EXPECT_EQ(run("extension.set", {{"path", std::string{"mod"}}, {"dependencies", std::string{"mod"}}}).error().error,
			  CommandError::InvalidArgument);
	{
		std::ofstream broken(getExtensionsFolder(m_root) / "base" / "extension.yml");
		broken << "OwlExtension: [";
	}
	EXPECT_EQ(run("extension.set", {{"path", std::string{"base"}}, {"name", std::string{"B"}}}).error().error,
			  CommandError::NotApplicable);
	const SetExtensionManifestCommand command{m_root / "none" / "extension.yml", "a", "b"};
	EXPECT_NE(command.description().find("none"), std::string::npos);
}

TEST_F(ExtensionCommandsTest, SetEditsRenderLayersAndPermissions) {
	ASSERT_TRUE(run("extension.create", {{"id", std::string{"mod"}}}));
	const auto set = run("extension.set",
						 {{"path", std::string{"mod"}},
						  {"render_layers", std::string{"[{type: RendererParticles, name: sparks, after: world, "
														"config: {Additive: true}}, {type: Renderer2D, name: back, "
														"before: world}]"}},
						  {"permissions", std::string{"userFiles, network"}}});
	ASSERT_TRUE(set.has_value()) << set.error().message;
	EXPECT_EQ(std::get<std::string>(set->data.at("permissions")), "network, userFiles");
	auto manifest = manifestOf("mod");
	ASSERT_EQ(manifest.renderLayers.size(), 2u);
	EXPECT_EQ(manifest.renderLayers[0].name, "sparks");
	EXPECT_EQ(manifest.renderLayers[0].anchor, "world");
	EXPECT_NE(manifest.renderLayers[0].config.find("Additive"), std::string::npos);
	EXPECT_EQ(manifest.renderLayers[1].placement, data::assets::pack::LayerPlacement::Before);
	EXPECT_TRUE(manifest.permissions.has(data::assets::pack::ExtensionPermission::UserFiles));
	m_undo.undo(*m_scene);
	EXPECT_TRUE(manifestOf("mod").renderLayers.empty());
	EXPECT_TRUE(manifestOf("mod").permissions.isEmpty());
	m_undo.redo(*m_scene);
	EXPECT_EQ(manifestOf("mod").renderLayers.size(), 2u);
	ASSERT_TRUE(run("extension.set",
					{{"path", std::string{"mod"}}, {"render_layers", std::string{}}, {"permissions", std::string{}}}));
	EXPECT_TRUE(manifestOf("mod").renderLayers.empty());
	EXPECT_TRUE(manifestOf("mod").permissions.isEmpty());
	EXPECT_EQ(run("extension.set", {{"path", std::string{"mod"}}, {"permissions", std::string{"teleport"}}})
					  .error()
					  .error,
			  CommandError::InvalidArgument);
	EXPECT_EQ(run("extension.set", {{"path", std::string{"mod"}}, {"render_layers", std::string{"{a: 1}"}}})
					  .error()
					  .error,
			  CommandError::InvalidArgument);
}

TEST_F(ExtensionCommandsTest, ExportWritesAnOwlmod) {
	ASSERT_TRUE(run("extension.create", {{"id", std::string{"mod"}}}));
	{
		std::filesystem::create_directories(getExtensionsFolder(m_root) / "mod" / "textures");
		std::ofstream texture(getExtensionsFolder(m_root) / "mod" / "textures" / "hero.png");
		texture << "pixels";
	}
	const auto exported = run("extension.export", {{"path", std::string{"mod"}}});
	ASSERT_TRUE(exported.has_value());
	EXPECT_EQ(std::get<int64_t>(exported->data.at("entries")), 1);
	const auto file = getExtensionExportFile(m_root, "mod");
	EXPECT_EQ(std::filesystem::path{std::get<std::string>(exported->data.at("path"))}, file);
	const auto pack = data::assets::pack::ExtensionPack::open(file);
	ASSERT_TRUE(pack.has_value());
	EXPECT_TRUE(pack->contains("textures/hero.png"));
	ASSERT_TRUE(run("extension.export", {{"path", std::string{"mod"}}, {"output", std::string{"out/m.owlmod"}}}));
	EXPECT_TRUE(std::filesystem::exists(m_root / "out" / "m.owlmod"));
	EXPECT_EQ(run("extension.export", {{"path", std::string{"none"}}}).error().error, CommandError::InvalidArgument);
	EXPECT_EQ(run("extension.export", {{"path", std::string{"mod"}}, {"output", std::string{"out"}}}).error().error,
			  CommandError::NotApplicable);
	const auto absolute = (getExtensionsFolder(m_root) / "mod").string();
	EXPECT_EQ(m_registry.execute("extension.export", {{"path", absolute}}, CommandContext{}).error().error,
			  CommandError::MissingArgument);
}

TEST_F(ExtensionCommandsTest, EnableKeepsTheDisabledListOfTheProject) {
	ASSERT_TRUE(run("extension.create", {{"id", std::string{"mod"}}}));
	ASSERT_TRUE(run("extension.create", {{"id", std::string{"other"}}}));
	EXPECT_EQ(run("extension.enable", {{"path", std::string{"mod"}}}).error().error, CommandError::NotApplicable);
	std::vector<std::string> disabled;
	int changes = 0;
	const CommandContext context{.scene = m_scene,
								 .undo = &m_undo,
								 .playing = false,
								 .projectDirectory = m_root,
								 .disabledExtensions = &disabled,
								 .onExtensionsChanged = [&changes]() -> void { ++changes; }};
	const auto disable =
			m_registry.execute("extension.enable", {{"path", std::string{"mod"}}, {"enabled", false}}, context);
	ASSERT_TRUE(disable.has_value());
	EXPECT_EQ(disabled, std::vector<std::string>{"mod"});
	EXPECT_EQ(changes, 1);
	EXPECT_EQ(m_registry.execute("extension.enable", {{"path", std::string{"mod"}}, {"enabled", false}}, context)
					  .error()
					  .error,
			  CommandError::NotApplicable);
	EXPECT_EQ(getEnabledExtensionSources(m_root, disabled),
			  std::vector<std::filesystem::path>{getExtensionsFolder(m_root) / "other"});
	EXPECT_TRUE(getEnabledExtensionSources({}, disabled).empty());
	const auto listed = m_registry.execute("extension.list", {}, context);
	ASSERT_TRUE(listed.has_value());
	EXPECT_EQ(std::get<std::string>(listed->data.at("enabled")), "other");
	ASSERT_TRUE(m_registry.execute("extension.create", {{"id", std::string{"third"}}}, context));
	EXPECT_EQ(changes, 2);
	ASSERT_TRUE(m_registry.execute("extension.enable", {{"path", std::string{"mod"}}}, context));
	EXPECT_TRUE(disabled.empty());
	EXPECT_EQ(m_registry.execute("extension.enable", {{"path", std::string{"none"}}}, context).error().error,
			  CommandError::InvalidArgument);

	panel::ExtensionPanel panel;
	panel.setCommandRegistry(&m_registry);
	panel.setProjectDirectory(m_root);
	panel.setContextProvider([&context]() -> CommandContext { return CommandContext{context}; });
	panel.setDisabledExtensions(&disabled);
	panel.refresh();
	ASSERT_TRUE(panel.select("other"));
	EXPECT_TRUE(panel.isEnabled("other"));
	ASSERT_TRUE(panel.run("extension.enable", {{"enabled", false}}));
	EXPECT_FALSE(panel.isEnabled("other"));
	ASSERT_TRUE(panel.run("extension.set", {{"name", std::string{"Other"}}}));
	EXPECT_EQ(changes, 5);
}

TEST_F(ExtensionCommandsTest, ProjectKeepsItsDisabledPacks) {
	ASSERT_TRUE(run("extension.create", {{"id", std::string{"mod"}}}));
	ASSERT_TRUE(run("extension.create", {{"id", std::string{"off"}}}));
	Project project;
	project.name = "Packs";
	project.firstScene = "scenes/a.owl";
	project.projectDirectory = m_root;
	project.disabledExtensions = {"off"};
	EXPECT_EQ(project.getEnabledExtensions(), std::vector<std::filesystem::path>{getExtensionsFolder(m_root) / "mod"});
	EXPECT_EQ(project.makeExportSettings(m_root / "out", m_root / "runner").extensionSources,
			  project.getEnabledExtensions());
	ASSERT_TRUE(project.saveToFile(m_root / "owl_project.yml"));
	Project loaded;
	ASSERT_TRUE(loaded.loadFromFile(m_root / "owl_project.yml"));
	EXPECT_EQ(loaded.disabledExtensions, std::vector<std::string>{"off"});
	EXPECT_TRUE(Project{}.getEnabledExtensions().empty());
}

TEST_F(ExtensionCommandsTest, PanelEditsThroughCommands) {
	panel::ExtensionPanel panel;
	EXPECT_FALSE(panel.isVisible());
	panel.toggle();
	EXPECT_TRUE(panel.isVisible());
	panel.setCommandRegistry(&m_registry);
	panel.setProjectDirectory(m_root);
	panel.refresh();
	EXPECT_TRUE(panel.getEntries().empty());
	EXPECT_EQ(panel.getSelected(), nullptr);
	ASSERT_TRUE(panel.run("extension.create", {{"id", std::string{"mod"}}}));
	ASSERT_EQ(panel.getEntries().size(), 1u);
	ASSERT_NE(panel.getSelected(), nullptr);
	EXPECT_EQ(panel.getSelected()->manifest.id, "mod");
	EXPECT_FALSE(panel.run("extension.set", {{"name", std::string{"No scene"}}}));
	panel.setScene(m_scene);
	panel.setUndoManager(&m_undo);
	ASSERT_TRUE(panel.run("extension.set", {{"name", std::string{"Named"}}}));
	EXPECT_EQ(panel.getSelected()->manifest.name, "Named");
	ASSERT_TRUE(panel.run("extension.export", {}));
	EXPECT_TRUE(std::filesystem::exists(getExtensionExportFile(m_root, "mod")));
	EXPECT_FALSE(panel.run("extension.set", {{"version", std::string{"bad"}}}));
	EXPECT_FALSE(panel.select("missing"));
	EXPECT_TRUE(panel.select("mod"));
	panel.setProjectDirectory({});
	panel.refresh();
	EXPECT_TRUE(panel.getEntries().empty());
	panel.toggle();
	EXPECT_FALSE(panel.isVisible());
}

TEST_F(ExtensionCommandsTest, ScriptGivesThePackItsEntryScript) {
	ASSERT_TRUE(run("extension.create", {{"id", std::string{"rules"}}}));
	const auto folder = getExtensionsFolder(m_root) / "rules";
	ASSERT_TRUE(run("extension.script", {{"path", folder.string()}}));
	const auto manifest = manifestOf("rules");
	EXPECT_EQ(manifest.kind, ExtensionKind::Script);
	EXPECT_EQ(manifest.script, "scripts/rules/main.lua");
	ASSERT_TRUE(std::filesystem::exists(folder / manifest.script));
	// The template declares no component yet, and every game event it defines is listed by the panel.
	panel::ExtensionPanel panel;
	panel.setCommandRegistry(&m_registry);
	panel.setProjectDirectory(m_root);
	panel.refresh();
	ASSERT_TRUE(panel.select("rules"));
	const auto& entry = *panel.getSelected();
	EXPECT_TRUE(entry.components.empty());
	EXPECT_TRUE(std::ranges::contains(entry.functions, std::string{"on_scene_load"}, &script::ScriptFunction::name));
	std::ofstream{folder / manifest.script, std::ios::app}
			<< "components = { [\"rules.Health\"] = { { name = \"hp\", type = \"int\", default = 3 } } }\n";
	ASSERT_TRUE(run("extension.script", {{"path", folder.string()}}));
	panel.refresh();
	ASSERT_EQ(panel.getSelected()->components.size(), 1u);
	EXPECT_EQ(panel.getSelected()->components[0].key, "rules.Health");
	ASSERT_TRUE(run("extension.set", {{"path", folder.string()}, {"script", std::string{"scripts/other.lua"}}}));
	EXPECT_EQ(manifestOf("rules").script, "scripts/other.lua");
	EXPECT_EQ(run("extension.script", {{"path", std::string{"nowhere"}}}).error().error, CommandError::InvalidArgument);
}

TEST_F(ExtensionCommandsTest, EngineDemoPluginsShareNodesAndTemplates) {
	const auto folder = owl::test::getRootPath() / "engine_demo" / "extensions";
	ASSERT_GE(m_app->setExtensionSources(data::assets::pack::ExtensionRegistry::listSources(folder)), 3u);
	const auto& extensions = m_app->getExtensions();
	const auto modules = extensions.findEntries(".lua");
	const auto module = std::ranges::find(modules, std::string{"scripts/lib/demo_nodes.lua"},
										  &data::assets::pack::ExtensionEntry::path);
	ASSERT_NE(module, modules.end());
	const auto source = extensions.readEntry(module->path);
	ASSERT_TRUE(source.has_value());
	EXPECT_EQ(script::visual::parseLuaFunctions(std::string{source->begin(), source->end()}).size(), 2u);
	const auto materials = extensions.findEntries(".owlmat");
	ASSERT_EQ(materials.size(), 1u);
	const auto library = extensions.readEntry(materials.front().path);
	ASSERT_TRUE(library.has_value());
	const auto asset = renderer::MaterialAsset::fromYaml(std::string{library->begin(), library->end()});
	ASSERT_TRUE(asset.has_value() && asset->graph.has_value());
	EXPECT_NE(asset->graph->findCustomNode("pulse"), nullptr);
	const auto prefabs = extensions.findEntries(".owlprefab");
	ASSERT_FALSE(prefabs.empty());
	EXPECT_TRUE(std::ranges::any_of(prefabs, [](const auto& iEntry) -> bool { return iEntry.id == "demo.nodes"; }));
	std::ignore = m_app->setExtensionSources({});
}

namespace {

// ImGui recovers from a PushID without PopID (and the other unbalanced calls) and reports it through this callback.
void countImGuiError([[maybe_unused]] ImGuiContext* iContext, void* iUserData, [[maybe_unused]] const char* iMessage) {
	++*static_cast<int*>(iUserData);
}

}// namespace

TEST_F(ExtensionCommandsTest, PanelReportsNoImGuiErrorWhenItDrawsAPack) {
	gui::UiLayer layer;
	layer.disableApp();
	layer.onAttach();
	ImGui::GetIO().IniFilename = nullptr;
	ImGui::GetIO().ConfigErrorRecoveryEnableAssert = false;
	ImGui::GetIO().ConfigErrorRecoveryEnableTooltip = false;
	int errors = 0;
	ImGui::GetCurrentContext()->ErrorCallback = countImGuiError;
	ImGui::GetCurrentContext()->ErrorCallbackUserData = &errors;

	panel::ExtensionPanel panel;
	panel.toggle();
	panel.setCommandRegistry(&m_registry);
	panel.setProjectDirectory(m_root);
	panel.refresh();
	ASSERT_TRUE(panel.run("extension.create", {{"id", std::string{"mod"}}, {"kind", std::string{"Script"}}}));
	ASSERT_NE(panel.getSelected(), nullptr);
	for (int frame = 0; frame < 3; ++frame) {
		layer.begin();
		panel.onImGuiRender();
		layer.end();
		EXPECT_EQ(errors, 0) << "frame " << frame;
	}
	layer.onDetach();
}

TEST_F(ExtensionCommandsTest, SetEditsPatchesConflictsAndVersionRanges) {
	ASSERT_TRUE(run("extension.create", {{"id", std::string{"mod"}}}));
	const auto set = run("extension.set", {{"path", std::string{"mod"}},
										   {"dependencies", std::string{"base@1.0..2.5"}},
										   {"conflicts", std::string{"rival, other"}},
										   {"patches", std::string{"data/t.owltable|arrow|cost|multiply|1.5\n"
																   "data/t.owltable|arrow|label|set|\"Bow\"\n"
																   "data/t.owltable|cannon||remove|"}}});
	ASSERT_TRUE(set.has_value());
	EXPECT_EQ(std::get<std::string>(set->data.at("dependencies")), "base@1.0.0..2.5.0");
	const auto manifest = manifestOf("mod");
	ASSERT_EQ(manifest.dependencies.size(), 1u);
	EXPECT_EQ(manifest.dependencies.front().maxVersion->toString(), "2.5.0");
	EXPECT_EQ(manifest.conflicts, (std::vector<std::string>{"rival", "other"}));
	ASSERT_EQ(manifest.patches.size(), 3u);
	EXPECT_EQ(manifest.patches[1].patch.operation, owl::data::table::PatchOperation::Set);
	EXPECT_EQ(std::get<std::string>(manifest.patches[1].patch.value), "Bow");
	EXPECT_EQ(manifest.patches[2].patch.operation, owl::data::table::PatchOperation::Remove);
	m_undo.undo(*m_scene);
	EXPECT_TRUE(manifestOf("mod").patches.empty());
	EXPECT_EQ(run("extension.set", {{"path", std::string{"mod"}}, {"patches", std::string{"only|three|parts"}}})
					  .error()
					  .error,
			  CommandError::InvalidArgument);
	EXPECT_EQ(run("extension.set", {{"path", std::string{"mod"}}, {"conflicts", std::string{"mod"}}}).error().error,
			  CommandError::InvalidArgument);
}
