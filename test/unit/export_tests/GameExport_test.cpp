/**
 * @file GameExport_test.cpp
 * @author Silmaen
 * @date 05/10/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "testHelper.h"

#include <renderer/Renderer.h>

#include <app/Application.h>
#include <app/EngineContext.h>
#include <core/YamlEmitter.h>
#include <data/assets/AssetMeta.h>
#include <data/assets/AssetRegistry.h>
#include <data/assets/AssetSearchPaths.h>
#include <data/assets/pack/AssetScanner.h>
#include <data/assets/pack/ExtensionPack.h>
#include <data/assets/pack/GameExporter.h>
#include <data/assets/pack/PackReader.h>
#include <renderer/Material.h>
#include <renderer/MaterialGraph.h>
#include <renderer/TextureDecoder.h>
#include <renderer/gpu/Texture.h>
#include <renderer/utils/shaderFileUtils.h>
#include <scene/component/Planet.h>

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <format>
#include <fstream>
#include <regex>
#include <span>
#include <sstream>
#include <string>
#include <string_view>
#include <tuple>
#include <system_error>
#include <utility>
#include <vector>

#ifdef OWL_PLATFORM_LINUX
#include <sys/wait.h>
#endif

using namespace owl;
using namespace owl::data::assets::pack;

namespace {

// Runner file name the exporter looks for on this platform.
#ifdef OWL_PLATFORM_WINDOWS
constexpr auto g_runnerFile = "OwlGameRunner.exe";
#else
constexpr auto g_runnerFile = "OwlGameRunner";
#endif

void writeFile(const std::filesystem::path& iPath, const std::string& iContent) {
	std::filesystem::create_directories(iPath.parent_path());
	std::ofstream out(iPath, std::ios::binary);
	out << iContent;
}

auto readFile(const std::filesystem::path& iPath) -> std::string {
	const std::ifstream in(iPath, std::ios::binary);
	std::stringstream buffer;
	buffer << in.rdbuf();
	return buffer.str();
}

auto makeTempDir(const std::string& iName) -> std::filesystem::path {
	const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
	auto dir = std::filesystem::temp_directory_path() / std::format("owl_export_{}_{}", iName, stamp);
	std::filesystem::remove_all(dir);
	std::filesystem::create_directories(dir);
	return dir;
}

auto readPackEntry(const std::filesystem::path& iPack, const std::string& iEntry) -> std::string {
	PackReader reader;
	if (!reader.open(iPack))
		return {};
	const auto data = reader.readEntry(iEntry);
	return data ? std::string(data->begin(), data->end()) : std::string{};
}

#ifdef OWL_PLATFORM_LINUX
// Every warning, error or critical line of a log, one per line.
auto logProblems(const std::string& iLog) -> std::string {
	std::string problems;
	static const std::regex g_problem(R"(\[(warning|error|critical)\][^\n]*)");
	for (auto it = std::sregex_iterator(iLog.begin(), iLog.end(), g_problem); it != std::sregex_iterator(); ++it)
		problems += it->str() + "\n";
	return problems;
}

// Vulkan on lavapipe (CPU capped as in the image tests) and OpenAL Soft on its null device: no GPU, no sound card.
constexpr auto g_lavapipeEnvironment = "GALLIUM_OVERRIDE_CPU_CAPS=sse4.1 MESA_SHADER_CACHE_DISABLE=true "
									   "VK_ICD_FILENAMES=/usr/share/vulkan/icd.d/lvp_icd.json ALSOFT_DRIVERS=null";

auto canRunOnLavapipe() -> bool {
	if (OWL_RENDER_TESTS == 0)
		return false;
	// Under qemu-user (the cross-compiled tests) the software rasteriser is emulated too: the Engine Demo alone would
	// take more than an hour.
	if (const auto* emulated = std::getenv("QEMU_LD_PREFIX"); emulated != nullptr && *emulated != '\0')
		return false;
	const auto* display = std::getenv("DISPLAY");
	return display != nullptr && *display != '\0' &&
		   exists(std::filesystem::path{"/usr/share/vulkan/icd.d/lvp_icd.json"});
}

auto runCommand(const std::string& iCommand) -> int {
	// NOLINTNEXTLINE(bugprone-command-processor) Launching the game is the test.
	const int status = std::system(iCommand.c_str());
	return WIFEXITED(status) ? WEXITSTATUS(status) : -1;
}
#endif

OWL_DIAG_PUSH
OWL_DIAG_DISABLE_CLANG("-Wweak-vtables")
class GameExporterFixture : public testing::Test {
protected:
	static void SetUpTestSuite() {
		core::Log::init(core::Log::Level::Off);
		s_app = mkShared<app::Application>(app::AppParams{.args = nullptr,
														  .frameLogFrequency = 0,
														  .name = "gameExporter",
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

	static void TearDownTestSuite() {
		app::Application::invalidate();
		s_app.reset();
		core::Log::invalidate();
	}

	void SetUp() override {
		m_root = makeTempDir(testing::UnitTest::GetInstance()->current_test_info()->name());
		m_project = m_root / "project";
		m_runner = m_root / "runner";
		writeFile(m_project / "textures" / "a.png", "PNG-A");
		writeFile(m_project / "textures" / "b.png", "PNG-B");
		writeFile(m_project / "logo" / "icon.png", "ICON");
		writeFile(m_project / "game_settings.yml", "GameSettings: []\n");
		writeFile(m_project / "input_actions.yml", "actions:\n  - {name: fire, bindings: [{key: F}]}\n");
		writeFile(m_project / "input" / "gamecontrollerdb.txt", "# mappings\n");
		writeFile(m_project / "tilesets" / "blocks.owltileset", "Tileset: blocks\ntexture: nam:textures/b.png\n");
		writeFile(m_project / "scenes" / "level.owl", std::format("Scene: level\nEntities:\n"
																  "  - Entity: 1\n"
																  "    SpriteRenderer:\n"
																  "      texture: pat:{}\n"
																  "  - Entity: 2\n"
																  "    VoxelWorld:\n"
																  "      Tileset: tilesets/blocks.owltileset\n",
																  (m_project / "textures" / "a.png").string()));
		writeFile(m_runner / g_runnerFile, "RUNNER");
		writeFile(m_runner / "libfake.so", "NEW-LIB");
		// The shader compiler of Owl Nest, next to the runner in its folder.
		writeFile(m_runner / "libslang-compiler.so.0.2026.22", "SLANG");
		writeFile(m_runner / "slang.dll", "SLANG");
		app::Application::get().addAssetDirectory({"Project: test", m_project});
		// The engine shaders baked by the build, as Owl Nest finds them in its working directory.
#ifdef OWL_BAKED_ASSETS_DIR
		if (const std::filesystem::path baked{OWL_BAKED_ASSETS_DIR}; exists(baked / "shaders")) {
			m_bakedAssets = baked;
			app::Application::get().addAssetDirectory({"Baked shaders", m_bakedAssets});
		}
#endif
	}

	void TearDown() override {
		if (!m_bakedAssets.empty())
			app::Application::get().removeAssetDirectory(m_bakedAssets);
		app::Application::get().removeAssetDirectory(m_project);
		std::filesystem::remove_all(m_root);
	}

	[[nodiscard]] auto makeSettings() const -> ExportSettings {
		return {.gameName = "My Game: Deluxe",
				.firstScene = "scenes/level",
				.version = "1.2",
				.author = "Tester",
				.description = "A # tricky: description",
				.icon = "logo/icon.png",
				.defaultHud = {},
				.defaultHudTheme = {},
				.modScreen = {},
				.gamepadMappings = "input/gamecontrollerdb.txt",
				.projectDirectory = m_project,
				.outputDirectory = m_root / "out",
				.runnerDirectory = m_runner,
				.windowSize = {800, 600},
				.fullscreen = false,
				.resizable = true,
				.rendererStackYaml = {},
				.networkRulesYaml = {},
				.imGui = false,
				.packFlags = PackFlags::Default,
				.cookCacheDirectory = {}};
	}

	std::filesystem::path m_root;
	std::filesystem::path m_project;
	std::filesystem::path m_runner;
	std::filesystem::path m_bakedAssets;
	inline static shared<app::Application> s_app;
};
OWL_DIAG_POP

}// namespace

TEST(GameExporter, SanitizeFilename) {
	EXPECT_EQ(GameExporter::sanitizeFilename("My Game: Deluxe"), "My_Game__Deluxe");
	EXPECT_EQ(GameExporter::sanitizeFilename("a/b\\c*d?e\"f<g>h|i"), "a_b_c_d_e_f_g_h_i");
	EXPECT_EQ(GameExporter::sanitizeFilename("Plain"), "Plain");
}

TEST(GameExporter, ErrorMessages) {
	for (const auto error: {ExportError::NoAssets, ExportError::OutputDirectory, ExportError::PackWrite,
							ExportError::RunnerNotFound, ExportError::RunnerCopy, ExportError::Cancelled,
							ExportError::CookFailed, ExportError::ExtensionWrite, ExportError::FileRead})
		EXPECT_FALSE(GameExporter::getErrorMessage(error).empty());
}

TEST_F(GameExporterFixture, RelocateAbsolutePaths) {
	const std::vector<AssetReference> assets{{.packPath = "textures/a.png",
											  .diskPath = m_project / "textures" / "a.png",
											  .assetType = AssetType::Texture}};
	const auto text =
			std::format("a: pat:{}\nb: \"pat:{}\"\nc: pat:/no/such/file.png\nd: nam:keep.png\n",
						(m_project / "textures" / "a.png").string(), (m_project / "textures" / "a.png").string());
	EXPECT_EQ(GameExporter::relocateAbsolutePaths(text, assets),
			  "a: nam:textures/a.png\nb: \"nam:textures/a.png\"\nc: pat:/no/such/file.png\nd: nam:keep.png\n");
}

TEST_F(GameExporterFixture, TextureInsideAssetDirectorySerializesByName) {
	const auto texture =
			renderer::gpu::Texture2D::create(s_app->getRenderer().getDevice(), m_project / "textures" / "a.png");
	ASSERT_NE(texture, nullptr);
	EXPECT_EQ(texture->getSerializeString(), "nam:textures/a.png");
	const auto outside = m_root / "outside.png";
	writeFile(outside, "PNG");
	const auto other = renderer::gpu::Texture2D::create(s_app->getRenderer().getDevice(), outside);
	ASSERT_NE(other, nullptr);
	EXPECT_EQ(other->getSerializeString(), "pat:" + outside.string());
}

TEST_F(GameExporterFixture, ValidateReportsMissingPieces) {
	auto settings = makeSettings();
	std::vector<AssetReference> assets;
	EXPECT_TRUE(GameExporter::validate(settings, assets).empty());
	EXPECT_FALSE(assets.empty());
	settings.icon = "logo/missing.png";
	settings.runnerDirectory = m_root / "nowhere";
	EXPECT_EQ(GameExporter::validate(settings, assets).size(), 2u);
	settings.gamepadMappings = "input/missing.txt";
	EXPECT_EQ(GameExporter::validate(settings, assets).size(), 3u);
	settings.firstScene = "scenes/missing";
	EXPECT_GE(GameExporter::validate(settings, assets).size(), 4u);
	EXPECT_TRUE(assets.empty());
}

TEST(AssetScanner, GlobsMatchWithinAndAcrossFolders) {
	EXPECT_TRUE(AssetScanner::matchesGlob("scenes/*.owl", "scenes/level.owl"));
	EXPECT_FALSE(AssetScanner::matchesGlob("scenes/*.owl", "scenes/sub/level.owl"));
	EXPECT_TRUE(AssetScanner::matchesGlob("scenes/**/*.owl", "scenes/level.owl"));
	EXPECT_TRUE(AssetScanner::matchesGlob("scenes/**/*.owl", "scenes/a/b/level.owl"));
	EXPECT_TRUE(AssetScanner::matchesGlob("prefabs/**", "prefabs/rockets/a.owlprefab"));
	EXPECT_TRUE(AssetScanner::matchesGlob("level?.owl", "level1.owl"));
	EXPECT_FALSE(AssetScanner::matchesGlob("level?.owl", "level12.owl"));
	EXPECT_FALSE(AssetScanner::matchesGlob("*.owl", "level.owlprefab"));
}

TEST_F(GameExporterFixture, ExtraAssetsPackTheFilesTheyMatchWithTheirReferences) {
	writeFile(m_project / "textures" / "c.png", "PNG-C");
	writeFile(m_project / "levels" / "built_1.owl",
			  "Scene: built\nEntities:\n  - Entity: 3\n    SpriteRenderer:\n      texture: nam:textures/c.png\n");
	auto settings = makeSettings();
	std::vector<AssetReference> plain;
	std::ignore = GameExporter::validate(settings, plain);
	const auto packs = [](const std::vector<AssetReference>& iAssets, const std::string& iPath) -> bool {
		return std::ranges::any_of(iAssets, [&](const AssetReference& iRef) -> bool { return iRef.packPath == iPath; });
	};
	EXPECT_FALSE(packs(plain, "levels/built_1.owl"));
	settings.extraAssets = {"levels/built_*.owl", "missing/**"};
	std::vector<AssetReference> extra;
	const auto warnings = GameExporter::validate(settings, extra);
	EXPECT_TRUE(packs(extra, "levels/built_1.owl"));
	EXPECT_TRUE(packs(extra, "textures/c.png"));
	EXPECT_TRUE(std::ranges::any_of(
			warnings, [](const std::string& iWarning) -> bool { return iWarning.contains("missing/**"); }));
}

TEST_F(GameExporterFixture, ExportCooksTexturesAndPacksTheIndex) {
	const std::vector<uint8_t> pixels(16 * 16 * 4, 0x80);
	const auto png = renderer::encodeImagePng({16, 16}, pixels);
	{
		std::ofstream file(m_project / "textures" / "a.png", std::ios::binary);
		file.write(reinterpret_cast<const char*>(png.data()), static_cast<std::streamsize>(png.size()));
	}
	auto& app = app::Application::get();
	app.removeAssetDirectory(m_project);
	app.addAssetDirectory({"Project: test", m_project}, true);
	auto& registry = app.getAssetRegistry();
	const auto guid = registry.findGuid("textures/a.png");
	ASSERT_TRUE(guid);
	auto meta = registry.find(*guid)->meta;
	meta.texture.compression = data::assets::TextureCompression::Uastc;
	ASSERT_TRUE(registry.setMeta(meta));

	auto settings = makeSettings();
	settings.cookCacheDirectory = m_root / "cook";
	const auto first = GameExporter::exportGame(settings, {});
	ASSERT_TRUE(first.has_value());
	EXPECT_GE(first->cookedAssets, 1u);
	const auto cooked = readPackEntry(first->packFile, "textures/a.png");
	EXPECT_TRUE(renderer::isKtx2(std::span{reinterpret_cast<const uint8_t*>(cooked.data()), cooked.size()}));
	EXPECT_EQ(readPackEntry(first->packFile, "textures/b.png"), "PNG-B");
	const auto index = readPackEntry(first->packFile, std::string{g_assetIndexEntry});
	EXPECT_NE(index.find(data::assets::formatGuid(*guid)), std::string::npos);
	EXPECT_FALSE(exists(m_project / ".owl"));

	const auto second = GameExporter::exportGame(settings, {});
	ASSERT_TRUE(second.has_value());
	EXPECT_EQ(second->cookedAssets, 0u);
	EXPECT_EQ(second->cacheHits, first->cookedAssets + first->cacheHits);
}

TEST_F(GameExporterFixture, ExportBakesTheHeightMapsOfThePlanets) {
	const std::string graph = "FormatVersion: 1\nPcgGraph:\n  nodes:\n"
							  "    - {id: 1, type: source.gradient, position: [0, 0], values: {direction: radial}}\n"
							  "    - {id: 2, type: output.height, position: [200, 0]}\n"
							  "  links:\n    - {from: 1, fromPin: Field, to: 2, toPin: Height}\n";
	writeFile(m_project / "pcg" / "heights.owlpcg", graph);
	writeFile(m_project / "scenes" / "level.owl",
			  "Scene: level\nEntities:\n"
			  "  - Entity: 1\n"
			  "    Planet: {graph: pcg/heights.owlpcg, seed: 4, heightResolution: 32}\n"
			  "  - Entity: 2\n"
			  "    Planet: {graph: '', seed: 4}\n");
	auto settings = makeSettings();
	settings.cookCacheDirectory = m_root / "cook";
	const auto key = scene::component::getPlanetHeightsKey(graph, 32, 4);
	const auto entry = scene::component::getBakedPlanetHeightsPath(key);
	const auto first = GameExporter::exportGame(settings, {});
	ASSERT_TRUE(first.has_value());
	const auto packed = readPackEntry(first->packFile, entry);
	const auto decoded = scene::component::decodePlanetHeights(
			std::span{reinterpret_cast<const uint8_t*>(packed.data()), packed.size()}, key);
	ASSERT_TRUE(decoded.has_value());
	EXPECT_EQ(*decoded, scene::component::evaluatePlanetHeights(graph, "heights", 32, 4));
	EXPECT_EQ(readPackEntry(first->packFile, "pcg/heights.owlpcg"), graph);
	EXPECT_TRUE(exists(m_root / "cook" / "planet_heights" / (key + ".owlheights")));

	// An edited graph bakes its own map; the map of the old graph leaves the pack.
	const std::string edited = graph + "# edited\n";
	writeFile(m_project / "pcg" / "heights.owlpcg", edited);
	const auto second = GameExporter::exportGame(settings, {});
	ASSERT_TRUE(second.has_value());
	EXPECT_TRUE(readPackEntry(second->packFile, entry).empty());
	EXPECT_FALSE(readPackEntry(second->packFile, scene::component::getBakedPlanetHeightsPath(
														 scene::component::getPlanetHeightsKey(edited, 32, 4)))
						 .empty());
}

TEST_F(GameExporterFixture, ExportShipsTheGameExecutableInPlaceOfTheRunner) {
	auto settings = makeSettings();
	settings.target = getHostExportTarget();
	settings.gameExecutable = m_root / "game" / "my_game";
	writeFile(settings.gameExecutable, "OWN-GAME");
	writeFile(m_root / "game" / "libgame.so", "GAME-LIB");
	writeFile(m_root / "game" / "libgame.dll", "GAME-DLL");
	const auto result = GameExporter::exportGame(settings, {});
	ASSERT_TRUE(result.has_value());
	EXPECT_EQ(readFile(result->executable), "OWN-GAME");
	EXPECT_EQ(readFile(result->gameDirectory /
					   (settings.target == ExportTarget::WindowsX64 ? "libgame.dll" : "libgame.so")),
			  settings.target == ExportTarget::WindowsX64 ? "GAME-DLL" : "GAME-LIB");
	EXPECT_FALSE(exists(result->gameDirectory / "libfake.so"));
	EXPECT_TRUE(exists(result->gameDirectory / "runner.yml"));
}

TEST_F(GameExporterFixture, ExportWithoutTheGameExecutableFailsAndWarns) {
	auto settings = makeSettings();
	settings.target = getHostExportTarget();
	settings.gameExecutable = m_root / "game" / "missing";
	std::vector<AssetReference> assets;
	const auto warnings = GameExporter::validate(settings, assets);
	EXPECT_TRUE(std::ranges::any_of(
			warnings, [](const std::string& iWarning) -> bool { return iWarning.starts_with("Game executable"); }));
	const auto result = GameExporter::exportGame(settings, assets);
	ASSERT_FALSE(result.has_value());
	EXPECT_EQ(result.error(), ExportError::RunnerNotFound);
}

TEST_F(GameExporterFixture, ExportWritesAPlayableFolder) {
	const auto settings = makeSettings();
	const auto gameDir = settings.outputDirectory / "My_Game__Deluxe";
	writeFile(gameDir / "libfake.so", "STALE-LIB");
	const auto result = GameExporter::exportGame(settings, {});
	ASSERT_TRUE(result.has_value());
	EXPECT_EQ(result->gameDirectory, gameDir);
	EXPECT_EQ(result->packFile, gameDir / "My_Game__Deluxe.owlpack");
	EXPECT_GT(result->packBytes, 0u);
	EXPECT_EQ(readFile(gameDir / "libfake.so"), "NEW-LIB");
	// The game reads baked shaders only: Slang stays with Owl Nest.
	EXPECT_FALSE(exists(gameDir / "libslang-compiler.so.0.2026.22"));
	EXPECT_FALSE(exists(gameDir / "slang.dll"));
	EXPECT_EQ(readFile(gameDir / "logo" / "icon.png"), "ICON");
	EXPECT_EQ(readFile(result->executable), "RUNNER");
#ifdef OWL_PLATFORM_LINUX
	EXPECT_TRUE(exists(gameDir / "launch.sh"));
	EXPECT_NE(std::filesystem::status(result->executable).permissions() & std::filesystem::perms::owner_exec,
			  std::filesystem::perms::none);
#endif

	const auto configDocument = core::YamlDocument::fromFile(gameDir / "runner.yml");
	const auto config = configDocument->getRoot()["RunnerConfig"];
	ASSERT_TRUE(config);
	EXPECT_EQ(config["GameName"].as<std::string>(), "My Game: Deluxe");
	EXPECT_EQ(config["FirstScene"].as<std::string>(), "scenes/level.owl");
	EXPECT_EQ(config["PackFile"].as<std::string>(), "My_Game__Deluxe.owlpack");
	EXPECT_EQ(config["Icon"].as<std::string>(), "logo/icon.png");
	EXPECT_EQ(config["GamepadMappings"].as<std::string>(), "input/gamecontrollerdb.txt");
	EXPECT_EQ(config["WindowWidth"].as<uint32_t>(), 800u);
	EXPECT_FLOAT_EQ(config["TickRate"].as<float>(), settings.tickRate);
	EXPECT_EQ(config["MaxTicksPerFrame"].as<uint32_t>(), settings.maxTicksPerFrame);
	const auto infoDocument = core::YamlDocument::fromFile(gameDir / "game_info.yml");
	const auto info = infoDocument->getRoot()["GameInfo"];
	ASSERT_TRUE(info);
	EXPECT_EQ(info["Description"].as<std::string>(), "A # tricky: description");

	PackReader reader;
	ASSERT_TRUE(reader.open(result->packFile));
	for (const auto* entry: {"scenes/level.owl", "textures/a.png", "textures/b.png", "tilesets/blocks.owltileset",
							 "game_settings.yml", "input_actions.yml", "input/gamecontrollerdb.txt"})
		EXPECT_TRUE(reader.contains(entry)) << entry;
	reader.close();
	const auto scene = readPackEntry(result->packFile, "scenes/level.owl");
	EXPECT_NE(scene.find("nam:textures/a.png"), std::string::npos);
	EXPECT_EQ(scene.find("pat:"), std::string::npos);
}

TEST_F(GameExporterFixture, ExportEmbedsTheExtensionPacksAsMods) {
	auto settings = makeSettings();
	const auto gameDir = settings.outputDirectory / "My_Game__Deluxe";
	writeFile(m_project / "extensions" / "recolour" / "extension.yml", "OwlExtension:\n  id: recolour\n");
	writeFile(m_project / "extensions" / "recolour" / "textures" / "a.png", "PNG-MOD");
	writeFile(m_project / "extensions" / "recolour" / "extension.yml",
			  "OwlExtension:\n  id: recolour\n  kind: Script\n  editorScript: editor/recolour/main.lua\n");
	writeFile(m_project / "extensions" / "recolour" / "editor" / "recolour" / "main.lua", "-- editor only");
	writeFile(m_project / "extensions" / "recolour" / "scripts" / "rule.lua", "-- game rule");
	writeFile(m_root / "extra" / "extension.yml",
			  "OwlExtension:\n  id: extra\n  kind: Script\n  editorScript: tools/panel.lua\n");
	writeFile(m_root / "extra" / "tools" / "panel.lua", "-- editor only");
	writeFile(m_root / "extra" / "scripts" / "extra.lua", "-- game rule");
	ASSERT_TRUE(writeExtensionPack(m_root / "extra", m_root / "extra.owlmod").has_value());
	writeFile(gameDir / "mods" / "stale.owlmod", "STALE");
	settings.extensionSources = {m_project / "extensions" / "recolour", m_root / "extra.owlmod"};
	const auto result = GameExporter::exportGame(settings, {});
	ASSERT_TRUE(result.has_value());
	EXPECT_EQ(result->mods, (std::vector{gameDir / "mods" / "recolour.owlmod", gameDir / "mods" / "extra.owlmod"}));
	EXPECT_FALSE(exists(gameDir / "mods" / "stale.owlmod"));
	{
		// Closed before the next export: Windows cannot remove an open file.
		const auto mod = ExtensionPack::open(gameDir / "mods" / "recolour.owlmod");
		ASSERT_TRUE(mod.has_value());
		EXPECT_EQ(mod->getManifest().id, "recolour");
		EXPECT_TRUE(mod->contains("textures/a.png"));
		// The game gets the pack without what only Owl Nest reads, from a folder as from a `.owlmod`.
		EXPECT_TRUE(mod->contains("scripts/rule.lua"));
		EXPECT_FALSE(mod->contains("editor/recolour/main.lua"));
		EXPECT_TRUE(mod->getManifest().editorScript.empty());
		const auto extra = ExtensionPack::open(gameDir / "mods" / "extra.owlmod");
		ASSERT_TRUE(extra.has_value());
		EXPECT_TRUE(extra->contains("scripts/extra.lua"));
		EXPECT_FALSE(extra->contains("tools/panel.lua"));
		EXPECT_TRUE(extra->getManifest().editorScript.empty());
		ExtensionRegistry registry;
		EXPECT_EQ(registry.mount({gameDir / "mods" / "recolour.owlmod", gameDir / "mods" / "extra.owlmod"}), 2u);
	}

	settings.extensionSources = {m_root / "missing"};
	EXPECT_EQ(GameExporter::exportGame(settings, {}).error(), ExportError::ExtensionWrite);
	settings.extensionSources = {};
	const auto plain = GameExporter::exportGame(settings, {});
	ASSERT_TRUE(plain.has_value());
	EXPECT_TRUE(plain->mods.empty());
	EXPECT_FALSE(exists(gameDir / "mods" / "recolour.owlmod"));
}

TEST_F(GameExporterFixture, ExportPacksOnlyTheEngineFilesOfTheGame) {
	const auto entriesOf = [](const std::filesystem::path& iPack) -> std::vector<std::string> {
		PackReader reader;
		if (!reader.open(iPack))
			return {};
		return reader.listEntries();
	};
	const auto hasPrefix = [](const std::vector<std::string>& iEntries, const std::string_view iPrefix) -> bool {
		return std::ranges::any_of(iEntries,
								   [&](const std::string& iEntry) -> bool { return iEntry.starts_with(iPrefix); });
	};
	auto settings = makeSettings();
	settings.icon.clear();
	const auto flat = GameExporter::exportGame(settings, {});
	ASSERT_TRUE(flat.has_value());
	const auto flatEntries = entriesOf(flat->packFile);
	if (!hasPrefix(flatEntries, "shaders/renderer2D/"))
		GTEST_SKIP() << "No engine shaders in the asset directories of the test.";
	EXPECT_TRUE(flat->renderers.empty());
	EXPECT_GT(flat->engineFilesSkipped, 0u);
	if (!m_bakedAssets.empty()) {
		EXPECT_EQ(flat->shadersBaked, 0u) << "the engine shaders come baked by the build";
	}
	for (const auto* absent: {"shaders/renderer3D/", "shaders/raycast_dda/", "shaders/isometric/",
							  "shaders/frustum_culling/", "icons/", "logo/", "fonts/Inter-Regular.ttf"})
		EXPECT_FALSE(hasPrefix(flatEntries, absent)) << absent;
	EXPECT_TRUE(hasPrefix(flatEntries, "fonts/OpenSans-Regular.ttf"));
	EXPECT_TRUE(exists(flat->gameDirectory / "logo" / "logo_owl_low.png"));
	const auto flatConfigDocument = core::YamlDocument::fromFile(flat->gameDirectory / "runner.yml");
	const auto flatConfig = flatConfigDocument->getRoot()["RunnerConfig"];
	EXPECT_FALSE(flatConfig["ImGui"].as<bool>());
	EXPECT_EQ(flatConfig["Icon"].as<std::string>(), "logo/logo_owl_low.png");
	EXPECT_TRUE(flatConfig["Renderers"].isSequence());
	EXPECT_EQ(flatConfig["Renderers"].size(), 0u);

	settings.rendererStackYaml = "- Type: Renderer2D\n  Name: world\n- Type: RendererMesh\n  Name: meshes\n";
	settings.imGui = true;
	const auto meshes = GameExporter::exportGame(settings, {});
	ASSERT_TRUE(meshes.has_value());
	EXPECT_EQ(meshes->renderers, std::vector<std::string>{"Renderer3D"});
	const auto meshEntries = entriesOf(meshes->packFile);
	for (const auto* present: {"shaders/renderer3D/", "shaders/mesh_culling/", "fonts/lucide.ttf"})
		EXPECT_TRUE(hasPrefix(meshEntries, present)) << present;
	EXPECT_FALSE(hasPrefix(meshEntries, "shaders/raycast_dda/"));
	const auto meshConfigDocument = core::YamlDocument::fromFile(meshes->gameDirectory / "runner.yml");
	const auto meshConfig = meshConfigDocument->getRoot()["RunnerConfig"];
	EXPECT_TRUE(meshConfig["ImGui"].as<bool>());
	EXPECT_EQ(meshConfig["Renderers"].as<std::vector<std::string>>(), std::vector<std::string>{"Renderer3D"});
}

// The shader compiler is part of the render module.
#if OWL_WITH_RENDER
TEST_F(GameExporterFixture, ExportBakesTheShadersOfTheProject) {
	const auto engineQuad = data::assets::readAssetText("shaders/renderer2D/quad.slang");
	if (!engineQuad || m_bakedAssets.empty())
		GTEST_SKIP() << "No engine shaders baked by the build in the asset directories of the test.";
	writeFile(m_project / "shaders" / "renderer2D" / "quad.slang", *engineQuad + "\n// Project variant.\n");
	auto settings = makeSettings();
	settings.cookCacheDirectory = m_root / "cook";
	const auto exported = GameExporter::exportGame(settings, {});
	ASSERT_TRUE(exported.has_value());
	EXPECT_EQ(exported->shadersBaked, 1u);

	const auto source = renderer::utils::readShaderSource("shaders/renderer2D/quad.slang");
	ASSERT_NE(source.find("Project variant"), std::string::npos);
	for (const auto& [api, target]: {std::pair{"vulkan", renderer::utils::ShaderTarget::Vulkan},
									 std::pair{"opengl", renderer::utils::ShaderTarget::OpenGl}}) {
		const auto key = renderer::utils::getShaderCacheKey(source, "renderer2D/quad", target);
		for (const auto* stage: {"vert", "frag"}) {
			const auto entry = std::format("shaders/renderer2D/spirv/{}/quad.{}.spv", api, stage);
			EXPECT_FALSE(readPackEntry(exported->packFile, entry).empty()) << entry;
			EXPECT_EQ(readPackEntry(exported->packFile, entry + ".hash"), renderer::utils::computeShaderHash(key))
					<< entry;
		}
	}

	// A second export serves the baked shader from the cook cache.
	const auto again = GameExporter::exportGame(settings, {});
	ASSERT_TRUE(again.has_value());
	EXPECT_EQ(again->shadersBaked, 1u);
}

TEST_F(GameExporterFixture, ExportForAndroidWritesTheApkAssets) {
	auto settings = makeSettings();
	settings.target = ExportTarget::Android;
	// No runner to copy: the APK packaging brings the runner library.
	settings.runnerDirectory = m_root / "nowhere";
	const auto result = GameExporter::exportGame(settings, {});
	ASSERT_TRUE(result.has_value());
	const auto& gameDir = result->gameDirectory;
	EXPECT_TRUE(result->executable.empty());
	EXPECT_FALSE(exists(gameDir / "libfake.so"));
	EXPECT_FALSE(exists(gameDir / "launch.sh"));
	EXPECT_TRUE(exists(result->packFile));
	EXPECT_TRUE(exists(gameDir / "runner.yml"));
	const auto infoDocument = core::YamlDocument::fromFile(gameDir / "game_info.yml");
	const auto info = infoDocument->getRoot()["GameInfo"];
	ASSERT_TRUE(info);
	EXPECT_EQ(info["Platform"].as<std::string>(), "android-arm64");
}

TEST_F(GameExporterFixture, ExportForAndroidBakesSpirv13) {
	const auto engineQuad = data::assets::readAssetText("shaders/renderer2D/quad.slang");
	if (!engineQuad || m_bakedAssets.empty())
		GTEST_SKIP() << "No engine shaders baked by the build in the asset directories of the test.";
	writeFile(m_project / "shaders" / "renderer2D" / "quad.slang", *engineQuad + "\n// Project variant.\n");
	auto settings = makeSettings();
	settings.target = ExportTarget::Android;
	settings.cookCacheDirectory = m_root / "cook";
	const auto exported = GameExporter::exportGame(settings, {});
	ASSERT_TRUE(exported.has_value());
	// The build bakes the engine shaders for the desktop only: the export bakes them too, besides the project's.
	EXPECT_GT(exported->shadersBaked, 1u);

	const auto source = renderer::utils::readShaderSource("shaders/renderer2D/quad.slang");
	const auto key =
			renderer::utils::getShaderCacheKey(source, "renderer2D/quad", renderer::utils::ShaderTarget::VulkanAndroid);
	for (const auto* stage: {"vert", "frag"}) {
		const auto entry = std::format("shaders/renderer2D/spirv/vulkan_android/quad.{}.spv", stage);
		EXPECT_FALSE(readPackEntry(exported->packFile, entry).empty()) << entry;
		EXPECT_EQ(readPackEntry(exported->packFile, entry + ".hash"), renderer::utils::computeShaderHash(key)) << entry;
	}
}

TEST_F(GameExporterFixture, ExportForAnotherDesktopTakesItsRunner) {
	const auto host = getHostExportTarget();
	const auto other = host == ExportTarget::WindowsX64 ? ExportTarget::LinuxX64 : ExportTarget::WindowsX64;
	const auto otherRunner = m_root / "other_runner";
	const bool windows = other == ExportTarget::WindowsX64;
	writeFile(otherRunner / (windows ? "OwlGameRunner.exe" : "OwlGameRunner"), "OTHER-RUNNER");
	writeFile(otherRunner / (windows ? "OwlEngine.dll" : "libOwlEngine.so"), "OTHER-LIB");
	auto settings = makeSettings();
	settings.target = other;
	settings.runnerDirectory = otherRunner;
	const auto result = GameExporter::exportGame(settings, {});
	ASSERT_TRUE(result.has_value());
	EXPECT_EQ(result->executable.extension() == ".exe", windows);
	EXPECT_EQ(readFile(result->executable), "OTHER-RUNNER");
	EXPECT_TRUE(exists(result->gameDirectory / (windows ? "OwlEngine.dll" : "libOwlEngine.so")));
	EXPECT_EQ(exists(result->gameDirectory / "launch.sh"), !windows);
	const auto infoDocument = core::YamlDocument::fromFile(result->gameDirectory / "game_info.yml");
	const auto info = infoDocument->getRoot()["GameInfo"];
	ASSERT_TRUE(info);
	EXPECT_EQ(info["Platform"].as<std::string>(), windows ? "windows-x64" : "linux-x64");
}

TEST(GameExporter, HostIsTheDesktopTargetOfThisPlatform) {
	const auto host = getHostExportTarget();
	EXPECT_NE(host, ExportTarget::Host);
	EXPECT_EQ(resolveExportTarget(ExportTarget::Host), host);
	EXPECT_EQ(resolveExportTarget(ExportTarget::Web), ExportTarget::Web);
	EXPECT_EQ(resolveExportTarget(ExportTarget::LinuxArm64), ExportTarget::LinuxArm64);
}

TEST_F(GameExporterFixture, ExportForWebWritesThePage) {
	const auto web = m_root / "web";
	writeFile(web / "OwlGameRunner.html", "PAGE");
	writeFile(web / "OwlGameRunner.js", "SCRIPT");
	writeFile(web / "OwlGameRunner.wasm", "MODULE");
	auto settings = makeSettings();
	settings.target = ExportTarget::Web;
	settings.runnerDirectory = web;
	std::vector<AssetReference> assets;
	for (const auto& warning: GameExporter::validate(settings, assets))
		EXPECT_EQ(warning.find("OwlGameRunner"), std::string::npos) << warning;
	const auto result = GameExporter::exportGame(settings, assets);
	ASSERT_TRUE(result.has_value());
	const auto& gameDir = result->gameDirectory;
	EXPECT_EQ(result->executable, gameDir / "index.html");
	EXPECT_EQ(readFile(gameDir / "index.html"), "PAGE");
	EXPECT_EQ(readFile(gameDir / "OwlGameRunner.js"), "SCRIPT");
	EXPECT_EQ(readFile(gameDir / "OwlGameRunner.wasm"), "MODULE");
	EXPECT_FALSE(exists(gameDir / "OwlGameRunner.html"));
	EXPECT_FALSE(exists(gameDir / "libfake.so"));
	EXPECT_FALSE(exists(gameDir / "launch.sh"));
	// files.json: the game files the page fetches, not the page nor the runner.
	const auto filesDocument = core::YamlDocument::fromFile(gameDir / "files.json");
	const auto files = filesDocument->getRoot().as<std::vector<std::string>>();
	EXPECT_NE(std::ranges::find(files, "runner.yml"), files.end());
	EXPECT_NE(std::ranges::find(files, result->packFile.filename().string()), files.end());
	EXPECT_NE(std::ranges::find(files, "logo/icon.png"), files.end());
	for (const auto* runnerFile: {"index.html", "files.json", "OwlGameRunner.js", "OwlGameRunner.wasm"})
		EXPECT_EQ(std::ranges::find(files, runnerFile), files.end()) << runnerFile;
	const auto infoDocument = core::YamlDocument::fromFile(gameDir / "game_info.yml");
	const auto info = infoDocument->getRoot()["GameInfo"];
	ASSERT_TRUE(info);
	EXPECT_EQ(info["Platform"].as<std::string>(), "web-wasm32");
}

TEST_F(GameExporterFixture, ExportForWebNeedsThePage) {
	auto settings = makeSettings();
	settings.target = ExportTarget::Web;
	// The desktop runner folder has no page.
	std::vector<AssetReference> assets;
	const auto warnings = GameExporter::validate(settings, assets);
	EXPECT_TRUE(std::ranges::any_of(warnings, [](const std::string& iWarning) -> bool {
		return iWarning.find("OwlGameRunner page") != std::string::npos;
	}));
	const auto result = GameExporter::exportGame(settings, assets);
	ASSERT_FALSE(result.has_value());
	EXPECT_EQ(result.error(), ExportError::RunnerNotFound);
}

TEST_F(GameExporterFixture, ExportForWebBakesWgsl) {
	OWL_REQUIRE_SHADER_COMPILER;
	const auto engineQuad = data::assets::readAssetText("shaders/renderer2D/quad.slang");
	if (!engineQuad || m_bakedAssets.empty())
		GTEST_SKIP() << "No engine shaders baked by the build in the asset directories of the test.";
	const auto web = m_root / "web";
	for (const auto* name: {"OwlGameRunner.html", "OwlGameRunner.js", "OwlGameRunner.wasm"}) writeFile(web / name, "");
	auto settings = makeSettings();
	settings.target = ExportTarget::Web;
	settings.runnerDirectory = web;
	settings.cookCacheDirectory = m_root / "cook";
	const auto exported = GameExporter::exportGame(settings, {});
	ASSERT_TRUE(exported.has_value());
	EXPECT_GT(exported->shadersBaked, 1u);

	const auto source = renderer::utils::readShaderSource("shaders/renderer2D/quad.slang");
	const auto key =
			renderer::utils::getShaderCacheKey(source, "renderer2D/quad", renderer::utils::ShaderTarget::WebGpu);
	for (const auto* stage: {"vert", "frag"}) {
		const auto entry = std::format("shaders/renderer2D/wgsl/quad.{}.wgsl", stage);
		EXPECT_NE(readPackEntry(exported->packFile, entry).find('@'), std::string::npos) << entry;
		EXPECT_EQ(readPackEntry(exported->packFile, entry + ".hash"), renderer::utils::computeShaderHash(key)) << entry;
		// No SPIR-V in a Web game.
		EXPECT_TRUE(readPackEntry(exported->packFile, std::format("shaders/renderer2D/spirv/vulkan/quad.{}.spv", stage))
							.empty());
	}
}

TEST_F(GameExporterFixture, ExportBakesTheShadersOfTheMaterialGraphs) {
	if (!data::assets::readAssetText("shaders/renderer3D/mesh3d.slang") || m_bakedAssets.empty())
		GTEST_SKIP() << "No engine shaders baked by the build in the asset directories of the test.";
	renderer::MaterialAsset glow;
	glow.graph = renderer::getParameterMaterialGraph();
	glow.graph->parameters.push_back(
			{.name = "mask", .type = renderer::MaterialParameterType::Texture, .defaultValue = "nam:textures/b.png"});
	std::filesystem::create_directories(m_project / "materials");
	ASSERT_TRUE(glow.save(m_project / "materials" / "glow.owlmat"));
	renderer::MaterialAsset child;
	child.parent = "materials/glow.owlmat";
	child.overrides = 0;
	child.graphValues = {{"mask", "nam:textures/a.png"}};
	ASSERT_TRUE(child.save(m_project / "materials" / "glow_red.owlmat"));
	writeFile(m_project / "scenes" / "level.owl", "Scene: level\nEntities:\n"
												  "  - Entity: 1\n"
												  "    MeshRenderer:\n"
												  "      materials:\n"
												  "        - material: materials/glow_red.owlmat\n");
	auto settings = makeSettings();
	settings.rendererStackYaml = "- Type: RendererMesh\n  Name: meshes\n";
	settings.cookCacheDirectory = m_root / "cook";
	const auto exported = GameExporter::exportGame(settings, {});
	ASSERT_TRUE(exported.has_value());
	for (const auto* packed: {"textures/a.png", "textures/b.png", "materials/glow.owlmat"})
		EXPECT_FALSE(readPackEntry(exported->packFile, packed).empty()) << packed;

	const auto program = renderer::compileMaterialGraph(*glow.graph);
	ASSERT_TRUE(program.isValid());
	for (const auto shader: renderer::g_materialGraphShaders) {
		const auto name = renderer::getMaterialShaderName(shader, program);
		const auto base = renderer::utils::readShaderSource(std::format("shaders/renderer3D/{}.slang", shader));
		const auto source = renderer::insertMaterialProgram(base, program);
		ASSERT_TRUE(source.has_value());
		for (const auto& [api, target]: {std::pair{"vulkan", renderer::utils::ShaderTarget::Vulkan},
										 std::pair{"opengl", renderer::utils::ShaderTarget::OpenGl}}) {
			const auto key = renderer::utils::getShaderCacheKey(*source, "renderer3D/" + name, target);
			for (const auto* stage: {"vert", "frag"}) {
				const auto entry = std::format("shaders/renderer3D/spirv/{}/{}.{}.spv", api, name, stage);
				EXPECT_FALSE(readPackEntry(exported->packFile, entry).empty()) << entry;
				EXPECT_EQ(readPackEntry(exported->packFile, entry + ".hash"), renderer::utils::computeShaderHash(key))
						<< entry;
			}
		}
	}
	EXPECT_GE(exported->shadersBaked, 2u);

	// A second export serves the variants from the cook cache.
	const auto again = GameExporter::exportGame(settings, {});
	ASSERT_TRUE(again.has_value());
	EXPECT_EQ(again->shadersBaked, exported->shadersBaked);
}
#endif

TEST_F(GameExporterFixture, AnEnvironmentBringsRenderer3D) {
	writeFile(m_project / "scenes" / "level.owl",
			  "Scene: level\nEntities:\n  - Entity: 1\n    Environment:\n      showSky: true\n");
	const auto result = GameExporter::exportGame(makeSettings(), {});
	ASSERT_TRUE(result.has_value());
	EXPECT_EQ(result->renderers, std::vector<std::string>{"Renderer3D"});
}

TEST_F(GameExporterFixture, ExportPacksTheHudsAndTheirAssets) {
	writeFile(m_project / "huds" / "own.owlhud",
			  "Hud: own\nEntities:\n  - Entity: 1\n    UiImage:\n      texture: nam:textures/a.png\n");
	writeFile(m_project / "huds" / "default.owlhud",
			  "Hud: default\nEntities:\n  - Entity: 1\n    UiImage:\n      texture: nam:textures/b.png\n");
	writeFile(m_project / "scenes" / "level.owl", "Scene: level\nHud: huds/own.owlhud\nEntities: []\n");
	auto settings = makeSettings();
	settings.defaultHud = "huds/default.owlhud";
	std::vector<AssetReference> assets;
	EXPECT_TRUE(GameExporter::validate(settings, assets).empty());
	const auto result = GameExporter::exportGame(settings, assets);
	ASSERT_TRUE(result.has_value());
	PackReader reader;
	ASSERT_TRUE(reader.open(result->packFile));
	for (const auto* entry: {"huds/own.owlhud", "huds/default.owlhud", "textures/a.png", "textures/b.png"})
		EXPECT_TRUE(reader.contains(entry)) << entry;
	reader.close();
	const auto configDocument = core::YamlDocument::fromFile(result->gameDirectory / "runner.yml");
	const auto config = configDocument->getRoot()["RunnerConfig"];
	EXPECT_EQ(config["DefaultHud"].as<std::string>(), "huds/default.owlhud");
	settings.defaultHud = "huds/missing.owlhud";
	EXPECT_EQ(GameExporter::validate(settings, assets).size(), 1u);
}

TEST_F(GameExporterFixture, ExportFailures) {
	auto settings = makeSettings();
	settings.runnerDirectory = m_root / "nowhere";
	EXPECT_EQ(GameExporter::exportGame(settings, {}).error(), ExportError::RunnerNotFound);
	settings = makeSettings();
	settings.firstScene = "scenes/missing";
	EXPECT_EQ(GameExporter::exportGame(settings, {}).error(), ExportError::NoAssets);
	settings = makeSettings();
	writeFile(m_root / "blocker", "file");
	settings.outputDirectory = m_root / "blocker";
	EXPECT_EQ(GameExporter::exportGame(settings, {}).error(), ExportError::OutputDirectory);
	settings = makeSettings();
	EXPECT_EQ(GameExporter::exportGame(settings, {}, {}, []() -> bool { return true; }).error(),
			  ExportError::Cancelled);
}

TEST_F(GameExporterFixture, ExportWritesItsReport) {
	writeFile(m_project / "textures" / "unused.png", "PNG-UNUSED");
	writeFile(m_project / "notes.txt", "not an asset");
	writeFile(m_project / ".hidden" / "skipped.png", "PNG");
	auto settings = makeSettings();
	settings.gamepadMappings = "input/missing.txt";
	const auto result = GameExporter::exportGame(settings, {});
	ASSERT_TRUE(result.has_value());
	EXPECT_EQ(result->unusedAssets, std::vector<std::string>{"textures/unused.png"});
	EXPECT_NE(std::ranges::find(result->warnings, "Gamepad mapping file 'input/missing.txt' not found"),
			  result->warnings.end());
	EXPECT_EQ(result->sizes.pack, result->packBytes);
	EXPECT_GT(result->sizes.other, 0u);
#ifdef OWL_PLATFORM_LINUX
#ifdef OWL_PLATFORM_ARM64
	EXPECT_EQ(result->platform, "linux-arm64");
#else
	EXPECT_EQ(result->platform, "linux-x64");
#endif
	EXPECT_EQ(result->sizes.runner, std::string{"RUNNER"}.size());
	EXPECT_EQ(result->sizes.libraries, std::string{"NEW-LIB"}.size());
#endif
#if OWL_WITH_RENDER
	EXPECT_EQ(result->shaderTargets, (std::vector<std::string>{"vulkan", "opengl"}));
#endif
	const auto file = result->gameDirectory / g_exportReportFile;
	ASSERT_TRUE(exists(file));
	const auto rootDocument = core::YamlDocument::fromFile(file);
	const auto root = rootDocument->getRoot()["ExportReport"];
	ASSERT_TRUE(root);
	EXPECT_EQ(root["Sizes"]["Total"].as<uintmax_t>(), result->sizes.getTotal());
	EXPECT_EQ(root["Assets"]["Packed"].as<size_t>(), result->assetCount);
	EXPECT_EQ(root["UnusedAssets"].as<std::vector<std::string>>(), result->unusedAssets);
	EXPECT_EQ(root["Warnings"].as<std::vector<std::string>>(), result->warnings);
}

TEST_F(GameExporterFixture, UnusedAssetsSkipTheExcludedPaths) {
	writeFile(m_project / "textures" / "unused.png", "PNG");
	writeFile(m_project / "out" / "game" / "copy.png", "PNG");
	writeFile(m_project / "unused.png.owlmeta", "Guid: x\n");
	const std::vector<AssetReference> used{{.packPath = "textures/a.png",
											.diskPath = m_project / "textures" / "a.png",
											.assetType = AssetType::Texture},
										   {.packPath = "textures/b.png",
											.diskPath = m_project / "textures" / ".." / "textures" / "b.png",
											.assetType = AssetType::Texture}};
	EXPECT_EQ(findUnusedAssets(m_project, used, {m_project / "out", m_project / "logo" / "icon.png"}),
			  (std::vector<std::string>{"scenes/level.owl", "textures/unused.png", "tilesets/blocks.owltileset"}));
	EXPECT_TRUE(findUnusedAssets(m_root / "nowhere", used, {}).empty());
}

#ifdef OWL_PLATFORM_LINUX
namespace {

// The projects shipped with the editor: the Engine Demo, every `samples/<game>/owl_project.yml`, then every project
// template of `engine_assets/project_templates/`.
auto shippedProjects() -> std::vector<std::filesystem::path> {
	const auto root = test::getRootPath();
	std::vector<std::filesystem::path> projects{root / "engine_demo"};
	for (const auto* folder: {"samples", "engine_assets/project_templates"}) {
		std::vector<std::filesystem::path> found;
		std::error_code ec;
		for (const auto& entry: std::filesystem::directory_iterator(root / folder, ec)) {
			if (exists(entry.path() / "owl_project.yml"))
				found.push_back(entry.path());
		}
		std::ranges::sort(found);
		projects.insert(projects.end(), found.begin(), found.end());
	}
	return projects;
}

// The single game folder an export wrote into `iOut`, empty when there is not exactly one.
auto exportedGameFolder(const std::filesystem::path& iOut) -> std::filesystem::path {
	std::vector<std::filesystem::path> folders;
	std::error_code ec;
	for (const auto& entry: std::filesystem::directory_iterator(iOut, ec)) {
		if (entry.is_directory())
			folders.push_back(entry.path());
	}
	return folders.size() == 1 ? folders.front() : std::filesystem::path{};
}

// Every file of a project sub-folder (`scenes`, `scripts`...), as pack paths.
auto packPathsUnder(const std::filesystem::path& iProject, const std::string& iFolder) -> std::vector<std::string> {
	std::vector<std::string> paths;
	std::error_code ec;
	for (const auto& entry: std::filesystem::recursive_directory_iterator(iProject / iFolder, ec)) {
		if (entry.is_regular_file() && entry.path().extension() != owl::data::assets::g_MetaExtension)
			paths.push_back(entry.path().lexically_relative(iProject).generic_string());
	}
	return paths;
}

// Whether the export of a project also writes its distributable files: the smallest template only. They hold the
// exported folder, which every project plays; their formats have tests of their own (`TarGz`, `SquashFs`, `AppImage`).
auto writesDistributables(const std::filesystem::path& iProject) -> bool { return iProject.filename() == "empty_2d"; }

// The AppImage to play. Under qemu-user (the cross-compiled tests) binfmt_misc matches the ELF identification of the
// emulated architecture, padding included: the `AI\x02` an AppImage puts there makes the kernel refuse to start it,
// which a real machine never does. The emulated run plays a copy without the marker (a test of its own checks it).
auto launchableAppImage(const std::filesystem::path& iImage, const std::filesystem::path& iRoot)
		-> std::filesystem::path {
	const auto* emulated = std::getenv("QEMU_LD_PREFIX");
	if (emulated == nullptr || *emulated == '\0')
		return iImage;
	const auto copy = iRoot / "unmarked.AppImage";
	std::error_code ec;
	std::filesystem::copy_file(iImage, copy, std::filesystem::copy_options::overwrite_existing, ec);
	std::fstream file(copy, std::ios::in | std::ios::out | std::ios::binary);
	file.seekp(8);
	file.write("\0\0\0", 3);
	file.close();
	std::filesystem::permissions(copy, std::filesystem::perms::owner_exec | std::filesystem::perms::group_exec,
								 std::filesystem::perm_options::add, ec);
	return ec ? std::filesystem::path{} : copy;
}

void checkProjectPlaysFromItsExportFolder(const std::filesystem::path& iBinDir, const std::filesystem::path& iProject) {
	const auto root = makeTempDir("e2e_" + iProject.filename().string());
	const auto workDir = root / "cwd";
	std::filesystem::create_directories(workDir);

	const bool distributables = writesDistributables(iProject);
	ASSERT_EQ(runCommand(std::format("cd '{}' && '{}' --export '{}' '{}' --cook-cache '{}'{} > export.txt 2>&1",
									 workDir.string(), (iBinDir / "OwlNest").string(), iProject.string(),
									 (root / "out").string(), OWL_TEST_COOK_CACHE,
									 distributables ? "" : " --no-archives")),
			  0)
			<< readFile(workDir / "export.txt");
	const auto exported = exportedGameFolder(root / "out");
	ASSERT_FALSE(exported.empty()) << readFile(workDir / "export.txt");
	const auto pack = exported / (exported.filename().string() + ".owlpack");
	ASSERT_TRUE(exists(pack));

	PackReader reader;
	ASSERT_TRUE(reader.open(pack));
	// The smoke test plays every scene of the pack: the mod screen of the engine, and those under `scenes/`, the world
	// partition cells included.
	EXPECT_TRUE(reader.contains(app::EngineContext::defaultModScreen()));
	size_t sceneCount = 1;
	for (const auto& entry: std::filesystem::recursive_directory_iterator(iProject / "scenes")) {
		if (entry.path().extension() != ".owl")
			continue;
		++sceneCount;
		const auto packPath = "scenes/" + relative(entry.path(), iProject / "scenes").generic_string();
		EXPECT_TRUE(reader.contains(packPath)) << packPath;
		const auto data = reader.readEntry(packPath);
		ASSERT_TRUE(data.has_value());
		EXPECT_EQ(std::string(data->begin(), data->end()).find("pat:/"), std::string::npos) << packPath;
	}
	for (const auto& script: packPathsUnder(iProject, "scripts")) EXPECT_TRUE(reader.contains(script)) << script;
	for (const auto* entry: {"game_settings.yml", "input_actions.yml", "localisation.yml"}) {
		if (exists(iProject / entry)) {
			EXPECT_TRUE(reader.contains(entry)) << entry;
		}
	}
	if (iProject.filename() == "engine_demo") {
		for (const auto* entry:
			 {"tilesets/voxel_blocks.owltileset", "textures/atlases/voxel_blocks.png",
			  "tilesets/raycast_w3d_walls.owltileset", "tilemaps/world_map.owltilemap", "sounds/hub/birds_4.wav",
			  "sounds/hub/wind_3.wav", "sounds/hub/steps.owlsound", "sounds/hub/step_2.wav", "sounds/hub/wade_4.wav",
			  "tables/walkers.owltable", "tables/dishes.owltable"})
			EXPECT_TRUE(reader.contains(entry)) << entry;
		// Its extension pack is embedded as a mod, which the smoke test below mounts.
		EXPECT_TRUE(ExtensionPack::open(exported / "mods" / "demo.recolour.owlmod").has_value());
	}
	reader.close();

	// The AppImage written beside the game plays the same scenes from its image, unpacked in a cache of its own.
	std::vector<std::filesystem::path> images;
	size_t archiveCount = 0;
	for (const auto& entry: std::filesystem::directory_iterator(root / "out")) {
		if (entry.path().extension() == ".AppImage")
			images.push_back(entry.path());
		if (entry.path().extension() == ".gz")
			++archiveCount;
	}
	if (!distributables) {
		EXPECT_TRUE(images.empty());
		EXPECT_EQ(archiveCount, 0u);
	} else if (exists(iBinDir / "OwlAppImageRuntime")) {
		EXPECT_EQ(archiveCount, 1u) << readFile(workDir / "export.txt");
		ASSERT_EQ(images.size(), 1u) << readFile(workDir / "export.txt");
		if (const auto image = launchableAppImage(images.front(), root); !image.empty()) {
			const auto imageUser = root / "appimage_user";
			const int imageExit = runCommand(std::format(
					"cd '{}' && HOME='{}' XDG_CACHE_HOME='{}' OWL_USER_DIR='{}' '{}' --headless --smoke-test 60 "
					"> appimage.txt 2>&1",
					workDir.string(), (root / "home").string(), (root / "cache").string(), imageUser.string(),
					image.string()));
			EXPECT_EQ(imageExit, 0) << readFile(workDir / "appimage.txt");
			EXPECT_NE(readFile(imageUser / "logs" / "Owl.log")
							  .find(std::format("Smoke test passed on {} scene(s)", sceneCount)),
					  std::string::npos)
					<< readFile(workDir / "appimage.txt");
		}
	}

	// Move the game away from its export folder to prove it carries everything it needs.
	const auto moved = root / "moved" / exported.filename();
	std::filesystem::create_directories(moved.parent_path());
	std::filesystem::rename(exported, moved);
	// The runner of the game links no shader compiler: every shader comes baked in the pack.
	for (const auto& entry: std::filesystem::directory_iterator(moved))
		EXPECT_EQ(entry.path().filename().string().find("slang"), std::string::npos) << entry.path();
	// Without OWL_USER_DIR the game writes its settings and logs in its own folder.
	const auto gameLog = moved / "user" / "logs" / "Owl.log";
	// A fixed time step plays the frames faster than real time, as a long check of a game does.
	const int exitCode = runCommand(std::format(
			"cd '{}' && env -u OWL_USER_DIR '{}' --headless --smoke-test 60 --timestep-ms 20 > runner.txt 2>&1",
			workDir.string(), (moved / "launch.sh").string()));
	const auto log = readFile(gameLog);
	EXPECT_EQ(exitCode, 0) << readFile(workDir / "runner.txt");
	EXPECT_EQ(logProblems(log), "") << readFile(workDir / "export.txt");
	EXPECT_NE(log.find("60 frame(s) each, fixed step of 20 ms"), std::string::npos) << log;
	EXPECT_NE(log.find(std::format("Smoke test passed on {} scene(s)", sceneCount)), std::string::npos) << log;

	// The GPU run loads every shader, texture, font and sound, all from the pack.
	if (canRunOnLavapipe()) {
		const int gpuExitCode =
				runCommand(std::format("cd '{}' && env -u OWL_USER_DIR {} '{}' --smoke-test 5 > runner_gpu.txt 2>&1",
									   workDir.string(), g_lavapipeEnvironment, (moved / "launch.sh").string()));
		const auto gpuLog = readFile(gameLog);
		EXPECT_EQ(gpuExitCode, 0) << readFile(workDir / "runner_gpu.txt");
		EXPECT_EQ(logProblems(gpuLog), "");
		EXPECT_EQ(gpuLog.find("Compiling Slang shader"), std::string::npos) << "a shader was compiled at start";
		EXPECT_NE(gpuLog.find(std::format("Smoke test passed on {} scene(s)", sceneCount)), std::string::npos)
				<< gpuLog;
	}
	for (const auto* written: {"assets", "cache"})
		EXPECT_FALSE(exists(moved / written)) << written << " written next to the game";
	std::error_code ec;
	std::filesystem::remove_all(root, ec);
}

}// namespace

namespace {
// One case per shipped project: ctest runs them in parallel shards, each in its own temporary folder.
class GameExportEndToEnd : public testing::TestWithParam<std::filesystem::path> {};
}// namespace

TEST_P(GameExportEndToEnd, PlaysFromItsExportFolder) {
	std::error_code ec;
	const auto binDir = std::filesystem::canonical("/proc/self/exe", ec).parent_path();
	if (ec || !exists(binDir / "OwlNest") || !exists(binDir / "OwlGameRunner"))
		GTEST_SKIP() << "OwlNest / OwlGameRunner not built next to the test.";
	checkProjectPlaysFromItsExportFolder(binDir, GetParam());
}

INSTANTIATE_TEST_SUITE_P(Shipped, GameExportEndToEnd, testing::ValuesIn(shippedProjects()),
						 [](const testing::TestParamInfo<std::filesystem::path>& iInfo) -> std::string {
							 const auto name = iInfo.param.filename().string();
							 return iInfo.param.parent_path().filename() == "project_templates" ? "template_" + name
																								: name;
						 });

TEST(GameExportCoverage, EveryDemoSceneHasAScenario) {
	// Every scene of the Engine Demo (the world partition cells apart) is the `scene:` of at least one scenario.
	const auto root = test::getRootPath();
	std::string scenarios;
	for (const auto& entry: std::filesystem::directory_iterator(root / "test" / "unit" / "scenarios")) {
		if (entry.path().extension() == ".owltest")
			scenarios += readFile(entry.path());
	}
	for (const auto& entry: std::filesystem::directory_iterator(root / "engine_demo" / "scenes")) {
		if (entry.path().extension() != ".owl")
			continue;
		const auto line = std::format("scene: ../../../engine_demo/scenes/{}\n", entry.path().filename().string());
		EXPECT_NE(scenarios.find(line), std::string::npos) << "no scenario starts on " << entry.path().filename();
	}
}

TEST(GameExportCoverage, EverySampleGameHasAScenario) {
	const auto root = test::getRootPath();
	for (const auto& project: shippedProjects()) {
		if (project.parent_path().filename() != "samples")
			continue;
		// A scenario of the game plays one of its scenes (`scene: ../../../samples/<game>/scenes/...`).
		const auto scenes = std::format("samples/{}/scenes/", project.filename().string());
		bool found = false;
		for (const auto& entry: std::filesystem::directory_iterator(root / "test" / "unit" / "scenarios")) {
			if (entry.path().extension() == ".owltest" && readFile(entry.path()).find(scenes) != std::string::npos)
				found = true;
		}
		EXPECT_TRUE(found) << "no test/unit/scenarios/*.owltest plays a scene of " << project;
	}
}
#endif
