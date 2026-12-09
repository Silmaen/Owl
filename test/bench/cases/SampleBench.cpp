/**
 * @file SampleBench.cpp
 * @author Silmaen
 * @date 05/10/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "cases/Cases.h"

#include <renderer/CameraEditor.h>
#include <renderer/Renderer.h>
#include <renderer/Renderer2D.h>
#include <scene/Entity.h>
#include <scene/SceneSerializer.h>

#include <algorithm>
#include <chrono>
#include <filesystem>
#include <format>
#include <string>
#include <vector>

namespace owl::bench {

void runSampleBenches(Runner& ioRunner) {
	if (!ioRunner.wants("sample"))
		return;
	const auto scenes = std::filesystem::path(OWL_BENCH_SOURCE_DIR) / "engine_demo" / "scenes";
	if (!exists(scenes))
		return;
	std::vector<std::filesystem::path> files;
	for (const auto& entry: std::filesystem::directory_iterator(scenes))
		if (entry.path().extension() == ".owl")
			files.push_back(entry.path());
	std::ranges::sort(files);
	core::Timestep step;
	step.forceUpdate(std::chrono::microseconds(16667));
	const renderer::CameraEditor camera;
	for (const auto& file: files) {
		const std::string label = file.stem().string();
		shared<scene::Scene> scn;
		const auto load = [&]() -> void {
			const scene::SceneSerializer loader(scn);
			doNotOptimize(loader.deserialize(file));
		};
		if (const std::string loadName = std::format("sample/load/{}", label); ioRunner.wants(loadName))
			ioRunner.measureWithSetup(loadName, 1, [&]() -> void { scn = mkShared<scene::Scene>(); }, load);
		else {
			scn = mkShared<scene::Scene>();
			load();
		}
		ioRunner.metric(std::format("sample/entities/{}", label), static_cast<double>(scn->getAllEntities().size()),
						"entities");
		ioRunner.metric(std::format("sample/file_bytes/{}", label), static_cast<double>(file_size(file)), "bytes");
		scn->onViewportResize({1280, 720});
		// The first frame loads the meshes of the scene: out of the calibration of the batch size.
		scn->onUpdateEditor(step, camera);
		ioRunner.measure(std::format("sample/editor_update/{}", label), 1,
						 [&]() -> void { scn->onUpdateEditor(step, camera); });
		ioRunner.metric(std::format("sample/editor_update/{}_quads", label),
						engineRenderer().get2D().getStats().quadCount, "Renderer2D quads (last frame)");
	}
}

}// namespace owl::bench
