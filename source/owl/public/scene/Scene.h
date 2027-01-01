/**
 * @file Scene.h
 * @author Silmaen
 * @date 22/12/2022
 * Copyright (c) 2022 All rights reserved.
 * All modification must get authorization from the author.
 */

#pragma once

#include "DocumentKind.h"
#include "GameState.h"
#include "core/Timestep.h"
#include "core/UUID.h"
#include "data/geometry/LooseOctree.h"
#include "input/ActionFrame.h"
#include "input/InputFrame.h"
#include "math/RandomStream.h"
#include "math/Transform.h"
#include "math/matrices.h"
#include "math/matrixCreation.h"
#include "math/vectors.h"
#include "renderer/ColorVision.h"
#include "renderer/RenderStack.h"
#include "renderer/Residency.h"
#include "renderer/ShadowCache.h"
#include "scene/Accessibility.h"
#include "scene/FloatingOriginSettings.h"
#include "scene/NetworkHook.h"
#include "scene/PhysicsSettings.h"
#include "scene/RailsLedger.h"
#include "scene/RailsOrbit.h"
#include "scene/Replay.h"
#include "scene/SimulationClock.h"
#include "scene/Subtitles.h"
#include "scene/SystemSchedule.h"
#include "scene/WorldPartitionSettings.h"
#include "scene/component/LuaScript.h"
#include "scene/component/Visibility.h"
#include "scene/ui/HudLayout.h"
#include "scene/ui/HudPopup.h"
#include "script/EventBus.h"
#include "sound/Mixer.h"

#include <entt/entt.hpp>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <map>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

/**
 * @brief
 *  Namespace for the scene elements.
 */
namespace owl::renderer {
class Renderer;
}// namespace owl::renderer

namespace owl::sound {
class SoundSystem;
}// namespace owl::sound

namespace owl::app {
class EngineContext;
}// namespace owl::app

namespace owl::core::task {
class Scheduler;
}// namespace owl::core::task

namespace owl::physics {
class PhysicCommand;
/// Physics world of one scene (defined by the physics module).
class PhysicsWorld;
}// namespace owl::physics

namespace owl::renderer {
class Camera;
class MaterialLibrary;
class MeshResource;
struct Lighting2D;
struct ReflectionProbeData;
}// namespace owl::renderer

namespace owl::renderer::gpu {
class Framebuffer;
}// namespace owl::renderer::gpu

namespace owl::scene {
class WorldStreamer;
}// namespace owl::scene

namespace owl::scene {

class Entity;
class HudTheme;
class KeptScenes;
class RailsSchedule;
namespace render {
class SceneRenderer;
}// namespace render
class ScriptableEntity;
namespace nav {
class NavWorld;
}// namespace nav
/// Shared sink for asynchronously generated voxel chunks (defined in Scene.cpp).
struct VoxelStreamState;

namespace component {
struct AnimatedSpriteRenderer;
struct BackgroundTexture;
struct Camera;
struct Canvas;
struct CircleRenderer;
struct EntityLink;
struct FlyCamera;
struct Hierarchy;
struct ID;
struct LuaScript;
struct MeshRenderer;
struct Animator;
struct MeshSockets;
struct SocketAttachment;
struct Light;
struct Light2D;
struct LightFlicker;
struct ParticleEmitter;
struct Trail;
struct Decal;
struct Volume;
struct Polyline;
struct Planet;
struct StreamingSource;
struct Oscillator;
struct Patrol;
struct Spline;
struct SplineFollower;
struct WalkArea;
struct WalkAgent;
struct WalkBehind;
struct NavMeshVolume;
struct NavAgent;
struct NavObstacle;
struct NavLink;
struct BehaviourTreeAgent;
struct SteeringAgent;
struct SequencePlayer;
struct Drift;
struct GravitySource;
struct Orbit;
struct Atmosphere;
struct Spin;
struct Star;
struct SimulationLod;
struct WorldPosition;
struct FollowTarget;
struct RenderTarget;
struct ProceduralSky;
struct DayNightCycle;
struct ReflectionProbe;
struct FirstPersonController;
struct ShipController;
struct Replicated;
struct Persistent;
struct Environment;
struct NativeScript;
struct PhysicBody;
struct PhysicJoint;
struct WheeledVehicle;
struct CharacterController;
struct Fluid;
struct PlanetRiver;
struct DebrisField;
struct PhysicsRegion;
struct Subspace;
struct AssemblyDrawing;
struct AeroSurface;
struct ThermalPart;
struct PartLook;
struct PlasmaGlow;
struct Frame;
struct Player;
struct PrefabLink;
struct RaycastDoor;
struct RaycastPushWall;
struct RendererTag;
struct SoundListener;
struct SoundSource;
struct ReverbZone;
struct AdaptiveMusic;
struct SpriteRenderer;
struct Tag;
struct Text;
struct IsometricObject;
struct Tilemap;
struct Transform;
struct Trigger;
struct UiButton;
struct UiFocus;
struct UiImage;
struct UiLayout;
struct UiList;
struct UiPanel;
struct UiProgressBar;
struct UiDragDrop;
struct UiPlot;
struct UiLine;
struct UiRect;
struct UiTable;
struct UiTree;
struct UiScrollView;
struct UiCheckbox;
struct UiDropdown;
struct UiSlider;
struct UiText;
struct UiToolCursor;
struct HudMarker;
struct UiTooltip;
struct UiWindow;
struct Visibility;
struct VoxelPlayer;
struct VoxelWorld;
}// namespace component

/**
 * @brief
 *  CPU time of the phases of one `Scene::onUpdateRuntime`, in milliseconds.
 */
struct OWL_API RuntimeTimings {
	/// `SystemPhase::Scripts`: native and Lua script updates.
	double scriptsMs{0.0};
	/// The fixed ticks (physics steps, collision callbacks, `on_tick`) and the `SystemPhase::Physics` update.
	double physicsMs{0.0};
	/// Render pass: voxel streaming, render stack recording and submission, screen transition.
	double renderMs{0.0};
	/// Whole update; the other phases (gameplay, links, triggers, transforms, sound) are the remainder.
	double totalMs{0.0};
};

/**
 * @brief
 *  How a 2D layer takes its 2D lighting (`Scene::applyLighting2D`).
 */
struct OWL_API Layer2DLighting {
	/// The lights and the sprites meet on the ground plane (x, z) of a Y-up world (billboard layers).
	bool groundPlane = false;
	/// The layer draws into a 3D scene (billboards or depth tested): it follows the light and exposure of the scene.
	bool inScene3D = false;
};

/**
 * @brief
 *  A component of an entity kept as text because no registered component has its key (`Scene::getUnknownComponents`).
 */
struct OWL_API UnknownComponentUse {
	/// The entity holding it.
	core::UUID entity;
	/// Key of the component.
	std::string key;
};

/**
 * @brief
 *  The script time of the scripts of one extension pack (`Scene::getPackScriptTimes`).
 */
struct OWL_API PackScriptTime {
	/// Id of the pack.
	std::string packId;
	/// Sink the calls into the scripts of the pack add their time to, emptied each frame.
	shared<script::ScriptTime> sink;
	/// Script time of the pack in the last frame, in milliseconds.
	double lastFrameMs{0.0};
};

/**
 * @brief
 *  The CPU time of one callback of one script file in the last frame of Play (`Scene::getLastScriptCallbackTimes`).
 */
struct OWL_API ScriptCallbackTime {
	/// Path of the script file, as the entity refers to it.
	std::string script;
	/// Name of the callback, a function the host calls by name (`on_update`, `on_tick`...).
	std::string callback;
	/// Time in milliseconds, without the calls into other callbacks nested in it.
	double ms{0.0};
};

/**
 * @brief
 *  Class describing a scene.
 */
class OWL_API Scene final {
public:
	Scene(const Scene&) = delete;

	Scene(Scene&&) = delete;

	auto operator=(const Scene&) -> Scene& = delete;

	auto operator=(Scene&&) -> Scene& = delete;

	/**
	 * @brief
	 *  Default constructor.
	 */
	Scene();

	/**
	 * @brief
	 *  Destructor, also releases the physics world when it is bound to this scene.
	 */
	~Scene();

	/**
	 * @brief
	 *  Create a copy of the scene.
	 * @param[in] iOther The scene to copy.
	 * @return Pointer to the new scene.
	 */
	static auto copy(const shared<Scene>& iOther) -> shared<Scene>;

	/**
	 * @brief
	 *  Create entity and add it to registry.
	 * @param[in] iName Entity's name.
	 * @return The Entity.
	 */
	auto createEntity(const std::string& iName = std::string()) -> Entity;

	/**
	 * @brief
	 *  Create entity with UUID and add it to registry.
	 * @param[in] iName Entity's name.
	 * @param[in] iUuid The Entity's UUID.
	 * @return The Entity.
	 */
	auto createEntityWithUUID(core::UUID iUuid, const std::string& iName = std::string()) -> Entity;

	/**
	 * @brief
	 *  A UUID for a new entity: random in edition, drawn from the `owl.entity` stream in Play.
	 *
	 * In Play a replay of the same inputs creates the same entities under the same ids, so the world hash and the
	 * maps keyed by UUID stay the same from one run to the next.
	 * @return A UUID no entity of the scene has.
	 */
	[[nodiscard]] auto generateEntityUUID() -> core::UUID;

	/**
	 * @brief
	 *  Destroy an entity, handing its children over to its parent.
	 *
	 * The children take the entity's place among its parent's children (sibling order kept) and
	 * their local transform is recomputed so their world position does not move.
	 * @param[in,out] ioEntity Entity to destroy.
	 */
	void destroyEntity(Entity& ioEntity);

	/**
	 * @brief
	 *  Beginning the scene as runtime (enabling physics).
	 */
	void onStartRuntime();

	/**
	 * @brief
	 *  End scene runtime mode, and with it the scenes it keeps (`getKeptScenes`).
	 */
	void onEndRuntime();

	/**
	 * @brief
	 *  Put the playing scene aside as it is: no update, no physics step, no sound, until `onResumeRuntime`.
	 *
	 * Its scripts get `on_scene_suspend` first. Its sounds are paused, its recording and its replay stop, and a level
	 * or a save a script asks for meanwhile is forgotten. Ignored for a scene that is not in runtime.
	 */
	void onSuspendRuntime();

	/**
	 * @brief
	 *  Take a suspended scene back where it stopped: the clock does not count the time spent aside.
	 *
	 * The keys and the buttons held are no new press, the sounds resume with the mix of the scene, the files changed
	 * meanwhile are reloaded, then its scripts get `on_scene_resume`. Ignored for a scene that is not suspended.
	 */
	void onResumeRuntime();

	/**
	 * @brief
	 *  Whether the scene is suspended.
	 * @return True from `onSuspendRuntime` to `onResumeRuntime` or `onEndRuntime`.
	 */
	[[nodiscard]] auto isSuspended() const -> bool { return m_suspended; }

	/**
	 * @brief
	 *  The suspended scenes this one holds.
	 * @return The kept scenes, never null.
	 */
	[[nodiscard]] auto getKeptScenes() const -> const shared<KeptScenes>& { return mp_keptScenes; }

	/**
	 * @brief
	 *  Hand the scene the suspended scenes of the one it replaces.
	 * @param[in] iKept The kept scenes, null for a new empty set.
	 */
	void setKeptScenes(const shared<KeptScenes>& iKept);

	/**
	 * @brief
	 *  The level the scene was read from.
	 * @return The pack entry or the file path, empty for a scene made in memory.
	 */
	[[nodiscard]] auto getLevelName() const -> const std::string& { return m_levelName; }

	/**
	 * @brief
	 *  Name the level the scene is.
	 * @param[in] iName The pack entry, the file path or the asset path.
	 */
	void setLevelName(const std::string& iName) { m_levelName = iName; }

	/**
	 * @brief
	 *  Hot reload: take a file changed on disk into account.
	 *
	 *  - `.owltileset` / `.owltilemap`: the components using it drop their copy, re-resolved from disk at the next
	 *    `resolveAllTilemapAssets` (colliders built at `onStartRuntime` are not rebuilt);
	 *  - `.lua`: each running instance of the script is replaced by a fresh one, given the current values of the
	 *    component's properties, then `on_create` runs; a script that fails to load keeps the previous instance.
	 *
	 * A suspended scene, and the ones this scene keeps, apply the change when they resume.
	 * @param[in] iFile The changed file (absolute, or relative to the working directory).
	 * @return True when something of the scene uses the file.
	 */
	auto onAssetFileChanged(const std::filesystem::path& iFile) -> bool;

	/**
	 * @brief
	 *  Give the `Tilemap` of an entity another `.owltilemap`: a game changes level without changing scene.
	 *
	 * The asset is loaded at once, from the open pack then the asset directories, with its tileset; in Play the
	 * static colliders of the tilemap are rebuilt from the new cells and its navigation graph follows. The component
	 * keeps its previous asset when the file cannot be loaded.
	 * @param[in] iEntity The entity carrying the `Tilemap`.
	 * @param[in] iPath The `.owltilemap`, relative to the project.
	 * @return True when the tilemap now shows the asset.
	 */
	auto setTilemapAsset(const Entity& iEntity, const std::filesystem::path& iPath) -> bool;

	/**
	 * @brief
	 *  Update actions for the runtime.
	 *
	 * Advances the simulation clock by the frame duration, then runs the systems of `getSystems()` phase by phase
	 * (`SystemPhase` order; only `Ended` once the game is won or lost): the `update` functions of `Scripts` and
	 * `PrePhysics`, the fixed ticks the clock holds, the `update` functions of `Physics` and `PostPhysics`. Prepares
	 * the world transforms before `Late`, then flushes the deferred destructions. When `iRender` is true
	 * (the default) also draws the scene with the primary camera. Set it to
	 * false to run simulation in the background without touching the renderer
	 * (used by the editor for non-active document tabs in Play mode).
	 * @param[in] iTimeStep The time step.
	 * @param[in] iRender When true, issue the Renderer2D draw pass at the end.
	 */
	void onUpdateRuntime(const core::Timestep& iTimeStep, bool iRender = true);

	/**
	 * @brief
	 *  Start or stop timing the phases of `onUpdateRuntime` (off by default).
	 * @param[in] iEnabled True to time the next updates.
	 */
	void setRuntimeTimingsEnabled(const bool iEnabled) { m_runtimeTimingsEnabled = iEnabled; }

	/**
	 * @brief
	 *  Get the phase timings of the last `onUpdateRuntime`.
	 * @return The timings, zero while timing is off.
	 */
	[[nodiscard]] auto getLastRuntimeTimings() const -> const RuntimeTimings& { return m_lastRuntimeTimings; }

	/**
	 * @brief
	 *  Counters of the spatial culling of the last frame.
	 */
	struct CullingStatistics {
		/// Mesh entities filed in the spatial index.
		uint32_t meshesIndexed = 0;
		/// Mesh entities the last mesh pass found in its frustum.
		uint32_t meshesInFrustum = 0;
		/// Sprite entities filed in the spatial index.
		uint32_t spritesIndexed = 0;
		/// Sprite entities the last 2D pass found in its frustum.
		uint32_t spritesInFrustum = 0;
		/// Parts the last mesh pass drew through the merged meshes of their assembly (`AssemblyDrawing`).
		uint32_t mergedParts = 0;
		/// Draws of merged assembly meshes the last mesh pass queued.
		uint32_t mergedDraws = 0;
		/// Buffers of part looks (`PartLook`) the last frame wrote: one by merged assembly whose values changed.
		uint32_t partLookUploads = 0;
		/// Buffers of part bends (`AssemblyDrawing::flexibility`) the last frame wrote: one by merge that moved.
		uint32_t partBendUploads = 0;
		/// Assemblies drawn as impostors in the last frame.
		uint32_t impostors = 0;
		/// Draws of impostor cards the last mesh pass queued (one per atlas).
		uint32_t impostorDraws = 0;
		/// Impostor atlases of the surface objects, one per mesh (`PlanetScatterRule::impostorDistance`).
		uint32_t scatterAtlases = 0;
		/// Plasma glows (`PlasmaGlow`) the last view drew, `renderer::g_maxPlasmas` at most.
		uint32_t plasmaGlows = 0;
	};

	/**
	 * @brief
	 *  Get the counters of the spatial culling of the last frame.
	 * @return The counters.
	 */
	[[nodiscard]] auto getCullingStatistics() const -> const CullingStatistics& { return m_cullingStats; }

	/**
	 * @brief
	 *  Get the shadow maps drawn and kept by the last frame (the main view and its render targets).
	 * @return The counters, zero before the first frame.
	 */
	[[nodiscard]] auto getShadowStatistics() const -> renderer::ShadowCacheStats;

	/**
	 * @brief
	 *  Get the residency of the planets: how many keep their maps, how many are far, the bytes they hold.
	 * @return The counters (`QualitySettings::farBodyPixels`, `bodyMemoryMb`).
	 */
	[[nodiscard]] auto getResidencyStatistics() const -> renderer::ResidencyStats;

	/**
	 * @brief
	 *  Get the bytes a planet holds now (relief map, chunks, layer atlases, height map, scattered objects).
	 * @param[in] iPlanet The planet.
	 * @return The bytes, nothing for an entity without a drawn `Planet`.
	 */
	[[nodiscard]] auto getPlanetMemory(const Entity& iPlanet) const -> std::optional<renderer::PlanetMemory>;

	/**
	 * @brief
	 *  Get the spatial index of the mesh entities (world boxes, ids are entity indices), current after a render.
	 * @return The index.
	 */
	[[nodiscard]] auto getMeshSpatialIndex() const -> const data::geometry::LooseOctree& { return m_meshIndex; }

	/**
	 * @brief
	 *  Get the entity an id of the mesh spatial index was filed from.
	 * @param[in] iId An id returned by a query of `getMeshSpatialIndex`.
	 * @return The entity, `entt::null` for an id no entity holds.
	 */
	[[nodiscard]] auto getMeshSpatialEntity(const uint32_t iId) const -> entt::entity {
		return iId < m_meshEntries.size() ? m_meshEntries[iId].handle : entt::null;
	}

	/**
	 * @brief
	 *  Get the spatial index of the sprite entities (world boxes, ids are entity indices), current after a render.
	 * @return The index.
	 */
	[[nodiscard]] auto getSpriteSpatialIndex() const -> const data::geometry::LooseOctree& { return m_spriteIndex; }

	/**
	 * @brief
	 *  Render the runtime scene without simulation (for pause mode).
	 */
	void onRenderRuntime();

	/**
	 * @brief
	 *  Draw a scene that is not started off screen, HUD included, so that its GPU resources exist at its first frame.
	 *
	 * The images of the layered planets are decoded on the workers: the scene is warm once two draws in a row find
	 * nothing left to make.
	 * @param[in] iTarget The framebuffer drawn into, with the attachments of a `RenderTarget`.
	 * @return True when nothing of the scene is still being made on a worker.
	 */
	auto warmUp(renderer::gpu::Framebuffer& iTarget) -> bool;

	/**
	 * @brief
	 *  Update actions in the editor, external camera, no gameplay.
	 * @param[in] iTimeStep The time step.
	 * @param[in] iCamera The editor camera.
	 */
	void onUpdateEditor(const core::Timestep& iTimeStep, const renderer::Camera& iCamera);

	/**
	 * @brief
	 *  Set the light added to every lit surface while the scene is edited (never in Play), to see dark places.
	 * @param[in] iRadiance Linear radiance; black for none.
	 */
	void setEditorAmbient(const math::vec3& iRadiance) { m_editorAmbient = iRadiance; }

	/**
	 * @brief
	 *  Capture every reflection probe again at its next frame, after the geometry or the lighting changed.
	 */
	void requestReflectionProbeCapture() { ++m_probeGeneration; }

	/**
	 * @brief
	 *  Get the number of reflection probe captures the scene recorded since it was created.
	 * @return The capture count.
	 */
	[[nodiscard]] auto getReflectionProbeCaptureCount() const -> uint64_t;

	/**
	 * @brief
	 *  Get the reflection probes the last frame gave `Renderer3D`, the most important first.
	 * @return The probes.
	 */
	[[nodiscard]] auto getReflectionProbes() const -> std::span<const renderer::ReflectionProbeData>;

	/**
	 * @brief
	 *  Get the light added to every lit surface while the scene is edited.
	 * @return The linear radiance.
	 */
	[[nodiscard]] auto getEditorAmbient() const -> const math::vec3& { return m_editorAmbient; }

	/**
	 * @brief
	 *  Show or hide the HUD while the scene is edited; Play always draws it.
	 * @param[in] iVisible True to draw the HUD in Edit mode.
	 */
	void setEditorHudVisible(const bool iVisible) { m_editorHudVisible = iVisible; }

	/**
	 * @brief
	 *  Whether the HUD is drawn while the scene is edited.
	 * @return True when the HUD is drawn in Edit mode.
	 */
	[[nodiscard]] auto isEditorHudVisible() const -> bool { return m_editorHudVisible; }

	/**
	 * @brief
	 *  The accessibility settings of the player, from the settings of the scene's application.
	 * @return The settings, the defaults without an engine context.
	 */
	[[nodiscard]] auto getAccessibility() const -> Accessibility;

	/**
	 * @brief
	 *  The subtitles of the scene, drawn at the bottom of the screen in Play.
	 * @return The subtitles.
	 */
	[[nodiscard]] auto getSubtitles() -> Subtitles& { return m_subtitles; }

	/**
	 * @brief
	 *  The subtitles of the scene, drawn at the bottom of the screen in Play.
	 * @return The subtitles.
	 */
	[[nodiscard]] auto getSubtitles() const -> const Subtitles& { return m_subtitles; }

	/**
	 * @brief
	 *  Set the colour vision filter Owl Nest previews the frame through (a simulation for the designer), in Edit and
	 *  in Play; an inactive filter gives the frame back to the player setting.
	 * @param[in] iFilter The filter.
	 */
	void setColorVisionPreview(const renderer::ColorVisionFilter& iFilter) { m_colorVisionPreview = iFilter; }

	/**
	 * @brief
	 *  The colour vision filter Owl Nest previews the frame through.
	 * @return The filter, inactive by default.
	 */
	[[nodiscard]] auto getColorVisionPreview() const -> const renderer::ColorVisionFilter& {
		return m_colorVisionPreview;
	}

	/**
	 * @brief
	 *  The colour vision filter of the final frame: the preview when active, else the correction of the
	 *  `color_blind_mode` setting outside Edit mode.
	 * @return The filter.
	 */
	[[nodiscard]] auto getColorVisionFilter() const -> renderer::ColorVisionFilter;

	/**
	 * @brief
	 *  Draw the edited scene through a camera, as `onUpdateEditor` does, without advancing anything: no toast timer, no
	 *  voxel streaming (it follows the camera of `onUpdateEditor`). A second view of the same frame (the camera preview
	 *  of the editor) draws with it.
	 * @param[in] iCamera The camera to draw through.
	 */
	void renderEditorView(const renderer::Camera& iCamera);

	/**
	 * @brief
	 *  Draw only the HUD (the canvases of the scene, then those of its HUD asset) in pixels, at a given size.
	 *
	 * The HUD editor draws a document at a resolution of its own, whatever the viewport size of the scene; the layout
	 * (`getHudLayout`) is left computed for that size.
	 * @param[in] iViewport Size in pixels of the surface drawn into.
	 * @param[in] iEditorMode Use the editor visibility instead of the game one.
	 */
	void renderHud(const math::vec2ui& iViewport, bool iEditorMode);

	/**
	 * @brief
	 *  Action when viewport resized.
	 * @param[in] iSize New viewport's size.
	 */
	void onViewportResize(const math::vec2ui& iSize);

	/**
	 * @brief
	 *  Read the current viewport size in pixels.
	 * @return The viewport size last set on this scene (defaults to `{0, 0}`).
	 */
	[[nodiscard]] auto getViewportSize() const -> const math::vec2ui& { return m_viewportSize; }

	/**
	 * @brief
	 *  Duplicate an entity.
	 * @param[in] iEntity Entity to duplicate.
	 * @return The created entity.
	 */
	auto duplicateEntity(const Entity& iEntity) -> Entity;

	/**
	 * @brief
	 *  Access to the primary Camera.
	 * @return The primary camera.
	 */
	[[nodiscard]] auto getPrimaryCamera() const -> Entity;

	/**
	 * @brief
	 *  Draw the view of every enabled `RenderTarget` into its image, the overlays and the HUD left out.
	 *
	 * Called by `onRenderRuntime` and `onUpdateEditor` before the main view; the framebuffer bound before the call is
	 * bound again after it.
	 */
	void renderTargets();

	/**
	 * @brief
	 *  Get the image of a render target of the scene.
	 * @param[in] iName The `targetName` of the `RenderTarget`.
	 * @return Its framebuffer, or null when no render target of that name has drawn yet.
	 */
	[[nodiscard]] auto getRenderTarget(const std::string& iName) const -> shared<renderer::gpu::Framebuffer>;

	/**
	 * @brief
	 *  Access to the primary player.
	 *
	 * Result is cached in `m_primaryPlayerCache` and reused across calls — the
	 * full registry scan only runs after the cache has been invalidated
	 * (entity destroyed, `Player` component added/removed, scene cleared).
	 * Avoids the per-frame O(N) scan from the trigger / input / sound /
	 * dynamic-wall loops that all hit this accessor multiple times per tick.
	 * @return The primary player.
	 */
	[[nodiscard]] auto getPrimaryPlayer() const -> Entity;

	/**
	 * @brief
	 *  Bind every `EntityLink` to its target before the first runtime frame.
	 *
	 * Called at `onStartRuntime` so the per-frame link-update loop starts with a warm cache. A link binds by
	 * `linkedEntityId`; only a link that never had one binds by `linkedEntityName` (one tag index for all the name
	 * lookups). A missing target, a deleted one included, is reported once and the link ignored.
	 */
	void resolveAllEntityLinks();

	/**
	 * @brief
	 *  Bind one `EntityLink` to its target: by UUID, or by name for a link without one (then its UUID is set).
	 *
	 * A target found by UUID also refreshes `linkedEntityName`, so a renamed target keeps its link; a deleted target
	 * leaves the link unbound, never bound to another entity of the same name.
	 * @param[in,out] ioLink The link to bind.
	 * @return True when the target exists.
	 */
	auto resolveEntityLink(component::EntityLink& ioLink) const -> bool;

	/**
	 * @brief
	 *  Give every `EntityLink` that has only a name the UUID of the first entity of that name (silent).
	 *
	 * Run before saving, so an authored link survives a later rename of its target.
	 */
	void assignEntityLinkIds();

	/**
	 * @brief
	 *  Point the entity references of some entities (every component field its `entityRefs()` lists) at new UUIDs
	 *  (duplication, prefab instantiation).
	 * @param[in] iEntities The entities whose references are remapped.
	 * @param[in] iRemap Old target UUID to new target UUID; targets absent from it are kept.
	 */
	static void remapEntityLinks(const std::vector<Entity>& iEntities,
								 const std::unordered_map<core::UUID, core::UUID>& iRemap);

	/**
	 * @brief
	 *  Drop the cached primary-player handle so the next `getPrimaryPlayer()`
	 *  call re-scans the registry.
	 *
	 * Called automatically by entity destruction and by `Player`-component
	 * mutations. External callers that mutate `Player.primary` without going
	 * through the standard component API should call this manually.
	 */
	void invalidatePrimaryPlayerCache() { m_primaryPlayerCache = entt::null; }

	/**
	 * @brief
	 *  Get the list of all entities, in creation order (the order of a loaded file).
	 * @return List of all entities.
	 */
	[[nodiscard]] auto getAllEntities() const -> std::vector<Entity>;

	/**
	 * @brief
	 *  Get root entities only (those with no parent).
	 * @return List of root entities.
	 */
	[[nodiscard]] auto getRootEntities() const -> std::vector<Entity>;

	/**
	 * @brief
	 *  Get the children of an entity.
	 * @param[in] iEntity The parent entity.
	 * @return List of child entities.
	 */
	[[nodiscard]] auto getChildren(const Entity& iEntity) const -> std::vector<Entity>;

	/**
	 * @brief
	 *  Find an entity by its UUID.
	 * @param[in] iUuid The UUID to search for.
	 * @return The entity, or an invalid entity if not found.
	 */
	[[nodiscard]] auto findEntityByUUID(core::UUID iUuid) const -> Entity;

	/**
	 * @brief
	 *  Compute the world-space transform for an entity.
	 *
	 * Walks the whole parent chain, whatever its depth. A chain that loops (corrupted data) is detected and the
	 * entity's local transform is returned instead.
	 * @param[in] iEntity The entity.
	 * @return The world-space transform.
	 */
	[[nodiscard]] auto getWorldTransform(const Entity& iEntity) const -> math::Transform;

	/**
	 * @brief
	 *  Compute the world matrix of every entity for the current frame and hand them to the 2D renderer.
	 *
	 * Walks every entity carrying both `Transform` and `Hierarchy` in pre-order (parents before children, no depth
	 * limit), composing `world = parentWorld * local` once per entity. The matrices are stored in the array returned
	 * by `getWorldMatrices()` (slot = `getWorldIndex(entity)`), kept in the persistent per-entity world cache for
	 * the CPU consumers (an unchanged entity is not recomposed), and passed to `renderer::Renderer2D::setSceneWorlds()`, which uploads them as its `sceneWorlds[]`
	 * storage buffer. The GPU never recomposes the hierarchy.
	 */
	void prepareWorldTransforms() const;

	/**
	 * @brief
	 *  Look up the slot index of an entity in the world-matrix array populated
	 *  by the most recent `prepareWorldTransforms()` call.
	 *
	 * Returns `UINT32_MAX` when the entity is missing from the current frame's
	 * flattening — typically because it lacks a `Transform`/`Hierarchy`
	 * component, was created after the prepare call, or because no prepare has
	 * run yet on this tick. Callers that hit the sentinel must fall back to
	 * the transient world path on the renderer (a per-frame scratch SSBO).
	 * @param[in] iEntity The entity to look up.
	 * @return The slot index, or `UINT32_MAX` if the entity is not in the
	 * current frame's world-matrix array.
	 */
	[[nodiscard]] auto getWorldIndex(const Entity& iEntity) const -> uint32_t;

	/**
	 * @brief
	 *  World matrices computed by the last `prepareWorldTransforms()` call.
	 *
	 * Indexed by the slot returned from `getWorldIndex()`; this is exactly what the 2D renderer uploads to its
	 * `sceneWorlds[]` storage buffer. Empty until the first prepare call.
	 * @return A view over the world matrices, valid until the next `prepareWorldTransforms()` call.
	 */
	[[nodiscard]] auto getWorldMatrices() const -> std::span<const math::mat4>;

	/**
	 * @brief
	 *  Check if an entity is effectively visible: the visibility computed by the last `prepareWorldTransforms()` while
	 *  no visibility nor hierarchy changed since, else a walk of the parent chain.
	 * @param[in] iEntity The entity.
	 * @param[in] iEditorMode True if checking editor visibility, false for game visibility.
	 * @return True if the entity and all its ancestors are visible.
	 */
	[[nodiscard]] auto isEffectivelyVisible(const Entity& iEntity, bool iEditorMode) const -> bool;

	/**
	 * @brief
	 *  Show or hide an entity, in game or in the editor: the way to change a `Visibility` in place.
	 * @param[in] iEntity The entity.
	 * @param[in] iVisible True to show it.
	 * @param[in] iEditorMode True for the editor visibility, false for the game one.
	 */
	void setVisible(const Entity& iEntity, bool iVisible, bool iEditorMode) const;

	/**
	 * @brief
	 *  Tell the scene a `Visibility` or a `Hierarchy` changed in place (an inspector edit, a parent link written by
	 *  hand): the effective visibility computed before is no longer trusted. Adding, replacing or removing either
	 *  component tells it already.
	 */
	void markVisibilityChanged() const noexcept { ++m_visibilityGeneration; }

	/**
	 * @brief
	 *  Tell the scene the bounds of some meshes changed (a runtime mesh rewritten), so its spatial index refiles them.
	 */
	void markMeshBoundsChanged() noexcept { m_spatialDirty = true; }

	/**
	 * @brief
	 *  Whether the current draw pass should include this entity.
	 *
	 * Decision is based on the entity's optional `RendererTag` and the layer being processed; a render layer's
	 * `onRender` uses it to pick the entities routed to it (every entity when no layer is active).
	 * @param[in] iEntity The entity being evaluated.
	 * @return True if the entity should be drawn in the current layer.
	 */
	[[nodiscard]] auto layerAccepts(const Entity& iEntity) const -> bool;

	/**
	 * @brief
	 *  First layer of the active render stack that draws its own entities and has some in this scene.
	 *
	 * Such a layer (the isometric one) makes the editor render the stack layer by layer, as in Play, instead of its
	 * single 2D composite, and puts the viewport in the isometric mode.
	 * @return The layer, or null when the stack holds none with content.
	 */
	[[nodiscard]] auto getSelfDrawnLayer() const -> shared<renderer::RenderLayer>;

	/**
	 * @brief
	 *  Where a world point of an entity lands in the viewport of the frame being drawn.
	 *
	 * Projects through the layer the entity is routed to (`RendererTag`, the first layer when untagged), so a point
	 * of a raycast, isometric or 3D entity lands where that layer draws it. Only valid while the scene renders (the
	 * HUD pass): outside a frame there is no camera.
	 * @param[in] iEntity The entity whose layer projects the point.
	 * @param[in] iWorld The world point.
	 * @param[in] iViewport The viewport size in pixels.
	 * @return Its place in the viewport, or nothing outside a frame.
	 */
	[[nodiscard]] auto projectToViewport(const Entity& iEntity, const math::vec3& iWorld,
										 const math::vec2ui& iViewport) const -> std::optional<renderer::ViewportPoint>;

	/**
	 * @brief
	 *  Where a point of the scene lands in the viewport, as the frame draws it.
	 *
	 * In the frame being drawn (the HUD pass) the point goes through the camera of the frame; outside it, through the
	 * camera entity given, else the primary camera, from its pose of now: the drawn pose from `on_late_update` on (the
	 * physics writes the interpolated poses there). A camera with a render target projects into the pixels of its
	 * target, relative to its own eye when it is far from the floating origin, as `renderTargets` draws it.
	 * @param[in] iWorld The point, in the space of the scene (relative to the floating origin, as the transforms).
	 * @param[in] iCamera The camera entity, or empty.
	 * @param[in] iRouted Entity whose layer (`RendererTag`) projects the point; empty for the first layer.
	 * @return Its place in pixels from the top-left corner and its depth along the view axis, nothing without camera.
	 */
	[[nodiscard]] auto worldToViewport(const math::vec3& iWorld, const Entity& iCamera, const Entity& iRouted) const
			-> std::optional<renderer::ViewportPoint>;

	/**
	 * @brief
	 *  Where a point of the scene lands in the viewport through the frame's camera, else the primary one.
	 * @param[in] iWorld The point, in the space of the scene.
	 * @return Its place and depth, nothing without a camera.
	 */
	[[nodiscard]] auto worldToViewport(const math::vec3& iWorld) const -> std::optional<renderer::ViewportPoint>;

	/**
	 * @brief
	 *  Where a world position lands in the viewport, as the frame draws it (see `worldToViewport`).
	 *
	 * The position is taken in double and made relative to the origin of the view, so a point far from the zero of the
	 * world (`getEntityWorldPosition`) keeps its place on screen.
	 * @param[in] iPosition The world position, the floating origin included.
	 * @param[in] iCamera The camera entity, or empty.
	 * @return Its place and depth, nothing without a camera.
	 */
	[[nodiscard]] auto worldPositionToViewport(const math::vec3d& iPosition, const Entity& iCamera) const
			-> std::optional<renderer::ViewportPoint>;

	/**
	 * @brief
	 *  Where a point of an entity lands in the viewport, as the frame draws it (see `worldToViewport`).
	 *
	 * The point is composed in double from the pose of the entity's root, so a part of a vessel far from the floating
	 * origin keeps its place on screen; it goes through the layer of the entity.
	 * @param[in] iEntity The entity.
	 * @param[in] iOffset The point in the frame of the entity (its rotation and scale apply).
	 * @param[in] iCamera The camera entity, or empty.
	 * @return Its place and depth, nothing without a camera.
	 */
	[[nodiscard]] auto entityToViewport(const Entity& iEntity, const math::vec3& iOffset, const Entity& iCamera) const
			-> std::optional<renderer::ViewportPoint>;

	/**
	 * @brief
	 *  Where a point of an entity lands in the viewport through the frame's camera, else the primary one.
	 * @param[in] iEntity The entity.
	 * @param[in] iOffset The point in the frame of the entity (its origin by default).
	 * @return Its place and depth, nothing without a camera.
	 */
	[[nodiscard]] auto entityToViewport(const Entity& iEntity, const math::vec3& iOffset = {0.f, 0.f, 0.f}) const
			-> std::optional<renderer::ViewportPoint>;

	/**
	 * @brief
	 *  Point the HUD markers measure their distance from: the primary player, else the camera of the frame.
	 * @return The world position, or nothing without a player outside a frame.
	 */
	[[nodiscard]] auto getViewerPosition() const -> std::optional<math::vec3>;

	/**
	 * @brief
	 *  Whether this scene wants the cursor captured for mouse-look (a `VoxelPlayer` with `captureCursor` is present,
	 *  the scene not paused and no window shown).
	 * @return True if at least one voxel player opts into cursor capture; false otherwise (the default).
	 */
	[[nodiscard]] auto wantsCursorCapture() const -> bool;

	/**
	 * @brief
	 *  Whether this scene draws its own cursor, so the system one is hidden over the game (`input.set_cursor_visible`).
	 * @return True while a script hides the system cursor; false otherwise (the default, and after Stop).
	 */
	[[nodiscard]] auto wantsCursorHidden() const -> bool { return m_cursorHidden; }

	/**
	 * @brief
	 *  Hide or show the system cursor over the game (the runner and the Owl Nest viewport apply it in play).
	 * @param[in] iHidden True when the game draws its own cursor.
	 */
	void setCursorHidden(const bool iHidden) { m_cursorHidden = iHidden; }

	/**
	 * @brief
	 *  Set the targeted-block highlight of the voxel HUD for this frame.
	 *
	 * In Play the `owl.voxel_players` system sets it from the player's target; in the editor there is no
	 * player, so the voxel brush pushes its current target here before render.
	 * @param[in] iShow Whether to draw a highlight this frame.
	 * @param[in] iBlock World-grid coordinates of the targeted block (used when `iShow`).
	 * @param[in] iNormal Outward normal of the impacted face (used when `iShow`).
	 */
	void setEditorVoxelHighlight(bool iShow, const math::vec3i& iBlock = {}, const math::vec3i& iNormal = {});

	/**
	 * @brief
	 *  Set the outlined box of the interaction a first-person walker aims at, for this frame.
	 * @param[in] iBox World box to outline, or none to outline nothing.
	 */
	void setInteractionHighlight(const std::optional<math::box3f>& iBox) { m_interactionHighlight = iBox; }

	/**
	 * @brief
	 *  An entity outlined over the 3D scene: the silhouette of the meshes of its subtree.
	 */
	struct Outline {
		/// Root of the outlined subtree.
		core::UUID root{0};
		/// Colour of the line.
		math::vec4 color{1.f, 0.8f, 0.35f, 1.f};
	};

	/**
	 * @brief
	 *  Set the entity outlined from the next frame on (the selection of Owl Nest, what a first-person walker aims at).
	 * @param[in] iOutline The outline, or none to outline nothing.
	 */
	void setOutline(const std::optional<Outline>& iOutline) { m_outline = iOutline; }

	/**
	 * @brief
	 *  Set several entities outlined from the next frame on, each with its own colour, next to the one of `setOutline`.
	 * @param[in] iOutlines The outlines, empty to outline nothing more.
	 */
	void setOutlines(const std::vector<Outline>& iOutlines) { m_outlines = iOutlines; }

	/**
	 * @brief
	 *  Get the entities outlined by `setOutlines`.
	 * @return The outlines.
	 */
	[[nodiscard]] auto getOutlines() const -> const std::vector<Outline>& { return m_outlines; }

	/**
	 * @brief
	 *  Get the entity outlined over the 3D scene.
	 * @return The outline, or none.
	 */
	[[nodiscard]] auto getOutline() const -> const std::optional<Outline>& { return m_outline; }

	/**
	 * @brief
	 *  Whether an entity is the given root or below it in the hierarchy.
	 * @param[in] iHandle The entity.
	 * @param[in] iRoot The root.
	 * @return True when it is in the subtree.
	 */
	[[nodiscard]] auto isInSubtree(entt::entity iHandle, entt::entity iRoot) const -> bool;

	/**
	 * @brief
	 *  Show or hide the aiming crosshair of the voxel HUD for this frame.
	 * @param[in] iShow True to draw the crosshair.
	 */
	void setShowCrosshair(bool iShow);

	/**
	 * @brief
	 *  Show a transient on-screen message (e.g. "Fly mode ON") for a few seconds.
	 * @param[in] iMessage The message text.
	 * @param[in] iSeconds How long to keep it on screen.
	 */
	void showToast(const std::string& iMessage, float iSeconds = 3.f);

	/**
	 * @brief
	 *  Access the systems this scene runs every runtime frame (a copy of `SystemSchedule::getDefault()`).
	 * @return The schedule.
	 */
	[[nodiscard]] auto getSystems() -> SystemSchedule& { return m_systems; }

	/**
	 * @brief
	 *  Access the systems this scene runs every runtime frame.
	 * @return The schedule.
	 */
	[[nodiscard]] auto getSystems() const -> const SystemSchedule& { return m_systems; }

	/**
	 * @brief
	 *  Set the parent of an entity. Handles reparenting and local transform recomputation.
	 * @param[in] iChild The entity to reparent.
	 * @param[in] iNewParent The new parent entity.
	 */
	void setParent(const Entity& iChild, const Entity& iNewParent) const;

	/**
	 * @brief
	 *  Remove an entity from its parent (make it a root entity).
	 * @param[in] iChild The entity to unparent.
	 */
	void unparent(const Entity& iChild) const;

	/**
	 * @brief
	 *  Snap an entity on a socket of another one: the owner becomes its parent and a `SocketAttachment` keeps its
	 *  local transform on the socket from then on (the hierarchy is rebuilt in place, nothing is reloaded).
	 * @param[in] iEntity The entity to attach.
	 * @param[in] iOwner The entity owning the socket (`MeshSockets` or a mesh socket of its `MeshRenderer`).
	 * @param[in] iSocket Name of the socket.
	 * @return False when the owner has no such socket or would become a child of the entity.
	 */
	auto attachToSocket(const Entity& iEntity, const Entity& iOwner, const std::string& iSocket) -> bool;

	/**
	 * @brief
	 *  Release an entity from its socket: the `SocketAttachment` is removed, the entity keeps its parent and its
	 *  current transform.
	 * @param[in] iEntity The entity.
	 * @return False when the entity is attached to no socket.
	 */
	auto detachFromSocket(const Entity& iEntity) -> bool;

	/**
	 * @brief
	 *  Get the transform of a socket relative to its owner, following its bone in the current pose.
	 * @param[in] iOwner The entity owning the socket.
	 * @param[in] iSocket Name of the socket.
	 * @return The local matrix of the socket, nothing when the owner has no such socket.
	 */
	[[nodiscard]] auto getSocketTransform(const Entity& iOwner, std::string_view iSocket) const
			-> std::optional<math::mat4>;

	/**
	 * @brief
	 *  List the sockets of an entity: those of its `MeshSockets`, then those of its mesh file.
	 * @param[in] iOwner The entity.
	 * @return The socket names, without duplicates.
	 */
	[[nodiscard]] auto getSocketNames(const Entity& iOwner) const -> std::vector<std::string>;

	/**
	 * @brief
	 *  Advance the animators of the skinned meshes and compute their poses (the `owl.animation` system).
	 * @param[in] iSeconds Elapsed time.
	 * @param[in] iPreviewOnly True in Edit mode: only the animators previewed in Owl Nest advance.
	 */
	void updateAnimators(float iSeconds, bool iPreviewOnly);

	/**
	 * @brief
	 *  Snap every entity holding a `SocketAttachment` on the socket of its parent (the `owl.sockets` system).
	 */
	void updateSocketAttachments();

	/**
	 * @brief
	 *  Destroy an entity and all its children recursively.
	 * @param[in,out] ioEntity Entity to destroy with children.
	 */
	void destroyEntityWithChildren(Entity& ioEntity);

	/**
	 * @brief
	 *  Queue an entity and its subtree for destruction at the next safe point.
	 *
	 * Used by every runtime-originated destruction (Lua `scene.destroy_entity`, trigger callbacks): the
	 * entity stays alive until `flushPendingDestructions()`, so a script may destroy its own entity
	 * without freeing the Lua state that is running it. Queuing the same entity twice is a no-op.
	 * @param[in] iEntity The entity to destroy.
	 */
	void destroyEntityDeferred(const Entity& iEntity);

	/**
	 * @brief
	 *  Check whether an entity is queued for deferred destruction.
	 * @param[in] iEntity The entity to check.
	 * @return True if the entity is waiting in the destruction queue.
	 */
	[[nodiscard]] auto isPendingDestruction(const Entity& iEntity) const -> bool;

	/**
	 * @brief
	 *  Check whether an entity will be destroyed by the next flush, queued itself or through an ancestor.
	 * @param[in] iEntity The entity to check.
	 * @return True if the entity or one of its ancestors is waiting in the destruction queue.
	 */
	[[nodiscard]] auto isPendingDestructionInTree(const Entity& iEntity) const -> bool;

	/**
	 * @brief
	 *  Destroy every entity queued by `destroyEntityDeferred()`, with its children.
	 *
	 * Each destroyed entity first gets its runtime teardown: Lua `on_destroy` (called once), native
	 * script `onDestroy`, physics body removal and sound stop. Destructions queued by `on_destroy` are
	 * processed in the same call. Run at the end of `onUpdateRuntime()` (after scripts, physics and
	 * triggers) and at the start of `onEndRuntime()`.
	 */
	void flushPendingDestructions();

	/**
	 * @brief
	 *  Call Lua `on_collision(other_id)` on both entities of every collision begun this step.
	 *
	 * Called from `onUpdateRuntime` right after the physics step. Entities that are gone, hidden, or
	 * queued for destruction (themselves or through an ancestor) are skipped; the check is redone
	 * before each call, so a callback that destroys the other entity cancels its notification.
	 */
	void dispatchCollisionEvents();

	/**
	 * @brief
	 *  Call Lua `on_physics_invalid(id)` on the entity, the scene, the HUD and the mod scripts for every body the
	 *  physics froze for a pose that is not finite (`PhysicCommand::takeInvalidBodies`).
	 */
	void dispatchInvalidBodies();

	/**
	 * @brief
	 *  Duplicate an entity and all its descendants recursively.
	 * @param[in] iEntity Root entity of the subtree to duplicate.
	 * @return The duplicated root entity.
	 */
	auto duplicateSubtree(const Entity& iEntity) -> Entity;

	/**
	 * @brief
	 *  Rebuild children lists from parent references.
	 *
	 * Called after deserialization to reconstruct childrenIds from parentId relationships.
	 * Repairs corrupted data on the way, with a warning each time: an entity whose parent
	 * does not exist moves to the root, and every hierarchy cycle is cut (one entity of the
	 * cycle becomes a root), so subtree walks always terminate.
	 */
	void rebuildHierarchyChildren();

	/**
	 * @brief
	 *  View of the entities holding every given component.
	 *
	 * The ECS store itself stays inside the engine (`scene::RegistryAccess`, private): code outside it iterates
	 * the entities through views and reaches one entity through `Entity`.
	 * @tparam Components The components the entities hold.
	 * @tparam Exclude The components the entities lack.
	 * @param[in] iExclude The excluded components (`entt::exclude<...>`).
	 * @return The EnTT view.
	 */
	template<typename... Components, typename... Exclude>
	[[nodiscard]] auto view(const entt::exclude_t<Exclude...> iExclude = entt::exclude_t<Exclude...>{}) {
		return m_registry.view<Components...>(iExclude);
	}

	/**
	 * @brief
	 *  Read-only view of the entities holding every given component.
	 * @tparam Components The components the entities hold.
	 * @tparam Exclude The components the entities lack.
	 * @param[in] iExclude The excluded components (`entt::exclude<...>`).
	 * @return The EnTT view.
	 */
	template<typename... Components, typename... Exclude>
	[[nodiscard]] auto view(const entt::exclude_t<Exclude...> iExclude = entt::exclude_t<Exclude...>{}) const {
		return m_registry.view<Components...>(iExclude);
	}

	/**
	 * @brief
	 *  Whether a handle names a living entity of this scene.
	 * @param[in] iEntity The handle.
	 * @return True when the entity exists.
	 */
	[[nodiscard]] auto isValid(const entt::entity iEntity) const -> bool { return m_registry.valid(iEntity); }
	/**
	 * @brief
	 *  List the statuses.
	 */
	enum struct Status : uint8_t {
		Editing,///< Editing.
		Playing,///< Playing.
		Ended,///< Play ended with an outcome (`endPlay`): only the `Ended` systems run.
	};
	/// The scene status.
	Status status = Status::Editing;

	/**
	 * @brief
	 *  How a Play session ended, which the game or the runner interprets.
	 */
	struct PlayOutcome {
		/// Name of the outcome the game reads (`"victory"`, `"death"` for the engine triggers).
		std::string name;
		/// Message the `owl.game_over` system draws, empty for none.
		std::string message;
	};

	/**
	 * @brief
	 *  End the Play session with an outcome: the status becomes `Ended` until `onEndRuntime`.
	 * @param[in] iOutcome The outcome.
	 */
	void endPlay(PlayOutcome iOutcome);

	/**
	 * @brief
	 *  The outcome the Play session ended with.
	 * @return The outcome, nothing before `endPlay`.
	 */
	[[nodiscard]] auto getPlayOutcome() const -> const std::optional<PlayOutcome>& { return m_playOutcome; }
	/**
	 * @brief
	 *  Describes a pending teleport request (set by Teleport triggers).
	 */
	struct TeleportRequest {
		/// Whether a teleport is pending.
		bool pending = false;
		/// Level to load (empty = same level).
		std::string levelName;
		/// Name of the target entity to teleport to.
		std::string targetName;
		/// Player velocity to apply after teleport (rotated by delta).
		math::vec2f initialVelocity = {0.f, 0.f};
		/// Rotation delta between trigger and target.
		float rotationDelta = 0.f;
		/// Mount the mods the player chose before loading the level (`mods.apply`).
		bool applyMods = false;
		/// Keep this scene in memory, suspended, instead of ending it (`KeptScenes`).
		bool keepCurrent = false;
	};
	/// Pending teleport request (used for cross-level teleport).
	TeleportRequest teleportRequest;
	/**
	 * @brief
	 *  Describes a pending save/load request (set by Lua scripts).
	 */
	struct SaveLoadRequest {
		/// Whether a save or load is pending.
		bool pending = false;
		/// True = load, false = save.
		bool isLoad = false;
		/// Save slot number.
		uint32_t slot = 0;
		/// For a save: written by a worker of the scheduler (`SaveManager::saveAsync`) instead of the calling thread.
		bool async = false;
	};
	/// Pending save/load request.
	SaveLoadRequest saveLoadRequest;
	/// Set to true when the game requests to quit (Lua scene.quit()).
	bool quitRequested = false;

	/**
	 * @brief
	 *  Count the entities in the scene.
	 * @return The count of Entity in the scene.
	 */
	[[nodiscard]] auto getEntityCount() const -> uint32_t;

	/**
	 * @brief
	 *  Access the game state.
	 * @return The game state.
	 */
	[[nodiscard]] auto getGameState() -> GameState& { return m_gameState; }

	/**
	 * @brief
	 *  Access the game state (const).
	 * @return The game state.
	 */
	[[nodiscard]] auto getGameState() const -> const GameState& { return m_gameState; }

	/**
	 * @brief
	 *  Access the scene's enabled-renderers config (mutable).
	 * @return The enabled-renderers configuration.
	 */
	[[nodiscard]] auto getEnabledRenderers() -> renderer::EnabledRenderersConfig& { return m_enabledRenderers; }

	/**
	 * @brief
	 *  Access the scene's enabled-renderers config (const).
	 * @return The enabled-renderers configuration.
	 */
	[[nodiscard]] auto getEnabledRenderers() const -> const renderer::EnabledRenderersConfig& {
		return m_enabledRenderers;
	}

	/**
	 * @brief
	 *  Access the scene's physics settings (mutable). Read by `PhysicCommand::init()`.
	 * @return The physics settings.
	 */
	[[nodiscard]] auto getPhysicsSettings() -> PhysicsSettings& { return m_physicsSettings; }

	/**
	 * @brief
	 *  Access the scene's physics settings (const).
	 * @return The physics settings.
	 */
	[[nodiscard]] auto getPhysicsSettings() const -> const PhysicsSettings& { return m_physicsSettings; }

	/**
	 * @brief
	 *  Orbits kept without a body, by id (`physics::PhysicCommand::setRailsOrbit`), saved with the scene.
	 * @return The records.
	 */
	[[nodiscard]] auto getRailsOrbits() -> std::map<uint64_t, RailsOrbit>& { return m_railsOrbits; }

	/**
	 * @brief
	 *  Orbits kept without a body (const).
	 * @return The records.
	 */
	[[nodiscard]] auto getRailsOrbits() const -> const std::map<uint64_t, RailsOrbit>& { return m_railsOrbits; }

	/**
	 * @brief
	 *  The clock of the orbits on rails: the seconds the `owl.orbits` system has advanced, warped durations included;
	 *  saved with the scene.
	 * @return The time, in seconds.
	 */
	[[nodiscard]] auto getRailsTime() const -> double { return m_railsTime; }

	/**
	 * @brief
	 *  Set the clock of the orbits on rails.
	 * @param[in] iSeconds The time, in seconds.
	 */
	void setRailsTime(const double iSeconds) { m_railsTime = iSeconds; }

	/**
	 * @brief
	 *  Resources, alarms and watched events of the orbits on rails, by id of their record, saved with the scene.
	 *
	 * `physics::PhysicCommand` changes them (`setRailsResource`, `setRailsAlarm`, `watchRailsShadow`); a ledger written
	 * here asks for `resetRailsSchedule()` afterwards.
	 * @return The ledgers; a record without one has none of these.
	 */
	[[nodiscard]] auto getRailsLedgers() -> std::map<uint64_t, RailsLedger>& { return m_railsLedgers; }

	/**
	 * @brief
	 *  Resources, alarms and watched events of the orbits on rails (const).
	 * @return The ledgers.
	 */
	[[nodiscard]] auto getRailsLedgers() const -> const std::map<uint64_t, RailsLedger>& { return m_railsLedgers; }

	/**
	 * @brief
	 *  The ordered list of the next event of every ledger, built from them when missing.
	 * @return The list.
	 */
	[[nodiscard]] auto getRailsSchedule() -> RailsSchedule&;

	/**
	 * @brief
	 *  Forget the list of the next events: it is built again from the ledgers at its next use.
	 */
	void resetRailsSchedule();

	/**
	 * @brief
	 *  Access the scene's mix (mutable): volume, mute and solo of each bus, Doppler factor, given to the mixer when
	 *  the scene starts.
	 * @return The mix.
	 */
	[[nodiscard]] auto getMixSettings() -> sound::MixSettings& { return m_mixSettings; }

	/**
	 * @brief
	 *  Access the scene's mix (const).
	 * @return The mix.
	 */
	[[nodiscard]] auto getMixSettings() const -> const sound::MixSettings& { return m_mixSettings; }

	/**
	 * @brief
	 *  Switch every running adaptive music of the scene to a state.
	 * @param[in] iState The name of the state.
	 * @return True when at least one music knows the state.
	 */
	auto setMusicState(std::string_view iState) -> bool;

	/**
	 * @brief
	 *  State of the first running adaptive music of the scene.
	 * @return The state, empty when no music runs.
	 */
	[[nodiscard]] auto getMusicState() const -> std::string;

	/**
	 * @brief
	 *  Access the scene's floating origin settings (mutable), read every frame by the `owl.floating_origin` system.
	 * @return The floating origin settings.
	 */
	[[nodiscard]] auto getFloatingOriginSettings() -> FloatingOriginSettings& { return m_floatingOriginSettings; }

	/**
	 * @brief
	 *  Access the scene's floating origin settings (const).
	 * @return The floating origin settings.
	 */
	[[nodiscard]] auto getFloatingOriginSettings() const -> const FloatingOriginSettings& {
		return m_floatingOriginSettings;
	}

	/**
	 * @brief
	 *  Access the scene's world partition settings (mutable), read every frame by the `owl.world_streaming` system.
	 * @return The world partition settings.
	 */
	[[nodiscard]] auto getWorldPartitionSettings() -> WorldPartitionSettings& { return m_worldPartitionSettings; }

	/**
	 * @brief
	 *  Access the scene's world partition settings (const).
	 * @return The world partition settings.
	 */
	[[nodiscard]] auto getWorldPartitionSettings() const -> const WorldPartitionSettings& {
		return m_worldPartitionSettings;
	}

	/**
	 * @brief
	 *  The streaming runtime of the world partition (which cells are loaded), created on the first call; a copy of
	 *  the scene starts with none.
	 * @return The streamer.
	 */
	[[nodiscard]] auto getWorldStreamer() -> WorldStreamer&;

	/**
	 * @brief
	 *  Whether the scene has a streaming runtime yet.
	 * @return True once `getWorldStreamer` was called.
	 */
	[[nodiscard]] auto hasWorldStreamer() const -> bool { return mp_worldStreamer != nullptr; }

	/**
	 * @brief
	 *  World position of an entity in double: its `WorldPosition` for a root that has one, the world origin plus its
	 *  world transform for another root, and for a child its root's pose in double carrying its place below the root
	 *  (a child far from a turning root keeps its place to the millimetre).
	 * @param[in] iEntity The entity.
	 * @return The world position.
	 */
	[[nodiscard]] auto getEntityWorldPosition(const Entity& iEntity) const -> math::vec3d;

	/**
	 * @brief
	 *  The active reference frame: the entity of a `Frame` component the floating origin, the physics and the world
	 *  origin are expressed in; 0 for the universe.
	 * @return The frame entity.
	 */
	[[nodiscard]] auto getActiveFrame() const -> core::UUID { return m_activeFrame; }

	/**
	 * @brief
	 *  Name the active frame without moving anything: for the loader of a scene file, which restores the origin with
	 *  it. A running scene uses `setActiveFrame`.
	 * @param[in] iFrame The frame entity, 0 for the universe.
	 */
	void setActiveFrameId(const core::UUID iFrame) { m_activeFrame = iFrame; }

	/**
	 * @brief
	 *  Make another frame the active one: the world origin is expressed in it, every root entity with a
	 *  `WorldPosition` is placed again relative to it (the stored positions are not touched, so nothing loses
	 *  precision), and the physics world is built again from the entities of the new frame, the dynamic bodies keeping
	 *  their velocity. Entities without a `WorldPosition` keep their `Transform`; the bodies of the other frames are not
	 *  simulated.
	 * @param[in] iFrame The frame entity, 0 for the universe; one without a `Frame` component is refused.
	 * @param[in] iFocus Where the new world origin stands, in the new frame; none keeps the physical point the world
	 *  origin was at.
	 */
	void setActiveFrame(core::UUID iFrame, const std::optional<math::vec3d>& iFocus = std::nullopt);

	/**
	 * @brief
	 *  Position of the origin of a frame in the universe.
	 * @param[in] iFrame The frame entity, 0 for the universe.
	 * @return The origin; zero for the universe, an entity without a `Frame` or a disabled one.
	 */
	[[nodiscard]] auto getFrameOrigin(core::UUID iFrame) const -> math::vec3d;

	/**
	 * @brief
	 *  Where the origin of a frame stands relative to the origin of the active frame.
	 * @param[in] iFrame The frame entity, 0 for the universe.
	 * @return The offset, zero for the active frame itself.
	 */
	[[nodiscard]] auto getFrameOffset(core::UUID iFrame) const -> math::vec3d;

	/**
	 * @brief
	 *  Express a position of one frame in another.
	 * @param[in] iPosition The position, relative to the origin of `iFrom`.
	 * @param[in] iFrom The frame it is measured from, 0 for the universe.
	 * @param[in] iTo The frame to express it in, 0 for the universe.
	 * @return The position relative to the origin of `iTo`; the precision of a double at the distance of the frames.
	 */
	[[nodiscard]] auto convertPosition(const math::vec3d& iPosition, core::UUID iFrom, core::UUID iTo) const
			-> math::vec3d;

	/**
	 * @brief
	 *  World position of the scene origin: the point the float `Transform` of a root entity is relative to.
	 * @return The world origin, in double precision.
	 */
	[[nodiscard]] auto getWorldOrigin() const -> const math::vec3d& { return m_worldOrigin; }

	/**
	 * @brief
	 *  Move the world origin, keeping every root entity where it is in the world.
	 *
	 * A root entity with a `WorldPosition` is placed again from it; any other root entity is translated by the shift.
	 * Children follow their parent.
	 * @param[in] iOrigin The new world origin.
	 */
	void shiftWorldOrigin(const math::vec3d& iOrigin);

	/**
	 * @brief
	 *  Bring the `WorldPosition` and the `Transform` of every root entity in step: a moved `Transform` updates the world
	 *  position, an edited world position moves the `Transform`.
	 */
	void syncWorldPositions();

	/**
	 * @brief
	 *  Fixed simulation clock of the scene (mutable): the ticks of `onUpdateRuntime`, the physics steps.
	 *
	 * `onStartRuntime()` resets it and gives it the simulation settings of the engine context (the project's tick
	 * rate) when the scene has one; a scene without context keeps the settings set here.
	 * @return The simulation clock.
	 */
	[[nodiscard]] auto getSimulationClock() -> SimulationClock& { return m_simulationClock; }

	/**
	 * @brief
	 *  Fixed simulation clock of the scene (const).
	 * @return The simulation clock.
	 */
	[[nodiscard]] auto getSimulationClock() const -> const SimulationClock& { return m_simulationClock; }

	/**
	 * @brief
	 *  Visibility of the sky of the `Environment` (and the light it casts), from 0 to 1: the `owl.sky_blend` system
	 *  sets it each frame from the altitude of the primary camera over the `Planet` with a sky fade.
	 * @return The factor applied to the intensity of the environment, 1 by default.
	 */
	[[nodiscard]] auto getSkyBlend() const -> float { return m_skyBlend; }

	/**
	 * @brief
	 *  Set the visibility of the sky of the `Environment`.
	 * @param[in] iBlend The factor applied to its intensity, clamped to [0, 1].
	 */
	void setSkyBlend(const float iBlend) { m_skyBlend = std::clamp(iBlend, 0.f, 1.f); }

	/**
	 * @brief
	 *  Rate of a subspace: the time of its entities (`component::Subspace`) runs that many times faster than the
	 *  scene's, in whole ticks of the same duration.
	 * @param[in] iSubspace The subspace, above 0 (the base subspace follows the scene's time scale).
	 * @param[in] iRate The rate, clamped from 0 to 64; 1 is the scene's pace.
	 */
	void setSubspaceRate(uint32_t iSubspace, double iRate);

	/**
	 * @brief
	 *  Rate of a subspace.
	 * @param[in] iSubspace The subspace.
	 * @return Its rate, 1 when none was set.
	 */
	[[nodiscard]] auto getSubspaceRate(uint32_t iSubspace) const -> double;

	/**
	 * @brief
	 *  Forget the authored rate of a subspace.
	 * @param[in] iSubspace The subspace.
	 * @return True when it had one.
	 */
	auto removeSubspaceRate(uint32_t iSubspace) -> bool;

	/**
	 * @brief
	 *  The authored rates of the subspaces (`Subspaces:` in the scene file).
	 * @return The rates by subspace.
	 */
	[[nodiscard]] auto getSubspaceRates() const -> const std::map<uint32_t, double>& { return m_subspaceRates; }

	/**
	 * @brief
	 *  Simulation clock of a subspace, created when asked for; the base subspace has the scene's clock.
	 * @param[in] iSubspace The subspace.
	 * @return The clock.
	 */
	[[nodiscard]] auto getSubspaceClock(uint32_t iSubspace) -> SimulationClock&;

	/**
	 * @brief
	 *  Simulation clock of a subspace.
	 * @param[in] iSubspace The subspace.
	 * @return The clock, none for a subspace that never ticked.
	 */
	[[nodiscard]] auto findSubspaceClock(uint32_t iSubspace) const -> const SimulationClock*;

	/**
	 * @brief
	 *  Subspaces other than the base one that have a clock.
	 * @return Their ids, ascending.
	 */
	[[nodiscard]] auto getSubspaceIds() const -> std::vector<uint32_t>;

	/**
	 * @brief
	 *  Whether the scene has an entity in a subspace or a subspace rate: the subspace clocks run.
	 * @return True when subspaces are in use.
	 */
	[[nodiscard]] auto usesSubspaces() const -> bool;

	/**
	 * @brief
	 *  Subspace of an entity: the one of its `Subspace` component, else of its nearest ancestor that has one.
	 * @param[in] iEntity The entity.
	 * @return The subspace id, 0 when neither it nor an ancestor has the component.
	 */
	[[nodiscard]] auto getSubspaceOf(const Entity& iEntity) const -> uint32_t;

	/**
	 * @brief
	 *  Time warp on rails of a subspace: each of its ticks lasts that many times its duration, its orbits and spins
	 *  advance in closed form and its physics bodies go on rails. Deterministic when set from a tick of that subspace
	 *  (a script reading an input), applied from its next tick. `onStartRuntime()` sets every factor back to 1.
	 * @param[in] iSubspace The subspace, above 0 (the base subspace warps with the scene's time scale).
	 * @param[in] iFactor The factor, clamped to [1, `maxTimeScale`] (a non-finite one is ignored).
	 */
	void setSubspaceRailsFactor(uint32_t iSubspace, double iFactor);

	/**
	 * @brief
	 *  Time warp on rails of a subspace.
	 * @param[in] iSubspace The subspace.
	 * @return The factor, `getRailsFactor()` for the base subspace, 1 when none was set.
	 */
	[[nodiscard]] auto getSubspaceRailsFactor(uint32_t iSubspace) const -> double;

	/**
	 * @brief
	 *  Time a subspace has simulated since Play started: the sum of its ticks, each its duration times its rails factor.
	 * @param[in] iSubspace The subspace (0 for the base one).
	 * @return The time, in seconds.
	 */
	[[nodiscard]] auto getSubspaceTime(uint32_t iSubspace) const -> double;

	/**
	 * @brief
	 *  Move every entity of a subspace into another at once, their orbits advanced by the time between the two
	 *  subspaces (`getSubspaceTime`). A lockstep match merges through `network::GameSession::mergeSubspace`.
	 * @param[in] iFrom The subspace emptied.
	 * @param[in] iInto The subspace the entities enter.
	 * @return The number of entities moved.
	 */
	auto mergeSubspace(uint32_t iFrom, uint32_t iInto) -> size_t;

	/**
	 * @brief
	 *  Take the entities that follow a player out of a subspace: no clock simulates them until `endSubspaceTransit`.
	 * @param[in] iSubspace The subspace they leave.
	 * @param[in] iPlayer The player they follow (`Subspace::player`).
	 * @return The number of entities taken.
	 */
	auto beginSubspaceTransit(uint32_t iSubspace, uint32_t iPlayer) -> size_t;

	/**
	 * @brief
	 *  Hand the entities in transit that follow a player to a subspace, their orbits advanced to its time.
	 * @param[in] iPlayer The player they follow.
	 * @param[in] iSubspace The subspace they enter.
	 * @param[in] iSeconds Time to advance the orbiting bodies by, in seconds (negative goes back).
	 * @return The number of entities handed over.
	 */
	auto endSubspaceTransit(uint32_t iPlayer, uint32_t iSubspace, double iSeconds) -> size_t;

	/**
	 * @brief
	 *  Seed of the random streams of the simulation (`Simulation: seed:` in the scene file).
	 * @return The seed.
	 */
	[[nodiscard]] auto getRandomSeed() const -> uint64_t { return m_randomSeed; }

	/**
	 * @brief
	 *  Set the seed of the random streams; the streams restart from it.
	 * @param[in] iSeed The seed.
	 */
	void setRandomSeed(uint64_t iSeed);

	/**
	 * @brief
	 *  Named random stream of the simulation, created from the scene seed on first use.
	 *
	 * One stream per system (`owl.entity` for the UUIDs of the entities created in Play, `lua` for `math.random`):
	 * a system drawing one more value leaves the others unchanged. `onStartRuntime()` restarts every stream, so
	 * the same seed and the same inputs replay the same game.
	 * @param[in] iName The stream name.
	 * @return The stream.
	 */
	[[nodiscard]] auto getRandomStream(std::string_view iName) -> math::RandomStream&;

	/**
	 * @brief
	 *  Every random stream drawn from since the last restart, by name.
	 * @return The streams.
	 */
	[[nodiscard]] auto getRandomStreams() const -> const std::map<std::string, math::RandomStream, std::less<>>& {
		return m_randomStreams;
	}

	/// Highest accepted time scale.
	static constexpr float maxTimeScale = 100000.f;

	/**
	 * @brief
	 *  Set the speed of the scene clock: the frame duration the runtime update gives to the scripts, the fixed ticks,
	 *  the physics, the animations and the behaviours is the real one times this scale.
	 *
	 * The UI input, the screen transitions and the toasts keep the real time. `onStartRuntime()` sets it back to 1.
	 * Above `PhysicsSettings::railsTimeScale` the time warps: the ticks run at that scale at most, each one lasting
	 * `getRailsFactor()` times its duration, and the physics bodies go on rails (`physics::PhysicCommand::isOnRails()`).
	 * @param[in] iScale The scale, clamped to [0, `maxTimeScale`] (a non-finite one is ignored).
	 */
	void setTimeScale(float iScale);

	/**
	 * @brief
	 *  How much longer than its duration a tick of the last runtime frame lasted: 1 below the rails time scale, the time
	 *  scale over `PhysicsSettings::railsTimeScale` above it (time warp).
	 * @return The factor, at least 1.
	 */
	[[nodiscard]] auto getRailsFactor() const -> double { return m_railsFactor; }

	/**
	 * @brief
	 *  Speed of the scene clock.
	 * @return The scale set by `setTimeScale`, 1 by default.
	 */
	[[nodiscard]] auto getTimeScale() const -> float { return m_timeScale; }

	/**
	 * @brief
	 *  Pause or resume the scene clock: paused, the runtime update runs every frame with a zero duration (no tick, no
	 *  physics step, no animation), the scripts still get `on_update` to drive a pause menu.
	 *
	 * `onStartRuntime()` resumes it.
	 * @param[in] iPaused True to pause.
	 */
	void setPaused(const bool iPaused) { m_paused = iPaused; }

	/**
	 * @brief
	 *  Whether the scene clock is paused.
	 * @return True when paused.
	 */
	[[nodiscard]] auto isPaused() const -> bool { return m_paused; }

	/**
	 * @brief
	 *  Scale the runtime update applies to the frame duration.
	 * @return 0 when paused, else the time scale.
	 */
	[[nodiscard]] auto getEffectiveTimeScale() const -> float { return m_paused ? 0.f : m_timeScale; }

	/**
	 * @brief
	 *  Real duration of the last runtime frame, before the time scale and the pause.
	 * @return The duration in seconds.
	 */
	[[nodiscard]] auto getRealFrameSeconds() const -> float { return m_realFrameSeconds; }

	/**
	 * @brief
	 *  Queue the entities of a subtree spawned at runtime (a prefab instance) to start: their scripts are created
	 *  and get `on_create`, their animations play and their timer triggers start at the next safe point of the runtime
	 *  update (before or after the scripts of the frame), never inside the script call that spawned them.
	 * @param[in] iRoot The root of the subtree.
	 */
	void startSpawnedSubtree(const Entity& iRoot);

	/**
	 * @brief
	 *  Start the subtrees queued by `startSpawnedSubtree`; the ones destroyed meanwhile are skipped.
	 */
	void flushPendingSpawns();

	/**
	 * @brief
	 *  Input of the running step: the tick frame inside a simulation tick, the frame one otherwise.
	 *
	 * `onUpdateRuntime()` samples `input::Input::readState()` once per frame into the frame input, and builds one
	 * tick input per simulation tick (`input::InputSampler`): the `tick` functions and `on_tick` see each edge once
	 * whatever the number of ticks in a frame, the `update` functions and `on_update` see it once per frame.
	 * `onStartRuntime()` starts both from the held state, without edge.
	 * @return The input frame.
	 */
	[[nodiscard]] auto getInputFrame() const -> const input::InputFrame& {
		return m_inTick ? m_tickInput : m_frameInput;
	}

	/**
	 * @brief
	 *  Actions of the running step: the tick frame inside a simulation tick, the frame one otherwise.
	 *
	 * The actions of the game's map (`app::EngineContext::getActionMap()`, the built-in ones without a context)
	 * evaluated on `getInputFrame()` each time the input advances: gameplay and scripts read these, not the keys.
	 * @return The action frame.
	 */
	[[nodiscard]] auto getActions() const -> const input::ActionFrame& {
		return m_inTick ? m_tickActions : m_frameActions;
	}

	/**
	 * @brief
	 *  Whether the window cursor is captured in this runtime frame (mouse look), the recorded one in a replay.
	 * @return True if captured.
	 */
	[[nodiscard]] auto isCursorCaptured() const -> bool { return m_cursorCaptured; }

	/**
	 * @brief
	 *  Record the next Play session of the scene into a `Replay`.
	 *
	 * A replay starts with the runtime: asked while the scene is edited, the recording starts with the next
	 * `onStartRuntime()`; asked while it plays, it is refused. False drops the recording. A replay played meanwhile is
	 * recorded again: same frames, world hashes of this build.
	 * @param[in] iRecord Whether to record.
	 * @return True if the request is taken.
	 */
	auto setRecordingReplay(bool iRecord) -> bool;

	/**
	 * @brief
	 *  Whether a recording is asked or running.
	 * @return True if recording.
	 */
	[[nodiscard]] auto isRecordingReplay() const -> bool { return m_recordArmed; }

	/**
	 * @brief
	 *  Stop the recording and hand it over.
	 * @return The replay of the session so far, none if nothing was recorded.
	 */
	[[nodiscard]] auto takeRecordedReplay() -> std::optional<Replay>;

	/**
	 * @brief
	 *  The session recorded so far, left in place.
	 * @return The recording, none when the scene does not record.
	 */
	[[nodiscard]] auto getRecordedReplay() const -> const std::optional<Replay>& { return m_recording; }

	/**
	 * @brief
	 *  Stop the replay at the frame it reached and record from there, live.
	 *
	 * The recording starts with the frames and the checkpoints already replayed, the start state of the replay and its
	 * settings: the session goes on as if it had been recorded live up to here (the rewind of the editor branches a
	 * new session this way). The frames not replayed yet are dropped.
	 * @return True if taken, false when the scene does not play a replay.
	 */
	auto takeOverReplay() -> bool;

	/**
	 * @brief
	 *  Replay a recorded session from the next `onStartRuntime()`, instead of reading the devices.
	 *
	 * The seed and the simulation settings of the replay apply, each frame takes its recorded duration and input
	 * whatever the caller passes, and the world hash is compared at every checkpoint. Once every frame is replayed,
	 * the scene reads the devices again. Null stops the replay.
	 * @param[in] iReplay The replay.
	 * @return True if the request is taken (refused while the scene plays).
	 */
	auto setPlaybackReplay(const shared<const Replay>& iReplay) -> bool;

	/**
	 * @brief
	 *  Whether the scene is replaying a recorded session (not yet finished).
	 * @return True if replaying.
	 */
	[[nodiscard]] auto isPlayingReplay() const -> bool { return mp_playback != nullptr && !m_replayProgress.finished; }

	/**
	 * @brief
	 *  Where the replay stands.
	 * @return The progress, empty without replay.
	 */
	[[nodiscard]] auto getReplayProgress() const -> const ReplayProgress& { return m_replayProgress; }

	/**
	 * @brief
	 *  Route the mouse handed to the HUD for the coming frame through the replay (`UiInputSystem::update`).
	 * @param[in] iLive The mouse read by the caller.
	 * @return The mouse to use: the live one (recorded when recording), the recorded one when replaying, none when the
	 *  recorded frame had no HUD update.
	 */
	[[nodiscard]] auto routeUiPointer(const ReplayPointer& iLive) -> std::optional<ReplayPointer>;

	/**
	 * @brief
	 *  Physical world of this scene, created by `physics::PhysicCommand::init()`.
	 * @return The world, or nullptr while the scene is not simulated.
	 */
	[[nodiscard]] auto getPhysicsWorld() const -> physics::PhysicsWorld* { return m_physicsWorld.get(); }

	/**
	 * @brief
	 *  Pathfinding state of this scene (graphs of its tilemaps and path requests), created on first use.
	 * @return The navigation world.
	 */
	[[nodiscard]] auto getNavigation() const -> nav::NavWorld&;

	/**
	 * @brief
	 *  Engine state this scene uses (screen transition, settings, voxel meshes): the application's one by default.
	 * @return The engine context, or nullptr when the scene was created without application and none was given.
	 */
	[[nodiscard]] auto getEngineContext() const -> app::EngineContext* { return mp_engineContext; }

	/**
	 * @brief
	 *  The sound of the engine context of the scene.
	 * @return The sound, or nullptr without an engine context or for a silent scene.
	 */
	[[nodiscard]] auto getSound() const -> sound::SoundSystem*;

	/**
	 * @brief
	 *  Cut the scene from the sound: it plays none and leaves those of the other scenes alone.
	 * @param[in] iSilent True to cut it.
	 */
	void setSilent(const bool iSilent) { m_silent = iSilent; }

	/**
	 * @brief
	 *  The renderer of the engine context of the scene.
	 * @return The renderer, or nullptr without an engine context.
	 */
	[[nodiscard]] auto getRenderer() const -> renderer::Renderer*;

	/**
	 * @brief
	 *  Give the scene the engine context it uses (tests create their own); kept by `copy()`.
	 * @param[in] iContext The context, or nullptr to run without transition overlay nor voxel meshes.
	 */
	void setEngineContext(app::EngineContext* iContext) { mp_engineContext = iContext; }

	/**
	 * @brief
	 *  Network session the runtime reports to: the one of the engine context when it has one, taken by
	 *  `onStartRuntime()`, else the one given here.
	 * @param[in] iHook The hook, nullptr for none.
	 */
	void setNetworkHook(const shared<NetworkHook>& iHook) { m_networkHook = iHook; }

	/**
	 * @brief
	 *  Network session the runtime reports to.
	 * @return The hook, nullptr when the scene plays alone.
	 */
	[[nodiscard]] auto getNetworkHook() const -> NetworkHook* { return m_networkHook.get(); }

	/**
	 * @brief
	 *  Task scheduler the scene prepares its renders on: the application's one by default.
	 * @return The scheduler, or nullptr when the scene was created without application and none was given.
	 */
	[[nodiscard]] auto getTaskScheduler() const -> core::task::Scheduler* { return mp_taskScheduler; }

	/**
	 * @brief
	 *  Give the scene the scheduler it prepares its renders on (tests create their own); kept by `copy()`.
	 * @param[in] iScheduler The scheduler, or nullptr to prepare on the calling thread only.
	 */
	void setTaskScheduler(core::task::Scheduler* iScheduler) { mp_taskScheduler = iScheduler; }

	/**
	 * @brief
	 *  Smallest entity count for which `prepareWorldTransforms()` and the spatial index update run on the scheduler.
	 * @return The entity count.
	 */
	[[nodiscard]] auto getParallelMinEntities() const -> size_t { return m_parallelMinEntities; }

	/**
	 * @brief
	 *  Set the smallest entity count for which the render preparation runs on the scheduler; the result does not
	 *  depend on it (tests compare both paths).
	 * @param[in] iMinEntities The entity count: 0 always runs in parallel, `SIZE_MAX` never.
	 */
	void setParallelMinEntities(const size_t iMinEntities) { m_parallelMinEntities = iMinEntities; }

	/**
	 * @brief
	 *  Mouse state of the scene's runtime UI, kept by `UiInputSystem` from one frame to the next.
	 */
	struct UiInputState {
		/// Whether a UI element is currently hovered.
		bool consuming = false;
		/// Whether the mouse was pressed last frame (for click detection).
		bool wasPressed = false;
		/// Whether `mousePosition` was set by an update (a HUD tool cursor needs a mouse).
		bool hasMouse = false;
		/// Whether the pointer of the last update is a finger: no hover without a finger down, larger hit areas.
		bool touchPointer = false;
		/// Mouse position of the last update, in Y-down viewport pixels.
		math::vec2 mousePosition{0.f, 0.f};
		/// `UiWindow` whose title bar or grip is being dragged (`entt::null` for none).
		entt::entity dragWindow = entt::null;
		/// Whether the drag of `dragWindow` resizes it (its grip) instead of moving it.
		bool dragResizes = false;
		/// Whether the drag of `dragWindow` changed the window.
		bool dragChanged = false;
		/// Distance from the top-left corner of the dragged window (the bottom-right one for its grip) to the mouse, in pixels.
		math::vec2 dragGrab{0.f, 0.f};
		/// Whether `dragWindow` belongs to the HUD asset rather than to the scene.
		bool dragInHud = false;
		/// `UiScrollView` or `UiList` whose bar thumb is being dragged (`entt::null` for none).
		entt::entity dragScroll = entt::null;
		/// Whether `dragScroll` belongs to the HUD asset rather than to the scene.
		bool dragScrollInHud = false;
		/// Whether the dragged bar is the vertical one.
		bool dragScrollVertical = true;
		/// Distance from the start of the dragged thumb to the mouse, in pixels.
		float dragScrollGrab = 0.f;
		/// Widget a drag of `UiDragDrop` or of a reorderable list started on (`entt::null` for none).
		entt::entity dragDropSource = entt::null;
		/// Whether `dragDropSource` belongs to the HUD asset.
		bool dragDropInHud = false;
		/// Row of the source list picked up, -1 without one.
		int32_t dragDropRow = -1;
		/// Whether the button went down on a source and the mouse has not moved far enough to drag yet.
		bool dragDropPending = false;
		/// Whether a drag is under way: the payload is drawn at the mouse.
		bool dragDropActive = false;
		/// Mouse position where the drag started, in pixels.
		math::vec2 dragDropStart{0.f, 0.f};
		/// Text carried by the drag.
		std::string dragDropPayload;
		/// Colour of the box drawn at the mouse.
		math::vec4 dragDropColor{0.2f, 0.36f, 0.62f, 0.9f};
		/// Widget whose `UiTooltip` is waiting to show or shown (`entt::null` for none).
		entt::entity tooltipWidget = entt::null;
		/// Whether `tooltipWidget` belongs to the HUD asset.
		bool tooltipInHud = false;
		/// Seconds the mouse has stayed over `tooltipWidget`.
		float hoverTime = 0.f;
		/// Widget holding the keyboard and gamepad focus (`entt::null` for none).
		entt::entity focus = entt::null;
		/// Whether `focus` belongs to the HUD asset.
		bool focusInHud = false;
		/// Whether the focus is drawn: set by the keyboard, the gamepad and scripts, cleared when the mouse takes over.
		bool focusVisible = false;
		/// Whether the widget flagged `UiFocus::initial` has been given the focus (done once, on the first update).
		bool focusStarted = false;
		/// Widget the scroll containers were last scrolled to show (`entt::null` for none).
		entt::entity revealedFocus = entt::null;
		/// Direction held for the auto-repeat (0 none, else 1 up, 2 down, 3 left, 4 right).
		uint8_t repeatDirection = 0;
		/// Seconds `repeatDirection` has been held.
		float repeatTime = 0.f;
		/// Whether a `UiWindow` was shown when the UI input of the frame started (a click closing it stays in the UI).
		bool windowShown = false;
		/// The open drop-down list or script menu, which takes the mouse and the navigation while it is open.
		ui::UiPopup popup;
	};

	/**
	 * @brief
	 *  Access the runtime UI mouse state of this scene.
	 * @return The UI input state.
	 */
	[[nodiscard]] auto getUiInputState() -> UiInputState& { return m_uiInputState; }

	/**
	 * @brief
	 *  Access the runtime UI mouse state of this scene.
	 * @return The UI input state.
	 */
	[[nodiscard]] auto getUiInputState() const -> const UiInputState& { return m_uiInputState; }

	/**
	 * @brief
	 *  Document the scene was loaded from, which `SceneSerializer` writes it back to.
	 * @return `DocumentKind::Hud` for the scene of an `.owlhud`, `DocumentKind::Scene` otherwise.
	 */
	[[nodiscard]] auto getDocumentKind() const -> DocumentKind { return m_documentKind; }

	/**
	 * @brief
	 *  Set the document the scene is saved to (set by `SceneSerializer` when it loads one).
	 * @param[in] iKind The document.
	 */
	void setDocumentKind(const DocumentKind iKind) { m_documentKind = iKind; }

	/**
	 * @brief
	 *  Name of the prefab the scene holds (`DocumentKind::Prefab`), written as the root key of its file.
	 * @return The name.
	 */
	[[nodiscard]] auto getPrefabName() const -> const std::string& { return m_prefabName; }

	/**
	 * @brief
	 *  Version of the prefab the scene holds (`DocumentKind::Prefab`).
	 * @return The version.
	 */
	[[nodiscard]] auto getPrefabVersion() const -> uint32_t { return m_prefabVersion; }

	/**
	 * @brief
	 *  Set the name and version of the prefab the scene holds (read from its file, written back with it).
	 * @param[in] iName The name.
	 * @param[in] iVersion The version.
	 */
	void setPrefabInfo(std::string iName, const uint32_t iVersion) {
		m_prefabName = std::move(iName);
		m_prefabVersion = iVersion;
	}

	/**
	 * @brief
	 *  HUD asset the scene asks for: its `Hud:` key.
	 * @return The asset path (relative to the asset folders); an empty path means no HUD, nothing means the project's
	 *  default HUD.
	 */
	[[nodiscard]] auto getHudPath() const -> const std::optional<std::string>& { return m_hudPath; }

	/**
	 * @brief
	 *  Choose the HUD asset of the scene.
	 * @param[in] iPath The asset path, an empty path for no HUD, nothing for the project's default HUD.
	 */
	void setHudPath(std::optional<std::string> iPath) { m_hudPath = std::move(iPath); }

	/**
	 * @brief
	 *  HUD theme the scene (or HUD) asks for: its `HudTheme:` key.
	 * @return The asset path; an empty path means no theme, nothing means the project's default theme.
	 */
	[[nodiscard]] auto getHudThemePath() const -> const std::optional<std::string>& { return m_hudThemePath; }

	/**
	 * @brief
	 *  Choose the HUD theme of the scene's widgets.
	 * @param[in] iPath The asset path, an empty path for no theme, nothing for the project's default theme.
	 */
	void setHudThemePath(std::optional<std::string> iPath) { m_hudThemePath = std::move(iPath); }

	/**
	 * @brief
	 *  Loading screen of the transitions this scene starts (`scene.transition_to` naming none): its `LoadingScreen:` key.
	 * @return The asset path of a scene (`.owl`) or a HUD (`.owlhud`), empty for the plain cover of the transition.
	 */
	[[nodiscard]] auto getLoadingScreen() const -> const std::string& { return m_loadingScreen; }

	/**
	 * @brief
	 *  Choose the loading screen of the transitions this scene starts.
	 * @param[in] iPath The asset path of a scene or a HUD, empty for the plain cover.
	 */
	void setLoadingScreen(const std::string& iPath) { m_loadingScreen = iPath; }

	/**
	 * @brief
	 *  Choose whether the runtime frame of the scene updates and draws the screen transition of its engine context
	 *  (true by default); a loading screen, drawn inside the transition, does not.
	 * @param[in] iDraws False to leave the transition alone.
	 */
	void setDrawsTransition(const bool iDraws) { m_drawsTransition = iDraws; }

	/**
	 * @brief
	 *  Whether the runtime frame updates and draws the screen transition.
	 * @return True by default.
	 */
	[[nodiscard]] auto isDrawingTransition() const -> bool { return m_drawsTransition; }

	/**
	 * @brief
	 *  Path of the HUD theme of the scene's widgets: its own `HudTheme:` key, else the project's `DefaultHudTheme`.
	 * @return The asset path, empty when the scene follows no theme.
	 */
	[[nodiscard]] auto getEffectiveHudThemePath() const -> const std::string&;

	/**
	 * @brief
	 *  The HUD theme of the scene's widgets, read once by the engine context's `HudThemeLibrary`.
	 * @return The theme, or null without theme, engine context, or a readable file.
	 */
	[[nodiscard]] auto getHudTheme() const -> shared<const HudTheme>;

	/**
	 * @brief
	 *  Seconds of simulated time since Play started: the sum of the frame durations the runtime update has run.
	 * @return The time, 0 outside Play.
	 */
	[[nodiscard]] auto getRuntimeSeconds() const -> double { return m_runtimeSeconds; }

	/**
	 * @brief
	 *  The script the scene owns (its `SceneScript:` key): it runs before the entity scripts, with the hooks of an
	 *  entity script and no entity (no `entity_id`).
	 * @return The script; an empty `scriptPath` means the scene has none.
	 */
	[[nodiscard]] auto getSceneScript() -> component::LuaScript& { return m_sceneScript; }

	/**
	 * @brief
	 *  The script the scene owns, read only.
	 * @return The script; an empty `scriptPath` means the scene has none.
	 */
	[[nodiscard]] auto getSceneScript() const -> const component::LuaScript& { return m_sceneScript; }

	/**
	 * @brief
	 *  The script of the HUD the scene draws, run in Play as a second scene script: the scene script of the
	 *  `.owlhud`, where the callbacks of its widgets are defined. Runtime only.
	 * @return The script; empty when the HUD has none or the scene is not playing.
	 */
	[[nodiscard]] auto getHudScript() const -> const component::LuaScript& { return m_hudScript; }

	/**
	 * @brief
	 *  The entry scripts of the mounted `Script` extension packs, run in Play after the scene script in load order,
	 *  with the hooks of a scene script and the game events (`on_scene_load`, `on_entity_spawn`,
	 *  `on_entity_destroy`). Runtime only.
	 * @return The scripts; empty when no pack has one or the scene is not playing.
	 */
	[[nodiscard]] auto getModScripts() const -> const std::vector<component::LuaScript>& { return m_modScripts; }

	/**
	 * @brief
	 *  Call a game event on every mod script that defines it.
	 * @param[in] iEvent Name of the hook (`on_entity_spawn`...).
	 * @param[in] iEntity Entity given to the hook, as its script handle; none when 0.
	 */
	void notifyModScripts(const std::string& iEvent, core::UUID iEntity = core::UUID{0}) const;

	/**
	 * @brief
	 *  The messages between the scripts of the scene (`events.on`, `events.emit`): C++ may send and listen too.
	 * @return The bus, shared with the Lua states of the scripts.
	 */
	[[nodiscard]] auto getEvents() const -> const shared<script::EventBus>& { return m_events; }

	/**
	 * @brief
	 *  The components kept as text because no registered component has their key: those of an extension pack that is
	 *  not mounted, written back unchanged (`component::UnknownComponents`).
	 * @return One entry per kept component, entity by entity.
	 */
	[[nodiscard]] auto getUnknownComponents() const -> std::vector<UnknownComponentUse>;

	/**
	 * @brief
	 *  The script time of each mounted extension pack in the last frame of Play: its entry script and every script
	 *  of the scene served by the pack. Runtime only.
	 * @return One entry per pack with a script that ran, in the order the packs were first timed.
	 */
	[[nodiscard]] auto getPackScriptTimes() const -> const std::vector<PackScriptTime>& { return m_packTimes; }

	/**
	 * @brief
	 *  The script time of a pack in the last frame of Play.
	 * @param[in] iPackId Id of the pack.
	 * @return The time in milliseconds, 0 for a pack without script.
	 */
	[[nodiscard]] auto getPackScriptTime(std::string_view iPackId) const -> double;

	/**
	 * @brief
	 *  The sink the scripts of a pack add their time to, created on first use.
	 * @param[in] iPackId Id of the pack.
	 * @return The sink.
	 */
	[[nodiscard]] auto getPackTimeSink(const std::string& iPackId) -> shared<script::ScriptTime>;

	/**
	 * @brief
	 *  The sink the calls into the scripts of a file add their time to, by callback name, created on first use.
	 * @param[in] iScriptPath Path of the script file.
	 * @return The sink, shared by the instances of the file.
	 */
	[[nodiscard]] auto getScriptCallbackSink(const std::string& iScriptPath) -> shared<script::ScriptCallbackSink>;

	/**
	 * @brief
	 *  The CPU time of each callback of each script file that ran in the last frame of Play, when the runtime
	 *  timings are on; empty otherwise.
	 * @return One entry per callback with time, in the order the sinks were created.
	 */
	[[nodiscard]] auto getLastScriptCallbackTimes() const -> const std::vector<ScriptCallbackTime>& {
		return m_callbackTimes;
	}

	/**
	 * @brief
	 *  Path of the HUD asset the scene draws: its own `Hud:` key, else the project's `DefaultHud`.
	 * @return The asset path, empty when the scene has no HUD.
	 */
	[[nodiscard]] auto getEffectiveHudPath() const -> const std::string&;

	/**
	 * @brief
	 *  The HUD scene drawn over this scene and receiving its UI input, loaded on first use by the engine context's
	 *  `HudLibrary` and shared with every other scene asking for the same file.
	 * @return The HUD scene, or nullptr when the scene has no HUD, no engine context, or the file cannot be loaded.
	 */
	[[nodiscard]] auto getHud() const -> shared<Scene>;

	/**
	 * @brief
	 *  Access the HUD layout of this scene, computed by the HUD pass and reused by `UiInputSystem`.
	 * @return The HUD layout.
	 */
	[[nodiscard]] auto getHudLayout() -> ui::HudLayout& { return m_hudLayout; }

	/**
	 * @brief
	 *  Access the HUD layout of this scene, computed by the HUD pass and reused by `UiInputSystem`.
	 * @return The HUD layout.
	 */
	[[nodiscard]] auto getHudLayout() const -> const ui::HudLayout& { return m_hudLayout; }

	/**
	 * @brief
	 *  Give the `Light2D` entities and the shadow-casting sprites of the layer being drawn to `Renderer2D`, which the
	 *  2D, tilemap and isometric renderers read; without an enabled light the 2D lighting is turned off.
	 * @param[in] iEditorMode True if the scene is being drawn for the editor view.
	 * @param[in] iLayer How the layer being drawn takes its lighting: a billboard layer places the lights on the
	 *  ground plane (x, z), without shadow; a layer of a 3D scene (billboards or depth tested) takes the light of the
	 *  3D scene as its ambient and undoes the exposure compensation of the camera.
	 */
	void applyLighting2D(bool iEditorMode, const Layer2DLighting& iLayer = {});

	/**
	 * @brief
	 *  The 2D lighting gathered by the last `applyLighting2D`.
	 * @return The lights, occluders and ambient given to `Renderer2D`.
	 */
	[[nodiscard]] auto getLighting2D() const -> const renderer::Lighting2D&;

	/**
	 * @brief
	 *  Whether the render stack has a world `Renderer2D` layer that is depth tested or turns its sprites to the camera:
	 *  the editor then draws the layers in their stack order, like Play, instead of one 2D composite under the 3D ones.
	 * @return True when such a layer exists.
	 */
	[[nodiscard]] auto hasDepthTested2DLayer() const -> bool;

private:
	/**
	 * @brief
	 *  Bring the game data up to the version the scene script declared: on a game read from an older save, run its
	 *  migrations (`save.register_migration`) in order; on a new game, just take the version.
	 */
	void runDataMigrations();

	/**
	 * @brief
	 *  The renderer of the engine context, for the render paths (which return early without a context).
	 * @return The renderer.
	 */
	[[nodiscard]] auto rendering() const -> renderer::Renderer&;

	/**
	 * @brief
	 *  Cut every parent cycle by moving one entity of each cycle to the root.
	 * @param[in] iByUuid Index of the scene entities by UUID (parents already known to exist).
	 */
	void breakHierarchyCycles(const std::unordered_map<core::UUID, entt::entity>& iByUuid);

	/**
	 * @brief
	 *  Action map to evaluate: the one of the engine context, the built-in one without a context.
	 * @return The action map.
	 */
	[[nodiscard]] auto getActionMap() const -> shared<const input::ActionMap>;

	/// The ECS store: the entities and their components.
	entt::registry m_registry;
	/// Game state key-value store (progression data).
	GameState m_gameState;
	/// Outcome of the ended Play session (`endPlay`).
	std::optional<PlayOutcome> m_playOutcome;
	/// Scene-level enable/override of the project renderer stack (empty → all active with defaults).
	renderer::EnabledRenderersConfig m_enabledRenderers;
	/// Interpolation and solver settings of the scene's physics world.
	PhysicsSettings m_physicsSettings;
	/// Floating origin settings of the scene.
	FloatingOriginSettings m_floatingOriginSettings;
	/// Mix of the scene, given to the mixer when it starts.
	sound::MixSettings m_mixSettings;
	/// Orbits kept without a body, by id.
	std::map<uint64_t, RailsOrbit> m_railsOrbits;
	/// Clock of the orbits on rails, in seconds.
	double m_railsTime = 0.0;
	/// Resources, alarms and watched events of the orbits on rails, by id of their record.
	std::map<uint64_t, RailsLedger> m_railsLedgers;
	/// Next event of every ledger, null until it is asked for.
	uniq<RailsSchedule> mp_railsSchedule;
	/// Active reference frame: the entity of a `Frame` component, 0 for the universe.
	core::UUID m_activeFrame{0};
	/// World partition settings (`WorldPartition:` in the scene file).
	WorldPartitionSettings m_worldPartitionSettings;
	/// Streaming runtime of the world partition.
	shared<WorldStreamer> mp_worldStreamer;
	/// World position of the scene origin.
	math::vec3d m_worldOrigin{0.0, 0.0, 0.0};
	/// Fixed-tick accumulator of the runtime (systems' `tick`, physics steps).
	SimulationClock m_simulationClock;
	/// Visibility of the environment sky, driven by the altitude over a planet.
	float m_skyBlend = 1.f;
	/// Authored rate of the subspaces.
	std::map<uint32_t, double> m_subspaceRates;
	/// Clocks of the subspaces other than the base one.
	std::map<uint32_t, SimulationClock> m_subspaceClocks;
	/// Rails factors of the subspaces other than the base one, above 1.
	std::map<uint32_t, double> m_subspaceRails;
	/// Time simulated by each subspace since Play started, in seconds.
	std::map<uint32_t, double> m_subspaceTimes;
	/// Seed of the random streams.
	uint64_t m_randomSeed = 0;
	/// Random streams of the simulation, by name, ordered so that the world hash reads them in a fixed order.
	std::map<std::string, math::RandomStream, std::less<>> m_randomStreams;
	/// Context given to the systems' `tick` functions, reused from frame to frame.
	SystemContext m_tickContext;
	/// Input sampled once per runtime frame (read outside the ticks).
	input::InputFrame m_frameInput;
	/// Input built once per simulation tick (read inside the ticks).
	input::InputFrame m_tickInput;
	/// Latch turning the frame samples into tick samples.
	input::InputSampler m_inputSampler;
	/// Actions evaluated on the frame input.
	input::ActionFrame m_frameActions;
	/// Actions evaluated on the tick input.
	input::ActionFrame m_tickActions;
	/// Whether the simulation ticks are running (selects the tick input).
	bool m_inTick = false;
	/// Whether the window cursor is captured in this runtime frame.
	bool m_cursorCaptured = false;
	/// Whether the next or running Play session is recorded.
	bool m_recordArmed = false;
	/// The session being recorded.
	std::optional<Replay> m_recording;
	/// HUD mouse of the coming frame, kept for the recording.
	std::optional<ReplayPointer> m_framePointer;
	/// Tick count of the next recorded checkpoint.
	uint64_t m_nextCheckpointTick = 0;
	/// The session being replayed.
	shared<const Replay> mp_playback;
	/// Progress of the replay.
	ReplayProgress m_replayProgress;
	/// Next checkpoint of the replay to compare.
	std::size_t m_nextCheckpoint = 0;
	/// Recorded duration of the replayed frame, given to the systems in place of the caller's.
	core::Timestep m_replayTimeStep;
	/// Physics world of the scene while it is simulated (owned here, managed by `physics::PhysicCommand`).
	shared<physics::PhysicsWorld> m_physicsWorld;
	/// Pathfinding graphs and requests, created by `getNavigation`.
	mutable uniq<nav::NavWorld> m_navigation;
	/// Runtime UI mouse state (hover, previous press).
	UiInputState m_uiInputState;
	/// Layout of the HUD widgets drawn by the last HUD pass.
	ui::HudLayout m_hudLayout;
	/// Document the scene is saved to.
	DocumentKind m_documentKind = DocumentKind::Scene;
	/// Name of the prefab the scene holds.
	std::string m_prefabName = "untitled";
	/// Version of the prefab the scene holds.
	uint32_t m_prefabVersion = 1;
	/// HUD asset asked by the scene (nothing: the project's default HUD, empty: none).
	std::optional<std::string> m_hudPath;
	/// HUD theme asked by the scene (nothing: the project's default theme, empty: none).
	std::optional<std::string> m_hudThemePath;
	/// Loading screen of the transitions the scene starts, empty for the plain cover.
	std::string m_loadingScreen;
	/// The runtime frame updates and draws the screen transition.
	bool m_drawsTransition = true;
	/// Seconds of simulated time since Play started.
	double m_runtimeSeconds = 0.0;
	/// Seconds the material graphs read: the scene time in Play, the real time in the editor.
	double m_materialSeconds = 0.0;
	/// Speed of the scene clock (`setTimeScale`).
	float m_timeScale = 1.f;
	/// Whether the scene clock is paused.
	bool m_paused = false;
	/// Real duration of the last runtime frame, in seconds.
	float m_realFrameSeconds = 0.f;
	/// Frame time step scaled by the time scale, reused every frame.
	core::Timestep m_scaledTimeStep;
	/// Frame time step given to the simulation clock: the scaled one, or capped at the rails time scale in a time warp.
	core::Timestep m_clockTimeStep;
	/// Duration of a tick in a time warp, the tick duration times `m_railsFactor`, reused every frame.
	core::Timestep m_warpedTickStep;
	/// Warped over solver duration of the ticks of the last runtime frame.
	double m_railsFactor = 1.0;
	/// Roots of the subtrees spawned at runtime, started by `flushPendingSpawns()`.
	std::vector<core::UUID> m_pendingSpawns;
	/// Messages between the scripts of the scene (`events.*`), shared with their Lua states.
	shared<script::EventBus> m_events = mkShared<script::EventBus>();
	/// Time sinks of the scripts of each extension pack, with the time of the last frame (runtime only).
	std::vector<PackScriptTime> m_packTimes;
	/// A script file and the sink of the calls into it, by callback name.
	struct CallbackSource {
		/// Path of the script file.
		std::string path;
		/// Time of its callbacks, enabled while the runtime timings are on.
		shared<script::ScriptCallbackSink> sink;
	};
	/// Callback time sinks of the script files (runtime only).
	std::vector<CallbackSource> m_callbackSinks;
	/// Callback times of the last frame, filled while the runtime timings are on.
	std::vector<ScriptCallbackTime> m_callbackTimes;
	/// Whether the callback sinks are enabled, as set by `setCallbackTimed`.
	bool m_callbackTimed = false;
	/**
	 * @brief
	 *  Enable or disable the callback sinks of every script file, the files created later included.
	 * @param[in] iTimed True to time the callbacks.
	 */
	void setCallbackTimed(bool iTimed);
	/**
	 * @brief
	 *  Call a function without argument in every script of the scene: its own, the HUD's, the mods', the entities'.
	 * @param[in] iEvent Name of the function; a script without it is skipped.
	 */
	void notifyAllScripts(const std::string& iEvent);
	/**
	 * @brief
	 *  Start the input frames from the held state, without edge.
	 * @param[in] iHeld The state of the devices.
	 */
	void resetInput(const input::InputState& iHeld);
	/// Script the scene owns (runs before the entity scripts).
	component::LuaScript m_sceneScript;
	/// The script of the HUD, copied from the `.owlhud` and run in Play.
	component::LuaScript m_hudScript;
	/// Entry scripts of the mounted `Script` extension packs, in load order (runtime only).
	std::vector<component::LuaScript> m_modScripts;
	/// Systems run every runtime frame, phase by phase.
	SystemSchedule m_systems;
	/// Engine state used by the scene (not owned).
	app::EngineContext* mp_engineContext = nullptr;
	/// Network session of the runtime, none when the scene plays alone.
	shared<NetworkHook> m_networkHook;
	/// The suspended scenes this one holds.
	shared<KeptScenes> mp_keptScenes;
	/// The level the scene was read from.
	std::string m_levelName;
	/// Files changed on disk while the scene was suspended.
	std::vector<std::filesystem::path> m_changedFiles;
	/// Group of the sounds put aside in the mixer while suspended, 0 for none.
	uint32_t m_heldSounds = 0;
	/// Whether the scene is suspended.
	bool m_suspended = false;
	/// Whether the scene is cut from the sound.
	bool m_silent = false;
	/// Scheduler the render preparation runs on (not owned).
	core::task::Scheduler* mp_taskScheduler = nullptr;
	/// Entity count from which the render preparation runs on the scheduler.
	size_t m_parallelMinEntities = 4096;
	/// Cached primary-player entity handle. `entt::null` means "not resolved yet".
	mutable entt::entity m_primaryPlayerCache = entt::null;
	/**
	 * @brief
	 *  UUID → entt::entity index, kept warm across the scene's lifetime.
	 *  Populated by `createEntityWithUUID`, cleared by `destroyEntity` /
	 *  `destroyEntityWithChildren`. `findEntityByUUID` consults this map
	 *  first (O(1)) and falls back to a registry scan + repair on miss,
	 *  so even paths that bypass the canonical create remain correct.
	 */
	mutable std::unordered_map<core::UUID, entt::entity> m_uuidIndex;
	/// UUIDs queued by `destroyEntityDeferred()`, drained by `flushPendingDestructions()`.
	std::vector<core::UUID> m_pendingDestructions;
	/**
	 * @brief
	 *  Tilemap / RaycastDoor / RaycastPushWall asset cache dirty bit. True on
	 *  fresh scene + after any component-add or explicit invalidation; cleared
	 *  at the end of `resolveAllTilemapAssets()` so the function returns
	 *  instantly on subsequent frames once everything is loaded.
	 */
	bool m_tilemapAssetsDirty = true;
	/**
	 * @brief
	 *  True during the read-only tail of `onUpdateRuntime` (armed once scripts,
	 *  physics, entity links and trigger callbacks have run) and during
	 *  `onUpdateEditor`, right before `prepareWorldTransforms()` — gates the effective visibility computed by that
	 *  call and `m_layerContentCache*`
	 *  so they only serve callers that can guarantee Visibility / RendererTag
	 *  flags don't mutate mid-pass.
	 */
	mutable bool m_inUpdatePass = false;
	/// True while the phases of `onUpdateRuntime` are timed.
	bool m_runtimeTimingsEnabled = false;
	/// Phase timings of the last `onUpdateRuntime`.
	RuntimeTimings m_lastRuntimeTimings;
	/**
	 * @brief
	 *  Cached world matrix of one entity, indexed by entity index in `m_worldNodes`.
	 *
	 * The cache needs no write hook: an entry stays valid while the local transform it was composed from, its parent
	 * and the parent's `stamp` are unchanged, which a walk up the chain checks with a few compares per level. A
	 * recomposed entry takes a new `stamp`, so its descendants see the change and recompose in turn.
	 */
	struct WorldNode {
		/// Entity owning the entry (its version tells a recycled index apart).
		entt::entity handle = entt::null;
		/// Parent entity the world matrix was composed with (`entt::null` for a root).
		entt::entity parent = entt::null;
		/// UUID of `parent`, checked against the `Hierarchy` before trusting `parent`.
		core::UUID parentId{0};
		/// Unique number of the current `world` value (0 = never composed): entity index in the high half, count in the low half.
		uint64_t stamp = 0;
		/// Parent's `stamp` when `world` was composed.
		uint64_t parentStamp = 0;
		/// `stamp` that `worldTransform` was decomposed from (0 = none).
		uint64_t decomposedStamp = 0;
		/// World pass in which the entry was last checked (trusted without re-check during that pass).
		uint32_t checkedPass = 0;
		/// World pass of the `prepareWorldTransforms()` call that gave the entry `slot`.
		uint32_t slotPass = 0;
		/// Slot in `m_worldMatrices` given by the last `prepareWorldTransforms()` call.
		uint32_t slot = 0;
		/// World pass of the `prepareWorldTransforms()` call that computed `visible`.
		uint32_t visibilityPass = 0;
		/// Effective visibility (entity and all its ancestors) in game (0) and editor (1) mode.
		std::array<bool, 2> visible{true, true};
		/// Local transform `world` was composed from.
		math::Transform local;
		/// World matrix.
		math::mat4 world;
		/// Decomposition of `world`, built on demand for the CPU consumers of `getWorldTransform`.
		math::Transform worldTransform;
	};
	/// World axes (scaled, one per column) and place of an entity, composed in double.
	struct PreciseWorld {
		/// World directions of the entity's X, Y and Z axes, scaled.
		std::array<math::vec3d, 3> columns;
		/// World position.
		math::vec3d place;
	};
	/**
	 * @brief
	 *  The world pose of an entity from its root's pose in double and its float transform below the root.
	 * @param[in] iEntity The entity.
	 * @return Its world axes and place.
	 */
	[[nodiscard]] auto composeWorldInDouble(const Entity& iEntity) const -> PreciseWorld;
	/// World matrix cache, indexed by `entt::to_entity(handle)`; survives frames.
	mutable std::vector<WorldNode> m_worldNodes;
	/// Walk stacks of the parallel world preparation, one per chunk of the hierarchy pool; survive frames.
	mutable std::vector<std::vector<entt::entity>> m_worldWalkStacks;
	/// True when a `WorldNode` was composed since the spatial indexes last looked.
	mutable bool m_worldMoved = true;
	/// Current world pass; bumped by every `prepareWorldTransforms()` call.
	mutable uint32_t m_worldPass = 1;
	/// Bumped by every change of a visibility or of the hierarchy.
	mutable uint64_t m_visibilityGeneration = 0;
	/// `m_visibilityGeneration` when the last `prepareWorldTransforms()` computed the effective visibilities.
	mutable uint64_t m_preparedVisibilityGeneration = ~uint64_t{0};
	/// True while `prepareWorldTransforms()` runs: entries checked in the current pass are trusted and get a slot.
	mutable bool m_preparingWorlds = false;
	/**
	 * @brief
	 *  True only during the read-only tail of a tick (sound + render): the world nodes checked by the last
	 *  `prepareWorldTransforms()` are trusted without walking their chain again. Scripts and physics can mutate
	 *  transforms freely while this is false, every read re-checks the chain.
	 */
	mutable bool m_worldTransformCacheActive = false;
	/// World matrices of the last `prepareWorldTransforms()` call, indexed by world slot (parents before children).
	mutable std::vector<math::mat4> m_worldMatrices;
	/// True while a parallel `prepareWorldTransforms()` resolves the nodes: slots are given afterwards, in order.
	mutable bool m_deferWorldSlots = false;
	/// Node index of the entity owning each slot of the last parallel `prepareWorldTransforms()` call.
	mutable std::vector<uint32_t> m_worldSlotOwners;
	/// Roots counted by the last `prepareWorldTransforms()` call (0 before the first).
	mutable size_t m_worldRootCount = 0;
	/// True when `m_worldSlotOwners` holds the slots the serial body would give to the current entities.
	mutable bool m_worldSlotsValid = false;
	/// Sizes and ends of the `Transform` and `Hierarchy` pools when the slots were given.
	mutable std::array<size_t, 8> m_worldPoolSignature{};
	/// True when an entity was added or removed, or a node got another entity or parent, since the slots were given.
	mutable bool m_worldLayoutDirty = true;
	/**
	 * @brief
	 *  What a spatial index entry was filed from, indexed by `entt::to_entity(handle)`.
	 */
	struct SpatialEntry {
		/// Entity filed (its version tells a recycled index apart), `entt::null` when free.
		entt::entity handle = entt::null;
		/// `WorldNode::stamp` of the world matrix the box was computed from.
		uint64_t stamp = 0;
		/// Mesh resource the box was computed from (null for a sprite).
		const void* source = nullptr;
		/// Update pass that last saw the entity.
		uint32_t pass = 0;
	};
	/// Spatial index of the `MeshRenderer` entities.
	data::geometry::LooseOctree m_meshIndex;
	/// Spatial index of the sprite entities (`SpriteRenderer`, `AnimatedSpriteRenderer`).
	data::geometry::LooseOctree m_spriteIndex;
	/// Sources of `m_meshIndex`.
	std::vector<SpatialEntry> m_meshEntries;
	/// Sources of `m_spriteIndex`.
	std::vector<SpatialEntry> m_spriteEntries;
	/// Current pass of `updateSpatialIndex()`.
	uint32_t m_spatialPass = 0;
	/**
	 * @brief
	 *  Box of an entity to refile in a spatial index, computed after the entities are walked.
	 */
	struct SpatialJob {
		/// Index to file the box in.
		data::geometry::LooseOctree* tree = nullptr;
		/// Entity index (`entt::to_entity`), also the index of its world node.
		uint32_t index = 0;
		/// Box of the entity in its own space.
		math::box3f localBox;
		/// World box it was filed with, when it was filed.
		std::optional<math::box3f> previous;
		/// Whether only its world matrix changed (the same entity and mesh).
		bool moved = false;
	};
	/// Boxes to refile in the current `updateSpatialIndex()` (scratch, kept for its capacity).
	std::vector<SpatialJob> m_spatialJobs;
	/// World boxes of `m_spatialJobs`, same order (scratch, kept for its capacity).
	std::vector<math::box3f> m_spatialBoxes;
	/// Whether a spatial update records what moved for the kept shadow maps (set while they are kept).
	bool m_trackMeshChanges = false;
	/// Mesh entities moved, added or removed by the last spatial update (shadow caches).
	std::vector<renderer::ShadowMove> m_meshChanges;
	/// World matrices the mesh entities were last filed with, by entity index, while the changes are recorded.
	std::vector<math::mat4> m_meshWorlds;
	/// Spatial pass that last filed each mesh entity, by entity index (0 before the first recorded one).
	std::vector<uint32_t> m_meshFiledPass;
	/// World origin of the last spatial update.
	math::vec3d m_spatialOrigin{0.0, 0.0, 0.0};
	/// World origin of the spatial update before it, the one `ShadowMove::before` is relative to.
	math::vec3d m_spatialOriginBefore{0.0, 0.0, 0.0};
	/// The last spatial update changed more meshes than `m_meshChanges` keeps: every kept shadow is stale.
	bool m_meshChangesOverflow = false;
	/**
	 * @brief
	 *  Entities of a spatial index found in a frustum, kept while neither the index nor the view-projection changes.
	 */
	struct VisibleSet {
		/// Entities found.
		std::vector<uint32_t> ids;
		/// One byte per entity index, set for the entities in `ids`.
		std::vector<uint8_t> marks;
		/// True when the whole index is in view: no mark is set, every entity is visible.
		bool all = false;
		/// True once a query filled the set.
		bool valid = false;
		/// Generation of the index the set was found in.
		uint64_t generation = 0;
		/// View-projection the set was found with.
		math::mat4 viewProjection = math::identity<float, 4>();
	};
	/// Visible entities of `m_meshIndex`.
	VisibleSet m_meshVisible;
	/// Visible entities of `m_spriteIndex`.
	VisibleSet m_spriteVisible;
	/// True when a sprite or mesh component was added, removed, replaced or got another mesh since the last update.
	bool m_spatialDirty = true;
	/// Counters of the spatial culling of the last frame.
	CullingStatistics m_cullingStats;
	/**
	 * @brief
	 *  Hook run when a component is added to an entity.
	 *
	 * The engine components have their own specialisation (declared after the class); a component registered by
	 * a game (`ComponentRegistry`) needs none and gets this empty one.
	 * @tparam T The component type.
	 * @param[in] iEntity The entity.
	 * @param[in,out] ioComponent The new component.
	 */
	template<typename T>
	void onComponentAdded([[maybe_unused]] const Entity& iEntity, [[maybe_unused]] T& ioComponent) {}

	/**
	 * @brief
	 *  Bring the spatial indexes up to date: the world box of every mesh and sprite entity, refiled only when its world
	 *  matrix or its mesh changed; the entities gone are removed.
	 */
	void updateSpatialIndex();

	/**
	 * @brief
	 *  Record a mesh that changed: the shadow maps covering its old or its new place may be drawn again.
	 * @param[in] iMove The places of the mesh.
	 */
	void trackMeshChange(const renderer::ShadowMove& iMove);

	/**
	 * @brief
	 *  Record the change of a mesh filed in the spatial index, and the world matrix it is filed with.
	 * @param[in] iJob The filing.
	 * @param[in] iBox The world box it is filed with.
	 */
	void trackFiledMesh(const SpatialJob& iJob, const math::box3f& iBox);

	/**
	 * @brief
	 *  Remove from a spatial index the entities the current update did not see.
	 * @param[in,out] ioEntries The sources of the index.
	 * @param[in,out] ioIndex The index.
	 */
	void sweepSpatialEntries(std::vector<SpatialEntry>& ioEntries, data::geometry::LooseOctree& ioIndex);

	/**
	 * @brief
	 *  Mark the entities of an index whose box touches the frustum of a view-projection.
	 * @param[in] iIndex The spatial index.
	 * @param[in] iViewProjection The view-projection of the pass.
	 * @param[in,out] ioSet The visible set of that index, reused when neither the index nor the view-projection changed.
	 * @return The number of entities marked; `isMarkedVisible` reads them.
	 */
	static auto markVisible(const data::geometry::LooseOctree& iIndex, const math::mat4& iViewProjection,
							VisibleSet& ioSet) -> uint32_t;

	/**
	 * @brief
	 *  Check whether a visible set holds an entity.
	 * @param[in] iSet The set.
	 * @param[in] iEntity The entity.
	 * @return True when marked.
	 */
	[[nodiscard]] static auto isMarkedVisible(const VisibleSet& iSet, entt::entity iEntity) -> bool;

	/**
	 * @brief
	 *  Registry listener: a component the spatial indexes follow was added, removed or replaced.
	 * @param[in,out] ioRegistry The registry of the scene.
	 * @param[in] iEntity The entity.
	 */
	void onSpatialComponentChanged(entt::registry& ioRegistry, entt::entity iEntity);

	/**
	 * @brief
	 *  Registry hook: a `Visibility` or a `Hierarchy` came, changed or went.
	 * @param[in,out] ioRegistry The registry.
	 * @param[in] iEntity The entity.
	 */
	void onVisibilityChanged(entt::registry& ioRegistry, entt::entity iEntity) const;

	/**
	 * @brief
	 *  Registry listener: an entity gained or lost its `Transform` or `Hierarchy`, so the world slots must be given again.
	 * @param[in,out] ioRegistry The registry of the scene.
	 * @param[in] iEntity The entity.
	 */
	void onWorldLayoutChanged(entt::registry& ioRegistry, entt::entity iEntity);

	/**
	 * @brief
	 *  Stream procedural voxel chunks in and out around a camera position.
	 *
	 * For each `VoxelWorld` with `proceduralTerrain`, generates missing chunks
	 * within the streaming radius (budgeted per frame) from its `TerrainGenerator`
	 * and removes chunks that fell outside it. No-op for authored voxel worlds.
	 * @param[in] iCameraWorldPos The camera position in world space.
	 */
	void updateVoxelStreaming(const math::vec3& iCameraWorldPos);

	/**
	 * @brief
	 *  Resolve every tilemap component's `.owltilemap` asset and its associated `.owltileset`.
	 *
	 * Two-phase pass over every `Tilemap` component in the scene:
	 *   1. If the component has a non-empty `tilemapPath` and a null `asset`, load the
	 *      `.owltilemap` from disk into a fresh `TilemapAsset`.
	 *   2. If the resolved asset has a non-empty `tilesetPath` and a null `tileset`, load the
	 *      `.owltileset` from disk.
	 *
	 * Idempotent. Called eagerly from `onStartRuntime` so that physics initialisation can read
	 * the tileset's collidable flags, and lazily by the renderer for the editor preview path.
	 *
	 * Gated by `m_tilemapAssetsDirty`: the function early-returns when the flag is clean (the
	 * common case once a scene has been resolved once), avoiding three empty view iterations
	 * per render frame. The flag is set by `onComponentAdded<Tilemap | RaycastDoor |
	 * RaycastPushWall>` and by `invalidateTilemapAssets()` (for explicit inspector mutations
	 * like "edit tilemap path").
	 */
	void resolveAllTilemapAssets();

	/**
	 * @brief
	 *  Give the scene its own copy of every tilemap asset another scene still holds (a `copy()` shares them), so
	 *  runtime edits never reach the edit scene.
	 */
	void detachSharedTilemapAssets();

	/**
	 * @brief
	 *  Public invalidator: mark the tilemap / tileset asset cache as needing a re-resolve on
	 *  the next `resolveAllTilemapAssets()` call. Use this from editor code when a tilemap
	 *  or tileset path is mutated outside the component-add path (e.g. inspector text-edit).
	 */
	void invalidateTilemapAssets() { m_tilemapAssetsDirty = true; }

	/**
	 * @brief
	 *  Render one runtime frame through the primary camera: voxel streaming, renderer stack, screen transition.
	 * @param[in] iTimeStep The frame duration (advances the screen transition).
	 */
	void renderRuntimeFrame(const core::Timestep& iTimeStep);

	/**
	 * @brief
	 *  Run the fixed ticks of a frame: for each one, the `tick` functions of `Scripts` to `PostPhysics`.
	 * @param[in] iFrame The frame context (`tickCount` ticks to run).
	 */
	void runSimulationTicks(const SystemContext& iFrame);

	/**
	 * @brief
	 *  Give the clocks of the subspaces in use the time of the frame, at their rates.
	 * @param[in] iFrameStep The scene's duration of the frame.
	 */
	void advanceSubspaces(const core::Timestep& iFrameStep);

	/**
	 * @brief
	 *  Run the fixed ticks the subspace clocks counted this frame.
	 * @param[in] iFrame The frame context.
	 * @param[in] iFreshInput Whether the input sampled this frame was not used by a base tick.
	 */
	void runSubspaceTicks(const SystemContext& iFrame, bool iFreshInput);

	/**
	 * @brief
	 *  Start the replay or the recording with the runtime: seed and clock settings of a replay, its held input.
	 * @return The input held at the start.
	 */
	[[nodiscard]] auto startReplay() -> input::InputState;

	/**
	 * @brief
	 *  Start recording with the current seed and clock settings.
	 * @param[in] iStart The input held at the start.
	 */
	void armRecording(const input::InputState& iStart);

	/**
	 * @brief
	 *  Keep the world hash at the end of `onStartRuntime()`, or compare it to the replayed one.
	 */
	void checkReplayStart();

	/**
	 * @brief
	 *  Input of a runtime frame: the recorded one in a replay (its time step then in `m_replayTimeStep`), else the
	 *  devices (recorded with the caller's time step when recording).
	 * @param[in] iTimeStep The time step of the caller.
	 * @param[out] oInput The device state of the frame.
	 * @return True if the frame is replayed.
	 */
	[[nodiscard]] auto beginReplayFrame(const core::Timestep& iTimeStep, input::InputState& oInput) -> bool;

	/**
	 * @brief
	 *  Close a runtime frame of the replay or the recording: checkpoint hash, progress.
	 */
	void endReplayFrame();

	/**
	 * @brief
	 *  Set the frame time step of the scene clock (`m_scaledTimeStep`): the real one times the effective time scale; and
	 *  in a time warp the capped one of the simulation clock and the rails factor.
	 * @param[in] iTimeStep The real frame time step.
	 */
	void updateScaledTimeStep(const core::Timestep& iTimeStep);

	/**
	 * @brief
	 *  Start one entity of a spawned subtree: its script, its animation, its timer trigger.
	 * @param[in] iEntity The entity.
	 */
	void startSpawnedEntity(const Entity& iEntity);

	/**
	 * @brief
	 *  Bring the cached world matrix of an entity and of its ancestors up to date.
	 *
	 * Walks up to the root (or to an entry already checked in the current pass), then back down, recomposing only
	 * the entries whose local transform, parent or parent's world changed. No depth limit, no recursion.
	 * @param[in] iEntity The entity (must carry `Transform` and `Hierarchy`).
	 * @param[in] iForbiddenAncestor UUID that must not appear among the ancestors (`0` for none).
	 * @return The entity's node, or nullptr when the chain loops or contains `iForbiddenAncestor`.
	 */
	[[nodiscard]] auto resolveWorldNode(entt::entity iEntity, core::UUID iForbiddenAncestor) const -> WorldNode*;

	/**
	 * @brief
	 *  Check one world node against its local transform and its parent, recompose it when either changed, and mark it
	 *  checked in the current pass (with its inherited visibility while preparing).
	 * @param[in,out] ioNode The node of `iHandle`.
	 * @param[in] iHandle The entity.
	 * @param[in] iParent The parent entity, `entt::null` for a root or a missing parent.
	 * @param[in] iParentNode The parent's node, already checked in this pass (nullptr without parent).
	 * @param[in] iLocal The local transform of the entity.
	 * @param[in] iParentId The `Hierarchy` parent UUID of the entity.
	 * @param[in] iVisibilities The `Visibility` storage (nullptr when not preparing).
	 */
	void refreshWorldNode(WorldNode& ioNode, entt::entity iHandle, entt::entity iParent, const WorldNode* iParentNode,
						  const math::Transform& iLocal, core::UUID iParentId,
						  const entt::storage_for_t<const component::Visibility>* iVisibilities) const;

	/**
	 * @brief
	 *  Serial body of `prepareWorldTransforms()`: every entity is checked after its ancestors and gets its slot.
	 */
	void prepareWorldsSerial() const;

	/**
	 * @brief
	 *  Parallel body of `prepareWorldTransforms()`: the subtrees of the roots are checked on the scheduler, the
	 *  entities its walk missed are resolved serially, then the slots are given in the order the serial body gives them.
	 * @param[in,out] ioScheduler The scheduler running the subtrees.
	 */
	void prepareWorldsParallel(core::task::Scheduler& ioScheduler) const;

	/// The component storages the parallel preparation reads, fetched once per chunk.
	struct WorldStorages;

	/**
	 * @brief
	 *  Check a root and every descendant reachable through `childrenIds` whose `parentId` agrees.
	 * @param[in] iStorages The component storages.
	 * @param[in] iRoot The root entity.
	 * @param[in,out] ioStack Scratch stack of the calling thread.
	 * @return The number of nodes checked, the root included.
	 */
	auto refreshWorldSubtree(const WorldStorages& iStorages, entt::entity iRoot,
							 std::vector<entt::entity>& ioStack) const -> size_t;

	/**
	 * @brief
	 *  Give the entities checked in the current pass their slot, ancestors first, in view order.
	 */
	void assignWorldSlots() const;

	/**
	 * @brief
	 *  Parent entity of an entity, through the world cache when it still matches the hierarchy.
	 * @param[in] iEntity The entity.
	 * @param[in] iParentId The parent UUID read from the entity's `Hierarchy` (non-zero).
	 * @return The parent entity carrying `Transform` and `Hierarchy`, or `entt::null` when it does not exist.
	 */
	[[nodiscard]] auto parentOf(entt::entity iEntity, core::UUID iParentId) const -> entt::entity;

	/**
	 * @brief
	 *  Compose an entity's world matrix by walking its whole parent chain, with no depth limit.
	 *
	 * A chain longer than the number of entities can only be a loop: it is reported and rejected.
	 * @param[in] iEntity The entity.
	 * @param[in] iForbiddenAncestor UUID that must not appear in the chain (`0` for none); `setParent` uses it to
	 *  reject a reparent that would create a cycle in the same walk that composes the new parent's world.
	 * @return The world matrix, or `std::nullopt` when the chain loops or contains `iForbiddenAncestor`.
	 */
	[[nodiscard]] auto composeWorldMatrix(const Entity& iEntity, core::UUID iForbiddenAncestor) const
			-> std::optional<math::mat4>;

	/// The viewport's size.
	math::vec2ui m_viewportSize = {0, 0};
	/// Light added to every lit surface in Edit mode.
	math::vec3 m_editorAmbient{0.f, 0.f, 0.f};
	/// Whether the HUD is drawn in Edit mode.
	bool m_editorHudVisible = true;
	/// Whether a script hides the system cursor over the game.
	bool m_cursorHidden = false;
	/// Colour vision filter previewed by Owl Nest, inactive by default.
	renderer::ColorVisionFilter m_colorVisionPreview;
	/// Subtitles on screen.
	Subtitles m_subtitles;
	/// Raised to capture every probe again.
	uint32_t m_probeGeneration = 0;

	/// Shared sink collecting worker-generated voxel chunks for `updateVoxelStreaming` to install on the main thread.
	shared<VoxelStreamState> m_voxelStream;

	/// Transient on-screen message text (drawn while `m_toastTimer` is positive).
	std::string m_toastMessage;
	/// Remaining display time for `m_toastMessage` in seconds.
	float m_toastTimer = 0.f;
	/// True while a `VoxelPlayer` targets a block this frame (drives the wireframe highlight).
	bool m_hasVoxelHighlight = false;
	/// World-grid coordinates of the highlighted block (valid when `m_hasVoxelHighlight`).
	math::vec3i m_voxelHighlightBlock{0, 0, 0};
	/// Outward normal of the ray-impacted face of the highlighted block (the only face outlined).
	math::vec3i m_voxelHighlightNormal{0, 0, 0};
	/// Entity outlined over the 3D scene.
	std::optional<Outline> m_outline;
	/// The outlines of `setOutlines`, drawn after `m_outline`.
	std::vector<Outline> m_outlines;
	/// World box of the interaction aimed at this frame, outlined over the scene.
	std::optional<math::box3f> m_interactionHighlight;
	/// True while a captured `VoxelPlayer` is active (draws the centre-screen aiming crosshair).
	bool m_showCrosshair = false;

	/// Frame orchestration of the scene: render passes and their state from frame to frame.
	uniq<render::SceneRenderer> mp_sceneRenderer;
	friend class Entity;
	friend class render::SceneRenderer;
	friend class ScriptableEntity;
	friend class physics::PhysicCommand;
	friend class SaveManager;
	friend struct RegistryAccess;
};

/// @cond
template<>
OWL_API void Scene::onComponentAdded<component::ID>(const Entity& iEntity, component::ID& ioComponent);

template<>
OWL_API void Scene::onComponentAdded<component::Tag>(const Entity& iEntity, component::Tag& ioComponent);

template<>
OWL_API void Scene::onComponentAdded<component::Transform>(const Entity& iEntity, component::Transform& ioComponent);

template<>
OWL_API void Scene::onComponentAdded<component::Camera>(const Entity& iEntity, component::Camera& ioComponent);

template<>
OWL_API void Scene::onComponentAdded<component::SpriteRenderer>(const Entity& iEntity,
																component::SpriteRenderer& ioComponent);

template<>
OWL_API void Scene::onComponentAdded<component::AnimatedSpriteRenderer>(const Entity& iEntity,
																		component::AnimatedSpriteRenderer& ioComponent);

template<>
OWL_API void Scene::onComponentAdded<component::CircleRenderer>(const Entity& iEntity,
																component::CircleRenderer& ioComponent);

template<>
OWL_API void Scene::onComponentAdded<component::MeshRenderer>(const Entity& iEntity,
															  component::MeshRenderer& ioComponent);

template<>
OWL_API void Scene::onComponentAdded<component::Light>(const Entity& iEntity, component::Light& ioComponent);

template<>
OWL_API void Scene::onComponentAdded<component::ReflectionProbe>(const Entity& iEntity,
																 component::ReflectionProbe& ioComponent);

template<>
OWL_API void Scene::onComponentAdded<component::Light2D>(const Entity& iEntity, component::Light2D& ioComponent);

template<>
OWL_API void Scene::onComponentAdded<component::Animator>(const Entity& iEntity, component::Animator& ioComponent);

template<>
OWL_API void Scene::onComponentAdded<component::MeshSockets>(const Entity& iEntity,
															 component::MeshSockets& ioComponent);

template<>
OWL_API void Scene::onComponentAdded<component::SocketAttachment>(const Entity& iEntity,
																  component::SocketAttachment& ioComponent);

template<>
OWL_API void Scene::onComponentAdded<component::LightFlicker>(const Entity& iEntity,
															  component::LightFlicker& ioComponent);

template<>
OWL_API void Scene::onComponentAdded<component::ParticleEmitter>(const Entity& iEntity,
																 component::ParticleEmitter& ioComponent);

template<>
OWL_API void Scene::onComponentAdded<component::Trail>(const Entity& iEntity, component::Trail& ioComponent);

template<>
OWL_API void Scene::onComponentAdded<component::Decal>(const Entity& iEntity, component::Decal& ioComponent);

template<>
OWL_API void Scene::onComponentAdded<component::Star>(const Entity& iEntity, component::Star& ioComponent);

template<>
OWL_API void Scene::onComponentAdded<component::Volume>(const Entity& iEntity, component::Volume& ioComponent);

template<>
OWL_API void Scene::onComponentAdded<component::Polyline>(const Entity& iEntity, component::Polyline& ioComponent);

template<>
OWL_API void Scene::onComponentAdded<component::Planet>(const Entity& iEntity, component::Planet& ioComponent);

template<>
OWL_API void Scene::onComponentAdded<component::StreamingSource>(const Entity& iEntity,
																 component::StreamingSource& ioComponent);

template<>
OWL_API void Scene::onComponentAdded<component::Oscillator>(const Entity& iEntity, component::Oscillator& ioComponent);

template<>
OWL_API void Scene::onComponentAdded<component::Patrol>(const Entity& iEntity, component::Patrol& ioComponent);

template<>
OWL_API void Scene::onComponentAdded<component::Spline>(const Entity& iEntity, component::Spline& ioComponent);

template<>
OWL_API void Scene::onComponentAdded<component::SplineFollower>(const Entity& iEntity,
																component::SplineFollower& ioComponent);

template<>
OWL_API void Scene::onComponentAdded<component::SequencePlayer>(const Entity& iEntity,
																component::SequencePlayer& ioComponent);

template<>
OWL_API void Scene::onComponentAdded<component::WalkArea>(const Entity& iEntity, component::WalkArea& ioComponent);

template<>
OWL_API void Scene::onComponentAdded<component::WalkAgent>(const Entity& iEntity, component::WalkAgent& ioComponent);

template<>
OWL_API void Scene::onComponentAdded<component::WalkBehind>(const Entity& iEntity, component::WalkBehind& ioComponent);

template<>
OWL_API void Scene::onComponentAdded<component::NavMeshVolume>(const Entity& iEntity,
															   component::NavMeshVolume& ioComponent);

template<>
OWL_API void Scene::onComponentAdded<component::NavAgent>(const Entity& iEntity, component::NavAgent& ioComponent);

template<>
OWL_API void Scene::onComponentAdded<component::NavObstacle>(const Entity& iEntity,
															 component::NavObstacle& ioComponent);

template<>
OWL_API void Scene::onComponentAdded<component::NavLink>(const Entity& iEntity, component::NavLink& ioComponent);

template<>
OWL_API void Scene::onComponentAdded<component::BehaviourTreeAgent>(const Entity& iEntity,
																	component::BehaviourTreeAgent& ioComponent);

template<>
OWL_API void Scene::onComponentAdded<component::SteeringAgent>(const Entity& iEntity,
															   component::SteeringAgent& ioComponent);

template<>
OWL_API void Scene::onComponentAdded<component::Drift>(const Entity& iEntity, component::Drift& ioComponent);

template<>
OWL_API void Scene::onComponentAdded<component::GravitySource>(const Entity& iEntity,
															   component::GravitySource& ioComponent);

template<>
OWL_API void Scene::onComponentAdded<component::Orbit>(const Entity& iEntity, component::Orbit& ioComponent);
template<>
OWL_API void Scene::onComponentAdded<component::Atmosphere>(const Entity& iEntity, component::Atmosphere& ioComponent);
template<>
OWL_API void Scene::onComponentAdded<component::Spin>(const Entity& iEntity, component::Spin& ioComponent);
template<>
OWL_API void Scene::onComponentAdded<component::SimulationLod>(const Entity& iEntity,
															   component::SimulationLod& ioComponent);

template<>
OWL_API void Scene::onComponentAdded<component::WorldPosition>(const Entity& iEntity,
															   component::WorldPosition& ioComponent);

template<>
OWL_API void Scene::onComponentAdded<component::FollowTarget>(const Entity& iEntity,
															  component::FollowTarget& ioComponent);

template<>
OWL_API void Scene::onComponentAdded<component::RenderTarget>(const Entity& iEntity,
															  component::RenderTarget& ioComponent);

template<>
OWL_API void Scene::onComponentAdded<component::ProceduralSky>(const Entity& iEntity,
															   component::ProceduralSky& ioComponent);

template<>
OWL_API void Scene::onComponentAdded<component::DayNightCycle>(const Entity& iEntity,
															   component::DayNightCycle& ioComponent);

template<>
OWL_API void Scene::onComponentAdded<component::FirstPersonController>(const Entity& iEntity,
																	   component::FirstPersonController& ioComponent);

template<>
OWL_API void Scene::onComponentAdded<component::Environment>(const Entity& iEntity,
															 component::Environment& ioComponent);

template<>
OWL_API void Scene::onComponentAdded<component::NativeScript>(const Entity& iEntity,
															  component::NativeScript& ioComponent);

template<>
OWL_API void Scene::onComponentAdded<component::Text>(const Entity& iEntity, component::Text& ioComponent);

template<>
OWL_API void Scene::onComponentAdded<component::PhysicBody>(const Entity& iEntity, component::PhysicBody& ioComponent);

template<>
OWL_API void Scene::onComponentAdded<component::PhysicJoint>(const Entity& iEntity,
															 component::PhysicJoint& ioComponent);

template<>
OWL_API void Scene::onComponentAdded<component::Player>(const Entity& iEntity, component::Player& ioComponent);

template<>
OWL_API void Scene::onComponentAdded<component::Trigger>(const Entity& iEntity, component::Trigger& ioComponent);

template<>
OWL_API void Scene::onComponentAdded<component::EntityLink>(const Entity& iEntity, component::EntityLink& ioComponent);

template<>
OWL_API void Scene::onComponentAdded<component::BackgroundTexture>(const Entity& iEntity,
																   component::BackgroundTexture& ioComponent);

template<>
OWL_API void Scene::onComponentAdded<component::Visibility>(const Entity& iEntity, component::Visibility& ioComponent);

template<>
OWL_API void Scene::onComponentAdded<component::Hierarchy>(const Entity& iEntity, component::Hierarchy& ioComponent);

template<>
OWL_API void Scene::onComponentAdded<component::SoundSource>(const Entity& iEntity,
															 component::SoundSource& ioComponent);

template<>
OWL_API void Scene::onComponentAdded<component::SoundListener>(const Entity& iEntity,
															   component::SoundListener& ioComponent);

template<>
OWL_API void Scene::onComponentAdded<component::ReverbZone>(const Entity& iEntity, component::ReverbZone& ioComponent);

template<>
OWL_API void Scene::onComponentAdded<component::AdaptiveMusic>(const Entity& iEntity,
															   component::AdaptiveMusic& ioComponent);

template<>
OWL_API void Scene::onComponentAdded<component::LuaScript>(const Entity& iEntity, component::LuaScript& ioComponent);

template<>
OWL_API void Scene::onComponentAdded<component::Canvas>(const Entity& iEntity, component::Canvas& ioComponent);

template<>
OWL_API void Scene::onComponentAdded<component::UiRect>(const Entity& iEntity, component::UiRect& ioComponent);

template<>
OWL_API void Scene::onComponentAdded<component::UiText>(const Entity& iEntity, component::UiText& ioComponent);

template<>
OWL_API void Scene::onComponentAdded<component::UiImage>(const Entity& iEntity, component::UiImage& ioComponent);

template<>
OWL_API void Scene::onComponentAdded<component::UiPanel>(const Entity& iEntity, component::UiPanel& ioComponent);

template<>
OWL_API void Scene::onComponentAdded<component::UiButton>(const Entity& iEntity, component::UiButton& ioComponent);

template<>
OWL_API void Scene::onComponentAdded<component::UiSlider>(const Entity& iEntity, component::UiSlider& ioComponent);

template<>
OWL_API void Scene::onComponentAdded<component::UiCheckbox>(const Entity& iEntity, component::UiCheckbox& ioComponent);

template<>
OWL_API void Scene::onComponentAdded<component::UiDropdown>(const Entity& iEntity, component::UiDropdown& ioComponent);

template<>
OWL_API void Scene::onComponentAdded<component::UiProgressBar>(const Entity& iEntity,
															   component::UiProgressBar& ioComponent);

template<>
OWL_API void Scene::onComponentAdded<component::UiLayout>(const Entity& iEntity, component::UiLayout& ioComponent);

template<>
OWL_API void Scene::onComponentAdded<component::UiWindow>(const Entity& iEntity, component::UiWindow& ioComponent);

template<>
OWL_API void Scene::onComponentAdded<component::UiTooltip>(const Entity& iEntity, component::UiTooltip& ioComponent);

template<>
OWL_API void Scene::onComponentAdded<component::UiToolCursor>(const Entity& iEntity,
															  component::UiToolCursor& ioComponent);

template<>
OWL_API void Scene::onComponentAdded<component::HudMarker>(const Entity& iEntity, component::HudMarker& ioComponent);

template<>
OWL_API void Scene::onComponentAdded<component::UiFocus>(const Entity& iEntity, component::UiFocus& ioComponent);

template<>
OWL_API void Scene::onComponentAdded<component::UiScrollView>(const Entity& iEntity,
															  component::UiScrollView& ioComponent);

template<>
OWL_API void Scene::onComponentAdded<component::UiList>(const Entity& iEntity, component::UiList& ioComponent);

template<>
OWL_API void Scene::onComponentAdded<component::UiTable>(const Entity& iEntity, component::UiTable& ioComponent);

template<>
OWL_API void Scene::onComponentAdded<component::UiTree>(const Entity& iEntity, component::UiTree& ioComponent);

template<>
OWL_API void Scene::onComponentAdded<component::UiDragDrop>(const Entity& iEntity, component::UiDragDrop& ioComponent);

template<>
OWL_API void Scene::onComponentAdded<component::UiPlot>(const Entity& iEntity, component::UiPlot& ioComponent);

template<>
OWL_API void Scene::onComponentAdded<component::UiLine>(const Entity& iEntity, component::UiLine& ioComponent);

template<>
OWL_API void Scene::onComponentAdded<component::PrefabLink>(const Entity& iEntity, component::PrefabLink& ioComponent);

template<>
OWL_API void Scene::onComponentAdded<component::RendererTag>(const Entity& iEntity,
															 component::RendererTag& ioComponent);

template<>
OWL_API void Scene::onComponentAdded<component::Tilemap>(const Entity& iEntity, component::Tilemap& ioComponent);

/**
 * @brief
 *  Specialisation of `onComponentAdded` for `IsometricObject`: schedules the sheet resolution.
 * @param[in] iEntity The entity the component was added to.
 * @param[in,out] ioComponent The component.
 */
template<>
OWL_API void Scene::onComponentAdded<component::IsometricObject>(const Entity& iEntity,
																 component::IsometricObject& ioComponent);

template<>
OWL_API void Scene::onComponentAdded<component::RaycastDoor>(const Entity& iEntity,
															 component::RaycastDoor& ioComponent);

template<>
OWL_API void Scene::onComponentAdded<component::RaycastPushWall>(const Entity& iEntity,
																 component::RaycastPushWall& ioComponent);

template<>
OWL_API void Scene::onComponentAdded<component::VoxelWorld>(const Entity& iEntity, component::VoxelWorld& ioComponent);

template<>
OWL_API void Scene::onComponentAdded<component::FlyCamera>(const Entity& iEntity, component::FlyCamera& ioComponent);

template<>
OWL_API void Scene::onComponentAdded<component::VoxelPlayer>(const Entity& iEntity,
															 component::VoxelPlayer& ioComponent);

template<>
OWL_API void Scene::onComponentAdded<component::ShipController>(const Entity& iEntity,
																component::ShipController& ioComponent);

template<>
OWL_API void Scene::onComponentAdded<component::Replicated>(const Entity& iEntity, component::Replicated& ioComponent);

template<>
OWL_API void Scene::onComponentAdded<component::Persistent>(const Entity& iEntity, component::Persistent& ioComponent);

template<>
OWL_API void Scene::onComponentAdded<component::WheeledVehicle>(const Entity& iEntity,
																component::WheeledVehicle& ioComponent);

template<>
OWL_API void Scene::onComponentAdded<component::CharacterController>(const Entity& iEntity,
																	 component::CharacterController& ioComponent);

template<>
OWL_API void Scene::onComponentAdded<component::Fluid>(const Entity& iEntity, component::Fluid& ioComponent);

template<>
OWL_API void Scene::onComponentAdded<component::PlanetRiver>(const Entity& iEntity,
															 component::PlanetRiver& ioComponent);

template<>
OWL_API void Scene::onComponentAdded<component::DebrisField>(const Entity& iEntity,
															 component::DebrisField& ioComponent);

template<>
OWL_API void Scene::onComponentAdded<component::Frame>(const Entity& iEntity, component::Frame& ioComponent);

template<>
OWL_API void Scene::onComponentAdded<component::PhysicsRegion>(const Entity& iEntity,
															   component::PhysicsRegion& ioComponent);

template<>
OWL_API void Scene::onComponentAdded<component::Subspace>(const Entity& iEntity, component::Subspace& ioComponent);

template<>
OWL_API void Scene::onComponentAdded<component::AssemblyDrawing>(const Entity& iEntity,
																 component::AssemblyDrawing& ioComponent);

template<>
OWL_API void Scene::onComponentAdded<component::AeroSurface>(const Entity& iEntity,
															 component::AeroSurface& ioComponent);

template<>
OWL_API void Scene::onComponentAdded<component::ThermalPart>(const Entity& iEntity,
															 component::ThermalPart& ioComponent);

template<>
OWL_API void Scene::onComponentAdded<component::PartLook>(const Entity& iEntity, component::PartLook& ioComponent);

template<>
OWL_API void Scene::onComponentAdded<component::PlasmaGlow>(const Entity& iEntity, component::PlasmaGlow& ioComponent);
/// @endcond

}// namespace owl::scene
