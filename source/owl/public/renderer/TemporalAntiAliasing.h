/**
 * @file TemporalAntiAliasing.h
 * @author Silmaen
 * @date 30/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#pragma once

#include "RenderGraph.h"
#include "core/Core.h"
#include "math/matrices.h"
#include "math/matrixCreation.h"
#include "math/vectors.h"

#include <cstdint>

namespace owl::renderer {
class MotionTable;
class Renderer;

/**
 * @brief
 *  Temporal anti-aliasing of the main view: its projection is jittered by a sub-pixel offset each frame, and a resolve
 *  blends the linear scene colour with a history kept from frame to frame, reprojected by the depth. With a render
 *  scale below 1, the history at the frame size accumulates the jittered samples of the reduced layers: an upscaler.
 *  An entity that moved (`MotionTable`) is found again through its own motion, by the entity id of the pixel. What has
 *  none stands still in the world, or relative to an anchor (a craft the camera follows) through a second reprojection:
 *  such a pixel keeps the history closest to the colours of the frame around it.
 */
class OWL_API TemporalAntiAliasing final {
public:
	/**
	 * @brief
	 *  Create the pass of an engine renderer, not initialised yet (`init`).
	 * @param[in,out] ioRenderer The engine renderer holding the pass.
	 */
	explicit TemporalAntiAliasing(Renderer& ioRenderer);

	~TemporalAntiAliasing();

	TemporalAntiAliasing(const TemporalAntiAliasing&) = delete;

	TemporalAntiAliasing(TemporalAntiAliasing&&) = delete;

	auto operator=(const TemporalAntiAliasing&) -> TemporalAntiAliasing& = delete;

	auto operator=(TemporalAntiAliasing&&) -> TemporalAntiAliasing& = delete;

	/**
	 * @brief
	 *  Create the GPU resources of the resolve.
	 */
	void init();

	/**
	 * @brief
	 *  Release the GPU resources and the history.
	 */
	void shutdown();

	/// Frames of the jitter sequence before it repeats.
	static constexpr uint32_t g_jitterPhases = 8;
	/// Share of the colour of the frame in each pixel of the resolve.
	static constexpr float g_frameShare = 0.1f;
	/// Metres a camera may move in a frame, relative to the world or to its anchor, before the move can be a cut.
	static constexpr double g_cutDistance = 50.0;
	/// Change of the move of a camera, in last moves, beyond `g_cutDistance`, before it is a cut (uneven frame times).
	static constexpr double g_cutMoveRatio = 3.0;
	/// A camera turning more than this in a frame (cosine of the angle between its two forward axes) was cut.
	static constexpr float g_cutCosine = 0.5f;

	/**
	 * @brief
	 *  Value of the Halton low-discrepancy sequence.
	 * @param[in] iIndex Index in the sequence, from 1.
	 * @param[in] iBase The base, a prime number (2 or 3).
	 * @return The value, in [0, 1).
	 */
	[[nodiscard]] static auto halton(uint32_t iIndex, uint32_t iBase) -> float;

	/**
	 * @brief
	 *  Sub-pixel jitter of a frame: Halton (2, 3) over `g_jitterPhases` frames, centred on the pixel.
	 * @param[in] iFrame Index of the frame.
	 * @param[in] iSize Size of the target the 3D layers are drawn in, in pixels (the reduced one at a render scale).
	 * @return The offset in normalized device coordinates, within half a pixel of the target on each axis.
	 */
	[[nodiscard]] static auto getJitter(uint64_t iFrame, const math::vec2ui& iSize) -> math::vec2;

	/**
	 * @brief
	 *  A projection whose clip positions move by a jitter: `clip.xy += jitter * clip.w`.
	 * @param[in] iProjection The projection.
	 * @param[in] iJitter The offset, in normalized device coordinates.
	 * @return The jittered projection.
	 */
	[[nodiscard]] static auto jitterProjection(const math::mat4& iProjection, const math::vec2& iJitter) -> math::mat4;

	/**
	 * @brief
	 *  A moving body of the frame, as drawn: what stands still relative to it keeps its history.
	 */
	struct Anchor {
		/// Identifier of the body, 0 for no anchor.
		uint64_t id = 0;
		/// Position in the world, in double.
		math::vec3d position{0.0, 0.0, 0.0};
		/// Rotation in the world, without scale.
		math::mat4 rotation = math::identity<float, 4>();
	};

	/**
	 * @brief
	 *  What the resolve of a frame knows of its view.
	 */
	struct View {
		/// Projection without jitter, in the device clip space.
		math::mat4 projection = math::identity<float, 4>();
		/// View matrix of the camera.
		math::mat4 view = math::identity<float, 4>();
		/// Position of the eye in the world, in double (floating origin included).
		math::vec3d eye{0.0, 0.0, 0.0};
		/// Size of the frame, in pixels.
		math::vec2ui frameSize{0, 0};
		/// Size of the target the 3D layers are drawn in (the frame size without a render scale).
		math::vec2ui drawnSize{0, 0};
		/// Jitter of the frame in pixels of that target, along the texture coordinates of the frame.
		math::vec2 drawnJitter{0.f, 0.f};
		/// The body the camera follows.
		Anchor anchor{};
	};

	/**
	 * @brief
	 *  Which reprojections find the previous frame again.
	 */
	struct Reuse {
		/// What stands still in the world.
		bool world = false;
		/// What stands still relative to the anchor, moving in the world.
		bool anchor = false;
	};

	/**
	 * @brief
	 *  Find what the history of a view still holds of the next one, of the same frame size (the render scale may
	 *  change, the history is at the frame size): the world unless the camera jumped in it (allowing for its last move) or turned away, the anchor when it is the same body,
	 *  moved, and the camera did not jump relative to it. With neither, the view was cut.
	 * @param[in] iPrevious The view of the history.
	 * @param[in] iCurrent The view of the frame.
	 * @param[in] iLastMove Move of the eye into the view of the history, in metres.
	 * @return The reprojections that hold.
	 */
	[[nodiscard]] static auto getReuse(const View& iPrevious, const View& iCurrent,
									   const math::vec3d& iLastMove = {0.0, 0.0, 0.0}) -> Reuse;

	/**
	 * @brief
	 *  Matrix taking a device clip position of a view to the one of the same point in the view before: the camera
	 *  offset between the two comes from the eyes in double, so a shift of the floating origin does not move it.
	 * @param[in] iPrevious The view before.
	 * @param[in] iCurrent The view of the frame.
	 * @return The reprojection.
	 */
	[[nodiscard]] static auto getReprojection(const View& iPrevious, const View& iCurrent) -> math::mat4;

	/**
	 * @brief
	 *  The reprojection of what moves with the anchor: a point keeps its place relative to the anchor from a view to
	 *  the other, whatever their speed in the world. Both views hold the same anchor.
	 * @param[in] iPrevious The view before.
	 * @param[in] iCurrent The view of the frame.
	 * @return The reprojection.
	 */
	[[nodiscard]] static auto getAnchorReprojection(const View& iPrevious, const View& iCurrent) -> math::mat4;

	/**
	 * @brief
	 *  Record the resolve of a frame: blends its colour with the history and keeps the result as the next history.
	 * @param[in,out] ioGraph The render graph of the frame.
	 * @param[in] iColor The linear scene colour, jittered.
	 * @param[in] iDepth The depth of the scene (`RenderGraph::getDepth`).
	 * @param[in] iView The view of the frame.
	 * @return The resolved colour, at the frame size.
	 */
	auto recordResolve(RenderGraph& ioGraph, RenderGraph::Resource iColor, RenderGraph::Resource iDepth,
					   const View& iView) -> RenderGraph::Resource;

	/**
	 * @brief
	 *  What finds again the entities that moved.
	 */
	struct Motions {
		/// Motions of the entities of the frame, filled until the resolve runs; null without any.
		MotionTable* table = nullptr;
		/// Target of the 3D layers at a render scale, whose entity ids the composite drops; invalid without one.
		RenderGraph::Resource reduced{};
	};

	/**
	 * @brief
	 *  Record the resolve of a frame whose moving entities are found again through their own motion.
	 * @param[in,out] ioGraph The render graph of the frame.
	 * @param[in] iColor The linear scene colour, jittered.
	 * @param[in] iDepth The depth of the scene (`RenderGraph::getDepth`); the entity ids come from the same target.
	 * @param[in] iView The view of the frame.
	 * @param[in] iMotions The motions, read when the graph runs.
	 * @return The resolved colour, at the frame size.
	 */
	auto recordResolve(RenderGraph& ioGraph, RenderGraph::Resource iColor, RenderGraph::Resource iDepth,
					   const View& iView, const Motions& iMotions) -> RenderGraph::Resource;

	/**
	 * @brief
	 *  Forget the history: the next resolve starts from its frame alone.
	 */
	void resetHistory();

	/**
	 * @brief
	 *  Release the two framebuffers of the history (the option is off); the next resolve makes them again.
	 */
	void releaseHistory();

	/**
	 * @brief
	 *  Check whether the last resolve blended a history (not the first frame after a reset).
	 * @return True when it did.
	 */
	[[nodiscard]] auto isHistoryValid() const -> bool;

	/**
	 * @brief
	 *  The reprojections of the last resolve.
	 * @return The reprojections, none after a cut or a reset.
	 */
	[[nodiscard]] auto getLastReuse() const -> Reuse;

	/**
	 * @brief
	 *  Identifier of the anchor of the last resolve.
	 * @return The identifier, 0 for none.
	 */
	[[nodiscard]] auto getAnchorId() const -> uint64_t;

	/**
	 * @brief
	 *  Index of the next frame of the jitter sequence, advanced by each `recordResolve`.
	 * @return The index.
	 */
	[[nodiscard]] auto getFrameIndex() const -> uint64_t;

private:
	/// State of the pass.
	struct Data;
	/// The engine renderer holding this one.
	Renderer& m_renderer;
	/// The state (GPU resources, history).
	uniq<Data> mp_data;
};

}// namespace owl::renderer
