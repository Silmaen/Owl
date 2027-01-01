/**
 * @file ThermalPart.h
 * @author Silmaen
 * @date 01/01/2027
 * Copyright (c) 2027 All rights reserved.
 * All modification must get authorization from the author.
 */

#pragma once

#include "ComponentTraits.h"
#include "core/Core.h"
#include "core/Serializer.h"
#include "core/UUID.h"

namespace owl::scene::component {

/**
 * @brief
 *  The heat of a part of an assembly, or of a lone body: its temperature, and how it exchanges heat with the parts
 *  around it, the air and space.
 *
 * The physics step integrates the temperatures of an assembly together, implicitly: any step is stable, a time warp
 * included. A part conducts heat to its nearest ancestor in the assembly that has this component, and to `link` when
 * it is set. In an `Atmosphere` the air heats or cools the area the part shows to the wind
 * (`PhysicCommand::readExposedAreas`), up to the temperature of the air stopped against it. The part radiates to its
 * surroundings. `power` is the heat a script gives it (an engine, the sun, a radiator with a negative power).
 */
struct OWL_API ThermalPart {
	/// Whether the temperature evolves; off, the part keeps it and exchanges nothing.
	bool enabled = true;
	/// Temperature, in kelvins.
	double temperature = 293.15;
	/// Heat that warms the part by one kelvin, in joules per kelvin: its mass times the specific heat of its material.
	float capacity = 1000.f;
	/// Conductance to the nearest ancestor of the assembly with this component, in watts per kelvin; 0 insulates it.
	float conductance = 10.f;
	/// Another part of the assembly heat flows to, 0 for none.
	core::UUID link{0};
	/// Conductance to `link`, in watts per kelvin.
	float linkConductance = 10.f;
	/// Share of the radiation of a black body the part emits and absorbs, 0 to 1.
	float emissivity = 0.8f;
	/// Area that radiates, in square metres.
	float radiatingArea = 1.f;
	/// Share of the heat of the air flowing against the exposed area that reaches the part (a Stanton number).
	float airTransfer = 0.01f;
	/// Heat given to the part, in watts.
	float power = 0.f;

	/// Lowest accepted `capacity`.
	static constexpr float minCapacity = 1.e-3f;
	/// Highest accepted `temperature`.
	static constexpr double maxTemperature = 1.e7;

	/**
	 * @brief
	 *  The fields referencing other entities, pointed at the copies when a subtree is duplicated.
	 * @return The pointers to those fields.
	 */
	static constexpr auto entityRefs() -> EntityRefs<ThermalPart, 1> { return {&ThermalPart::link}; }

	/**
	 * @brief
	 *  Get the display name for this component.
	 * @return The display name.
	 */
	static auto name() -> const char* { return "Thermal Part"; }

	/**
	 * @brief
	 *  Get the YAML key for this component.
	 * @return The YAML key.
	 */
	static auto key() -> const char* { return "ThermalPart"; }

	/**
	 * @brief
	 *  Write this component to a YAML context.
	 * @param[in] iOut The YAML context.
	 */
	void serialize(const core::Serializer& iOut) const;

	/**
	 * @brief
	 *  Read this component from a YAML node.
	 * @param[in] iNode The YAML node to read.
	 */
	void deserialize(const core::Serializer& iNode);
};

}// namespace owl::scene::component
