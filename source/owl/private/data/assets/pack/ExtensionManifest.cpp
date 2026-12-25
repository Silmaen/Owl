/**
 * @file ExtensionManifest.cpp
 * @author Silmaen
 * @date 15/11/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "owlpch.h"

#include "data/assets/pack/ExtensionManifest.h"

#include "core/FormatVersionYaml.h"
#include "core/YamlEmitter.h"

#include <algorithm>
#include <array>
#include <charconv>
#include <cstddef>
#include <cstdint>
#include <format>
#include <optional>
#include <string>
#include <string_view>
#include <system_error>
#include <variant>
#include <vector>

namespace owl::data::assets::pack {

namespace {

constexpr std::array<core::MigrationStep, 0> g_manifestMigrations{};
constexpr core::DocumentFormat g_manifestFormat{.name = "Extension manifest", .migrations = g_manifestMigrations};
constexpr std::string_view g_rootKey{"OwlExtension"};
constexpr size_t g_maxIdLength{64};

auto parseDependency(const core::YamlNode& iNode) -> std::optional<ExtensionDependency> {
	ExtensionDependency dependency;
	if (iNode.isScalar()) {
		dependency.id = iNode.as<std::string>();
	} else if (iNode.isMap()) {
		get(iNode, "id", dependency.id);
		if (const auto version = iNode["version"]; version) {
			const auto parsed = ExtensionVersion::parse(version.as<std::string>());
			if (!parsed)
				return std::nullopt;
			dependency.minVersion = *parsed;
		}
		if (const auto maxVersion = iNode["maxVersion"]; maxVersion) {
			const auto parsed = ExtensionVersion::parse(maxVersion.as<std::string>());
			if (!parsed)
				return std::nullopt;
			dependency.maxVersion = *parsed;
		}
	}
	if (!isValidExtensionId(dependency.id))
		return std::nullopt;
	return dependency;
}

auto readPatchValue(const core::YamlNode& iNode) -> data::table::CellValue {
	if (iNode.isQuoted())
		return iNode.as<std::string>();
	return ExtensionPatch::parseValue(iNode.as<std::string>());
}

auto parsePatch(const core::YamlNode& iNode) -> std::optional<ExtensionPatch> {
	if (!iNode.isMap())
		return std::nullopt;
	ExtensionPatch patch;
	get(iNode, "resource", patch.resource);
	get(iNode, "row", patch.patch.row);
	get(iNode, "field", patch.patch.field);
	std::string operation{"set"};
	get(iNode, "operation", operation);
	const auto parsed = data::table::parsePatchOperation(operation);
	if (patch.resource.empty() || patch.patch.row.empty() || !parsed)
		return std::nullopt;
	patch.patch.operation = *parsed;
	if (*parsed != data::table::PatchOperation::Remove) {
		const auto value = iNode["value"];
		if (!value || patch.patch.field.empty())
			return std::nullopt;
		patch.patch.value = readPatchValue(value);
	}
	return patch;
}

// A malformed layer is left out with a warning: the rest of the manifest stays usable.
auto parseRenderLayer(const core::YamlNode& iNode, const std::string_view iSourceName)
		-> std::optional<ExtensionRenderLayer> {
	if (!iNode.isMap()) {
		OWL_CORE_WARN("Extensions: Manifest '{}' has a render layer that is no map, skipped.", iSourceName)
		return std::nullopt;
	}
	ExtensionRenderLayer layer;
	get(iNode, "type", layer.type);
	get(iNode, "name", layer.name);
	const auto before = iNode["before"];
	const auto after = iNode["after"];
	if (layer.type.empty() || layer.name.empty() || (before && after)) {
		OWL_CORE_WARN("Extensions: Manifest '{}' has a malformed render layer (type, name, one anchor), skipped.",
					  iSourceName)
		return std::nullopt;
	}
	if (before) {
		layer.placement = LayerPlacement::Before;
		layer.anchor = before.isNull() ? std::string{} : before.as<std::string>();
	} else if (after && !after.isNull()) {
		layer.anchor = after.as<std::string>();
	}
	if (const auto config = iNode["config"]; config && config.isMap() && config.size() > 0)
		layer.config = config.emit();
	return layer;
}

void emitRenderLayers(core::YamlEmitter& ioOut, const std::vector<ExtensionRenderLayer>& iLayers) {
	ioOut << core::yaml::BeginSeq;
	for (const auto& layer: iLayers) {
		ioOut << core::yaml::BeginMap;
		ioOut << core::yaml::Key << "type" << core::yaml::Value << layer.type;
		ioOut << core::yaml::Key << "name" << core::yaml::Value << layer.name;
		if (!layer.anchor.empty())
			ioOut << core::yaml::Key << (layer.placement == LayerPlacement::Before ? "before" : "after")
				  << core::yaml::Value << layer.anchor;
		else if (layer.placement == LayerPlacement::Before)
			ioOut << core::yaml::Key << "before" << core::yaml::Value << core::yaml::DoubleQuoted << std::string{};
		if (!layer.config.empty())
			ioOut << core::yaml::Key << "config" << core::yaml::Value << core::YamlDocument{layer.config}.getRoot();
		ioOut << core::yaml::EndMap;
	}
	ioOut << core::yaml::EndSeq;
}

void readRenderLayers(const core::YamlNode& iNode, std::vector<ExtensionRenderLayer>& oLayers,
					  const std::string_view iSourceName) {
	for (const auto item: iNode)
		if (auto layer = parseRenderLayer(item, iSourceName); layer)
			oLayers.push_back(std::move(*layer));
}

void readPlugins(const core::YamlNode& iNode, std::vector<ExtensionPlugin>& oPlugins,
				 const std::string_view iSourceName) {
	for (const auto item: iNode) {
		ExtensionPlugin plugin;
		get(item, "name", plugin.name);
		if (const auto binaries = item["binaries"]; binaries && binaries.isMap())
			for (const auto path: binaries)
				if (path.isScalar())
					plugin.binaries.emplace(std::string{path.getKey()}, path.as<std::string>());
		if (plugin.name.empty()) {
			OWL_CORE_WARN("Extensions: Manifest '{}' has a native plugin without a name, skipped.", iSourceName)
			continue;
		}
		oPlugins.push_back(std::move(plugin));
	}
}

void readExtras(const core::YamlNode& iNode, ExtensionManifest& oManifest, const std::string_view iSourceName) {
	if (const auto layers = iNode["renderLayers"]; layers && layers.isSequence())
		readRenderLayers(layers, oManifest.renderLayers, iSourceName);
	if (const auto permissions = iNode["permissions"]; permissions && permissions.isSequence())
		oManifest.permissions = PermissionSet::fromNames(permissions.as<std::vector<std::string>>(), iSourceName);
	if (const auto plugins = iNode["plugins"]; plugins && plugins.isSequence())
		readPlugins(plugins, oManifest.plugins, iSourceName);
}

auto readFields(const core::YamlNode& iNode, ExtensionManifest& oManifest, const std::string_view iSourceName)
		-> std::optional<ManifestError> {
	get(iNode, "id", oManifest.id);
	if (!isValidExtensionId(oManifest.id)) {
		OWL_CORE_WARN("Extensions: Manifest '{}' has no valid 'id' ('{}').", iSourceName, oManifest.id)
		return ManifestError::InvalidId;
	}
	get(iNode, "name", oManifest.name);
	get(iNode, "author", oManifest.author);
	get(iNode, "description", oManifest.description);
	get(iNode, "loadOrder", oManifest.loadOrder);
	get(iNode, "script", oManifest.script);
	get(iNode, "editorScript", oManifest.editorScript);
	if (const auto version = iNode["version"]; version) {
		const auto parsed = ExtensionVersion::parse(version.as<std::string>());
		if (!parsed) {
			OWL_CORE_WARN("Extensions: Manifest '{}' has an invalid 'version'.", iSourceName)
			return ManifestError::InvalidVersion;
		}
		oManifest.version = *parsed;
	}
	if (const auto kind = iNode["kind"]; kind) {
		const auto parsed = parseKind(kind.as<std::string>());
		if (!parsed) {
			OWL_CORE_WARN("Extensions: Manifest '{}' names an unknown kind '{}'.", iSourceName, kind.as<std::string>())
			return ManifestError::UnknownKind;
		}
		oManifest.kind = *parsed;
	}
	if (const auto dependencies = iNode["dependencies"]; dependencies && dependencies.isSequence()) {
		for (const auto item: dependencies) {
			const auto dependency = parseDependency(item);
			if (!dependency) {
				OWL_CORE_WARN("Extensions: Manifest '{}' has an invalid dependency.", iSourceName)
				return ManifestError::InvalidDependency;
			}
			oManifest.dependencies.push_back(*dependency);
		}
	}
	if (const auto conflicts = iNode["conflicts"]; conflicts && conflicts.isSequence()) {
		for (const auto item: conflicts) {
			if (auto id = item.as<std::string>(); isValidExtensionId(id))
				oManifest.conflicts.push_back(std::move(id));
			else
				OWL_CORE_WARN("Extensions: Manifest '{}' names a conflict that is no valid id.", iSourceName)
		}
	}
	if (const auto patches = iNode["patches"]; patches && patches.isSequence()) {
		for (const auto item: patches) {
			const auto patch = parsePatch(item);
			if (!patch) {
				OWL_CORE_WARN("Extensions: Manifest '{}' has an invalid patch.", iSourceName)
				return ManifestError::InvalidPatch;
			}
			oManifest.patches.push_back(*patch);
		}
	}
	readExtras(iNode, oManifest, iSourceName);
	return std::nullopt;
}

}// namespace

auto ExtensionPatch::parseValue(const std::string_view iText) -> data::table::CellValue {
	if (iText.size() >= 2 && iText.front() == '"' && iText.back() == '"')
		return std::string{iText.substr(1, iText.size() - 2)};
	if (iText == "true" || iText == "false")
		return iText == "true";
	int64_t integer = 0;
	if (const auto [ptr, error] = std::from_chars(iText.data(), iText.data() + iText.size(), integer);
		error == std::errc{} && ptr == iText.data() + iText.size())
		return integer;
	double number = 0.;
	if (const auto [ptr, error] = std::from_chars(iText.data(), iText.data() + iText.size(), number);
		error == std::errc{} && ptr == iText.data() + iText.size())
		return number;
	return std::string{iText};
}

auto ExtensionPatch::formatValue(const data::table::CellValue& iValue) -> std::string {
	if (const auto* text = std::get_if<std::string>(&iValue); text != nullptr)
		return std::format("\"{}\"", *text);
	return data::table::formatValue(iValue);
}

auto getPermissionName(const ExtensionPermission iPermission) -> std::string_view {
	switch (iPermission) {
		case ExtensionPermission::Network:
			return "network";
		case ExtensionPermission::UserFiles:
			return "userFiles";
		case ExtensionPermission::Store:
			return "store";
		case ExtensionPermission::HostFunctions:
			return "hostFunctions";
		case ExtensionPermission::NativePlugins:
			return "nativePlugins";
	}
	return "network";
}

auto parsePermission(const std::string_view iName) -> std::optional<ExtensionPermission> {
	for (const auto permission: g_extensionPermissions)
		if (getPermissionName(permission) == iName)
			return permission;
	return std::nullopt;
}

auto PermissionSet::toString() const -> std::string {
	std::string text;
	for (const auto permission: g_extensionPermissions)
		if (has(permission))
			text += std::format("{}{}", text.empty() ? "" : ", ", getPermissionName(permission));
	return text;
}

auto PermissionSet::getNames() const -> std::vector<std::string> {
	std::vector<std::string> names;
	for (const auto permission: g_extensionPermissions)
		if (has(permission))
			names.emplace_back(getPermissionName(permission));
	return names;
}

auto PermissionSet::fromNames(const std::vector<std::string>& iNames, const std::string_view iSourceName)
		-> PermissionSet {
	PermissionSet set;
	for (const auto& name: iNames) {
		if (const auto permission = parsePermission(name); permission)
			set.add(*permission);
		else
			OWL_CORE_WARN("Extensions: '{}' names an unknown permission '{}', skipped.", iSourceName, name)
	}
	return set;
}

auto getKindName(const ExtensionKind iKind) -> std::string_view {
	switch (iKind) {
		case ExtensionKind::Data:
			return "Data";
		case ExtensionKind::Script:
			return "Script";
	}
	return "Data";
}

auto parseKind(const std::string_view iName) -> std::optional<ExtensionKind> {
	if (iName == "Data")
		return ExtensionKind::Data;
	if (iName == "Script")
		return ExtensionKind::Script;
	return std::nullopt;
}

auto ExtensionVersion::parse(const std::string_view iText) -> std::optional<ExtensionVersion> {
	ExtensionVersion version{.numbers = {0, 0, 0}};
	size_t index = 0;
	std::string_view rest = iText;
	while (true) {
		if (index >= version.numbers.size() || rest.empty())
			return std::nullopt;
		const auto dot = rest.find('.');
		const auto part = rest.substr(0, dot);
		uint32_t value = 0;
		if (const auto [ptr, error] = std::from_chars(part.data(), part.data() + part.size(), value);
			part.empty() || error != std::errc{} || ptr != part.data() + part.size())
			return std::nullopt;
		version.numbers.at(index++) = value;
		if (dot == std::string_view::npos)
			return version;
		rest = rest.substr(dot + 1);
	}
}

auto ExtensionVersion::toString() const -> std::string {
	return std::format("{}.{}.{}", numbers[0], numbers[1], numbers[2]);
}

auto describe(const ManifestError iError) -> std::string_view {
	switch (iError) {
		case ManifestError::Unreadable:
			return "the manifest is no YAML `OwlExtension` map";
		case ManifestError::NewerVersion:
			return "the manifest was written by a newer Owl";
		case ManifestError::InvalidId:
			return "the manifest has no valid id";
		case ManifestError::InvalidVersion:
			return "the manifest version is no `major.minor.patch`";
		case ManifestError::UnknownKind:
			return "the manifest kind is neither Data nor Script";
		case ManifestError::InvalidDependency:
			return "a dependency has no valid id or version";
		case ManifestError::InvalidPatch:
			return "a patch has no resource, row, known operation or value";
	}
	return "unknown manifest error";
}

auto isValidExtensionId(const std::string_view iId) -> bool {
	if (iId.empty() || iId.size() > g_maxIdLength)
		return false;
	const auto isAlnum = [](const char iChar) -> bool {
		return (iChar >= 'a' && iChar <= 'z') || (iChar >= '0' && iChar <= '9');
	};
	if (!isAlnum(iId.front()))
		return false;
	return std::ranges::all_of(iId, [&isAlnum](const char iChar) -> bool {
		return isAlnum(iChar) || iChar == '.' || iChar == '_' || iChar == '-';
	});
}

auto ExtensionManifest::parse(const std::string_view iText, const std::string_view iSourceName)
		-> expected<ExtensionManifest, ManifestError> {
	uniq<core::YamlDocument> rootDocument;
	try {
		rootDocument = mkUniq<core::YamlDocument>(std::string{iText});
	} catch (const core::YamlError& exception) {
		OWL_CORE_WARN("Extensions: Cannot parse manifest '{}': {}.", iSourceName, exception.what())
		return unexpected{ManifestError::Unreadable};
	}
	const auto root = rootDocument->getEditableRoot();
	if (!root.isMap()) {
		OWL_CORE_WARN("Extensions: Manifest '{}' is not a YAML map.", iSourceName)
		return unexpected{ManifestError::Unreadable};
	}
	if (const auto version = core::upgradeYamlDocument(g_manifestFormat, root, iSourceName); !version) {
		OWL_CORE_WARN("Extensions: Cannot read manifest '{}': {}.", iSourceName, core::describe(version.error()))
		return unexpected{ManifestError::NewerVersion};
	}
	const auto node = root[std::string{g_rootKey}];
	if (!node || !node.isMap()) {
		OWL_CORE_WARN("Extensions: Manifest '{}' has no '{}' map.", iSourceName, g_rootKey)
		return unexpected{ManifestError::Unreadable};
	}
	ExtensionManifest manifest;
	try {
		if (const auto error = readFields(node, manifest, iSourceName); error)
			return unexpected{*error};
	} catch (const core::YamlError& exception) {
		OWL_CORE_WARN("Extensions: Cannot read manifest '{}': {}.", iSourceName, exception.what())
		return unexpected{ManifestError::Unreadable};
	}
	return manifest;
}

auto ExtensionManifest::serialize() const -> std::string {
	core::YamlEmitter out;
	out << core::yaml::BeginMap;
	core::emitFormatVersion(out, g_manifestFormat);
	out << core::yaml::Key << std::string{g_rootKey} << core::yaml::Value << core::yaml::BeginMap;
	out << core::yaml::Key << "id" << core::yaml::Value << id;
	if (!name.empty())
		out << core::yaml::Key << "name" << core::yaml::Value << name;
	out << core::yaml::Key << "version" << core::yaml::Value << version.toString();
	out << core::yaml::Key << "kind" << core::yaml::Value << std::string{getKindName(kind)};
	out << core::yaml::Key << "loadOrder" << core::yaml::Value << loadOrder;
	if (!author.empty())
		out << core::yaml::Key << "author" << core::yaml::Value << author;
	if (!description.empty())
		out << core::yaml::Key << "description" << core::yaml::Value << description;
	if (!script.empty())
		out << core::yaml::Key << "script" << core::yaml::Value << script;
	if (!editorScript.empty())
		out << core::yaml::Key << "editorScript" << core::yaml::Value << editorScript;
	if (!dependencies.empty()) {
		out << core::yaml::Key << "dependencies" << core::yaml::Value << core::yaml::BeginSeq;
		for (const auto& dependency: dependencies) {
			out << core::yaml::BeginMap;
			out << core::yaml::Key << "id" << core::yaml::Value << dependency.id;
			out << core::yaml::Key << "version" << core::yaml::Value << dependency.minVersion.toString();
			if (dependency.maxVersion)
				out << core::yaml::Key << "maxVersion" << core::yaml::Value << dependency.maxVersion->toString();
			out << core::yaml::EndMap;
		}
		out << core::yaml::EndSeq;
	}
	if (!conflicts.empty())
		out << core::yaml::Key << "conflicts" << core::yaml::Value << core::yaml::Flow << conflicts;
	if (!patches.empty()) {
		out << core::yaml::Key << "patches" << core::yaml::Value << core::yaml::BeginSeq;
		for (const auto& [resource, patch]: patches) {
			out << core::yaml::BeginMap;
			out << core::yaml::Key << "resource" << core::yaml::Value << resource;
			out << core::yaml::Key << "row" << core::yaml::Value << patch.row;
			if (!patch.field.empty())
				out << core::yaml::Key << "field" << core::yaml::Value << patch.field;
			out << core::yaml::Key << "operation" << core::yaml::Value
				<< std::string{data::table::getPatchOperationName(patch.operation)};
			if (patch.operation != data::table::PatchOperation::Remove) {
				out << core::yaml::Key << "value" << core::yaml::Value;
				if (const auto* text = std::get_if<std::string>(&patch.value); text != nullptr)
					out << core::yaml::DoubleQuoted << *text;
				else
					out << data::table::formatValue(patch.value);
			}
			out << core::yaml::EndMap;
		}
		out << core::yaml::EndSeq;
	}
	if (!renderLayers.empty()) {
		out << core::yaml::Key << "renderLayers" << core::yaml::Value;
		emitRenderLayers(out, renderLayers);
	}
	if (!permissions.isEmpty()) {
		out << core::yaml::Key << "permissions" << core::yaml::Value << core::yaml::Flow << permissions.getNames();
	}
	if (!plugins.empty()) {
		out << core::yaml::Key << "plugins" << core::yaml::Value << core::yaml::BeginSeq;
		for (const auto& plugin: plugins) {
			out << core::yaml::BeginMap << core::yaml::Key << "name" << core::yaml::Value << plugin.name;
			out << core::yaml::Key << "binaries" << core::yaml::Value << core::yaml::BeginMap;
			for (const auto& [platform, path]: plugin.binaries)
				out << core::yaml::Key << platform << core::yaml::Value << path;
			out << core::yaml::EndMap << core::yaml::EndMap;
		}
		out << core::yaml::EndSeq;
	}
	out << core::yaml::EndMap;
	out << core::yaml::EndMap;
	return std::string{out.str()} + "\n";
}

auto ExtensionManifest::format() -> const core::DocumentFormat& { return g_manifestFormat; }

auto ExtensionManifest::getRequestedPermissions() const -> PermissionSet {
	auto requested = permissions;
	if (!plugins.empty())
		requested.add(ExtensionPermission::NativePlugins);
	return requested;
}

auto renderLayersToYaml(const std::vector<ExtensionRenderLayer>& iLayers) -> std::string {
	core::YamlEmitter out;
	emitRenderLayers(out, iLayers);
	return std::string{out.str()};
}

auto renderLayersFromYaml(const std::string_view iText, const std::string_view iSourceName)
		-> std::optional<std::vector<ExtensionRenderLayer>> {
	std::vector<ExtensionRenderLayer> layers;
	if (iText.find_first_not_of(" \t\r\n") == std::string_view::npos)
		return layers;
	try {
		const core::YamlDocument document{std::string{iText}};
		const auto root = document.getRoot();
		if (!root.isSequence())
			return std::nullopt;
		readRenderLayers(root, layers, iSourceName);
	} catch (const core::YamlError& exception) {
		OWL_CORE_WARN("Extensions: Cannot read the render layers of '{}': {}.", iSourceName, exception.what())
		return std::nullopt;
	}
	return layers;
}

}// namespace owl::data::assets::pack
