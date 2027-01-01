/**
 * @file FrameBench.cpp
 * @author Silmaen
 * @date 05/10/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "FrameBench.h"

#include "AppContext.h"
#include "FrameBenchStats.h"
#include "core/Log.h"
#include "session/HeadlessSession.h"

#include <app/Application.h>
#include <app/EngineContext.h>
#include <core/Core.h>
#include <core/YamlEmitter.h>
#include <core/YamlNode.h>
#include <data/assets/pack/ExtensionManifest.h>
#include <data/assets/pack/ExtensionRegistry.h>
#include <renderer/RendererVoxel.h>
#include <renderer/gpu/RenderDevice.h>
#include <scene/Replay.h>
#include <scene/SettingsManager.h>

#include <algorithm>
#include <charconv>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <exception>
#include <format>
#include <fstream>
#include <functional>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>

namespace owl::nest::runner {

namespace {

// Extra frames allowed after the measure for the late GPU timings to come back.
constexpr uint32_t g_maxCooldown = 16;

auto parseUnsigned(const std::string_view iText, uint32_t& oValue) -> bool {
	const std::string text{iText};
	const char* const end = text.c_str() + text.size();
	const auto [ptr, ec] = std::from_chars(text.c_str(), end, oValue);
	return ec == std::errc{} && ptr == end;
}

auto parseDouble(const std::string_view iText, double& oValue) -> bool {
	const std::string text{iText};
	const char* const end = text.c_str() + text.size();
	const auto [ptr, ec] = std::from_chars(text.c_str(), end, oValue);
	return ec == std::errc{} && ptr == end;
}

auto parseSize(const std::string_view iText, math::vec2ui& oSize) -> bool {
	const auto sep = iText.find('x');
	if (sep == std::string_view::npos)
		return false;
	uint32_t width = 0;
	uint32_t height = 0;
	if (!parseUnsigned(iText.substr(0, sep), width) || !parseUnsigned(iText.substr(sep + 1), height) || width == 0 ||
		height == 0)
		return false;
	oSize = {width, height};
	return true;
}

auto parsePoint(const std::string_view iText, math::vec2ui& oPoint) -> bool {
	const auto sep = iText.find(',');
	if (sep == std::string_view::npos)
		return false;
	uint32_t x = 0;
	uint32_t y = 0;
	if (!parseUnsigned(iText.substr(0, sep), x) || !parseUnsigned(iText.substr(sep + 1), y))
		return false;
	oPoint = {x, y};
	return true;
}

auto backendName(const renderer::gpu::RenderAPI::Type iType) -> std::string_view {
	switch (iType) {
		case renderer::gpu::RenderAPI::Type::Null:
			return "null";
		case renderer::gpu::RenderAPI::Type::OpenGL:
			return "opengl";
		case renderer::gpu::RenderAPI::Type::Vulkan:
			return "vulkan";
		case renderer::gpu::RenderAPI::Type::WebGpu:
			return "webgpu";
	}
	return "unknown";
}

auto escapeJson(const std::string_view iText) -> std::string {
	std::string out;
	out.reserve(iText.size());
	for (const char c: iText) {
		if (c == '"' || c == '\\') {
			out.push_back('\\');
			out.push_back(c);
		} else if (static_cast<unsigned char>(c) < 0x20) {
			out += std::format("\\u{:04x}", static_cast<unsigned>(c));
		} else {
			out.push_back(c);
		}
	}
	return out;
}

// One reported series: name and per-sample accessor (nothing when the sample has no value).
struct Series {
	std::string_view name;
	std::function<std::optional<double>(const FrameSample&)> value;
};

auto makeSeries() -> std::vector<Series> {
	using S = FrameSample;
	const auto counter = [](uint64_t S::* iField) -> std::function<std::optional<double>(const S&)> {
		return [iField](const S& iSample) -> std::optional<double> { return static_cast<double>(iSample.*iField); };
	};
	return {
			{"cpu_total_ms", [](const S& iS) -> std::optional<double> { return iS.cpuTotalMs; }},
			{"cpu_begin_frame_ms", [](const S& iS) -> std::optional<double> { return iS.app.beginFrameMs; }},
			{"cpu_pace_wait_ms", [](const S& iS) -> std::optional<double> { return iS.paceWaitMs; }},
			{"cpu_scene_update_ms",
			 [](const S& iS) -> std::optional<double> {
				 return std::max(0.0, iS.scene.totalMs - iS.scene.scriptsMs - iS.scene.physicsMs - iS.scene.renderMs);
			 }},
			{"cpu_scripts_ms", [](const S& iS) -> std::optional<double> { return iS.scene.scriptsMs; }},
			{"cpu_physics_ms", [](const S& iS) -> std::optional<double> { return iS.scene.physicsMs; }},
			{"cpu_render_prep_ms", [](const S& iS) -> std::optional<double> { return iS.scene.renderMs; }},
			{"cpu_runner_other_ms",
			 [](const S& iS) -> std::optional<double> { return std::max(0.0, iS.app.layersMs - iS.scene.totalMs); }},
			{"cpu_gui_ms", [](const S& iS) -> std::optional<double> { return iS.app.guiMs; }},
			{"cpu_submit_ms", [](const S& iS) -> std::optional<double> { return iS.app.endFrameMs; }},
			{"cpu_present_ms", [](const S& iS) -> std::optional<double> { return iS.app.presentMs; }},
			{"cpu_other_ms", [](const S& iS) -> std::optional<double> { return iS.app.soundMs + iS.app.schedulerMs; }},
			{"gpu_busy_ms",
			 [](const S& iS) -> std::optional<double> {
				 if (!iS.gpu.has_value() || iS.gpu->intervalCount == 0)
					 return std::nullopt;
				 return iS.gpu->busyMs;
			 }},
			{"gpu_span_ms",
			 [](const S& iS) -> std::optional<double> {
				 if (!iS.gpu.has_value() || iS.gpu->intervalCount == 0)
					 return std::nullopt;
				 return iS.gpu->spanMs;
			 }},
			{"render_scale", [](const S& iS) -> std::optional<double> { return iS.renderScale; }},
			{"draw_calls", counter(&S::drawCalls)},
			{"submits", counter(&S::submits)},
			{"queue_wait_idle", counter(&S::queueWaitIdles)},
			{"device_wait_idle", counter(&S::deviceWaitIdles)},
			{"fence_wait", counter(&S::fenceWaits)},
	};
}

auto collect(const std::vector<FrameSample>& iSamples, const Series& iSeries) -> std::vector<double> {
	std::vector<double> values;
	values.reserve(iSamples.size());
	for (const auto& sample: iSamples)
		if (const auto value = iSeries.value(sample); value.has_value())
			values.push_back(*value);
	return values;
}

auto jsonNumber(const std::optional<double>& iValue) -> std::string {
	if (!iValue.has_value())
		return "null";
	return std::format("{:.4f}", *iValue);
}

// Scene name a replay records: the scene path relative to its project, its file name without a project.
auto replaySceneName(const std::filesystem::path& iScene, const std::filesystem::path& iProject) -> std::string {
	if (iProject.empty())
		return iScene.filename().generic_string();
	std::error_code ec;
	const auto name = relative(iScene, iProject, ec);
	return ec ? iScene.filename().generic_string() : name.generic_string();
}

// Costliest lines of each detail section of the report.
constexpr size_t g_detailLines = 20;

// CPU time and draw calls of the render passes, averaged over the frames.
auto passCosts(const std::vector<FrameSample>& iSamples) -> std::vector<CostLine> {
	std::vector<CostEntry> entries;
	for (const auto& sample: iSamples)
		for (const auto& pass: sample.passes)
			entries.push_back(
					{.name = pass.name, .detail = {}, .ms = pass.cpuMs, .draws = static_cast<double>(pass.drawCalls)});
	return rankCosts(entries, iSamples.size(), g_detailLines);
}

// CPU time of the script callbacks, averaged over the frames; the name is the script file.
auto callbackCosts(const std::vector<FrameSample>& iSamples) -> std::vector<CostLine> {
	std::vector<CostEntry> entries;
	for (const auto& sample: iSamples)
		for (const auto& call: sample.callbacks)
			entries.push_back({.name = call.script, .detail = call.callback, .ms = call.ms, .draws = 0.0});
	return rankCosts(entries, iSamples.size(), g_detailLines);
}

}// namespace

auto parseBackend(const std::string_view iName) -> std::optional<renderer::gpu::RenderAPI::Type> {
	if (iName == "vulkan")
		return renderer::gpu::RenderAPI::Type::Vulkan;
	if (iName == "opengl")
		return renderer::gpu::RenderAPI::Type::OpenGL;
	if (iName == "null")
		return renderer::gpu::RenderAPI::Type::Null;
	return std::nullopt;
}

auto hasFrameBenchFlag(const int iArgc, char** iArgv) -> bool {
	const std::span args(iArgv, static_cast<size_t>(std::max(iArgc, 0)));
	return std::ranges::any_of(args, [](const char* iArg) -> bool {
		return iArg != nullptr && std::string_view{iArg} == "--frame-bench";
	});
}

// NOLINTNEXTLINE(readability-function-cognitive-complexity)
auto parseFrameBenchOptions(const int iArgc, char** iArgv, const std::filesystem::path& iCallerDir)
		-> expected<FrameBenchOptions, std::string> {
	FrameBenchOptions options;
	bool framesGiven = false;
	const std::span args(iArgv, static_cast<size_t>(std::max(iArgc, 0)));
	const auto resolve = [&iCallerDir](const std::string_view iPath) -> std::filesystem::path {
		const std::filesystem::path path{iPath};
		return path.is_absolute() ? path : (iCallerDir / path).lexically_normal();
	};
	for (size_t i = 1; i < args.size(); ++i) {
		const std::string_view arg{args[i]};
		const bool hasValue = i + 1 < args.size();
		const std::string_view value = hasValue ? std::string_view{args[i + 1]} : std::string_view{};
		const auto badValue = [&arg, &value]() -> unexpected<std::string> {
			return unexpected<std::string>{std::format("invalid value '{}' for {}", value, arg)};
		};
		if (arg == "--vsync") {
			options.vSync = true;
			continue;
		}
		if (arg == "--validation") {
			options.validation = true;
			continue;
		}
		if (arg == "--hot-reload") {
			options.hotReload = true;
			continue;
		}
		if (!hasValue)
			return unexpected<std::string>{std::format("missing value for {}", arg)};
		++i;
		if (arg == "--frame-bench") {
			options.scene = resolve(value);
		} else if (arg == "--project") {
			options.project = resolve(value);
		} else if (arg == "--assets") {
			options.assets.push_back(resolve(value));
		} else if (arg == "--mods") {
			options.mods.push_back(resolve(value));
			if (!exists(options.mods.back()))
				return unexpected<std::string>{std::format("mods {} not found", options.mods.back().string())};
		} else if (arg == "--user-dir") {
			// The directory is applied by the runner before the application starts.
			options.userSettings = true;
		} else if (arg == "--out") {
			options.out = resolve(value);
		} else if (arg == "--capture") {
			options.capture = resolve(value);
		} else if (arg == "--pick") {
			if (math::vec2ui point; parsePoint(value, point))
				options.picks.push_back(point);
			else
				return badValue();
		} else if (arg == "--frames") {
			if (!parseUnsigned(value, options.frames) || options.frames == 0)
				return badValue();
			framesGiven = true;
		} else if (arg == "--replay") {
			options.replay = resolve(value);
		} else if (arg == "--warmup") {
			if (!parseUnsigned(value, options.warmup))
				return badValue();
		} else if (arg == "--size") {
			if (!parseSize(value, options.size))
				return badValue();
		} else if (arg == "--timestep-ms") {
			if (!parseDouble(value, options.timeStepMs) || options.timeStepMs <= 0.0)
				return badValue();
		} else if (arg == "--backend") {
			const auto backend = parseBackend(value);
			if (!backend)
				return badValue();
			options.backend = *backend;
		} else {
			return unexpected<std::string>{std::format("unknown option {}", arg)};
		}
	}
	if (options.scene.empty())
		return unexpected<std::string>{"--frame-bench needs a scene file"};
	if (!exists(options.scene))
		return unexpected<std::string>{std::format("scene file {} not found", options.scene.string())};
	if (options.project.empty())
		options.project = session::findProjectDirectory(options.scene);
	if (!options.replay.empty()) {
		if (!exists(options.replay))
			return unexpected<std::string>{std::format("replay file {} not found", options.replay.string())};
		auto replay = scene::Replay::loadFile(options.replay);
		if (!replay)
			return unexpected<std::string>{
					std::format("cannot read the replay {} ({})", options.replay.string(), replay.error())};
		const auto sceneName = replaySceneName(options.scene, options.project);
		// OwlRunner records the path it loaded, Owl Nest and the scenarios the path in the project.
		if (replay->scene != sceneName && !replay->scene.ends_with("/" + sceneName))
			return unexpected<std::string>{std::format("replay {} records scene '{}', not '{}'",
													   options.replay.string(), replay->scene, sceneName)};
		// Without --frames the measure is bounded by the replay alone.
		if (!framesGiven)
			options.frames = 0;
	}
	return options;
}

auto getProjectExtensions(const std::filesystem::path& iProject) -> std::vector<std::filesystem::path> {
	if (iProject.empty())
		return {};
	std::vector<std::string> disabled;
	if (const auto projectFile = iProject / "owl_project.yml"; exists(projectFile)) {
		try {
			const auto document = core::YamlDocument::fromFile(projectFile);
			const auto project = document->getRoot()["OwlProject"];
			if (const auto ids = project ? project["disabledExtensions"] : core::YamlNode{}; ids && ids.isSequence())
				for (const auto id: ids) disabled.push_back(id.as<std::string>());
		} catch (const std::exception& iEx) {
			OWL_WARN("FrameBench: Cannot read the disabled extensions of '{}' ({}).", projectFile.string(), iEx.what())
		}
	}
	return data::assets::pack::ExtensionRegistry::listSources(iProject / data::assets::pack::g_projectExtensionsFolder,
															  disabled);
}

FrameBench::FrameBench(FrameBenchOptions iOptions)
	: m_options{std::move(iOptions)}, m_stepDuration{std::chrono::duration_cast<core::Timestep::duration>(
											  std::chrono::duration<double, std::milli>{m_options.timeStepMs})} {
	m_samples.reserve(m_options.frames);
}

void FrameBench::onEngineReady() {
	if (m_options.processStart != core::Timestep::time_point{})
		m_startupEngineMs =
				std::chrono::duration<double, std::milli>(core::Timestep::clock::now() - m_options.processStart)
						.count();
}

void FrameBench::start() {
	auto& app = app::Application::get();
	app.setFrameTimingsEnabled(true);
	appRenderer().getDevice().setGpuTimestampsEnabled(true);
	appRenderer().getRenderGraph().setTimingEnabled(true);
	m_gpuTimed = appRenderer().getDevice().hasGpuTimestamps();
	m_device = appRenderer().getDevice().getDeviceName();
	// The backend that runs, which differs from the requested one after a fallback (Vulkan to OpenGL).
	m_options.backend = appRenderer().getDevice().getApi();
	m_presentMode = appRenderer().getDevice().getPresentMode();
	m_windowSize = app.getWindow().getSize();
	if (m_options.userSettings)
		app.getEngineContext().getSettings().loadUserSettings();
	app.getEngineContext().getSettings().applyQuality();
	// A capture is compared to a reference image: mesh every voxel chunk in its frame, as a fixed frame count needs.
	if (!m_options.capture.empty()) {
		auto& voxelCache = app.getEngineContext().getVoxelMeshCache();
		auto meshing = appRenderer().getVoxel().getMeshingConfig(voxelCache);
		meshing.async = false;
		appRenderer().getVoxel().setMeshingConfig(voxelCache, meshing);
	}
	if (m_options.frames == 0)
		OWL_INFO("FrameBench: '{}' on {} ({}, present {}), {} warm-up frames, then the replay '{}'.",
				 m_options.scene.filename().string(), backendName(m_options.backend), m_device, m_presentMode,
				 m_options.warmup, m_options.replay.filename().string())
	else
		OWL_INFO("FrameBench: '{}' on {} ({}, present {}), {} warm-up and {} measured frames.",
				 m_options.scene.filename().string(), backendName(m_options.backend), m_device, m_presentMode,
				 m_options.warmup, m_options.frames)
}

void FrameBench::onFrameStart(const bool iReplayOver, const uint64_t iReplayTicks) {
	const auto now = core::Timestep::clock::now();
	if (m_calls == 0 && m_options.processStart != core::Timestep::time_point{})
		m_startupFirstFrameMs = std::chrono::duration<double, std::milli>(now - m_options.processStart).count();
	const auto counters = appRenderer().getDevice().getRenderCounters();
	// The passes run since the last frame start, the warm-up ones included, are dropped when not measured.
	auto passes = appRenderer().getRenderGraph().takePassTimings();
	if (m_current.has_value()) {
		auto& sample = m_samples[*m_current];
		sample.passes = std::move(passes);
		sample.cpuTotalMs = std::chrono::duration<double, std::milli>(now - m_frameStart).count();
		sample.app = app::Application::get().getLastFrameTimings();
		sample.renderScale = static_cast<double>(appRenderer().getQuality().renderScale);
		sample.drawCalls = counters.drawCalls - m_counters.drawCalls;
		sample.submits = counters.submits - m_counters.submits;
		sample.queueWaitIdles = counters.queueWaitIdles - m_counters.queueWaitIdles;
		sample.deviceWaitIdles = counters.deviceWaitIdles - m_counters.deviceWaitIdles;
		sample.fenceWaits = counters.fenceWaits - m_counters.fenceWaits;
		sample.paceWaitMs = counters.paceWaitMs - m_counters.paceWaitMs;
		m_current.reset();
	}
	m_frameStart = now;
	m_counters = counters;
	m_replayTicks = iReplayTicks;
	collectGpuTimings();
	m_step.forceUpdate(m_stepDuration);

	const uint64_t index = m_calls++;
	const bool countReached =
			m_options.frames != 0 && index >= static_cast<uint64_t>(m_options.warmup) + m_options.frames;
	if (!iReplayOver && index >= m_options.warmup && !countReached) {
		FrameSample sample;
		sample.gpuFrameId = appRenderer().getDevice().getGpuFrameId();
		m_samples.push_back(sample);
		m_current = m_samples.size() - 1;
		return;
	}
	if (!iReplayOver && index < m_options.warmup)
		return;
	const bool gpuMissing = m_gpuTimed && std::ranges::any_of(m_samples, [](const FrameSample& iSample) -> bool {
								return !iSample.gpu.has_value();
							});
	if (!gpuMissing || ++m_cooldown > g_maxCooldown)
		m_done = true;
}

void FrameBench::onSceneUpdated(const scene::RuntimeTimings& iTimings,
								const std::vector<scene::ScriptCallbackTime>& iCallbacks) {
	if (!m_current.has_value())
		return;
	m_samples[*m_current].scene = iTimings;
	m_samples[*m_current].callbacks = iCallbacks;
}

void FrameBench::collectGpuTimings() {
	for (const auto& timing: appRenderer().getDevice().popGpuFrameTimings()) m_gpuPending[timing.frameId] = timing;
	if (m_gpuPending.empty())
		return;
	for (auto& sample: m_samples) {
		if (sample.gpu.has_value())
			continue;
		if (const auto it = m_gpuPending.find(sample.gpuFrameId); it != m_gpuPending.end()) {
			sample.gpu = it->second;
			m_gpuPending.erase(it);
		}
	}
	m_gpuPending.clear();
}

auto FrameBench::finish(const bool iInterrupted) -> int {
	if (m_finished)
		return iInterrupted ? 3 : 0;
	m_finished = true;
	m_interrupted = iInterrupted;
	collectGpuTimings();
	if (m_current.has_value()) {
		m_samples.pop_back();
		m_current.reset();
	}
	if (m_samples.empty() && !m_options.replay.empty())
		OWL_WARN("FrameBench: The replay ended within the {} warm-up frames, nothing is measured.", m_options.warmup)
	app::Application::get().setFrameTimingsEnabled(false);
	appRenderer().getDevice().setGpuTimestampsEnabled(false);
	appRenderer().getRenderGraph().setTimingEnabled(false);
	// Not std::println: on MinGW its console path lives in libstdc++exp, which nothing links.
	std::fputs(std::format("{}\n", toText()).c_str(), stdout);
	int code = iInterrupted ? 3 : 0;
	if (!m_options.out.empty()) {
		std::error_code ec;
		if (m_options.out.has_parent_path())
			std::filesystem::create_directories(m_options.out.parent_path(), ec);
		std::ofstream file(m_options.out);
		if (file.good()) {
			file << toJson();
			OWL_INFO("FrameBench: Report written to '{}'.", m_options.out.string())
		} else {
			OWL_ERROR("FrameBench: Cannot write the report '{}'.", m_options.out.string())
			code = 5;
		}
	}
	return code;
}

auto FrameBench::toJson() const -> std::string {
	std::string json = "{\n";
	json += std::format("  \"tool\": \"OwlRunner --frame-bench\",\n");
	json += std::format("  \"engine_version\": \"{}\",\n", getVersionFullString());
#if defined(NDEBUG)
	json += "  \"build\": \"release\",\n";
#else
	json += "  \"build\": \"debug\",\n";
#endif
	json += std::format("  \"scene\": \"{}\",\n", escapeJson(m_options.scene.generic_string()));
	json += std::format("  \"backend\": \"{}\",\n", backendName(m_options.backend));
	json += std::format("  \"device\": \"{}\",\n", escapeJson(m_device));
	json += std::format("  \"present_mode\": \"{}\",\n", escapeJson(m_presentMode));
	json += std::format("  \"vsync_requested\": {},\n", m_options.vSync);
	json += std::format("  \"hot_reload\": {},\n", m_options.hotReload);
	json += std::format("  \"gpu_timestamps\": {},\n", m_gpuTimed);
	json += std::format("  \"window\": [{}, {}],\n", m_windowSize.x(), m_windowSize.y());
	json += std::format("  \"timestep_ms\": {:.4f},\n", m_options.timeStepMs);
	json += std::format("  \"warmup\": {},\n", m_options.warmup);
	json += std::format("  \"frames_requested\": {},\n", m_options.frames);
	json += std::format("  \"frames_measured\": {},\n", m_samples.size());
	json += std::format("  \"interrupted\": {},\n", m_interrupted);
	if (!m_options.replay.empty()) {
		json += std::format("  \"replay\": \"{}\",\n", escapeJson(m_options.replay.filename().generic_string()));
		json += std::format("  \"replay_ticks\": {},\n", m_replayTicks);
	}
	json += std::format("  \"startup_ms\": {{\"engine_ready\": {}, \"first_frame\": {}}},\n",
						jsonNumber(m_startupEngineMs), jsonNumber(m_startupFirstFrameMs));
	const auto series = makeSeries();
	json += "  \"summary\": {\n";
	for (size_t s = 0; s < series.size(); ++s) {
		const auto stat = summarize(collect(m_samples, series[s]));
		json += std::format("    \"{}\": {{\"count\": {}, \"median\": {:.4f}, \"p95\": {:.4f}, \"p99\": {:.4f}, "
							"\"iqr\": {:.4f}, \"mean\": {:.4f}, \"min\": {:.4f}, \"max\": {:.4f}}}{}\n",
							series[s].name, stat.count, stat.median, stat.p95, stat.p99, stat.iqr, stat.mean, stat.min,
							stat.max, s + 1 < series.size() ? "," : "");
	}
	json += "  },\n";
	json += "  \"passes\": [\n";
	const auto passes = passCosts(m_samples);
	for (size_t i = 0; i < passes.size(); ++i)
		json += std::format("    {{\"name\": \"{}\", \"cpu_ms_mean\": {:.4f}, \"draw_calls_mean\": {:.4f}}}{}\n",
							escapeJson(passes[i].name), passes[i].meanMs, passes[i].meanDraws,
							i + 1 < passes.size() ? "," : "");
	json += "  ],\n";
	json += "  \"script_callbacks\": [\n";
	const auto callbacks = callbackCosts(m_samples);
	for (size_t i = 0; i < callbacks.size(); ++i)
		json += std::format("    {{\"script\": \"{}\", \"callback\": \"{}\", \"cpu_ms_mean\": {:.4f}}}{}\n",
							escapeJson(callbacks[i].name), escapeJson(callbacks[i].detail), callbacks[i].meanMs,
							i + 1 < callbacks.size() ? "," : "");
	json += "  ],\n";
	json += "  \"samples\": [\n";
	for (size_t i = 0; i < m_samples.size(); ++i) {
		json += "    {";
		for (size_t s = 0; s < series.size(); ++s)
			json += std::format("\"{}\": {}{}", series[s].name, jsonNumber(series[s].value(m_samples[i])),
								s + 1 < series.size() ? ", " : "");
		json += i + 1 < m_samples.size() ? "},\n" : "}\n";
	}
	json += "  ]\n}\n";
	return json;
}

auto FrameBench::toText() const -> std::string {
	std::string text = std::format("Frame bench: {} | backend {} | device {} | present {} | {} frames{}\n",
								   m_options.scene.filename().string(), backendName(m_options.backend), m_device,
								   m_presentMode, m_samples.size(), m_interrupted ? " (interrupted)" : "");
	if (m_startupFirstFrameMs.has_value())
		text += std::format("start-up: engine ready {:.1f} ms, first frame {:.1f} ms\n",
							m_startupEngineMs.value_or(0.0), *m_startupFirstFrameMs);
	text += std::format("{:<22} {:>6} {:>10} {:>10} {:>10} {:>10} {:>10}\n", "series", "count", "median", "p95", "p99",
						"iqr", "max");
	for (const auto& series: makeSeries()) {
		const auto stat = summarize(collect(m_samples, series));
		text += std::format("{:<22} {:>6} {:>10.4f} {:>10.4f} {:>10.4f} {:>10.4f} {:>10.4f}\n", series.name, stat.count,
							stat.median, stat.p95, stat.p99, stat.iqr, stat.max);
	}
	text += "\nrender passes (mean per frame, costliest first)\n";
	text += std::format("{:<48} {:>12} {:>12}\n", "pass", "cpu_ms", "draws");
	for (const auto& line: passCosts(m_samples))
		text += std::format("{:<48} {:>12.4f} {:>12.2f}\n", line.name, line.meanMs, line.meanDraws);
	text += "\nscript callbacks (mean per frame, costliest first)\n";
	text += std::format("{:<56} {:<24} {:>12}\n", "script", "callback", "cpu_ms");
	for (const auto& line: callbackCosts(m_samples))
		text += std::format("{:<56} {:<24} {:>12.4f}\n", line.name, line.detail, line.meanMs);
	return text;
}

}// namespace owl::nest::runner
