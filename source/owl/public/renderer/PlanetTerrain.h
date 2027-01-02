/**
 * @file PlanetTerrain.h
 * @author Silmaen
 * @date 30/10/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */
#pragma once

#include "PlanetShape.h"
#include "Renderer3D.h"
#include "TextureDecoder.h"
#include "core/Core.h"
#include "core/Macros.h"
#include "math/Frustum.h"
#include "math/PerlinNoise.h"
#include "math/vectors.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <mutex>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

namespace owl::core::task {
class Scheduler;
}// namespace owl::core::task

/**
 * @brief
 *  Planetary terrain: a cube-sphere quadtree whose leaves are meshed chunks, heights from a height map.
 */
namespace owl::renderer {
class Renderer;


/// Number of faces of the cube the sphere is made from.
constexpr uint8_t g_planetFaces = 6;
/// Deepest level a planet quadtree accepts.
constexpr uint32_t g_planetMaxLevel = 20;
/// Most quads along a chunk side.
constexpr uint32_t g_planetMaxChunkResolution = 64;
/// Most octaves of the detail noise of a planet.
constexpr uint32_t g_planetMaxDetailOctaves = 8;
/// Most ground layers of a layered planet.
constexpr size_t g_planetMaxLayers = 8;
/// Widest altitude a layer band reaches, either way: a seabed puts the ground far below the sea level.
constexpr float g_planetLayerAltitudeLimit = 10.f;
/// Largest tiling scale of a layer texture, in metres.
constexpr float g_planetMaxLayerTiling = 16384.f;
/// Length, in metres, over which the layer textures repeat a whole number of times.
constexpr float g_planetTexturePeriod = 16384.f;

/// Most shells (clouds, rings) of a planet.
constexpr size_t g_planetMaxShells = 4;

/**
 * @brief
 *  How the overlay of a planet lays over its ground.
 */
enum struct PlanetOverlayBlend : uint8_t {
	Mix,///< Over the colour of the ground by its opacity times the alpha of the texture: a resource map, a scan.
	Multiply,///< Multiplying the colour of the ground by its opacity: shadows, stains, a darkened coverage.
	Emit,///< Emitted at `overlayEmission` nits times the colour and alpha of the texture, day and night: lava, a beacon.
	EmitNight,///< Emitted as `Emit` on the night side only, faded in over the dusk as the night lights: lit colonies.
};

/**
 * @brief
 *  What a planet shell is.
 */
enum struct PlanetShellKind : uint8_t {
	Clouds,///< A sphere a little above the sea surface, the texture wrapped equirectangularly (longitude across).
	Ring///< A flat annulus in the equatorial plane, the texture running from the inner to the outer edge.
};

/**
 * @brief
 *  A layer of a planet drawn over its terrain and under its atmosphere haze: clouds or a ring.
 *
 * Lit by the sun (the night side of the clouds is dark), blended with the opacity, turned about the axis of the
 * planet by `rotation` plus `spin` times the time (and the wind of the `Atmosphere`). Clouds may be volumetric: a
 * ray marched layer of medium with a base, a thickness, a coverage and a type, the cheap textured sphere standing in
 * beyond `volumetricRange`.
 */
struct OWL_API PlanetShell {
	/// Clouds or ring.
	PlanetShellKind kind = PlanetShellKind::Clouds;
	/// Serialized texture reference (`nam:` or `pat:`), the density of clouds or the colour of a ring; empty is plain.
	std::string texture;
	/// Colour multiplying the texture (sRGB as authored).
	math::vec3 color{1.f, 1.f, 1.f};
	/// Opacity of the shell, from 0 to 1.
	float opacity = 0.8f;
	/// Angle of the shell about the planet axis at time 0, in degrees.
	float rotation = 0.f;
	/// Turn about the planet axis, in degrees per second.
	float spin = 0.f;
	/// Clouds: height above the sea surface, in metres (the base of the layer when volumetric).
	float height = 20.f;
	/// Clouds: ray marched as a layer of medium within `volumetricRange`; the texture is then the weather map.
	bool volumetric = false;
	/// Volumetric clouds: thickness of the layer above `height`, in metres.
	float thickness = 2'500.f;
	/// Volumetric clouds: share of the layer the noise fills, from 0 to 1 (doubled where the weather map is white).
	float coverage = 0.5f;
	/// Volumetric clouds: type, from 0 (flat stratus) to 1 (towering cumulus).
	float cloudType = 0.5f;
	/// Volumetric clouds: extinction at full density, per metre.
	float extinction = 0.01f;
	/// Volumetric clouds: size of the features of the noise, in metres.
	float noiseScale = 4'000.f;
	/// Volumetric clouds: eye height over the layer top beyond which the textured sphere draws, in metres.
	float volumetricRange = 150'000.f;
	/// Ring: inner radius, in planet radii.
	float innerRadius = 1.3f;
	/// Ring: outer radius, in planet radii.
	float outerRadius = 2.2f;
	/// Ring: casts its shadow on the planet, by its opacity, between its radii (the first ring that casts).
	bool castShadow = false;
	/// Ring: lies in the shadow of the planet where the planet hides the sun from it.
	bool receivePlanetShadow = false;
	/// Ring: thickness of the ring, in metres, deepening its opacity as the view grazes it; 0 for a flat sheet.
	float ringThickness = 0.f;

	OWL_DIAG_PUSH
	OWL_DIAG_DISABLE_CLANG("-Wfloat-equal")
	/**
	 * @brief
	 *  Field-wise comparison.
	 * @param[in] iOther The shell to compare with.
	 * @return True when all fields are equal.
	 */
	auto operator==(const PlanetShell& iOther) const -> bool = default;
	OWL_DIAG_POP
};

/// Most scatter rules of a planet.
constexpr size_t g_planetMaxScatterRules = 16;

/**
 * @brief
 *  A rule placing copies of a mesh on the ground of a planet around the camera (rocks, trees, buildings).
 *
 * The objects are placed in fixed cells of the quadtree (`renderer/PlanetScatter.h`), from the seed, so they stay where
 * they are whatever the level of detail drawn; they are drawn by the mesh layer through its instancing.
 */
struct OWL_API PlanetScatterRule {
	/// Mesh asset path (written as a `gid:` reference, as the mesh of a `MeshRenderer`); empty places nothing.
	std::string mesh;
	/// Objects per square metre of ground, before the limits.
	float density = 0.002f;
	/// Lowest land altitude (0 at the sea, 1 at the highest ground, negative below the sea level of a body without a sea).
	float minAltitude = 0.f;
	/// Highest land altitude.
	float maxAltitude = 1.f;
	/// Steepest ground (1 minus the cosine of the angle with the planet up).
	float maxSlope = 0.2f;
	/// Names of the ground layers the objects stand on (the dominant layer of the point); empty for any layer.
	std::vector<std::string> layers;
	/// Distance from the camera, in metres, within which the objects are placed and drawn.
	float distance = 300.f;
	/// Smallest scale of an object.
	float minScale = 0.8f;
	/// Largest scale of an object.
	float maxScale = 1.2f;
	/// Seed of the placement.
	uint64_t seed = 0;
	/// Whether the objects collide: static convex hulls of the mesh in the collision patches of the planet.
	bool collide = false;
	/// Smallest scale of an object that collides, when `collide` is on (0 for all).
	float collideScale = 0.f;
	/// Whether the objects cast shadows.
	bool castShadows = true;
	/// Distance from the camera, in metres, within which they cast shadows (0 for `distance`).
	float shadowDistance = 0.f;
	/**
	 * @brief
	 *  Distance from the camera, in metres, past which an object is drawn as an impostor: one card showing a picture of
	 *  the mesh, casting no shadow. 0 for never; a mesh that blends never does.
	 */
	float impostorDistance = 0.f;
	/// Colour the ground takes past the last objects, as they look from afar (sRGB as authored).
	math::vec3 groundColor{0.16f, 0.22f, 0.1f};
	/// Perceptual roughness of the ground there.
	float groundRoughness = 0.9f;
	/**
	 * @brief
	 *  How much the ground takes that look where the rule places objects, from 0 (unchanged) to 1 (whole), fading in as
	 *  the objects shrink at `distance` and kept up to orbit.
	 */
	float groundCover = 0.f;

	/**
	 * @brief
	 *  Copy of this rule with every field brought into its accepted range.
	 * @return The clamped rule.
	 */
	[[nodiscard]] auto clamped() const -> PlanetScatterRule;

	OWL_DIAG_PUSH
	OWL_DIAG_DISABLE_CLANG("-Wfloat-equal")
	/**
	 * @brief
	 *  Field-wise comparison.
	 * @param[in] iOther The rule to compare with.
	 * @return True when all fields are equal.
	 */
	auto operator==(const PlanetScatterRule& iOther) const -> bool = default;
	OWL_DIAG_POP
};

/**
 * @brief
 *  One ground layer of a layered planet: its look (a colour, optional tiling albedo and normal textures) and the rules
 *  saying where it lies (altitude, slope, latitude, facing and regional noise bands).
 *
 * The colour tints the texture and is what the layer looks like from afar, where the texture fades out. Each band
 * gives a presence from 0 to 1: 1 from its minimum to its maximum, fading to 0 over its blend below the minimum and
 * above the maximum (a step with no blend). The presence of a layer is the product of its
 * five bands; the layers stack in order, each one covering those before it by its presence, the first one taking what
 * the others leave (its rules are not read).
 */
struct OWL_API PlanetLayer {
	/// Name of the layer, what the scatter rules target.
	std::string name;
	/// Colour of the layer (sRGB as authored).
	math::vec3 color{1.f, 1.f, 1.f};
	/// Albedo texture, a serialized texture reference (`nam:` or `pat:`); empty for the plain colour.
	std::string texture;
	/// Length of the ground, in metres, one repeat of the texture covers.
	float tiling = 8.f;
	/// Perceptual roughness of the layer, blended with the layer weights like the colour.
	float roughness = 0.5f;
	/**
	 * @brief
	 *  Normal map, a serialized texture reference (`nam:` or `pat:`, OpenGL convention: green up); empty for the
	 *  normal of the ground. Sampled triplanar like the albedo, blended with the layer weights, faded with the texture.
	 */
	std::string normal;
	/**
	 * @brief
	 *  Altitude (0 at the sea, 1 at the highest ground, negative on a seabed) where the altitude band starts, within
	 *  `±g_planetLayerAltitudeLimit`.
	 */
	float minAltitude = -g_planetLayerAltitudeLimit;
	/// Altitude where the altitude band ends.
	float maxAltitude = g_planetLayerAltitudeLimit;
	/// Altitude range over which the altitude band fades out below its minimum and above its maximum.
	float altitudeBlend = 0.f;
	/// Steepness (1 minus the cosine of the angle between the ground and the planet up) where the slope band starts.
	float minSlope = 0.f;
	/// Steepness where the slope band ends.
	float maxSlope = 2.f;
	/// Steepness range over which the slope band fades out below its minimum and above its maximum.
	float slopeBlend = 0.f;
	/// Latitude (0 on the equator, 1 at the poles) where the latitude band starts.
	float minLatitude = 0.f;
	/// Latitude where the latitude band ends.
	float maxLatitude = 1.f;
	/// Latitude range over which the latitude band fades out below its minimum and above its maximum.
	float latitudeBlend = 0.f;
	/// Value of the regional noise (from 0 to 1) where the noise band starts.
	float minNoise = 0.f;
	/// Value of the regional noise where the noise band ends.
	float maxNoise = 1.f;
	/// Noise range over which the noise band fades out below its minimum and above its maximum.
	float noiseBlend = 0.f;
	/// Axis of the planet frame the facing band measures against (normalised when read): a leading face, a day side.
	math::vec3 facingAxis{0.f, 0.f, 1.f};
	/// Facing (the cosine between the planet up and `facingAxis`, from -1 to 1) where the facing band starts.
	float minFacing = -1.f;
	/// Facing where the facing band ends.
	float maxFacing = 1.f;
	/// Facing range over which the facing band fades out below its minimum and above its maximum.
	float facingBlend = 0.f;
	/// Altitude the altitude band drops by at the poles (times the square of the latitude): a lower snow line there.
	float polarDrop = 0.f;
	/**
	 * @brief
	 *  Altitude the altitude band moves by per unit of the regional bias (the noise from -1 to 1 times the biome
	 *  strength of the planet): a snow line or a shore that wanders over the regions.
	 */
	float noiseShift = 0.f;

	/**
	 * @brief
	 *  Copy of this layer with every field brought into its accepted range.
	 * @return The clamped layer.
	 */
	[[nodiscard]] auto clamped() const -> PlanetLayer;

	/**
	 * @brief
	 *  Field-wise comparison.
	 * @param[in] iOther The layer to compare with.
	 * @return True when all fields are equal.
	 */
	auto operator==(const PlanetLayer& iOther) const -> bool;
};

/// Most liquid profiles of a planet.
constexpr size_t g_planetMaxLiquids = 8;

/**
 * @brief
 *  The ready-made liquid profiles of `PlanetLiquid::preset`.
 */
enum struct PlanetLiquidPreset : uint8_t {
	Water,///< Blue-green, glossy, 1000 kg/m3.
	Lava,///< Dark red crust glowing orange, rough, 3100 kg/m3.
	Methane,///< Pale amber, very glossy, 450 kg/m3.
	Acid,///< Yellow-green with glowing veins, 1800 kg/m3.
	Mercury,///< Liquid metal, a mirror, 13500 kg/m3.
	Oil,///< Black and iridescent, 870 kg/m3.
	Plasma///< Violet and cyan glowing swirls, 1200 kg/m3.
};

/**
 * @brief
 *  How the second matter of a liquid is spread over its surface.
 */
enum struct PlanetLiquidPattern : uint8_t {
	None,///< One matter only.
	Crust,///< Plates of the second matter, the liquid showing in the cracks between them: lava, ice floes.
	Veins,///< Thin threads of the second matter in the liquid.
	Swirl,///< Wide twisted bands of both.
};

/**
 * @brief
 *  A liquid of a planet: its sea, a river, a lava flow. Colours are sRGB as authored.
 *
 * The colour goes from `shallowColor` at the shore to `deepColor` where the liquid is `depth` metres deep. The emission
 * is added whatever the light, so a glowing liquid shows on the night side. Under the surface the view fades into
 * `fogColor` by `fogDensity` per metre. A `pattern` spreads a second matter over the surface, carried by the current,
 * with its own colour, roughness and share of the emission.
 */
struct OWL_API PlanetLiquid {
	/// Name the sea and the rivers refer to it by.
	std::string name = "water";
	/// Colour at the shore.
	math::vec3 shallowColor{0.1f, 0.45f, 0.5f};
	/// Colour of the deep liquid.
	math::vec3 deepColor{0.05f, 0.16f, 0.35f};
	/// Depth, in metres, at which the liquid takes its deep colour.
	float depth = 40.f;
	/// Colour of the light the liquid emits.
	math::vec3 emissionColor{1.f, 0.4f, 0.1f};
	/// Luminance of the emission, in nits; 0 emits nothing.
	float emission = 0.f;
	/// Perceptual roughness of the surface.
	float roughness = 0.06f;
	/// Density, in kilograms per cubic metre: the buoyancy of the `Fluid` of the planet.
	float density = 1000.f;
	/// Speed of the liquid along a river and of the drift of its waves, in metres per second.
	float flowSpeed = 0.5f;
	/// Colour of the view under the surface.
	math::vec3 fogColor{0.05f, 0.25f, 0.3f};
	/// Fog of the view under the surface, per metre.
	float fogDensity = 0.04f;
	/// Share of the light reflected head-on, from 0 to 1: 0.02 for water, 0.8 for a liquid metal.
	float reflectivity = 0.02f;
	/// Depth, in metres, through which the bed stops showing; 0 for an opaque liquid.
	float clarity = 8.f;
	/// Strength of the rainbow sheen of the surface, from 0 to 1: oil, a soap film.
	float iridescence = 0.f;
	/// How the second matter is spread over the surface.
	PlanetLiquidPattern pattern = PlanetLiquidPattern::None;
	/// Colour of the second matter.
	math::vec3 patternColor{0.05f, 0.04f, 0.04f};
	/// Size of a plate, of the space between veins or of a swirl, in metres.
	float patternScale = 12.f;
	/// Share of the surface the second matter takes, from 0 to 1.
	float patternAmount = 0.5f;
	/// Share of the emission the second matter gives, from 0 (a cold crust) to 1, more for glowing veins (at most 10).
	float patternGlow = 0.f;
	/// Perceptual roughness of the second matter.
	float patternRoughness = 0.9f;

	/**
	 * @brief
	 *  A ready-made profile, named after it in lower case.
	 * @param[in] iPreset The preset.
	 * @return The profile.
	 */
	[[nodiscard]] static auto preset(PlanetLiquidPreset iPreset) -> PlanetLiquid;

	/**
	 * @brief
	 *  Copy of this profile with every field brought into its accepted range.
	 * @return The clamped profile.
	 */
	[[nodiscard]] auto clamped() const -> PlanetLiquid;

	OWL_DIAG_PUSH
	OWL_DIAG_DISABLE_CLANG("-Wfloat-equal")
	/**
	 * @brief
	 *  Field-wise comparison.
	 * @param[in] iOther The profile to compare with.
	 * @return True when all fields are equal.
	 */
	auto operator==(const PlanetLiquid& iOther) const -> bool = default;
	OWL_DIAG_POP
};

/// Most points of a river path.
constexpr size_t g_planetMaxRiverPoints = 512;

/**
 * @brief
 *  A river, a lava flow or a canyon carved into the relief of a planet along a path.
 *
 * Within `width / 2` of the path the ground is lowered by `depth`, then rises back over `falloff` metres. A river
 * named after a liquid of the planet is filled with it up to `fill` of its depth; without one it stays dry. A `lake`
 * keeps a level surface instead of following the ground.
 */
struct OWL_API PlanetRiverPath {
	/// The path, unit directions from the centre of the planet, in the planet frame (at most `g_planetMaxRiverPoints`).
	std::vector<math::vec3d> points;
	/// Width of the bed, in metres.
	float width = 8.f;
	/// Depth of the bed below the ground, in metres.
	float depth = 3.f;
	/// Distance, in metres, over which the banks rise from the bed back to the ground.
	float falloff = 6.f;
	/// Share of the depth the liquid fills, from 0 to 1.
	float fill = 0.8f;
	/// Name of the liquid of the bed (a `PlanetLiquid` of the planet); empty or unknown leaves it dry.
	std::string liquid;
	/// A lake: the surface is level, at the lowest ground of the path less the unfilled depth, and the banks hold it.
	bool lake = false;
	/// How far the shore wanders from the path, in metres; 0 keeps the width even.
	float shoreNoise = 0.f;

	OWL_DIAG_PUSH
	OWL_DIAG_DISABLE_CLANG("-Wfloat-equal")
	/**
	 * @brief
	 *  Field-wise comparison.
	 * @param[in] iOther The path to compare with.
	 * @return True when all fields are equal.
	 */
	auto operator==(const PlanetRiverPath& iOther) const -> bool = default;
	OWL_DIAG_POP
};

/// Most landforms of a planet.
constexpr size_t g_planetMaxLandforms = 16;
/// Most stamps of a planet.
constexpr size_t g_planetMaxStamps = 256;

/**
 * @brief
 *  Shape of a landform.
 */
enum struct PlanetLandformKind : uint8_t {
	Cap,///< Every direction within `angle` of the axis, fading out over `width` beyond: a basin, a plateau, a hemisphere.
	Band,///< The directions `angle` from the axis, fading out over `width` on both sides: a ridge, a trench, a belt.
};

/**
 * @brief
 *  What a stamp does to the ground under it.
 */
enum struct PlanetStampKind : uint8_t {
	Flatten,///< Brings the ground to `height` metres over the sea level: a landing pad, a building site.
	Raise,///< Raises the ground by `height` metres: a mound, a berm.
	Dig,///< Lowers the ground by `height` metres: a pit, a trench of a drill.
};

/**
 * @brief
 *  An edit of the ground of a planet at a place, applied after everything else in the order of the stamps.
 */
struct OWL_API PlanetStamp {
	/// What it does.
	PlanetStampKind kind = PlanetStampKind::Flatten;
	/// Direction of its centre from the centre of the planet, in the planet frame (normalised when read).
	math::vec3 direction{0.f, 1.f, 0.f};
	/// Radius over which it acts fully, in metres along the ground.
	float radius = 20.f;
	/// Metres beyond the radius over which it fades out, 0 for a step.
	float falloff = 10.f;
	/// Flatten: height over the sea level in metres; Raise and Dig: metres added or taken.
	float height = 0.f;

	/**
	 * @brief
	 *  Copy with every field in its accepted range.
	 * @return The clamped stamp.
	 */
	[[nodiscard]] auto clamped() const -> PlanetStamp;

	/**
	 * @brief
	 *  How much the stamp acts in a direction.
	 * @param[in] iDirection The unit direction, in the planet frame.
	 * @param[in] iRadius Radius of the planet, in metres.
	 * @return 1 within the radius, down to 0 at the end of the falloff.
	 */
	[[nodiscard]] auto getPresence(const math::vec3d& iDirection, double iRadius) const -> float;

	OWL_DIAG_PUSH
	OWL_DIAG_DISABLE_CLANG("-Wfloat-equal")
	/**
	 * @brief
	 *  Field-wise comparison.
	 * @param[in] iOther The stamp to compare with.
	 * @return True when all fields are equal.
	 */
	auto operator==(const PlanetStamp& iOther) const -> bool = default;
	OWL_DIAG_POP
};

/**
 * @brief
 *  A relief feature at a place of a planet: the height value it adds (negative lowers) over directions measured
 *  against an axis of the planet frame, on top of the height map and under the detail noise.
 */
struct OWL_API PlanetLandform {
	/// Shape of the landform.
	PlanetLandformKind kind = PlanetLandformKind::Cap;
	/// Axis of the planet frame the angles are measured from (normalised when read).
	math::vec3 axis{0.f, 1.f, 0.f};
	/// Cap: angular radius of its whole part; band: angle of its middle from the axis (90 for the equator), degrees.
	float angle = 30.f;
	/// Angle over which the landform fades out, in degrees (0 for a step).
	float width = 10.f;
	/// Height value added at its whole part, negative to lower the ground (the height map spans 0 to 1).
	float height = 0.1f;

	/**
	 * @brief
	 *  Copy of this landform with every field brought into its accepted range.
	 * @return The clamped landform.
	 */
	[[nodiscard]] auto clamped() const -> PlanetLandform;

	/**
	 * @brief
	 *  Presence of the landform in a direction, from 0 to 1.
	 * @param[in] iDirection Unit direction from the centre, in the planet frame.
	 * @return The presence.
	 */
	[[nodiscard]] auto getPresence(const math::vec3d& iDirection) const -> float;

	OWL_DIAG_PUSH
	OWL_DIAG_DISABLE_CLANG("-Wfloat-equal")
	/**
	 * @brief
	 *  Field-wise comparison.
	 * @param[in] iOther The landform to compare with.
	 * @return True when all fields are equal.
	 */
	auto operator==(const PlanetLandform& iOther) const -> bool = default;
	OWL_DIAG_POP
};

/**
 * @brief
 *  Ready-made sets of ground layers for a kind of planet.
 */
enum struct PlanetBiome : uint8_t {
	Temperate,///< Grass, sand along the shores, snow on the heights and the poles, rock on the slopes.
	Desert,///< Sand, red dunes over some regions, pale salt flats by the shores, rock on the slopes.
	Tundra,///< Moss, frozen ground over some regions, ice on the heights and wide polar caps, dark rock on the slopes.
	Volcanic,///< Ash, black basalt on the heights and the slopes, glowing-red scoria in the low regions.
	Airless///< Regolith, bright highland dust, dark mare plains in some regions, grey rock on the slopes.
};

/**
 * @brief
 *  The ground layers of a biome preset.
 * @param[in] iBiome The biome.
 * @return The layers, the first one the base of the ground.
 */
[[nodiscard]] OWL_API auto makePlanetBiomeLayers(PlanetBiome iBiome) -> std::vector<PlanetLayer>;

/**
 * @brief
 *  How a planet looks: its size, its relief, its colours, its atmosphere and when it goes to scaled space.
 *
 * Authored on `scene::component::Planet`; colours are sRGB as authored.
 */
struct OWL_API PlanetSettings {
	/// Radius of the sea surface, in metres; the base shape is scaled by it.
	double radius = 1000.0;
	/// Base shape the relief stands on: a sphere, or the shape of a small body.
	PlanetShape shape{};
	/// Height, in metres, of a height value of 1 above a value of 0.
	float heightScale = 60.f;
	/// Height value of the sea surface: lower terrain is drawn as sea (flattened to it unless `seabed`), see `hasSea`.
	float seaLevel = 0.35f;
	/// Amplitude of the detail noise added to the height map, in height values.
	float detailAmplitude = 0.08f;
	/// Frequency of the detail noise, in cycles around the planet.
	float detailFrequency = 12.f;
	/// Octaves of the detail noise (1 to 8), each `detailLacunarity` times finer and `detailGain` times weaker.
	uint32_t detailOctaves = 4;
	/// Frequency ratio between two octaves of the detail noise (1 to 4).
	float detailLacunarity = 2.f;
	/// Amplitude ratio between two octaves of the detail noise (0 to 1).
	float detailGain = 0.5f;
	/**
	 * @brief
	 *  Mask of the detail noise by the height map, 0 (off) to 1: the detail scales down toward the low ground, so at 1
	 *  the plains (height value 0) stay smooth and the peaks (1) get the whole amplitude.
	 */
	float detailMask = 0.f;
	/**
	 * @brief
	 *  Height of the micro relief, in metres; 0 is off. Drawn only, on the chunks whose quads are finer than its
	 *  wavelength (so near the eye): the collision, the scatter and the map keep the ground without it.
	 */
	float microAmplitude = 0.f;
	/// Wavelength of the micro relief, in metres.
	float microWavelength = 4.f;
	/// Deepest level of the quadtree (each level halves the chunk size).
	uint32_t maxLevel = 8;
	/// A chunk splits while the eye is closer than this many times its size.
	float lodFactor = 2.5f;
	/// Quads along a chunk side.
	uint32_t chunkResolution = 16;
	/**
	 * @brief
	 *  Geomorphing, from 0 (off) to 1: the vertices of a chunk move toward the surface of its parent level as the eye
	 *  nears the distance where the chunk merges into it, so a level switch does not pop; the share of that distance
	 *  the blend spans grows with the value.
	 */
	float geomorphRange = 0.f;
	/// The liquids of the planet, at most `g_planetMaxLiquids`: the sea and the rivers name one of them.
	std::vector<PlanetLiquid> liquids{PlanetLiquid{}};
	/// Name of the liquid of the sea; its deep colour is the colour of the sea, an ocean or not.
	std::string seaLiquid = "water";
	/**
	 * @brief
	 *  Draw the sea as its liquid: the colour from the shallow colour at the shore to the deep colour at its depth, a
	 *  glossy surface with the sun specular, the sky reflected by Fresnel, its emission.
	 */
	bool ocean = false;
	/**
	 * @brief
	 *  Animated waves on the liquids (a sum of directional waves moving the normal), foam where the liquid is
	 *  shallower than `foamDepth`.
	 */
	bool waves = false;
	/// Height of the largest wave, in metres.
	float waveHeight = 0.3f;
	/// Length of the largest wave, in metres.
	float waveLength = 12.f;
	/// Depth, in metres, under which the shore foams; 0 draws no foam.
	float foamDepth = 1.5f;
	/**
	 * @brief
	 *  Keep the relief of the sea floor (for the drawing and the physics) and draw the sea surface over it; a camera
	 *  under the surface sees the fog of the liquid and the surface from below.
	 */
	bool seabed = false;
	/**
	 * @brief
	 *  Whether the body has a sea; off, the ground keeps its relief and its layers at every height and nothing is drawn
	 *  as sea (`seaLevel` is then only the height value of altitude 0), see `hasSea`.
	 */
	bool sea = true;
	/// Colour of the shores and the low land.
	math::vec3 lowColor{0.33f, 0.47f, 0.2f};
	/// Colour of the high land.
	math::vec3 highColor{0.45f, 0.38f, 0.3f};
	/// Colour of the peaks.
	math::vec3 peakColor{0.93f, 0.93f, 0.95f};
	/// Colour the ground by layers chosen per pixel instead of by the colour ramp.
	bool layered = false;
	/// The ground layers, at most `g_planetMaxLayers`, in stacking order (the temperate preset by default).
	std::vector<PlanetLayer> layers = makePlanetBiomeLayers(PlanetBiome::Temperate);
	/// Strength of the regional bias the `noiseShift` of the layers follows, from 0 to 1.
	float biomeStrength = 0.4f;
	/// Cycles of the regional noise around the planet.
	float biomeFrequency = 3.f;
	/// Distance, in metres, from which the layer textures start to fade to their plain colours.
	float textureFadeStart = 800.f;
	/// Distance, in metres, from which only the plain colours remain.
	float textureFadeEnd = 3000.f;
	/// Draw the atmosphere shell.
	bool atmosphere = true;
	/// Thickness of the atmosphere above the sea surface, in metres.
	float atmosphereHeight = 120.f;
	/// Rayleigh optical depth of the atmosphere at the zenith, per channel (Earth: 0.046, 0.108, 0.265).
	math::vec3 rayleighDepth{0.046f, 0.108f, 0.265f};
	/// Mie (haze) optical depth of the atmosphere at the zenith.
	float mieDepth = 0.02f;
	/// Strength of the sunlight scattered by the atmosphere; above 1 it stands in for the multiple scattering.
	float scatteringIntensity = 3.f;
	/**
	 * @brief
	 *  One atmosphere from both sides: the ground gets the single scattering and the transmittance of the air along the
	 *  view ray from the eye to it (inside or outside the shell) in place of `aerialDistance`, and the shell draws only
	 *  the sky, so crossing `atmosphereHeight` does not change the look.
	 */
	bool atmosphereContinuous = false;
	/**
	 * @brief
	 *  With `atmosphereContinuous`, the meshes get the same air as the ground at their place: the objects standing on
	 *  the planet, its surface objects and the debris fade into its haze. Among several such planets, the one whose air
	 *  the eye is in, or nearest to, veils the meshes of a view.
	 */
	bool atmosphereVeilObjects = false;
	/// Altitude, in metres above the sea surface, where the sky of the `Environment` (the stars) starts to show.
	float skyFadeStart = 0.f;
	/// Altitude where the sky is whole; 0 keeps the sky as authored at every altitude.
	float skyFadeEnd = 0.f;
	/**
	 * @brief
	 *  Aerial perspective: distance, in metres, over which the ground fades two thirds of the way into the colour of
	 *  the sky of the atmosphere; 0 draws none.
	 */
	float aerialDistance = 0.f;
	/**
	 * @brief
	 *  Night lights: serialized texture reference (`nam:` or `pat:`), equirectangular like the clouds, emissive on the
	 *  dark side; empty draws none.
	 */
	std::string nightLights;
	/// Luminance of a white texel of the night lights, in nits; 0 draws none.
	float nightIntensity = 0.f;
	/**
	 * @brief
	 *  Overlay: serialized texture reference (`nam:`, `pat:` or a `runtime://` texture of Lua `texture.create`),
	 *  equirectangular like the night lights, laid over the ground by `overlayBlend`; empty draws none. It takes the
	 *  texture slot of the night lights: a planet with an overlay draws no `nightLights` (`EmitNight` stands for them).
	 */
	std::string overlay;
	/// How the overlay lays over the ground.
	PlanetOverlayBlend overlayBlend = PlanetOverlayBlend::Mix;
	/// Opacity of a `Mix` or `Multiply` overlay, 0 to 1.
	float overlayOpacity = 1.f;
	/// Luminance of a white texel of an `Emit` or `EmitNight` overlay, in nits.
	float overlayEmission = 100.f;
	/// Beyond this distance from its centre, in metres, the planet is drawn in scaled space; 0 never.
	double scaledSpaceDistance = 0.0;
	/// Clouds and rings drawn over the terrain, at most `g_planetMaxShells`.
	std::vector<PlanetShell> shells;
	/// Objects scattered on the ground around the camera, at most `g_planetMaxScatterRules` rules.
	std::vector<PlanetScatterRule> scatter;
	/// Relief features at places of the planet, at most `g_planetMaxLandforms`.
	std::vector<PlanetLandform> landforms;
	/// Edits of the ground at places (flattened pads, mounds, pits), applied last in order, at most `g_planetMaxStamps`.
	std::vector<PlanetStamp> stamps;

	/**
	 * @brief
	 *  Copy of these settings with every field brought into its accepted range.
	 * @return The clamped settings.
	 */
	[[nodiscard]] auto clamped() const -> PlanetSettings;

	/**
	 * @brief
	 *  Index of a liquid by name.
	 * @param[in] iName The name.
	 * @return The index in `liquids`, or -1 when none has that name.
	 */
	[[nodiscard]] auto findLiquid(std::string_view iName) const -> int32_t;

	/**
	 * @brief
	 *  The liquid of the sea: the one named `seaLiquid`, else the first one, else plain water.
	 * @return The profile.
	 */
	[[nodiscard]] auto getSeaLiquid() const -> const PlanetLiquid&;

	/**
	 * @brief
	 *  Whether the body has a sea: `sea` on and either an `ocean` or a `seaLiquid`. Without one the ground keeps its
	 *  relief and its layers below the sea level, as over a seabed with no sea surface.
	 * @return True when lower ground is drawn as sea.
	 */
	[[nodiscard]] auto hasSea() const -> bool;

	/**
	 * @brief
	 *  Field-wise comparison.
	 * @param[in] iOther The settings to compare with.
	 * @return True when all fields are equal.
	 */
	auto operator==(const PlanetSettings& iOther) const -> bool;
};

/**
 * @brief
 *  Index of the layer of a name.
 * @param[in] iSettings The planet settings.
 * @param[in] iName The layer name.
 * @return The index in `layers`, none when no layer has the name.
 */
[[nodiscard]] OWL_API auto findPlanetLayer(const PlanetSettings& iSettings, std::string_view iName)
		-> std::optional<size_t>;

/**
 * @brief
 *  What decides the layers of a point of the ground.
 */
struct OWL_API PlanetLayerInput {
	/// Altitude above the sea, 0 at the sea and 1 at the highest ground; negative under the sea.
	float altitude = 0.f;
	/// Steepness: 1 minus the cosine of the angle between the ground normal and the planet up.
	float steepness = 0.f;
	/// Latitude, 0 on the equator and 1 at the poles.
	float latitude = 0.f;
	/// Regional noise in [0, 1] (`getPlanetRegionalNoise`), 0.5 for none.
	float biome = 0.5f;
	/// Unit direction of the point from the centre, in the planet frame, for the facing band.
	math::vec3 up{0.f, 1.f, 0.f};
};

/**
 * @brief
 *  Weight of the sea and of each ground layer at a point; they sum to 1.
 */
struct OWL_API PlanetLayerWeights {
	/// Sea.
	float sea = 0.f;
	/// Ground layers, in the order of the settings; the ones past the layer count are 0.
	std::array<float, g_planetMaxLayers> layers{};

	/**
	 * @brief
	 *  The layer of the largest weight.
	 * @return Its index, none under the sea.
	 */
	[[nodiscard]] auto dominant() const -> std::optional<size_t>;
};

/**
 * @brief
 *  Presence of a band of a layer rule at a value: 1 from the minimum to the maximum, fading to 0 over the blend below
 *  the minimum and above the maximum; steps without a blend.
 * @param[in] iValue The value.
 * @param[in] iMin Start of the band.
 * @param[in] iMax End of the band.
 * @param[in] iBlend Range of the fades.
 * @return The presence, from 0 to 1.
 */
[[nodiscard]] OWL_API auto getPlanetBandPresence(float iValue, float iMin, float iMax, float iBlend) -> float;

/**
 * @brief
 *  Weights of the layers at a point: sea under the sea level; on land the layers stacked in order, each covering the
 *  ones before it by its presence (the product of its altitude, slope, latitude and noise bands), the first layer
 *  taking the rest.
 * @param[in] iSettings The planet settings.
 * @param[in] iInput What the point looks like.
 * @return The weights, summing to 1.
 */
[[nodiscard]] OWL_API auto computePlanetLayerWeights(const PlanetSettings& iSettings, const PlanetLayerInput& iInput)
		-> PlanetLayerWeights;

/**
 * @brief
 *  The regional noise of a planet in a direction, as the terrain shader computes it: a value noise of
 *  `biomeFrequency` cycles, offset by the seed.
 * @param[in] iSettings The planet settings.
 * @param[in] iSeed Seed of the planet.
 * @param[in] iDirection Unit direction from the centre, in the planet frame.
 * @return The noise, from 0 to 1.
 */
[[nodiscard]] OWL_API auto getPlanetRegionalNoise(const PlanetSettings& iSettings, uint64_t iSeed,
												  const math::vec3d& iDirection) -> float;

/**
 * @brief
 *  The sea and atmosphere table the terrain shader reads, its first eight RGBA texels: the sea (rgb colour, w sea
 *  level), then seven texels of zeros.
 * @param[in] iSettings The planet settings.
 * @param[in] iSeed Seed of the planet.
 * @return 32 floats.
 */
[[nodiscard]] OWL_API auto buildPlanetLayerTable(const PlanetSettings& iSettings, uint64_t iSeed)
		-> std::array<float, 32>;

/// Side, in texels, of a cell of the layer atlases a planet with textured layers draws from.
constexpr uint32_t g_planetAtlasCell = 512;
/// Cells across a layer atlas; it has as many rows as the layers need.
constexpr uint32_t g_planetAtlasColumns = 2;

/**
 * @brief
 *  Rows of cells of the layer atlas of a number of layers.
 * @param[in] iLayerCount The number of layers.
 * @return The rows, at least 1.
 */
[[nodiscard]] OWL_API auto getPlanetAtlasRows(size_t iLayerCount) -> uint32_t;

/**
 * @brief
 *  The layer atlas of a planet with textured layers: the images of the layers resampled (bilinear, wrapped: the
 *  textures tile) into the cells of a grid `g_planetAtlasColumns` cells across, with mipmaps built cell by cell. Layer
 *  `i` lies in column `i % g_planetAtlasColumns` and row `i / g_planetAtlasColumns`; the rows run from the bottom, as
 *  `decodeImageBytes` gives them.
 * @param[in] iImages The decoded RGBA images of the layers, in layer order; a missing or invalid one fills its cell.
 * @param[in] iFill The RGBA texel of a cell without an image.
 * @return The levels of a `g_planetAtlasColumns * g_planetAtlasCell` wide RGBA8 texture, `getPlanetAtlasRows` cells
 *  high.
 */
[[nodiscard]] OWL_API auto buildPlanetLayerAtlas(std::span<const DecodedImage> iImages,
												 const std::array<uint8_t, 4>& iFill) -> gpu::TextureLevels;

/// First texel of the liquid texels (`buildPlanetLiquidTable`) in the layer table the terrain shader reads.
constexpr uint32_t g_planetLiquidTableStart = 13;
/// Texels a liquid takes in the liquid table.
constexpr uint32_t g_planetLiquidTexels = 7;
/// Texels of the liquid table: two of waves, then those of each liquid.
constexpr uint32_t g_planetLiquidTableWidth = 2 + g_planetLiquidTexels * static_cast<uint32_t>(g_planetMaxLiquids);
/// Texels of the layer table the terrain shader reads: those of `buildPlanetLayerTable`, the surface texels, the liquids.
constexpr uint32_t g_planetLayerTableWidth = g_planetLiquidTableStart + g_planetLiquidTableWidth;

/**
 * @brief
 *  The air of a planet in metres, as the shaders integrate it along a view ray.
 */
struct OWL_API PlanetAir {
	/// Radius of the sea surface and of the atmosphere shell, scale heights of the Rayleigh and of the Mie density.
	math::vec4 shape{1.f, 1.f, 1.f, 1.f};
	/// Scattering coefficients per metre at the sea surface: Rayleigh per channel, Mie.
	math::vec4 scattering{0.f, 0.f, 0.f, 0.f};
};

/**
 * @brief
 *  The air of the atmosphere of a planet.
 * @param[in] iSettings The planet settings, clamped.
 * @return The air.
 */
[[nodiscard]] OWL_API auto getPlanetAir(const PlanetSettings& iSettings) -> PlanetAir;

/**
 * @brief
 *  The surface texels that follow the layer table in the texture the terrain shader reads: four zeros, then the
 *  roughness of the liquid of the sea and three zeros, four zeros, then the atmosphere in metres (radius of the sea
 *  surface, of the shell, Rayleigh and Mie scale heights) and its scattering coefficients per metre at the sea surface
 *  (Rayleigh per channel, Mie).
 * @param[in] iSettings The planet settings.
 * @return 20 floats.
 */
[[nodiscard]] OWL_API auto buildPlanetSurfaceTable(const PlanetSettings& iSettings) -> std::array<float, 20>;

/**
 * @brief
 *  The liquid texels that follow the surface texels in the texture the terrain shader reads: the waves (height and
 *  length in metres, foam depth in metres, 1 when the waves are on), the sea (index of its liquid, height scale in
 *  metres, 1 with a seabed, 0), then seven texels per liquid: shallow colour (sRGB) and depth in metres, deep colour
 *  (sRGB) and roughness, linear emission times its luminance in nits and flow speed, fog colour (sRGB) and fog density,
 *  colour (sRGB) and scale of the pattern, its kind, amount, glow and roughness, then the reflectivity, iridescence and clarity.
 * @param[in] iSettings The planet settings.
 * @return `4 * g_planetLiquidTableWidth` floats.
 */
[[nodiscard]] OWL_API auto buildPlanetLiquidTable(const PlanetSettings& iSettings)
		-> std::array<float, size_t{4} * g_planetLiquidTableWidth>;

/// First texel of the ground covers (`buildPlanetCoverTable`) in the texture the terrain shader reads.
constexpr uint32_t g_planetCoverTableStart = g_planetLayerTableWidth;
/// Texels the ground cover of a scatter rule takes in the cover table.
constexpr uint32_t g_planetCoverTexels = 3;
/// Texels of the cover table: a header, then those of each scatter rule with a ground cover.
constexpr uint32_t g_planetCoverTableWidth = 1 + g_planetCoverTexels * static_cast<uint32_t>(g_planetMaxScatterRules);
/// Texels of the texture the terrain shader reads: the layer table, then the ground covers.
constexpr uint32_t g_planetShadingTableWidth = g_planetCoverTableStart + g_planetCoverTableWidth;

/**
 * @brief
 *  Whether the ground of a planet takes the look of some surface objects past their distance: a scatter rule that can
 *  place objects has a `groundCover` above 0.
 * @param[in] iSettings The planet settings.
 * @return True with at least one ground cover.
 */
[[nodiscard]] OWL_API auto hasPlanetGroundCover(const PlanetSettings& iSettings) -> bool;

/**
 * @brief
 *  The ground cover texels that follow the liquid texels in the texture the terrain shader reads: the number of covers,
 *  1 when the planet has a sea, 1 when a cover stands on some layers only, 0; then three texels for each scatter rule
 *  with a cover, in order: colour (sRGB) and strength, lowest and highest altitude, steepest ground and distance of the
 *  objects in metres, roughness, mask of the layers (bit `i` for layer `i`, 0 for any) and two zeros. A rule that places
 *  nothing (no mesh, no density, no layer of its names) has none.
 * @param[in] iSettings The planet settings.
 * @return `4 * g_planetCoverTableWidth` floats.
 */
[[nodiscard]] OWL_API auto buildPlanetCoverTable(const PlanetSettings& iSettings)
		-> std::array<float, size_t{4} * g_planetCoverTableWidth>;

/**
 * @brief
 *  Depth from which the sea of a planet looks the same whatever its depth: past the one where its liquid takes its deep
 *  colour, the foam of its shores and the bend of the view through its waves.
 * @param[in] iSettings The planet settings.
 * @return The depth, in metres.
 */
[[nodiscard]] OWL_API auto getPlanetOpenSeaDepth(const PlanetSettings& iSettings) -> float;

/// Texels the ground layers take in the rules table: colour, altitude, slope, latitude and noise.
constexpr uint32_t g_planetLayerRuleTexels = 7;
/// Texels of the rules table the terrain shader reads: two header texels, then those of each layer.
constexpr uint32_t g_planetLayerRulesWidth = 2 + g_planetLayerRuleTexels * g_planetMaxLayers;

/**
 * @brief
 *  The rules table the terrain shader reads for the ground layers, `g_planetLayerRulesWidth` RGBA texels: the layer
 *  count, the biome strength, the biome frequency and the seed offset of the regional noise; the texture fade
 *  distances, the rows of the atlases and 1 when a layer has a normal map; then for each layer its colour (rgb, w repeats
 *  per texture period), its altitude band (min, max, blend, polar drop), its slope band (min, max, blend, noise shift), its latitude band (min,
 *  max, blend, roughness) and its noise band (min, max, blend, flags: 1 with an albedo texture, 2 with a normal map).
 * @param[in] iSettings The planet settings.
 * @param[in] iSeed Seed of the planet, which offsets the regional noise.
 * @return `4 * g_planetLayerRulesWidth` floats.
 */
[[nodiscard]] OWL_API auto buildPlanetLayerRules(const PlanetSettings& iSettings, uint64_t iSeed)
		-> std::array<float, size_t{4} * g_planetLayerRulesWidth>;

/// Scale height of the Rayleigh density of a planet atmosphere, as a share of its thickness.
constexpr double g_planetRayleighScale = 0.1;
/// Scale height of the Mie density of a planet atmosphere, as a share of its thickness.
constexpr double g_planetMieScale = 0.015;

/**
 * @brief
 *  Square grid of height values (0 to 1) wrapped on the sphere by a triplanar projection, seamless everywhere.
 */
struct OWL_API PlanetHeightMap {
	/// Size of the grid in cells (zero when the planet has no height map), its windows one above the other.
	math::vec2ui size{0, 0};
	/// Values, row-major from the top-left, `size.x() * size.y()` of them; empty when the map is `packed`.
	std::vector<float> values;
	/// Values of a map wider than `g_floatSide`, in steps of 1/65535 of [0, 1] (half the memory of `values`).
	std::vector<uint16_t> packed;

	/// Windows of the map: 1 when every side of the planet reads the same one, `g_sides` when each has its own.
	uint32_t windows = 1;

	/// Sides of a planet, in the order of the windows: +X, -X, +Y, -Y, +Z, -Z.
	static constexpr uint32_t g_sides = 6;
	/// Widest map kept in single precision (as many cells as its square, all windows together).
	static constexpr uint32_t g_floatSide = 2048;

	/**
	 * @brief
	 *  A map of values in [0, 1]: kept as they are up to `g_floatSide` cells a side (and its square in all), packed in
	 *  16 bits beyond.
	 * @param[in] iSize Size of the grid in cells.
	 * @param[in] iValues The values, row-major, clamped to [0, 1].
	 * @param[in] iWindows Windows of the map, 1 or `g_sides`.
	 * @return The map.
	 */
	[[nodiscard]] static auto fromValues(const math::vec2ui& iSize, std::vector<float> iValues, uint32_t iWindows = 1)
			-> PlanetHeightMap;

	/**
	 * @brief
	 *  Whether the map holds no value.
	 * @return True without values.
	 */
	[[nodiscard]] auto empty() const -> bool { return values.empty() && packed.empty(); }

	/**
	 * @brief
	 *  Value of a cell.
	 * @param[in] iIndex Row-major index of the cell.
	 * @return The value.
	 */
	[[nodiscard]] auto getCell(size_t iIndex) const -> float;

	/**
	 * @brief
	 *  Height value in a direction from the centre of the planet.
	 * @param[in] iDirection Unit direction.
	 * @return The value, 0.5 without a map.
	 */
	[[nodiscard]] auto sample(const math::vec3d& iDirection) const -> float;

	/**
	 * @brief
	 *  Bicubic (Catmull-Rom) value at a point of a window of the grid, clamped to [0, 1]: it passes through the values of the cells
	 *  and its slope is continuous across them.
	 * @param[in] iU Column coordinate in [0, 1].
	 * @param[in] iV Row coordinate in [0, 1].
	 * @param[in] iWindow The window, below `windows`.
	 * @return The value.
	 */
	[[nodiscard]] auto sampleGrid(float iU, float iV, uint32_t iWindow = 0) const -> float;

	/**
	 * @brief
	 *  Comparison operator.
	 * @param[in] iOther The other map.
	 * @return True when both maps are the same.
	 */
	auto operator==(const PlanetHeightMap& iOther) const -> bool = default;
};

class PlanetScatterCache;

/**
 * @brief
 *  Everything a chunk build reads: the settings, the height map and the detail noise. Immutable once made, shared
 *  with the worker threads.
 */
class OWL_API PlanetSurface final {
public:
	/**
	 * @brief
	 *  Build a surface.
	 * @param[in] iSettings The planet settings (clamped here).
	 * @param[in] iHeights The height map.
	 * @param[in] iSeed Seed of the detail noise.
	 * @param[in] iRivers The rivers carved into the relief.
	 * @param[in] iShapeMap Radius map of a mesh shape (`buildPlanetShapeMap`); empty for the other shapes.
	 */
	PlanetSurface(const PlanetSettings& iSettings, PlanetHeightMap iHeights, uint64_t iSeed,
				  std::vector<PlanetRiverPath> iRivers = {}, PlanetShapeMap iShapeMap = {});

	/// What the rivers do at a point of the planet.
	struct RiverSample {
		/// Height value the beds lower the ground by there (the deepest bed), 0 away from every river.
		float carve = 0.f;
		/// Share of the bed depth there, from 0 on the banks to 1 in the bed, of the deepest bed.
		float weight = 0.f;
		/// Index of the liquid filling that bed in the settings, -1 when it is dry.
		int32_t liquid = -1;
		/// Share of the depth of that bed its liquid fills.
		float fill = 0.f;
		/// Current of that bed: along its path, from 0 on the banks to 1 in the middle, in the planet frame.
		math::vec3 current{0.f, 0.f, 0.f};
	};

	/**
	 * @brief
	 *  A lake in a direction.
	 */
	struct LakeSample {
		/// 0 away from every lake, 0.5 where the banks stop holding the liquid, 1 over the flat bed.
		float weight = 0.f;
		/// Height value of the surface of the liquid.
		float level = 0.f;
		/// Height value of the bed.
		float bed = 0.f;
		/// Index of the liquid in the settings, -1 when the lake is dry.
		int32_t liquid = -1;
	};

	/**
	 * @brief
	 *  Height value (before the sea flattens it) in a direction.
	 * @param[in] iDirection Unit direction from the centre.
	 * @return The value, the height map plus the detail noise, lowered by the rivers.
	 */
	[[nodiscard]] auto getValue(const math::vec3d& iDirection) const -> float;

	/**
	 * @brief
	 *  What the rivers do in a direction.
	 * @param[in] iDirection Unit direction from the centre.
	 * @return The carve of the deepest bed there and its liquid.
	 */
	[[nodiscard]] auto sampleRivers(const math::vec3d& iDirection) const -> RiverSample;

	/**
	 * @brief
	 *  The lake holding a direction.
	 * @param[in] iDirection Unit direction from the centre.
	 * @return The lake of the largest weight there.
	 */
	[[nodiscard]] auto sampleLake(const math::vec3d& iDirection) const -> LakeSample;

	/**
	 * @brief
	 *  Height of the ground above the sea surface for a height value.
	 * @param[in] iValue The height value.
	 * @return The height in metres: 0 at sea and below, negative below the sea with a `seabed`.
	 */
	[[nodiscard]] auto getHeightOf(float iValue) const -> double;

	/**
	 * @brief
	 *  Distance from the centre of the planet to its sea surface (its base shape) in a direction.
	 * @param[in] iDirection Unit direction from the centre.
	 * @return The radius of the base shape there, in metres: `radius` for a sphere.
	 */
	[[nodiscard]] auto getBaseRadius(const math::vec3d& iDirection) const -> double;

	/**
	 * @brief
	 *  Distance from the centre of the planet to its surface in a direction: the base shape plus the height.
	 * @param[in] iDirection Unit direction from the centre.
	 * @return The radius of the ground (or the sea) there, in metres.
	 */
	[[nodiscard]] auto getSurfaceRadius(const math::vec3d& iDirection) const -> double;

	/**
	 * @brief
	 *  The micro relief at a direction, in metres at its full weight: drawn on the finest chunks only, never part of
	 *  `getSurfaceRadius`.
	 * @param[in] iDirection Unit direction from the centre of the planet.
	 * @return The offset along the up direction, 0 when `microAmplitude` is 0.
	 */
	[[nodiscard]] auto getMicroRelief(const math::vec3d& iDirection) const -> double;

	/**
	 * @brief
	 *  Lowest radius the ground reaches: the nearest point of the base shape (with a margin for a free shape), less the
	 *  deepest seabed and river bed.
	 * @return The radius, in metres.
	 */
	[[nodiscard]] auto getMinSurfaceRadius() const -> double;

	/**
	 * @brief
	 *  Highest radius the sea surface reaches: the farthest point of the base shape (with a margin for a free shape).
	 * @return The radius, in metres.
	 */
	[[nodiscard]] auto getMaxBaseRadius() const -> double { return m_maxBase; }

	/**
	 * @brief
	 *  Lowest radius the sea surface reaches: the nearest point of the base shape (with a margin for a free shape).
	 * @return The radius, in metres.
	 */
	[[nodiscard]] auto getMinBaseRadius() const -> double { return m_minBase; }

	/**
	 * @brief
	 *  Unit normal of the ground (or the sea) in a direction, from the ground points half a metre around it.
	 * @param[in] iDirection Unit direction from the centre.
	 * @return The normal, pointing up.
	 */
	[[nodiscard]] auto getGroundNormal(const math::vec3d& iDirection) const -> math::vec3d;

	/**
	 * @brief
	 *  Highest radius the ground can reach: the farthest point of the base shape (with a margin for a free shape) plus
	 *  the largest height of a value.
	 * @return The radius, in metres.
	 */
	[[nodiscard]] auto getMaxSurfaceRadius() const -> double;

	/**
	 * @brief
	 *  The clamped settings.
	 * @return The settings.
	 */
	[[nodiscard]] auto getSettings() const -> const PlanetSettings& { return m_settings; }

	/**
	 * @brief
	 *  The height map.
	 * @return The map.
	 */
	[[nodiscard]] auto getHeights() const -> const PlanetHeightMap& { return m_heights; }

	/**
	 * @brief
	 *  The radius map of a mesh shape.
	 * @return The map, empty for the other shapes.
	 */
	[[nodiscard]] auto getShapeMap() const -> const PlanetShapeMap& { return m_shapeMap; }

	/**
	 * @brief
	 *  Where the centre of mass of the base shape lies before the shape is centred on it, in planet radii.
	 * @return The offset (the origin but for a shape of spheres).
	 */
	[[nodiscard]] auto getShapeCentre() const -> const math::vec3d& { return m_shapeCentre; }

	/**
	 * @brief
	 *  Seed of the detail noise.
	 * @return The seed.
	 */
	[[nodiscard]] auto getSeed() const -> uint64_t { return m_seed; }

	/**
	 * @brief
	 *  The rivers carved into the relief.
	 * @return The rivers.
	 */
	[[nodiscard]] auto getRivers() const -> const std::vector<PlanetRiverPath>& { return m_rivers; }

	/**
	 * @brief
	 *  A stretch of a river or a lake whose liquid glows, as a rectangle of light facing up.
	 */
	struct LiquidLight {
		/// Centre of the stretch on the surface of the liquid, in metres in the planet frame.
		math::vec3d position{0.0, 0.0, 0.0};
		/// Unit direction along the path, in the planet frame.
		math::vec3d along{1.0, 0.0, 0.0};
		/// Half length along the path and half width of the liquid, in metres.
		math::vec2 halfSize{0.f, 0.f};
		/// Linear colour times the mean luminance of the surface, in nits.
		math::vec3 luminance{0.f, 0.f, 0.f};
	};

	/**
	 * @brief
	 *  The glowing stretches of the rivers and the lakes nearest to a point. The farthest ones fade out, so that a
	 *  moving eye sees no light appear.
	 * @param[in] iEye The point, in metres in the planet frame.
	 * @param[in] iMaxCount Most stretches given.
	 * @return The stretches, nearest first.
	 */
	[[nodiscard]] auto collectLiquidLights(const math::vec3d& iEye, size_t iMaxCount) const -> std::vector<LiquidLight>;

	/**
	 * @brief
	 *  Whether the chunks carry a liquid mesh: the sea over a seabed, or a river filled with a liquid.
	 * @return True when a chunk can have one.
	 */
	[[nodiscard]] auto hasLiquidMeshes() const -> bool;

	/**
	 * @brief
	 *  Get the placed scatter cells kept with the surface (`getScatterCell`).
	 * @return The cache, safe to use from any thread.
	 */
	[[nodiscard]] auto getScatterCache() const -> PlanetScatterCache& { return *mp_scatterCache; }

private:
	/// A river with what speeds up its sampling.
	struct River {
		/// A run of segments and the ball holding it.
		struct Run {
			/// Centre of the ball, in planet radii.
			math::vec3d centre{0.0, 0.0, 0.0};
			/// Squared radius of the ball, the banks included.
			double reachSq = 0.0;
			/// First point of the run.
			size_t first = 0;
			/// Last point of the run, the first of the next one.
			size_t last = 0;
		};
		/// Points of the path, unit directions.
		std::vector<math::vec3d> points;
		/// The path in runs of a few segments: a point far from a run skips it.
		std::vector<Run> runs;
		/// Direction of the centre of the cap bounding the path.
		math::vec3d centre{0.0, 1.0, 0.0};
		/// Cosine of the angle of that cap, the banks included.
		double reach = 1.0;
		/// Half width of the bed, in radians of the planet.
		double halfWidth = 0.0;
		/// Width of the banks, in radians of the planet.
		double falloff = 0.0;
		/// Depth of the bed, in height values.
		float depth = 0.f;
		/// Share of the depth the liquid fills.
		float fill = 0.f;
		/// Index of the liquid, -1 dry.
		int32_t liquid = -1;
		/// How far the shore wanders, in radians of the planet.
		double shoreNoise = 0.0;
		/// Cycles of the shore noise per planet radius.
		float shoreFrequency = 0.f;
		/// Height value of the surface of a lake.
		float level = 0.f;
	};
	/// The nearest point of a path.
	struct Nearest {
		/// Distance to the path, in planet radii, the shore noise added.
		double distance = 0.0;
		/// Along the path there; zero for a path of one point.
		math::vec3d along{0.0, 0.0, 0.0};
	};
	/**
	 * @brief
	 *  Nearest point of a path from a direction.
	 * @param[in] iRiver The path.
	 * @param[in] iDirection Unit direction from the centre.
	 * @return The nearest point; none when the path is out of reach.
	 */
	[[nodiscard]] auto findNearest(const River& iRiver, const math::vec3d& iDirection) const -> std::optional<Nearest>;
	/**
	 * @brief
	 *  Height value of the ground before the rivers, the lakes and the stamps.
	 * @param[in] iDirection Unit direction from the centre.
	 * @return The value.
	 */
	[[nodiscard]] auto getGroundValue(const math::vec3d& iDirection) const -> float;
	/// Clamped settings.
	PlanetSettings m_settings;
	/// Height map.
	PlanetHeightMap m_heights;
	/// Seed of the detail noise.
	uint64_t m_seed = 0;
	/// Detail noise.
	math::PerlinNoise m_noise;
	/// Rivers as given.
	std::vector<PlanetRiverPath> m_rivers;
	/// Rivers ready to sample.
	std::vector<River> m_riverCaps;
	/// The lakes, prepared for `sampleLake`.
	std::vector<River> m_lakes;
	/**
	 * @brief
	 *  Cut the glowing rivers and lakes into the stretches of `collectLiquidLights`.
	 */
	void buildLiquidLights();
	/// Every glowing stretch of the planet.
	std::vector<LiquidLight> m_liquidLights;
	/// Radius map of a mesh shape.
	PlanetShapeMap m_shapeMap;
	/// Centre of mass of the shape of spheres, in planet radii.
	math::vec3d m_shapeCentre{0.0, 0.0, 0.0};
	/// Nearest and farthest radii of the base shape, in metres.
	double m_minBase = 0.0;
	/// Farthest radius of the base shape, in metres.
	double m_maxBase = 0.0;
	/// Placed scatter cells, gone with the surface.
	shared<PlanetScatterCache> mp_scatterCache;
};

/**
 * @brief
 *  One node of the quadtree of a cube face.
 */
struct OWL_API PlanetChunkKey {
	/// Cube face, 0 to 5: +X, -X, +Y, -Y, +Z, -Z.
	uint8_t face = 0;
	/// Depth in the quadtree, 0 for the whole face.
	uint8_t level = 0;
	/// Column of the node in its level, from 0 to 2^level - 1.
	uint32_t x = 0;
	/// Row of the node in its level, from 0 to 2^level - 1.
	uint32_t y = 0;

	/**
	 * @brief
	 *  The key packed into one integer (3 bits of face, 5 of level, 28 of each coordinate).
	 * @return The packed key.
	 */
	[[nodiscard]] auto packed() const -> uint64_t;

	/**
	 * @brief
	 *  The parent node.
	 * @return The node one level up; the node itself at level 0.
	 */
	[[nodiscard]] auto getParent() const -> PlanetChunkKey;

	/**
	 * @brief
	 *  Comparison operator.
	 * @param[in] iOther The other key.
	 * @return True when both keys name the same node.
	 */
	auto operator==(const PlanetChunkKey& iOther) const -> bool = default;
};

/**
 * @brief
 *  Point of the unit sphere for a point of a cube face, through the spherified cube (cells of similar areas).
 * @param[in] iFace The cube face, 0 to 5.
 * @param[in] iU Coordinate across the face in [-1, 1].
 * @param[in] iV Coordinate along the face in [-1, 1].
 * @return The unit direction.
 */
[[nodiscard]] OWL_API auto cubeToSphere(uint8_t iFace, double iU, double iV) -> math::vec3d;

/**
 * @brief
 *  A point of a cube face.
 */
struct OWL_API PlanetFacePoint {
	/// Cube face, 0 to 5: +X, -X, +Y, -Y, +Z, -Z.
	uint8_t face = 0;
	/// Coordinate across the face in [-1, 1].
	double u = 0.0;
	/// Coordinate along the face in [-1, 1].
	double v = 0.0;
};

/**
 * @brief
 *  Point of a cube face for a direction, the inverse of `cubeToSphere` (a fixed number of Newton iterations, the
 *  same result on every run).
 * @param[in] iDirection Direction from the centre, not zero (normalised here).
 * @return The face point.
 */
[[nodiscard]] OWL_API auto sphereToCube(const math::vec3d& iDirection) -> PlanetFacePoint;

/**
 * @brief
 *  Unit direction through the centre of a chunk.
 * @param[in] iKey The chunk.
 * @return The direction.
 */
[[nodiscard]] OWL_API auto getChunkDirection(const PlanetChunkKey& iKey) -> math::vec3d;

/**
 * @brief
 *  Length of a side of a chunk on the sphere, in metres.
 * @param[in] iKey The chunk.
 * @param[in] iRadius Radius of the planet.
 * @return The approximate side length.
 */
[[nodiscard]] OWL_API auto getChunkSize(const PlanetChunkKey& iKey, double iRadius) -> double;

/**
 * @brief
 *  Leaves of the quadtree for an eye position: a chunk splits while the eye is closer than `lodFactor` times its size,
 *  down to `maxLevel`; a chunk the horizon hides is left out. The leaves never overlap, and cover what the eye sees.
 * @param[in] iSettings The planet settings.
 * @param[in] iEye Eye position relative to the centre of the planet, in metres.
 * @param[out] oLeaves The selected chunks, cleared first.
 */
OWL_API void selectPlanetChunks(const PlanetSettings& iSettings, const math::vec3d& iEye,
								std::vector<PlanetChunkKey>& oLeaves);

/**
 * @brief
 *  The quadtree settings under a level-of-detail bias (`QualitySettings::lodBias`): the split distance `lodFactor`
 *  scaled by `2^-bias` and the deepest level `maxLevel` lowered by the bias rounded, so a positive bias draws less.
 * @param[in] iSettings The planet settings.
 * @param[in] iLodBias The bias, 0 keeping the settings.
 * @return The settings with the biased `lodFactor` and `maxLevel`.
 */
[[nodiscard]] OWL_API auto biasPlanetDetail(const PlanetSettings& iSettings, float iLodBias) -> PlanetSettings;

/**
 * @brief
 *  Leaves of the quadtree of a surface for an eye, as `selectPlanetChunks` of its settings, the chunks placed on its
 *  base shape and the horizon taken from its nearest and farthest radii.
 * @param[in] iSurface The surface.
 * @param[in] iEye Eye position relative to the centre of the planet, in metres.
 * @param[out] oLeaves The selected chunks, cleared first.
 * @param[in] iLodBias Level-of-detail bias of the quality settings (`biasPlanetDetail`).
 */
OWL_API void selectPlanetChunks(const PlanetSurface& iSurface, const math::vec3d& iEye,
								std::vector<PlanetChunkKey>& oLeaves, float iLodBias = 0.f);

/**
 * @brief
 *  Whether a chunk may show in the view of a pass: its bounding sphere against the frustum of a camera or of a shadow
 *  cascade, both in the frame the chunks are drawn in.
 * @param[in] iFrustum The frustum of the pass (`math::Frustum::fromViewProjection`).
 * @param[in] iCentre Centre of the chunk where it is drawn.
 * @param[in] iRadius Radius of its bounding sphere where it is drawn.
 * @return False when the sphere is wholly outside one plane of the frustum.
 */
[[nodiscard]] OWL_API auto isPlanetChunkInView(const math::Frustum& iFrustum, const math::vec3d& iCentre,
											   double iRadius) -> bool;

/**
 * @brief
 *  A chunk meshed on the CPU: vertices relative to its centre, a skirt hiding the cracks between levels.
 */
struct OWL_API PlanetChunkMesh {
	/// The chunk.
	PlanetChunkKey key;
	/// Centre of the chunk relative to the centre of the planet, in metres.
	math::vec3d center{0.0, 0.0, 0.0};
	/**
	 * @brief
	 *  Vertices relative to `center`; `uv.x` holds the height value, `uv.y` the height in metres to the surface of the
	 *  parent level with geomorphing (0.5 without), `textureIndex` is 1 (the colour ramp).
	 */
	std::vector<Mesh3DVertex> vertices;
	/// Triangles, counter-clockwise seen from outside.
	std::vector<uint32_t> indices;
	/// Lowest and highest ground radius met, in metres.
	math::vec2d radiusRange{0.0, 0.0};
	/// Radius of the sphere about `center` holding the ground, the skirts and the liquid surfaces, in metres.
	double extent = 0.0;
	/**
	 * @brief
	 *  Vertices of the liquid surfaces of the chunk (the sea over a seabed, the rivers), relative to `center`; `uv.x`
	 *  holds the depth of the liquid in metres, `uv.y` the index of its liquid. Empty without liquid.
	 */
	std::vector<Mesh3DVertex> liquidVertices;
	/// Triangles of the liquid surfaces.
	std::vector<uint32_t> liquidIndices;
	/**
	 * @brief
	 *  Smallest depth of the sea over the chunk, in metres, when the sea of a spherical planet covers every vertex: its
	 *  liquid surface is then the grid of `buildPlanetSeaPatch`. Negative otherwise.
	 */
	float openSeaDepth = -1.f;
};

/**
 * @brief
 *  Mesh a chunk: `(resolution + 1)²` vertices on the ground, normals from the neighbouring heights, a skirt along the
 *  four edges dropped toward the centre; the liquid surfaces over the cells holding some (`hasLiquidMeshes`).
 * @param[in] iSurface The surface of the planet.
 * @param[in] iKey The chunk.
 * @return The mesh.
 */
[[nodiscard]] OWL_API auto buildPlanetChunk(const PlanetSurface& iSurface, const PlanetChunkKey& iKey)
		-> PlanetChunkMesh;

/**
 * @brief
 *  The grid every chunk of open sea is drawn with, in the triangles of its liquid surface: the vertex stage of the planet
 *  terrain places it on the sphere from the values of `getPlanetSeaPatch`.
 * @param[in] iResolution Quads along a side (`PlanetSettings::chunkResolution`).
 * @param[out] oIndices The triangles, counter-clockwise seen from outside the planet.
 * @return The vertices, `position.x` and `position.y` from -1 to 1 over the chunk.
 */
[[nodiscard]] OWL_API auto buildPlanetSeaPatch(uint32_t iResolution, std::vector<uint32_t>& oIndices)
		-> std::vector<Mesh3DVertex>;

/**
 * @brief
 *  Where the vertex stage places the grid of a chunk of open sea, the values an instance carries in place of its tint.
 * @param[in] iKey The chunk.
 * @param[in] iLiquid Index of the liquid of the sea in the liquid table.
 * @return The centre of the chunk on its face (x, y), half its side there (z), its face plus six times the liquid (w).
 */
[[nodiscard]] OWL_API auto getPlanetSeaPatch(const PlanetChunkKey& iKey, uint32_t iLiquid) -> math::vec4;

/**
 * @brief
 *  Colours of the height values from the sea floor to the peaks, as the RGBA8 texels of the colour ramp texture.
 * @param[in] iSettings The planet settings.
 * @param[in] iWidth Number of texels.
 * @return `iWidth` packed RGBA8 texels (sRGB).
 */
[[nodiscard]] OWL_API auto buildPlanetColorRamp(const PlanetSettings& iSettings, uint32_t iWidth)
		-> std::vector<uint32_t>;

/**
 * @brief
 *  Where and at which scale a planet is drawn for an eye.
 */
struct OWL_API PlanetPlacement {
	/// Centre of the planet relative to the eye, in metres, at the drawn scale.
	math::vec3d center{0.0, 0.0, 0.0};
	/// Scale of the drawing: 1 at full scale, below in scaled space.
	double scale = 1.0;
	/// True when the planet is drawn in scaled space (level-0 chunks only).
	bool scaledSpace = false;
};

/**
 * @brief
 *  Place a planet for an eye: at full scale near it, shrunk toward the eye beyond `scaledSpaceDistance` so that it
 *  keeps its angular size.
 * @param[in] iSettings The planet settings.
 * @param[in] iCenterFromEye Centre of the planet relative to the eye, in metres.
 * @return The placement.
 */
[[nodiscard]] OWL_API auto placePlanet(const PlanetSettings& iSettings, const math::vec3d& iCenterFromEye)
		-> PlanetPlacement;

/**
 * @brief
 *  A planet as an eye sees it, for the shared scale of scaled space (`getScaledSpaceScale`).
 */
struct OWL_API PlanetInView {
	/// The planet settings.
	const PlanetSettings* settings = nullptr;
	/// Centre of the planet relative to the eye, in metres.
	math::vec3d centerFromEye{0.0, 0.0, 0.0};
};

/**
 * @brief
 *  The one scale every planet in scaled space is drawn at for an eye, so that they keep their order along each ray.
 *
 * It is the scale of the nearest planet past its `scaledSpaceDistance`, raised so that the near side of that planet
 * stays behind the far side of every nearer planet drawn at full scale; never above 1.
 * @param[in] iPlanets The planets the eye sees.
 * @return The scale, 1 when no planet is in scaled space.
 */
[[nodiscard]] OWL_API auto getScaledSpaceScale(std::span<const PlanetInView> iPlanets) -> double;

/**
 * @brief
 *  Place a planet for an eye, in scaled space at the scale shared by the planets of the frame
 *  (`getScaledSpaceScale`) instead of its own: shrunk toward the eye, it keeps its angular size and its order.
 * @param[in] iSettings The planet settings.
 * @param[in] iCenterFromEye Centre of the planet relative to the eye, in metres.
 * @param[in] iSharedScale The scale of the frame, from 0 (excluded) to 1.
 * @return The placement.
 */
[[nodiscard]] OWL_API auto placePlanet(const PlanetSettings& iSettings, const math::vec3d& iCenterFromEye,
									   double iSharedScale) -> PlanetPlacement;

/**
 * @brief
 *  Runtime of one planet: the leaves selected for the eye, the chunk meshes built in the background, their GPU meshes.
 */
class OWL_API PlanetTerrain final {
public:
	/// A chunk ready to draw.
	struct DrawChunk {
		/// The GPU mesh (null on the Null backend).
		Renderer3D::MeshHandle mesh;
		/// The GPU mesh of the liquid surfaces (null without any, or on the Null backend).
		Renderer3D::MeshHandle liquid;
		/// Centre of the chunk relative to the centre of the planet, in metres.
		math::vec3d center{0.0, 0.0, 0.0};
		/// The chunk.
		PlanetChunkKey key;
		/// Radius of the sphere about `center` holding the chunk, in metres (`PlanetChunkMesh::extent`).
		double extent = 0.0;
		/// Smallest depth of the sea covering the whole chunk, negative without one (`PlanetChunkMesh::openSeaDepth`).
		float openSeaDepth = -1.f;
	};

	/// Counters of the last update.
	struct Stats {
		/// Leaves the quadtree selected.
		uint32_t selected = 0;
		/// Chunks in the draw list.
		uint32_t drawn = 0;
		/// Chunks built and kept.
		uint32_t cached = 0;
		/// Chunks being built.
		uint32_t pending = 0;
		/// Chunks built since the terrain was made.
		uint64_t built = 0;
	};

	/**
	 * @brief
	 *  An empty terrain.
	 */
	PlanetTerrain();

	~PlanetTerrain();

	/**
	 * @brief
	 *  Not copyable.
	 */
	PlanetTerrain(const PlanetTerrain&) = delete;

	/**
	 * @brief
	 *  Not movable (workers hold its inbox).
	 */
	PlanetTerrain(PlanetTerrain&&) = delete;

	/**
	 * @brief
	 *  Not copyable.
	 * @return This terrain.
	 */
	auto operator=(const PlanetTerrain&) -> PlanetTerrain& = delete;

	/**
	 * @brief
	 *  Not movable.
	 * @return This terrain.
	 */
	auto operator=(PlanetTerrain&&) -> PlanetTerrain& = delete;

	/**
	 * @brief
	 *  Use a surface: when it differs from the current one, every chunk is dropped and built again.
	 * @param[in] iSurface The surface.
	 */
	void setSurface(const shared<const PlanetSurface>& iSurface);

	/**
	 * @brief
	 *  The surface in use.
	 * @return The surface, null before the first one.
	 */
	[[nodiscard]] auto getSurface() const -> const shared<const PlanetSurface>& { return m_surface; }

	/**
	 * @brief
	 *  Select the leaves for an eye, ask for the chunks missing (on the scheduler's workers when there is one, a few per
	 *  call otherwise), take the finished ones and build the draw list. A split keeps the parent until its four children
	 *  are built, a merge keeps the built children until the parent is; a chunk drawn, its ancestors stay cached.
	 *
	 *  Creates GPU meshes: call it before the layers record their draws.
	 * @param[in,out] ioRenderer The engine renderer the GPU meshes and the colour ramp are created with (kept for the
	 *  draws of the frame).
	 * @param[in] iEye Eye relative to the centre of the planet, in metres (at full scale).
	 * @param[in] iScaledSpace Draw the level-0 chunks only.
	 * @param[in,out] ioScheduler The task scheduler building the chunks, or null to build them on the calling thread.
	 */
	void update(Renderer& ioRenderer, const math::vec3d& iEye, bool iScaledSpace, core::task::Scheduler* ioScheduler);

	/**
	 * @brief
	 *  Block until the chunks asked for are built (tests, captures).
	 * @param[in,out] ioScheduler The scheduler they were given to, or null.
	 */
	void waitForBuilds(core::task::Scheduler* ioScheduler);

	/**
	 * @brief
	 *  The chunks to draw, from the last update.
	 * @return The draw list.
	 */
	[[nodiscard]] auto getDrawList() const -> std::span<const DrawChunk> { return m_drawList; }

	/**
	 * @brief
	 *  The leaves of the last update.
	 * @return The leaves.
	 */
	[[nodiscard]] auto getSelection() const -> std::span<const PlanetChunkKey> { return m_selection; }

	/**
	 * @brief
	 *  Counters of the last update.
	 * @return The counters.
	 */
	[[nodiscard]] auto getStats() const -> const Stats& { return m_stats; }

	/**
	 * @brief
	 *  The colour ramp texture (created on the first update with a GPU backend).
	 * @return The texture, or null.
	 */
	[[nodiscard]] auto getColorRamp() const -> const shared<gpu::Texture2D>& { return m_colorRamp; }

	/**
	 * @brief
	 *  The layer table texture of a layered planet (created on the first update with a GPU backend).
	 * @return The texture, or null for a planet drawn by the colour ramp.
	 */
	[[nodiscard]] auto getLayerTable() const -> const shared<gpu::Texture2D>& { return m_layerTable; }

	/**
	 * @brief
	 *  The rules table texture of the ground layers of a layered planet (`buildPlanetLayerRules`).
	 * @return The texture, or null for a planet drawn by the colour ramp.
	 */
	[[nodiscard]] auto getLayerRules() const -> const shared<gpu::Texture2D>& { return m_layerRules; }

	/**
	 * @brief
	 *  The grid the chunks of open sea are instances of (`buildPlanetSeaPatch`), created with the other GPU resources on
	 *  an update.
	 * @return The mesh, null without a sea over a seabed, on a planet that is no sphere, or where the backend does not
	 *  run the terrain shader (WebGPU, Null): those draw the liquid mesh of each chunk.
	 */
	[[nodiscard]] auto getSeaPatch() const -> const Renderer3D::MeshHandle& { return m_seaPatch; }

	/**
	 * @brief
	 *  The relief map of the planet: the ground normals of the six faces (`assemblePlanetReliefAtlas`), with mipmaps
	 *  built face by face, baked on the workers once the surface is set.
	 * @return The texture, null until it is baked or for a smooth sphere.
	 */
	[[nodiscard]] auto getReliefMap() const -> const shared<gpu::Texture2D>& { return m_relief; }

	/**
	 * @brief
	 *  Texels along a face of the relief map (`getPlanetReliefSide`).
	 * @return The side, 0 without a relief map.
	 */
	[[nodiscard]] auto getReliefSide() const -> uint32_t { return m_relief ? m_reliefSide : 0; }

	/**
	 * @brief
	 *  Texels along a face of the relief map of the whole terrain (`getPlanetReliefSide`), known once asked for.
	 * @return The side, 0 before the first update or without a relief map.
	 */
	[[nodiscard]] auto getFullReliefSide() const -> uint32_t { return m_reliefFullSide; }

	/**
	 * @brief
	 *  Keep only what a far drawing needs: the level-0 chunks and a relief map of `g_planetReliefFarSide` texels, the
	 *  other chunks released at the next update; back to the whole terrain, the full relief map is baked again on the
	 *  workers while the small one is drawn and the chunks stream back from the level-0 ones.
	 * @param[in] iFar True to release.
	 */
	void setFar(const bool iFar) { m_far = iFar; }

	/**
	 * @brief
	 *  Whether the terrain keeps only what a far drawing needs.
	 * @return True when released.
	 */
	[[nodiscard]] auto isFar() const -> bool { return m_far; }

	/// Bytes the terrain holds.
	struct Memory {
		/// The relief map, on the GPU.
		uint64_t relief = 0;
		/// The chunk meshes, on the GPU once drawn (on the CPU before, or on the Null backend).
		uint64_t chunks = 0;
		/// The level-0 chunk meshes, part of `chunks`.
		uint64_t roots = 0;
	};

	/**
	 * @brief
	 *  Bytes the terrain holds.
	 * @return The bytes of its maps and chunks.
	 */
	[[nodiscard]] auto getMemory() const -> Memory;

	/// Chunks built on the calling thread per update without a scheduler.
	static constexpr uint32_t g_syncBuildBudget = 24;
	/// Chunk builds handed to the scheduler per update.
	static constexpr uint32_t g_asyncBuildBudget = 32;
	/// Updates a chunk outside the selection stays cached.
	static constexpr uint32_t g_cacheFrames = 120;

private:
	/// The engine renderer of the last `update`.
	Renderer* mp_renderer = nullptr;
	/// A built chunk.
	struct CachedChunk {
		/// The CPU mesh, dropped once uploaded on a GPU backend.
		PlanetChunkMesh mesh;
		/// The GPU mesh.
		Renderer3D::MeshHandle gpuMesh;
		/// The GPU mesh of the liquid surfaces.
		Renderer3D::MeshHandle gpuLiquid;
		/// Update count when the chunk, or a leaf below it, was last drawn.
		uint64_t lastUsed = 0;
		/// Bytes of its meshes, vertices and indices.
		uint64_t bytes = 0;
	};
	/// Chunks finished by the workers, waiting for the main thread.
	struct Inbox {
		/// Guards the finished work.
		std::mutex mutex;
		/// Finished chunk meshes.
		std::vector<PlanetChunkMesh> done;
		/// Baked faces of the relief map, by face.
		std::array<std::vector<uint8_t>, g_planetFaces> reliefFaces;
		/// Number of relief faces baked.
		uint32_t reliefDone = 0;
		/// Levels of the relief map made from its faces, ready to upload.
		std::optional<gpu::TextureLevels> relief;
	};

	/**
	 * @brief
	 *  Bake the relief map of the residency (the full side, or the far one) when the one drawn has another side: on the
	 *  workers with a scheduler, here without; the map drawn stays until the new one is uploaded.
	 * @param[in,out] ioScheduler The workers, or null.
	 */
	void requestRelief(core::task::Scheduler* ioScheduler);

	/**
	 * @brief
	 *  Make the relief texture from its levels.
	 * @param[in] iLevels The levels.
	 * @param[in] iSide Texels along a face.
	 */
	void uploadRelief(const gpu::TextureLevels& iLevels, uint32_t iSide);

	/**
	 * @brief
	 *  Take the finished builds into the cache.
	 */
	void collectBuilds();

	/**
	 * @brief
	 *  Choose the chunks drawing the area of a node: its leaves, or itself while one of them is missing (a node
	 *  missing too is asked for).
	 * @param[in] iKey The node.
	 * @param[in,out] ioScheduler The scheduler building the chunks, or null.
	 * @param[in,out] ioBudget Builds still allowed in this update.
	 * @return False when no built chunk covers the area, so an ancestor has to.
	 */
	auto coverNode(const PlanetChunkKey& iKey, core::task::Scheduler* ioScheduler, uint32_t& ioBudget) -> bool;

	/**
	 * @brief
	 *  Choose the built descendants covering the area of a leaf not built yet (a merge).
	 * @param[in] iKey The leaf, or one of its descendants.
	 * @param[in] iDepth Levels still searched below the node.
	 * @return False when they do not cover it.
	 */
	auto coverWithDescendants(const PlanetChunkKey& iKey, uint32_t iDepth) -> bool;

	/**
	 * @brief
	 *  Make what the chunks share on a GPU backend: the shading tables the settings need (colour ramp, layer table and
	 *  rules) and the grid of the sea patches.
	 */
	void makeShadingTables();

	/**
	 * @brief
	 *  Ask for a chunk build, built at once without a scheduler.
	 * @param[in] iKey The chunk.
	 * @param[in,out] ioScheduler The scheduler, or null.
	 * @param[in,out] ioBudget Builds left for this update.
	 */
	void requestBuild(const PlanetChunkKey& iKey, core::task::Scheduler* ioScheduler, uint32_t& ioBudget);

	/**
	 * @brief
	 *  A cached chunk, uploaded to the GPU first when needed.
	 * @param[in] iPacked The packed key.
	 * @return The chunk, or null when it is not built.
	 */
	auto drawChunkOf(uint64_t iPacked) -> CachedChunk*;

	/// The surface the chunks are built from.
	shared<const PlanetSurface> m_surface;
	/// Built chunks, by packed key.
	std::unordered_map<uint64_t, CachedChunk> m_cache;
	/// Chunks being built, by packed key.
	std::unordered_map<uint64_t, PlanetChunkKey> m_pending;
	/// Where the workers put their chunks; replaced with the surface, so old builds land nowhere.
	shared<Inbox> m_inbox;
	/// Leaves of the last update.
	std::vector<PlanetChunkKey> m_selection;
	/// Draw list of the last update.
	std::vector<DrawChunk> m_drawList;
	/// Packed keys of the chunks chosen to draw.
	std::vector<uint64_t> m_drawnKeys;
	/// Packed keys of the leaves of the last update, sorted.
	std::vector<uint64_t> m_selectedKeys;
	/// Packed keys of the ancestors of the leaves of the last update, sorted.
	std::vector<uint64_t> m_branchKeys;
	/// Leaves without a chunk yet, with their squared distance to the eye.
	std::vector<std::pair<double, PlanetChunkKey>> m_missing;
	/// The colour ramp texture.
	shared<gpu::Texture2D> m_colorRamp;
	/// Layer table of a layered planet.
	shared<gpu::Texture2D> m_layerTable;
	/// Rules table of the ground layers of a layered planet.
	shared<gpu::Texture2D> m_layerRules;
	/// Grid the chunks of open sea are instances of.
	Renderer3D::MeshHandle m_seaPatch;
	/// Relief map of the ground normals.
	shared<gpu::Texture2D> m_relief;
	/// Texels along a face of the relief map.
	uint32_t m_reliefSide = 0;
	/// Whether the relief map of the surface was asked for.
	bool m_reliefRequested = false;
	/// Texels along a face of the relief map of the whole terrain.
	uint32_t m_reliefFullSide = 0;
	/// Texels along a face of the relief map being baked, 0 when none is.
	uint32_t m_reliefBakeSide = 0;
	/// Token of the relief bake this terrain started, released at its upload; the registry only watches it.
	shared<void> m_reliefBake;
	/// Whether the terrain keeps only what a far drawing needs.
	bool m_far = false;
	/// Number of updates.
	uint64_t m_frame = 0;
	/// Counters.
	Stats m_stats;
};

}// namespace owl::renderer
