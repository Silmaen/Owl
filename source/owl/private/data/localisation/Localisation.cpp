/**
 * @file Localisation.cpp
 * @author Silmaen
 * @date 29/10/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */
#include "owlpch.h"

#include "data/localisation/Localisation.h"

#include "core/FormatVersionYaml.h"
#include "core/YamlEmitter.h"
#include "platform/AtomicFile.h"

#include <algorithm>
#include <array>
#include <fstream>
#include <iterator>
#include <ranges>
#include <set>
#include <sstream>
#include <string>

namespace owl::data::localisation {

namespace {

constexpr std::array<core::MigrationStep, 0> g_localisationMigrations{};
constexpr core::DocumentFormat g_localisationFormat{.name = "Localisation", .migrations = g_localisationMigrations};

auto parseLanguage(const core::YamlNode& iNode) -> std::optional<Language> {
	const auto code = iNode["code"].as<std::string>("");
	if (code.empty())
		return std::nullopt;
	return Language{.code = code,
					.name = iNode["name"].as<std::string>(code),
					.font = iNode["font"].as<std::string>(""),
					.exported = iNode["export"].as<bool>(true)};
}

auto parseString(const core::YamlNode& iNode) -> std::optional<LocalisedString> {
	const auto key = iNode["key"].as<std::string>("");
	if (key.empty())
		return std::nullopt;
	LocalisedString entry{.key = key, .table = iNode["table"].as<std::string>(""), .values = {}};
	if (const auto values = iNode["values"]; values && values.isMap())
		for (const auto value: values) entry.values[std::string{value.getKey()}] = value.as<std::string>();
	return entry;
}

}// namespace

auto Localisation::format() -> const core::DocumentFormat& { return g_localisationFormat; }

auto Localisation::serializeToString() const -> std::string {
	core::YamlEmitter out;
	out << core::yaml::BeginMap;
	out << core::yaml::Key << "Localisation" << core::yaml::Value << "";
	core::emitFormatVersion(out, g_localisationFormat);
	out << core::yaml::Key << "fallback" << core::yaml::Value << fallback;
	out << core::yaml::Key << "languages" << core::yaml::Value << core::yaml::BeginSeq;
	for (const auto& language: languages) {
		out << core::yaml::Flow << core::yaml::BeginMap;
		out << core::yaml::Key << "code" << core::yaml::Value << language.code;
		out << core::yaml::Key << "name" << core::yaml::Value << language.name;
		if (!language.font.empty())
			out << core::yaml::Key << "font" << core::yaml::Value << language.font;
		out << core::yaml::Key << "export" << core::yaml::Value << language.exported;
		out << core::yaml::EndMap;
	}
	out << core::yaml::EndSeq;
	out << core::yaml::Key << "strings" << core::yaml::Value << core::yaml::BeginSeq;
	for (const auto& entry: strings) {
		out << core::yaml::BeginMap;
		out << core::yaml::Key << "key" << core::yaml::Value << entry.key;
		if (!entry.table.empty())
			out << core::yaml::Key << "table" << core::yaml::Value << entry.table;
		out << core::yaml::Key << "values" << core::yaml::Value << core::yaml::BeginMap;
		for (const auto& [code, value]: entry.values) out << core::yaml::Key << code << core::yaml::Value << value;
		out << core::yaml::EndMap;
		out << core::yaml::EndMap;
	}
	out << core::yaml::EndSeq;
	out << core::yaml::EndMap;
	return std::string{out.str()};
}

auto Localisation::deserializeFromString(const std::string_view iYaml) -> std::optional<Localisation> {
	uniq<core::YamlDocument> rootDocument;
	try {
		rootDocument = mkUniq<core::YamlDocument>(std::string{iYaml});
	} catch (const core::YamlError& e) {
		OWL_CORE_ERROR("Localisation: Failed to parse YAML: {}.", e.what())
		return std::nullopt;
	}
	const auto root = rootDocument->getEditableRoot();
	if (!root || !root.isMap() || !root["Localisation"]) {
		OWL_CORE_WARN("Localisation: Document is not a localisation.")
		return std::nullopt;
	}
	if (!core::upgradeYamlDocument(g_localisationFormat, root, "<buffer>")) {
		OWL_CORE_ERROR("Localisation: Document cannot be read.")
		return std::nullopt;
	}
	try {
		Localisation result{.languages = {}, .fallback = root["fallback"].as<std::string>(""), .strings = {}};
		for (const auto node: root["languages"])
			if (auto language = parseLanguage(node); language && result.findLanguage(language->code) == nullptr)
				result.languages.push_back(std::move(*language));
		for (const auto node: root["strings"])
			if (auto entry = parseString(node); entry && result.findString(entry->key) == nullptr)
				result.strings.push_back(std::move(*entry));
		return result;
	} catch (const core::YamlError& e) {
		OWL_CORE_ERROR("Localisation: Invalid value: {}.", e.what())
		return std::nullopt;
	}
}

auto Localisation::saveToFile(const std::filesystem::path& iPath) const -> bool {
	if (const auto written = platform::writeFileAtomic(iPath, serializeToString()); !written) {
		OWL_CORE_ERROR("Localisation: Failed to write '{}': {}.", iPath.string(), describe(written.error()))
		return false;
	}
	return true;
}

auto Localisation::loadFile(const std::filesystem::path& iPath) -> std::optional<Localisation> {
	const std::ifstream file(iPath);
	if (!file) {
		OWL_CORE_WARN("Localisation: Cannot open '{}'.", iPath.string())
		return std::nullopt;
	}
	std::stringstream text;
	text << file.rdbuf();
	return deserializeFromString(text.str());
}

auto Localisation::findLanguage(const std::string_view iCode) const -> const Language* {
	const auto found = std::ranges::find(languages, iCode, &Language::code);
	return found == languages.end() ? nullptr : &*found;
}

auto Localisation::findString(const std::string_view iKey) const -> const LocalisedString* {
	const auto found = std::ranges::find(strings, iKey, &LocalisedString::key);
	return found == strings.end() ? nullptr : &*found;
}

auto Localisation::translate(const std::string_view iKey, const std::string_view iLanguage) const -> std::string_view {
	const auto* entry = findString(iKey);
	return entry == nullptr ? iKey : getValue(*entry, iLanguage, fallback);
}

auto getValue(const LocalisedString& iEntry, const std::string_view iLanguage, const std::string_view iFallback)
		-> std::string_view {
	for (const auto code: {iLanguage, iFallback})
		if (const auto value = iEntry.values.find(code); value != iEntry.values.end() && !value->second.empty())
			return value->second;
	return iEntry.key;
}

auto Localisation::resolveLanguage(const std::string_view iCode) const -> std::string {
	if (findLanguage(iCode) != nullptr)
		return std::string{iCode};
	if (findLanguage(fallback) != nullptr)
		return fallback;
	return languages.empty() ? std::string{} : languages.front().code;
}

auto Localisation::getTables() const -> std::vector<std::string> {
	std::set<std::string> tables;
	for (const auto& entry: strings) tables.insert(entry.table);
	return {tables.begin(), tables.end()};
}

auto Localisation::getMissing(const std::string_view iCode) const -> std::vector<std::string> {
	std::vector<std::string> missing;
	for (const auto& entry: strings)
		if (const auto value = entry.values.find(iCode); value == entry.values.end() || value->second.empty())
			missing.push_back(entry.key);
	return missing;
}

auto Localisation::withExportedLanguages() const -> Localisation {
	Localisation result{.languages = {}, .fallback = fallback, .strings = strings};
	std::ranges::copy_if(languages, std::back_inserter(result.languages),
						 [](const Language& iLanguage) -> bool { return iLanguage.exported; });
	for (auto& entry: result.strings)
		std::erase_if(entry.values,
					  [&](const auto& iValue) -> bool { return result.findLanguage(iValue.first) == nullptr; });
	if (result.findLanguage(fallback) == nullptr)
		result.fallback = result.languages.empty() ? std::string{} : result.languages.front().code;
	return result;
}

}// namespace owl::data::localisation
