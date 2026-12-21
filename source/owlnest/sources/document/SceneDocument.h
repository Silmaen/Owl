/**
 * @file SceneDocument.h
 * @author Silmaen
 * @date 18/04/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#pragma once

#include "Document.h"
#include "UndoManager.h"
#include "panel/HudEditor.h"
#include "panel/Viewport.h"

#include <scene/Autosave.h>
#include <scene/LevelLoader.h>
#include <scene/LoadingScreen.h>
#include <scene/Replay.h>

#include <chrono>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <utility>

namespace owl::nest {

/**
 * @brief
 *  Document wrapping a `.owl` scene edited in the editor.
 *
 * Holds the two scene shared pointers (`editor` for design, `active` for the
 * running copy during Play), the on-disk path, the playback state (Edit /
 * Play / Pause), step/stop signals, teleport and save-load request plumbing
 * from Lua, plus a per-document undo/redo stack.
 *
 * File I/O stays in `EditorLayer` (it coordinates the async progress modal
 * and the task scheduler); this class only owns the in-memory state.
 */
class SceneDocument final : public Document {
public:
	enum struct State : uint8_t { Edit, Play, Pause };

	/**
	 * @brief
	 *  Default constructor.
	 */
	SceneDocument();

	// --- Document interface --------------------------------------------------
	/**
	 * @brief
	 *  Document kind.
	 * @return Always `DocumentType::Scene`.
	 */
	[[nodiscard]] auto type() const -> DocumentType override { return DocumentType::Scene; }

	/**
	 * @brief
	 *  Tab title (file stem when saved, "Untitled" otherwise).
	 * @return The display title.
	 */
	[[nodiscard]] auto title() const -> std::string override;

	/**
	 * @brief
	 *  On-disk path of the scene file.
	 * @return The scene file path (empty if never saved).
	 */
	[[nodiscard]] auto filePath() const -> std::filesystem::path override { return m_scenePath; }

	/**
	 * @brief
	 *  Whether the document has unsaved changes.
	 * @return True when the undo manager reports a non-saved state.
	 */
	[[nodiscard]] auto isDirty() const -> bool override { return m_undoManager.isDirty(); }

	/**
	 * @brief
	 *  Called once when the document is attached to the manager.
	 * @param[in] iEditor Owning editor layer used to forward events and toolbar requests.
	 */
	void onAttach(EditorLayer* iEditor) override;

	/**
	 * @brief
	 *  Called once when the document is being removed.
	 */
	void onDetach() override;

	/**
	 * @brief
	 *  Per-frame update: drive scene runtime/editor logic and viewport rendering.
	 * @param[in] iTimeStep Frame time delta.
	 */
	void onUpdate(const core::Timestep& iTimeStep) override;

	/**
	 * @brief
	 *  Dispatch an event to the document (forwarded from `EditorLayer::onEvent`).
	 * @param[in,out] ioEvent The incoming event; handlers may flag it as handled.
	 */
	void onEvent(event::Event& ioEvent) override;

	/**
	 * @brief
	 *  Render this document's panels (the Viewport, mainly) in the current ImGui frame.
	 */
	void onImGuiRender() override;

	/**
	 * @brief
	 *  Save the scene to its current on-disk path.
	 * @return True on success; false on I/O failure or when no path is set.
	 */
	auto save() -> bool override;

	/**
	 * @brief
	 *  Save the scene to an explicit path and update `m_scenePath`.
	 * @param[in] iPath Destination file.
	 * @return True on success; false on I/O failure.
	 */
	auto saveAs(const std::filesystem::path& iPath) -> bool override;

	/**
	 * @brief
	 *  The editor scene (not the Play copy), serialized.
	 * @return The scene YAML, or nothing when no scene is loaded.
	 */
	[[nodiscard]] auto recoverySnapshot() const -> std::optional<std::string> override;

	/**
	 * @brief
	 *  Load an autosaved scene in place of the current one, keeping the path; the document becomes dirty.
	 * @param[in] iSnapshot The scene YAML.
	 * @return True when the scene loaded.
	 */
	auto restoreRecoverySnapshot(const std::string& iSnapshot) -> bool override;

	/**
	 * @brief
	 *  Access to the document's undo/redo stack.
	 * @return The undo manager (mutable).
	 */
	[[nodiscard]] auto undoManager() -> SceneUndoManager& override { return m_undoManager; }

	/**
	 * @brief
	 *  Const access to the document's undo/redo stack.
	 * @return The undo manager.
	 */
	[[nodiscard]] auto undoManager() const -> const SceneUndoManager& override { return m_undoManager; }

	/**
	 * @brief
	 *  Whether the scene's undo manager has an undoable command and the document is editable.
	 * @return True when undo can be performed.
	 */
	[[nodiscard]] auto canUndo() const -> bool override;

	/**
	 * @brief
	 *  Whether the scene's undo manager has a redoable command and the document is editable.
	 * @return True when redo can be performed.
	 */
	[[nodiscard]] auto canRedo() const -> bool override;

	/**
	 * @brief
	 *  Dispatch undo against the active scene; the editor-wide Undo button & Ctrl+Z shortcut
	 *  call this through `Document::performUndo`.
	 */
	void performUndo() override;

	/**
	 * @brief
	 *  Dispatch redo against the active scene.
	 */
	void performRedo() override;

	// --- Scene-specific API --------------------------------------------------
	/**
	 * @brief
	 *  Reset to a fresh empty scene (clears undo).
	 */
	void newScene(const math::vec2ui& iViewportSize);

	/**
	 * @brief
	 *  Hot reload: replace the scene by its file's content after a change on disk.
	 *
	 * Nothing happens while playing or with unsaved edits (a warning names the file and keeps the edits), nor when the
	 * file holds what the editor would save (its own save). A file that fails to load keeps the open scene.
	 * @param[in] iViewportSize Size of the viewport, given to the new scene.
	 * @return True when the scene was replaced.
	 */
	auto reloadFromDisk(const math::vec2ui& iViewportSize) -> bool;

	/**
	 * @brief
	 *  Install a freshly deserialized scene as both editor and active (main thread only).
	 */
	void applyLoadedScene(const shared<scene::Scene>& iScene, const std::filesystem::path& iPath,
						  const math::vec2ui& iViewportSize);

	/**
	 * @brief
	 *  Get the active scene (the one currently edited or running).
	 * @return The active scene.
	 */
	[[nodiscard]] auto getActiveScene() const -> const shared<scene::Scene>& { return m_activeScene; }

	/**
	 * @brief
	 *  Get the editor-side scene (design snapshot, untouched by Play mode).
	 * @return The editor scene.
	 */
	[[nodiscard]] auto getEditorScene() const -> const shared<scene::Scene>& { return m_editorScene; }

	/**
	 * @brief
	 *  Set the scene path (used after Save As).
	 */
	void setScenePath(const std::filesystem::path& iPath) { m_scenePath = iPath; }

	// --- Playback ------------------------------------------------------------
	/**
	 * @brief
	 *  Current playback state of the document.
	 * @return One of `Edit`, `Play`, `Pause`.
	 */
	[[nodiscard]] auto state() const -> State { return m_state; }

	/**
	 * @brief
	 *  Handle the scene play event.
	 */
	void onScenePlay();

	/**
	 * @brief
	 *  Handle the scene pause event.
	 */
	void onScenePause() { m_state = State::Pause; }

	/**
	 * @brief
	 *  Handle the scene resume event; after a seek the session branches from the frame reached (`branchTimeline`).
	 */
	void onSceneResume();

	/**
	 * @brief
	 *  Handle the scene stop event.
	 */
	void onSceneStop();

	/**
	 * @brief
	 *  Handle the scene step event; after a seek the session branches from the frame reached (`branchTimeline`).
	 */
	void onSceneStep();

	/**
	 * @brief
	 *  Keep the next Play session for `takeRecording` (written to a `.owlreplay` by the editor).
	 *
	 * Every Play records its timeline in memory for the rewind; this only decides whether Stop hands it over.
	 * @param[in] iRecord Whether to keep it.
	 */
	void setRecordingNextPlay(const bool iRecord) { m_recordNextPlay = iRecord; }

	/**
	 * @brief
	 *  Whether the next Play session is kept for `takeRecording`.
	 * @return True if kept.
	 */
	[[nodiscard]] auto isRecordingNextPlay() const -> bool { return m_recordNextPlay; }

	/**
	 * @brief
	 *  Replay a recorded session in the next Play instead of reading the devices.
	 * @param[in] iReplay The replay, null for a live Play.
	 */
	void setReplayForNextPlay(const shared<const scene::Replay>& iReplay) { mp_nextReplay = iReplay; }

	/**
	 * @brief
	 *  The session recorded by the last Play, handed over once.
	 * @return The replay, none when nothing was recorded since the last call.
	 */
	[[nodiscard]] auto takeRecording() -> std::optional<scene::Replay> {
		return std::exchange(m_recording, std::nullopt);
	}

	// --- Rewind --------------------------------------------------------------
	/**
	 * @brief
	 *  Frames of the Play session that can be sought, from the Play start.
	 * @return The frame count, 0 when the session cannot be rewound (edit mode, a played `.owlreplay`, or after a
	 *  level transition).
	 */
	[[nodiscard]] auto getTimelineFrameCount() const -> uint64_t;

	/**
	 * @brief
	 *  Frames of the timeline the running scene has played.
	 * @return The frame reached.
	 */
	[[nodiscard]] auto getTimelineFrame() const -> uint64_t;

	/**
	 * @brief
	 *  Duration of the first frames of the timeline.
	 * @param[in] iFrames The frame count.
	 * @return The seconds those frames lasted.
	 */
	[[nodiscard]] auto getTimelineSeconds(uint64_t iFrames) const -> double;

	/**
	 * @brief
	 *  Go back or forward in the Play session to a frame of its timeline.
	 *
	 * Going back plays a fresh copy of the edited scene with the recorded inputs from the start; going forward goes on
	 * from where the scene is. The frames are re-simulated by `advanceSeek`, then the document pauses there.
	 * @param[in] iFrame The frame to reach, clamped to the timeline.
	 * @return True if the seek started, false when the session cannot be rewound.
	 */
	auto seek(uint64_t iFrame) -> bool;

	/**
	 * @brief
	 *  Seek back in the Play session by a duration, from the frame reached (or sought).
	 * @param[in] iSeconds The duration to go back.
	 * @return True if the seek started.
	 */
	auto rewind(double iSeconds) -> bool;

	/**
	 * @brief
	 *  Whether a seek is re-simulating frames.
	 * @return True while seeking.
	 */
	[[nodiscard]] auto isSeeking() const -> bool { return m_seekTarget.has_value(); }

	/**
	 * @brief
	 *  Whether the running scene replays the sought timeline (until `branchTimeline`).
	 * @return True after a seek, until the session goes on live.
	 */
	[[nodiscard]] auto isOnTimeline() const -> bool { return mp_timeline != nullptr; }

	/**
	 * @brief
	 *  The frame a running seek goes to.
	 * @return The target frame, 0 without seek.
	 */
	[[nodiscard]] auto getSeekTarget() const -> uint64_t { return m_seekTarget.value_or(0); }

	/**
	 * @brief
	 *  Re-simulate frames of the running seek, headless and silent, within a time budget.
	 * @param[in] iBudget Wall-clock time to spend; at least one frame runs.
	 * @return True once the seek reached its frame (the document is paused there).
	 */
	auto advanceSeek(std::chrono::microseconds iBudget) -> bool;

	/**
	 * @brief
	 *  Leave the sought timeline and record live from the frame reached; the frames after it are dropped.
	 */
	void branchTimeline();

	/**
	 * @brief
	 *  Consume the pending single-step request (set by the toolbar Step button).
	 * @return True if a step was pending (and is now consumed); false otherwise.
	 */
	auto consumeStepRequest() -> bool;

	/**
	 * @brief
	 *  Request the editor to stop Play mode (triggered by `scene.quit()` Lua).
	 */
	void requestStop() { m_stopRequested = true; }

	/**
	 * @brief
	 *  True when Lua asked the engine to stop playing (consumed by EditorLayer on next update).
	 * @return True when the object is stop requested.
	 */
	[[nodiscard]] auto isStopRequested() const -> bool { return m_stopRequested; }

	/**
	 * @brief
	 *  Clear stop request.
	 */
	void clearStopRequest() { m_stopRequested = false; }

	/**
	 * @brief
	 *  Process any pending teleport request posted by Lua on the active scene.
	 *
	 * The level is read and parsed on a worker (`scene::LevelLoader`); a later call swaps it in once it is ready.
	 * @param[in] iViewportSize Size of the viewport the new level renders into.
	 */
	void handleTeleportRequest(const math::vec2ui& iViewportSize);

	/**
	 * @brief
	 *  Update and draw the loading screen of the running scene transition over the viewport, if it names one.
	 * @param[in] iTimeStep The time step of the frame.
	 * @param[in] iViewportSize Size of the viewport.
	 */
	void updateLoadingScreen(const core::Timestep& iTimeStep, const math::vec2ui& iViewportSize);

	/**
	 * @brief
	 *  Process any pending save/load request posted by Lua on the active scene.
	 */
	void handleSaveLoadRequest(const math::vec2ui& iViewportSize);

	/**
	 * @brief
	 *  Apply a pending teleport velocity on the player spawned in the new scene.
	 */
	void applyPendingTeleportVelocity();

	/**
	 * @brief
	 *  Whether the active scene has been replaced (teleport / save-load / Stop) since
	 * the last `consumeSceneSwapped`. Used by `EditorLayer` to rebuild the
	 * renderer stack from the new scene's `EnabledRenderers` config — without
	 * this poll, an in-Play scene swap inherits the previous scene's stack
	 * and per-scene overrides silently stop applying.
	 * @return True on success, false otherwise.
	 */
	[[nodiscard]] auto consumeSceneSwapped() -> bool {
		const bool wasSwapped = m_sceneSwapped;
		m_sceneSwapped = false;
		return wasSwapped;
	}

	/**
	 * @brief
	 *  Access this document's viewport panel (renders into its own framebuffer + ImGui tab).
	 * @return The viewport panel (mutable).
	 */
	[[nodiscard]] auto getViewport() -> panel::Viewport& { return m_viewport; }

	/**
	 * @brief
	 *  Const access to this document's viewport panel.
	 * @return The viewport panel.
	 */
	[[nodiscard]] auto getViewport() const -> const panel::Viewport& { return m_viewport; }

	// --- HUD editing ---------------------------------------------------------------------------------------------
	/**
	 * @brief
	 *  Check whether the tab shows the HUD editor instead of the scene viewport (an `.owlhud` always does).
	 * @return True when the HUD view is on.
	 */
	[[nodiscard]] auto isHudMode() const -> bool { return m_hudMode; }

	/**
	 * @brief
	 *  Check whether the HUD editor is the live view: HUD view on and the scene not playing.
	 * @return True when the HUD editor draws and takes the mouse.
	 */
	[[nodiscard]] auto isHudEditing() const -> bool { return m_hudMode && m_state == State::Edit; }

	/**
	 * @brief
	 *  Switch between the scene viewport and the HUD editor of the canvases of the scene.
	 * @param[in] iEnabled True for the HUD editor.
	 */
	void setHudMode(const bool iEnabled) { m_hudMode = iEnabled; }

	/**
	 * @brief
	 *  Access the HUD editor of this document.
	 * @return The HUD editor panel.
	 */
	[[nodiscard]] auto getHudEditor() -> panel::HudEditor& { return m_hudEditor; }

private:
	/**
	 * @brief
	 *  Forget the HUD scenes loaded so far, so the next frame reads them again from their files (widget values of a play).
	 */
	static void resetHudValues();

	/**
	 * @brief
	 *  Run a fresh copy of the edited scene, recording its timeline.
	 * @param[in] iPlayback The session it replays, null for a live Play.
	 */
	void startRuntime(const shared<const scene::Replay>& iPlayback);

	/**
	 * @brief
	 *  Keep a recorded session for `takeRecording` when the Play is recorded.
	 * @param[in] iRecording The session (moved in).
	 */
	void keepRecording(std::optional<scene::Replay> iRecording);

	/**
	 * @brief
	 *  End the running seek: the sound and the script debugger come back.
	 */
	void endSeek();

	/**
	 * @brief
	 *  The timeline of the running Play: the sought one, else the recording of the scene.
	 * @return The timeline, null when there is none.
	 */
	[[nodiscard]] auto timeline() const -> const scene::Replay*;

	/// The persistent editor-side scene (what is saved to disk / restored when leaving Play).
	shared<scene::Scene> m_editorScene;
	/// The scene currently being updated/rendered (a copy of `m_editorScene` while in Play).
	shared<scene::Scene> m_activeScene;
	/// Disk path of the scene file backing this document.
	std::filesystem::path m_scenePath;

	/// Current play / pause / edit state.
	State m_state = State::Edit;
	/// True for one frame after `requestStep()`; consumed by the runtime loop.
	bool m_stepRequested = false;
	/// Whether the next Play session is recorded.
	bool m_recordNextPlay = false;
	/// Session replayed by the next Play.
	shared<const scene::Replay> mp_nextReplay;
	/// Session recorded by the last Play, until taken.
	std::optional<scene::Replay> m_recording;
	/// Timeline the running scene replays after a seek, null while it plays live.
	shared<const scene::Replay> mp_timeline;
	/// Frame a running seek goes to.
	std::optional<uint64_t> m_seekTarget;
	/// True for one frame after `requestStop()`; consumed by the runtime loop.
	bool m_stopRequested = false;

	/// Asynchronous load of the level a teleport asks for.
	scene::LevelLoader m_levelLoader;
	/// Loading screen of the scene transitions in Play.
	scene::LoadingScreen m_loadingScreen;
	/// Teleport: `m_teleportVelocity` should be re-applied after the next scene load.
	bool m_pendingTeleportVelocity = false;
	/// Velocity in m/s to re-apply to the player after the deferred teleport.
	math::vec2f m_teleportVelocity = {0.f, 0.f};
	/// Optional target-entity name to spawn the player at after teleport.
	std::string m_teleportTargetName;
	/**
	 * Set whenever the active scene is replaced by a teleport / save-load.
	 * Cleared by `consumeSceneSwapped`; lets the editor rebuild renderer
	 * state on the new scene without having to inspect every swap site.
	 */
	bool m_sceneSwapped = false;
	/// Counts the frames and scene changes of Play against the autosave policy.
	scene::Autosaver m_autosaver;
	/// Time of the last frame the autosave counted.
	std::chrono::steady_clock::time_point m_lastAutosaveTick;

	/// Per-document undo/redo manager for scene edits.
	SceneUndoManager m_undoManager;
	/// Editor layer back-pointer (for menus, dialogs, status messages).
	EditorLayer* mp_editor = nullptr;
	/// Viewport panel rendering this scene.
	panel::Viewport m_viewport;
	/// HUD editor shown in place of the viewport while `m_hudMode` is on.
	panel::HudEditor m_hudEditor;
	/// Whether the tab shows the HUD editor.
	bool m_hudMode = false;
};

}// namespace owl::nest
