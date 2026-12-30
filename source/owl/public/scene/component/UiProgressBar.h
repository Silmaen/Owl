/**
 * @file UiProgressBar.h
 * @author Silmaen
 * @date 10/04/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#pragma once

#include "core/Serializer.h"
#include "math/vectors.h"
#include "scene/component/UiStyle.h"

#include <cstdint>

namespace owl::scene::component {
/**
 * @brief
 *  UI progress bar widget component.
 *
 * Displays a value between 0 and 1 as a bar filled from one of its sides, or as an arc filled along a dial.
 */
struct OWL_API UiProgressBar {
	/// How the value is drawn.
	enum struct Shape : uint8_t {
		Bar,///< The rectangle, filled from a side.
		Radial,///< An arc of the largest circle in the rectangle, filled from its start angle; the box does not apply.
	};
	/// The way a bar fills.
	enum struct Direction : uint8_t {
		Right,///< From the left side to the right.
		Left,///< From the right side to the left.
		Up,///< From the bottom to the top.
		Down,///< From the top to the bottom.
	};
	/// Current progress value (0..1).
	float value = 0.5f;
	/// Background colour.
	math::vec4 backgroundColor{0.2f, 0.2f, 0.2f, 1.f};
	/// Fill colour.
	math::vec4 fillColor{0.3f, 0.7f, 0.3f, 1.f};
	/// Shape of the gauge.
	Shape shape = Shape::Bar;
	/// The way a bar fills.
	Direction direction = Direction::Right;
	/// Angle of an empty radial gauge, in degrees clockwise from the top.
	float startAngle = -135.f;
	/// Angle of a full radial gauge; less than `startAngle` fills anticlockwise, 360 degrees apart make a ring.
	float endAngle = 135.f;
	/// Radius of the hole of a radial gauge, as a share of its radius (0: a pie).
	float innerRadius = 0.75f;
	/// Look of the box: rounded corners, gradient, border, shadow, nine-slice texture.
	UiBox box;
	/// Style of the HUD theme the widget follows.
	UiStyleRef style;

	/**
	 * @brief
	 *  Get the class title.
	 * @return The display name of the component.
	 */
	static auto name() noexcept -> const char* { return "UI Progress Bar"; }

	/**
	 * @brief
	 *  Get the YAML key.
	 * @return The YAML serialization key.
	 */
	static auto key() noexcept -> const char* { return "UiProgressBar"; }

	/**
	 * @brief
	 *  Write this component to a YAML context.
	 * @param[in] iOut The serializer used as output.
	 */
	void serialize(const core::Serializer& iOut) const;

	/**
	 * @brief
	 *  Read this component from YAML node.
	 * @param[in] iNode The serializer wrapping the source YAML node.
	 */
	void deserialize(const core::Serializer& iNode);
};

}// namespace owl::scene::component
