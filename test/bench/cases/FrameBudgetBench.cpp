/**
 * @file FrameBudgetBench.cpp
 * @author Silmaen
 * @date 30/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "cases/Cases.h"

#include <scene/Entity.h>
#include <scene/Scene.h>
#include <scene/SceneSerializer.h>
#include <scene/component/Tag.h>
#include <scene/component/WorldPosition.h>

#include <array>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>

namespace owl::bench {

namespace {

// A reference view of a large-world scene: its frames are a budget the engine keeps.
struct BudgetView {
	const char* name;
	const char* scene;
	const char* camera;
	std::optional<math::vec3d> eye;
};

// Frames before the measure: the planet chunks and scatter cells of the view are built on the workers meanwhile.
constexpr uint32_t g_settleFrames = 90;

void placeCamera(scene::Scene& ioScene, const char* iCamera, const math::vec3d& iEye) {
	for (const auto [handle, tag]: ioScene.view<scene::component::Tag>().each()) {
		if (tag.tag != iCamera)
			continue;
		scene::Entity camera{handle, &ioScene};
		if (!camera.hasComponent<scene::component::WorldPosition>())
			camera.addComponent<scene::component::WorldPosition>();
		camera.getComponent<scene::component::WorldPosition>().position = iEye;
		ioScene.syncWorldPositions();
		return;
	}
}

auto eyeOf(const scene::Scene& iScene, const char* iCamera) -> math::vec3d {
	for (const auto [handle, tag]: iScene.view<const scene::component::Tag>().each())
		if (tag.tag == iCamera)
			return iScene.getEntityWorldPosition(scene::Entity{handle, const_cast<scene::Scene*>(&iScene)});
	return {};
}

}// namespace

void runFrameBudgetBenches(Runner& ioRunner) {
	if (!ioRunner.wants("budget"))
		return;
	const auto scenes = std::filesystem::path(OWL_BENCH_SOURCE_DIR) / "engine_demo" / "scenes";
	// The cockpit by the station, 400 m over the small free-shaped Pebble, and the ground of the planet walk.
	const std::array views{
			BudgetView{.name = "far_orbit/cockpit", .scene = "far_orbit.owl", .camera = "OrbitCamera", .eye = {}},
			BudgetView{.name = "far_orbit/small_body_close",
					   .scene = "far_orbit.owl",
					   .camera = "OrbitCamera",
					   .eye = math::vec3d{149600002600.0, 700.0, -1800.0}},
			BudgetView{.name = "planet_walk/ground", .scene = "planet_walk.owl", .camera = "", .eye = {}},
	};
	core::Timestep frame;
	frame.forceUpdate(std::chrono::microseconds(16'667));
	for (const auto& view: views) {
		const std::string name = std::string{"budget/frame/"} + view.name;
		if (!ioRunner.wants(name) || !exists(scenes / view.scene))
			continue;
		auto scn = mkShared<scene::Scene>();
		const scene::SceneSerializer loader(scn);
		if (!loader.deserialize(scenes / view.scene))
			continue;
		scn->onViewportResize({1280, 720});
		scn->onStartRuntime();
		if (view.eye)
			placeCamera(*scn, view.camera, *view.eye);
		for (uint32_t index = 0; index < g_settleFrames; ++index) scn->onUpdateRuntime(frame);
		if (view.eye)
			ioRunner.metric(name + "_eye_offset", (eyeOf(*scn, view.camera) - *view.eye).norm(),
							"m from the placed eye");
		ioRunner.measure(name, 1, [&]() -> void { scn->onUpdateRuntime(frame); });
		scn->onEndRuntime();
	}
}

}// namespace owl::bench
