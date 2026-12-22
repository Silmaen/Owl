/**
 * @file PlanetMap.h
 * @author Silmaen
 * @date 21/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#pragma once

#include "core/Core.h"
#include "math/vectors.h"

#include <cstdint>
#include <optional>
#include <string_view>
#include <vector>

namespace owl::renderer {
class PlanetSurface;

/// Widest map `bakePlanetMap` makes, in pixels.
constexpr uint32_t g_planetMapMaxWidth = 4096;
/// Red value of a layer map per layer index: the dominant layer is the red value divided by it.
constexpr uint32_t g_planetMapLayerStep = 32;

/**
 * @brief
 *  What a baked planet map holds.
 */
enum struct PlanetMapType : uint8_t {
	Heights,///< Grey: the height value of the ground (0 black, 1 white), before the sea flattens it.
	Layers,///< Data: red the dominant layer (its index times `g_planetMapLayerStep`), green its weight, blue and alpha 255 on land; all zero is sea.
	Colors///< What the planet looks like from afar: the sea, the land layers (or the colour ramp), sRGB as authored.
};

/**
 * @brief
 *  An equirectangular picture of a planet: the longitude from -180 to 180 degrees across, the latitude from 90 down to
 *  -90 degrees, the prime meridian (+Z) in the middle.
 */
struct OWL_API PlanetMapImage {
	/// Size in pixels (the width is twice the height).
	math::vec2ui size{0, 0};
	/// RGBA8 pixels, the top row (north pole) first, `size.x() * size.y() * 4` bytes.
	std::vector<uint8_t> pixels;
};

/**
 * @brief
 *  Bake the heights, the layers or the colours of a planet into an equirectangular picture.
 *
 * Samples the ground of the planet on the CPU (the same height map and detail noise the terrain meshes, the regional
 * noise of the layers aside): the cost grows with the pixel count, a few hundred milliseconds for 1024 pixels across.
 * @param[in] iSurface The surface of the planet (`scene::component::Planet::getSurface`).
 * @param[in] iType What to write.
 * @param[in] iWidth Width in pixels, from 2 to `g_planetMapMaxWidth`; the height is half of it.
 * @return The picture.
 */
[[nodiscard]] OWL_API auto bakePlanetMap(const PlanetSurface& iSurface, PlanetMapType iType, uint32_t iWidth)
		-> PlanetMapImage;

/**
 * @brief
 *  Get the lower-case name of a map type.
 * @param[in] iType The type.
 * @return `heights`, `layers` or `colors`.
 */
[[nodiscard]] OWL_API auto planetMapTypeName(PlanetMapType iType) -> std::string_view;

/**
 * @brief
 *  Read a map type from its name.
 * @param[in] iName The name, in any case.
 * @return The type, nothing for an unknown name.
 */
[[nodiscard]] OWL_API auto parsePlanetMapType(std::string_view iName) -> std::optional<PlanetMapType>;

}// namespace owl::renderer
