/**
 * @file PolylinePass.h
 * @author Silmaen
 * @date 13/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */
#pragma once

#include "core/Core.h"
#include "math/matrices.h"
#include "math/vectors.h"
#include "renderer/ClipSpace.h"
#include "renderer/RendererMesh.h"
#include "renderer/gpu/DrawData.h"
#include "renderer/gpu/StorageBuffer.h"
#include "renderer/gpu/UniformBuffer.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace owl::renderer::gpu {
class RenderDevice;
}// namespace owl::renderer::gpu

namespace owl::renderer::utils {

/**
 * @brief
 *  The polylines of a 3D layer: queued between `begin` and `flush`, their points made camera-relative in double
 *  precision, drawn as camera-facing ribbons (`shaders/polyline/polyline.slang`), one instanced draw per line.
 *
 * Every point of the frame goes into one storage buffer uploaded at `flush`; the staging and the queue keep their
 * capacity from a frame to the next, so a line of constant length allocates nothing once warmed up.
 */
class PolylinePass final {
public:
	/**
	 * @brief
	 *  Create the draw, the uniforms and the descriptor block (nothing on the Null backend).
	 * @param[in,out] ioDevice The render device.
	 */
	OWL_API void init(gpu::RenderDevice& ioDevice);

	/**
	 * @brief
	 *  Release the GPU resources.
	 */
	OWL_API void shutdown();

	/**
	 * @brief
	 *  Start a frame: forget the lines of the previous one and keep the camera.
	 * @param[in] iProjection Projection of the camera (NDC Y up).
	 * @param[in] iView View of the camera.
	 * @param[in] iClipSpace Clip space of the device the lines are drawn on.
	 */
	OWL_API void begin(const math::mat4& iProjection, const math::mat4& iView,
					   ClipSpace iClipSpace = ClipSpace::OpenGl);

	/**
	 * @brief
	 *  Queue a line.
	 * @param[in] iPoints The points (see `PolylineDrawSettings` for their space).
	 * @param[in] iSettings How the line is drawn.
	 * @return True when the line was queued (two points or more); without GPU resources (Null backend) it is queued and
	 *  never drawn.
	 */
	OWL_API auto push(std::span<const math::vec3d> iPoints, const PolylineDrawSettings& iSettings) -> bool;

	/**
	 * @brief
	 *  Upload the points of the frame and draw every queued line, depth tested without writing the depth.
	 * @param[in] iExposure Exposure of the camera, multiplying the emissive luminance.
	 */
	OWL_API void flush(float iExposure);

	/**
	 * @brief
	 *  Number of lines drawn by the last `flush`.
	 * @return The count.
	 */
	[[nodiscard]] auto getDrawnCount() const -> uint32_t { return m_drawn; }

	/**
	 * @brief
	 *  The points queued since `begin`, camera-relative, each line padded with its neighbours.
	 * @return The staged points.
	 */
	[[nodiscard]] auto getStagedPoints() const -> std::span<const math::vec4> { return m_points; }

	/**
	 * @brief
	 *  Number of lines queued since `begin`.
	 * @return The count.
	 */
	[[nodiscard]] auto getQueuedCount() const -> size_t { return m_lines.size(); }

	/**
	 * @brief
	 *  The matrix the lines are drawn with: the projection times the view rotation, in the clip space of the device.
	 * @return The view projection.
	 */
	[[nodiscard]] auto getViewProjection() const -> const math::mat4& { return m_viewProjection; }

private:
	/**
	 * @brief
	 *  Write the distance along a line, in periods of its dashes, in the `w` of its staged points.
	 * @param[in] iFirst First padded point of the line.
	 * @param[in] iCount Number of points its segments join.
	 * @param[in] iPeriod Length of a dash and its gap: world units, or pixels.
	 * @param[in] iViewportHeight Height of the target when the period is in pixels, 0 for world units.
	 */
	void measureDashes(uint32_t iFirst, uint32_t iCount, float iPeriod, float iViewportHeight);

	/// A queued line.
	struct Line {
		/// First padded point in `m_points`.
		uint32_t first = 0;
		/// Number of segments.
		uint32_t segments = 0;
		/// Colour, sRGB.
		math::vec4 color{1.f, 1.f, 1.f, 1.f};
		/// Width, in world units or in pixels.
		float width = 0.f;
		/// World size of a pixel at unit depth, 0 when the viewport is unknown (no antialiased edge).
		float pixelScale = 0.f;
		/// The width is in pixels.
		bool screenWidth = false;
		/// Emissive luminance, in nits.
		float emissive = 0.f;
		/// Share of a dash in a period of dash and gap; 1 for a solid line.
		float dashShare = 1.f;
		/// Entity id written for the picking.
		int32_t entityId = -1;
	};
	/// The uniform block of a draw (std140).
	struct Params {
		/// Projection times the view rotation.
		math::mat4 viewProjection = math::identity<float, 4>();
		/// Colour, sRGB.
		math::vec4 color{1.f, 1.f, 1.f, 1.f};
		/// View direction, w 1 for a perspective camera.
		math::vec4 forward{0.f, 0.f, -1.f, 1.f};
		/// Width, pixel size, pre-exposed emissive, linear target flag.
		math::vec4 params{0.f, 0.f, 0.f, 0.f};
		/// First point, entity id, width in pixels flag, dash share in 65536ths (0: solid).
		std::array<int32_t, 4> ids{0, -1, 0, 0};
	};
	/// The device, null before `init`.
	gpu::RenderDevice* mp_device = nullptr;
	/// The quad of a segment.
	shared<gpu::DrawData> m_draw;
	/// The uniforms of a draw.
	shared<gpu::UniformBuffer> m_uniforms;
	/// The points of the frame.
	shared<gpu::StorageBuffer> m_pointBuffer;
	/// Capacity of `m_pointBuffer`, in points.
	uint32_t m_pointCapacity = 0;
	/// Staging of the points of the frame (camera-relative, padded).
	std::vector<math::vec4> m_points;
	/// Lines of the frame.
	std::vector<Line> m_lines;
	/// Projection times the view rotation of the frame.
	math::mat4 m_viewProjection = math::identity<float, 4>();
	/// Camera position, in the float space of the scene.
	math::vec3d m_eye{0.0, 0.0, 0.0};
	/// View direction.
	math::vec3 m_forward{0.f, 0.f, -1.f};
	/// Vertical scale of the projection (`|proj(1, 1)|`).
	float m_projectionScale = 1.f;
	/// Width of the target over its height, read from the projection.
	float m_aspect = 1.f;
	/// Whether the camera has a perspective projection.
	bool m_perspective = true;
	/// Lines drawn by the last flush.
	uint32_t m_drawn = 0;
};

}// namespace owl::renderer::utils
