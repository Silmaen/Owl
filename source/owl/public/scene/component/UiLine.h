/**
 * @file UiLine.h
 * @author Silmaen
 * @date 30/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#pragma once

#include "core/Core.h"
#include "core/Serializer.h"
#include "core/UUID.h"
#include "math/vectors.h"
#include "scene/component/UiRect.h"
#include "scene/component/UiStyle.h"

#include <array>
#include <cstdint>
#include <optional>
#include <span>
#include <utility>
#include <vector>

namespace owl::scene::component {

/**
 * @brief
 *  One end of a `UiLine`: its own point, or attached to another widget or to an entity of the world.
 */
struct OWL_API UiLineEnd {
	/// What the end is attached to.
	enum struct Attach : uint8_t {
		None,///< The first or last point of the line.
		Widget,///< A point of the rectangle of another widget, as the HUD lays it out.
		Entity,///< A point of an entity of the world, where the frame draws it (as a `UiRect` follow).
	};
	/// What the end is attached to.
	Attach attach = Attach::None;
	/// The widget or the entity.
	core::UUID target{0};
	/// Normalised point of the rectangle of the widget ((0, 0) top-left, (1, 1) bottom-right).
	math::vec2 anchor{0.5f, 0.5f};
	/// Point in the frame of the entity.
	math::vec3 offset{0.f, 0.f, 0.f};

	/**
	 * @brief
	 *  Check whether the end is attached.
	 * @return True for a widget or an entity.
	 */
	[[nodiscard]] auto isAttached() const -> bool { return attach != Attach::None; }
};

/**
 * @brief
 *  HUD widget drawing a polyline: links between widgets, a leader line from a window to a part of a vessel, arrows.
 *
 * The points are in reference pixels from the top-left corner of the `UiRect` of the widget (or fractions of its size
 * with `normalized`), so the line moves, scales and turns with it. Either end may attach to another widget or to an
 * entity of the world: it then replaces the first or the last point (or is added when there are fewer than two), and
 * follows its target every frame without a script. A line whose attached end cannot be placed (a hidden widget, an
 * entity behind the camera) is not drawn.
 */
struct OWL_API UiLine {
	/// Points of the line, in reference pixels from the top-left of the rectangle (fractions with `normalized`).
	std::vector<math::vec2> points;
	/// Whether the points are fractions of the size of the rectangle ((1, 1) its bottom-right corner).
	bool normalized = false;
	/// Thickness, in reference pixels.
	float width = 2.f;
	/// Colour of the line and of its arrow heads.
	math::vec4 color{0.85f, 0.9f, 1.f, 1.f};
	/// Whether the last point joins the first.
	bool closed = false;
	/// Length of a dash, in reference pixels; 0 draws a solid line.
	float dashLength = 0.f;
	/// Length of the gap between two dashes, in reference pixels.
	float gapLength = 4.f;
	/// Whether an arrow head is drawn at the first point.
	bool startArrow = false;
	/// Whether an arrow head is drawn at the last point.
	bool endArrow = false;
	/// Length of an arrow head, in reference pixels.
	float arrowSize = 10.f;
	/// The first end.
	UiLineEnd start;
	/// The last end.
	UiLineEnd end;
	/// Style of the HUD theme the line follows (its accent colour).
	UiStyleRef style;

	/**
	 * @brief
	 *  The points of the line through its rectangle.
	 * @param[in] iBounds Rectangle of the widget, in screen pixels.
	 * @param[in] iScale Screen pixels per reference pixel.
	 * @return The points in screen pixels, before any turn of the widget.
	 */
	[[nodiscard]] auto getPoints(const UiRect::Bounds& iBounds, float iScale) const -> std::vector<math::vec2>;

	/**
	 * @brief
	 *  Put the attached ends in a path: each replaces the first or the last point, or is added when the path has fewer
	 *  than two.
	 * @param[in,out] ioPath The points of the line, in screen pixels.
	 * @param[in] iStart Screen point of the first end, nothing when it is not attached.
	 * @param[in] iEnd Screen point of the last end, nothing when it is not attached.
	 */
	static void attachEnds(std::vector<math::vec2>& ioPath, const std::optional<math::vec2>& iStart,
						   const std::optional<math::vec2>& iEnd);

	/**
	 * @brief
	 *  The segments drawn along a path: the whole segments, or the dashes cut along its length.
	 * @param[in] iPath The points.
	 * @param[in] iClosed Whether the last point joins the first.
	 * @param[in] iDash Length of a dash (0: solid).
	 * @param[in] iGap Length of a gap.
	 * @return The segments, from and to.
	 */
	[[nodiscard]] static auto getSegments(std::span<const math::vec2> iPath, bool iClosed, float iDash, float iGap)
			-> std::vector<std::pair<math::vec2, math::vec2>>;

	/**
	 * @brief
	 *  The two barbs of an arrow head at a tip, pointing away from a point before it.
	 * @param[in] iTip The tip.
	 * @param[in] iFrom A point before the tip on the line.
	 * @param[in] iSize Length of the barbs.
	 * @return The far ends of the barbs (the tip itself when the line has no length there).
	 */
	[[nodiscard]] static auto getArrowBarbs(const math::vec2& iTip, const math::vec2& iFrom, float iSize)
			-> std::array<math::vec2, 2>;

	/**
	 * @brief
	 *  Name of the component in the editor.
	 * @return The name.
	 */
	static auto name() noexcept -> const char* { return "UI Line"; }

	/**
	 * @brief
	 *  Key of the component in the scene file.
	 * @return The key.
	 */
	static auto key() noexcept -> const char* { return "UiLine"; }

	/**
	 * @brief
	 *  Write the component.
	 * @param[in] iOut The serializer.
	 */
	void serialize(const core::Serializer& iOut) const;

	/**
	 * @brief
	 *  Read the component.
	 * @param[in] iNode The serializer.
	 */
	void deserialize(const core::Serializer& iNode);
};

}// namespace owl::scene::component
