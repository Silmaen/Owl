/**
 * @file PlasmaGlow.h
 * @author Silmaen
 * @date 01/01/2027
 * Copyright (c) 2027 All rights reserved.
 * All modification must get authorization from the author.
 */

#pragma once

#include "core/Core.h"
#include "core/Serializer.h"
#include "math/vectors.h"
#include "renderer/PlasmaPass.h"

namespace owl::scene::component {

/**
 * @brief
 *  The glow of the air around a craft entering an atmosphere: a bright layer ahead of what faces the flow and a wake
 *  behind, drawn from the shape of every mesh of the entity and its children.
 *
 * Goes on the root of an assembly or on a lone mesh. When `automatic`, the flow is the air moving past the entity (its
 * velocity against the air of the `Atmosphere`) and the strength follows the heat that air gives; otherwise a script or
 * the author drives `strength` and `heading`. Drawn by the mesh layers, `renderer::g_maxPlasmas` at once.
 */
struct OWL_API PlasmaGlow {
	/// Whether the glow is drawn.
	bool enabled = true;
	/// Whether the strength and the direction of the flow come from the air and the velocity of the entity.
	bool automatic = true;
	/// Strength of the glow: a factor of the one the air gives when `automatic`, else the strength itself (1 is full).
	float strength = 1.f;
	/// Direction the craft flies towards, in its own space: the flow when not `automatic`, and in the preview.
	math::vec3 heading{0.f, 0.f, -1.f};
	/// Heating of the air the automatic glow starts at, in watts per square metre (`heatingOf`).
	float startHeating = 5.e4f;
	/// Heating of the air the automatic glow is full at, in watts per square metre.
	float fullHeating = 5.e5f;
	/// Colours and lengths of the glow.
	renderer::PlasmaLook look;
	/// Show an automatic glow at its full strength along `heading` while the scene is edited.
	bool preview = false;

	/**
	 * @brief
	 *  Heat a flow gives to a blunt nose of one metre radius (Sutton and Graves, for the air of the Earth).
	 * @param[in] iDensity Density of the air, in kilograms per cubic metre.
	 * @param[in] iSpeed Speed of the air past the craft, in metres per second.
	 * @return The heating, in watts per square metre.
	 */
	[[nodiscard]] static auto heatingOf(double iDensity, double iSpeed) -> double;

	/**
	 * @brief
	 *  Strength of the automatic glow in a flow.
	 * @param[in] iDensity Density of the air, in kilograms per cubic metre.
	 * @param[in] iSpeed Speed of the air past the craft, in metres per second.
	 * @return 0 up to `startHeating`, `strength` from `fullHeating`, even by ratio of heating between them.
	 */
	[[nodiscard]] auto strengthIn(double iDensity, double iSpeed) const -> float;

	/**
	 * @brief
	 *  Get the display name for this component.
	 * @return The display name.
	 */
	static auto name() -> const char* { return "Plasma Glow"; }

	/**
	 * @brief
	 *  Get the YAML key for this component.
	 * @return The YAML key.
	 */
	static auto key() -> const char* { return "PlasmaGlow"; }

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
