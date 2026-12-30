/**
 * @file TemporalAntiAliasing_test.cpp
 * @author Silmaen
 * @date 30/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "testHelper.h"

#include <math/linAlgebra.h>
#include <renderer/ClipSpace.h>
#include <renderer/RenderGraph.h>
#include <renderer/Renderer.h>
#include <renderer/TemporalAntiAliasing.h>
#include <renderer/gpu/RenderDevice.h>

#include <cmath>
#include <cstdint>
#include <set>
#include <string>
#include <utility>
#include <vector>

using namespace owl;
using namespace owl::renderer;
using Taa = TemporalAntiAliasing;

namespace {

auto lookAt(const math::vec3& iEye, const float iYaw) -> math::mat4 {
	auto transform = math::translate(math::identity<float, 4>(), iEye);
	transform = transform * math::rotate(math::identity<float, 4>(), iYaw, math::vec3{0.f, 1.f, 0.f});
	return inverse(transform);
}

auto viewAt(const math::vec3d& iEye, const float iYaw = 0.f) -> Taa::View {
	return {.projection = math::perspectiveReversedZ(0.8f, 16.f / 9.f, 0.1f, 1000.f),
			.view = lookAt({0.f, 0.f, 0.f}, iYaw),
			.eye = iEye,
			.frameSize = {320, 180}};
}

auto project(const math::mat4& iMatrix, const math::vec4& iPoint) -> math::vec3 {
	const math::vec4 clip = iMatrix * iPoint;
	return {clip.x() / clip.w(), clip.y() / clip.w(), clip.z() / clip.w()};
}

}// namespace

TEST(TemporalAntiAliasing, haltonGivesTheRadicalInverse) {
	EXPECT_FLOAT_EQ(Taa::halton(1, 2), 0.5f);
	EXPECT_FLOAT_EQ(Taa::halton(2, 2), 0.25f);
	EXPECT_FLOAT_EQ(Taa::halton(3, 2), 0.75f);
	EXPECT_FLOAT_EQ(Taa::halton(1, 3), 1.f / 3.f);
	EXPECT_FLOAT_EQ(Taa::halton(2, 3), 2.f / 3.f);
	EXPECT_FLOAT_EQ(Taa::halton(4, 3), 4.f / 9.f);
	EXPECT_FLOAT_EQ(Taa::halton(0, 2), 0.f);
}

TEST(TemporalAntiAliasing, jitterStaysWithinHalfAPixelAndCycles) {
	const math::vec2ui size{320, 180};
	std::set<std::pair<float, float>> seen;
	math::vec2 sum{0.f, 0.f};
	for (uint64_t frame = 0; frame < Taa::g_jitterPhases; ++frame) {
		const auto jitter = Taa::getJitter(frame, size);
		// Half a pixel is 1 / size in normalized device coordinates.
		EXPECT_LE(std::abs(jitter.x()), 1.f / 320.f);
		EXPECT_LE(std::abs(jitter.y()), 1.f / 180.f);
		seen.emplace(jitter.x(), jitter.y());
		sum += jitter;
	}
	EXPECT_EQ(seen.size(), Taa::g_jitterPhases);
	EXPECT_EQ(Taa::getJitter(Taa::g_jitterPhases, size), Taa::getJitter(0, size));
	// Centred over a cycle: the mean offset stays under a sixteenth of a pixel.
	EXPECT_LT(std::abs(sum.x() / static_cast<float>(Taa::g_jitterPhases)), 1.f / (16.f * 160.f));
	EXPECT_LT(std::abs(sum.y() / static_cast<float>(Taa::g_jitterPhases)), 1.f / (16.f * 90.f));
	// The reduced target of a render scale gets an offset of its own pixels: twice as large at half the size.
	EXPECT_FLOAT_EQ(Taa::getJitter(3, {160, 90}).x(), 2.f * Taa::getJitter(3, size).x());
}

TEST(TemporalAntiAliasing, jitteredProjectionMovesEveryPointByTheOffset) {
	const auto projection = math::perspectiveReversedZ(0.8f, 16.f / 9.f, 0.1f, 1000.f);
	const math::vec2 jitter{0.004f, -0.002f};
	const auto jittered = Taa::jitterProjection(projection, jitter);
	for (const auto& point:
		 {math::vec4{0.f, 0.f, -1.f, 1.f}, math::vec4{3.f, -2.f, -40.f, 1.f}, math::vec4{-0.5f, 0.7f, -0.3f, 1.f}}) {
		const auto plain = project(projection, point);
		const auto moved = project(jittered, point);
		EXPECT_NEAR(moved.x() - plain.x(), jitter.x(), 1e-6f);
		EXPECT_NEAR(moved.y() - plain.y(), jitter.y(), 1e-6f);
		EXPECT_NEAR(moved.z(), plain.z(), 1e-7f);
	}
}

TEST(TemporalAntiAliasing, reusesTheHistoryOfASteadyView) {
	const auto previous = viewAt({1.0e9, 2.0, -3.0});
	auto current = viewAt({1.0e9 + 0.25, 2.0, -3.0}, 0.05f);
	EXPECT_TRUE(Taa::getReuse(previous, current).world);
	EXPECT_FALSE(Taa::getReuse(previous, current).anchor);
	auto resized = current;
	resized.frameSize = {640, 360};
	EXPECT_FALSE(Taa::getReuse(previous, resized).world);
	// The history is at the frame size: a step of the render scale keeps it.
	auto rescaled = current;
	rescaled.drawnSize = {160, 90};
	EXPECT_TRUE(Taa::getReuse(previous, rescaled).world);
	// A teleport, and a cut to a view turned away.
	EXPECT_FALSE(Taa::getReuse(previous, viewAt({1.0e9 + 200.0, 2.0, -3.0})).world);
	EXPECT_FALSE(Taa::getReuse(previous, viewAt({1.0e9, 2.0, -3.0}, 2.f)).world);
}

TEST(TemporalAntiAliasing, aCutIsAJumpFromBothTheWorldAndTheAnchor) {
	// 7 km/s: 116.7 m a frame at 60 Hz, the craft 20 m before the eye.
	const double step = 7000.0 / 60.0;
	const auto follow = [](const double iX, const double iGap = -20.0) -> Taa::View {
		auto view = viewAt({iX, 0.0, 0.0});
		view.anchor = {.id = 7, .position = {iX, 0.0, iGap}};
		return view;
	};
	const auto previous = follow(1.0e9);
	const auto steady = Taa::getReuse(previous, follow(1.0e9 + step), {step, 0.0, 0.0});
	EXPECT_TRUE(steady.world);
	EXPECT_TRUE(steady.anchor);
	// A frame three times longer at the same speed is no cut.
	EXPECT_TRUE(Taa::getReuse(previous, follow(1.0e9 + 3.0 * step), {step, 0.0, 0.0}).world);
	// The craft and its camera are moved together: only the world was cut.
	const auto moved = Taa::getReuse(previous, follow(1.0e9 + 1.0e6), {step, 0.0, 0.0});
	EXPECT_FALSE(moved.world);
	EXPECT_TRUE(moved.anchor);
	// The camera alone goes to another point of view, then to another craft.
	EXPECT_FALSE(Taa::getReuse(previous, follow(1.0e9 + 1.0e6, -400.0), {step, 0.0, 0.0}).anchor);
	auto other = follow(1.0e9 + step);
	other.anchor.id = 8;
	EXPECT_FALSE(Taa::getReuse(previous, other, {step, 0.0, 0.0}).anchor);
	// An anchor at rest adds nothing to the world.
	EXPECT_FALSE(Taa::getReuse(previous, previous).anchor);
	EXPECT_TRUE(Taa::getReuse(previous, previous).world);
}

TEST(TemporalAntiAliasing, aPointOfTheAnchorReprojectsWhereTheCraftWas) {
	// The craft flies at 7 km/s and turns; the eye flies with it. A point of its hull, 2 m off its centre.
	const double step = 7000.0 / 60.0;
	const math::vec4 hull{2.f, 1.f, 0.5f, 1.f};
	const auto rotationOf = [](const float iAngle) -> math::mat4 {
		return math::rotate(math::identity<float, 4>(), iAngle, math::vec3{0.f, 1.f, 0.f});
	};
	auto previous = viewAt({1.0e9, 0.0, 0.0});
	previous.anchor = {.id = 7, .position = {1.0e9 + 0.5, 0.0, -20.0}, .rotation = rotationOf(0.3f)};
	auto current = viewAt({1.0e9 + step, 0.0, 0.0}, 0.02f);
	current.anchor = {.id = 7, .position = {1.0e9 + step + 0.25, 0.0, -20.0}, .rotation = rotationOf(0.35f)};
	const auto seenBy = [&hull](const Taa::View& iView) -> math::vec3 {
		const math::vec4 turned = iView.anchor.rotation * hull;
		const auto offset = iView.anchor.position - iView.eye;
		return project(iView.projection * cameraRelativeView(iView.view),
					   {turned.x() + static_cast<float>(offset.x()), turned.y() + static_cast<float>(offset.y()),
						turned.z() + static_cast<float>(offset.z()), 1.f});
	};
	const auto now = seenBy(current);
	const auto expected = seenBy(previous);
	const auto back = project(Taa::getAnchorReprojection(previous, current), {now.x(), now.y(), now.z(), 1.f});
	EXPECT_NEAR(back.x(), expected.x(), 1e-4f);
	EXPECT_NEAR(back.y(), expected.y(), 1e-4f);
	// The world reprojection sends it off the frame.
	const auto world = project(Taa::getReprojection(previous, current), {now.x(), now.y(), now.z(), 1.f});
	EXPECT_GT(std::abs(world.x() - expected.x()), 1.f);
}

TEST(TemporalAntiAliasing, reprojectsAPointWhereThePreviousViewSawIt) {
	// Far from the origin, where a float steps by more than a metre: the eye offset is taken in double.
	const auto previous = viewAt({1.0e9, 0.0, 0.0});
	const auto current = viewAt({1.0e9 + 0.5, 0.0, 0.0}, 0.02f);
	const auto reprojection = Taa::getReprojection(previous, current);
	// A point 10 m before the previous eye, given relative to each eye.
	const math::vec4 fromPrevious{0.f, 0.f, -10.f, 1.f};
	const math::vec4 fromCurrent{-0.5f, 0.f, -10.f, 1.f};
	const auto clip = current.projection * cameraRelativeView(current.view) * fromCurrent;
	const math::vec4 ndc{clip.x() / clip.w(), clip.y() / clip.w(), clip.z() / clip.w(), 1.f};
	const auto back = project(reprojection, ndc);
	const auto expected = project(previous.projection * cameraRelativeView(previous.view), fromPrevious);
	EXPECT_NEAR(back.x(), expected.x(), 1e-4f);
	EXPECT_NEAR(back.y(), expected.y(), 1e-4f);
}

TEST(TemporalAntiAliasing, resolvesIntoAHistoryKeptFromFrameToFrame) {
	core::Log::init(core::Log::Level::Off);
	{
		Renderer renderer{gpu::RenderAPI::Type::Null};
		renderer.getDevice().init();
		auto& taa = renderer.getTemporalAntiAliasing();
		taa.init();
		using Graph = RenderGraph;
		const auto frame = [&](const Taa::View& iView) -> std::vector<std::string> {
			Graph graph(renderer.getDevice());
			const auto target = graph.importTarget("target");
			const auto scene = graph.createTarget("scene", Graph::TargetFormat::Linear);
			graph.addPass("world", [scene](Graph::PassBuilder& ioBuilder) -> void { ioBuilder.write(scene); }, {});
			const auto resolved = taa.recordResolve(graph, scene, Graph::getDepth(scene), iView);
			graph.addPass("encode",
						  [resolved, target](Graph::PassBuilder& ioBuilder) -> void {
							  ioBuilder.read(resolved);
							  ioBuilder.write(target);
						  },
						  {});
			EXPECT_TRUE(graph.compile());
			graph.execute(iView.frameSize);
			return graph.getCompiledPasses();
		};
		const uint64_t first = taa.getFrameIndex();
		EXPECT_EQ(frame(viewAt({0.0, 0.0, 0.0})),
				  (std::vector<std::string>{"world", "temporal anti-aliasing", "encode"}));
		EXPECT_FALSE(taa.isHistoryValid());
		frame(viewAt({0.1, 0.0, 0.0}));
		EXPECT_TRUE(taa.isHistoryValid());
		EXPECT_EQ(taa.getFrameIndex(), first + 2);
		frame(viewAt({500.0, 0.0, 0.0}));
		EXPECT_FALSE(taa.isHistoryValid());
		frame(viewAt({500.0, 0.0, 0.0}));
		taa.resetHistory();
		frame(viewAt({500.0, 0.0, 0.0}));
		EXPECT_FALSE(taa.isHistoryValid());
		taa.shutdown();
	}
	core::Log::invalidate();
}
