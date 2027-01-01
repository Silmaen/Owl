/**
 * @file SpeedCurveYaml.h
 * @author Silmaen
 * @date 01/01/2027
 * Copyright (c) 2027 All rights reserved.
 * All modification must get authorization from the author.
 */
#pragma once

#include "core/YamlEmitter.h"
#include "core/YamlNode.h"
#include "math/Curve.h"

namespace owl::scene {

/**
 * @brief
 *  Emit the `speedCurve` key of an animation: interpolation and keys, nothing when the curve is empty.
 * @param[in,out] ioEmitter Emitter positioned inside the map of the animation.
 * @param[in] iCurve Speed curve to write.
 */
void emitSpeedCurve(core::YamlEmitter& ioEmitter, const math::Curve& iCurve);

/**
 * @brief
 *  Emit a curve under a key: interpolation and keys, no key when the curve is empty.
 * @param[in,out] ioEmitter Emitter positioned inside a map.
 * @param[in] iKey Key of the curve.
 * @param[in] iCurve Curve to write.
 */
void emitCurve(core::YamlEmitter& ioEmitter, const char* iKey, const math::Curve& iCurve);

/**
 * @brief
 *  Read a curve map, a `speedCurve` or one of `emitCurve`; the curve is cleared first and left empty when the node is
 *  not a map.
 * @param[in] iNode YAML map of the curve.
 * @param[out] oCurve Curve filled with the keys read.
 */
void readSpeedCurve(const core::YamlNode& iNode, math::Curve& oCurve);

}// namespace owl::scene
