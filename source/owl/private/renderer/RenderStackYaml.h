/**
 * @file RenderStackYaml.h
 * @author Silmaen
 * @date 08/10/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */
#pragma once

#include "core/YamlEmitter.h"
#include "core/YamlNode.h"
#include "renderer/RenderStack.h"

#include <string>

/**
 * @brief
 *  YAML node conversions of the render-stack configuration, for the engine's own serializers.
 *
 * The public structures hold YAML text; these helpers convert between that text and trees inside the engine.
 */
namespace owl::renderer {

/**
 * @brief
 *  Parse YAML text into a document.
 * @param[in] iYaml The YAML text.
 * @return The document, with a null root when the text is empty or does not parse.
 */
[[nodiscard]] auto parseYamlText(const std::string& iYaml) -> uniq<core::YamlDocument>;

/**
 * @brief
 *  Dump a node to YAML text.
 * @param[in] iNode The node.
 * @return The text, empty for an undefined, null or empty node.
 */
[[nodiscard]] auto dumpYamlText(const core::YamlNode& iNode) -> std::string;

/**
 * @brief
 *  Write a project stack config as the next value of an emitter.
 * @param[in,out] ioOut The emitter.
 * @param[in] iConfig The config, written as a sequence of maps.
 */
void emitStack(core::YamlEmitter& ioOut, const RendererStackConfig& iConfig);

/**
 * @brief
 *  Parse a project stack config from a YAML node (see `RendererStackConfig::fromYaml`).
 * @param[in] iNode The sequence node.
 * @return The parsed config.
 */
[[nodiscard]] auto stackFromYaml(const core::YamlNode& iNode) -> RendererStackConfig;

/**
 * @brief
 *  Write a scene enable/override config as the next value of an emitter.
 * @param[in,out] ioOut The emitter.
 * @param[in] iConfig The config, written as a sequence of maps.
 */
void emitEnabled(core::YamlEmitter& ioOut, const EnabledRenderersConfig& iConfig);

/**
 * @brief
 *  Parse a scene enable/override config from a YAML node.
 * @param[in] iNode The sequence node.
 * @return The parsed config.
 */
[[nodiscard]] auto enabledFromYaml(const core::YamlNode& iNode) -> EnabledRenderersConfig;

}// namespace owl::renderer
