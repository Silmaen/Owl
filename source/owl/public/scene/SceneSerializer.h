/**
 * @file SceneSerializer.h
 * @author Silmaen
 * @date 27/12/2022
 * Copyright (c) 2022 All rights reserved.
 * All modification must get authorization from the author.
 */

#pragma once

#include "DocumentKind.h"
#include "Entity.h"
#include "Scene.h"
#include "core/FormatVersion.h"
#include "core/Serializer.h"
#include "core/YamlNode.h"
#include "core/expected.h"
#include "math/vectors.h"

#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

namespace owl::scene {

/**
 * @brief
 *  Reason why a scene could not be loaded.
 */
enum struct SceneLoadError : uint8_t {
	FileUnreadable,///< The scene file does not exist or cannot be read.
	InvalidYaml,///< The data is not valid YAML.
	NotAScene,///< The YAML has no `Scene` key (`Hud` for a HUD), or its top-level layout is not a scene.
	InvalidEntity,///< An entity is malformed (missing `Entity` id, field of the wrong type...).
	InvalidFormatVersion,///< The `FormatVersion` field is not a positive integer.
	NewerFormatVersion,///< The file was created by a newer version of Owl.
	MigrationFailed,///< The file could not be migrated from its format version to the current one.
};

/**
 * @brief
 *  Human-readable description of a scene load error.
 * @param[in] iError The error.
 * @return A short sentence fragment describing the error.
 */
[[nodiscard]] OWL_API auto describe(SceneLoadError iError) -> std::string_view;

/**
 * @brief
 *  What the user can do to fix a scene load error.
 * @param[in] iError The error.
 * @return A short imperative sentence fragment, logged after `Fix:`.
 */
[[nodiscard]] OWL_API auto fixHint(SceneLoadError iError) -> std::string_view;

/// Result of a scene load: nothing on success, the failure reason otherwise.
using SceneLoadResult = expected<void, SceneLoadError>;

/**
 * @brief
 *  Outcome of the CPU-only YAML parse phase used by the async scene-load path.
 *
 * `SceneSerializer::parseBuffer` produces one of these on a worker thread
 * (no engine, no entity, no GPU touch). The main thread then feeds it
 * back to `SceneSerializer::applyParsed`, which walks the parsed tree and
 * actually populates the bound scene.
 */
struct OWL_API ParsedScene {
	/// Opaque handle to the parsed YAML root. Empty when `valid` is false.
	shared<core::Serializer> serializer;
	/// Scene name extracted from the YAML header (informational; may be empty).
	std::string sceneName;
	/// File path or pack entry the buffer came from, named in the error messages.
	std::string sourceName;
	/// True when the buffer parsed cleanly and looked like a scene file.
	bool valid = false;
	/// The document the buffer was parsed as.
	DocumentKind kind = DocumentKind::Scene;
	/// Optional human-readable error message when `valid` is false.
	std::string error;
	/// Failure reason when `valid` is false.
	SceneLoadError failure = SceneLoadError::InvalidYaml;
};
/**
 * @brief
 *  Class use to serialize of deserialize the scene.
 */
class OWL_API SceneSerializer {
public:
	/**
	 * @brief
	 *  Constructor reading and writing the document the scene was loaded from (a new scene is an `.owl` scene).
	 * @param[in] iScene The attached scene.
	 */
	explicit SceneSerializer(const shared<Scene>& iScene);

	/**
	 * @brief
	 *  Constructor reading and writing a given document.
	 * @param[in] iScene The attached scene.
	 * @param[in] iKind The document the serializer reads and writes.
	 */
	SceneSerializer(const shared<Scene>& iScene, DocumentKind iKind);

	/**
	 * @brief
	 *  Format descriptor of the scene files (`.owl`) or of the HUD files (`.owlhud`), with its migration chain.
	 * @param[in] iKind The document.
	 * @return The format of the document.
	 */
	[[nodiscard]] static auto format(DocumentKind iKind = DocumentKind::Scene) -> const core::DocumentFormat&;

	/**
	 * @brief
	 *  Save the scene into a file, atomically (see `platform::writeFileAtomic`).
	 * @param[in] iFilepath The file where to save.
	 * @return True on success; on failure the previous file is left untouched.
	 */
	[[nodiscard]] auto serialize(const std::filesystem::path& iFilepath) const -> bool;

	/**
	 * @brief
	 *  Serialize the scene to a YAML string.
	 * @return The YAML string.
	 */
	[[nodiscard]] auto serializeToString() const -> std::string;

	/**
	 * @brief
	 *  Write the scene as the next value of a serializer being written, without any text in between.
	 * @param[in] ioOut The serializer (its emitter, at a value position).
	 */
	void serialize(const core::Serializer& ioOut) const;

	/**
	 * @brief
	 *  Load the scene from a file (read as the document the serializer was built for).
	 *
	 * Same validation and rollback as `applyParsed`.
	 * @param[in] iFilepath The file to load.
	 * @return Nothing on success, the failure reason otherwise.
	 */
	[[nodiscard]] auto deserialize(const std::filesystem::path& iFilepath) const -> SceneLoadResult;

	/**
	 * @brief
	 *  Load the scene from a memory buffer.
	 * @param[in] iData The raw YAML data.
	 * @param[in] iSourceName Optional source name for error messages.
	 * @return Nothing on success, the failure reason otherwise.
	 */
	[[nodiscard]] auto deserializeFromBuffer(const std::vector<uint8_t>& iData,
											 const std::string& iSourceName = "<buffer>") const -> SceneLoadResult;

	/**
	 * @brief
	 *  Parse the YAML buffer on a worker thread. CPU-only — does NOT touch
	 *  entities, GPU textures or any engine global; safe to call from any
	 *  Taskflow worker. The result feeds into `applyParsed` on the main
	 *  thread to actually populate the scene.
	 * @param[in] iData The raw YAML data.
	 * @param[in] iSourceName Optional source name for error messages.
	 * @param[in] iKind The document expected.
	 * @return A `ParsedScene` whose `valid` flag tells whether the parse
	 *         succeeded; the `error` field carries the failure reason on miss.
	 */
	[[nodiscard]] static auto parseBuffer(const std::vector<uint8_t>& iData,
										  const std::string& iSourceName = "<buffer>",
										  DocumentKind iKind = DocumentKind::Scene) -> ParsedScene;

	/**
	 * @brief
	 *  Apply a `ParsedScene` produced by `parseBuffer` to the bound scene.
	 *  Must run on the main thread (creates entities and may create GPU
	 *  textures via the async texture path).
	 *
	 * An older format version is migrated first (see `core::upgradeDocument`), a newer one is refused.
	 * The data is validated on the way: a malformed entity aborts the load and
	 * removes every entity it already created (the bound scene is left as it was).
	 * Recoverable corruption is repaired with a warning: a duplicated UUID gets a
	 * fresh one, a missing parent or a hierarchy cycle is moved to the root
	 * (see `Scene::rebuildHierarchyChildren`).
	 * @param[in] iParsed The parsed YAML — typically produced on a worker.
	 * @return Nothing when the scene populated cleanly, the failure reason otherwise.
	 */
	[[nodiscard]] auto applyParsed(const ParsedScene& iParsed) const -> SceneLoadResult;

	/**
	 * @brief
	 *  Add the entities of a parsed scene to the bound scene, which keeps its settings (renderers, physics, origin,
	 *  HUD, script): the additive load of the world partition. Must run on the main thread.
	 *
	 * A root without a `WorldPosition` is moved by the offset; a root with one keeps its world position. An identifier
	 * already used in the bound scene gets a fresh one. A malformed entity aborts the merge and removes the entities
	 * already added.
	 * @param[in] iParsed The parsed scene.
	 * @param[in] iOffset Translation of the roots, in the bound scene's float space.
	 * @return The entities added, or the failure reason.
	 */
	[[nodiscard]] auto mergeParsed(const ParsedScene& iParsed, const math::vec3& iOffset) const
			-> expected<std::vector<Entity>, SceneLoadError>;

	/**
	 * @brief
	 *  Serialize a single entity to a YAML string.
	 * @param[in] iEntity The entity to serialize.
	 * @return The YAML string for this entity.
	 */
	[[nodiscard]] static auto serializeEntityToString(const Entity& iEntity) -> std::string;

	/**
	 * @brief
	 *  Write a single entity as the next value of a serializer being written.
	 * @param[in] iEntity The entity to serialize.
	 * @param[in] ioOut The serializer (its emitter, at a value position).
	 */
	static void serializeEntity(const Entity& iEntity, const core::Serializer& ioOut);

	/**
	 * @brief
	 *  Deserialize a single entity from a YAML string into a scene.
	 * @param[in] ioScene The scene to create the entity in.
	 * @param[in] iYamlData The YAML string (as produced by serializeEntityToString).
	 * @return True if successful.
	 */
	[[nodiscard]] static auto deserializeEntityFromString(const shared<Scene>& ioScene, const std::string& iYamlData)
			-> bool;

	/**
	 * @brief
	 *  Apply a serialized entity onto an existing entity, in place.
	 *
	 * Tag, Transform, Visibility and every optional component take the state stored in the YAML;
	 * optional components absent from it are removed, and a component whose YAML is unchanged is
	 * left untouched (its runtime state survives). The entity handle, its UUID and its `Hierarchy`
	 * component are preserved, so children stay attached and cached handles stay valid.
	 * @param[in] iEntity The entity to update.
	 * @param[in] iYamlData The YAML string (as produced by serializeEntityToString) of the same entity.
	 * @return True if successful; false when the YAML is invalid or describes another entity.
	 */
	[[nodiscard]] static auto applyEntityFromString(const Entity& iEntity, const std::string& iYamlData) -> bool;

	/**
	 * @brief
	 *  Apply an entity held in a YAML tree onto an existing entity, in place (`applyEntityFromString`).
	 * @param[in] iEntity The entity to update.
	 * @param[in] iNode The entity map (`Entity: <uuid>` and its components).
	 * @return True if successful; false when the tree describes another entity.
	 */
	[[nodiscard]] static auto applyEntity(const Entity& iEntity, const core::YamlNode& iNode) -> bool;

	/**
	 * @brief
	 *  Serialize a single component of an entity to a YAML string.
	 *
	 * Much cheaper than `serializeEntityToString` when only one component matters, e.g. to detect
	 * whether an edit changed it.
	 * @param[in] iEntity The entity holding the component.
	 * @param[in] iComponentKey The component key (`Component::key()`).
	 * @return A one-key YAML map (`<key>: …`), or an empty string when the entity lacks the component or
	 *  the key names no serializable component.
	 */
	[[nodiscard]] static auto serializeComponentToString(const Entity& iEntity, std::string_view iComponentKey)
			-> std::string;

	/**
	 * @brief
	 *  Replace one component in a serialized entity.
	 * @param[in] iEntityYaml The entity YAML (as produced by serializeEntityToString).
	 * @param[in] iComponentKey The component key (`Component::key()`).
	 * @param[in] iComponentYaml The component YAML (as produced by serializeComponentToString); an empty
	 *  string removes the component from the entity YAML.
	 * @return The entity YAML holding the given component state, or an empty string when either YAML is
	 *  invalid.
	 */
	[[nodiscard]] static auto replaceComponentInString(const std::string& iEntityYaml, std::string_view iComponentKey,
													   const std::string& iComponentYaml) -> std::string;

private:
	/**
	 * @brief
	 *  Write a document atomically.
	 * @param[in] iFilepath The file.
	 * @param[in] iText The document.
	 * @return True on success.
	 */
	static auto writeText(const std::filesystem::path& iFilepath, const std::string& iText) -> bool;

	/// Parent Scene.
	shared<Scene> mp_scene;
	/// The document read and written.
	DocumentKind m_kind = DocumentKind::Scene;
};
}// namespace owl::scene
