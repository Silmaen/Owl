/**
 * @file SceneReplay.cpp
 * @author Silmaen
 * @date 04/11/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "owlpch.h"

#include "app/Application.h"
#include "app/EngineContext.h"
#include "input/Input.h"
#include "scene/Scene.h"
#include "scene/WorldHash.h"
#include "window/Window.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <optional>
#include <utility>

namespace owl::scene {

namespace {

auto readCursorCaptured() -> bool {
	return app::Application::instanced() &&
		   app::Application::get().getWindow().getCursorMode() == window::CursorMode::Disabled;
}

}// namespace

auto Scene::setRecordingReplay(const bool iRecord) -> bool {
	if (iRecord && status != Status::Editing) {
		OWL_CORE_WARN("Scene: Recording refused, a replay starts with the runtime.")
		return false;
	}
	m_recordArmed = iRecord;
	if (!iRecord)
		m_recording.reset();
	return true;
}

auto Scene::takeRecordedReplay() -> std::optional<Replay> {
	m_recordArmed = false;
	return std::exchange(m_recording, std::nullopt);
}

auto Scene::takeOverReplay() -> bool {
	if (status == Status::Editing || mp_playback == nullptr) {
		OWL_CORE_WARN("Scene: No replay playing, nothing to take over.")
		return false;
	}
	const auto& replay = *mp_playback;
	const auto played = static_cast<std::ptrdiff_t>(std::min<uint64_t>(m_replayProgress.frame, replay.frames.size()));
	Replay recording{.scene = replay.scene,
					 .seed = replay.seed,
					 .tickRate = replay.tickRate,
					 .maxTicksPerFrame = replay.maxTicksPerFrame,
					 .start = replay.start,
					 .startHash = replay.startHash,
					 .frames = {replay.frames.begin(), std::next(replay.frames.begin(), played)},
					 .checkpoints = {}};
	for (const auto& checkpoint: replay.checkpoints)
		if (checkpoint.frame <= static_cast<uint64_t>(played))
			recording.checkpoints.push_back(checkpoint);
	m_recording = std::move(recording);
	m_recordArmed = true;
	m_framePointer.reset();
	const uint64_t ticks = m_simulationClock.getTotalTickCount();
	m_nextCheckpointTick = (ticks / Replay::checkpointTicks + 1) * Replay::checkpointTicks;
	mp_playback.reset();
	m_replayProgress = {};
	m_nextCheckpoint = 0;
	return true;
}

auto Scene::setPlaybackReplay(const shared<const Replay>& iReplay) -> bool {
	if (iReplay && status != Status::Editing) {
		OWL_CORE_WARN("Scene: Replay refused, a replay starts with the runtime.")
		return false;
	}
	mp_playback = iReplay;
	m_replayProgress = {};
	m_nextCheckpoint = 0;
	if (iReplay)
		m_replayProgress.frameCount = iReplay->frames.size();
	return true;
}

auto Scene::routeUiPointer(const ReplayPointer& iLive) -> std::optional<ReplayPointer> {
	if (isPlayingReplay())
		return mp_playback->frames[static_cast<size_t>(m_replayProgress.frame)].pointer;
	if (m_recording.has_value())
		m_framePointer = iLive;
	return iLive;
}

auto Scene::startReplay() -> input::InputState {
	m_framePointer.reset();
	if (mp_playback != nullptr) {
		const auto& replay = *mp_playback;
		m_replayProgress = {};
		m_replayProgress.frameCount = replay.frames.size();
		m_nextCheckpoint = 0;
		if (replay.seed != m_randomSeed)
			OWL_CORE_WARN("Scene: Replay seed {} differs from the scene seed {}, the replay's applies.", replay.seed,
						  m_randomSeed)
		m_randomSeed = replay.seed;
		m_simulationClock.setSettings({.tickRate = replay.tickRate, .maxTicksPerFrame = replay.maxTicksPerFrame});
		m_simulationClock.reset();
		m_cursorCaptured = false;
		if (m_recordArmed)
			armRecording(replay.start);
		return replay.start;
	}
	m_cursorCaptured = readCursorCaptured();
	const auto held = (mp_engineContext != nullptr ? mp_engineContext->getInput().readState() : input::InputState{});
	if (m_recordArmed)
		armRecording(held);
	return held;
}

void Scene::armRecording(const input::InputState& iStart) {
	const auto& settings = m_simulationClock.getSettings();
	m_recording.emplace();
	m_recording->seed = m_randomSeed;
	m_recording->tickRate = settings.tickRate;
	m_recording->maxTicksPerFrame = settings.maxTicksPerFrame;
	m_recording->start = iStart;
	m_recording->start.wheel = {0.f, 0.f};
	m_recording->start.text.clear();
	m_nextCheckpointTick = Replay::checkpointTicks;
}

void Scene::checkReplayStart() {
	if (!m_recording.has_value() && mp_playback == nullptr)
		return;
	// A replay recorded again while it plays shares the hash of the start.
	const uint64_t hash = computeWorldHash(*this);
	if (m_recording.has_value())
		m_recording->startHash = hash;
	if (mp_playback == nullptr)
		return;
	if (hash != mp_playback->startHash) {
		OWL_CORE_WARN(
				"Scene: Replay start state differs from the recorded one (world hash {:#018x}, recorded {:#018x}).",
				hash, mp_playback->startHash)
		m_replayProgress.divergedFrame = 0;
	}
	if (mp_playback->frames.empty())
		m_replayProgress.finished = true;
}

auto Scene::beginReplayFrame(const core::Timestep& iTimeStep, input::InputState& oInput) -> bool {
	if (isPlayingReplay()) {
		const auto& frame = mp_playback->frames[static_cast<size_t>(m_replayProgress.frame)];
		m_replayTimeStep.forceUpdate(frame.duration);
		oInput = frame.input;
		m_cursorCaptured = frame.cursorCaptured;
		if (m_recording.has_value())
			m_recording->frames.push_back(frame);
		return true;
	}
	oInput = (mp_engineContext != nullptr ? mp_engineContext->getInput().readState() : input::InputState{});
	m_cursorCaptured = readCursorCaptured();
	if (m_recording.has_value())
		m_recording->frames.push_back({.duration = iTimeStep.getDuration(),
									   .input = oInput,
									   .cursorCaptured = m_cursorCaptured,
									   .pointer = std::exchange(m_framePointer, std::nullopt)});
	return false;
}

void Scene::endReplayFrame() {
	const uint64_t ticks = m_simulationClock.getTotalTickCount();
	// A replay recorded again while it plays checks and records the same frames: one hash serves both.
	std::optional<uint64_t> frameHash;
	const auto hashOfFrame = [this, &frameHash]() -> uint64_t {
		if (!frameHash.has_value())
			frameHash = computeWorldHash(*this);
		return *frameHash;
	};
	if (m_recording.has_value() && ticks >= m_nextCheckpointTick) {
		m_recording->checkpoints.push_back({.frame = m_recording->frames.size(), .worldHash = hashOfFrame()});
		while (m_nextCheckpointTick <= ticks) m_nextCheckpointTick += Replay::checkpointTicks;
	}
	if (!isPlayingReplay())
		return;
	auto& progress = m_replayProgress;
	++progress.frame;
	const auto& checkpoints = mp_playback->checkpoints;
	while (m_nextCheckpoint < checkpoints.size() && checkpoints[m_nextCheckpoint].frame < progress.frame)
		++m_nextCheckpoint;
	if (m_nextCheckpoint < checkpoints.size() && checkpoints[m_nextCheckpoint].frame == progress.frame) {
		const auto& checkpoint = checkpoints[m_nextCheckpoint++];
		++progress.checkedCount;
		if (const uint64_t hash = hashOfFrame(); hash != checkpoint.worldHash && !progress.divergedFrame.has_value()) {
			OWL_CORE_WARN("Scene: Replay diverges at frame {} (world hash {:#018x}, recorded {:#018x}).",
						  progress.frame, hash, checkpoint.worldHash)
			progress.divergedFrame = progress.frame;
		}
	}
	if (progress.frame >= progress.frameCount) {
		progress.finished = true;
		OWL_CORE_INFO("Scene: Replay finished after {} frames, {} checkpoints compared{}.", progress.frame,
					  progress.checkedCount, progress.divergedFrame.has_value() ? ", diverged" : "")
	}
}

}// namespace owl::scene
