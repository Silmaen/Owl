/**
 * @file PostProcess_test.cpp
 * @author Silmaen
 * @date 21/10/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "testHelper.h"

#include <math/linAlgebra.h>
#include <math/matrixCreation.h>
#include <renderer/ClipSpace.h>
#include <renderer/ColorEncoder.h>
#include <renderer/PostProcess.h>
#include <renderer/RenderGraph.h>
#include <renderer/Renderer.h>
#include <renderer/Renderer3D.h>
#include <renderer/gpu/RenderDevice.h>

#include <algorithm>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

using namespace owl;
using namespace owl::renderer;
using Graph = RenderGraph;

namespace {
class PostProcessTest : public testing::Test {
protected:
	void SetUp() override {
		core::Log::init(core::Log::Level::Off);
		mp_renderer = owl::mkUniq<owl::renderer::Renderer>(owl::renderer::gpu::RenderAPI::Type::Null);
		rend().init();
	}

	void TearDown() override {
		rend().shutdown();
		mp_renderer.reset();
		core::Log::invalidate();
	}
	[[nodiscard]] auto rend() const -> owl::renderer::Renderer& { return *mp_renderer; }

	/// The renderer of the test, created in SetUp.
	owl::uniq<owl::renderer::Renderer> mp_renderer;
};

}// namespace

TEST_F(PostProcessTest, theBloomLevelsHalveWhileTheFrameAllowsIt) {
	EXPECT_EQ(renderer::PostProcess::getBloomLevelCount({1920, 1080}), uint32_t{PostProcess::g_maxBloomLevels});
	EXPECT_EQ(renderer::PostProcess::getBloomLevelCount({64, 64}), 3u);
	EXPECT_EQ(renderer::PostProcess::getBloomLevelCount({8, 8}), 0u);
}

TEST_F(PostProcessTest, theBloomChainDownsamplesThenUpsamplesIntoTheEncode) {
	Graph graph(rend().getDevice());
	const auto target = graph.importTarget("target");
	const auto scene = graph.createTarget("scene", Graph::TargetFormat::Linear);
	graph.addPass("world", [scene](Graph::PassBuilder& ioBuilder) -> void { ioBuilder.write(scene); }, {});
	PostProcessSettings settings;
	settings.bloom = true;
	const auto bloom = rend().getPostProcess().recordBloom(graph, scene, settings, {256, 128});
	ASSERT_TRUE(bloom.isValid());
	graph.addPass("encode",
				  [scene, bloom, target](Graph::PassBuilder& ioBuilder) -> void {
					  ioBuilder.read(scene);
					  ioBuilder.read(bloom);
					  ioBuilder.write(target);
				  },
				  {});
	ASSERT_TRUE(graph.compile());
	const auto passes = graph.getCompiledPasses();
	const auto levels = renderer::PostProcess::getBloomLevelCount({256, 128});
	EXPECT_EQ(std::ranges::count(passes, std::string{"bloom down"}), levels);
	EXPECT_EQ(std::ranges::count(passes, std::string{"bloom up"}), levels - 1);
	EXPECT_EQ(passes.back(), "encode");
	EXPECT_NO_THROW(graph.execute({256, 128}));
}

TEST_F(PostProcessTest, theDepthEffectsReadTheDepthIntoTheEncode) {
	Graph graph(rend().getDevice());
	const auto target = graph.importTarget("target");
	const auto scene = graph.createTarget("scene", Graph::TargetFormat::Linear);
	const auto depth = graph.createTarget("depth", Graph::TargetFormat::Depth);
	graph.addPass("world", [scene](Graph::PassBuilder& ioBuilder) -> void { ioBuilder.write(scene); }, {});
	graph.addPass("depth", [depth](Graph::PassBuilder& ioBuilder) -> void { ioBuilder.write(depth); }, {});
	PostProcessSettings settings;
	settings.depthOfField = true;
	settings.motionBlur = true;
	const auto projection = math::perspectiveReversedZ(0.8f, 2.f, 0.1f, 100.f);
	const auto focused =
			rend().getPostProcess().recordDepthOfField(graph, scene, depth, settings, projection, {256, 128});
	ASSERT_TRUE(focused.isValid());
	const auto blurred = rend().getPostProcess().recordMotionBlur(graph, focused, depth, settings,
																  math::identity<float, 4>(), {256, 128});
	ASSERT_TRUE(blurred.isValid());
	graph.addPass("encode",
				  [blurred, target](Graph::PassBuilder& ioBuilder) -> void {
					  ioBuilder.read(blurred);
					  ioBuilder.write(target);
				  },
				  {});
	ASSERT_TRUE(graph.compile());
	const auto passes = graph.getCompiledPasses();
	EXPECT_EQ(std::ranges::count(passes, std::string{"depth of field"}), 1);
	EXPECT_EQ(std::ranges::count(passes, std::string{"motion blur"}), 1);
	EXPECT_EQ(passes.back(), "encode");
	EXPECT_NO_THROW(graph.execute({256, 128}));
}

TEST_F(PostProcessTest, theDepthEffectsNeedTheirSwitchAndADepth) {
	Graph graph(rend().getDevice());
	const auto scene = graph.createTarget("scene", Graph::TargetFormat::Linear);
	const auto depth = graph.createTarget("depth", Graph::TargetFormat::Depth);
	const auto projection = math::perspectiveReversedZ(0.8f, 2.f, 0.1f, 100.f);
	PostProcessSettings settings;
	EXPECT_FALSE(rend().getPostProcess()
						 .recordDepthOfField(graph, scene, depth, settings, projection, {256, 128})
						 .isValid());
	EXPECT_FALSE(rend().getPostProcess().recordMotionBlur(graph, scene, depth, settings, {}, {256, 128}).isValid());
	settings.depthOfField = true;
	settings.motionBlur = true;
	EXPECT_FALSE(
			rend().getPostProcess().recordDepthOfField(graph, scene, {}, settings, projection, {256, 128}).isValid());
	settings.bokehRadius = 0.f;
	EXPECT_FALSE(rend().getPostProcess()
						 .recordDepthOfField(graph, scene, depth, settings, projection, {256, 128})
						 .isValid());
	settings.motionBlurIntensity = 0.f;
	EXPECT_FALSE(rend().getPostProcess().recordMotionBlur(graph, scene, depth, settings, {}, {256, 128}).isValid());
}

TEST_F(PostProcessTest, theReprojectionFollowsTheCamera) {
	const auto projection = math::perspectiveReversedZ(0.8f, 1.f, 0.1f, 100.f);
	const math::mat4 view = inverse(math::translate(math::identity<float, 4>(), math::vec3{3.f, 1.f, 2.f}));
	const auto still = rend().getPostProcess().getReprojection(projection, view, projection, view);
	const math::vec4 point{0.25f, -0.5f, 0.3f, 1.f};
	const math::vec4 same = still * point;
	EXPECT_NEAR(same.x() / same.w(), point.x(), 1e-4f);
	EXPECT_NEAR(same.y() / same.w(), point.y(), 1e-4f);
	// The camera stepped right: what is ahead now was right of the centre in the previous frame.
	const math::mat4 previousView = inverse(math::translate(math::identity<float, 4>(), math::vec3{2.f, 1.f, 2.f}));
	const auto moved = rend().getPostProcess().getReprojection(projection, view, projection, previousView);
	const math::vec4 centre = moved * math::vec4{0.f, 0.f, 0.3f, 1.f};
	EXPECT_GT(centre.x() / centre.w(), 0.f);
}

TEST_F(PostProcessTest, noBloomAddsNoPass) {
	Graph graph(rend().getDevice());
	const auto scene = graph.createTarget("scene", Graph::TargetFormat::Linear);
	EXPECT_FALSE(rend().getPostProcess().recordBloom(graph, scene, {}, {256, 128}).isValid());
}

TEST_F(PostProcessTest, aLutIsLoadedOnceAndAMissingOneHasNoTexture) {
	const auto file = std::filesystem::temp_directory_path() / "owl_postprocess_identity.cube";
	{
		std::ofstream out(file);
		out << "LUT_3D_SIZE 2\n";
		for (int b = 0; b < 2; ++b)
			for (int g = 0; g < 2; ++g)
				for (int r = 0; r < 2; ++r) out << r << ' ' << g << ' ' << b << '\n';
	}
	const auto& lut = rend().getPostProcess().getLut(file);
	EXPECT_EQ(lut.size, 2u);
	EXPECT_NE(lut.texture, nullptr);
	EXPECT_EQ(&rend().getPostProcess().getLut(file), &lut);
	EXPECT_EQ(rend().getPostProcess().getLut(std::filesystem::temp_directory_path() / "missing.cube").texture, nullptr);
	EXPECT_EQ(rend().getPostProcess().getLut({}).texture, nullptr);
	std::filesystem::remove(file);
}

TEST_F(PostProcessTest, theEncoderTakesTheSettings) {
	PostProcessSettings settings;
	settings.exposure = 1.f;
	settings.vignette = true;
	const auto texture = gpu::Texture2D::create(rend().getDevice(), gpu::Texture2D::Specification{.size = {1, 1}});
	EncodePost post;
	post.settings = &settings;
	post.frameSize = {4, 4};
	EXPECT_NO_THROW(rend().getColorEncoder().draw(texture, ToneMapping::Aces, post));
}

TEST_F(PostProcessTest, theEnvironmentFallsBackToTheAmbient) {
	EnvironmentLighting environment;
	environment.levelCount = 2;
	environment.irradiance = SphericalHarmonics::constant({0.5f, 0.5f, 0.5f});
	EXPECT_NO_THROW(rend().get3D().setEnvironment(environment));
	EXPECT_NO_THROW(rend().get3D().drawSky());
	EXPECT_NO_THROW(rend().get3D().setEnvironment({}));
	EXPECT_NO_THROW(rend().get3D().drawSky());
}

TEST_F(PostProcessTest, theLayerSunAndTheEditorAmbientAreSwitches) {
	EXPECT_TRUE(rend().get3D().isLayerSunEnabled());
	rend().get3D().setLayerSun(false);
	EXPECT_FALSE(rend().get3D().isLayerSunEnabled());
	rend().get3D().setLayerSun(true);
	EXPECT_TRUE(rend().get3D().isLayerSunEnabled());
	EXPECT_NO_THROW(rend().get3D().setEditorAmbient({0.2f, 0.2f, 0.2f}));
	EnvironmentLighting constantSky;
	constantSky.ambient = math::vec3{0.f, 0.f, 0.f};
	EXPECT_NO_THROW(rend().get3D().setEnvironment(constantSky));
	EXPECT_NO_THROW(rend().get3D().setLighting({0.f, -1.f, 0.f}, 100000.f, {3000.f, 3000.f, 3000.f}));
	EXPECT_NO_THROW(rend().get3D().setEditorAmbient({}));
}
