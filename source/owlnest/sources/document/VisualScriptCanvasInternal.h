/**
 * @file VisualScriptCanvasInternal.h
 * @author Silmaen
 * @date 15/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#pragma once

#include "VisualScriptCanvas.h"

#include <core/Macros.h>
#include <gui/widgets/NodeStyle.h>

OWL_DIAG_PUSH
OWL_DIAG_DISABLE_CLANG("-Wreserved-identifier")
#include <imgui.h>
OWL_DIAG_POP

#include <array>
#include <cstddef>
#include <optional>
#include <span>
#include <string>
#include <string_view>

namespace owl::nest {

namespace vs = script::visual;

// Helpers shared by the files of `VisualScriptCanvas`.
namespace vscdetail {

inline constexpr float g_headerHeight = 30.f;

inline constexpr float g_rowHeight = 26.f;

inline constexpr float g_bodyTop = 6.f;

inline constexpr float g_bodyBottom = 8.f;

inline constexpr float g_padding = 12.f;

inline constexpr float g_pinRadius = 5.f;

inline constexpr float g_pinSpace = 20.f;

inline constexpr float g_columnGap = 28.f;

inline constexpr float g_fieldGap = 6.f;

inline constexpr float g_minWidth = 140.f;

inline constexpr float g_glyphWidth = 22.f;

inline constexpr float g_fieldZoom = 0.55f;

inline constexpr float g_labelZoom = 0.4f;

inline constexpr float g_snap = 8.f;

// Smallest width or height a group keeps, canvas units.
inline constexpr float g_minGroupSize = 80.f;

// Size of a reroute node, canvas units.
inline constexpr std::array g_rerouteSize{40.f, 22.f};

auto rgb(float iRed, float iGreen, float iBlue) -> math::vec4;

auto toU32(const math::vec4& iColor, float iAlpha = 1.f) -> ImU32;

auto scaled(const math::vec4& iColor, float iFactor) -> math::vec4;

auto lighter(const math::vec4& iColor, float iAmount) -> math::vec4;

auto valueOf(const vs::GraphNode& iNode, const std::string& iKey) -> std::string;

auto isCompactNode(const vs::GraphNode& iNode) -> bool;

// `get_position` reads `Get Position`.
auto humanize(std::string_view iName) -> std::string;

auto isDefaultExec(const vs::PinSpec& iPin) -> bool;

// Width of the inline value field of an unlinked input, 0 for a type typed nowhere.
auto fieldWidth(vs::PinType iType) -> float;

auto parseFloats(const std::string& iText, std::span<float> oValues) -> bool;

auto joinFloats(std::span<const float> iValues) -> std::string;

auto componentCount(const vs::PinSpec& iPin) -> size_t;

// Inline value field of an unlinked input, at the cursor; returns the new text when it changed.
auto editField(const vs::PinSpec& iPin, const std::string& iValue) -> std::optional<std::string>;

auto toVec(const ImVec2& iPoint) -> math::vec2f;

auto measureWithImGui(std::string_view iText) -> float;

}// namespace vscdetail

}// namespace owl::nest
