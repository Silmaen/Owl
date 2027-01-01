/**
 * @file HudPass.cpp
 * @author Silmaen
 * @date 15/10/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */
#include "owlpch.h"

#include "HudPass.h"
#include "math/elementaryFunctions.h"

#include "app/Application.h"
#include "app/EngineContext.h"
#include "data/fonts/RichText.h"
#include "data/fonts/TextLayout.h"
#include "renderer/CameraOrtho.h"
#include "renderer/Renderer.h"
#include "renderer/Renderer2D.h"
#include "renderer/gpu/Framebuffer.h"
#include "scene/Entity.h"
#include "scene/HudTheme.h"
#include "scene/RegistryAccess.h"
#include "scene/Scene.h"
#include "scene/component/components.h"
#include "scene/ui/HudLine.h"
#include "scene/ui/HudMarkerPlacement.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <format>
#include <numbers>
#include <optional>
#include <ranges>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace owl::scene::ui {

namespace {

// A world-space string takes its em height from the Y scale: the X scale does not squeeze the glyphs.
auto uniformTextTransform(math::Transform iTransform) -> math::Transform {
	iTransform.scale().x() = std::copysign(iTransform.scale().y(), iTransform.scale().x());
	return iTransform;
}

// The part of a bar filled from one of its sides up to a fraction, turned with it.
auto fillOf(const math::Transform& iTransform, const float iFraction,
			const component::UiProgressBar::Direction iDirection = component::UiProgressBar::Direction::Right)
		-> math::Transform {
	using Direction = component::UiProgressBar::Direction;
	const bool vertical = iDirection == Direction::Up || iDirection == Direction::Down;
	const float sign = iDirection == Direction::Right || iDirection == Direction::Up ? -1.f : 1.f;
	math::Transform fill = iTransform;
	float& extent = vertical ? fill.scale().y() : fill.scale().x();
	const float shift = sign * extent * (1.f - iFraction) * 0.5f;
	extent *= iFraction;
	const float angle = iTransform.rotation().z();
	const math::vec2 axis =
			vertical ? math::vec2{-std::sin(angle), std::cos(angle)} : math::vec2{std::cos(angle), std::sin(angle)};
	fill.translation().x() += shift * axis.x();
	fill.translation().y() += shift * axis.y();
	return fill;
}

// A rectangle of the Y-down pixel layout as a Y-up transform of the pixel camera.
auto pixelTransform(const component::UiRect::Bounds& iBounds, const float iHeight) -> math::Transform {
	const auto center = iBounds.getCenter();
	math::Transform transform;
	transform.translation() = {center.x(), iHeight - center.y(), 0.f};
	transform.scale() = {iBounds.size.x(), iBounds.size.y(), 1.f};
	return transform;
}

// The rectangle of a laid out widget as a Y-up transform of the pixel camera, turned as the widget shows on screen.
auto nodeTransform(const HudNode& iNode, const float iHeight) -> math::Transform {
	math::Transform transform = pixelTransform(iNode.bounds, iHeight);
	if (iNode.angle == 0.f && iNode.turnOffset == math::vec2{0.f, 0.f})
		return transform;
	const auto center = iNode.toScreen(iNode.bounds.getCenter());
	transform.translation() = {center.x(), iHeight - center.y(), 0.f};
	transform.rotation().z() = iNode.angle;
	return transform;
}

auto fontOrDefault(const shared<data::fonts::Font>& iFont) -> shared<data::fonts::Font> {
	if (!iFont && app::Application::instanced())
		return app::Application::get().getFontLibrary().getDefaultFont();
	return iFont;
}

// Layer of a primitive inside its window: text over circles over the other shapes, as a widget label over panels.
enum struct HudLayer : uint8_t { Shape, Circle, Text };

// Sort key of a HUD primitive: the rank of its window (a window covers those under it), then the layer.
auto hudDepth(const float iRank, const HudLayer iLayer) -> float { return iRank * 4.f + static_cast<float>(iLayer); }

// Painter's order of the shapes of a window across the quad and box buffers (design: hud-system.md#hud-themes).
class ShapeOrder {
public:
	ShapeOrder(renderer::Renderer& ioRenderer, const bool iBoxed) : mp_renderer{&ioRenderer}, m_boxed{iBoxed} {}

	// A flat shape of the canvas: a square box in a boxed canvas (an untiled quad), else a quad.
	void drawShape(renderer::Quad2DData&& ioQuad, const float iRank) {
		if (m_boxed && isUntiled(ioQuad)) {
			const auto& low = ioQuad.textureCoords[0];
			const auto& high = ioQuad.textureCoords[2];
			mp_renderer->get2D().drawBox(
					{.transform = ioQuad.transform,
					 .size = {std::abs(ioQuad.transform.scale().x()), std::abs(ioQuad.transform.scale().y())},
					 .topColor = ioQuad.color,
					 .bottomColor = ioQuad.color,
					 .texture = std::move(ioQuad.texture),
					 .uvRect = {low.x(), low.y(), high.x(), high.y()},
					 .entityId = ioQuad.entityId,
					 .depth = depth(iRank, true)});
			return;
		}
		ioQuad.depth = depth(iRank, false);
		mp_renderer->get2D().drawQuad(ioQuad);
	}

	auto depth(const float iRank, const bool iBox) -> float {
		if (iRank < m_rank || m_rank < iRank) {
			m_rank = iRank;
			m_step = 0;
			m_box = iBox;
			m_depth = hudDepth(iRank, HudLayer::Shape);
		} else if (iBox != m_box && m_step < g_maxSteps) {
			++m_step;
			m_box = iBox;
			m_depth =
					hudDepth(iRank, HudLayer::Shape) + static_cast<float>(m_step) / static_cast<float>(g_maxSteps + 1);
		}
		return m_depth;
	}

private:
	static constexpr uint32_t g_maxSteps = 1023;
	static auto isUntiled(const renderer::Quad2DData& iQuad) -> bool {
		return iQuad.normalMap == nullptr && std::abs(iQuad.tilingFactor.x() - 1.f) < 1e-6f &&
			   std::abs(iQuad.tilingFactor.y() - 1.f) < 1e-6f;
	}

	// The engine renderer drawing the shapes.
	renderer::Renderer* mp_renderer;

public:
	// The renderer the shapes are drawn with.
	[[nodiscard]] auto getRenderer() const -> renderer::Renderer& { return *mp_renderer; }

private:
	bool m_boxed = false;
	float m_rank = -1.f;
	float m_depth = 0.f;
	uint32_t m_step = 0;
	bool m_box = false;
};

// The box of a widget at `iTransform` (Y-up pixels): a flat quad for a plain box, else the rounded-box shader.
void drawStyledBox(renderer::Renderer& ioRenderer, const math::Transform& iTransform, const math::vec4& iColor,
				   const component::UiBox& iBox, const BoxPart iPart, const float iScale, const int iEntityId,
				   const float iRank, ShapeOrder& ioOrder) {
	if (iBox.isPlain()) {
		ioOrder.drawShape({.transform = iTransform, .color = iColor, .entityId = iEntityId}, iRank);
		return;
	}
	// A box read without an engine context names its texture: the renderer that draws it loads it, once.
	auto data = makeWidgetBox(iTransform, iColor, iBox, iPart, iScale,
							  iBox.texture ? nullptr : ioRenderer.getTexture(iBox.textureReference));
	if (data.plain) {
		ioOrder.drawShape({.transform = data.box.transform, .color = iColor, .entityId = iEntityId}, iRank);
		return;
	}
	data.box.entityId = iEntityId;
	data.box.depth = ioOrder.depth(iRank, true);
	ioRenderer.get2D().drawBox(data.box);
}

// Smallest em height, in screen pixels, a scale mode may shrink a HUD text to: below it the glyphs turn to mush.
constexpr float g_minTextPixels = 12.f;

// Scale of a text: the canvas scale, raised so that a shrinking scale mode keeps the text legible, never past 1.
auto legibleTextScale(const float iScale, const float iFontSize) -> float {
	if (iFontSize <= 0.f || iScale >= 1.f)
		return iScale;
	return std::max(iScale, std::min(1.f, g_minTextPixels / iFontSize));
}

// A text laid out in a rectangle of the pixel layout, its font size given in reference pixels.
void drawBoxedText(renderer::Renderer& ioRenderer, const component::UiRect::Bounds& iBox, const float iScale,
				   const float iHeight, const std::string& iText, const math::vec4& iColor, const float iFontSize,
				   const data::fonts::HorizontalAlignment iHorizontal, const int iEntityId, const float iRank) {
	math::Transform transform = pixelTransform(iBox, iHeight);
	const float scale = legibleTextScale(iScale, iFontSize);
	transform.scale() = {scale, scale, 1.f};
	ioRenderer.get2D().drawString({.transform = transform,
								   .text = iText,
								   .font = fontOrDefault(nullptr),
								   .color = iColor,
								   .layout = {.fontSize = iFontSize,
											  .boxSize = iBox.size / scale,
											  .horizontal = iHorizontal,
											  .vertical = data::fonts::VerticalAlignment::Middle},
								   .entityId = iEntityId,
								   .depth = hudDepth(iRank, HudLayer::Text)});
}

void drawWindow(renderer::Renderer& ioRenderer, const component::UiWindow& iWindow, const HudNode& iNode,
				const float iHeight, const int iEntityId, const float iRank, ShapeOrder& ioOrder) {
	const auto parts = getWindowParts(iWindow, iNode);
	const auto drawBox = [&](const component::UiRect::Bounds& iBounds, const math::vec4& iColor,
							 const BoxPart iPart) -> void {
		drawStyledBox(ioRenderer, pixelTransform(iBounds, iHeight), iColor, iWindow.box, iPart, iNode.scale, iEntityId,
					  iRank, ioOrder);
	};
	drawBox(iNode.bounds, iWindow.bodyColor, BoxPart::Whole);
	drawBox(parts.titleBar, iWindow.titleColor, BoxPart::Inner);
	const float margin = 6.f * iNode.scale;
	const component::UiRect::Bounds titleBox{
			.position = {parts.title.position.x() + margin, parts.title.position.y()},
			.size = {std::max(0.f, parts.title.size.x() - 2.f * margin), parts.title.size.y()}};
	drawBoxedText(ioRenderer, titleBox, iNode.scale, iHeight, iWindow.title, iWindow.titleTextColor,
				  iWindow.titleFontSize, data::fonts::HorizontalAlignment::Left, iEntityId, iRank);
	const auto drawMark = [&](const component::UiRect::Bounds& iButton, const std::string& iMark) -> void {
		drawBoxedText(ioRenderer, iButton, iNode.scale, iHeight, iMark, iWindow.titleTextColor,
					  iWindow.titleFontSize * 1.3f, data::fonts::HorizontalAlignment::Center, iEntityId, iRank);
	};
	const auto drawButton = [&](const component::UiRect::Bounds& iButton, const math::vec4& iColor,
								const shared<renderer::gpu::Texture2D>& iIcon, const std::string& iMark) -> void {
		if (iColor.w() > 0.f)
			drawBox(iButton, iColor, BoxPart::Inner);
		if (!iIcon) {
			drawMark(iButton, iMark);
			return;
		}
		// The icon leaves a margin of a fifth of the button on each side.
		ioOrder.drawShape(
				{.transform = pixelTransform(
						 {.position = iButton.position + iButton.size * 0.2f, .size = iButton.size * 0.6f}, iHeight),
				 .color = iWindow.titleTextColor,
				 .texture = iIcon,
				 .entityId = iEntityId},
				iRank);
	};
	using enum component::UiWindow::TitleButton;
	if (iWindow.collapsible)
		drawButton(parts.foldButton, iWindow.hoveredButton == Fold ? iWindow.foldHoverColor : iWindow.foldColor,
				   iWindow.collapsed ? iWindow.unfoldIcon : iWindow.foldIcon, iWindow.collapsed ? "+" : "-");
	// U+00D7 MULTIPLICATION SIGN, in the Latin-1 range of the default charset.
	if (iWindow.closable)
		drawButton(parts.closeButton, iWindow.hoveredButton == Close ? iWindow.closeHoverColor : iWindow.closeColor,
				   iWindow.closeIcon, "\xC3\x97");
}

// The grip of a resizable window: three dots in its corner, over the content.
void drawWindowGrip(const component::UiWindow& iWindow, const HudNode& iNode, const float iHeight, const int iEntityId,
					const float iRank, ShapeOrder& ioOrder) {
	const auto grip = getWindowParts(iWindow, iNode).grip;
	if (grip.size.x() <= 0.f)
		return;
	const float dot = std::max(1.f, grip.size.x() * 0.2f);
	const math::vec2 corner = grip.position + grip.size - math::vec2{dot, dot} * 2.f;
	for (const auto& step: {math::vec2{0.f, 0.f}, math::vec2{1.f, 0.f}, math::vec2{0.f, 1.f}})
		ioOrder.drawShape(
				{.transform = pixelTransform({.position = corner - step * (2.f * dot), .size = {dot, dot}}, iHeight),
				 .color = iWindow.titleTextColor,
				 .entityId = iEntityId},
				iRank);
}

// A gauge: a bar filled from a side, or an arc of the largest circle in its rectangle filled from its start angle.
void drawProgress(renderer::Renderer& ioRenderer, const component::UiProgressBar& iBar,
				  const math::Transform& iTransform, const float iScale, const int iEntityId, const float iRank,
				  ShapeOrder& ioOrder) {
	const float fraction = std::clamp(iBar.value, 0.f, 1.f);
	if (iBar.shape == component::UiProgressBar::Shape::Bar) {
		drawStyledBox(ioRenderer, iTransform, iBar.backgroundColor, iBar.box, BoxPart::Whole, iScale, iEntityId, iRank,
					  ioOrder);
		if (fraction > 0.f)
			drawStyledBox(ioRenderer, fillOf(iTransform, fraction, iBar.direction), iBar.fillColor, iBar.box,
						  BoxPart::Inner, iScale, iEntityId, iRank, ioOrder);
		return;
	}
	const float side = std::min(iTransform.scale().x(), iTransform.scale().y());
	if (side <= 0.f)
		return;
	math::Transform circle = iTransform;
	circle.scale() = {side, side, 1.f};
	const auto drawArc = [&](const float iSweep, const math::vec4& iColor) -> void {
		constexpr float degree = std::numbers::pi_v<float> / 180.f;
		// The edges are softened over a pixel and a half, whatever the size of the dial.
		ioRenderer.get2D().drawCircle({.transform = circle,
									   .color = iColor,
									   .thickness = 1.f - std::clamp(iBar.innerRadius, 0.f, 0.99f),
									   .fade = 3.f / side,
									   .arcStart = (iBar.startAngle + std::min(iSweep, 0.f)) * degree,
									   .arcSweep = std::abs(iSweep) * degree,
									   .entityId = iEntityId,
									   .depth = hudDepth(iRank, HudLayer::Circle)});
	};
	const float sweep = iBar.endAngle - iBar.startAngle;
	drawArc(sweep, iBar.backgroundColor);
	if (fraction > 0.f)
		drawArc(sweep * fraction, iBar.fillColor);
}

// A text with markup: each glyph styled by its run, the icons drawn in the place of theirs, the links kept for the clicks.
void drawRichText(renderer::Renderer& ioRenderer, component::UiText& ioText, const HudNode& iNode,
				  renderer::StringData ioData) {
	if (ioText.m_richSource != ioData.text) {
		ioText.m_rich = data::fonts::parseRichText(ioData.text);
		ioText.m_richSource = ioData.text;
	}
	const auto& rich = ioText.m_rich;
	ioData.text = rich.plain;
	const float scale = ioData.transform.scale().x();
	const float em = ioText.fontSize * iNode.scale / std::max(scale, 1e-6f);
	const float bold = em * 0.04f;
	std::vector<renderer::GlyphStyle> styles;
	styles.reserve(rich.plain.size());
	struct Icon {
		std::string reference;
		math::box2f box;
	};
	std::vector<Icon> icons;
	std::vector<std::pair<std::string, math::box2f>> links;
	data::fonts::forEachLaidOutGlyph(*ioData.font, rich.plain, ioData.layout,
									 [&](const data::fonts::Font::GlyphMetrics& iGlyph, const size_t iOffset) -> void {
										 const auto* span = rich.getSpanAt(iOffset);
										 renderer::GlyphStyle style{.color = ioData.color, .slant = 0.f, .bold = 0.f};
										 if (span != nullptr) {
											 if (span->color)
												 style.color = *span->color;
											 style.slant = span->italic ? 0.2f : 0.f;
											 style.bold = span->bold ? bold : 0.f;
											 if (!span->icon.empty()) {
												 style.color = {0.f, 0.f, 0.f, 0.f};
												 icons.push_back({.reference = span->icon, .box = iGlyph.quad});
											 }
											 if (!span->link.empty()) {
												 if (links.empty() || links.back().first != span->link)
													 links.emplace_back(span->link, iGlyph.quad);
												 else {
													 auto& box = links.back().second;
													 box = {{std::min(box.min().x(), iGlyph.quad.min().x()),
															 std::min(box.min().y(), iGlyph.quad.min().y())},
															{std::max(box.max().x(), iGlyph.quad.max().x()),
															 std::max(box.max().y(), iGlyph.quad.max().y())}};
												 }
											 }
										 }
										 styles.push_back(style);
									 });
	ioRenderer.get2D().drawStyledString(ioData, styles);
	const auto& frame = ioData.transform;
	const float angle = frame.rotation().z();
	const auto place = [&frame, scale, angle](const math::vec2& iPoint) -> math::vec3 {
		const float cosine = std::cos(angle);
		const float sine = std::sin(angle);
		return {frame.translation().x() + (iPoint.x() * cosine - iPoint.y() * sine) * scale,
				frame.translation().y() + (iPoint.x() * sine + iPoint.y() * cosine) * scale, frame.translation().z()};
	};
	for (const auto& [reference, box]: icons) {
		const auto texture = ioRenderer.getTexture(reference);
		if (!texture)
			continue;
		// A square of most of an em, the advance of the placeholder, centred on its ink.
		const float side = std::max({box.max().y() - box.min().y(), box.max().x() - box.min().x(), em * 0.9f});
		math::Transform quad;
		quad.translation() = place((box.min() + box.max()) * 0.5f);
		quad.rotation() = frame.rotation();
		quad.scale() = {side * scale, side * scale, 1.f};
		ioRenderer.get2D().drawQuad(
				{.transform = quad, .texture = texture, .entityId = ioData.entityId, .depth = ioData.depth});
	}
	// The layout frame has its origin at the centre of the rectangle and Y up; the HUD rectangle has Y down.
	ioText.m_links.clear();
	const math::vec2 size = iNode.bounds.size;
	for (const auto& [key, box]: links) {
		if (size.x() <= 0.f || size.y() <= 0.f)
			break;
		ioText.m_links.push_back(
				{.key = key,
				 .min = {box.min().x() * scale / size.x() + 0.5f, 0.5f - box.max().y() * scale / size.y()},
				 .max = {box.max().x() * scale / size.x() + 0.5f, 0.5f - box.min().y() * scale / size.y()}});
	}
}

void drawText(renderer::Renderer& ioRenderer, const Entity& iEntity, const HudNode& iNode,
			  const math::Transform& iTransform, const int iEntityId, const float iRank) {
	const auto& uiText = iEntity.getComponent<component::UiText>();
	shared<data::fonts::Font> font = uiText.font;
	std::string_view shown = uiText.text;
	if (const auto* context = iEntity.getScene() != nullptr ? iEntity.getScene()->getEngineContext() : nullptr;
		context != nullptr && !uiText.textKey.empty()) {
		shown = context->translate(uiText.textKey);
		if (const auto& languageFont = context->getLanguageFont();
			!languageFont.empty() && app::Application::instanced())
			font = app::Application::get().getFontLibrary().getFont(languageFont);
	}
	if (!font && app::Application::instanced())
		font = app::Application::get().getFontLibrary().getDefaultFont();
	math::Transform textTransform;
	textTransform.translation() = iTransform.translation();
	textTransform.rotation() = iTransform.rotation();
	const float scale = legibleTextScale(iNode.scale, uiText.fontSize);
	textTransform.scale() = {scale, scale, 1.f};

	renderer::StringData data{.transform = textTransform,
							  .text = std::string{shown},
							  .font = font,
							  .color = uiText.color,
							  .layout = uiText.getLayout(iNode.bounds.size / scale),
							  .entityId = iEntityId,
							  .depth = hudDepth(iRank, HudLayer::Text),
							  .outlineColor = uiText.outlineColor,
							  .outlineWidth = uiText.outlineWidth * iNode.scale / scale,
							  .backgroundColor = uiText.backgroundColor,
							  .backgroundPadding = uiText.backgroundPadding * iNode.scale / scale};
	if (!uiText.markup || !font) {
		ioRenderer.get2D().drawString(data);
		return;
	}
	drawRichText(ioRenderer, iEntity.getComponent<component::UiText>(), iNode, std::move(data));
}

void drawSlider(renderer::Renderer& ioRenderer, const component::UiSlider& iSlider, const math::Transform& iTransform,
				const float iScale, const int iEntityId, const float iRank, ShapeOrder& ioOrder) {
	drawStyledBox(ioRenderer, iTransform, iSlider.trackColor, iSlider.box, BoxPart::Whole, iScale, iEntityId, iRank,
				  ioOrder);
	const float norm = iSlider.getNormalized();
	if (norm > 0.f)
		drawStyledBox(ioRenderer, fillOf(iTransform, norm), iSlider.fillColor, iSlider.box, BoxPart::Inner, iScale,
					  iEntityId, iRank, ioOrder);
	const float width = iTransform.scale().x();
	const float height = iTransform.scale().y();
	math::Transform handle = iTransform;
	handle.scale() = {height, height, 1.f};
	handle.translation().x() = iTransform.translation().x() - width * 0.5f + norm * width;

	drawStyledBox(ioRenderer, handle, iSlider.handleColor, iSlider.box, BoxPart::NoShadow, iScale, iEntityId, iRank,
				  ioOrder);
}

// A quad of `iSize` pixels centred on a point of the Y-down layout, turned by `iAngle` (radians, Y down).
auto turnedQuad(const math::vec2& iCentre, const math::vec2& iSize, const float iAngle, const float iHeight)
		-> math::Transform {
	math::Transform transform;
	transform.translation() = {iCentre.x(), iHeight - iCentre.y(), 0.f};
	transform.rotation() = {0.f, 0.f, -iAngle};
	transform.scale() = {iSize.x(), iSize.y(), 1.f};
	return transform;
}

// A colour multiplied channel by channel by a tint.
auto tinted(const math::vec4& iColor, const math::vec4& iTint) -> math::vec4 {
	return math::vec4{iColor.x() * iTint.x(), iColor.y() * iTint.y(), iColor.z() * iTint.z(), iColor.w() * iTint.w()};
}

// A check box: its box at the left, vertically centred, then its label. A group member is a radio button in a circle.
void drawCheckbox(renderer::Renderer& ioRenderer, const component::UiCheckbox& iCheckbox, const HudNode& iNode,
				  const float iHeight, const int iEntityId, const float iRank, ShapeOrder& ioOrder) {
	const auto& bounds = iNode.bounds;
	const auto paint = [&iCheckbox](const math::vec4& iColor) -> math::vec4 {
		return iCheckbox.enabled ? iColor : tinted(iColor, iCheckbox.disabledTint);
	};
	const float side = std::min(iCheckbox.boxSize * iNode.scale, bounds.size.y());
	const component::UiRect::Bounds boxBounds{
			.position = {bounds.position.x(), bounds.position.y() + (bounds.size.y() - side) * 0.5f},
			.size = {side, side}};
	const math::vec4& idleColor = iCheckbox.hovered ? iCheckbox.hoverColor : iCheckbox.boxColor;
	const math::vec4& boxColor = iCheckbox.checked ? iCheckbox.checkedColor : idleColor;
	const math::Transform boxTransform = pixelTransform(boxBounds, iHeight);
	// A radio circle is a rounded box of the shape order, so the shapes of the canvas stack under it like a square box.
	const float scale = std::max(iNode.scale, 1e-6f);
	if (iCheckbox.group.empty())
		drawStyledBox(ioRenderer, boxTransform, paint(boxColor), iCheckbox.box, BoxPart::Whole, iNode.scale, iEntityId,
					  iRank, ioOrder);
	else {
		component::UiBox circle = iCheckbox.box;
		circle.cornerRadius = side * 0.5f / scale;
		drawStyledBox(ioRenderer, boxTransform, paint(boxColor), circle, BoxPart::Whole, iNode.scale, iEntityId, iRank,
					  ioOrder);
	}
	if (iCheckbox.checked) {
		const float markSide = side * 0.5f;
		const math::Transform markTransform = pixelTransform(
				{.position = {boxBounds.getCenter().x() - markSide * 0.5f, boxBounds.getCenter().y() - markSide * 0.5f},
				 .size = {markSide, markSide}},
				iHeight);
		if (iCheckbox.group.empty())
			ioOrder.drawShape({.transform = markTransform, .color = paint(iCheckbox.markColor), .entityId = iEntityId},
							  iRank);
		else {
			// The mark of a radio button: a plain rounded box, drawn after the circle in the same shape order.
			component::UiBox mark;
			mark.cornerRadius = markSide * 0.5f / scale;
			drawStyledBox(ioRenderer, markTransform, paint(iCheckbox.markColor), mark, BoxPart::Whole, iNode.scale,
						  iEntityId, iRank, ioOrder);
		}
	}
	const float gap = side + iCheckbox.spacing * iNode.scale;
	const component::UiRect::Bounds labelBounds{.position = {bounds.position.x() + gap, bounds.position.y()},
												.size = {std::max(0.f, bounds.size.x() - gap), bounds.size.y()}};
	drawBoxedText(ioRenderer, labelBounds, iNode.scale, iHeight, iCheckbox.label, paint(iCheckbox.textColor),
				  iCheckbox.fontSize, data::fonts::HorizontalAlignment::Left, iEntityId, iRank);
}

// A drop-down: its box, the selected text or the placeholder, and a mark pointing down at the right.
void drawDropdown(renderer::Renderer& ioRenderer, const component::UiDropdown& iDropdown, const HudNode& iNode,
				  const float iHeight, const int iEntityId, const float iRank, ShapeOrder& ioOrder) {
	constexpr float padding = 8.f;
	const auto& bounds = iNode.bounds;
	const auto paint = [&iDropdown](const math::vec4& iColor) -> math::vec4 {
		return iDropdown.enabled ? iColor : tinted(iColor, iDropdown.disabledTint);
	};
	const math::vec4& boxColor = iDropdown.hovered ? iDropdown.hoverColor : iDropdown.backgroundColor;
	drawStyledBox(ioRenderer, pixelTransform(bounds, iHeight), paint(boxColor), iDropdown.box, BoxPart::Whole,
				  iNode.scale, iEntityId, iRank, ioOrder);
	const auto selected = static_cast<size_t>(std::max(0, iDropdown.selectedIndex));
	const bool hasSelection = iDropdown.selectedIndex >= 0 && selected < iDropdown.options.size();
	const std::string& text = hasSelection ? iDropdown.options[selected] : iDropdown.placeholder;
	const float side = bounds.size.y() * 0.3f;
	const float edge = padding * iNode.scale;
	const math::vec2 centre{bounds.position.x() + bounds.size.x() - edge - side * 0.5f,
							bounds.position.y() + bounds.size.y() * 0.5f};
	// The two arms of the mark meet at the bottom: a left arm turned down-right and a right arm turned down-left.
	const float arm = side * 0.25f;
	const math::vec2 thickness{2.f * iNode.scale, side * 0.7f};
	const math::vec4 markColor = paint(iDropdown.textColor);
	constexpr float quarterTurn = std::numbers::pi_v<float> / 4.f;
	const math::vec2 leftCentre{centre.x() - arm, centre.y() - arm};
	const math::vec2 rightCentre{centre.x() + arm, centre.y() - arm};
	ioOrder.drawShape({.transform = turnedQuad(leftCentre, thickness, -quarterTurn, iHeight),
					   .color = markColor,
					   .entityId = iEntityId},
					  iRank);
	ioOrder.drawShape({.transform = turnedQuad(rightCentre, thickness, quarterTurn, iHeight),
					   .color = markColor,
					   .entityId = iEntityId},
					  iRank);
	const float textWidth = std::max(0.f, bounds.size.x() - 2.f * edge - side);
	const component::UiRect::Bounds textBounds{.position = {bounds.position.x() + edge, bounds.position.y()},
											   .size = {textWidth, bounds.size.y()}};
	drawBoxedText(ioRenderer, textBounds, iNode.scale, iHeight, text, paint(iDropdown.textColor), iDropdown.fontSize,
				  data::fonts::HorizontalAlignment::Left, iEntityId, iRank);
}

// One bar: its track and, when the content overflows, its thumb.
void drawBar(const component::UiRect::Bounds& iTrack, const component::UiRect::Bounds& iThumb, const HudScroll& iScroll,
			 const float iHeight, const int iEntityId, const float iRank, ShapeOrder& ioOrder) {
	if (iTrack.size.x() <= 0.f || iTrack.size.y() <= 0.f)
		return;
	ioOrder.drawShape(
			{.transform = pixelTransform(iTrack, iHeight), .color = iScroll.trackColor, .entityId = iEntityId}, iRank);
	ioOrder.drawShape(
			{.transform = pixelTransform(iThumb, iHeight), .color = iScroll.thumbColor, .entityId = iEntityId}, iRank);
}

void drawScrollBars(const HudScroll& iScroll, const float iHeight, const int iEntityId, const float iRank,
					ShapeOrder& ioOrder) {
	const auto& geometry = iScroll.geometry;
	if (geometry.verticalBar)
		drawBar(geometry.verticalTrack, iScroll.verticalThumb(), iScroll, iHeight, iEntityId, iRank, ioOrder);
	if (geometry.horizontalBar)
		drawBar(geometry.horizontalTrack, iScroll.horizontalThumb(), iScroll, iHeight, iEntityId, iRank, ioOrder);
}

// Room a row of a tree takes before its text: the indent of its depth and the arrow slot.
auto treeLevelWidth(const component::UiTree& iTree, const size_t iRow, const float iScale) -> float {
	const auto node = iTree.nodeOfRow(iRow);
	const float depth = node ? static_cast<float>(std::max(0, iTree.nodes[*node].depth)) : 0.f;
	return (depth * iTree.indent + component::UiTree::arrowWidth) * iScale;
}

// The background and the texts of the rows in view; the others are never touched.
void drawListRow(renderer::Renderer& ioRenderer, const component::UiList& iList, const component::UiTable* ipTable,
				 const component::UiTree* ipTree, const size_t iRow, const component::UiRect::Bounds& iRowBox,
				 const float iScale, const float iHeight, const int iEntityId, const float iRank, ShapeOrder& ioOrder) {
	const auto index = static_cast<int32_t>(iRow);
	math::vec4 background = iRow % 2 == 0 ? iList.rowColor : iList.rowAltColor;
	if (index == iList.selectedIndex)
		background = iList.selectedColor;
	else if (index == iList.hoverIndex)
		background = iList.hoverColor;
	drawStyledBox(ioRenderer, pixelTransform(iRowBox, iHeight), background, iList.box, BoxPart::NoShadow, iScale,
				  iEntityId, iRank, ioOrder);
	const float margin = 6.f * iScale;
	if (ipTable != nullptr) {
		const auto edges = ipTable->getColumnEdges(iRowBox.size.x());
		for (size_t column = 0; column < ipTable->columns.size(); ++column) {
			const component::UiRect::Bounds cellBox{
					.position = {iRowBox.position.x() + edges[column] + margin, iRowBox.position.y()},
					.size = {std::max(0.f, edges[column + 1] - edges[column] - 2.f * margin), iRowBox.size.y()}};
			drawBoxedText(ioRenderer, cellBox, iScale, iHeight, ipTable->getCell(iRow, column), iList.textColor,
						  iList.fontSize, ipTable->columns[column].alignment, iEntityId, iRank);
		}
		return;
	}
	const auto* row = iList.findRow(iRow);
	float left = iRowBox.position.x() + margin + (ipTree != nullptr ? treeLevelWidth(*ipTree, iRow, iScale) : 0.f);
	shared<renderer::gpu::Texture2D> icon;
	if (row != nullptr)
		icon = row->icon ? row->icon : ioOrder.getRenderer().getTexture(row->iconReference);
	if (icon) {
		const float side = std::max(0.f, iRowBox.size.y() - 4.f * iScale);
		const component::UiRect::Bounds iconBox{.position = {left, iRowBox.position.y() + 2.f * iScale},
												.size = {side, side}};
		ioOrder.drawShape({.transform = pixelTransform(iconBox, iHeight),
						   .color = row != nullptr ? row->iconColor.value_or(math::vec4{1.f, 1.f, 1.f, 1.f})
												   : math::vec4{1.f, 1.f, 1.f, 1.f},
						   .texture = icon,
						   .textureCoords = component::getGridFrameCoords(iList.iconColumns, iList.iconRows,
																		  row != nullptr ? row->iconFrame : 0u),
						   .entityId = iEntityId},
						  iRank);
		left += side + margin;
	}
	const float right = iRowBox.position.x() + iRowBox.size.x() - margin;
	const component::UiRect::Bounds textBox{.position = {left, iRowBox.position.y()},
											.size = {std::max(0.f, right - left), iRowBox.size.y()}};
	const std::string text = row != nullptr ? row->text : std::format("Item {}", iRow + 1);
	const math::vec4 textColor = row != nullptr ? row->color.value_or(iList.textColor) : iList.textColor;
	drawBoxedText(ioRenderer, textBox, iScale, iHeight, text, textColor, iList.fontSize,
				  data::fonts::HorizontalAlignment::Left, iEntityId, iRank);
	if (row != nullptr && !row->detail.empty())
		drawBoxedText(ioRenderer, textBox, iScale, iHeight, row->detail, textColor, iList.fontSize,
					  data::fonts::HorizontalAlignment::Right, iEntityId, iRank);
}

void drawList(renderer::Renderer& ioRenderer, const component::UiList& iList, const component::UiTable* ipTable,
			  const component::UiTree* ipTree, const HudNode& iNode, const HudScroll& iScroll, const float iHeight,
			  const int iEntityId, const float iRank, ShapeOrder& ioOrder) {
	const auto& viewport = iScroll.geometry.viewport;
	const float pitch = iScroll.rowHeight + iScroll.rowSpacing;
	const auto [first, end] =
			visibleRows(iScroll.offset.y(), viewport.size.y(), iScroll.rowHeight, iScroll.rowSpacing, iScroll.rowCount);
	for (size_t row = first; row < end; ++row) {
		const component::UiRect::Bounds box{
				.position = {viewport.position.x(),
							 viewport.position.y() + static_cast<float>(row) * pitch - iScroll.offset.y()},
				.size = {viewport.size.x(), iScroll.rowHeight}};
		drawListRow(ioRenderer, iList, ipTable, ipTree, row, box, iNode.scale, iHeight, iEntityId, iRank, ioOrder);
	}
}

// The header of a table, above its rows in the sort key, and the lines between its columns.
void drawTableHeader(renderer::Renderer& ioRenderer, const component::UiList& iList, const component::UiTable& iTable,
					 const HudNode& iNode, const HudScroll& iScroll, const float iHeight, const int iEntityId,
					 const float iRank, ShapeOrder& ioOrder) {
	const auto& viewport = iScroll.geometry.viewport;
	const float top = iNode.bounds.position.y();
	const float rank = iRank + 0.75f;
	const component::UiRect::Bounds header{.position = {iNode.bounds.position.x(), top},
										   .size = {iNode.bounds.size.x(), iScroll.headerHeight}};
	ioOrder.drawShape(
			{.transform = pixelTransform(header, iHeight), .color = iTable.headerColor, .entityId = iEntityId}, rank);
	const auto edges = iTable.getColumnEdges(viewport.size.x());
	const float margin = 6.f * iNode.scale;
	for (size_t column = 0; column < iTable.columns.size(); ++column) {
		const auto& spec = iTable.columns[column];
		std::string title = spec.title;
		if (iTable.sortColumn == static_cast<int32_t>(column))
			title += iTable.sortAscending ? " ^" : " v";
		const component::UiRect::Bounds cellBox{
				.position = {viewport.position.x() + edges[column] + margin, top},
				.size = {std::max(0.f, edges[column + 1] - edges[column] - 2.f * margin), iScroll.headerHeight}};
		drawBoxedText(ioRenderer, cellBox, iNode.scale, iHeight, title, iTable.headerTextColor, iList.fontSize,
					  spec.alignment, iEntityId, rank);
		if (column == 0)
			continue;
		const float lineWidth = std::max(1.f, iNode.scale);
		const component::UiRect::Bounds line{
				.position = {viewport.position.x() + edges[column] - lineWidth * 0.5f, top},
				.size = {lineWidth, iNode.bounds.size.y()}};
		ioOrder.drawShape(
				{.transform = pixelTransform(line, iHeight), .color = iTable.gridColor, .entityId = iEntityId}, rank);
	}
}

// A segment as a thin quad turned along it, from and to in Y-down pixels, lengthened by `iCap` at both ends.
void drawSegment(ShapeOrder& ioOrder, const math::vec2& iFrom, const math::vec2& iTo, const float iWidth,
				 const math::vec4& iColor, const float iHeight, const int iEntityId, const float iRank,
				 const float iCap = 0.f) {
	const math::vec2 delta = iTo - iFrom;
	const float length = std::sqrt(delta * delta);
	if (length < 1e-3f)
		return;
	math::Transform transform;
	transform.translation() = {(iFrom.x() + iTo.x()) * 0.5f, iHeight - (iFrom.y() + iTo.y()) * 0.5f, 0.f};
	transform.rotation() = {0.f, 0.f, std::atan2(-delta.y(), delta.x())};
	transform.scale() = {length + 2.f * iCap, iWidth, 1.f};
	ioOrder.drawShape({.transform = transform, .color = iColor, .entityId = iEntityId}, iRank);
}

// The arrow of each row in view whose node has children: pointing right when folded, down when unfolded.
void drawTreeArrows(ShapeOrder& ioOrder, const component::UiTree& iTree, const HudNode& iNode, const HudScroll& iScroll,
					const float iHeight, const int iEntityId, const float iRank) {
	const auto& viewport = iScroll.geometry.viewport;
	const float pitch = iScroll.rowHeight + iScroll.rowSpacing;
	const auto [first, end] =
			visibleRows(iScroll.offset.y(), viewport.size.y(), iScroll.rowHeight, iScroll.rowSpacing, iScroll.rowCount);
	const float slot = component::UiTree::arrowWidth * iNode.scale;
	const float half = slot * 0.3f;
	const float width = std::max(1.5f, 1.5f * iNode.scale);
	for (size_t row = first; row < end; ++row) {
		const auto node = iTree.nodeOfRow(row);
		if (!node || !iTree.hasChildren(*node))
			continue;
		const float left = viewport.position.x() +
						   static_cast<float>(std::max(0, iTree.nodes[*node].depth)) * iTree.indent * iNode.scale;
		const float centreX = left + slot * 0.5f;
		const float centreY =
				viewport.position.y() + static_cast<float>(row) * pitch - iScroll.offset.y() + iScroll.rowHeight * 0.5f;
		const math::vec4& color = iTree.arrowColor;
		if (iTree.nodes[*node].expanded) {
			drawSegment(ioOrder, {centreX - half, centreY - half * 0.5f}, {centreX, centreY + half * 0.5f}, width,
						color, iHeight, iEntityId, iRank);
			drawSegment(ioOrder, {centreX, centreY + half * 0.5f}, {centreX + half, centreY - half * 0.5f}, width,
						color, iHeight, iEntityId, iRank);
		} else {
			drawSegment(ioOrder, {centreX - half * 0.5f, centreY - half}, {centreX + half * 0.5f, centreY}, width,
						color, iHeight, iEntityId, iRank);
			drawSegment(ioOrder, {centreX + half * 0.5f, centreY}, {centreX - half * 0.5f, centreY + half}, width,
						color, iHeight, iEntityId, iRank);
		}
	}
}

// A plot: its background, grid, axes with their ticks, the clipped lines and the legend.
void drawPlot(renderer::Renderer& ioRenderer, const component::UiPlot& iPlot, const HudNode& iNode, const float iHeight,
			  const int iEntityId, const float iRank, ShapeOrder& ioOrder) {
	const float scale = iNode.scale;
	const auto& bounds = iNode.bounds;
	ioOrder.drawShape(
			{.transform = pixelTransform(bounds, iHeight), .color = iPlot.backgroundColor, .entityId = iEntityId},
			iRank);
	const float left = (iPlot.yLabel.empty() ? 46.f : 52.f) * scale;
	const float top = (iPlot.yLabel.empty() ? 10.f : 24.f) * scale;
	const float right = 12.f * scale;
	const float bottom = (iPlot.xLabel.empty() ? 26.f : 44.f) * scale;
	const math::vec2 areaMin{bounds.position.x() + left, bounds.position.y() + top};
	const math::vec2 areaMax{bounds.position.x() + bounds.size.x() - right,
							 bounds.position.y() + bounds.size.y() - bottom};
	if (areaMax.x() <= areaMin.x() + 4.f || areaMax.y() <= areaMin.y() + 4.f)
		return;
	const auto [xMin, xMax, yMin, yMax] = iPlot.getRange();
	const auto toPixel = [&](const math::vec2& iPoint) -> math::vec2 {
		return {areaMin.x() + (iPoint.x() - xMin) / (xMax - xMin) * (areaMax.x() - areaMin.x()),
				areaMax.y() - (iPoint.y() - yMin) / (yMax - yMin) * (areaMax.y() - areaMin.y())};
	};
	const float lineWidth = std::max(1.f, scale);
	const float fontSize = iPlot.fontSize;
	const auto label = [&](const component::UiRect::Bounds& iBox, const std::string& iText,
						   const data::fonts::HorizontalAlignment iAlignment) -> void {
		drawBoxedText(ioRenderer, iBox, scale, iHeight, iText, iPlot.textColor, fontSize, iAlignment, iEntityId, iRank);
	};
	for (const float value: component::UiPlot::getTicks(xMin, xMax, iPlot.xTicks)) {
		const float x = toPixel({value, yMin}).x();
		if (iPlot.showGrid)
			drawSegment(ioOrder, {x, areaMin.y()}, {x, areaMax.y()}, lineWidth, iPlot.gridColor, iHeight, iEntityId,
						iRank);
		label({.position = {x - 30.f * scale, areaMax.y() + 3.f * scale}, .size = {60.f * scale, 16.f * scale}},
			  std::format("{:.3g}", value), data::fonts::HorizontalAlignment::Center);
	}
	for (const float value: component::UiPlot::getTicks(yMin, yMax, iPlot.yTicks)) {
		const float y = toPixel({xMin, value}).y();
		if (iPlot.showGrid)
			drawSegment(ioOrder, {areaMin.x(), y}, {areaMax.x(), y}, lineWidth, iPlot.gridColor, iHeight, iEntityId,
						iRank);
		label({.position = {bounds.position.x() + 2.f * scale, y - 8.f * scale},
			   .size = {left - 8.f * scale, 16.f * scale}},
			  std::format("{:.3g}", value), data::fonts::HorizontalAlignment::Right);
	}
	if (!iPlot.xLabel.empty())
		label({.position = {areaMin.x(), areaMax.y() + 22.f * scale},
			   .size = {areaMax.x() - areaMin.x(), 16.f * scale}},
			  iPlot.xLabel, data::fonts::HorizontalAlignment::Center);
	if (!iPlot.yLabel.empty())
		label({.position = {bounds.position.x() + 4.f * scale, bounds.position.y() + 4.f * scale},
			   .size = {bounds.size.x() * 0.5f, 16.f * scale}},
			  iPlot.yLabel, data::fonts::HorizontalAlignment::Left);
	const float axisWidth = std::max(1.f, 1.5f * scale);
	drawSegment(ioOrder, {areaMin.x(), areaMax.y()}, {areaMax.x(), areaMax.y()}, axisWidth, iPlot.axisColor, iHeight,
				iEntityId, iRank);
	drawSegment(ioOrder, {areaMin.x(), areaMin.y()}, {areaMin.x(), areaMax.y()}, axisWidth, iPlot.axisColor, iHeight,
				iEntityId, iRank);
	for (const auto& line: iPlot.series) {
		for (size_t i = 1; i < line.points.size(); ++i) {
			math::vec2 from = toPixel(line.points[i - 1]);
			math::vec2 to = toPixel(line.points[i]);
			if (component::UiPlot::clipSegment(from, to, areaMin, areaMax))
				drawSegment(ioOrder, from, to, std::max(1.f, line.width * scale), line.color, iHeight, iEntityId,
							iRank);
		}
	}
	if (!iPlot.showLegend)
		return;
	float row = 0.f;
	for (const auto& line: iPlot.series) {
		if (line.name.empty())
			continue;
		const float y = areaMin.y() + 4.f * scale + row * 18.f * scale;
		const component::UiRect::Bounds swatch{.position = {areaMax.x() - 110.f * scale, y + 4.f * scale},
											   .size = {12.f * scale, 8.f * scale}};
		ioOrder.drawShape({.transform = pixelTransform(swatch, iHeight), .color = line.color, .entityId = iEntityId},
						  iRank);
		label({.position = {areaMax.x() - 94.f * scale, y}, .size = {90.f * scale, 16.f * scale}}, line.name,
			  data::fonts::HorizontalAlignment::Left);
		row += 1.f;
	}
}

// A line: its segments (dashed or not, square caps on a solid one) and its arrow heads.
void drawLine(const component::UiLine& iLine, const HudNode& iNode, const Scene& iSurface, const Scene& iWorld,
			  const HudLayout& iLayout, const float iHeight, const int iEntityId, const float iRank,
			  ShapeOrder& ioOrder) {
	const auto path = getLinePath(iLine, iNode, iSurface, iWorld, iLayout);
	if (!path || path->size() < 2)
		return;
	const float scale = iNode.scale;
	const float width = std::max(1.f, iLine.width * scale);
	const float cap = iLine.dashLength <= 0.f ? width * 0.5f : 0.f;
	for (const auto& [from, to]:
		 component::UiLine::getSegments(*path, iLine.closed, iLine.dashLength * scale, iLine.gapLength * scale))
		drawSegment(ioOrder, from, to, width, iLine.color, iHeight, iEntityId, iRank, cap);
	const float arrow = iLine.arrowSize * scale;
	const auto drawArrow = [&](const math::vec2& iTip, const math::vec2& iFrom) -> void {
		for (const auto& barb: component::UiLine::getArrowBarbs(iTip, iFrom, arrow))
			drawSegment(ioOrder, iTip, barb, width, iLine.color, iHeight, iEntityId, iRank, width * 0.5f);
	};
	if (iLine.startArrow)
		drawArrow(path->front(), (*path)[1]);
	if (iLine.endArrow)
		drawArrow(path->back(), (*path)[path->size() - 2]);
}

// The image of a render target of the world, its rows the right way up on either backend.
void setRenderTargetImage(renderer::Quad2DData& ioQuad, const Scene& iWorld, const std::string& iName) {
	const auto framebuffer = iWorld.getRenderTarget(iName);
	if (!framebuffer)
		return;
	ioQuad.texture = framebuffer->getAttachmentTexture(0);
	const auto low = framebuffer->getLowerData();
	const auto high = framebuffer->getUpperData();
	ioQuad.textureCoords = {math::vec2{low.x(), high.y()}, math::vec2{high.x(), high.y()},
							math::vec2{high.x(), low.y()}, math::vec2{low.x(), low.y()}};
}

void drawWidget(renderer::Renderer& ioRenderer, const Scene& iWorld, const Entity& iEntity, const HudNode& iNode,
				const math::Transform& iTransform, const float iHeight, const HudScroll* iScroll, const float iRank,
				ShapeOrder& ioOrder, const HudLayout& iLayout) {
	const int entityId = static_cast<int>(static_cast<entt::entity>(iEntity));
	if (iEntity.hasComponent<component::UiWindow>())
		drawWindow(ioRenderer, iEntity.getComponent<component::UiWindow>(), iNode, iHeight, entityId, iRank, ioOrder);
	if (iEntity.hasComponent<component::SpriteRenderer>()) {
		const auto& sprite = iEntity.getComponent<component::SpriteRenderer>();
		ioOrder.drawShape({.transform = iTransform,
						   .color = sprite.color,
						   .texture = sprite.texture,
						   .tilingFactor = sprite.tilingFactor,
						   .entityId = entityId},
						  iRank);
	}
	if (iEntity.hasComponent<component::Text>()) {
		const auto& text = iEntity.getComponent<component::Text>();
		ioRenderer.get2D().drawString({.transform = uniformTextTransform(iTransform),
									   .text = text.text,
									   .font = text.font,
									   .color = text.color,
									   .layout = {.kerning = text.kerning, .lineSpacing = text.lineSpacing},
									   .entityId = entityId,
									   .depth = hudDepth(iRank, HudLayer::Text),
									   .outlineColor = text.outlineColor,
									   .outlineWidth = text.outlineWidth,
									   .backgroundColor = text.backgroundColor,
									   .backgroundPadding = text.backgroundPadding});
	}
	if (iEntity.hasComponent<component::CircleRenderer>()) {
		const auto& [color, thickness, fade] = iEntity.getComponent<component::CircleRenderer>();
		ioRenderer.get2D().drawCircle({.transform = iTransform,
									   .color = color,
									   .thickness = thickness,
									   .fade = fade,
									   .entityId = entityId,
									   .depth = hudDepth(iRank, HudLayer::Circle)});
	}
	if (iEntity.hasComponent<component::UiPanel>()) {
		const auto& panel = iEntity.getComponent<component::UiPanel>();
		drawStyledBox(ioRenderer, iTransform, panel.backgroundColor, panel.box, BoxPart::Whole, iNode.scale, entityId,
					  iRank, ioOrder);
	}
	if (iEntity.hasComponent<component::UiImage>()) {
		const auto& image = iEntity.getComponent<component::UiImage>();
		renderer::Quad2DData quad{.transform = iTransform,
								  .color = image.tint,
								  .texture = image.texture,
								  .textureCoords = image.getFrameCoords(),
								  .entityId = entityId};
		if (!image.renderTarget.empty())
			setRenderTargetImage(quad, iWorld, image.renderTarget);
		ioOrder.drawShape(std::move(quad), iRank);
	}
	if (iEntity.hasComponent<component::UiPlot>())
		drawPlot(ioRenderer, iEntity.getComponent<component::UiPlot>(), iNode, iHeight, entityId, iRank, ioOrder);
	if (iEntity.hasComponent<component::UiLine>())
		drawLine(iEntity.getComponent<component::UiLine>(), iNode, *iEntity.getScene(), iWorld, iLayout, iHeight,
				 entityId, iRank, ioOrder);
	if (iEntity.hasComponent<component::UiText>())
		drawText(ioRenderer, iEntity, iNode, iTransform, entityId, iRank);
	if (iEntity.hasComponent<component::UiButton>()) {
		const auto& button = iEntity.getComponent<component::UiButton>();
		drawStyledBox(ioRenderer, iTransform, button.getCurrentColor(), button.box, BoxPart::Whole, iNode.scale,
					  entityId, iRank, ioOrder);
	}
	if (iEntity.hasComponent<component::UiProgressBar>())
		drawProgress(ioRenderer, iEntity.getComponent<component::UiProgressBar>(), iTransform, iNode.scale, entityId,
					 iRank, ioOrder);
	if (iEntity.hasComponent<component::UiSlider>())
		drawSlider(ioRenderer, iEntity.getComponent<component::UiSlider>(), iTransform, iNode.scale, entityId, iRank,
				   ioOrder);
	if (iEntity.hasComponent<component::UiCheckbox>())
		drawCheckbox(ioRenderer, iEntity.getComponent<component::UiCheckbox>(), iNode, iHeight, entityId, iRank,
					 ioOrder);
	if (iEntity.hasComponent<component::UiDropdown>())
		drawDropdown(ioRenderer, iEntity.getComponent<component::UiDropdown>(), iNode, iHeight, entityId, iRank,
					 ioOrder);
	if (iScroll != nullptr && iScroll->isList) {
		const auto& list = iEntity.getComponent<component::UiList>();
		const auto* table =
				iEntity.hasComponent<component::UiTable>() ? &iEntity.getComponent<component::UiTable>() : nullptr;
		const auto* tree =
				iEntity.hasComponent<component::UiTree>() ? &iEntity.getComponent<component::UiTree>() : nullptr;
		drawList(ioRenderer, list, table, tree, iNode, *iScroll, iHeight, entityId, iRank, ioOrder);
		if (tree != nullptr)
			drawTreeArrows(ioOrder, *tree, iNode, *iScroll, iHeight, entityId, iRank);
		if (table != nullptr)
			drawTableHeader(ioRenderer, list, *table, iNode, *iScroll, iHeight, entityId, iRank, ioOrder);
		drawScrollBars(*iScroll, iHeight, entityId, iRank, ioOrder);
	}
}

// Pixel rectangle of a clip, rounded outwards and kept inside the viewport.
auto scissorOf(const component::UiRect::Bounds& iClip, const math::vec2ui& iViewport) -> renderer::Renderer2D::Scissor {
	const auto edge = [](const float iValue, const uint32_t iLimit) -> uint32_t {
		return static_cast<uint32_t>(std::clamp(iValue, 0.f, static_cast<float>(iLimit)));
	};
	const uint32_t left = edge(std::floor(iClip.position.x()), iViewport.x());
	const uint32_t top = edge(std::floor(iClip.position.y()), iViewport.y());
	const uint32_t right = edge(std::ceil(iClip.position.x() + iClip.size.x()), iViewport.x());
	const uint32_t bottom = edge(std::ceil(iClip.position.y() + iClip.size.y()), iViewport.y());
	return {.position = {left, top}, .size = {right - left, bottom - top}, .targetHeight = iViewport.y()};
}

auto pixelCamera(const math::vec2ui& iViewport) -> renderer::CameraOrtho {
	return {0.f, static_cast<float>(iViewport.x()), 0.f, static_cast<float>(iViewport.y())};
}

// Whether a widget of the scene draws a rounded box (corners, gradient, border, shadow or nine-slice).
auto hasRoundedBox(const Scene& iScene) -> bool {
	const auto any = [&iScene]<typename Widget>() -> bool {
		const auto view = iScene.view<const Widget>();
		return std::ranges::any_of(view, [&view](const entt::entity iEntity) -> bool {
			return !view.template get<const Widget>(iEntity).box.isPlain();
		});
	};
	return any.template operator()<component::UiPanel>() || any.template operator()<component::UiButton>() ||
		   any.template operator()<component::UiSlider>() || any.template operator()<component::UiCheckbox>() ||
		   any.template operator()<component::UiDropdown>() || any.template operator()<component::UiProgressBar>() ||
		   any.template operator()<component::UiList>() || any.template operator()<component::UiWindow>();
}

// The payload of a drag, in a box at the mouse, above every window.
void drawDragGhost(renderer::Renderer& ioRenderer, const Scene::UiInputState& iState, const math::vec2ui& iViewport,
				   ShapeOrder& ioOrder) {
	if (!iState.dragDropActive)
		return;
	const auto height = static_cast<float>(iViewport.y());
	const float scale = height / 720.f;
	const component::UiRect::Bounds box{
			.position = {iState.mousePosition.x() + 12.f * scale, iState.mousePosition.y() + 12.f * scale},
			.size = {std::max(80.f, 10.f * static_cast<float>(iState.dragDropPayload.size()) + 16.f) * scale,
					 28.f * scale}};
	constexpr float rank = 1000.f;
	ioOrder.drawShape({.transform = pixelTransform(box, height), .color = iState.dragDropColor, .entityId = -1}, rank);
	drawBoxedText(ioRenderer, box, scale, height, iState.dragDropPayload, {1.f, 1.f, 1.f, 1.f}, 14.f,
				  data::fonts::HorizontalAlignment::Center, -1, rank);
}

void drawCanvases(renderer::Renderer& ioRenderer, Scene& ioScene, const Scene& iWorld, const math::vec2ui& iViewport,
				  const bool iEditorMode) {
	if (const auto theme = ioScene.getHudTheme(); theme)
		applyHudTheme(ioScene, *theme);
	auto& layout = ioScene.getHudLayout();
	layout.compute(ioScene, iViewport, iEditorMode, &iWorld);
	if (layout.getNodes().empty())
		return;
	const auto height = static_cast<float>(iViewport.y());
	// Renderer2D draws Y-up: the Y-down layout is flipped here, so the glyphs keep their orientation.
	ioRenderer.get2D().beginScene(pixelCamera(iViewport));
	// A canvas covers those under it, a window those under it, through its rank in the sort key; a clip is a scissor.
	float rank = 0.f;
	std::optional<component::UiRect::Bounds> clip;
	ShapeOrder order{ioRenderer, hasRoundedBox(ioScene)};
	const auto nodes = layout.getNodes();
	const auto ranks = hudRanks(nodes);
	const auto scrolls = layout.getScrolls();
	const auto setClip = [&clip, &iViewport,
						  &ioRenderer](const std::optional<component::UiRect::Bounds>& iWanted) -> bool {
		const bool changed = iWanted.has_value() != clip.has_value() ||
							 (iWanted && (iWanted->position != clip->position || iWanted->size != clip->size));
		if (!changed)
			return false;
		if (iWanted)
			ioRenderer.get2D().setScissor(scissorOf(*iWanted, iViewport));
		else
			ioRenderer.get2D().clearScissor();
		clip = iWanted;
		return true;
	};
	const auto ownClip = [](const HudNode& iNode) -> std::optional<component::UiRect::Bounds> {
		return iNode.clipped ? std::optional{iNode.clip} : std::nullopt;
	};
	// Scroll views draw their bars and windows their grip once their children are drawn, so they lie over the content.
	std::vector<size_t> pendingBars;
	const auto isBelow = [&nodes](size_t iIndex, const size_t iAncestor) -> bool {
		while (iIndex != HudNode::noParent && iIndex != iAncestor) iIndex = nodes[iIndex].parent;
		return iIndex == iAncestor;
	};
	const auto windowOf = [&ioScene](const HudNode& iNode) -> const component::UiWindow* {
		return scene::RegistryAccess::get(ioScene).try_get<component::UiWindow>(iNode.entity);
	};
	const auto flushBars = [&](const size_t iNext) -> void {
		while (!pendingBars.empty() && (iNext == nodes.size() || !isBelow(iNext, pendingBars.back()))) {
			const auto& owner = nodes[pendingBars.back()];
			setClip(ownClip(owner));
			const auto id = static_cast<int>(owner.entity);
			if (owner.scroll != HudNode::noParent && !scrolls[owner.scroll].isList)
				drawScrollBars(scrolls[owner.scroll], height, id, rank, order);
			if (const auto* window = windowOf(owner); window != nullptr)
				drawWindowGrip(*window, owner, height, id, ranks[pendingBars.back()], order);
			pendingBars.pop_back();
		}
	};
	for (size_t index = 0; index < nodes.size(); ++index) {
		const auto& node = nodes[index];
		flushBars(index);
		const HudScroll* scroll = node.scroll != HudNode::noParent ? &scrolls[node.scroll] : nullptr;
		auto wanted = ownClip(node);
		if (scroll != nullptr && scroll->isList)
			wanted = node.clipped ? node.bounds.intersect(node.clip) : node.bounds;
		setClip(wanted);
		rank = ranks[index];
		drawWidget(ioRenderer, iWorld, Entity{node.entity, &ioScene}, node, nodeTransform(node, height), height, scroll,
				   rank, order, layout);
		const auto* window = windowOf(node);
		if ((scroll != nullptr && !scroll->isList) || (window != nullptr && window->resizable))
			pendingBars.push_back(index);
	}
	flushBars(nodes.size());
	drawDragGhost(ioRenderer, ioScene.getUiInputState(), iViewport, order);
	ioRenderer.get2D().endScene();
}

// Scale of the canvas above an entity (1 when it hangs under none).
auto canvasScaleOf(const Scene& iScene, entt::entity iEntity, const math::vec2& iScreen) -> float {
	while (iEntity != entt::null) {
		if (const auto* canvas = scene::RegistryAccess::get(iScene).try_get<component::Canvas>(iEntity))
			return canvas->getScale(iScreen) * HudLayout::getUserScale(iScene);
		const auto* hierarchy = scene::RegistryAccess::get(iScene).try_get<component::Hierarchy>(iEntity);
		if (hierarchy == nullptr || hierarchy->parentId == core::UUID{0})
			break;
		iEntity = static_cast<entt::entity>(iScene.findEntityByUUID(hierarchy->parentId));
	}
	return 1.f;
}

void drawTooltip(renderer::Renderer& ioRenderer, Scene& ioSurface, const Scene::UiInputState& iState,
				 const math::vec2ui& iViewport) {
	if (!ioSurface.isValid(iState.tooltipWidget))
		return;
	const auto* tooltip = scene::RegistryAccess::get(ioSurface).try_get<component::UiTooltip>(iState.tooltipWidget);
	const auto* node = ioSurface.getHudLayout().findNode(iState.tooltipWidget);
	if (tooltip == nullptr || node == nullptr || tooltip->text.empty() || iState.hoverTime < tooltip->delay)
		return;
	const auto height = static_cast<float>(iViewport.y());
	// The whole tooltip grows with its text, so the box still fits it.
	const float scale = legibleTextScale(node->scale, tooltip->fontSize);
	const auto font = fontOrDefault(nullptr);
	const data::fonts::TextLayout layout{.fontSize = tooltip->fontSize};
	// Without a font (headless) a glyph is taken half an em wide.
	math::vec2 text{tooltip->fontSize * 0.5f * static_cast<float>(tooltip->text.size()), tooltip->fontSize};
	if (font) {
		const auto measured = measureTextLayout(*font, tooltip->text, layout).diagonal();
		text = {measured.x(), measured.y()};
	}
	const math::vec2 size = (text + math::vec2{2.f, 2.f} * tooltip->padding) * scale;
	const math::vec2 screen{static_cast<float>(iViewport.x()), static_cast<float>(iViewport.y())};
	const math::vec2 wanted = iState.mousePosition + tooltip->offset * scale;
	const component::UiRect::Bounds box{.position = {std::clamp(wanted.x(), 0.f, std::max(0.f, screen.x() - size.x())),
													 std::clamp(wanted.y(), 0.f, std::max(0.f, screen.y() - size.y()))},
										.size = size};
	ioRenderer.get2D().drawQuad(
			{.transform = pixelTransform(box, height), .color = tooltip->backgroundColor, .entityId = -1});
	const component::UiRect::Bounds textBox{.position = box.position +
														math::vec2{tooltip->padding, tooltip->padding} * scale,
											.size = text * scale};
	drawBoxedText(ioRenderer, textBox, scale, height, tooltip->text, tooltip->textColor, tooltip->fontSize,
				  data::fonts::HorizontalAlignment::Left, -1, 0.f);
}

// One level of an open popup: background, rows, check marks, submenu chevrons, header rules and the frame.
void drawPopupLevel(renderer::Renderer& ioRenderer, const UiPopup& iPopup, const float iHeight) {
	const component::UiRect::Bounds box{.position = iPopup.position, .size = iPopup.size};
	ioRenderer.get2D().drawQuad(
			{.transform = pixelTransform(box, iHeight), .color = iPopup.backgroundColor, .entityId = -1});
	const float textLeft = popupTextLeft(iPopup);
	const int32_t first = iPopup.scroll;
	const int32_t last = std::min(static_cast<int32_t>(iPopup.items.size()), first + std::max(1, iPopup.maxVisible));
	for (int32_t row = first; row < last; ++row) {
		const auto index = static_cast<size_t>(row);
		const UiMenuRow* menuRow = index < iPopup.rows.size() ? &iPopup.rows[index] : nullptr;
		const bool header = menuRow != nullptr && menuRow->header;
		const component::UiRect::Bounds rowBounds{
				.position = {iPopup.position.x(),
							 iPopup.position.y() + static_cast<float>(row - first) * iPopup.rowHeight},
				.size = {iPopup.size.x(), iPopup.rowHeight}};
		if (row == iPopup.hover && !header)
			ioRenderer.get2D().drawQuad(
					{.transform = pixelTransform(rowBounds, iHeight), .color = iPopup.hoverColor, .entityId = -1});
		if (menuRow != nullptr && menuRow->checked.value_or(false)) {
			const float side = iPopup.rowHeight * 0.4f;
			const math::vec2 markOffset{popupRowPadding, (rowBounds.size.y() - side) * 0.5f};
			const component::UiRect::Bounds mark{.position = rowBounds.position + markOffset, .size = {side, side}};
			ioRenderer.get2D().drawQuad(
					{.transform = pixelTransform(mark, iHeight), .color = iPopup.checkColor, .entityId = -1});
		}
		const component::UiRect::Bounds textBounds{
				.position = rowBounds.position + math::vec2{textLeft, 0.f},
				.size = {std::max(0.f, rowBounds.size.x() - textLeft - popupRowPadding), rowBounds.size.y()}};
		const math::vec4* textColor = &iPopup.textColor;
		if (header)
			textColor = &iPopup.headerColor;
		else if (!isPopupRowEnabled(iPopup, index))
			textColor = &iPopup.disabledTextColor;
		drawBoxedText(ioRenderer, textBounds, 1.f, iHeight, iPopup.items[index], *textColor, iPopup.fontSize,
					  data::fonts::HorizontalAlignment::Left, -1, 0.f);
		if (hasSubmenu(iPopup, index))
			drawBoxedText(ioRenderer, textBounds, 1.f, iHeight, ">", iPopup.textColor, iPopup.fontSize,
						  data::fonts::HorizontalAlignment::Right, -1, 0.f);
		if (header) {
			const component::UiRect::Bounds rule{.position =
														 rowBounds.position + math::vec2{0.f, rowBounds.size.y() - 1.f},
												 .size = {rowBounds.size.x(), 1.f}};
			ioRenderer.get2D().drawQuad(
					{.transform = pixelTransform(rule, iHeight), .color = iPopup.headerColor, .entityId = -1});
		}
	}
	if (iPopup.borderColor.w() <= 0.f)
		return;
	const auto& position = iPopup.position;
	const auto& size = iPopup.size;
	const std::array<component::UiRect::Bounds, 4> edges{{
			{.position = position, .size = {size.x(), 1.f}},
			{.position = position + math::vec2{0.f, size.y() - 1.f}, .size = {size.x(), 1.f}},
			{.position = position, .size = {1.f, size.y()}},
			{.position = position + math::vec2{size.x() - 1.f, 0.f}, .size = {1.f, size.y()}},
	}};
	for (const auto& edge: edges)
		ioRenderer.get2D().drawQuad(
				{.transform = pixelTransform(edge, iHeight), .color = iPopup.borderColor, .entityId = -1});
}

// The open popup: the root, then each submenu open over it, outermost first.
void drawPopup(renderer::Renderer& ioRenderer, const UiPopup& iPopup, const math::vec2ui& iViewport) {
	const auto height = static_cast<float>(iViewport.y());
	drawPopupLevel(ioRenderer, iPopup, height);
	for (const auto& submenu: iPopup.submenus) drawPopupLevel(ioRenderer, submenu, height);
}

// A frame just outside the focused widget, in the colour and thickness of its `UiFocus`.
void drawFocusFrame(renderer::Renderer& ioRenderer, Scene& ioSurface, const Scene::UiInputState& iState,
					const math::vec2ui& iViewport) {
	if (!ioSurface.isValid(iState.focus))
		return;
	const auto* node = ioSurface.getHudLayout().findNode(iState.focus);
	if (node == nullptr)
		return;
	const component::UiFocus defaults;
	const auto* authored = scene::RegistryAccess::get(ioSurface).try_get<component::UiFocus>(iState.focus);
	const auto& focus = authored != nullptr ? *authored : defaults;
	const float thickness = std::max(1.f, focus.highlightThickness * node->scale);
	const auto height = static_cast<float>(iViewport.y());
	const auto& [position, size] = node->bounds;
	// A rounded widget gets a rounded frame, following its corners at the frame's distance.
	float radius = 0.f;
	if (const auto* button = scene::RegistryAccess::get(ioSurface).try_get<component::UiButton>(iState.focus);
		button != nullptr)
		radius = button->box.cornerRadius;
	else if (const auto* slider = scene::RegistryAccess::get(ioSurface).try_get<component::UiSlider>(iState.focus);
			 slider != nullptr)
		radius = slider->box.cornerRadius;
	if (radius > 0.f) {
		const component::UiRect::Bounds frame{.position = position - math::vec2{thickness, thickness},
											  .size = size + math::vec2{2.f * thickness, 2.f * thickness}};
		ioRenderer.get2D().drawBox({.transform = pixelTransform(frame, height),
									.size = frame.size,
									.topColor = {0.f, 0.f, 0.f, 0.f},
									.bottomColor = {0.f, 0.f, 0.f, 0.f},
									.cornerRadius = radius * node->scale + thickness,
									.borderWidth = thickness,
									.borderColor = focus.highlightColor,
									.entityId = -1});
		return;
	}
	const std::array<component::UiRect::Bounds, 4> bars{{
			{.position = {position.x() - thickness, position.y() - thickness},
			 .size = {size.x() + 2.f * thickness, thickness}},
			{.position = {position.x() - thickness, position.y() + size.y()},
			 .size = {size.x() + 2.f * thickness, thickness}},
			{.position = {position.x() - thickness, position.y()}, .size = {thickness, size.y()}},
			{.position = {position.x() + size.x(), position.y()}, .size = {thickness, size.y()}},
	}};
	for (const auto& bar: bars)
		ioRenderer.get2D().drawQuad(
				{.transform = pixelTransform(bar, height), .color = focus.highlightColor, .entityId = -1});
}

// The first active, visible tool cursor of a surface.
auto findToolCursor(Scene& ioSurface, const bool iEditorMode) -> entt::entity {
	for (const auto view = ioSurface.view<component::UiToolCursor>(); const auto entity: view) {
		if (view.get<component::UiToolCursor>(entity).active &&
			ioSurface.isEffectivelyVisible(Entity{entity, &ioSurface}, iEditorMode))
			return entity;
	}
	return entt::null;
}

void drawToolCursor(renderer::Renderer& ioRenderer, const Scene& iSurface, const entt::entity iEntity,
					const Scene::UiInputState& iState, const math::vec2ui& iViewport) {
	const auto& cursor = scene::RegistryAccess::get(iSurface).get<component::UiToolCursor>(iEntity);
	const math::vec2 screen{static_cast<float>(iViewport.x()), static_cast<float>(iViewport.y())};
	const float scale = canvasScaleOf(iSurface, iEntity, screen);
	const component::UiRect::Bounds box{
			.position = iState.mousePosition -
						math::vec2{cursor.hotspot.x() * cursor.size.x(), cursor.hotspot.y() * cursor.size.y()} * scale,
			.size = cursor.size * scale};
	ioRenderer.get2D().drawQuad({.transform = pixelTransform(box, screen.y()),
								 .color = cursor.tint,
								 .texture = cursor.texture,
								 .entityId = -1});
}

// The arrow of an edge marker, between the icon and the border, pointing at the entity.
void drawMarkerArrow(renderer::Renderer& ioRenderer, const component::HudMarker& iMarker,
					 const HudMarkerPlacement& iPlacement, const float iIconSize, const float iHeight,
					 const int iEntityId) {
	const float length = iIconSize * 0.6f;
	const math::vec2 direction{math::cos(iPlacement.angle), math::sin(iPlacement.angle)};
	const math::vec2 centre = iPlacement.position + direction * (iIconSize * 0.5f + length * 0.6f);
	if (iMarker.arrow) {
		ioRenderer.get2D().drawQuad({.transform = turnedQuad(centre, {length, length}, iPlacement.angle, iHeight),
									 .color = iMarker.color,
									 .texture = iMarker.arrow,
									 .entityId = iEntityId});
		return;
	}
	// A chevron: two bars meeting at the tip, each turned 135 degrees back from the direction.
	const math::vec2 tip = centre + direction * (length * 0.5f);
	const float arm = length * 0.7f;
	for (const float side: {-1.f, 1.f}) {
		const float angle = iPlacement.angle + side * std::numbers::pi_v<float> * 0.75f;
		const math::vec2 back{math::cos(angle), math::sin(angle)};
		ioRenderer.get2D().drawQuad(
				{.transform = turnedQuad(tip + back * (arm * 0.5f), {arm, length * 0.22f}, angle, iHeight),
				 .color = iMarker.color,
				 .entityId = iEntityId});
	}
}

// One marker: its icon (a diamond without one), its edge arrow when off-screen, its label under the icon.
void drawMarker(renderer::Renderer& ioRenderer, const component::HudMarker& iMarker,
				const HudMarkerPlacement& iPlacement, const std::string& iLabel, const float iScale,
				const float iHeight, const int iEntityId) {
	const math::vec2 size = iMarker.size * iScale;
	if (iMarker.icon)
		ioRenderer.get2D().drawQuad({.transform = turnedQuad(iPlacement.position, size, 0.f, iHeight),
									 .color = iMarker.color,
									 .texture = iMarker.icon,
									 .entityId = iEntityId});
	else
		ioRenderer.get2D().drawQuad({.transform = turnedQuad(iPlacement.position, size / std::numbers::sqrt2_v<float>,
															 std::numbers::pi_v<float> * 0.25f, iHeight),
									 .color = iMarker.color,
									 .entityId = iEntityId});
	if (!iPlacement.onScreen)
		drawMarkerArrow(ioRenderer, iMarker, iPlacement, std::max(size.x(), size.y()), iHeight, iEntityId);
	if (iLabel.empty())
		return;
	const float lineHeight = iMarker.fontSize * 1.4f * legibleTextScale(iScale, iMarker.fontSize);
	const float width = std::max(200.f * iScale, size.x());
	// Under the icon, or over it when the bottom border would cut the text.
	float top = iPlacement.position.y() + size.y() * 0.5f;
	if (top + lineHeight > iHeight)
		top = iPlacement.position.y() - size.y() * 0.5f - lineHeight;
	drawBoxedText(ioRenderer, {.position = {iPlacement.position.x() - width * 0.5f, top}, .size = {width, lineHeight}},
				  iScale, iHeight, iLabel, iMarker.labelColor, iMarker.fontSize,
				  data::fonts::HorizontalAlignment::Center, iEntityId, 0.f);
}

// The markers of the world entities, under every canvas: projected through the layer of their entity.
void drawMarkers(renderer::Renderer& ioRenderer, Scene& ioScene, const math::vec2ui& iViewport,
				 const bool iEditorMode) {
	const auto view = ioScene.view<component::HudMarker>();
	if (view.empty())
		return;
	const math::vec2 screen{static_cast<float>(iViewport.x()), static_cast<float>(iViewport.y())};
	const float scale = component::Canvas{}.getScale(screen) * HudLayout::getUserScale(ioScene);
	const auto viewer = ioScene.getViewerPosition();
	bool open = false;
	for (const auto entity: view) {
		const auto& marker = view.get<component::HudMarker>(entity);
		const Entity owner{entity, &ioScene};
		if (!marker.enabled || !ioScene.isEffectivelyVisible(owner, iEditorMode))
			continue;
		const math::vec3 anchor = ioScene.getWorldTransform(owner).translation() + marker.offset;
		const float distance = viewer ? (anchor - *viewer).norm() : 0.f;
		if (marker.maxDistance > 0.f && distance > marker.maxDistance)
			continue;
		const auto point = ioScene.projectToViewport(owner, anchor, iViewport);
		if (!point)
			break;
		const auto placement = placeHudMarker(*point, screen, marker.edgeMargin * scale);
		if (!placement.onScreen && !marker.offscreenIndicator)
			continue;
		if (!open) {
			ioRenderer.get2D().beginScene(pixelCamera(iViewport));
			open = true;
		}
		std::string label = marker.label;
		if (marker.showDistance && viewer)
			label = std::format("{}{}{}m", label, label.empty() ? "" : " ", std::lround(distance));
		drawMarker(ioRenderer, marker, placement, label, scale, screen.y(),
				   static_cast<int>(static_cast<uint32_t>(entity)));
	}
	if (open)
		ioRenderer.get2D().endScene();
}

// Em height of a subtitle in reference pixels, before the HUD and subtitle scales.
constexpr float g_subtitleFontSize = 28.f;

// The subtitles in Play, centred at the bottom of the screen over every canvas, the newest line lowest.
void drawSubtitles(renderer::Renderer& ioRenderer, const Scene& iScene, const math::vec2ui& iViewport) {
	const auto lines = iScene.getSubtitles().getLines();
	if (lines.empty() || iScene.status == Scene::Status::Editing)
		return;
	const auto settings = iScene.getAccessibility();
	if (!settings.subtitles)
		return;
	const math::vec2 screen{static_cast<float>(iViewport.x()), static_cast<float>(iViewport.y())};
	const float scale = component::Canvas{}.getScale(screen) * HudLayout::getUserScale(iScene) * settings.subtitleScale;
	const float padding = g_subtitleFontSize * 0.3f;
	const auto font = fontOrDefault(nullptr);
	const data::fonts::TextLayout layout{.fontSize = g_subtitleFontSize,
										 .boxSize = {screen.x() * 0.8f / scale, 0.f},
										 .wrap = true};
	float bottom = screen.y() * 0.06f;
	ioRenderer.get2D().beginScene(pixelCamera(iViewport));
	for (const auto& line: std::views::reverse(lines)) {
		const float height = font ? measureTextLayout(*font, line.text, layout).diagonal().y() : g_subtitleFontSize;
		const float boxHeight = (height + 2.f * padding) * scale;
		math::Transform transform;
		transform.translation() = {screen.x() * 0.5f, bottom + boxHeight * 0.5f, 0.f};
		transform.scale() = {scale, scale, 1.f};
		ioRenderer.get2D().drawString({.transform = transform,
									   .text = line.text,
									   .font = font,
									   .color = math::vec4{1.f, 1.f, 1.f, 1.f},
									   .layout = layout,
									   .entityId = -1,
									   .outlineColor = math::vec4{0.f, 0.f, 0.f, 1.f},
									   .outlineWidth = g_subtitleFontSize * 0.06f,
									   .backgroundColor = math::vec4{0.f, 0.f, 0.f, settings.subtitleBackground},
									   .backgroundPadding = padding});
		bottom += boxHeight + padding * scale;
	}
	ioRenderer.get2D().endScene();
}

// The tooltip then the tool cursor, over every window of the scene and of its HUD.
void drawOverlays(renderer::Renderer& ioRenderer, Scene& ioScene, Scene* iHud, const math::vec2ui& iViewport,
				  const bool iEditorMode) {
	const auto& state = ioScene.getUiInputState();
	if (ioScene.status != Scene::Status::Playing || (!state.hasMouse && !state.popup.open))
		return;
	const Scene* cursorSurface = nullptr;
	entt::entity cursor = entt::null;
	for (Scene* surface: {iHud, &ioScene}) {
		if (surface == nullptr || cursorSurface != nullptr)
			continue;
		if (cursor = findToolCursor(*surface, iEditorMode); cursor != entt::null)
			cursorSurface = surface;
	}
	const bool tooltip = state.tooltipWidget != entt::null;
	const bool focusFrame = state.focusVisible && state.focus != entt::null;
	const bool popup = state.popup.open;
	if (!tooltip && !focusFrame && !popup && cursorSurface == nullptr)
		return;
	ioRenderer.get2D().beginScene(pixelCamera(iViewport));
	if (focusFrame)
		drawFocusFrame(ioRenderer, state.focusInHud && iHud != nullptr ? *iHud : ioScene, state, iViewport);
	if (tooltip)
		drawTooltip(ioRenderer, state.tooltipInHud && iHud != nullptr ? *iHud : ioScene, state, iViewport);
	if (cursorSurface != nullptr)
		drawToolCursor(ioRenderer, *cursorSurface, cursor, state, iViewport);
	if (popup)
		drawPopup(ioRenderer, state.popup, iViewport);
	ioRenderer.get2D().endScene();
}

}// namespace

auto makeWidgetBox(const math::Transform& iTransform, const math::vec4& iColor, const component::UiBox& iBox,
				   const BoxPart iPart, const float iScale, const shared<renderer::gpu::Texture2D>& iTexture)
		-> WidgetBox {
	math::Transform transform = iTransform;
	float cornerRadius = iBox.cornerRadius;
	float borderWidth = iBox.borderWidth;
	math::vec4 shadowColor = iBox.shadowColor;
	const shared<renderer::gpu::Texture2D>* texture = nullptr;
	if (iBox.texture)
		texture = &iBox.texture;
	else if (iTexture)
		texture = &iTexture;
	bool textured = texture != nullptr || !iBox.textureReference.empty();
	if (iPart != BoxPart::Whole)
		shadowColor.a() = 0.f;
	if (iPart == BoxPart::Inner) {
		const float inset = borderWidth * iScale;
		transform.scale().x() = std::max(0.f, std::abs(transform.scale().x()) - 2.f * inset);
		transform.scale().y() = std::max(0.f, std::abs(transform.scale().y()) - 2.f * inset);
		cornerRadius = std::max(0.f, cornerRadius - borderWidth);
		texture = nullptr;
		textured = false;
		borderWidth = 0.f;
	}
	const auto& tint = iBox.bottomTint;
	const bool plain = cornerRadius <= 0.f && borderWidth <= 0.f && shadowColor.a() <= 0.f && !textured &&
					   tint.x() >= 1.f && tint.y() >= 1.f && tint.z() >= 1.f && tint.w() >= 1.f;
	WidgetBox result{.box = {.transform = transform}, .plain = plain};
	if (result.plain)
		return result;
	auto& data = result.box;
	data.size = {std::abs(transform.scale().x()), std::abs(transform.scale().y())};
	data.topColor = iColor;
	data.bottomColor = {iColor.x() * tint.x(), iColor.y() * tint.y(), iColor.z() * tint.z(), iColor.w() * tint.w()};
	data.cornerRadius = cornerRadius * iScale;
	data.borderWidth = borderWidth * iScale;
	data.borderColor = iBox.borderColor;
	data.shadowColor = shadowColor;
	data.shadowOffset = math::vec2{iBox.shadowOffset.x(), -iBox.shadowOffset.y()} * iScale;
	data.shadowBlur = iBox.shadowBlur * iScale;
	if (texture != nullptr && *texture && (*texture)->isLoaded()) {
		const auto textureSize = (*texture)->getSize();
		const auto width = static_cast<float>(textureSize.x());
		const auto height = static_cast<float>(textureSize.y());
		data.texture = *texture;
		data.sliceInsets = iBox.sliceInsets * iScale;
		data.sliceUv = {iBox.sliceInsets.x() / width, iBox.sliceInsets.y() / height, iBox.sliceInsets.z() / width,
						iBox.sliceInsets.w() / height};
	}
	return result;
}

auto hudRanks(const std::span<const HudNode> iNodes) -> std::vector<float> {
	std::vector<float> ranks;
	ranks.reserve(iNodes.size());
	size_t window = HudNode::noParent;
	entt::entity canvas = entt::null;
	float rank = 0.f;
	for (const auto& node: iNodes) {
		if (ranks.empty() || node.window != window || node.canvas != canvas) {
			rank += 1.f;
			window = node.window;
			canvas = node.canvas;
		}
		ranks.push_back(rank);
	}
	return ranks;
}

void HudPass::render(Scene& ioScene, const math::vec2ui& iViewport, const bool iEditorMode) {
	OWL_PROFILE_FUNCTION()

	auto* renderer = ioScene.getRenderer();
	if (renderer == nullptr)
		return;
	auto& ioRenderer = *renderer;
	drawMarkers(ioRenderer, ioScene, iViewport, iEditorMode);
	drawCanvases(ioRenderer, ioScene, ioScene, iViewport, iEditorMode);
	const auto hud = ioScene.getHud();
	Scene* const hudScene = hud && hud.get() != &ioScene ? hud.get() : nullptr;
	if (hudScene != nullptr)
		drawCanvases(ioRenderer, *hudScene, ioScene, iViewport, iEditorMode);
	if (!iEditorMode)
		drawSubtitles(ioRenderer, ioScene, iViewport);
	drawOverlays(ioRenderer, ioScene, hudScene, iViewport, iEditorMode);
}

}// namespace owl::scene::ui
