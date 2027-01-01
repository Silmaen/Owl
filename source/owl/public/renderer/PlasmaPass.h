/**
 * @file PlasmaPass.h
 * @author Silmaen
 * @date 01/01/2027
 * Copyright (c) 2027 All rights reserved.
 * All modification must get authorization from the author.
 */

#pragma once

#include "core/Core.h"
#include "gpu/Texture.h"
#include "math/box.h"
#include "math/matrices.h"
#include "math/matrixCreation.h"
#include "math/vectors.h"
#include "renderer/Camera.h"

#include <cstdint>
#include <optional>

namespace owl::renderer {
class Renderer;

/// Plasma glows drawn in one view at most; the ones that show the most win.
constexpr uint32_t g_maxPlasmas = 4;

/**
 * @brief
 *  How the glow of a craft in a hot flow looks. Lengths are in sizes of the craft across the flow.
 */
struct OWL_API PlasmaLook {
	/// Colour of the layer ahead of the craft, sRGB as authored.
	math::vec3 frontColor{1.f, 0.55f, 0.3f};
	/// Colour the wake turns to, sRGB as authored.
	math::vec3 wakeColor{1.f, 0.3f, 0.45f};
	/// Distance of the bright layer ahead of the surface facing the flow.
	float standoff = 0.12f;
	/// Length of the wake behind the craft.
	float wakeLength = 6.f;
	/// Share of the glow broken into streaks carried by the flow, from 0 (smooth) to 1.
	float turbulence = 0.5f;
};

/**
 * @brief
 *  The frame of a flow around a craft: its axes, and the box of the craft along them.
 *
 * Flow coordinates are in sizes of the craft: X and Y across the flow from the middle of the craft, Z along it from the
 * foremost point of the craft.
 */
struct OWL_API PlasmaFlow {
	/// First axis across the flow, a unit vector in world space.
	math::vec3 right{1.f, 0.f, 0.f};
	/// Second axis across the flow, a unit vector in world space.
	math::vec3 up{0.f, 1.f, 0.f};
	/// Direction the air goes, a unit vector in world space.
	math::vec3 along{0.f, 0.f, 1.f};
	/// World position of the middle of the craft across the flow, at its foremost point.
	math::vec3 origin{0.f, 0.f, 0.f};
	/// Size of the craft across the flow: the geometric mean of its two half extents, in world units.
	float size = 1.f;
	/// Half width of the square mapped across the flow, in sizes.
	float halfWidth = 1.7f;
	/// Length of the craft along the flow, in sizes.
	float length = 1.f;

	/**
	 * @brief
	 *  The axes of the flow as a matrix taking a world point to (right, up, along), without translation: the boxes of
	 *  the meshes of the craft go through it before `place`.
	 * @return The matrix.
	 */
	[[nodiscard]] auto getAxes() const -> math::mat4;

	/**
	 * @brief
	 *  Put the frame around the craft.
	 * @param[in] iBounds The box of the craft along the axes, from `getAxes`.
	 */
	void place(const math::box3f& iBounds);

	/**
	 * @brief
	 *  The matrix taking a point to the flow coordinates.
	 * @param[in] iEye World position the points are relative to.
	 * @return The matrix.
	 */
	[[nodiscard]] auto toFlow(const math::vec3& iEye) const -> math::mat4;

	/**
	 * @brief
	 *  The box the glow fills, in flow coordinates.
	 * @param[in] iLook The look of the glow.
	 * @return The box.
	 */
	[[nodiscard]] auto getBox(const PlasmaLook& iLook) const -> math::box3f;

	/**
	 * @brief
	 *  The orthographic camera that sees the craft as the flow does.
	 * @return The camera.
	 */
	[[nodiscard]] auto getCamera() const -> Camera;
};

/**
 * @brief
 *  The axes of a flow: the two across it follow the craft, so that they turn with it and never jump on their own.
 * @param[in] iAlong Direction the air goes, in world space; not zero.
 * @param[in] iCraft World matrix of the craft.
 * @return The flow, its box not placed.
 */
[[nodiscard]] OWL_API auto makePlasmaFlow(const math::vec3& iAlong, const math::mat4& iCraft) -> PlasmaFlow;

/**
 * @brief
 *  The rectangle of the screen a box covers.
 * @param[in] iToClip Matrix from the space of the box to the clip space.
 * @param[in] iBox The box.
 * @return The normalised device bounds (x and y of the low corner, then of the high one), the whole screen when the box
 *  reaches behind the eye; none when it is out of the screen.
 */
[[nodiscard]] OWL_API auto coverOfBox(const math::mat4& iToClip, const math::box3f& iBox) -> std::optional<math::vec4>;

/**
 * @brief
 *  Draws the glow of a craft entering an atmosphere (`PlasmaGlow` components) from the shape of the craft: the bright
 *  layer ahead of what faces the flow, and the wake behind.
 *
 * The caller draws the craft seen along the flow into a depth map (`PlasmaFlow::getCamera`). `gather` and `spread` turn
 * it into the shape of the flow: for each place across it, where the layer stands, how much it leans, and how far the
 * outline of the craft is. `flush` marches the view rays through that shape and adds the light over the scene, up to
 * its depth (`RendererMesh::endScene` calls it after the volumes). Nothing is created before the first glow, nor ever
 * on the Null and WebGPU backends.
 */
class OWL_API PlasmaPass final {
public:
	/**
	 * @brief
	 *  Constructor.
	 * @param[in,out] ioRenderer The engine renderer.
	 */
	explicit PlasmaPass(Renderer& ioRenderer);
	~PlasmaPass();
	PlasmaPass(const PlasmaPass&) = delete;
	PlasmaPass(PlasmaPass&&) = delete;
	auto operator=(const PlasmaPass&) -> PlasmaPass& = delete;
	auto operator=(PlasmaPass&&) -> PlasmaPass& = delete;

	/// Side of the maps across the flow, in texels.
	static constexpr uint32_t g_mapSize = 96;

	/**
	 * @brief
	 *  A glow to draw.
	 */
	struct Item {
		/// The look of the glow.
		const PlasmaLook* look = nullptr;
		/// The flow around the craft.
		const PlasmaFlow* flow = nullptr;
		/// The shape `spread` drew.
		shared<gpu::Texture2D> shape;
		/// Strength, 0 for none, 1 for a full glow.
		float strength = 1.f;
		/// Entity id written for picking.
		int32_t entityId = -1;
	};

	/**
	 * @brief
	 *  The view the glows are drawn in.
	 */
	struct View {
		/// Depth of the opaque world.
		shared<gpu::Texture2D> sceneDepth;
		/// Device view-projection of points relative to the eye.
		math::mat4 relativeViewProjection = math::identity<float, 4>();
		/// World position of the eye.
		math::vec3 eye{0.f, 0.f, 0.f};
		/// Size of the frame, in pixels.
		math::vec2ui frameSize{1, 1};
		/// Clock of the streaks, in seconds.
		float seconds = 0.f;
		/// Steps of a march, clamped to 8 to 64.
		uint32_t steps = 48;
	};

	/**
	 * @brief
	 *  Create the GPU resources when they are not there yet.
	 * @return False when the backend draws no glow.
	 */
	auto prepare() -> bool;

	/**
	 * @brief
	 *  Release the GPU resources.
	 */
	void shutdown();

	/**
	 * @brief
	 *  First half of the shape, along the rows of the map, into the bound target.
	 * @param[in] iDepth The craft seen along the flow.
	 * @param[in] iFlow The flow.
	 */
	void gather(const shared<gpu::Texture2D>& iDepth, const PlasmaFlow& iFlow);

	/**
	 * @brief
	 *  Second half of the shape, along the columns of the map, into the bound target.
	 * @param[in] iRows What `gather` drew.
	 * @param[in] iFlow The flow.
	 */
	void spread(const shared<gpu::Texture2D>& iRows, const PlasmaFlow& iFlow);

	/**
	 * @brief
	 *  Start the glows of a layer.
	 * @param[in] iView The view.
	 */
	void begin(const View& iView);

	/**
	 * @brief
	 *  Record a glow, drawn by the next `flush`; past `g_maxPlasmas` it is ignored.
	 * @param[in] iItem The glow; its look and its flow must live until the flush.
	 */
	void queue(const Item& iItem);

	/**
	 * @brief
	 *  Draw the recorded glows over the bound target and forget them.
	 */
	void flush();

private:
	/// State of the pass.
	struct Data;
	/**
	 * @brief
	 *  Draw one half of the shape.
	 * @param[in] iSource The map read.
	 * @param[in] iFlow The flow.
	 * @param[in] iStage Stage of the shader.
	 */
	void filterShape(const shared<gpu::Texture2D>& iSource, const PlasmaFlow& iFlow, int32_t iStage);

	/// The engine renderer holding this one.
	Renderer& m_renderer;
	/// The state (GPU resources, the queue), null before the first glow.
	uniq<Data> mp_data;
};

}// namespace owl::renderer
