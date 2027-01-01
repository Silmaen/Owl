/**
 * @file AssemblyBench.cpp
 * @author Silmaen
 * @date 30/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "cases/Cases.h"

#include <core/task/Scheduler.h>
#include <physics/AssemblyHeat.h>
#include <physics/PhysicCommand.h>
#include <renderer/RenderStack.h>
#include <renderer/Renderer.h>
#include <renderer/RendererMesh.h>
#include <scene/Entity.h>
#include <scene/component/components.h>
#include <scene/render/AssemblyFlex.h>

#include <array>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <format>
#include <string>
#include <vector>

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

// The merged assembly with 200 parts heated by another amount each frame: one buffer written, the merge kept.
void runHeatedFrame(Runner& ioRunner) {
	constexpr uint32_t heated = 200;
	const std::string name = std::format("assembly/frame/{}_parts_{}_heated", g_Parts, heated);
	if (!ioRunner.wants(name))
		return;
	const auto step = makeFrame();
	const auto scn = makeAssemblyScene(true);
	std::vector<scene::Entity> parts;
	for (const auto handle: scn->view<scene::component::MeshRenderer>()) {
		if (parts.size() == heated)
			break;
		parts.emplace_back(handle, scn.get());
	}
	for (auto& part: parts) part.addComponent<scene::component::PartLook>();
	scn->onStartRuntime();
	uint32_t turn = 0;
	const auto frame = [&]() -> void {
		++turn;
		for (uint32_t index = 0; index < heated; ++index)
			parts[index].getComponent<scene::component::PartLook>().glow =
					static_cast<float>((turn + index) % 100 + 1) * 0.01f;
		scn->onUpdateRuntime(step, true);
	};
	for (int warmUp = 0; warmUp < 3; ++warmUp) {
		frame();
		if (auto* scheduler = scn->getTaskScheduler(); scheduler != nullptr)
			scheduler->waitEmptyQueue();
	}
	ioRunner.measure(name, heated, frame);
	ioRunner.metric(name + "_draws", engineRenderer().getMesh().getStatistics().instancedBatchCount,
					"instanced draws (last frame)");
	ioRunner.metric(name + "_uploads", scn->getCullingStatistics().partLookUploads, "look buffers (last frame)");
	scn->onEndRuntime();
}

// The merged assembly as one rigid body pushed every frame, its drawing straight then bending under the loads.
void runBendingFrames(Runner& ioRunner) {
	const auto step = makeFrame();
	for (const bool bending: {false, true}) {
		const std::string name =
				std::format("assembly/frame/{}_parts_pushed_{}", g_Parts, bending ? "bending" : "rigid");
		if (!ioRunner.wants(name))
			continue;
		const auto scn = makeAssemblyScene(true);
		scn->getPhysicsSettings().gravity = {0.f, 0.f, 0.f};
		scene::Entity root;
		for (const auto handle: scn->view<scene::component::MeshRenderer>()) {
			scene::Entity part{handle, scn.get()};
			auto& [body] = part.addComponent<scene::component::PhysicBody>();
			body.type = scene::SceneBody::BodyType::Dynamic;
			body.dimension = scene::SceneBody::Dimension::Space;
			body.part = !part.hasComponent<scene::component::AssemblyDrawing>();
			if (!body.part)
				root = part;
		}
		if (bending)
			root.getComponent<scene::component::AssemblyDrawing>().flexibility = 1.f;
		scn->onStartRuntime();
		float push = 1e4f;
		const auto frame = [&]() -> void {
			push = -push;
			physics::PhysicCommand::addForce(root, {push, 0.f, 0.f});
			scn->onUpdateRuntime(step, true);
		};
		for (int warmUp = 0; warmUp < 4; ++warmUp) {
			frame();
			if (auto* scheduler = scn->getTaskScheduler(); scheduler != nullptr)
				scheduler->waitEmptyQueue();
		}
		ioRunner.measure(name, g_Parts, frame);
		ioRunner.metric(name + "_uploads", scn->getCullingStatistics().partBendUploads, "bend buffers (last frame)");
		scn->onEndRuntime();
	}
}

// The deflections alone: ten chains of fifty parts hanging from the root.
void runFlexBench(Runner& ioRunner) {
	constexpr uint32_t chains = 10;
	std::vector<scene::render::FlexLink> links(g_Parts);
	for (uint32_t p = 1; p < g_Parts; ++p)
		links[p] = {.id = p,
					.parent = p > chains ? p - chains : 0,
					.place = {static_cast<float>(p % chains), static_cast<float>(p / chains), 0.f},
					.size = 0.9f,
					.radius = 0.8f};
	scene::render::AssemblyFlex flex;
	flex.setLinks(links);
	float load = 100.f;
	ioRunner.measure("assembly/bend/500_parts", g_Parts, [&]() -> void {
		load = -load;
		for (uint32_t p = 1; p < g_Parts; ++p) flex.setLoad(p, {load, 0.f, 0.f}, {0.f, 0.f, load});
		flex.step({.flexibility = 1.f, .maxBend = 10.f}, 1.0 / 60.0);
	});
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

// The exposed areas of 500 parts (a new direction drawn, then one kept), and the loads through their links.
void runBodyBenches(Runner& ioRunner) {
	constexpr float pitch = 0.1f;
	scene::Scene scn;
	auto root = scn.createEntity("Assembly");
	const auto addBody = [](scene::Entity& ioEntity, const bool iPart) -> void {
		auto& [body] = ioEntity.addComponent<scene::component::PhysicBody>();
		body.type = scene::SceneBody::BodyType::Dynamic;
		body.dimension = scene::SceneBody::Dimension::Space;
		body.shape = scene::SceneBody::Shape::Capsule;
		body.colliderSize = {0.9f, 1.4f, 0.9f};
		body.part = iPart;
	};
	addBody(root, false);
	for (uint32_t p = 1; p < g_Parts; ++p) {
		auto part = scn.createEntity("Part");
		addBody(part, true);
		scn.setParent(part, root);
		part.getComponent<scene::component::Transform>().transform.translation() = {
				static_cast<float>(p % 10) - 4.5f, 1.5f + static_cast<float>(p / 100),
				static_cast<float>((p / 10) % 10) - 4.5f};
	}
	physics::PhysicCommand::init(scn);
	std::vector<physics::PhysicCommand::PartExposure> areas;
	// Eight directions a few degrees apart: more than the views an assembly keeps, each one is drawn again.
	uint32_t turn = 0;
	ioRunner.measure("assembly/exposure/500_parts_new_direction", g_Parts, [&]() -> void {
		physics::PhysicCommand::readExposedAreas(root, {1.f, static_cast<float>(turn++ % 8) * pitch, 0.f}, areas);
	});
	ioRunner.measure("assembly/exposure/500_parts_kept", g_Parts,
					 [&]() -> void { physics::PhysicCommand::readExposedAreas(root, {1.f, 0.f, 0.f}, areas); });
	// A step of the same assembly alone, then with its loads read.
	scn.getPhysicsSettings().gravity = {0.f, 0.f, 0.f};
	physics::PhysicCommand::init(scn);
	ioRunner.measure("assembly/loads/500_parts_unread", g_Parts, [&]() -> void { physics::PhysicCommand::step(scn); });
	std::vector<physics::PhysicCommand::PartLoad> loads;
	ioRunner.measure("assembly/loads/500_parts_read", g_Parts, [&]() -> void {
		physics::PhysicCommand::addForce(root, {1.f, 0.f, 0.f});
		physics::PhysicCommand::step(scn);
		physics::PhysicCommand::readLoads(root, loads);
	});
	physics::PhysicCommand::destroy(scn);
}

// One heat step of 500 parts: a chain of branches, and a link of its own for one part out of ten.
void runHeatBenches(Runner& ioRunner) {
	std::vector<physics::HeatNode> nodes(g_Parts);
	std::vector<physics::HeatLink> links;
	for (uint32_t p = 1; p < g_Parts; ++p) {
		nodes[p].temperature = 250.0 + static_cast<double>(p % 100);
		nodes[p].radiation = 4.5e-8;
		links.push_back({.first = p, .second = p / 3, .conductance = 10.0});
		if (p % 10 == 0)
			links.push_back({.first = p, .second = p - 7, .conductance = 5.0});
	}
	nodes[0].power = 1000.0;
	physics::HeatSolver solver;
	ioRunner.measure("assembly/heat/500_parts", g_Parts, [&]() -> void { solver.solve(nodes, links, 1.0 / 60.0); });
}

}// namespace

void runAssemblyBenches(Runner& ioRunner) {
	if (!ioRunner.wants("assembly"))
		return;
	runBodyBenches(ioRunner);
	runHeatBenches(ioRunner);
	runFlexBench(ioRunner);
	useMeshStack();
	runMergedFrames(ioRunner);
	runHeatedFrame(ioRunner);
	runBendingFrames(ioRunner);
	runImpostorFrames(ioRunner);
	engineRenderer().setRenderStack(renderer::RenderStack{});
}

}// namespace owl::bench
