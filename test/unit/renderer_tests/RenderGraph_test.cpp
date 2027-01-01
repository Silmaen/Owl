/**
 * @file RenderGraph_test.cpp
 * @author Silmaen
 * @date 21/10/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "testHelper.h"

#include <renderer/Renderer.h>

#include <renderer/RenderGraph.h>
#include <renderer/gpu/RenderDevice.h>

#include <string>
#include <vector>

using namespace owl::renderer;
using Graph = RenderGraph;

namespace {
class RenderGraphTest : public testing::Test {
protected:
	void SetUp() override {
		owl::core::Log::init(owl::core::Log::Level::Off);
		mp_renderer = owl::mkUniq<owl::renderer::Renderer>(owl::renderer::gpu::RenderAPI::Type::Null);
	}

	void TearDown() override {
		mp_renderer.reset();
		owl::core::Log::invalidate();
	}
	[[nodiscard]] auto rend() const -> owl::renderer::Renderer& { return *mp_renderer; }

	/// The renderer of the test, created in SetUp.
	owl::uniq<owl::renderer::Renderer> mp_renderer;
};

auto writes(const Graph::Resource iTarget) -> Graph::Setup {
	return [iTarget](Graph::PassBuilder& ioBuilder) -> void { ioBuilder.write(iTarget); };
}

auto copies(const Graph::Resource iFrom, const Graph::Resource iTo) -> Graph::Setup {
	return [iFrom, iTo](Graph::PassBuilder& ioBuilder) -> void {
		ioBuilder.read(iFrom);
		ioBuilder.write(iTo);
	};
}

}// namespace

TEST_F(RenderGraphTest, keepsTheDeclarationOrderOfDependentPasses) {
	Graph graph(rend().getDevice());
	const auto target = graph.importTarget("target");
	const auto scene = graph.createTarget("scene", Graph::TargetFormat::Linear);
	graph.addPass("world", writes(scene), {});
	graph.addPass("sprites", writes(scene), {});
	graph.addPass("encode", copies(scene, target), {});
	graph.addPass("hud", writes(target), {});
	ASSERT_TRUE(graph.compile());
	EXPECT_EQ(graph.getCompiledPasses(), (std::vector<std::string>{"world", "sprites", "encode", "hud"}));
}

TEST_F(RenderGraphTest, dropsThePassesNothingReads) {
	Graph graph(rend().getDevice());
	const auto target = graph.importTarget("target");
	const auto scene = graph.createTarget("scene", Graph::TargetFormat::Linear);
	const auto unused = graph.createTarget("unused", Graph::TargetFormat::Display);
	graph.addPass("world", writes(scene), {});
	graph.addPass("orphan", copies(scene, unused), {});
	graph.addPass("encode", copies(scene, target), {});
	ASSERT_TRUE(graph.compile());
	EXPECT_EQ(graph.getCompiledPasses(), (std::vector<std::string>{"world", "encode"}));
}

TEST_F(RenderGraphTest, refusesAReadOfAnUnwrittenTarget) {
	Graph graph(rend().getDevice());
	const auto target = graph.importTarget("target");
	const auto scene = graph.createTarget("scene", Graph::TargetFormat::Linear);
	graph.addPass("encode", copies(scene, target), {});
	EXPECT_FALSE(graph.compile());
}

TEST_F(RenderGraphTest, refusesAPassWithoutTarget) {
	Graph graph(rend().getDevice());
	graph.addPass("nothing", [](Graph::PassBuilder&) -> void {}, {});
	EXPECT_FALSE(graph.compile());
}

TEST_F(RenderGraphTest, refusesAPassReadingItsOwnTarget) {
	Graph graph(rend().getDevice());
	const auto target = graph.importTarget("target");
	graph.addPass("clear", writes(target), {});
	graph.addPass("feedback", copies(target, target), {});
	EXPECT_FALSE(graph.compile());
}

TEST_F(RenderGraphTest, runsThePassesWithTheirTargetsAndPoolsTheTransients) {
	Graph graph(rend().getDevice());
	std::vector<std::string> runs;
	gpu::Framebuffer* sceneFramebuffer = nullptr;
	for (int frame = 0; frame < 3; ++frame) {
		graph.reset();
		const auto target = graph.importTarget("target");
		const auto scene = graph.createTarget("scene", Graph::TargetFormat::Linear);
		graph.addPass("world", writes(scene), [&](const Graph::PassContext& iContext) -> void {
			runs.emplace_back("world");
			sceneFramebuffer = iContext.getFramebuffer(scene);
			EXPECT_EQ(gpu::Framebuffer::getBound(), sceneFramebuffer);
			EXPECT_TRUE(gpu::Framebuffer::isLinearTargetBound());
		});
		graph.addPass("encode", copies(scene, target), [&](const Graph::PassContext& iContext) -> void {
			runs.emplace_back("encode");
			EXPECT_EQ(iContext.getFramebuffer(target), nullptr);
			EXPECT_EQ(gpu::Framebuffer::getBound(), nullptr);
			EXPECT_EQ(iContext.getSize(), (owl::math::vec2ui{32, 16}));
		});
		ASSERT_TRUE(graph.compile());
		graph.execute({32, 16});
	}
	ASSERT_NE(sceneFramebuffer, nullptr);
	EXPECT_TRUE(sceneFramebuffer->isLinearColor());
	EXPECT_EQ(sceneFramebuffer->getSpecification().size, (owl::math::vec2ui{32, 16}));
	EXPECT_EQ(runs.size(), 6);
	EXPECT_EQ(graph.getPooledTargetCount(), 1);
	graph.releasePool();
	EXPECT_EQ(graph.getPooledTargetCount(), 0);
}

TEST_F(RenderGraphTest, givesBackTheBoundFramebuffer) {
	const auto target = gpu::Framebuffer::create(
			rend().getDevice(), {.size = {8, 8},
								 .attachments = {{.format = gpu::AttachmentSpecification::Format::Surface,
												  .tiling = gpu::AttachmentSpecification::Tiling::Optimal}},
								 .samples = 1,
								 .swapChainTarget = false,
								 .debugName = "target"});
	target->bind();
	Graph graph(rend().getDevice());
	const auto imported = graph.importTarget("target");
	const auto scene = graph.createTarget("scene", Graph::TargetFormat::Linear);
	graph.addPass("world", writes(scene), {});
	graph.addPass("encode", copies(scene, imported), [&](const Graph::PassContext& iContext) -> void {
		EXPECT_EQ(iContext.getFramebuffer(imported), target.get());
		EXPECT_EQ(gpu::Framebuffer::getBound(), target.get());
	});
	ASSERT_TRUE(graph.compile());
	graph.execute({8, 8});
	EXPECT_EQ(gpu::Framebuffer::getBound(), target.get());
	EXPECT_FALSE(gpu::Framebuffer::isLinearTargetBound());
	target->unbind();
}

TEST_F(RenderGraphTest, reusesAReleasedTransientInTheSameFrame) {
	Graph graph(rend().getDevice());
	const auto target = graph.importTarget("target");
	const auto first = graph.createTarget("first", Graph::TargetFormat::Linear);
	const auto second = graph.createTarget("second", Graph::TargetFormat::Linear);
	graph.addPass("a", writes(first), {});
	graph.addPass("b", copies(first, target), {});
	graph.addPass("c", writes(second), {});
	graph.addPass("d", copies(second, target), {});
	ASSERT_TRUE(graph.compile());
	graph.execute({4, 4});
	EXPECT_EQ(graph.getPooledTargetCount(), 1);
}

TEST_F(RenderGraphTest, namesTheDepthOfATarget) {
	Graph graph(rend().getDevice());
	const auto scene = graph.createTarget("scene", Graph::TargetFormat::Linear);
	const auto depth = Graph::getDepth(scene);
	EXPECT_EQ(depth.index, scene.index);
	EXPECT_EQ(depth.attachment, Graph::g_depthAttachment);
	EXPECT_EQ(scene.attachment, 0u);
	EXPECT_FALSE(Graph::getDepth(Graph::Resource{}).isValid());
}

TEST_F(RenderGraphTest, ordersAReadOfADepthAfterTheWritesOfItsTarget) {
	Graph graph(rend().getDevice());
	const auto target = graph.importTarget("target");
	const auto scene = graph.createTarget("scene", Graph::TargetFormat::Linear);
	const auto flare = graph.createTarget("flare", Graph::TargetFormat::Linear);
	graph.addPass("world", writes(scene), {});
	graph.addPass("flare",
				  [scene, flare](Graph::PassBuilder& ioBuilder) -> void {
					  ioBuilder.read(scene);
					  ioBuilder.read(Graph::getDepth(scene));
					  ioBuilder.write(flare);
				  },
				  {});
	graph.addPass("sprites", writes(scene), {});
	graph.addPass("encode", copies(flare, target), {});
	ASSERT_TRUE(graph.compile());
	// The flare reads the depth before the sprites write the scene again; a pass reading the depth of the target it
	// writes is a feedback loop.
	EXPECT_EQ(graph.getCompiledPasses(), (std::vector<std::string>{"world", "flare", "encode"}));
	Graph loop(rend().getDevice());
	const auto display = loop.importTarget("target");
	loop.addPass("clear", writes(display), {});
	loop.addPass("feedback", copies(Graph::getDepth(display), display), {});
	EXPECT_FALSE(loop.compile());
}

TEST_F(RenderGraphTest, aKeptTargetIsReadWithoutAWriterAndNeverPooled) {
	Graph graph(rend().getDevice());
	const auto kept = Graph::createTargetFramebuffer(rend().getDevice(), Graph::TargetFormat::Depth, {16, 16});
	ASSERT_NE(kept, nullptr);
	std::vector<std::string> runs;
	for (int frame = 0; frame < 2; ++frame) {
		graph.reset();
		const auto target = graph.importTarget("target");
		const auto shadow = graph.keepTarget("shadow", Graph::TargetFormat::Depth, *kept);
		// The first frame draws the map, the second one samples what the first drew.
		if (frame == 0)
			graph.addPass("shadow", writes(shadow), [&](const Graph::PassContext& iContext) -> void {
				runs.emplace_back("shadow");
				EXPECT_EQ(iContext.getFramebuffer(shadow), kept.get());
			});
		graph.addPass("world", copies(shadow, target), [&](const Graph::PassContext& iContext) -> void {
			runs.emplace_back("world");
			EXPECT_EQ(iContext.getFramebuffer(shadow), kept.get());
		});
		ASSERT_TRUE(graph.compile());
		graph.execute({32, 16});
	}
	EXPECT_EQ(runs, (std::vector<std::string>{"shadow", "world", "world"}));
	EXPECT_EQ(graph.getPooledTargetCount(), 0);
}

TEST_F(RenderGraphTest, aKeptTargetNothingReadsDropsItsWriter) {
	Graph graph(rend().getDevice());
	const auto kept = Graph::createTargetFramebuffer(rend().getDevice(), Graph::TargetFormat::Depth, {16, 16});
	ASSERT_NE(kept, nullptr);
	const auto target = graph.importTarget("target");
	const auto shadow = graph.keepTarget("shadow", Graph::TargetFormat::Depth, *kept);
	graph.addPass("shadow", writes(shadow), {});
	graph.addPass("hud", writes(target), {});
	ASSERT_TRUE(graph.compile());
	EXPECT_EQ(graph.getCompiledPasses(), (std::vector<std::string>{"hud"}));
}

TEST_F(RenderGraphTest, timesEachPassOnlyWhileTheTimingIsOn) {
	Graph graph(rend().getDevice());
	const auto target = graph.importTarget("target");
	const auto scene = graph.createTarget("scene", Graph::TargetFormat::Linear);
	graph.addPass("world", writes(scene), {});
	graph.addPass("encode", copies(scene, target), {});
	ASSERT_TRUE(graph.compile());
	graph.execute({16, 16});
	EXPECT_TRUE(graph.takePassTimings().empty());
	graph.setTimingEnabled(true);
	graph.execute({16, 16});
	graph.execute({16, 16});
	const auto timings = graph.takePassTimings();
	ASSERT_EQ(timings.size(), 2u);
	EXPECT_EQ(timings[0].name, "world");
	EXPECT_EQ(timings[1].name, "encode");
	EXPECT_GE(timings[0].cpuMs, 0.0);
	EXPECT_TRUE(graph.takePassTimings().empty());
	graph.setTimingEnabled(false);
	graph.execute({16, 16});
	EXPECT_TRUE(graph.takePassTimings().empty());
}
