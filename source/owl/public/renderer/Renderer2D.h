/**
 * @file Renderer2D.h
 * @author Silmaen
 * @date 18/12/2022
 * Copyright (c) 2022 All rights reserved.
 * All modification must get authorization from the author.
 */

#pragma once

#include "data/fonts/Font.h"
#include "data/fonts/TextLayout.h"
#include "math/Transform.h"
#include "renderer/Camera.h"
#include "renderer/CameraEditor.h"
#include "renderer/CameraOrtho.h"
#include "renderer/Lighting2D.h"
#include "renderer/gpu/Texture.h"

#include <array>
#include <cstdint>
#include <numbers>
#include <span>
#include <string>
#include <vector>

namespace owl::scene::component {
struct SpriteRenderer;
}// namespace owl::scene::component

namespace owl::renderer::gpu {
class StorageBuffer;
}// namespace owl::renderer::gpu


/**
 * @brief
 *  Concrete draw-type renderers organized by family.
 *
 * Each sub-namespace holds the static facade and the matching `RenderLayer`
 * adapter for one rendering family (2D batch, raycaster, future voxel, …).
 * Splitting by family keeps backend-agnostic GPU primitives (`Buffer`,
 * `Shader`, `Texture` in `owl::renderer::gpu`) separate from the
 * higher-level draw orchestration.
 */
namespace owl::renderer::draw {}

/**
 * @brief
 *  2D batch renderer family.
 *
 * Hosts `Renderer2D` (static facade for batched quads / circles / lines /
 * text) and its `RenderLayer` adapter `Renderer2DLayer`, plus the data
 * structs (`Quad2DData`, `CircleData`, `LineData`, `RectData`,
 * `PolyLineData`, `StringData`) consumed by the draw API.
 */
namespace owl::renderer {
class Renderer;
class Renderer2D;
}// namespace owl::renderer

namespace owl::renderer::utils {
struct Lighting2DState;
/**
 * @brief
 *  The current 2D lighting of a `Renderer2D` (engine internal).
 * @param[in] iRenderer The 2D renderer.
 * @return The lighting state.
 */
[[nodiscard]] OWL_API auto getLighting2DState(const Renderer2D& iRenderer) -> const Lighting2DState&;
}// namespace owl::renderer::utils

namespace owl::renderer {

/**
 * @brief
 *  Data for drawing a quad.
 */
struct OWL_API Quad2DData {
	/**
	 * @brief
	 *  Transformation of the square. Used by the shader when `worldIndex < 0`
	 *  (transient path); ignored when `worldIndex >= 0` because the shader
	 *  reads the matrix from `sceneWorlds[worldIndex]` instead.
	 */
	math::Transform transform;
	/**
	 * @brief
	 *  Slot index in the scene `worlds[]` SSBO populated by
	 *  `Scene::prepareWorldTransforms()`. `>= 0` reads `sceneWorlds[worldIndex]`;
	 *  `< 0` (the default) appends `transform` to the per-batch transient
	 *  worlds SSBO so non-entity callers (UI, gizmo, debug overlays) keep
	 *  working unchanged.
	 */
	int32_t worldIndex = -1;
	/// Colour to apply to the quad.
	math::vec4 color = math::vec4{1.f, 1.f, 1.f, 1.f};
	/// Eventually the texture of the quad (plain colour if nullptr).
	shared<gpu::Texture> texture = nullptr;
	/// Tiling factor of the texture (X and Y).
	math::vec2 tilingFactor{1.f, 1.f};
	/// Per-vertex texture coordinates. Defaults to full UV (0,0 to 1,1).
	std::array<math::vec2, 4> textureCoords = {math::vec2{0.0f, 0.0f}, math::vec2{1.0f, 0.0f}, math::vec2{1.0f, 1.0f},
											   math::vec2{0.0f, 1.0f}};
	/// unique ID for the entity.
	int entityId = -1;
	/**
	 * @brief
	 *  Sort key: primitives draw by increasing depth, then by type (quads, circles, lines, text), then in submission
	 *  order. Larger is nearer the viewer, as the view depth of the isometric layer. Default 0: type order only.
	 */
	float depth = 0.f;
	/// Tangent-space normal map lighting the quad under the 2D lights (sampled with the texture coordinates).
	shared<gpu::Texture> normalMap = nullptr;
	/// Whether the 2D lights (`setLighting`) light the quad; off for the HUD, gizmos and overlays.
	bool lit = false;
	/// Whether the quad casts 2D shadows: it is not shadowed itself.
	bool shadowCaster = false;
};

/**
 * @brief
 *  Data for drawing a circle.
 */
struct OWL_API CircleData {
	/**
	 * @brief
	 *  Transformation of the circle. Used by the shader when `worldIndex < 0`
	 *  (transient path).
	 */
	math::Transform transform;
	/**
	 * @brief
	 *  Slot index in the scene `worlds[]` SSBO. See `Quad2DData::worldIndex`
	 *  for semantics.
	 */
	int32_t worldIndex = -1;
	/// Colour to apply to the circle.
	math::vec4 color = math::vec4{1.f, 1.f, 1.f, 1.f};
	/// Thickness of the line.
	float thickness = 1.0f;
	/// Fading of the circle.
	float fade = 0.005f;
	/// Angle an arc starts at, in radians clockwise from the top of the circle.
	float arcStart = 0.f;
	/// Angle an arc covers clockwise, in radians; a turn or more draws the whole circle.
	float arcSweep = 2.f * std::numbers::pi_v<float>;
	/// unique ID for the entity.
	int entityId = -1;
	/**
	 * @brief
	 *  Sort key: primitives draw by increasing depth, then by type (quads, circles, lines, text), then in submission
	 *  order. Larger is nearer the viewer, as the view depth of the isometric layer. Default 0: type order only.
	 */
	float depth = 0.f;
};

/**
 * @brief
 *  Data for drawing a line.
 */
struct OWL_API LineData {
	/// Starting point.
	math::vec3 point1;
	/// Ending point.
	math::vec3 point2;
	/// Colour to apply to the line.
	math::vec4 color = math::vec4{1.f, 1.f, 1.f, 1.f};
	/// unique ID for the entity.
	int entityId = -1;
	/**
	 * @brief
	 *  Sort key: primitives draw by increasing depth, then by type (quads, circles, lines, text), then in submission
	 *  order. Larger is nearer the viewer, as the view depth of the isometric layer. Default 0: type order only.
	 */
	float depth = 0.f;
};

/**
 * @brief
 *  Data for drawing a rectangle.
 */
struct OWL_API RectData {
	/// Transformation of the rectangle.
	math::Transform transform;
	/// Colour to apply to the rect.
	math::vec4 color = math::vec4{1.f, 1.f, 1.f, 1.f};
	/// unique ID for the entity.
	int entityId = -1;
	/**
	 * @brief
	 *  Sort key: primitives draw by increasing depth, then by type (quads, circles, lines, text), then in submission
	 *  order. Larger is nearer the viewer, as the view depth of the isometric layer. Default 0: type order only.
	 */
	float depth = 0.f;
};

/**
 * @brief
 *  Data for drawing a polyline.
 */
struct OWL_API PolyLineData {
	/// Transformation of the rectangle.
	math::Transform transform;
	/// Set of points.
	std::vector<math::vec3> points;
	/// If the ending point connected to starting point.
	bool closed = false;
	/// Colour to apply to the rect.
	math::vec4 color = math::vec4{1.f, 1.f, 1.f, 1.f};
	/// unique ID for the entity.
	int entityId = -1;
	/**
	 * @brief
	 *  Sort key: primitives draw by increasing depth, then by type (quads, circles, lines, text), then in submission
	 *  order. Larger is nearer the viewer, as the view depth of the isometric layer. Default 0: type order only.
	 */
	float depth = 0.f;
};

/**
 * @brief
 *  How one glyph of a styled string is drawn, overriding the string (`Renderer2D::drawStyledString`).
 */
struct OWL_API GlyphStyle {
	/// Colour of the glyph.
	math::vec4 color{1.f, 1.f, 1.f, 1.f};
	/// Shear of the glyph: its top moves right by this share of its height (italic); 0 upright.
	float slant = 0.f;
	/// Dilation of the glyph in the units of the layout frame (bold), in its own colour; 0 for none.
	float bold = 0.f;
};

/**
 * @brief
 *  Data for drawing a string.
 *
 * The glyphs are laid out by `layout` in its frame (origin on the box centre, one unit per `fontSize` unit, the
 * font aspect ratio kept), then placed by `transform`: a non-uniform transform scale still stretches them.
 */
struct OWL_API StringData {
	/**
	 * @brief
	 *  Transformation of the layout frame. Used by the shader when `worldIndex < 0`
	 *  (transient path).
	 */
	math::Transform transform;
	/**
	 * @brief
	 *  Slot index in the scene `worlds[]` SSBO. See `Quad2DData::worldIndex`
	 *  for semantics.
	 */
	int32_t worldIndex = -1;
	/// Test to render
	std::string text;
	/// font to use (or default one)
	shared<data::fonts::Font> font = nullptr;
	/// Colour to render.
	math::vec4 color = math::vec4{1.f, 1.f, 1.f, 1.f};
	/// Size, alignment, wrap, fit, kerning and line spacing of the text.
	data::fonts::TextLayout layout{};
	/// unique ID for the entity.
	int entityId = -1;
	/**
	 * @brief
	 *  Sort key: primitives draw by increasing depth, then by type (quads, circles, lines, text), then in submission
	 *  order. Larger is nearer the viewer, as the view depth of the isometric layer. Default 0: type order only.
	 */
	float depth = 0.f;
	/// Colour of the outline drawn around the glyphs, in the same draw.
	math::vec4 outlineColor = math::vec4{0.f, 0.f, 0.f, 1.f};
	/// Reach of the outline outside the glyphs, in frame units (0 = no outline).
	float outlineWidth = 0.f;
	/// Colour of the box drawn behind the text (a zero alpha draws none).
	math::vec4 backgroundColor = math::vec4{0.f, 0.f, 0.f, 0.f};
	/// Margin between the text and its background box, in frame units.
	float backgroundPadding = 0.f;
};

/**
 * @brief
 *  Data for drawing a rounded box: a signed-distance rectangle with a gradient, a border, a soft shadow and an
 *  optional nine-slice texture, in one quad.
 *
 * `transform` maps the unit quad onto the box, whose size is `size` in frame units (pixels for the HUD); the other
 * lengths are in the same units, the Y axis up.
 */
struct OWL_API BoxData {
	/// Transformation of the box (the unit quad scaled to `size`).
	math::Transform transform;
	/// Size of the box in frame units.
	math::vec2 size{1.f, 1.f};
	/// Fill colour at the top edge.
	math::vec4 topColor = math::vec4{1.f, 1.f, 1.f, 1.f};
	/// Fill colour at the bottom edge.
	math::vec4 bottomColor = math::vec4{1.f, 1.f, 1.f, 1.f};
	/// Radius of the corners, clamped to half the shorter side.
	float cornerRadius = 0.f;
	/// Width of the border drawn inside the edge (0 = none).
	float borderWidth = 0.f;
	/// Colour of the border.
	math::vec4 borderColor = math::vec4{1.f, 1.f, 1.f, 1.f};
	/// Colour of the shadow drawn outside the box (a zero alpha draws none).
	math::vec4 shadowColor = math::vec4{0.f, 0.f, 0.f, 0.f};
	/// Offset of the shadow (Y up).
	math::vec2 shadowOffset{0.f, 0.f};
	/// Softness of the shadow edge.
	float shadowBlur = 0.f;
	/// Nine-slice texture multiplied with the fill (plain fill when null).
	shared<gpu::Texture> texture = nullptr;
	/// Borders of the texture kept unstretched, in frame units: left, top, right, bottom.
	math::vec4 sliceInsets{0.f, 0.f, 0.f, 0.f};
	/// The same borders as fractions of the texture: left, top, right, bottom.
	math::vec4 sliceUv{0.f, 0.f, 0.f, 0.f};
	/// Texture coordinates of the bottom-left (xy) and top-right (zw) corners of the box (a sprite-sheet frame).
	math::vec4 uvRect{0.f, 0.f, 1.f, 1.f};
	/// unique ID for the entity.
	int entityId = -1;
	/// Sort key (as the other primitives).
	float depth = 0.f;
};

/**
 * @brief
 *  Class Renderer2D.
 */
class OWL_API Renderer2D {
public:
	/**
	 * @brief
	 *  Rectangle of the target the next draws are restricted to.
	 */
	struct Scissor {
		/// Top-left corner, in pixels from the top-left of the target (Y-down).
		math::vec2ui position{0, 0};
		/// Size in pixels.
		math::vec2ui size{0, 0};
		/// Height of the target in pixels.
		uint32_t targetHeight = 0;
	};

	/**
	 * @brief
	 *  Create the renderer of an engine renderer, not initialised yet (`init`).
	 * @param[in,out] ioRenderer The engine renderer holding this one.
	 */
	explicit Renderer2D(Renderer& ioRenderer);

	Renderer2D(const Renderer2D&) = delete;

	Renderer2D(Renderer2D&&) = delete;

	auto operator=(const Renderer2D&) -> Renderer2D& = delete;

	auto operator=(Renderer2D&&) -> Renderer2D& = delete;

	~Renderer2D();

	/**
	 * @brief
	 *  Initialize the renderer.
	 */
	void init();

	/**
	 * @brief
	 *  Terminate the renderer.
	 */
	void shutdown();

	/**
	 * @brief
	 *  Begins a scene.
	 * @param[in] iCamera The camera.
	 */
	void beginScene(const Camera& iCamera);

	/**
	 * @brief
	 *  Light the quads drawn with `lit` until the next `beginScene`: the ambient, the lights and their shadow maps,
	 *  built from the occluders.
	 * @param[in] iLighting The lighting of the frame.
	 */
	void setLighting(const Lighting2D& iLighting);

	/**
	 * @brief
	 *  Turn the 2D lighting off: the next quads draw unlit (`beginScene` does it too).
	 */
	void clearLighting();

	/**
	 * @brief
	 *  Whether the quads drawn with `lit` are lit.
	 * @return True between `setLighting` and the next `clearLighting` or `beginScene`.
	 */
	[[nodiscard]] auto isLightingEnabled() -> bool;

	/**
	 * @brief
	 *  Get the view-projection of the current scene (`beginScene`).
	 * @return The view-projection.
	 */
	[[nodiscard]] auto getViewProjection() -> math::mat4;

	/**
	 * @brief
	 *  Test the primitives that follow against the depth attachment (greater, reversed-Z), without writing it: sprites
	 *  of a 3D scene hidden by the meshes drawn before them. What was queued so far is drawn first; `beginScene` turns
	 *  it off.
	 * @param[in] iEnabled Whether the depth test is on.
	 */
	void setDepthTest(bool iEnabled);

	/**
	 * @brief
	 *  Whether the primitives are tested against the depth attachment.
	 * @return True between `setDepthTest(true)` and the next `setDepthTest(false)` or `beginScene`.
	 */
	[[nodiscard]] auto isDepthTestEnabled() -> bool;

	/**
	 * @brief
	 *  Ends a scene.
	 */
	void endScene();

	/**
	 * @brief
	 *  Flush the vertex buffer.
	 */
	void flush();

	/**
	 * @brief
	 *  Restrict the draws that follow to a rectangle of the target (clipping). What was queued so far is drawn first,
	 *  with the previous rectangle; `endScene` and `beginScene` lift it.
	 * @param[in] iScissor The rectangle.
	 */
	void setScissor(const Scissor& iScissor);

	/**
	 * @brief
	 *  Draw on the whole target again. What was queued so far is drawn first, with the rectangle.
	 */
	void clearScissor();

	// Primitives
	/**
	 * @brief
	 *  Draw a line on the screen.
	 * @param[in] iLineData The data to draw the line.
	 */
	void drawLine(const LineData& iLineData);

	/**
	 * @brief
	 *  Draw a rectangle.
	 * @param[in] iRectData The data to draw the rectangle.
	 */
	void drawRect(const RectData& iRectData);

	/**
	 * @brief
	 *  Draw a polyline on the screen.
	 * @param[in] iLineData The data to draw the polyline.
	 */
	void drawPolyLine(const PolyLineData& iLineData);

	/**
	 * @brief
	 *  Draws a circle on the screen.
	 * @param[in] iCircleData Circle's properties.
	 */
	void drawCircle(const CircleData& iCircleData);

	/**
	 * @brief
	 *  Draws a Quad on the screen.
	 * @param[in] iQuadData Quad's properties.
	 */
	void drawQuad(const Quad2DData& iQuadData);

	/**
	 * @brief
	 *  Draws a string on the screen, laid out by `StringData::layout`.
	 * @param[in] iStringData String's properties.
	 */
	void drawString(const StringData& iStringData);

	/**
	 * @brief
	 *  Draws a string as `drawString`, each laid-out glyph with its own style (rich text).
	 * @param[in] iStringData String's properties.
	 * @param[in] iStyles The style of each glyph in the order `data::fonts::forEachLaidOutGlyph` lays them out; a
	 *  glyph past the end takes the string's.
	 */
	void drawStyledString(const StringData& iStringData, std::span<const GlyphStyle> iStyles);

	/**
	 * @brief
	 *  Draws a rounded box (corners, gradient, border, shadow, nine-slice) in one instanced quad.
	 * @param[in] iBoxData Box properties.
	 */
	void drawBox(const BoxData& iBoxData);

	/**
	 * @brief
	 *  Statistics.
	 */
	struct OWL_API Statistics {
		/// Amount of draw calls.
		uint32_t drawCalls = 0;
		/// Amount of quad drawn.
		uint32_t quadCount = 0;
		/// Amount of lines drawn.
		uint32_t lineCount = 0;

		/**
		 * @brief
		 *  Compute the amount of vertices.
		 * @return The total vertex count.
		 */
		[[nodiscard]] auto getTotalVertexCount() const -> uint32_t { return quadCount * 4 + lineCount * 2; }

		/**
		 * @brief
		 *  Compute the amount of indices.
		 * @return The total index count.
		 */
		[[nodiscard]] auto getTotalIndexCount() const -> uint32_t { return quadCount * 6 + lineCount * 2; }
	};

	/**
	 * @brief
	 *  Reset the statistics data.
	 */
	void resetStats();

	/**
	 * @brief
	 *  Access to stats.
	 * @return The Stats.
	 */
	auto getStats() -> Statistics;

	/**
	 * @brief
	 *  Start the next batch.
	 */
	void nextBatch();

	/**
	 * @brief
	 *  Set the scene world matrices read by the `sceneWorlds[]` binding of the
	 *  upcoming draws. An empty span reverts to the internal identity-only
	 *  fallback (which keeps the shader bindings filled when there is no
	 *  active scene).
	 *
	 * `Scene::prepareWorldTransforms()` calls this every frame with the
	 * matrices it composed on the CPU. They are copied, then uploaded once at
	 * the next `flush()`, after the batch is open (same synchronisation as the
	 * per-batch transient worlds). Each `drawQuad / drawCircle` callsite that
	 * supplies a non-negative `worldIndex` indexes into them; a negative
	 * `worldIndex` falls back to the per-batch transient buffer.
	 * @param[in] iWorlds World matrices, indexed by `Scene::getWorldIndex()`.
	 */
	void setSceneWorlds(std::span<const math::mat4> iWorlds);

private:
	friend auto utils::getLighting2DState(const Renderer2D& iRenderer) -> const utils::Lighting2DState&;
	/// State of the renderer.
	struct Data;
	/// The engine renderer holding this one.
	Renderer& m_renderer;
	/// The state (GPU resources, batches).
	uniq<Data> mp_data;

	/**
	 * @brief
	 *  Grow the scene-worlds SSBO to fit the matrices of the last `setSceneWorlds()` call. Called by `flush()`
	 *  before the batch opens, since no GPU resource is created inside a render pass.
	 * @return The replaced buffer (or nullptr), kept alive by `flush()` until the batch fence has been waited.
	 */
	auto reserveSceneWorlds() -> shared<gpu::StorageBuffer>;

	/**
	 * @brief
	 *  Combine flush and reset.
	 */
	void startBatch();
};

}// namespace owl::renderer
