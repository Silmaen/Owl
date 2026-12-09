/**
 * @file SerializerImpl.h
 * @author Silmaen
 * @date 1/29/25
 * Copyright (c) 2025 All rights reserved.
 * All modification must get authorization from the author.
 */

#pragma once
#include "core/Core.h"
#include "core/YamlEmitter.h"
#include "core/YamlNode.h"
#include "math/YamlSerializers.h"

namespace owl::app {
class EngineContext;
}// namespace owl::app

namespace owl::core {
/**
 * @brief
 *  Implementation structure for the Serializer class.
 *
 * Writing goes to `emitter`, a rapidyaml tree. Components read their value from `node`; format migrations edit
 * `document`, an editable view of the parsed tree.
 */
struct SerializerImpl {
	/// YAML Emitter.
	YamlEmitter emitter;
	/// Read-only view of the value being deserialized (owned by `source` or by the caller).
	YamlNode node;
	/// Parsed text that owns `node`, when this serializer owns it.
	shared<const YamlDocument> source;
	/// Editable view of the document being migrated (owned by the caller).
	YamlRef document;
	/// Engine context of the scene being read (its renderer resolves the textures), null outside a scene.
	app::EngineContext* engineContext = nullptr;
};

}// namespace owl::core
