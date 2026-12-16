/**
 * @file CanvasView.h
 * @author Silmaen
 * @date 15/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#pragma once

#include <algorithm>
#include <array>
#include <cmath>

namespace owl::gui::widgets {

/**
 * @brief
 *  Pan and zoom of a node canvas: the transform between the canvas space of the nodes and the screen, shared by every
 *  graph editor.
 *
 * A canvas point `p` is drawn at `origin + (p + offset) * zoom`, `origin` being the top-left corner of the canvas
 * window on the screen.
 */
struct CanvasView {
	/// Smallest zoom the wheel reaches.
	static constexpr float minZoom = 0.25f;
	/// Largest zoom the wheel reaches.
	static constexpr float maxZoom = 2.f;
	/// Smallest zoom a fit to content picks.
	static constexpr float minFitZoom = 0.4f;
	/// Largest zoom a fit to content picks: a small graph is not magnified.
	static constexpr float maxFitZoom = 1.f;
	/// Empty space around the content of a fit, in canvas units.
	static constexpr float fitMargin = 60.f;
	/// Zoom factor of one wheel notch.
	static constexpr float wheelStep = 1.15f;

	/// Canvas position of the top-left corner of the window.
	std::array<float, 2> offset{40.f, 40.f};
	/// Screen pixels per canvas unit.
	float zoom{1.f};

	/**
	 * @brief
	 *  Canvas position under a screen point.
	 * @param[in] iOrigin Screen position of the top-left corner of the canvas window.
	 * @param[in] iScreen Screen point.
	 * @return The canvas position.
	 */
	[[nodiscard]] auto toCanvas(const std::array<float, 2>& iOrigin, const std::array<float, 2>& iScreen) const
			-> std::array<float, 2> {
		return {(iScreen[0] - iOrigin[0]) / zoom - offset[0], (iScreen[1] - iOrigin[1]) / zoom - offset[1]};
	}

	/**
	 * @brief
	 *  Screen position of a canvas point.
	 * @param[in] iOrigin Screen position of the top-left corner of the canvas window.
	 * @param[in] iCanvas Canvas point.
	 * @return The screen position.
	 */
	[[nodiscard]] auto toScreen(const std::array<float, 2>& iOrigin, const std::array<float, 2>& iCanvas) const
			-> std::array<float, 2> {
		return {iOrigin[0] + (iCanvas[0] + offset[0]) * zoom, iOrigin[1] + (iCanvas[1] + offset[1]) * zoom};
	}

	/**
	 * @brief
	 *  Zoom with the wheel, the canvas point under the cursor staying under it.
	 * @param[in] iOrigin Screen position of the top-left corner of the canvas window.
	 * @param[in] iCursor Screen position of the cursor.
	 * @param[in] iWheel Wheel notches, positive to zoom in.
	 */
	void zoomAt(const std::array<float, 2>& iOrigin, const std::array<float, 2>& iCursor, const float iWheel) {
		const auto anchor = toCanvas(iOrigin, iCursor);
		zoom = std::clamp(zoom * std::pow(wheelStep, iWheel), minZoom, maxZoom);
		offset = {(iCursor[0] - iOrigin[0]) / zoom - anchor[0], (iCursor[1] - iOrigin[1]) / zoom - anchor[1]};
	}

	/**
	 * @brief
	 *  Move the view with the mouse.
	 * @param[in] iDelta Mouse movement on the screen, in pixels.
	 */
	void pan(const std::array<float, 2>& iDelta) {
		offset[0] += iDelta[0] / zoom;
		offset[1] += iDelta[1] / zoom;
	}

	/**
	 * @brief
	 *  Centre the window on a box, keeping the zoom.
	 * @param[in] iBox Box in canvas units: left, top, right, bottom.
	 * @param[in] iSize Size of the canvas window in pixels.
	 */
	void centerOn(const std::array<float, 4>& iBox, const std::array<float, 2>& iSize) {
		offset = {iSize[0] * 0.5f / zoom - (iBox[0] + iBox[2]) * 0.5f,
				  iSize[1] * 0.5f / zoom - (iBox[1] + iBox[3]) * 0.5f};
	}

	/**
	 * @brief
	 *  Show a box whole, with a margin, without magnifying it.
	 * @param[in] iBounds Box in canvas units: left, top, right, bottom.
	 * @param[in] iSize Size of the canvas window in pixels.
	 */
	void fitTo(const std::array<float, 4>& iBounds, const std::array<float, 2>& iSize) {
		const float width = iBounds[2] - iBounds[0] + 2.f * fitMargin;
		const float height = iBounds[3] - iBounds[1] + 2.f * fitMargin;
		zoom = std::clamp(std::min(iSize[0] / width, iSize[1] / height), minFitZoom, maxFitZoom);
		centerOn(iBounds, iSize);
	}
};

}// namespace owl::gui::widgets
