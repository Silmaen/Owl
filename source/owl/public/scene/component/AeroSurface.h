/**
 * @file AeroSurface.h
 * @author Silmaen
 * @date 01/01/2027
 * Copyright (c) 2027 All rights reserved.
 * All modification must get authorization from the author.
 */

#pragma once

#include "core/Core.h"
#include "core/Serializer.h"
#include "math/Curve.h"
#include "math/vectors.h"

namespace owl::scene::component {

/**
 * @brief
 *  The forces of the air on one part of an assembly, or on a lone body: drag and lift, by angle and by Mach number.
 *
 * At each physics step in an `Atmosphere`, the drag is the dynamic pressure times the area the part shows to the wind
 * (`PhysicCommand::readExposedAreas`: nothing behind a shield) times `drag` and its curves; the lift is the dynamic
 * pressure times `liftArea`, the share of the part that is not hidden, `lift` and its curves, across the wind towards
 * the side of `normal`. Both act at `centre`, with the velocity of the assembly there, so a fin far from the centre of
 * mass turns the craft into the wind and damps its turns. It adds to the `dragArea` of the body.
 */
struct OWL_API AeroSurface {
	/// Whether the air pushes the part.
	bool enabled = true;
	/// Drag coefficient of the area shown to the wind.
	float drag = 1.f;
	/// Lift coefficient, 0 for a part without lift.
	float lift = 0.f;
	/// Reference area of the lift, in square metres: the plan area of a wing.
	float liftArea = 1.f;
	/// Up side of the surface, in the frame of the part: the angle of attack is from the wind to its plane.
	math::vec3f normal{0.f, 1.f, 0.f};
	/// Centre of pressure, in the frame of the part.
	math::vec3f centre{0.f, 0.f, 0.f};
	/// Factor of `drag` by angle of attack, in degrees from -90 to 90; empty for 1.
	math::Curve dragByAngle;
	/// Factor of `lift` by angle of attack, in degrees from -90 to 90; empty for a flat plate, `sin(2 angle)`.
	math::Curve liftByAngle;
	/// Factor of `drag` by Mach number; empty for 1.
	math::Curve dragByMach;
	/// Factor of `lift` by Mach number; empty for 1.
	math::Curve liftByMach;

	/**
	 * @brief
	 *  Drag coefficient for an angle and a speed.
	 * @param[in] iAngle Angle of attack, in degrees from -90 to 90: positive when the air comes from below `normal`.
	 * @param[in] iMach Mach number.
	 * @return The coefficient, never negative.
	 */
	[[nodiscard]] auto getDragCoefficient(float iAngle, float iMach) const -> float;

	/**
	 * @brief
	 *  Lift coefficient for an angle and a speed.
	 * @param[in] iAngle Angle of attack, in degrees from -90 to 90: positive when the air comes from below `normal`.
	 * @param[in] iMach Mach number.
	 * @return The coefficient, positive towards `normal`.
	 */
	[[nodiscard]] auto getLiftCoefficient(float iAngle, float iMach) const -> float;

	/**
	 * @brief
	 *  Get the display name for this component.
	 * @return The display name.
	 */
	static auto name() -> const char* { return "Aero Surface"; }

	/**
	 * @brief
	 *  Get the YAML key for this component.
	 * @return The YAML key.
	 */
	static auto key() -> const char* { return "AeroSurface"; }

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
