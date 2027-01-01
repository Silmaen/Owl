/**
 * @file PartLook.h
 * @author Silmaen
 * @date 01/01/2027
 * Copyright (c) 2027 All rights reserved.
 * All modification must get authorization from the author.
 */

#pragma once

#include "core/Core.h"
#include "core/Serializer.h"

namespace owl::scene::component {

/**
 * @brief
 *  What heat and wear do to the look of the mesh of an entity: it glows, darkens with soot or whitens with frost.
 *
 * The values go over the surface of every material of the `MeshRenderer` of the entity. In the merge of an
 * `AssemblyDrawing` they are read from one small buffer by assembly: changing them neither merges the assembly again nor
 * adds a draw, as a tint does. With `heatGlow`, the temperature of the `ThermalPart` of the entity makes it glow too.
 */
struct OWL_API PartLook {
	/// Glow of hot metal, 0 (none) to 1 (yellow white), as bright by day as by night.
	float glow = 0.f;
	/// Soot over the surface, 0 (none) to 1 (black and dull).
	float soot = 0.f;
	/// Frost over the surface and its soot, 0 (none) to 1 (white).
	float frost = 0.f;
	/// Glow from the temperature of the `ThermalPart` of the entity; the brighter of it and `glow` shows.
	bool heatGlow = false;
	/// Temperature the glow of `heatGlow` starts at, in kelvins.
	float glowStart = 800.f;
	/// Temperature the glow of `heatGlow` is full at, in kelvins.
	float glowFull = 1500.f;

	/**
	 * @brief
	 *  Get the glow `heatGlow` gives at a temperature.
	 * @param[in] iTemperature The temperature, in kelvins.
	 * @return 0 up to `glowStart`, 1 from `glowFull`, linear between them.
	 */
	[[nodiscard]] auto glowAt(double iTemperature) const -> float;

	/**
	 * @brief
	 *  Get the display name for this component.
	 * @return The display name.
	 */
	static auto name() -> const char* { return "Part Look"; }

	/**
	 * @brief
	 *  Get the YAML key for this component.
	 * @return The YAML key.
	 */
	static auto key() -> const char* { return "PartLook"; }

	/**
	 * @brief
	 *  Write this component to a YAML context: the fields that differ from their default.
	 * @param[in] iOut The YAML context.
	 */
	void serialize(const core::Serializer& iOut) const;

	/**
	 * @brief
	 *  Read this component from a YAML node; a missing field takes its default.
	 * @param[in] iNode The YAML node to read.
	 */
	void deserialize(const core::Serializer& iNode);
};

}// namespace owl::scene::component
