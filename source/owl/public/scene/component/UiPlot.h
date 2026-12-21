/**
 * @file UiPlot.h
 * @author Silmaen
 * @date 21/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#pragma once

#include "core/Core.h"
#include "core/Serializer.h"
#include "math/vectors.h"
#include "scene/component/UiStyle.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace owl::scene::component {

/**
 * @brief
 *  A line of a `UiPlot`: its name, its look and its points.
 */
struct OWL_API UiPlotSeries {
	/// Name shown in the legend.
	std::string name;
	/// Colour of the line.
	math::vec4 color{0.4f, 0.8f, 1.f, 1.f};
	/// Thickness of the line, in reference pixels.
	float width{2.f};
	/// The points (x, y) joined in order.
	std::vector<math::vec2> points;
};

/**
 * @brief
 *  HUD widget drawing line series over axes: a background, grid lines and tick labels on both axes, the lines and a
 *  legend.
 *
 * With `autoRange` the axes follow the points (a degenerate range is widened); otherwise `xRange` and `yRange`
 * frame the plot and the lines are clipped to it. A script fills it (`ui.plot_*`), a scene may ship some series.
 * `maxPoints` keeps a series to its latest points, so a value added each frame draws a scrolling curve.
 */
struct OWL_API UiPlot {
	/// The series, drawn in order.
	std::vector<UiPlotSeries> series;
	/// Whether the axes follow the points.
	bool autoRange{true};
	/// Range of the horizontal axis when `autoRange` is off.
	math::vec2 xRange{0.f, 10.f};
	/// Range of the vertical axis when `autoRange` is off.
	math::vec2 yRange{0.f, 1.f};
	/// Number of labelled intervals of the horizontal axis.
	uint32_t xTicks{5};
	/// Number of labelled intervals of the vertical axis.
	uint32_t yTicks{4};
	/// Title of the horizontal axis; empty for none.
	std::string xLabel;
	/// Title of the vertical axis; empty for none.
	std::string yLabel;
	/// Font size of the labels, in reference pixels.
	float fontSize{12.f};
	/// Whether the grid lines are drawn.
	bool showGrid{true};
	/// Whether the legend of the series is drawn.
	bool showLegend{true};
	/// Points kept per series, the oldest dropped first; 0 keeps them all.
	uint32_t maxPoints{0};
	/// Colour of the background.
	math::vec4 backgroundColor{0.09f, 0.10f, 0.13f, 0.95f};
	/// Colour of the axes.
	math::vec4 axisColor{0.75f, 0.78f, 0.85f, 1.f};
	/// Colour of the grid lines.
	math::vec4 gridColor{1.f, 1.f, 1.f, 0.10f};
	/// Colour of the labels and of the legend texts.
	math::vec4 textColor{0.85f, 0.88f, 0.95f, 1.f};
	/// Style of the HUD theme the plot follows.
	UiStyleRef style;

	/**
	 * @brief
	 *  Add a series.
	 * @param[in] iName Name shown in the legend.
	 * @param[in] iColor Colour of the line.
	 * @return Index of the series, 0-based.
	 */
	auto addSeries(const std::string& iName, const math::vec4& iColor) -> size_t;

	/**
	 * @brief
	 *  Replace the points of a series (the oldest beyond `maxPoints` are dropped).
	 * @param[in] iSeries Index of the series, 0-based.
	 * @param[in] iPoints The points.
	 * @return False when the series does not exist.
	 */
	auto setPoints(size_t iSeries, std::vector<math::vec2> iPoints) -> bool;

	/**
	 * @brief
	 *  Append a point to a series (the oldest beyond `maxPoints` are dropped).
	 * @param[in] iSeries Index of the series, 0-based.
	 * @param[in] iPoint The point.
	 * @return False when the series does not exist.
	 */
	auto addPoint(size_t iSeries, const math::vec2& iPoint) -> bool;

	/**
	 * @brief
	 *  Ranges the axes show: those of the points with `autoRange`, else `xRange` and `yRange`; an empty or flat
	 *  range is widened so the axes always have a length.
	 * @return `{xMin, xMax, yMin, yMax}`.
	 */
	[[nodiscard]] auto getRange() const -> std::array<float, 4>;

	/**
	 * @brief
	 *  Values of the labelled ticks of an axis, evenly spaced from its minimum to its maximum.
	 * @param[in] iMin Start of the axis.
	 * @param[in] iMax End of the axis.
	 * @param[in] iIntervals Number of intervals (the ticks are one more).
	 * @return The tick values.
	 */
	[[nodiscard]] static auto getTicks(float iMin, float iMax, uint32_t iIntervals) -> std::vector<float>;

	/**
	 * @brief
	 *  Clip a segment to a rectangle.
	 * @param[in,out] ioFrom Start of the segment, moved to the border when it starts outside.
	 * @param[in,out] ioTo End of the segment, moved to the border when it ends outside.
	 * @param[in] iMin Smallest corner of the rectangle.
	 * @param[in] iMax Largest corner of the rectangle.
	 * @return False when the segment is wholly outside.
	 */
	static auto clipSegment(math::vec2& ioFrom, math::vec2& ioTo, const math::vec2& iMin, const math::vec2& iMax)
			-> bool;

	/**
	 * @brief
	 *  Name of the component in the editor.
	 * @return The name.
	 */
	static auto name() noexcept -> const char* { return "UI Plot"; }

	/**
	 * @brief
	 *  Key of the component in the scene file.
	 * @return The key.
	 */
	static auto key() noexcept -> const char* { return "UiPlot"; }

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
