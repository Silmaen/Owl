/**
 * @file RenderImage_test.cpp
 * @author Silmaen
 * @date 05/10/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "TextFiles.h"
#include "testHelper.h"

#include "ImageCompare.h"

#include <cstdio>
#include <math/vectors.h>
#include <renderer/TextureDecoder.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <format>
#include <fstream>
#include <ostream>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

using owl::test::readText;

using namespace owl;
using test::render::compareImages;
using test::render::ImageTolerance;

namespace {

// Default capture size: small enough for software rasterisers, large enough for the text.
constexpr math::vec2ui g_captureSize{320, 180};

// One reference image: a scene rendered by one backend on its software driver.
struct RenderCase {
	// Scene file stem in `test/unit/test_helper/assets/render_tests/scenes`.
	std::string scene;
	// Backend name passed to `OwlRunner --backend`.
	std::string backend;
	// Capture size; a size other than the default suffixes the reference name with it.
	math::vec2ui size = g_captureSize;
	// Graphics quality preset the runner starts with (`OWL_QUALITY`); empty keeps the settings of the project.
	// NOLINTNEXTLINE(readability-redundant-member-init) GCC warns on `RenderCase{scene, backend}` without it
	std::string quality{};
	// Temporal anti-aliasing on (`OWL_TEMPORAL_AA`), a `_temporal` suffix to the reference name.
	bool temporal = false;
};

// Readable case names in the gtest output (the default prints the object bytes).
[[maybe_unused]] void PrintTo(const RenderCase& iCase, std::ostream* oStream) {
	*oStream << iCase.scene << " on " << iCase.backend << " at " << iCase.size.x() << "x" << iCase.size.y();
	if (!iCase.quality.empty())
		*oStream << " in " << iCase.quality << " quality";
	if (iCase.temporal)
		*oStream << " with temporal anti-aliasing";
}

// Reference and capture stem of a case: the scene, plus the size when it is not the default one.
auto getCaseStem(const RenderCase& iCase) -> std::string {
	const auto quality = (iCase.quality.empty() ? std::string{} : "_" + iCase.quality) +
						 (iCase.temporal ? std::string{"_temporal"} : std::string{});
	if (iCase.size == g_captureSize)
		return iCase.scene + quality;
	return std::format("{}_{}x{}{}", iCase.scene, iCase.size.x(), iCase.size.y(), quality);
}
// Frames run before the capture: every frame finishes the async loads, ten let a still scene settle.
constexpr uint32_t g_warmupFrames = 10;
// Sixty frames: particles, voxel meshing, lens effects, temporal history.
constexpr std::array g_slowScenes{std::string_view{"hud_voxel"},      std::string_view{"lens_effects"},
								  std::string_view{"mesh"},           std::string_view{"mixed"},
								  std::string_view{"particles"},      std::string_view{"particles_2d"},
								  std::string_view{"particles_soft"}, std::string_view{"voxel"},
								  std::string_view{"particles_lit"},  std::string_view{"temporal_aa"}};
// Thirty frames: the planets whose chunks or clouds still settle after ten.
constexpr std::array g_refinedScenes{
		std::string_view{"planet_clouds"},       std::string_view{"planet_surface"},
		std::string_view{"planet_layers"},       std::string_view{"planet_geomorph"},
		std::string_view{"planet_aerial"},       std::string_view{"planet_ocean"},
		std::string_view{"planet_scatter"},      std::string_view{"planet_scatter_shadows"},
		std::string_view{"planet_roughness"},    std::string_view{"planet_normals"},
		std::string_view{"planet_liquids"},      std::string_view{"planet_liquid_matters"},
		std::string_view{"planet_underwater"},   std::string_view{"planet_biomes"},
		std::string_view{"planet_liquid_scene"}, std::string_view{"planet_scatter_impostors"},
		std::string_view{"planet_open_sea"},     std::string_view{"planet_scatter_cover"},
		std::string_view{"planet_veil"}};

auto getWarmupFrames(const std::string_view iScene) -> uint32_t {
	if (std::ranges::contains(g_slowScenes, iScene))
		return 60;
	return std::ranges::contains(g_refinedScenes, iScene) ? 30 : g_warmupFrames;
}

/// The end of a runner log, where a sanitizer report or a fatal error lands: the CI keeps no log file.
auto getLogTail(const std::string& iLog) -> std::string_view {
	constexpr size_t maxTail = 12000;
	const std::string_view log{iLog};
	return log.size() > maxTail ? log.substr(log.size() - maxTail) : log;
}

auto getEnv(const char* iName) -> std::string {
	const char* value = std::getenv(iName);
	return value == nullptr ? std::string{} : std::string{value};
}

auto getVulkanIcd() -> std::filesystem::path {
	if (auto custom = getEnv("OWL_RENDER_TESTS_VK_ICD"); !custom.empty())
		return custom;
	return "/usr/share/vulkan/icd.d/lvp_icd.json";
}

auto getOutputDir() -> std::filesystem::path {
#ifdef OWL_RENDER_TEST_OUTPUT_DIR
	return OWL_RENDER_TEST_OUTPUT_DIR;
#else
	return std::filesystem::temp_directory_path() / "owl_render_tests";
#endif
}

// Environment selecting the software driver of a backend (lavapipe or llvmpipe). The CPU features are capped at
// SSE4.1, so the tilemap seams do not drift with the host (AVX or not); Mesa's shader cache ignores that cap, so the
// image tests keep a cache of their own (OWL_TEST_SHADER_CACHE) that only capped runs fill (the default one hands back
// AVX code and crashes).
auto getDriverEnvironment(const std::string& iBackend) -> std::string {
	const auto softwareCpu =
			std::format(R"(GALLIUM_OVERRIDE_CPU_CAPS=sse4.1 MESA_SHADER_CACHE_DIR="{}")", OWL_TEST_SHADER_CACHE);
	// The Vulkan runs check the synchronization too: a missing barrier fails the test (`SYNC-HAZARD`).
	if (iBackend == "vulkan")
		return std::format("{} VK_ICD_FILENAMES={} VK_KHRONOS_VALIDATION_VALIDATE_SYNC=true", softwareCpu,
						   getVulkanIcd().string());
	return std::format("{} LIBGL_ALWAYS_SOFTWARE=1 GALLIUM_DRIVER=llvmpipe __GLX_VENDOR_LIBRARY_NAME=mesa",
					   softwareCpu);
}

class RenderImage : public testing::TestWithParam<RenderCase> {};

#ifdef OWL_RUNNER_EXECUTABLE
// The capture of a scene file by a run of its own, empty (with a test failure) when the run or its validation fails.
auto captureScene(const std::filesystem::path& iSceneFile, const std::string& iEnvironment, const std::string& iBackend,
				  const math::vec2ui& iSize, const uint32_t iWarmup, const std::filesystem::path& iCapture)
		-> renderer::DecodedImage {
	const auto fixtures = test::getTestAssetsPath("render_tests");
	auto logFile = iCapture;
	logFile.replace_extension(".log");
	std::filesystem::remove(iCapture);
	const auto command =
			std::format(R"(env -u OWL_OPENGL_SHADERS {}{} "{}" --frame-bench "{}" --project "{}" )"
						R"(--assets "{}" --backend {} --frames 2 --warmup {} --size {}x{} --validation )"
						R"(--capture "{}" > "{}" 2>&1)",
						iEnvironment, getDriverEnvironment(iBackend), OWL_RUNNER_EXECUTABLE, iSceneFile.string(),
						(test::getRootPath() / "engine_demo").string(), fixtures.string(), iBackend, iWarmup, iSize.x(),
						iSize.y(), iCapture.string(), logFile.string());
	// NOLINTNEXTLINE(bugprone-command-processor) The runner must run in its own process (one GPU context).
	const int status = std::system(command.c_str());
	const auto log = readText(logFile);
	EXPECT_EQ(status, 0) << "OwlRunner failed, log: " << logFile << "\n" << getLogTail(log);
	if (status != 0)
		return {};
	EXPECT_NE(log.find("llvmpipe"), std::string::npos) << "Not rendered by a software driver, log: " << logFile;
	EXPECT_EQ(log.find("VUID-"), std::string::npos) << "Vulkan validation messages, log: " << logFile;
	EXPECT_EQ(log.find("SYNC-HAZARD"), std::string::npos) << "Vulkan synchronization hazards, log: " << logFile;
	EXPECT_EQ(log.find("could not start, falling back"), std::string::npos)
			<< "The requested backend did not start, log: " << logFile;
	if (iBackend == "vulkan") {
		EXPECT_NE(log.find("Vulkan: Using llvmpipe"), std::string::npos) << "lavapipe not selected, log: " << logFile;
	}
	return renderer::decodeImageFile(iCapture, 4);
}
#endif

}// namespace

TEST(RenderImageCompare, identicalImagesMatch) {
	const std::vector<uint8_t> image(4u * 4u * 4u, 128);
	const auto result = compareImages({4, 4}, image, image, {});
	EXPECT_TRUE(result.match);
	EXPECT_EQ(result.differingPixels, 0u);
	EXPECT_EQ(result.maxDifference, 0u);
}

TEST(RenderImageCompare, toleranceAppliesPerChannelAndRatio) {
	std::vector<uint8_t> reference(10u * 10u * 4u, 100);
	auto actual = reference;
	actual[0] = 120;// below the channel tolerance
	actual[4 * 5 + 1] = 200;// one pixel above it
	EXPECT_TRUE(compareImages({10, 10}, actual, reference, {.channel = 24, .ratio = 0.01}).match);
	const auto strict = compareImages({10, 10}, actual, reference, {.channel = 24, .ratio = 0.0});
	EXPECT_FALSE(strict.match);
	EXPECT_EQ(strict.differingPixels, 1u);
	EXPECT_EQ(strict.maxDifference, 100u);
	EXPECT_EQ(strict.diff[4 * 5], 255u);
	actual[3] = 0;// alpha is ignored
	EXPECT_EQ(compareImages({10, 10}, actual, reference, {}).differingPixels, 1u);
}

TEST(RenderImageCompare, flipRowsSwapsTopAndBottom) {
	const std::vector<uint8_t> image{1, 1, 1, 1, 2, 2, 2, 2, 3, 3, 3, 3, 4, 4, 4, 4};
	const auto flipped = test::render::flipRows({2, 2}, image);
	EXPECT_EQ(flipped, (std::vector<uint8_t>{3, 3, 3, 3, 4, 4, 4, 4, 1, 1, 1, 1, 2, 2, 2, 2}));
}

TEST(RenderImageCompare, sizeMismatchNeverMatches) {
	const std::vector<uint8_t> small(4u * 4u * 4u, 0);
	const std::vector<uint8_t> big(8u * 8u * 4u, 0);
	EXPECT_FALSE(compareImages({4, 4}, small, big, {}).match);
	EXPECT_FALSE(compareImages({0, 0}, {}, {}, {}).match);
}

TEST_P(RenderImage, matchesReference) {
#ifndef OWL_RUNNER_EXECUTABLE
	GTEST_SKIP() << "OwlRunner is not built (OWL_BUILD_NEST=OFF).";
#else
	const auto& [scene, backend, size, quality, temporal] = GetParam();
	if (backend == "vulkan" && !exists(getVulkanIcd()))
		GTEST_SKIP() << "lavapipe not found (" << getVulkanIcd() << "); set OWL_RENDER_TESTS_VK_ICD.";
	if (getEnv("DISPLAY").empty() && getEnv("WAYLAND_DISPLAY").empty())
		GTEST_SKIP() << "No display: run the render tests under xvfb-run (ctest does it when xvfb-run exists).";

	const auto fixtures = test::getTestAssetsPath("render_tests");
	const auto sceneFile = fixtures / "scenes" / (scene + ".owl");
	const auto reference = fixtures / "references" / backend / (getCaseStem(GetParam()) + ".png");
	const auto outDir = getOutputDir();
	std::filesystem::create_directories(outDir);
	const auto stem = std::format("{}.{}", getCaseStem(GetParam()), backend);
	const auto actualFile = outDir / (stem + ".actual.png");
	const auto diffFile = outDir / (stem + ".diff.png");
	const auto logFile = outDir / (stem + ".actual.log");
	std::filesystem::remove(diffFile);

	const auto qualityEnv = (quality.empty() ? std::string{} : std::format("OWL_QUALITY={} ", quality)) +
							(temporal ? std::string{"OWL_TEMPORAL_AA=1 "} : std::string{});
	const auto actual = captureScene(sceneFile, qualityEnv, backend, size, getWarmupFrames(scene), actualFile);
	ASSERT_TRUE(actual.valid) << "No capture written, log: " << logFile;
	ASSERT_EQ(actual.size.x(), size.x());
	ASSERT_EQ(actual.size.y(), size.y());

	if (!getEnv("OWL_RENDER_TESTS_UPDATE").empty()) {
		std::filesystem::create_directories(reference.parent_path());
		std::filesystem::copy_file(actualFile, reference, std::filesystem::copy_options::overwrite_existing);
		std::fputs(std::format("Reference updated: {}\n", reference.string()).c_str(), stdout);
		return;
	}
	const auto expected = renderer::decodeImageFile(reference, 4);
	ASSERT_TRUE(expected.valid) << "Missing reference " << reference
								<< " (regenerate with OWL_RENDER_TESTS_UPDATE=1), capture: " << actualFile;
	ASSERT_TRUE(expected.size.x() == actual.size.x() && expected.size.y() == actual.size.y())
			<< "Reference size differs: " << reference;
	constexpr ImageTolerance tolerance;
	const auto result = compareImages(actual.size, actual.pixels, expected.pixels, tolerance);
	if (!result.match)
		renderer::writeImagePng(diffFile, actual.size, test::render::flipRows(actual.size, result.diff));
	EXPECT_TRUE(result.match) << std::format("{:.3f} % of the pixels differ by more than {} (max {} %, largest {}); "
											 "capture: {}, diff: {}",
											 result.ratio * 100.0, tolerance.channel, tolerance.ratio * 100.0,
											 result.maxDifference, actualFile.string(), diffFile.string());
	if (result.match)
		std::filesystem::remove(actualFile);
#endif
}

// A craft at 2 km/s with the camera hanging from it, over a large world ball and by still blocks: after the same number
// of frames it stands where the still craft does, and its edges through the temporal anti-aliasing are the same.
namespace {
class FollowedCraft : public testing::TestWithParam<std::string> {};
}// namespace

TEST_P(FollowedCraft, convergesLikeAStillOne) {
#ifndef OWL_RUNNER_EXECUTABLE
	GTEST_SKIP() << "OwlRunner is not built (OWL_BUILD_NEST=OFF).";
#else
	if (GetParam() == "vulkan" && !exists(getVulkanIcd()))
		GTEST_SKIP() << "lavapipe not found (" << getVulkanIcd() << "); set OWL_RENDER_TESTS_VK_ICD.";
	if (getEnv("DISPLAY").empty() && getEnv("WAYLAND_DISPLAY").empty())
		GTEST_SKIP() << "No display: run the render tests under xvfb-run (ctest does it when xvfb-run exists).";
	const auto text = readText(test::getTestAssetsPath("render_tests") / "scenes" / "temporal_follow.owl");
	const auto folder = getOutputDir();
	std::filesystem::create_directories(folder);
	// The still craft waits where the moving one is captured, after 34 ticks of 33.33 m.
	const auto capture = [&](const bool iMoving) -> renderer::DecodedImage {
		auto scene = text;
		for (const std::string value: {"-1133.33333", "2000, 0, 0]"}) {
			const auto at = scene.find(value);
			EXPECT_NE(at, std::string::npos);
			if (!iMoving && at != std::string::npos)
				scene.replace(at, value.size(), value.front() == '-' ? "0" : "0, 0, 0]");
		}
		const auto stem = std::format("temporal_follow_{}.{}", iMoving ? "moving" : "still", GetParam());
		std::ofstream(folder / (stem + ".owl"), std::ios::binary) << scene;
		return captureScene(folder / (stem + ".owl"), "OWL_TEMPORAL_AA=1 ", GetParam(), g_captureSize, 30,
							folder / (stem + ".png"));
	};
	const auto moving = capture(true);
	const auto still = capture(false);
	ASSERT_TRUE(moving.valid && still.valid);
	ASSERT_EQ(moving.pixels.size(), still.pixels.size());
	// The part of the frame the hull and its pod fill; rows from the bottom of the image.
	const auto craftOf = [](const renderer::DecodedImage& iImage) -> std::vector<uint8_t> {
		std::vector<uint8_t> pixels;
		for (size_t row = g_captureSize.y() - 114; row < g_captureSize.y() - 70; ++row) {
			const auto* const start = iImage.pixels.data() + (row * g_captureSize.x() + 76) * 4;
			pixels.insert(pixels.end(), start, start + 128 * 4);
		}
		return pixels;
	};
	const auto result = compareImages({128, 44}, craftOf(moving), craftOf(still), {.channel = 24, .ratio = 0.001});
	EXPECT_TRUE(result.match) << std::format("{:.3f} % of the pixels differ, largest {}", result.ratio * 100.0,
											 result.maxDifference);
#endif
}

// The outline is drawn after the temporal resolve: it stands still from one frame to the next, whatever their jitter.
namespace {
class SteadyOutline : public testing::TestWithParam<std::string> {};
}// namespace

TEST_P(SteadyOutline, standsStillUnderTheJitter) {
#ifndef OWL_RUNNER_EXECUTABLE
	GTEST_SKIP() << "OwlRunner is not built (OWL_BUILD_NEST=OFF).";
#else
	if (GetParam() == "vulkan" && !exists(getVulkanIcd()))
		GTEST_SKIP() << "lavapipe not found (" << getVulkanIcd() << "); set OWL_RENDER_TESTS_VK_ICD.";
	if (getEnv("DISPLAY").empty() && getEnv("WAYLAND_DISPLAY").empty())
		GTEST_SKIP() << "No display: run the render tests under xvfb-run (ctest does it when xvfb-run exists).";
	const auto scene = test::getTestAssetsPath("render_tests") / "scenes" / "outline.owl";
	const auto folder = getOutputDir();
	std::filesystem::create_directories(folder);
	const auto capture = [&](const uint32_t iWarmup) -> renderer::DecodedImage {
		return captureScene(scene, "OWL_TEMPORAL_AA=1 ", GetParam(), g_captureSize, iWarmup,
							folder / std::format("steady_outline_{}.{}.png", iWarmup, GetParam()));
	};
	const auto first = capture(40);
	const auto second = capture(41);
	ASSERT_TRUE(first.valid && second.valid);
	ASSERT_EQ(first.pixels.size(), second.pixels.size());
	const auto result = compareImages(g_captureSize, second.pixels, first.pixels, {.channel = 24, .ratio = 0.0001});
	EXPECT_TRUE(result.match) << std::format("{} pixels differ, largest {}", result.differingPixels,
											 result.maxDifference);
#endif
}

// A planet turning under a still camera, a falling body the anchor: what stands on its ground goes past by about a pixel a
// frame, and is as sharp as on the same planet held at the angle of the capture.
namespace {
class TurningPlanet : public testing::TestWithParam<std::string> {};
}// namespace

TEST_P(TurningPlanet, isAsSharpAsAStillOne) {
#ifndef OWL_RUNNER_EXECUTABLE
	GTEST_SKIP() << "OwlRunner is not built (OWL_BUILD_NEST=OFF).";
#else
	if (GetParam() == "vulkan" && !exists(getVulkanIcd()))
		GTEST_SKIP() << "lavapipe not found (" << getVulkanIcd() << "); set OWL_RENDER_TESTS_VK_ICD.";
	if (getEnv("DISPLAY").empty() && getEnv("WAYLAND_DISPLAY").empty())
		GTEST_SKIP() << "No display: run the render tests under xvfb-run (ctest does it when xvfb-run exists).";
	const auto text = readText(test::getTestAssetsPath("render_tests") / "scenes" / "temporal_planet.owl");
	const auto folder = getOutputDir();
	std::filesystem::create_directories(folder);
	// The still planet waits at the angle the turning one is captured at, after 63 ticks of a turn in 120 s.
	const auto capture = [&](const bool iTurning) -> renderer::DecodedImage {
		auto scene = text;
		const std::string spin = "period: 120, angle: 0";
		const auto at = scene.find(spin);
		EXPECT_NE(at, std::string::npos);
		if (!iTurning && at != std::string::npos)
			scene.replace(at, spin.size(), "period: 1e15, angle: 3.15");
		const auto stem = std::format("temporal_planet_{}.{}", iTurning ? "turning" : "still", GetParam());
		std::ofstream(folder / (stem + ".owl"), std::ios::binary) << scene;
		return captureScene(folder / (stem + ".owl"), "OWL_TEMPORAL_AA=1 ", GetParam(), g_captureSize, 60,
							folder / (stem + ".png"));
	};
	const auto turning = capture(true);
	const auto still = capture(false);
	ASSERT_TRUE(turning.valid && still.valid);
	ASSERT_EQ(turning.pixels.size(), still.pixels.size());
	// Twice as many pixels differ when the history does not follow the planet.
	const auto result = compareImages(g_captureSize, turning.pixels, still.pixels, {.channel = 48, .ratio = 0.02});
	EXPECT_TRUE(result.match) << std::format("{:.3f} % of the pixels differ, largest {}", result.ratio * 100.0,
											 result.maxDifference);
#endif
}

INSTANTIATE_TEST_SUITE_P(TemporalAntiAliasing, TurningPlanet, testing::Values("vulkan", "opengl"),
						 [](const testing::TestParamInfo<std::string>& iInfo) -> std::string { return iInfo.param; });

INSTANTIATE_TEST_SUITE_P(TemporalAntiAliasing, SteadyOutline, testing::Values("vulkan", "opengl"),
						 [](const testing::TestParamInfo<std::string>& iInfo) -> std::string { return iInfo.param; });

INSTANTIATE_TEST_SUITE_P(TemporalAntiAliasing, FollowedCraft, testing::Values("vulkan", "opengl"),
						 [](const testing::TestParamInfo<std::string>& iInfo) -> std::string { return iInfo.param; });

INSTANTIATE_TEST_SUITE_P(
		Scenes, RenderImage,
		testing::Values(RenderCase{"sprites", "vulkan"}, RenderCase{"sprites", "opengl"}, RenderCase{"text", "vulkan"},
						RenderCase{"text", "opengl"}, RenderCase{"tilemap", "vulkan"}, RenderCase{"tilemap", "opengl"},
						RenderCase{"tilemap_opacity", "vulkan"}, RenderCase{"tilemap_opacity", "opengl"},
						RenderCase{"raycast", "vulkan"}, RenderCase{"raycast", "opengl"}, RenderCase{"voxel", "vulkan"},
						RenderCase{"voxel", "opengl"}, RenderCase{"mixed", "vulkan"}, RenderCase{"mixed", "opengl"},
						RenderCase{"stylemix", "vulkan"}, RenderCase{"stylemix", "opengl"},
						RenderCase{"isometric", "vulkan"}, RenderCase{"isometric", "opengl"}),
		[](const testing::TestParamInfo<RenderCase>& iInfo) -> std::string {
			return iInfo.param.scene + "_" + iInfo.param.backend;
		});

// Isometric buildings sliced per tile and vehicles at an integer zoom (pixel snapping), on a larger capture.
INSTANTIATE_TEST_SUITE_P(IsometricObjects, RenderImage,
						 testing::Values(RenderCase{"isometric_objects", "vulkan", {640, 360}},
										 RenderCase{"isometric_objects", "opengl", {640, 360}}),
						 [](const testing::TestParamInfo<RenderCase>& iInfo) -> std::string {
							 return std::format("{}_{}_{}x{}", iInfo.param.scene, iInfo.param.backend,
												iInfo.param.size.x(), iInfo.param.size.y());
						 });

// The isometric town of the Engine Demo: sloped terrain, roads along both axes, buildings, trees, vehicles and the
// 2D sky behind, under the town HUD. At night, the 2D lights light the buildings through their normal and depth
// atlases: a dim blue ambient, a warm street lamp and a cold light on the square.
INSTANTIATE_TEST_SUITE_P(IsometricTown, RenderImage,
						 testing::Values(RenderCase{"iso_town", "vulkan", {640, 360}},
										 RenderCase{"iso_town", "opengl", {640, 360}},
										 RenderCase{"iso_town_night", "vulkan", {640, 360}},
										 RenderCase{"iso_town_night", "opengl", {640, 360}}),
						 [](const testing::TestParamInfo<RenderCase>& iInfo) -> std::string {
							 return std::format("{}_{}_{}x{}", iInfo.param.scene, iInfo.param.backend,
												iInfo.param.size.x(), iInfo.param.size.y());
						 });

// The same HUD at three resolutions over a raycast scene (anchors, stretch and scale modes on screen), and over a voxel
// scene at the default one (the HUD composes with a 3D layer; the voxel frame is the slowest under llvmpipe).
INSTANTIATE_TEST_SUITE_P(Hud, RenderImage,
						 testing::Values(RenderCase{"hud_raycast", "vulkan"}, RenderCase{"hud_raycast", "opengl"},
										 RenderCase{"hud_raycast", "vulkan", {480, 270}},
										 RenderCase{"hud_raycast", "opengl", {480, 270}},
										 RenderCase{"hud_raycast", "vulkan", {240, 240}},
										 RenderCase{"hud_raycast", "opengl", {240, 240}},
										 RenderCase{"hud_voxel", "vulkan"}, RenderCase{"hud_voxel", "opengl"}),
						 [](const testing::TestParamInfo<RenderCase>& iInfo) -> std::string {
							 return std::format("{}_{}_{}x{}", iInfo.param.scene, iInfo.param.backend,
												iInfo.param.size.x(), iInfo.param.size.y());
						 });

// Windows over a 2D scene: title bars, layouts (column, grid), overlapping windows covering each other, content
// and panels clipped by the scissor, a window clamped into the screen; at a scale of 1 and of 1.5.
INSTANTIATE_TEST_SUITE_P(HudWindows, RenderImage,
						 testing::Values(RenderCase{"hud_windows", "vulkan"}, RenderCase{"hud_windows", "opengl"},
										 RenderCase{"hud_windows", "vulkan", {480, 270}},
										 RenderCase{"hud_windows", "opengl", {480, 270}}),
						 [](const testing::TestParamInfo<RenderCase>& iInfo) -> std::string {
							 return std::format("{}_{}_{}x{}", iInfo.param.scene, iInfo.param.backend,
												iInfo.param.size.x(), iInfo.param.size.y());
						 });

// Widgets pinned to the world by their `UiRect` follow: a label over a block, a tag on a point of a child of a turned
// arm (in its frame), a marker clamped to the right edge towards a far point and one hidden off screen.
INSTANTIATE_TEST_SUITE_P(HudFollow, RenderImage,
						 testing::Values(RenderCase{"hud_follow", "vulkan"}, RenderCase{"hud_follow", "opengl"}),
						 [](const testing::TestParamInfo<RenderCase>& iInfo) -> std::string {
							 return iInfo.param.scene + "_" + iInfo.param.backend;
						 });

// A render target camera 45 million kilometres from the floating origin, its two blocks a few metres from it: drawn
// relative to its own eye, they stand where they do in the near view above, not on the float step of that distance.
INSTANTIATE_TEST_SUITE_P(FarRenderTarget, RenderImage,
						 testing::Values(RenderCase{"far_render_target", "vulkan"},
										 RenderCase{"far_render_target", "opengl"}),
						 [](const testing::TestParamInfo<RenderCase>& iInfo) -> std::string {
							 return iInfo.param.scene + "_" + iInfo.param.backend;
						 });

// A camera render target shown by a `UiImage`, the right way up (the red block top left, the blue one at the bottom,
// as in the main view), and a needle turned by 45 degrees about its left end, its tip turning with it.
INSTANTIATE_TEST_SUITE_P(HudRenderTarget, RenderImage,
						 testing::Values(RenderCase{"hud_render_target", "vulkan"},
										 RenderCase{"hud_render_target", "opengl"}),
						 [](const testing::TestParamInfo<RenderCase>& iInfo) -> std::string {
							 return iInfo.param.scene + "_" + iInfo.param.backend;
						 });

// A scroll view of buttons (placed by a column layout, scrolled by 40, with its bar) beside a list of 40 rows (row 5
// selected, scrolled by 66): the content cut by the scissor, the rows in view only; at a scale of 1 and of 1.5.
INSTANTIATE_TEST_SUITE_P(HudScroll, RenderImage,
						 testing::Values(RenderCase{"hud_scroll", "vulkan"}, RenderCase{"hud_scroll", "opengl"},
										 RenderCase{"hud_scroll", "vulkan", {480, 270}},
										 RenderCase{"hud_scroll", "opengl", {480, 270}}),
						 [](const testing::TestParamInfo<RenderCase>& iInfo) -> std::string {
							 return std::format("{}_{}_{}x{}", iInfo.param.scene, iInfo.param.backend,
												iInfo.param.size.x(), iInfo.param.size.y());
						 });

// The 2D lights: a dim blue ambient (night), a warm point light and a cold spot light, both casting soft shadows of
// two sprites, over a normal-mapped brick floor; the green marker is unlit and keeps its colour. The tilemap scene at
// dusk with a campfire: tilemaps take the same lights.
INSTANTIATE_TEST_SUITE_P(Lights2D, RenderImage,
						 testing::Values(RenderCase{"lights2d", "vulkan"}, RenderCase{"lights2d", "opengl"},
										 RenderCase{"tilemap_lit", "vulkan"}, RenderCase{"tilemap_lit", "opengl"}),
						 [](const testing::TestParamInfo<RenderCase>& iInfo) -> std::string {
							 return iInfo.param.scene + "_" + iInfo.param.backend;
						 });

// Draw order across primitive types: quads, circles and text at interleaved depths cover each other by their world z
// (a quad stored last but lowest goes under the others), not by their type.
INSTANTIATE_TEST_SUITE_P(DrawOrder, RenderImage,
						 testing::Values(RenderCase{"draworder", "vulkan"}, RenderCase{"draworder", "opengl"}),
						 [](const testing::TestParamInfo<RenderCase>& iInfo) -> std::string {
							 return iInfo.param.scene + "_" + iInfo.param.backend;
						 });

// Keyboard and gamepad focus: the button flagged `initial` takes it when the scene plays and is framed in gold, among
// two other buttons and a slider; at a scale of 1 and of 1.5.
INSTANTIATE_TEST_SUITE_P(HudFocus, RenderImage,
						 testing::Values(RenderCase{"hud_focus", "vulkan"}, RenderCase{"hud_focus", "opengl"},
										 RenderCase{"hud_focus", "vulkan", {480, 270}},
										 RenderCase{"hud_focus", "opengl", {480, 270}}),
						 [](const testing::TestParamInfo<RenderCase>& iInfo) -> std::string {
							 return std::format("{}_{}_{}x{}", iInfo.param.scene, iInfo.param.backend,
												iInfo.param.size.x(), iInfo.param.size.y());
						 });

// Radio buttons over flat and rounded panels and buttons: the circle and its mark over the shape, the border of the box
// drawn around the circle.
INSTANTIATE_TEST_SUITE_P(HudRadio, RenderImage,
						 testing::Values(RenderCase{"hud_radio", "vulkan"}, RenderCase{"hud_radio", "opengl"}),
						 [](const testing::TestParamInfo<RenderCase>& iInfo) -> std::string {
							 return std::format("{}_{}", iInfo.param.scene, iInfo.param.backend);
						 });

// HUD text under a shrinking scale mode (reference 1280x720 shown at 480x270): the glyphs keep a legible height (the
// text scale floor) and are smoothed by the supersampled MSDF coverage.
INSTANTIATE_TEST_SUITE_P(HudText, RenderImage,
						 testing::Values(RenderCase{"hud_text", "vulkan", {480, 270}},
										 RenderCase{"hud_text", "opengl", {480, 270}}),
						 [](const testing::TestParamInfo<RenderCase>& iInfo) -> std::string {
							 return std::format("{}_{}_{}x{}", iInfo.param.scene, iInfo.param.backend,
												iInfo.param.size.x(), iInfo.param.size.y());
						 });

// Outlined and boxed HUD text on a light background: the outline is the glyph grown by its signed distance in the same
// draw, the box a quad behind the text block.
INSTANTIATE_TEST_SUITE_P(HudTextOutline, RenderImage,
						 testing::Values(RenderCase{"hud_text_outline", "vulkan", {640, 360}},
										 RenderCase{"hud_text_outline", "opengl", {640, 360}}),
						 [](const testing::TestParamInfo<RenderCase>& iInfo) -> std::string {
							 return std::format("{}_{}_{}x{}", iInfo.param.scene, iInfo.param.backend,
												iInfo.param.size.x(), iInfo.param.size.y());
						 });

// Large outlined HUD text (48 and 64 px, 3 and 4 px outlines): smooth edges and a smooth outline band at any size.
INSTANTIATE_TEST_SUITE_P(HudTextLarge, RenderImage,
						 testing::Values(RenderCase{"hud_text_large", "vulkan", {640, 360}},
										 RenderCase{"hud_text_large", "opengl", {640, 360}}),
						 [](const testing::TestParamInfo<RenderCase>& iInfo) -> std::string {
							 return std::format("{}_{}_{}x{}", iInfo.param.scene, iInfo.param.backend,
												iInfo.param.size.x(), iInfo.param.size.y());
						 });

// Static meshes of the mesh layer: a glTF cube with its embedded base-colour texture, the same cube tinted, a ground slab
// and a blended cube drawn after them; in low quality at a render scale, in ultra quality multisampled (4 samples).
INSTANTIATE_TEST_SUITE_P(Mesh, RenderImage,
						 testing::Values(RenderCase{"mesh", "vulkan"}, RenderCase{"mesh", "opengl"},
										 RenderCase{"mesh", "vulkan", g_captureSize, "low"},
										 RenderCase{"mesh", "opengl", g_captureSize, "low"},
										 RenderCase{"mesh", "vulkan", g_captureSize, "ultra"},
										 RenderCase{"mesh", "opengl", g_captureSize, "ultra"}),
						 [](const testing::TestParamInfo<RenderCase>& iInfo) -> std::string {
							 return iInfo.param.scene + (iInfo.param.quality.empty() ? "" : "_" + iInfo.param.quality) +
									"_" + iInfo.param.backend;
						 });

// Decals projected through a box onto a floor (a hazard sign) and onto a pillar (a red tint), by the scene depth.
INSTANTIATE_TEST_SUITE_P(Decals, RenderImage,
						 testing::Values(RenderCase{"decal", "vulkan"}, RenderCase{"decal", "opengl"}),
						 [](const testing::TestParamInfo<RenderCase>& iInfo) -> std::string {
							 return iInfo.param.scene + "_" + iInfo.param.backend;
						 });

// Actors of a depth-sorted walk area, drawn flat in depth: the orange cube, nearer, hides all of the blue one although
// their volumes cross; the green cube of the pixel-art layer (180 texels high, outlined) hides the full-resolution
// white one behind it.
INSTANTIATE_TEST_SUITE_P(WalkActors, RenderImage,
						 testing::Values(RenderCase{"walk_actors", "vulkan", {640, 360}},
										 RenderCase{"walk_actors", "opengl", {640, 360}}),
						 [](const testing::TestParamInfo<RenderCase>& iInfo) -> std::string {
							 return std::format("{}_{}_{}x{}", iInfo.param.scene, iInfo.param.backend,
												iInfo.param.size.x(), iInfo.param.size.y());
						 });

// Skinned meshes of the mesh layer: an arm in its bind pose, the same arm held bent by its `Animator`, and a cube snapped
// on the socket at the tip of the bent arm.
INSTANTIATE_TEST_SUITE_P(Skinned, RenderImage,
						 testing::Values(RenderCase{"skinned", "vulkan"}, RenderCase{"skinned", "opengl"}),
						 [](const testing::TestParamInfo<RenderCase>& iInfo) -> std::string {
							 return iInfo.param.scene + "_" + iInfo.param.backend;
						 });

// An assembly of six cubes merged into one draw per material and tint, drawn from the transform of its root; eighteen
// identical assemblies far away drawn as impostors, cards of one atlas captured from 24 directions, in one draw; five
// cubes bare, warm, hot, sooty and frosted (`PartLook`), merged above and drawn one by one below, with the same look;
// craft of four cubes bare, with one hot cube, glowing, sooty and frosted, merged on the top row and drawn as impostor
// cards on the two others, a card having the mean look of its parts;
// the plasma glow of four craft (`PlasmaGlow`): a shield and its cabin from the side, a sphere from the front, a cube
// from behind, and a cube half hidden by a wall.
INSTANTIATE_TEST_SUITE_P(Assembly, RenderImage,
						 testing::Values(RenderCase{"assembly_merged", "vulkan"},
										 RenderCase{"assembly_merged", "opengl"},
										 RenderCase{"assembly_impostors", "vulkan", {640, 360}},
										 RenderCase{"assembly_impostors", "opengl", {640, 360}},
										 RenderCase{"assembly_impostor_looks", "vulkan", {640, 360}, "medium"},
										 RenderCase{"assembly_impostor_looks", "opengl", {640, 360}, "medium"},
										 RenderCase{"part_looks", "vulkan"}, RenderCase{"part_looks", "opengl"},
										 RenderCase{"plasma_glow", "vulkan"}, RenderCase{"plasma_glow", "opengl"}),
						 [](const testing::TestParamInfo<RenderCase>& iInfo) -> std::string {
							 return iInfo.param.scene + "_" + iInfo.param.backend;
						 });

// What a first-person walker aims at is outlined: in full where it shows, dimmed behind the crate in front of it.
INSTANTIATE_TEST_SUITE_P(Outline, RenderImage,
						 testing::Values(RenderCase{"outline", "vulkan"}, RenderCase{"outline", "opengl"}),
						 [](const testing::TestParamInfo<RenderCase>& iInfo) -> std::string {
							 return iInfo.param.scene + "_" + iInfo.param.backend;
						 });

// Billboard sprites of the raycaster drawn on the GPU in one instanced call, sorted far to near on the GPU, a sprite
// cut by a wall edge and two overlapping lamps.
INSTANTIATE_TEST_SUITE_P(RaycastSprites, RenderImage,
						 testing::Values(RenderCase{"raycast_sprites", "vulkan"},
										 RenderCase{"raycast_sprites", "opengl"}),
						 [](const testing::TestParamInfo<RenderCase>& iInfo) -> std::string {
							 return iInfo.param.scene + "_" + iInfo.param.backend;
						 });

// Occlusion culling of the mesh layer: a wall hides a row of cubes, one cube is half behind it; the capture must match
// the same scene drawn without occlusion (the reference).
INSTANTIATE_TEST_SUITE_P(Occlusion, RenderImage,
						 testing::Values(RenderCase{"occlusion", "vulkan"}, RenderCase{"occlusion", "opengl"}),
						 [](const testing::TestParamInfo<RenderCase>& iInfo) -> std::string {
							 return iInfo.param.scene + "_" + iInfo.param.backend;
						 });

// GPU particles over a mesh layer: additive fire, alpha-blended smoke sorted on the GPU, sparks with ribbon trails, the
// emissive ones blooming; smoke lit by the sun casting its shadow on the ground, a volume of fog casting its own; then 2D particles over a sprite with a
// trail behind a moving circle; then lens flares of the sun and a lamp, a second lamp hidden behind a wall that does
// not flare.
INSTANTIATE_TEST_SUITE_P(Particles, RenderImage,
						 testing::Values(RenderCase{"particles", "vulkan"}, RenderCase{"particles", "opengl"},
										 RenderCase{"particles_2d", "vulkan"}, RenderCase{"particles_2d", "opengl"},
										 RenderCase{"particles_soft", "vulkan"}, RenderCase{"particles_soft", "opengl"},
										 RenderCase{"particles_lit", "vulkan"}, RenderCase{"particles_lit", "opengl"},
										 RenderCase{"volume", "vulkan"}, RenderCase{"volume", "opengl"},
										 RenderCase{"lens_flare", "vulkan"}, RenderCase{"lens_flare", "opengl"}),
						 [](const testing::TestParamInfo<RenderCase>& iInfo) -> std::string {
							 return iInfo.param.scene + "_" + iInfo.param.backend;
						 });

namespace {

// One picking check: a scene, a backend and the entity expected under each pixel of the capture.
struct PickCase {
	// Scene file stem in `test/unit/test_helper/assets/render_tests/scenes`.
	std::string scene;
	// Backend name passed to `OwlRunner --backend`.
	std::string backend;
	// Pixels from the top left of the capture, with the tag of the entity drawn there (`none` for the background).
	std::vector<std::pair<math::vec2ui, std::string>> picks;
};

[[maybe_unused]] void PrintTo(const PickCase& iCase, std::ostream* oStream) {
	*oStream << iCase.scene << " on " << iCase.backend;
}

class RenderPick : public testing::TestWithParam<PickCase> {};

}// namespace

// The lights of the mesh layer: a directional sun casting two shadow cascades (the blended cube casts none), a red point
// light and a blue spot light.
INSTANTIATE_TEST_SUITE_P(Lights, RenderImage,
						 testing::Values(RenderCase{"lights", "vulkan"}, RenderCase{"lights", "opengl"}),
						 [](const testing::TestParamInfo<RenderCase>& iInfo) -> std::string {
							 return iInfo.param.scene + "_" + iInfo.param.backend;
						 });

// Area lights of the mesh layer on a glossy floor: a warm rectangle and a cool disc, both casting soft cube shadows,
// and a small green sphere light without shadow.
INSTANTIATE_TEST_SUITE_P(AreaLights, RenderImage,
						 testing::Values(RenderCase{"area_lights", "vulkan"}, RenderCase{"area_lights", "opengl"}),
						 [](const testing::TestParamInfo<RenderCase>& iInfo) -> std::string {
							 return iInfo.param.scene + "_" + iInfo.param.backend;
						 });

// A box reflection probe over a glossy floor: a chrome sphere mirrors the floor, the crate and the spheres around it
// with parallax, the gold and plastic spheres and the floor take the probe in their specular.
INSTANTIATE_TEST_SUITE_P(ReflectionProbes, RenderImage,
						 testing::Values(RenderCase{"reflection_probes", "vulkan"},
										 RenderCase{"reflection_probes", "opengl"}),
						 [](const testing::TestParamInfo<RenderCase>& iInfo) -> std::string {
							 return iInfo.param.scene + "_" + iInfo.param.backend;
						 });

// The probe scene through a lens: depth of field focused on the chrome sphere, chromatic aberration towards the edges
// and a film grain.
INSTANTIATE_TEST_SUITE_P(LensEffects, RenderImage,
						 testing::Values(RenderCase{"lens_effects", "vulkan"}, RenderCase{"lens_effects", "opengl"}),
						 [](const testing::TestParamInfo<RenderCase>& iInfo) -> std::string {
							 return iInfo.param.scene + "_" + iInfo.param.backend;
						 });

// The mesh scene through the post-process anti-aliasing (FXAA): the edges of the crates and the ground blend with
// what is behind them.
INSTANTIATE_TEST_SUITE_P(AntiAliasing, RenderImage,
						 testing::Values(RenderCase{"antialiasing", "vulkan"}, RenderCase{"antialiasing", "opengl"}),
						 [](const testing::TestParamInfo<RenderCase>& iInfo) -> std::string {
							 return iInfo.param.scene + "_" + iInfo.param.backend;
						 });

// The scene of the anti-aliasing case through the temporal anti-aliasing, settled over 60 frames of a jittered
// projection: the edges blend as a supersampled image would; at the render scale of `low` the history at the frame
// size accumulates the samples of the half-size layer (the upscaler).
INSTANTIATE_TEST_SUITE_P(TemporalAntiAliasing, RenderImage,
						 testing::Values(RenderCase{"temporal_aa", "vulkan", g_captureSize, "", true},
										 RenderCase{"temporal_aa", "opengl", g_captureSize, "", true},
										 RenderCase{"temporal_aa", "vulkan", g_captureSize, "low", true},
										 RenderCase{"temporal_aa", "opengl", g_captureSize, "low", true}),
						 [](const testing::TestParamInfo<RenderCase>& iInfo) -> std::string {
							 return iInfo.param.scene + (iInfo.param.quality.empty() ? "" : "_" + iInfo.param.quality) +
									"_" + iInfo.param.backend;
						 });

// The lights scene moved 2^20 m away on x and z: camera-relative rendering keeps the meshes, lights and shadows as
// precise as at the origin (the uploaded matrices never hold the far-away translation).
INSTANTIATE_TEST_SUITE_P(FarOrigin, RenderImage,
						 testing::Values(RenderCase{"far_origin", "vulkan"}, RenderCase{"far_origin", "opengl"}),
						 [](const testing::TestParamInfo<RenderCase>& iInfo) -> std::string {
							 return iInfo.param.scene + "_" + iInfo.param.backend;
						 });

// World and local polylines 2^20 m from the origin: a square drawn two pixels wide over the left crate and an arch of
// world width on the right; a projection given in the wrong clip space would mirror them. A square of a mesh layer in
// front of a planet layer, over the planet and the sky. Both at half the render scale (low) and at four samples
// (ultra): the lines are drawn after the composite, whole.
INSTANTIATE_TEST_SUITE_P(Polyline, RenderImage,
						 testing::Values(RenderCase{"polyline", "vulkan"}, RenderCase{"polyline", "opengl"},
										 RenderCase{"polyline", "vulkan", g_captureSize, "low"},
										 RenderCase{"polyline", "opengl", g_captureSize, "low"},
										 RenderCase{"polyline", "vulkan", g_captureSize, "ultra"},
										 RenderCase{"polyline", "opengl", g_captureSize, "ultra"},
										 RenderCase{"polyline_planet", "vulkan"},
										 RenderCase{"polyline_planet", "opengl"},
										 RenderCase{"polyline_planet", "vulkan", g_captureSize, "low"},
										 RenderCase{"polyline_planet", "opengl", g_captureSize, "low"},
										 RenderCase{"polyline_planet", "vulkan", g_captureSize, "ultra"},
										 RenderCase{"polyline_planet", "opengl", g_captureSize, "ultra"}),
						 [](const testing::TestParamInfo<RenderCase>& iInfo) -> std::string {
							 return iInfo.param.scene + (iInfo.param.quality.empty() ? "" : "_" + iInfo.param.quality) +
									"_" + iInfo.param.backend;
						 });

// A map camera with a near plane of 1 km: a ring 1e9 m away, cubes 8e10 and 6e11 m away and rings 1e11 and 1e12 m
// away all draw, at the width they are given.
INSTANTIATE_TEST_SUITE_P(FarDepth, RenderImage,
						 testing::Values(RenderCase{"far_depth", "vulkan"}, RenderCase{"far_depth", "opengl"}),
						 [](const testing::TestParamInfo<RenderCase>& iInfo) -> std::string {
							 return iInfo.param.scene + "_" + iInfo.param.backend;
						 });

// PBR materials under an HDR environment: gold, plastic, rough steel, clearcoat paint, an emissive and a toon sphere,
// the environment drawn as the sky, the PBR Neutral tone mapping.
INSTANTIATE_TEST_SUITE_P(Pbr, RenderImage, testing::Values(RenderCase{"pbr", "vulkan"}, RenderCase{"pbr", "opengl"}),
						 [](const testing::TestParamInfo<RenderCase>& iInfo) -> std::string {
							 return iInfo.param.scene + "_" + iInfo.param.backend;
						 });

// The entity-id attachment the editor picks in: the 3D layers write the id of every mesh and voxel world they draw.
TEST_P(RenderPick, entityUnderEachPixel) {
#ifndef OWL_RUNNER_EXECUTABLE
	GTEST_SKIP() << "OwlRunner is not built (OWL_BUILD_NEST=OFF).";
#else
	const auto& [scene, backend, picks] = GetParam();
	if (backend == "vulkan" && !exists(getVulkanIcd()))
		GTEST_SKIP() << "lavapipe not found (" << getVulkanIcd() << "); set OWL_RENDER_TESTS_VK_ICD.";
	if (getEnv("DISPLAY").empty() && getEnv("WAYLAND_DISPLAY").empty())
		GTEST_SKIP() << "No display: run the render tests under xvfb-run (ctest does it when xvfb-run exists).";
	const auto fixtures = test::getTestAssetsPath("render_tests");
	const auto outDir = getOutputDir();
	std::filesystem::create_directories(outDir);
	const auto stem = std::format("{}.{}.pick", scene, backend);
	const auto captureFile = outDir / (stem + ".png");
	const auto logFile = outDir / (stem + ".log");
	std::string pickArgs;
	for (const auto& [pixel, tag]: picks) pickArgs += std::format(" --pick {},{}", pixel.x(), pixel.y());
	const auto command = std::format(
			R"(env -u OWL_OPENGL_SHADERS {} "{}" --frame-bench "{}" --project "{}" )"
			R"(--assets "{}" --backend {} --frames 2 --warmup {} --size {}x{} --validation )"
			R"(--capture "{}"{} > "{}" 2>&1)",
			getDriverEnvironment(backend), OWL_RUNNER_EXECUTABLE, (fixtures / "scenes" / (scene + ".owl")).string(),
			(test::getRootPath() / "engine_demo").string(), fixtures.string(), backend, getWarmupFrames(scene),
			g_captureSize.x(), g_captureSize.y(), captureFile.string(), pickArgs, logFile.string());
	// NOLINTNEXTLINE(bugprone-command-processor) The runner must run in its own process (one GPU context).
	const int status = std::system(command.c_str());
	const auto log = readText(logFile);
	ASSERT_EQ(status, 0) << "OwlRunner failed, log: " << logFile << "\n" << getLogTail(log);
	EXPECT_EQ(log.find("VUID-"), std::string::npos) << "Vulkan validation messages, log: " << logFile;
	EXPECT_EQ(log.find("SYNC-HAZARD"), std::string::npos) << "Vulkan synchronization hazards, log: " << logFile;
	for (const auto& [pixel, tag]: picks)
		EXPECT_NE(log.find(std::format("FrameBench: Pick {},{} -> {}.", pixel.x(), pixel.y(), tag)), std::string::npos)
				<< "Pixel " << pixel.x() << "," << pixel.y() << " should pick " << tag << ", log: " << logFile;
	std::filesystem::remove(captureFile);
#endif
}

INSTANTIATE_TEST_SUITE_P(
		Picking, RenderPick,
		testing::Values(
				PickCase{"mesh",
						 "vulkan",
						 {{{95, 80}, "TexturedCrate"},
						  {{160, 95}, "GlassCrate"},
						  {{215, 85}, "TintedCrate"},
						  {{40, 165}, "Ground"},
						  {{160, 10}, "none"}}},
				PickCase{"mesh",
						 "opengl",
						 {{{95, 80}, "TexturedCrate"},
						  {{160, 95}, "GlassCrate"},
						  {{215, 85}, "TintedCrate"},
						  {{40, 165}, "Ground"},
						  {{160, 10}, "none"}}},
				PickCase{"assembly_merged",
						 "vulkan",
						 {{{110, 100}, "PartLeft"}, {{160, 50}, "PartTop"}, {{10, 10}, "none"}}},
				PickCase{"assembly_merged",
						 "opengl",
						 {{{110, 100}, "PartLeft"}, {{160, 50}, "PartTop"}, {{10, 10}, "none"}}},
				PickCase{"assembly_impostors", "vulkan", {{{104, 67}, "Far20"}, {{5, 5}, "none"}}},
				PickCase{"assembly_impostors", "opengl", {{{104, 67}, "Far20"}, {{5, 5}, "none"}}},
				PickCase{"voxel", "vulkan", {{{160, 150}, "ProceduralTerrain"}, {{160, 5}, "none"}}},
				PickCase{"voxel", "opengl", {{{160, 150}, "ProceduralTerrain"}, {{160, 5}, "none"}}},
				PickCase{"planet_orbit", "vulkan", {{{160, 90}, "Planet"}, {{47, 28}, "Moon"}, {{5, 175}, "none"}}},
				PickCase{"planet_orbit", "opengl", {{{160, 90}, "Planet"}, {{47, 28}, "Moon"}, {{5, 175}, "none"}}}),
		[](const testing::TestParamInfo<PickCase>& iInfo) -> std::string {
			return iInfo.param.scene + "_" + iInfo.param.backend;
		});

// Planets of a planet layer: from orbit, the terrain of a PCG graph under its atmosphere and a moon far away drawn in
// scaled space; from the ground, the horizon under the sky of the same atmosphere, and with geomorphing (the colour-ramp
// surface block of the mesh shader, the vertices moved toward the coarser level); the layered ground fading into the
// colour of the sky with the distance (aerial perspective); the night side of the orbit view glowing with its lights;
// the sea of the ground view drawn as water, under the aerial perspective; cubes scattered on the ground of the
// ground view by a rule, drawn by the mesh layer, and the same ones drawn as impostor cards past 40 m; cubes on the
// grass of a layered ground that takes their colour past the last of them; the atmosphere lit by its referenced sun
// beside a brighter fill light;
// the layers and the sea of the ground view against the sun, each with its own roughness; the rock and the grass of the
// layered view relieved by a normal map in a low sun; the orbit view under a filtered Environment image with a sun
// disc and stars drawn at the resolution of the screen; the ground seen through a continuous atmosphere from just below
// the top of the shell; grey blocks, a long wall, a translucent cube and scattered cubes up to 10 km away on a grey
// ground, fading into the air of the planet as the ground at their foot; the sea of the ground view with waves and
// foamy shores, a lava river glowing across the land; the same ground under the sea of a seabed, the floor in relief
// fading into the fog of the water, the surface above; the open sea over a seabed around an islet, its deep chunks
// drawn as patches beside those of the shore; a small body of three joined spheres with airless ground layers;
// volumetric clouds over a hill that hides those behind it; two planets in scaled space each lit from where a white
// star stands for it, a red star above adding its light to the air; a planet seen from orbit with an image laid over
// its ground (an overlay); a ringed planet whose ring shadows its ground and lies in its shadow.
INSTANTIATE_TEST_SUITE_P(
		Planets, RenderImage,
		testing::Values(RenderCase{"planet_orbit", "vulkan"}, RenderCase{"planet_orbit", "opengl"},
						RenderCase{"planet_surface", "vulkan"}, RenderCase{"planet_surface", "opengl"},
						RenderCase{"planet_layers", "vulkan"}, RenderCase{"planet_layers", "opengl"},
						RenderCase{"planet_shells", "vulkan"}, RenderCase{"planet_shells", "opengl"},
						RenderCase{"planet_clouds", "vulkan"}, RenderCase{"planet_clouds", "opengl"},
						RenderCase{"planet_geomorph", "vulkan"}, RenderCase{"planet_geomorph", "opengl"},
						RenderCase{"planet_aerial", "vulkan"}, RenderCase{"planet_aerial", "opengl"},
						RenderCase{"planet_night", "vulkan"}, RenderCase{"planet_night", "opengl"},
						RenderCase{"planet_overlay", "vulkan"}, RenderCase{"planet_overlay", "opengl"},
						RenderCase{"planet_rings", "vulkan"}, RenderCase{"planet_rings", "opengl"},
						RenderCase{"planet_ocean", "vulkan"}, RenderCase{"planet_ocean", "opengl"},
						RenderCase{"planet_scatter", "vulkan"}, RenderCase{"planet_scatter", "opengl"},
						RenderCase{"planet_scatter_shadows", "vulkan"}, RenderCase{"planet_scatter_shadows", "opengl"},
						RenderCase{"planet_scatter_impostors", "vulkan"},
						RenderCase{"planet_scatter_impostors", "opengl"}, RenderCase{"debris_ring", "vulkan"},
						RenderCase{"debris_ring", "opengl"}, RenderCase{"debris_wakes", "vulkan"},
						RenderCase{"debris_wakes", "opengl"}, RenderCase{"planet_sun", "vulkan"},
						RenderCase{"planet_sun", "opengl"}, RenderCase{"planet_roughness", "vulkan"},
						RenderCase{"planet_roughness", "opengl"}, RenderCase{"planet_normals", "vulkan"},
						RenderCase{"planet_normals", "opengl"}, RenderCase{"planet_sky", "vulkan"},
						RenderCase{"planet_sky", "opengl"}, RenderCase{"planet_continuous", "vulkan"},
						RenderCase{"planet_continuous", "opengl"}, RenderCase{"planet_liquids", "vulkan"},
						RenderCase{"planet_liquids", "opengl"}, RenderCase{"planet_liquid_matters", "vulkan"},
						RenderCase{"planet_liquid_matters", "opengl"}, RenderCase{"planet_liquid_scene", "vulkan"},
						RenderCase{"planet_liquid_scene", "opengl"}, RenderCase{"planet_underwater", "vulkan"},
						RenderCase{"planet_underwater", "opengl"}, RenderCase{"planet_biomes", "vulkan"},
						RenderCase{"planet_biomes", "opengl"}, RenderCase{"planet_freeshape", "vulkan"},
						RenderCase{"planet_freeshape", "opengl"}, RenderCase{"planet_stars", "vulkan"},
						RenderCase{"planet_stars", "opengl"}, RenderCase{"planet_open_sea", "vulkan"},
						RenderCase{"planet_open_sea", "opengl"}, RenderCase{"planet_scatter_cover", "vulkan"},
						RenderCase{"planet_scatter_cover", "opengl"}, RenderCase{"planet_veil", "vulkan"},
						RenderCase{"planet_veil", "opengl"}),
		[](const testing::TestParamInfo<RenderCase>& iInfo) -> std::string {
			return iInfo.param.scene + "_" + iInfo.param.backend;
		});

// The planet of the orbit view behind a crate of the mesh layer, the planet layer drawn after it: at one sample (high
// quality) and at four (ultra), both 3D layers multisampled and composited one after the other.
INSTANTIATE_TEST_SUITE_P(PlanetMsaa, RenderImage,
						 testing::Values(RenderCase{"planet_msaa", "vulkan"}, RenderCase{"planet_msaa", "opengl"},
										 RenderCase{"planet_msaa", "vulkan", g_captureSize, "ultra"},
										 RenderCase{"planet_msaa", "opengl", g_captureSize, "ultra"}),
						 [](const testing::TestParamInfo<RenderCase>& iInfo) -> std::string {
							 return iInfo.param.scene + (iInfo.param.quality.empty() ? "" : "_" + iInfo.param.quality) +
									"_" + iInfo.param.backend;
						 });

// The planet of the orbit view and its sky at a render scale of one half (low quality): the layers are drawn small and
// composited, the sky above the horizon with them; the open sea there, drawn opaque with the ground.
INSTANTIATE_TEST_SUITE_P(PlanetScaled, RenderImage,
						 testing::Values(RenderCase{"planet_msaa", "vulkan", g_captureSize, "low"},
										 RenderCase{"planet_msaa", "opengl", g_captureSize, "low"},
										 RenderCase{"planet_open_sea", "vulkan", g_captureSize, "low"},
										 RenderCase{"planet_open_sea", "opengl", g_captureSize, "low"}),
						 [](const testing::TestParamInfo<RenderCase>& iInfo) -> std::string {
							 return iInfo.param.scene + "_" + iInfo.param.quality + "_" + iInfo.param.backend;
						 });

// From the shadow of a planet that casts eclipses, the star behind it gives no flare; a second star beside it does.
INSTANTIATE_TEST_SUITE_P(PlanetFlare, RenderImage,
						 testing::Values(RenderCase{"planet_flare", "vulkan"}, RenderCase{"planet_flare", "opengl"}),
						 [](const testing::TestParamInfo<RenderCase>& iInfo) -> std::string {
							 return iInfo.param.scene + "_" + iInfo.param.backend;
						 });

// The volumetric clouds of the cloud view marched at the frame size into a multisampled planet layer (ultra), and at a
// quarter of it into a layer at half the render scale (low): the hill hides the clouds behind it in both.
INSTANTIATE_TEST_SUITE_P(PlanetCloudQuality, RenderImage,
						 testing::Values(RenderCase{"planet_clouds", "vulkan", g_captureSize, "ultra"},
										 RenderCase{"planet_clouds", "opengl", g_captureSize, "ultra"},
										 RenderCase{"planet_clouds", "vulkan", g_captureSize, "low"},
										 RenderCase{"planet_clouds", "opengl", g_captureSize, "low"}),
						 [](const testing::TestParamInfo<RenderCase>& iInfo) -> std::string {
							 return iInfo.param.scene + "_" + iInfo.param.quality + "_" + iInfo.param.backend;
						 });

// Translucent meshes of a layer of their own over a ground and a crate of the layer before, at four samples (ultra) and
// at half the render scale (low): they show over the sky and the crate, and the ground hides what sinks into it; a cube
// of a layer after them stays seen through a translucent box in front of it.
INSTANTIATE_TEST_SUITE_P(BlendedLayer, RenderImage,
						 testing::Values(RenderCase{"blended_layer", "vulkan", g_captureSize, "ultra"},
										 RenderCase{"blended_layer", "opengl", g_captureSize, "ultra"},
										 RenderCase{"blended_layer", "vulkan", g_captureSize, "low"},
										 RenderCase{"blended_layer", "opengl", g_captureSize, "low"}),
						 [](const testing::TestParamInfo<RenderCase>& iInfo) -> std::string {
							 return iInfo.param.scene + "_" + iInfo.param.quality + "_" + iInfo.param.backend;
						 });

// A blended box whose graph reads the scene behind it (`scene.color` at a shifted screen uv): the ground and the crate
// show through it displaced, as a heat haze.
INSTANTIATE_TEST_SUITE_P(SceneHaze, RenderImage,
						 testing::Values(RenderCase{"scene_haze", "vulkan"}, RenderCase{"scene_haze", "opengl"}));

// At half the render scale: a voxel layer over the 2D behind it, kept at the frame size, and the haze reading the layers
// before its own in the target they share.
INSTANTIATE_TEST_SUITE_P(ReducedRun, RenderImage,
						 testing::Values(RenderCase{"stylemix", "vulkan", g_captureSize, "low"},
										 RenderCase{"stylemix", "opengl", g_captureSize, "low"},
										 RenderCase{"scene_haze", "vulkan", g_captureSize, "low"},
										 RenderCase{"scene_haze", "opengl", g_captureSize, "low"}),
						 [](const testing::TestParamInfo<RenderCase>& iInfo) -> std::string {
							 return iInfo.param.scene + "_low_" + iInfo.param.backend;
						 });

// The planet, its sky and the crate drawn at four samples as at one: the two references differ on the edges only, and
// the planet covers a good part of both.
TEST(RenderImageCompare, aPlanetDrawsTheSameAtOneAndFourSamples) {
	const auto references = test::getTestAssetsPath("render_tests") / "references";
	for (const std::string backend: {"vulkan", "opengl"}) {
		const auto single = renderer::decodeImageFile(references / backend / "planet_msaa.png", 4);
		const auto multi = renderer::decodeImageFile(references / backend / "planet_msaa_ultra.png", 4);
		ASSERT_TRUE(single.valid && multi.valid) << backend;
		ASSERT_TRUE(single.size.x() == multi.size.x() && single.size.y() == multi.size.y()) << backend;
		const auto result = compareImages(multi.size, multi.pixels, single.pixels, {.channel = 24, .ratio = 0.03});
		EXPECT_TRUE(result.match) << backend << ": " << result.ratio * 100.0 << " % of the pixels differ";
		for (const auto* image: {&single, &multi}) {
			const auto& pixels = image->pixels;
			size_t lit = 0;
			for (size_t index = 0; index + 3 < pixels.size(); index += 4) {
				const int difference = std::abs(int{pixels[index]} - int{pixels[0]}) +
									   std::abs(int{pixels[index + 1]} - int{pixels[1]}) +
									   std::abs(int{pixels[index + 2]} - int{pixels[2]});
				if (difference > 48)
					++lit;
			}
			EXPECT_GT(lit * 5, pixels.size() / 4) << backend << ": the planet covers less than a fifth of the image";
		}
	}
}

// A Vulkan run without any usable device, even with a driver, falls back to OpenGL and renders the OpenGL reference.
TEST(RenderFallback, vulkanWithoutDeviceRendersWithOpenGl) {
#ifndef OWL_RUNNER_EXECUTABLE
	GTEST_SKIP() << "OwlRunner is not built (OWL_BUILD_NEST=OFF).";
#else
	if (getEnv("DISPLAY").empty() && getEnv("WAYLAND_DISPLAY").empty())
		GTEST_SKIP() << "No display: run the render tests under xvfb-run (ctest does it when xvfb-run exists).";
	const auto fixtures = test::getTestAssetsPath("render_tests");
	const auto outDir = getOutputDir();
	std::filesystem::create_directories(outDir);
	const auto actualFile = outDir / "fallback.actual.png";
	const auto logFile = outDir / "fallback.log";
	// An ICD file that does not exist leaves the Vulkan loader without any driver; the driver of a GPU the machine lacks
	// starts Vulkan, down to the surface of the window, then finds no device.
	for (const auto& driver: {outDir / "no_icd.json", getVulkanIcd().parent_path() / "asahi_icd.json"}) {
		SCOPED_TRACE(driver);
		std::filesystem::remove(actualFile);
		const auto command =
				std::format(R"(env -u OWL_OPENGL_SHADERS {} VK_ICD_FILENAMES="{}" "{}" --frame-bench "{}" )"
							R"(--project "{}" --assets "{}" --backend vulkan --frames 2 --warmup {} )"
							R"(--size {}x{} --capture "{}" > "{}" 2>&1)",
							getDriverEnvironment("opengl"), driver.string(), OWL_RUNNER_EXECUTABLE,
							(fixtures / "scenes" / "sprites.owl").string(),
							(test::getRootPath() / "engine_demo").string(), fixtures.string(), g_warmupFrames,
							g_captureSize.x(), g_captureSize.y(), actualFile.string(), logFile.string());
		// NOLINTNEXTLINE(bugprone-command-processor) The runner must run in its own process (one GPU context).
		const int status = std::system(command.c_str());
		const auto log = readText(logFile);
		ASSERT_EQ(status, 0) << "OwlRunner failed, log: " << logFile << "\n" << getLogTail(log);
		EXPECT_NE(log.find("The Vulkan renderer could not start, falling back to OpenGL"), std::string::npos)
				<< "No fallback logged, log: " << logFile;
		const auto actual = renderer::decodeImageFile(actualFile, 4);
		ASSERT_TRUE(actual.valid) << "No capture written, log: " << logFile;
		const auto expected = renderer::decodeImageFile(fixtures / "references" / "opengl" / "sprites.png", 4);
		ASSERT_TRUE(expected.valid);
		ASSERT_TRUE(expected.size.x() == actual.size.x() && expected.size.y() == actual.size.y());
		EXPECT_TRUE(compareImages(actual.size, actual.pixels, expected.pixels, ImageTolerance{}).match)
				<< "The fallback capture differs from the OpenGL reference: " << actualFile;
		std::filesystem::remove(actualFile);
	}
#endif
}

// A scenario played on a real renderer writes the picture of its `capture` step.
TEST(RenderScenario, captureStepWritesThePicture) {
#ifndef OWL_RUNNER_EXECUTABLE
	GTEST_SKIP() << "OwlRunner is not built (OWL_BUILD_NEST=OFF).";
#else
	if (getEnv("DISPLAY").empty() && getEnv("WAYLAND_DISPLAY").empty())
		GTEST_SKIP() << "No display: run the render tests under xvfb-run (ctest does it when xvfb-run exists).";
	const auto outDir = getOutputDir() / "scenario";
	std::filesystem::create_directories(outDir);
	const auto picture = outDir / "hud_widgets_frame.png";
	const auto logFile = outDir / "scenario.log";
	std::filesystem::remove(picture);
	const auto scenario = test::getRootPath() / "test" / "unit" / "scenarios" / "capture_frame.owltest";
	const auto command =
			std::format(R"(cd "{}" && env {} "{}" --scenario "{}" --backend opengl > "{}" 2>&1)", outDir.string(),
						getDriverEnvironment("opengl"), OWL_RUNNER_EXECUTABLE, scenario.string(), logFile.string());
	// NOLINTNEXTLINE(bugprone-command-processor) The runner must run in its own process (one GPU context).
	const int status = std::system(command.c_str());
	ASSERT_EQ(status, 0) << "OwlRunner failed, log: " << logFile << "\n" << getLogTail(readText(logFile));
	const auto actual = renderer::decodeImageFile(picture, 4);
	ASSERT_TRUE(actual.valid) << "No capture written, log: " << logFile;
	const auto [darkest, brightest] = std::ranges::minmax(actual.pixels);
	EXPECT_LT(darkest, brightest - 100) << "The picture is blank: " << picture;
	std::filesystem::remove(picture);
#endif
}

// Lines drawn by the HUD: a solid polyline with arrow heads, a closed dashed box, and a leader from a card to a point
// of a block in the world, its ends attached (one turned with its widget).
INSTANTIATE_TEST_SUITE_P(HudLine, RenderImage,
						 testing::Values(RenderCase{"hud_line", "vulkan"}, RenderCase{"hud_line", "opengl"}),
						 [](const testing::TestParamInfo<RenderCase>& iInfo) -> std::string {
							 return iInfo.param.scene + "_" + iInfo.param.backend;
						 });
