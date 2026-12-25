/**
 * @file ExtensionManifest.h
 * @author Silmaen
 * @date 15/11/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#pragma once

#include "core/Core.h"
#include "core/FormatVersion.h"
#include "core/expected.h"
#include "data/assets/pack/ExtensionPermission.h"
#include "data/table/DataTable.h"

#include <array>
#include <compare>
#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace owl::data::assets::pack {

/// Name of the manifest at the root of an extension pack (`.owlmod` file or source folder).
constexpr std::string_view g_extensionManifestEntry{"extension.yml"};

/// Folder of a project holding its extension packs, one sub-folder per pack.
constexpr std::string_view g_projectExtensionsFolder{"extensions"};

/// File extension of a packed extension: the same `.owlpack` format, holding a manifest.
constexpr std::string_view g_extensionPackExtension{".owlmod"};

/**
 * @brief
 *  What an extension pack adds, which decides what the loader mounts of it.
 */
enum struct ExtensionKind : uint8_t {
	Data,///< Assets only (textures, sounds, scenes, documents); its scripts are not mounted.
	Script///< Assets and scripts (Lua, visual scripts).
};

/**
 * @brief
 *  Name of an extension kind, as the manifest writes it.
 * @param[in] iKind The kind.
 * @return `Data` or `Script`.
 */
[[nodiscard]] OWL_API auto getKindName(ExtensionKind iKind) -> std::string_view;

/**
 * @brief
 *  Parse the name of an extension kind (case sensitive).
 * @param[in] iName The name.
 * @return The kind, or nothing for an unknown name.
 */
[[nodiscard]] OWL_API auto parseKind(std::string_view iName) -> std::optional<ExtensionKind>;

/**
 * @brief
 *  Version of an extension pack: `major.minor.patch`, compared number by number.
 */
struct OWL_API ExtensionVersion {
	/// The three numbers: major, minor, patch.
	std::array<uint32_t, 3> numbers{1, 0, 0};

	/**
	 * @brief
	 *  Parse a version: one to three dot-separated numbers (`2`, `1.4`, `1.4.2`), the missing ones zero.
	 * @param[in] iText The text.
	 * @return The version, or nothing when the text is no version.
	 */
	[[nodiscard]] static auto parse(std::string_view iText) -> std::optional<ExtensionVersion>;

	/**
	 * @brief
	 *  Write the version as `major.minor.patch`.
	 * @return The text.
	 */
	[[nodiscard]] auto toString() const -> std::string;

	/**
	 * @brief
	 *  Compare two versions number by number.
	 * @param[in] iOther The other version.
	 * @return The ordering.
	 */
	auto operator<=>(const ExtensionVersion& iOther) const -> std::strong_ordering = default;

	/**
	 * @brief
	 *  Equality of two versions.
	 * @param[in] iOther The other version.
	 * @return True when every number is equal.
	 */
	auto operator==(const ExtensionVersion& iOther) const -> bool = default;
};

/**
 * @brief
 *  An extension pack another one needs, mounted before it.
 */
struct OWL_API ExtensionDependency {
	/// Id of the pack needed.
	std::string id;
	/// Lowest version of it accepted.
	ExtensionVersion minVersion{.numbers = {0, 0, 0}};
	/// Highest version of it accepted (`maxVersion`); nothing for no upper bound.
	// NOLINTNEXTLINE(readability-redundant-member-init) designated initializers may omit it
	std::optional<ExtensionVersion> maxVersion{};

	/**
	 * @brief
	 *  Equality of two dependencies.
	 * @param[in] iOther The other dependency.
	 * @return True when the id and the version are equal.
	 */
	auto operator==(const ExtensionDependency& iOther) const -> bool = default;
};

/**
 * @brief
 *  A change an extension pack makes to a row of a data table of the game (`patches:` of the manifest).
 */
struct OWL_API ExtensionPatch {
	/// Asset path of the `.owltable` (`data/towers.owltable`).
	std::string resource;
	/// The change.
	data::table::TablePatch patch;

	/**
	 * @brief
	 *  Read the value of a patch from its text: `"text"` (quoted) is a string, `true` / `false` a boolean, a whole number
	 *  an integer, another number a real, anything else a string.
	 * @param[in] iText The text.
	 * @return The value.
	 */
	[[nodiscard]] static auto parseValue(std::string_view iText) -> data::table::CellValue;

	/**
	 * @brief
	 *  Write the value of a patch as `parseValue` reads it back (a string between double quotes).
	 * @param[in] iValue The value.
	 * @return The text.
	 */
	[[nodiscard]] static auto formatValue(const data::table::CellValue& iValue) -> std::string;

	/**
	 * @brief
	 *  Equality of two patches.
	 * @param[in] iOther The other patch.
	 * @return True when the resource and the change are equal.
	 */
	auto operator==(const ExtensionPatch& iOther) const -> bool = default;
};

/**
 * @brief
 *  Where a render layer of a pack goes in the renderer stack of the game, next to its anchor.
 */
enum struct LayerPlacement : uint8_t {
	After,///< Right after the anchor; at the end of the stack (drawn last) without an anchor.
	Before///< Right before the anchor; at the start of the stack (drawn first) without an anchor.
};

/**
 * @brief
 *  A layer an extension pack inserts into the renderer stack of the game (`renderLayers:` of the manifest).
 */
struct OWL_API ExtensionRenderLayer {
	/// Family of the layer, a type key of `renderer::RenderLayerFactory` (`RendererParticles`).
	std::string type;
	/// Instance name of the layer, unique in the stack (what a `RendererTag` names).
	std::string name;
	/// Side of the anchor the layer goes on.
	LayerPlacement placement{LayerPlacement::After};
	/// Name of the layer it goes next to; empty for the end (`After`) or the start (`Before`) of the stack.
	std::string anchor;
	/// Configuration of the layer, as YAML text of a map (the `DefaultConfig` of a stack entry); empty for none.
	std::string config;

	/**
	 * @brief
	 *  Equality of two layers.
	 * @param[in] iOther The other layer.
	 * @return True when every field is equal.
	 */
	auto operator==(const ExtensionRenderLayer& iOther) const -> bool = default;
};

/**
 * @brief
 *  A native plugin an extension pack carries (`plugins:` of the manifest): one binary per platform.
 */
struct OWL_API ExtensionPlugin {
	/// Name of the plugin, what its binary says of itself (`OwlPluginInfo::name`).
	std::string name;
	/// Asset path in the pack of the binary of each platform (`linux-x64`, `windows-x64`, `android-arm64`...).
	std::map<std::string, std::string> binaries;

	/**
	 * @brief
	 *  Equality of two plugins.
	 * @param[in] iOther The other plugin.
	 * @return True when the name and the binaries are equal.
	 */
	auto operator==(const ExtensionPlugin& iOther) const -> bool = default;
};

/**
 * @brief
 *  Why a manifest cannot be read.
 */
enum struct ManifestError : uint8_t {
	Unreadable,///< Not YAML, or no `OwlExtension` map.
	NewerVersion,///< Written by a newer Owl (`FormatVersion`).
	InvalidId,///< No `id`, or one `isValidExtensionId` refuses.
	InvalidVersion,///< A `version` that is no version.
	UnknownKind,///< A `kind` that is neither `Data` nor `Script`.
	InvalidDependency,///< A dependency without a valid id or with an invalid version.
	InvalidPatch///< A patch without resource, row, a known operation, or a value it needs.
};

/**
 * @brief
 *  Human-readable description of a manifest error.
 * @param[in] iError The error.
 * @return A short sentence fragment.
 */
[[nodiscard]] OWL_API auto describe(ManifestError iError) -> std::string_view;

/**
 * @brief
 *  Check an extension id: 1 to 64 characters among lower-case letters, digits, `.`, `_` and `-`, starting with a
 *  letter or a digit (`demo.recolour`).
 * @param[in] iId The id.
 * @return True when valid.
 */
[[nodiscard]] OWL_API auto isValidExtensionId(std::string_view iId) -> bool;

/**
 * @brief
 *  Manifest of an extension pack (`extension.yml`): one format for game mods and for data, script and Owl Nest plugins.
 *
 * The same pack is loaded by a game as a mod, by a project or Owl Nest as a plugin; the host decides the role, the
 * manifest only says what the pack is.
 */
struct OWL_API ExtensionManifest {
	/**
	 * @brief
	 *  The format of a `extension.yml` manifest: its version and its migration steps.
	 * @return The format descriptor.
	 */
	[[nodiscard]] static auto format() -> const core::DocumentFormat&;

	/// Unique id (`isValidExtensionId`), what dependencies name.
	std::string id;
	/// Display name; the id when empty.
	std::string name;
	/// Version of the pack.
	ExtensionVersion version;
	/// What the pack adds.
	ExtensionKind kind{ExtensionKind::Data};
	/// Rank among the packs that do not depend on each other: lower first, the later one wins an override.
	int32_t loadOrder{0};
	/// Author or studio.
	std::string author;
	/// Short description.
	std::string description;
	/// Packs mounted before this one.
	std::vector<ExtensionDependency> dependencies;
	/// Ids of packs this one cannot be mounted with: the pack is left out when one of them is mounted.
	// NOLINTNEXTLINE(readability-redundant-member-init) designated initializers may omit it
	std::vector<std::string> conflicts{};
	/// Changes made to the rows of data tables, applied in the order of the list, the packs in load order.
	// NOLINTNEXTLINE(readability-redundant-member-init) designated initializers may omit it
	std::vector<ExtensionPatch> patches{};
	/// Entry script of a `Script` pack (asset path, `scripts/mymod/main.lua`), run while a scene plays; empty for none.
	std::string script;
	/// Entry script of an Owl Nest plugin (asset path, `editor/mymod/main.lua`), run by the editor; empty for none.
	std::string editorScript{};// NOLINT(readability-redundant-member-init) callers may omit it
	/// Layers inserted into the renderer stack of the game, in the order of the list, the packs in load order.
	// NOLINTNEXTLINE(readability-redundant-member-init) designated initializers may omit it
	std::vector<ExtensionRenderLayer> renderLayers{};
	/// What the scripts of the pack may reach beyond the game (`permissions:`); the game may refuse some.
	// NOLINTNEXTLINE(readability-redundant-member-init) designated initializers may omit it
	PermissionSet permissions{};
	/// Native plugins of the pack; a pack naming one asks for the `nativePlugins` permission.
	// NOLINTNEXTLINE(readability-redundant-member-init) designated initializers may omit it
	std::vector<ExtensionPlugin> plugins{};

	/**
	 * @brief
	 *  The permissions the pack asks for: those of `permissions`, and `nativePlugins` when it names plugins.
	 * @return The permissions.
	 */
	[[nodiscard]] auto getRequestedPermissions() const -> PermissionSet;

	/**
	 * @brief
	 *  Read a manifest from its YAML text; an older format version is migrated.
	 * @param[in] iText The YAML text.
	 * @param[in] iSourceName Name of the source, for the log.
	 * @return The manifest, or why it cannot be read.
	 */
	[[nodiscard]] static auto parse(std::string_view iText, std::string_view iSourceName)
			-> expected<ExtensionManifest, ManifestError>;

	/**
	 * @brief
	 *  Write the manifest as YAML (`FormatVersion`, then the `OwlExtension` map).
	 * @return The YAML text.
	 */
	[[nodiscard]] auto serialize() const -> std::string;

	/**
	 * @brief
	 *  Name shown to the user: the name, or the id when it has none.
	 * @return The display name.
	 */
	[[nodiscard]] auto getDisplayName() const -> const std::string& { return name.empty() ? id : name; }

	/**
	 * @brief
	 *  Equality of two manifests.
	 * @param[in] iOther The other manifest.
	 * @return True when every field is equal.
	 */
	auto operator==(const ExtensionManifest& iOther) const -> bool = default;
};

/**
 * @brief
 *  Write render layers as the `renderLayers:` list of a manifest writes them (a YAML sequence).
 * @param[in] iLayers The layers.
 * @return The YAML text.
 */
[[nodiscard]] OWL_API auto renderLayersToYaml(const std::vector<ExtensionRenderLayer>& iLayers) -> std::string;

/**
 * @brief
 *  Read render layers from the YAML text of a `renderLayers:` list; a malformed layer is skipped with a warning.
 * @param[in] iText The YAML text; empty for no layer.
 * @param[in] iSourceName Where the text comes from, for the log.
 * @return The layers, or nothing when the text is no YAML sequence.
 */
[[nodiscard]] OWL_API auto renderLayersFromYaml(std::string_view iText, std::string_view iSourceName)
		-> std::optional<std::vector<ExtensionRenderLayer>>;

}// namespace owl::data::assets::pack
