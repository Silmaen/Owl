/**
 * @file LargeWorldBench.cpp
 * @author Silmaen
 * @date 30/10/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "cases/Cases.h"

#include <app/Application.h>
#include <core/task/Scheduler.h>
#include <data/geometry/MeshLoader.h>
#include <math/Frustum.h>
#include <math/SplineCurve.h>
#include <math/matrixCreation.h>
#include <math/trigonometry.h>
#include <physics/PlanetCollision.h>
#include <renderer/MeshCache.h>
#include <renderer/PlanetScatter.h>
#include <renderer/PlanetTerrain.h>
#include <renderer/Renderer.h>
#include <renderer/Renderer3D.h>
#include <renderer/gpu/RenderDevice.h>
#include <renderer/utils/ImpostorAtlas.h>
#include <renderer/utils/MeshCullingPass.h>
#include <renderer/utils/ScatterCullingPass.h>
#include <scene/Entity.h>
#include <scene/Scene.h>
#include <scene/WorldStreamer.h>
#include <scene/component/Planet.h>
#include <scene/component/PlanetRiver.h>
#include <scene/component/Spline.h>
#include <scene/render/ScatterModels.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <format>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

namespace owl::bench {

namespace {

auto benchSurface() -> shared<const renderer::PlanetSurface> {
	renderer::PlanetSettings settings;
	settings.radius = 6.4e6;
	settings.heightScale = 8000.f;
	settings.maxLevel = 14;
	settings.chunkResolution = 16;
	renderer::PlanetHeightMap heights{.size = {256, 256}, .values = {}, .packed = {}};
	heights.values.reserve(size_t{256} * 256);
	for (uint32_t y = 0; y < 256; ++y)
		for (uint32_t x = 0; x < 256; ++x)
			heights.values.push_back(static_cast<float>((x * 31 + y * 17) % 256) / 255.f);
	return mkShared<const renderer::PlanetSurface>(settings, std::move(heights), 11);
}

// A small lump of two blended spheres with bumps, 11 km across, its relief from the detail noise.
auto lumpSettings() -> renderer::PlanetSettings {
	renderer::PlanetSettings settings;
	settings.radius = 11000.0;
	settings.shape.kind = renderer::PlanetShapeKind::Spheres;
	settings.shape.spheres = {renderer::PlanetShapeSphere{.centre = {-0.25f, 0.f, 0.05f}, .radius = 0.66f},
							  renderer::PlanetShapeSphere{.centre = {0.42f, -0.06f, -0.05f}, .radius = 0.48f}};
	settings.shape.smoothness = 0.4f;
	settings.shape.noiseAmplitude = 0.08f;
	settings.shape.noiseFrequency = 4.f;
	settings.heightScale = 3100.f;
	settings.seaLevel = 0.f;
	settings.detailAmplitude = 0.02f;
	settings.detailFrequency = 300.f;
	settings.detailOctaves = 8;
	settings.maxLevel = 11;
	settings.lodFactor = 4.f;
	settings.chunkResolution = 32;
	return settings;
}

// Surface objects and ground queries on small free-form bodies, the eye a tenth of a radius over the ground.
void runFreeShapeBenches(Runner& ioRunner) {
	renderer::PlanetSettings ellipsoid = lumpSettings();
	ellipsoid.radius = 7000.0;
	ellipsoid.shape = {.kind = renderer::PlanetShapeKind::Ellipsoid,
					   .axes = {1.f, 0.7f, 0.6f},
					   .spheres = {},
					   .smoothness = 0.2f,
					   .noiseAmplitude = 0.1f,
					   .noiseFrequency = 4.f,
					   .mesh = {}};
	ellipsoid.heightScale = 1000.f;
	const renderer::PlanetSurface small{ellipsoid, {}, 62};
	const math::vec3d up{0.0, 0.0, 1.0};
	const math::vec3d eye = up * (small.getSurfaceRadius(up) + 700.0);
	const renderer::PlanetScatterRule pebbles{.mesh = "meshes/pebble.glb",
											  .density = 0.02f,
											  .layers = {},
											  .distance = 70.f,
											  .seed = 3};
	std::vector<renderer::PlanetChunkKey> cells;
	ioRunner.measure("planet/scatter/select_free_shape", 1, [&]() -> void {
		renderer::selectScatterCells(small, pebbles, eye, cells);
		doNotOptimize(cells.size());
	});
	// Standing on the ground: the cells around the eye, then its objects asked for again, as a script does every frame.
	const math::vec3d ground = up * small.getSurfaceRadius(up);
	ioRunner.measure("planet/scatter/select_ground", 1, [&]() -> void {
		renderer::selectScatterCells(small, pebbles, ground, cells);
		doNotOptimize(cells.size());
	});
	ioRunner.measure("planet/scatter/objects_again", 1, [&]() -> void {
		const auto objects = renderer::findScatterObjects(small, pebbles, ground, 30.0);
		doNotOptimize(objects.size());
	});
	// The matrices of a dense rule in one pass: 64 cells of 1000 objects, alone then shared with the workers.
	renderer::PlanetScatterCell cell;
	for (int index = 0; index < 1000; ++index)
		cell.instances.push_back({.offset = {static_cast<float>(index % 40), static_cast<float>(index / 40), 0.f}});
	scene::render::ScatterModels models;
	for (int index = 0; index < 64; ++index) models.addCell(cell, {0.f, 0.f, 0.f}, {0.f, 0.f, 0.f});
	const scene::render::ScatterView view{.reach = 100.f, .fadeReach = 100.f};
	ioRunner.measure("planet/scatter/matrices", 1, [&]() -> void {
		models.compute(view, nullptr);
		doNotOptimize(models.getModels().front().size());
	});
	ioRunner.measure("planet/scatter/matrices_workers", 1, [&]() -> void {
		models.compute(view, &app::Application::get().getTaskScheduler());
		doNotOptimize(models.getModels().front().size());
	});
	// The same cells with the objects past ten metres drawn as cards of an impostor atlas.
	const auto tree = mkShared<renderer::MeshResource>(
			engineRenderer(), renderer::MeshCache::runtimePath("bench_scatter_card"), data::geometry::LoadedMesh{});
	tree->setGeometry(renderer::MeshGeometry::fromArrays(std::array{0.f, 0.f, 0.f, 1.f, 0.f, 0.f, 0.f, 1.f, 0.f}, {},
														 std::array{0u, 1u, 2u}));
	const renderer::utils::ImpostorAtlas atlas{tree, renderer::utils::ImpostorAtlas::getFileParts(*tree), 64, false};
	const scene::render::ScatterView cardView{.reach = 100.f,
											  .fadeReach = 100.f,
											  .impostor = &atlas,
											  .impostorDistance = 10.f};
	ioRunner.measure("planet/scatter/matrices_impostors", 1, [&]() -> void {
		models.compute(cardView, nullptr);
		doNotOptimize(models.getCards().models.size());
	});
	// The same cells for the GPU to choose the objects, already uploaded: all a pass costs on the CPU.
	auto placed = mkShared<renderer::PlanetScatterCell>(cell);
	placed->extent = 50.0;
	const renderer::utils::ScatterCullingPass::Cell first{.placed = placed,
														  .centre = {0.f, 0.f, 0.f},
														  .eye = {0.f, 0.f, 0.f}};
	const std::vector<renderer::utils::ScatterCullingPass::Cell> drawn(64, first);
	renderer::MeshResource mesh{engineRenderer(), renderer::MeshCache::runtimePath("bench_scatter"),
								data::geometry::LoadedMesh{}};
	mesh.setGeometry(renderer::MeshGeometry::fromArrays(std::array{0.f, 0.f, 0.f, 1.f, 0.f, 0.f, 0.f, 1.f, 0.f}, {},
														std::array{0u, 1u, 2u}));
	renderer::utils::MeshCullingPass culling;
	culling.init(engineRenderer().getDevice());
	renderer::utils::ScatterCullingPass scatter;
	scatter.init(engineRenderer().getDevice(), culling);
	const auto wholeView = math::Frustum::fromViewProjection(math::identity<float, 4>());
	ioRunner.measure("planet/scatter/gpu_cells", 1, [&]() -> void {
		scatter.clear();
		scatter.queue(view, mesh, 1, drawn);
		doNotOptimize(scatter.cull(wholeView, false));
	});
	scatter.shutdown();
	culling.shutdown();
	// The ground under a point of a lump with a crater landform, as `scene.get_planet_ground` reads it.
	scene::component::Planet lump;
	lump.settings = lumpSettings();
	lump.settings.landforms.push_back({.kind = renderer::PlanetLandformKind::Cap,
									   .axis = {1.f, 2.f, 3.f},
									   .angle = 25.f,
									   .width = 8.f,
									   .height = -0.93f});
	std::ignore = lump.getSurface();
	// The rivers of a planet at rest, checked at each frame and each physics step.
	scene::Scene rivers;
	auto world = rivers.createEntity("World");
	world.addComponent<scene::component::Planet>();
	for (int index = 0; index < 24; ++index) {
		auto river = rivers.createEntity("River");
		std::vector<math::SplinePoint> points;
		for (int point = 0; point < 16; ++point)
			points.push_back({.position = {static_cast<float>(point) * 200.f, static_cast<float>(index) * 50.f, 1000.f},
							  .tangentIn = {},
							  .tangentOut = {}});
		river.addComponent<scene::component::Spline>().curve.setPoints(std::move(points));
		river.addComponent<scene::component::PlanetRiver>();
		rivers.setParent(river, world);
	}
	scene::component::syncPlanetRivers(rivers, world);
	ioRunner.measure("planet/rivers/sync_24_at_rest", 1,
					 [&]() -> void { scene::component::syncPlanetRivers(rivers, world); });
	ioRunner.measure("planet/landform/ground_free_shape", 1, [&]() -> void {
		const auto below = lump.getGround({0.0, 13000.0, 0.0});
		doNotOptimize(below.height);
	});
}

// The open sea of a ground view, every chunk over a seabed: its chunks chosen and placed as instances of one grid.
void runOpenSeaBench(Runner& ioRunner) {
	renderer::PlanetSettings settings;
	settings.radius = 6.4e6;
	settings.heightScale = 8000.f;
	settings.maxLevel = 14;
	settings.chunkResolution = 16;
	settings.ocean = true;
	settings.seabed = true;
	settings.seaLevel = 0.5f;
	renderer::PlanetHeightMap heights{.size = {4, 4}, .values = std::vector<float>(16, 0.3f), .packed = {}};
	renderer::PlanetTerrain terrain;
	terrain.setSurface(mkShared<const renderer::PlanetSurface>(settings, std::move(heights), 11));
	const math::vec3d eye{0.0, 6.4e6 + 1500.0, 0.0};
	for (int frame = 0; frame < 200; ++frame) terrain.update(engineRenderer(), eye, false, nullptr);
	std::vector<renderer::MeshInstance> patches;
	const auto choose = [&]() -> void {
		patches.clear();
		const float openDepth = renderer::getPlanetOpenSeaDepth(settings);
		for (const auto& chunk: terrain.getDrawList())
			if (chunk.openSeaDepth >= openDepth)
				patches.push_back({.tint = renderer::getPlanetSeaPatch(chunk.key, 0), .ids = {-1, 0, 0, 0}});
		doNotOptimize(patches.size());
	};
	choose();
	ioRunner.measure("planet/sea/patches", patches.size(), choose);
	ioRunner.metric("planet/sea/patches/drawn", static_cast<double>(terrain.getDrawList().size()), "chunks");
	ioRunner.metric("planet/sea/patches/instanced", static_cast<double>(patches.size()), "chunks");
}

}// namespace

void runLargeWorldBenches(Runner& ioRunner) {
	runFreeShapeBenches(ioRunner);
	runOpenSeaBench(ioRunner);
	const auto surface = benchSurface();
	const math::vec3d nearGround{0.0, 6.4e6 + 1500.0, 0.0};
	std::vector<renderer::PlanetChunkKey> leaves;
	renderer::selectPlanetChunks(surface->getSettings(), nearGround, leaves);
	ioRunner.measure("planet/select/near_ground", leaves.size(), [&]() -> void {
		renderer::selectPlanetChunks(surface->getSettings(), nearGround, leaves);
		doNotOptimize(leaves.size());
	});
	const renderer::PlanetChunkKey key{.face = 2, .level = 10, .x = 512, .y = 512};
	ioRunner.measure("planet/build_chunk/16", 1, [&]() -> void {
		const auto mesh = renderer::buildPlanetChunk(*surface, key);
		doNotOptimize(mesh.vertices.size());
	});
	// Terrain collision around a body resting on the ground: the patches it asks for, one patch built, a ray down.
	const scene::component::PlanetCollision collision;
	const math::vec3d up{0.0, 1.0, 0.0};
	const math::vec3d onGround = up * (surface->getSurfaceRadius(up) + 1.0);
	std::vector<physics::PlanetPatchKey> patches;
	ioRunner.measure("planet/collision/select_patches", 1, [&]() -> void {
		patches.clear();
		physics::selectPlanetPatches(*surface, collision, onGround, 2.0, patches);
		doNotOptimize(patches.size());
	});
	const auto patchKey = physics::findPlanetPatch(up, physics::getPlanetPatchCount(6.4e6, collision.patchSize));
	ioRunner.measure("planet/collision/build_patch/16", 1, [&]() -> void {
		const auto patch = physics::buildPlanetPatch(*surface, collision, patchKey);
		doNotOptimize(patch.vertices.size());
	});
	ioRunner.measure("planet/collision/raycast/100m", 1, [&]() -> void {
		const auto hit = physics::castRayOnPlanet(*surface, collision, onGround + up * 99.0, up * -1.0, 200.0);
		doNotOptimize(hit.has_value());
	});
	// The frame of a planet whose chunks are all built: selection, draw list, cache upkeep.
	renderer::PlanetTerrain terrain;
	terrain.setSurface(surface);
	for (int frame = 0; frame < 200; ++frame) terrain.update(engineRenderer(), nearGround, false, nullptr);
	ioRunner.measure("planet/update/steady", terrain.getStats().selected, [&]() -> void {
		terrain.update(engineRenderer(), nearGround, false, nullptr);
		doNotOptimize(terrain.getDrawList().size());
	});
	// The chunks of that frame a camera on the ground looking along the horizon keeps, relative to its eye.
	const auto frustum =
			math::Frustum::fromViewProjection(math::perspectiveReversedZ(math::radians(60.f), 16.f / 9.f, 0.1f, 1e8f));
	size_t kept = 0;
	for (const auto& chunk: terrain.getDrawList())
		kept += renderer::isPlanetChunkInView(frustum, chunk.center - nearGround, chunk.extent) ? 1u : 0u;
	ioRunner.measure("planet/cull/ground_view", kept, [&]() -> void {
		size_t inView = 0;
		for (const auto& chunk: terrain.getDrawList())
			inView += renderer::isPlanetChunkInView(frustum, chunk.center - nearGround, chunk.extent) ? 1u : 0u;
		doNotOptimize(inView);
	});
	ioRunner.metric("planet/cull/ground_view/drawn", static_cast<double>(terrain.getDrawList().size()), "chunks");
	ioRunner.metric("planet/cull/ground_view/kept", static_cast<double>(kept), "chunks");
	// The frame of a world partition of 4096 declared cells around one source, nothing to load or unload.
	scene::Scene world;
	auto& partition = world.getWorldPartitionSettings();
	partition.enabled = true;
	partition.cellSize = 100.0;
	partition.loadRadius = 0.0;
	partition.unloadRadius = 0.0;
	for (int32_t x = 0; x < 64; ++x)
		for (int32_t z = 0; z < 64; ++z)
			partition.cells.push_back({.coords = {x, 0, z}, .scene = std::format("cells/{}_{}.owl", x, z)});
	partition.cells.push_back({.coords = {-10, 0, -10}, .scene = std::string{}});
	scene::WorldStreamer streamer;
	const std::array sources{scene::StreamPoint{.position = {-950.0, 50.0, -950.0}, .radiusScale = 1.0}};
	streamer.update(world, sources, nullptr);
	ioRunner.measure("world_streaming/update/4096_cells", partition.cells.size(), [&]() -> void {
		streamer.update(world, sources, nullptr);
		doNotOptimize(streamer.getStats().loaded);
	});
}

}// namespace owl::bench
