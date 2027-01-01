/**
 * @file ScriptInstance.cpp
 * @author Silmaen
 * @date 09/04/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "owlpch.h"

#include "script/ScriptInstance.h"

#include "EntityHandle.h"
#include "script/LuaBindings.h"
#include "script/LuaEngine.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <format>
#include <optional>
#include <span>
#include <string>
#include <string_view>

namespace owl::script {

namespace {
// Built once: the callbacks run every frame.
constexpr std::string_view g_OnCreate = "on_create";
constexpr std::string_view g_OnUpdate = "on_update";
constexpr std::string_view g_OnTick = "on_tick";
constexpr std::string_view g_OnCoarseTick = "on_coarse_tick";
constexpr std::string_view g_OnLateUpdate = "on_late_update";
constexpr std::string_view g_OnSlowUpdate = "on_slow_update";
constexpr std::string_view g_SlowUpdateRate = "slow_update_rate";
constexpr std::string_view g_OnDestroy = "on_destroy";
constexpr std::string_view g_OnCollision = "on_collision";
constexpr std::array<std::string_view, 9> g_hiddenGlobals{"_G",    "_VERSION", "coroutine",  "math",        "string",
														  "table", "utf8",     "properties", "__owl_probes"};

// Calls per second of `on_slow_update` without `slow_update_rate`, and the bounds of that rate.
constexpr float g_DefaultSlowRate = 10.f;
constexpr float g_MinSlowRate = 1.f;
constexpr float g_MaxSlowRate = 60.f;

// Golden ratio: the fractional part of seed times it spreads the phases of the scripts over one period.
constexpr double g_GoldenRatio = 0.6180339887498949;

auto isScriptVariable(const std::string_view iName) -> bool {
	if (iName.starts_with("__") || std::ranges::contains(g_hiddenGlobals, iName))
		return false;
	return std::ranges::none_of(getLuaTables(),
								[iName](const LuaTable& iTable) -> bool { return iTable.name == iName; });
}

// FNV-1a: a name gives the same value in every run, unlike a pointer or a random number.
auto hashName(const std::string_view iName) -> uint64_t {
	uint64_t hash = 14695981039346656037ULL;
	for (const char c: iName) {
		hash ^= static_cast<uint8_t>(c);
		hash *= 1099511628211ULL;
	}
	return hash;
}
}// namespace

struct ScriptInstance::Impl {
	// Per-instance Lua engine (isolated state).
	LuaEngine engine;
	// Whether the script has been successfully loaded.
	bool loaded = false;
	// Entity UUID.
	uint64_t entityId = 0;
	// Set once a callback exceeded a quota: no callback runs any more.
	bool disabled = false;
	// Script path or chunk name, for diagnostics.
	std::string name;
	// Tag of the owning entity, for diagnostics.
	std::string entityName;
	// Scene the bindings act on.
	scene::Scene* boundScene = nullptr;
	// What the script may reach when it comes from an extension pack; nothing for a script of the game.
	std::optional<ModAccess> modAccess;
	// Whether the script defines `on_slow_update`, read when it loads.
	bool hasSlowUpdate = false;
	// Seconds between two calls of `on_slow_update`.
	double slowPeriod = 0.;
	// Seconds left before the next call of `on_slow_update`, counted down by the frames.
	double slowUntil = 0.;
	// Seconds of frames since the previous call of `on_slow_update`.
	double slowSince = 0.;

	[[nodiscard]] auto owner() const -> std::string {
		if (entityId == 0)
			return "the scene";
		return entityName.empty() ? std::format("entity {}", entityId)
								  : std::format("entity '{}' ({})", entityName, entityId);
	}

	// Handle scripts see for the entity of a UUID (0 without a scene or for an unknown UUID).
	[[nodiscard]] auto handleOf(const uint64_t iUuid) const -> uint64_t {
		return boundScene == nullptr ? 0 : getEntityHandle(*boundScene, core::UUID{iUuid});
	}

	void bind(const std::string& iName, const uint64_t iEntityId) {
		entityId = iEntityId;
		name = iName;
		engine.setErrorContext([this]() -> std::string { return std::format("script '{}' on {}", name, owner()); });
	}

	// Registers the bindings in the state, restricted first for a script of a pack, then sets its scene and entity.
	void prepare(const std::string& iName, const uint64_t iEntityId) {
		if (modAccess)
			LuaEngine::setModAccess(engine.getState(), *modAccess);
		registerBindings(engine.getState());
		setBoundScene(engine.getState(), boundScene);
		if (const auto handle = handleOf(iEntityId); handle != 0)
			engine.setGlobal("entity_id", static_cast<int64_t>(handle));
		bind(iName, iEntityId);
	}

	// Reads whether `on_slow_update` exists and its rate, and sets the phase of the script from a stable seed.
	void initSlowUpdate() {
		hasSlowUpdate = engine.hasFunction(std::string{g_OnSlowUpdate});
		if (!hasSlowUpdate)
			return;
		const float requested = engine.getGlobalFloat(std::string{g_SlowUpdateRate}).value_or(g_DefaultSlowRate);
		const float rate = std::clamp(requested, g_MinSlowRate, g_MaxSlowRate);
		if (requested < g_MinSlowRate || requested > g_MaxSlowRate) {
			OWL_CORE_WARN("ScriptInstance: slow_update_rate {} of '{}' is outside {} to {}, used as {}.", requested,
						  name, g_MinSlowRate, g_MaxSlowRate, rate)
		}
		slowPeriod = 1. / static_cast<double>(rate);
		// The entity handle numbers the entities of a scene; a script without entity (scene, HUD) uses its name.
		const uint64_t handle = handleOf(entityId);
		const uint64_t seed = handle != 0 ? handle : hashName(name);
		slowUntil = std::fmod(static_cast<double>(seed % 1000000ULL) * g_GoldenRatio, 1.) * slowPeriod;
		slowSince = 0.;
	}

	// Advance the schedule by one frame of `iSeconds`; true when a call is due on it.
	auto slowDue(const double iSeconds) -> bool {
		slowSince += iSeconds;
		slowUntil -= iSeconds;
		if (slowUntil > 0.)
			return false;
		slowUntil += slowPeriod;
		// Calls missed by a frame longer than a period are dropped: the next one comes a period later.
		if (slowUntil <= 0.)
			slowUntil = slowPeriod;
		return true;
	}

	void checkQuota(const std::string_view iFunction, const bool iCalled) {
		if (iCalled)
			return;
		if (const auto status = engine.getLastStatus();
			status == LuaStatus::MemoryQuota || status == LuaStatus::TimeQuota)
			disable(iFunction, status);
	}

	// A disabled script runs no callback and receives no message any more.
	void disable(const std::string_view iFunction, const LuaStatus iStatus) {
		if (disabled)
			return;
		disabled = true;
		engine.leaveEvents();
		OWL_CORE_ERROR("ScriptInstance: Script '{}' on {} disabled, '{}' exceeded its {} quota. Fix: {}.", name,
					   owner(), iFunction, iStatus == LuaStatus::MemoryQuota ? "memory" : "time", fixHint(iStatus))
	}
};

ScriptInstance::ScriptInstance() : mp_impl{mkUniq<Impl>()} {
	mp_impl->engine.setQuotaListener(
			[impl = mp_impl.get()](const std::string_view iFunction, const LuaStatus iStatus) -> void {
				impl->disable(iFunction, iStatus);
			});
}

ScriptInstance::~ScriptInstance() = default;

ScriptInstance::ScriptInstance(ScriptInstance&& iOther) noexcept = default;

auto ScriptInstance::operator=(ScriptInstance&& iOther) noexcept -> ScriptInstance& = default;

void ScriptInstance::setEntityName(const std::string& iEntityName) const {
	if (mp_impl)
		mp_impl->entityName = iEntityName;
}

void ScriptInstance::setModuleReader(const ModuleReader& iReader) const {
	if (mp_impl)
		mp_impl->engine.setModuleReader(iReader);
}

void ScriptInstance::setModAccess(const std::string& iPackId, const data::assets::pack::PermissionSet& iGranted) const {
	if (mp_impl)
		mp_impl->modAccess = ModAccess{.packId = iPackId, .granted = iGranted, .logged = {}};
}

auto ScriptInstance::getModPack() const -> std::optional<std::string> {
	if (!mp_impl || !mp_impl->modAccess)
		return std::nullopt;
	return mp_impl->modAccess->packId;
}

void ScriptInstance::setScene(scene::Scene* iScene) const {
	if (!mp_impl)
		return;
	mp_impl->boundScene = iScene;
	if (mp_impl->engine.isValid())
		setBoundScene(mp_impl->engine.getState(), iScene);
}

auto ScriptInstance::getScene() const -> scene::Scene* { return mp_impl ? mp_impl->boundScene : nullptr; }

auto ScriptInstance::create(const std::string& iScriptPath, const uint64_t iEntityId) const -> bool {
	OWL_PROFILE_FUNCTION()

	if (!mp_impl->engine.isValid())
		return false;
	mp_impl->prepare(iScriptPath, iEntityId);
	if (!mp_impl->engine.loadScript(iScriptPath)) {
		OWL_CORE_ERROR("ScriptInstance: Failed to load script '{}' on {}.", iScriptPath, mp_impl->owner())
		return false;
	}
	mp_impl->loaded = true;
	mp_impl->initSlowUpdate();
	return true;
}

auto ScriptInstance::createFromBuffer(const std::vector<uint8_t>& iData, const std::string& iName,
									  const uint64_t iEntityId) const -> bool {
	OWL_PROFILE_FUNCTION()

	if (!mp_impl->engine.isValid())
		return false;
	mp_impl->prepare(iName, iEntityId);
	if (!mp_impl->engine.loadBuffer(iData, iName)) {
		OWL_CORE_ERROR("ScriptInstance: Failed to load buffer '{}' on {}.", iName, mp_impl->owner())
		return false;
	}
	mp_impl->loaded = true;
	mp_impl->initSlowUpdate();
	return true;
}

auto ScriptInstance::isValid() const -> bool { return mp_impl && mp_impl->loaded && mp_impl->engine.isValid(); }

auto ScriptInstance::isDisabled() const -> bool { return mp_impl && mp_impl->disabled; }

void ScriptInstance::setQuotas(const ScriptQuotas& iQuotas) const {
	if (mp_impl)
		mp_impl->engine.setQuotas(iQuotas);
}

void ScriptInstance::setTimeSink(const shared<ScriptTime>& iSink) const {
	if (mp_impl)
		mp_impl->engine.setTimeSink(iSink);
}

void ScriptInstance::setCallbackSink(const shared<ScriptCallbackSink>& iSink) const {
	if (mp_impl)
		mp_impl->engine.setCallbackSink(iSink);
}

auto ScriptInstance::getQuotas() const -> ScriptQuotas {
	return mp_impl ? mp_impl->engine.getQuotas() : ScriptEngine::getDefaultQuotas();
}

void ScriptInstance::onCreate() const {
	if (!isValid() || mp_impl->disabled)
		return;
	mp_impl->checkQuota(g_OnCreate, mp_impl->engine.callFunction(g_OnCreate));
}

void ScriptInstance::onUpdate(const float iDeltaTime) const {
	if (!isValid() || mp_impl->disabled)
		return;
	mp_impl->engine.setDeltaTime(static_cast<double>(iDeltaTime));
	mp_impl->checkQuota(g_OnUpdate, mp_impl->engine.callFunction(g_OnUpdate, iDeltaTime));
}

void ScriptInstance::onTick(const float iTickTime) const {
	if (!isValid() || mp_impl->disabled)
		return;
	mp_impl->engine.setDeltaTime(static_cast<double>(iTickTime));
	mp_impl->checkQuota(g_OnTick, mp_impl->engine.callFunction(g_OnTick, iTickTime));
}

void ScriptInstance::onLateUpdate(const float iDeltaTime) const {
	if (!isValid() || mp_impl->disabled)
		return;
	mp_impl->engine.setDeltaTime(static_cast<double>(iDeltaTime));
	mp_impl->checkQuota(g_OnLateUpdate, mp_impl->engine.callFunction(g_OnLateUpdate, iDeltaTime));
}

void ScriptInstance::onSlowUpdate(const float iDeltaTime) const {
	if (!isValid() || mp_impl->disabled || !mp_impl->hasSlowUpdate)
		return;
	if (!mp_impl->slowDue(static_cast<double>(iDeltaTime)))
		return;
	const auto seconds = static_cast<float>(mp_impl->slowSince);
	mp_impl->slowSince = 0.;
	mp_impl->engine.setDeltaTime(static_cast<double>(seconds));
	mp_impl->checkQuota(g_OnSlowUpdate, mp_impl->engine.callFunction(g_OnSlowUpdate, seconds));
}

auto ScriptInstance::hasSlowUpdate() const -> bool { return mp_impl && mp_impl->hasSlowUpdate; }

void ScriptInstance::onCoarseTick(const float iSeconds) const {
	if (!isValid() || mp_impl->disabled)
		return;
	mp_impl->engine.setDeltaTime(static_cast<double>(iSeconds));
	mp_impl->checkQuota(g_OnCoarseTick, mp_impl->engine.callFunction(g_OnCoarseTick, iSeconds));
}

void ScriptInstance::onDestroy() const {
	if (!isValid() || mp_impl->disabled)
		return;
	mp_impl->checkQuota(g_OnDestroy, mp_impl->engine.callFunction(g_OnDestroy));
}

void ScriptInstance::onCollision(const uint64_t iOtherEntityId) const {
	if (!isValid() || mp_impl->disabled)
		return;
	mp_impl->checkQuota(g_OnCollision, mp_impl->engine.callFunction(g_OnCollision, mp_impl->handleOf(iOtherEntityId)));
}

void ScriptInstance::onContact(const std::string_view iCallback, const uint64_t iOtherEntityId) const {
	if (!isValid() || mp_impl->disabled)
		return;
	mp_impl->checkQuota(iCallback, mp_impl->engine.callFunction(iCallback, mp_impl->handleOf(iOtherEntityId)));
}

auto ScriptInstance::callFunction(const std::string& iName) const -> bool {
	if (!isValid() || mp_impl->disabled)
		return false;
	const bool called = mp_impl->engine.callFunction(iName);
	mp_impl->checkQuota(iName, called);
	return called;
}

auto ScriptInstance::callFunction(const std::string& iName, const uint64_t iEntityId) const -> bool {
	if (!isValid())
		return false;
	return mp_impl->engine.callFunction(iName, mp_impl->handleOf(iEntityId));
}

auto ScriptInstance::callFunction(const std::string& iName, const std::span<const CallValue> iArgs) const -> bool {
	if (!isValid() || mp_impl->disabled)
		return false;
	const bool called = mp_impl->engine.callFunction(iName, iArgs);
	mp_impl->checkQuota(iName, called);
	return called;
}

auto ScriptInstance::callFunctionForValue(const std::string& iName, const uint64_t iEntityId,
										  const float iSeconds) const -> std::optional<std::string> {
	if (!isValid() || mp_impl->disabled)
		return std::nullopt;
	mp_impl->engine.setDeltaTime(static_cast<double>(iSeconds));
	auto value = mp_impl->engine.callFunctionForValue(iName, mp_impl->handleOf(iEntityId), iSeconds);
	mp_impl->checkQuota(iName, value.has_value());
	return value;
}

// ---- Property access ----
void ScriptInstance::setProperty(const std::string& iName, const float iValue) const {
	if (!isValid())
		return;
	mp_impl->engine.setGlobal(iName, iValue);
}

void ScriptInstance::setProperty(const std::string& iName, const int64_t iValue) const {
	if (!isValid())
		return;
	mp_impl->engine.setGlobal(iName, iValue);
}

void ScriptInstance::setProperty(const std::string& iName, const std::string& iValue) const {
	if (!isValid())
		return;
	mp_impl->engine.setGlobal(iName, iValue);
}

void ScriptInstance::setProperty(const std::string& iName, const bool iValue) const {
	if (!isValid())
		return;
	mp_impl->engine.setGlobal(iName, iValue);
}

auto ScriptInstance::getDeclaredProperties() const -> std::vector<ScriptProperty> {
	return isValid() ? mp_impl->engine.readDeclaredProperties() : std::vector<ScriptProperty>{};
}

void ScriptInstance::setProperty(const ScriptProperty& iProperty) const {
	if (!isValid())
		return;
	const auto& engine = mp_impl->engine;
	const auto& name = iProperty.name;
	const auto setNumbers = [&engine, &name](const auto& iValues, std::span<const char* const> iKeys) -> void {
		const std::vector<double> numbers{iValues.begin(), iValues.end()};
		engine.setGlobalNumbers(name, numbers, iKeys);
	};
	constexpr std::array<const char*, 4> colorKeys{"r", "g", "b", "a"};
	constexpr std::array<const char*, 3> vectorKeys{"x", "y", "z"};
	switch (iProperty.type) {
		case ScriptPropertyType::Float:
			engine.setGlobal(name, std::get<float>(iProperty.value));
			break;
		case ScriptPropertyType::Int:
			engine.setGlobal(name, std::get<int64_t>(iProperty.value));
			break;
		case ScriptPropertyType::String:
			engine.setGlobal(name, std::get<std::string>(iProperty.value));
			break;
		case ScriptPropertyType::Bool:
			engine.setGlobal(name, std::get<bool>(iProperty.value));
			break;
		case ScriptPropertyType::Color:
			setNumbers(std::get<std::array<float, 4>>(iProperty.value), colorKeys);
			break;
		case ScriptPropertyType::Vec2:
			setNumbers(std::get<std::array<float, 2>>(iProperty.value), std::span{vectorKeys}.first(2));
			break;
		case ScriptPropertyType::Vec3:
			setNumbers(std::get<std::array<float, 3>>(iProperty.value), vectorKeys);
			break;
		case ScriptPropertyType::Entity:
			engine.setGlobal(name, static_cast<int64_t>(mp_impl->handleOf(std::get<uint64_t>(iProperty.value))));
			break;
		case ScriptPropertyType::Numbers:
			engine.setGlobalNumbers(name, std::get<std::vector<double>>(iProperty.value));
			break;
		case ScriptPropertyType::Strings:
			engine.setGlobalStrings(name, std::get<std::vector<std::string>>(iProperty.value));
			break;
	}
}

auto ScriptInstance::getPropertyFloat(const std::string& iName) const -> std::optional<float> {
	if (!isValid())
		return std::nullopt;
	return mp_impl->engine.getGlobalFloat(iName);
}

auto ScriptInstance::getPropertyInt(const std::string& iName) const -> std::optional<int64_t> {
	if (!isValid())
		return std::nullopt;
	return mp_impl->engine.getGlobalInt(iName);
}

auto ScriptInstance::getPropertyString(const std::string& iName) const -> std::optional<std::string> {
	if (!isValid())
		return std::nullopt;
	return mp_impl->engine.getGlobalString(iName);
}

auto ScriptInstance::getPropertyBool(const std::string& iName) const -> std::optional<bool> {
	if (!isValid())
		return std::nullopt;
	return mp_impl->engine.getGlobalBool(iName);
}

auto ScriptInstance::getWatchValues() const -> std::vector<WatchValue> {
	if (!isValid())
		return {};
	auto values = mp_impl->engine.readGlobals();
	std::erase_if(values, [](const WatchValue& iValue) -> bool { return !isScriptVariable(iValue.name); });
	return values;
}

auto ScriptInstance::hasFunction(const std::string& iName) const -> bool {
	return isValid() && mp_impl->engine.hasFunction(iName);
}

auto ScriptInstance::isRemoteFunction(const std::string& iName) const -> bool {
	return isValid() && mp_impl->engine.isRemoteFunction(iName);
}

auto ScriptInstance::getProbeValues() const -> std::vector<WatchValue> {
	if (!isValid())
		return {};
	return mp_impl->engine.readGlobalTable("__owl_probes");
}

}// namespace owl::script
