/**
 * @file ScriptEngine.cpp
 * @author Silmaen
 * @date 08/10/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */
#include "owlpch.h"

#include "script/ScriptEngine.h"

#include <cstdint>
#include <string>
#include <vector>

// Built instead of the Lua implementation when OWL_MODULE_SCRIPT is OFF: the scene still registers, no script loads.

namespace owl::script {
namespace {

auto defaultQuotas() -> ScriptQuotas& {
	static ScriptQuotas quotas;
	return quotas;
}

}// namespace

auto ScriptEngine::extractProperties(const std::filesystem::path& iPath) -> std::vector<ScriptProperty> {
	OWL_CORE_WARN("ScriptEngine: Lua not built in (OWL_MODULE_SCRIPT=OFF), no property read from '{}'.", iPath.string())
	return {};
}

auto ScriptEngine::extractPropertiesFromBuffer([[maybe_unused]] const std::vector<uint8_t>& iData,
											   const std::string& iName) -> std::vector<ScriptProperty> {
	OWL_CORE_WARN("ScriptEngine: Lua not built in (OWL_MODULE_SCRIPT=OFF), no property read from '{}'.", iName)
	return {};
}

auto ScriptEngine::extractFunctions(const std::filesystem::path& iPath) -> std::vector<ScriptFunction> {
	OWL_CORE_WARN("ScriptEngine: Lua not built in (OWL_MODULE_SCRIPT=OFF), no function read from '{}'.", iPath.string())
	return {};
}

auto ScriptEngine::extractFunctionsFromBuffer([[maybe_unused]] const std::vector<uint8_t>& iData,
											  const std::string& iName) -> std::vector<ScriptFunction> {
	OWL_CORE_WARN("ScriptEngine: Lua not built in (OWL_MODULE_SCRIPT=OFF), no function read from '{}'.", iName)
	return {};
}

auto ScriptEngine::extractComponentsFromBuffer([[maybe_unused]] const std::vector<uint8_t>& iData,
											   const std::string& iName) -> std::vector<ScriptComponentDeclaration> {
	OWL_CORE_WARN("ScriptEngine: Lua not built in (OWL_MODULE_SCRIPT=OFF), no component read from '{}'.", iName)
	return {};
}

void ScriptEngine::setDefaultQuotas(const ScriptQuotas& iQuotas) { defaultQuotas() = iQuotas; }

auto ScriptEngine::isNativeCodeSupported() -> bool { return false; }

auto ScriptEngine::getDefaultQuotas() -> ScriptQuotas { return defaultQuotas(); }

void ScriptEngine::registerHostFunction([[maybe_unused]] const std::string_view iPath,
										[[maybe_unused]] HostFunction iFunction) {}

void ScriptEngine::registerHostFunction([[maybe_unused]] const std::string_view iPath,
										[[maybe_unused]] HostFunction iFunction,
										[[maybe_unused]] HostSignature iSignature) {}

auto ScriptEngine::generateHostReference() -> std::string { return {}; }

auto ScriptEngine::unregisterHostFunction([[maybe_unused]] const std::string_view iPath) -> bool { return false; }

void ScriptEngine::clearHostFunctions() {}

}// namespace owl::script
