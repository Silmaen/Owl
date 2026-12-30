/**
 * @file AssemblyBench.cpp
 * @author Silmaen
 * @date 30/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "cases/Cases.h"

#include <core/task/Scheduler.h>
#include <renderer/RenderStack.h>
#include <renderer/Renderer.h>
#include <renderer/RendererMesh.h>
#include <scene/Entity.h>
#include <scene/component/components.h>

#include <array>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <format>
#include <string>

namespace owl::bench {

namespace {

constexpr uint32_t g_Parts = 500;

auto partMesh(const char* iName) -> std::filesystem::path {
	return std::filesystem::path(OWL_BENCH_SOURCE_DIR) / "engine_demo" / "meshes" / "assembly" / iName;
}

// A camera and an assembly of 500 parts of three meshes in a 10 x 10 x 5 block, merged or drawn part by part.
auto makeAssemblyScene(const bool iMerged) -> shared<scene::Scene> {
	auto scn = mkShared<scene::Scene>();
	auto cam = scn->createEntity("Camera");
	cam.getComponent<scene::component::Transform>().transform.translation() = {0.f, 3.f, 25.f};
	auto& camera = cam.addComponent<scene::component::Camera>();
	camera.primary = true;
	camera.camera.setPerspective(0.8f, 0.1f, 1000.f);
	auto root = scn->createEntity("Assembly");
	root.addComponent<scene::component::MeshRenderer>().setMeshPath(partMesh("hull.glb"));
	if (iMerged)
		root.addComponent<scene::component::AssemblyDrawing>();
	const std::array meshes{partMesh("plate.glb"), partMesh("tank.glb"), partMesh("fin.glb")};
	for (uint32_t p = 1; p < g_Parts; ++p) {
		auto part = scn->createEntity("Part");
		part.addComponent<scene::component::MeshRenderer>().setMeshPath(meshes[p % meshes.size()]);
		scn->setParent(part, root);
		part.getComponent<scene::component::Transform>().transform.translation() = {
				static_cast<float>(p % 10) - 4.5f, 1.5f + static_cast<float>(p / 100),
				static_cast<float>((p / 10) % 10) - 4.5f};
	}
	scn->onViewportResize({1280, 720});
	return scn;
}

void useMeshStack() {
	renderer::RendererStackConfig config;
	config.entries.push_back({.typeKey = "RendererMesh", .name = "mesh_world", .defaultConfig = {}});
	engineRenderer().setRenderStack(renderer::RenderStack::buildFromConfig(config, renderer::EnabledRenderersConfig{}));
}

auto makeFrame() -> core::Timestep {
	core::Timestep step;
	step.forceUpdate(std::chrono::microseconds(16667));
	return step;
}

void runMergedFrames(Runner& ioRunner) {
	const auto step = makeFrame();
	for (const bool merged: {false, true}) {
		const std::string name = std::format("assembly/frame/{}_parts_{}", g_Parts, merged ? "merged" : "separate");
		if (!ioRunner.wants(name))
			continue;
		const auto scn = makeAssemblyScene(merged);
		scn->onStartRuntime();
		// The first frames load the meshes and merge the assembly: out of the measure.
		for (int frame = 0; frame < 3; ++frame) {
			scn->onUpdateRuntime(step, true);
			if (auto* scheduler = scn->getTaskScheduler(); scheduler != nullptr)
				scheduler->waitEmptyQueue();
		}
		ioRunner.measure(name, g_Parts, [&]() -> void { scn->onUpdateRuntime(step, true); });
		const auto stats = engineRenderer().getMesh().getStatistics();
		ioRunner.metric(name + "_draws", stats.instancedBatchCount, "instanced draws (last frame)");
		ioRunner.metric(name + "_queued", stats.opaqueDrawCount, "queued opaque draws (last frame)");
		scn->onEndRuntime();
	}
}

constexpr uint32_t g_FarAssemblies = 200;
constexpr uint32_t g_FarParts = 10;

// A camera and 200 identical assemblies of ten parts two kilometres away, merged, as impostors or not.
auto makeFarScene(const bool iImpostors) -> shared<scene::Scene> {
	auto scn = mkShared<scene::Scene>();
	auto cam = scn->createEntity("Camera");
	auto& camera = cam.addComponent<scene::component::Camera>();
	camera.primary = true;
	camera.camera.setPerspective(0.8f, 0.1f, 10000.f);
	const std::array meshes{partMesh("plate.glb"), partMesh("tank.glb"), partMesh("fin.glb")};
	for (uint32_t a = 0; a < g_FarAssemblies; ++a) {
		auto root = scn->createEntity("Far");
		root.getComponent<scene::component::Transform>().transform.translation() = {
				static_cast<float>(a % 20) * 40.f - 400.f, static_cast<float>(a / 20) * 40.f - 200.f, -2000.f};
		root.addComponent<scene::component::AssemblyDrawing>().impostor = iImpostors;
		for (uint32_t p = 0; p < g_FarParts; ++p) {
			auto part = scn->createEntity("Part");
			part.addComponent<scene::component::MeshRenderer>().setMeshPath(meshes[p % meshes.size()]);
			scn->setParent(part, root);
			part.getComponent<scene::component::Transform>().transform.translation() = {static_cast<float>(p) - 4.5f,
																						0.f, 0.f};
		}
	}
	scn->onViewportResize({1280, 720});
	return scn;
}

void runImpostorFrames(Runner& ioRunner) {
	const auto step = makeFrame();
	for (const bool impostors: {false, true}) {
		const std::string name =
				std::format("assembly/frame/{}_far_assemblies_{}", g_FarAssemblies, impostors ? "impostors" : "merged");
		if (!ioRunner.wants(name))
			continue;
		const auto scn = makeFarScene(impostors);
		scn->onStartRuntime();
		for (int frame = 0; frame < 4; ++frame) {
			scn->onUpdateRuntime(step, true);
			if (auto* scheduler = scn->getTaskScheduler(); scheduler != nullptr)
				scheduler->waitEmptyQueue();
		}
		ioRunner.measure(name, g_FarAssemblies, [&]() -> void { scn->onUpdateRuntime(step, true); });
		ioRunner.metric(name + "_draws", engineRenderer().getMesh().getStatistics().instancedBatchCount,
						"instanced draws (last frame)");
		ioRunner.metric(name + "_impostors", scn->getCullingStatistics().impostors, "impostors (last frame)");
		scn->onEndRuntime();
	}
}

}// namespace

void runAssemblyBenches(Runner& ioRunner) {
	if (!ioRunner.wants("assembly"))
		return;
	useMeshStack();
	runMergedFrames(ioRunner);
	runImpostorFrames(ioRunner);
	engineRenderer().setRenderStack(renderer::RenderStack{});
}

}// namespace owl::bench
