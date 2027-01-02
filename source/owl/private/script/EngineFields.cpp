/**
 * @file EngineFields.cpp
 * @author Silmaen
 * @date 27/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */
#include "owlpch.h"

#include "script/EngineFields.h"

#include "core/UUID.h"
#include "math/vectors.h"
#include "renderer/Camera.h"
#include "renderer/PlanetTerrain.h"
#include "scene/Entity.h"
#include "scene/Scene.h"
#include "scene/component/Camera.h"
#include "scene/component/Environment.h"
#include "scene/component/GravitySource.h"
#include "scene/component/Light.h"
#include "scene/component/Planet.h"
#include "scene/component/Spin.h"
#include "scene/component/Transform.h"

#include <magic_enum/magic_enum.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <variant>

namespace owl::script {

namespace {

using Type = ScriptPropertyType;
using renderer::PlanetSettings;
using renderer::PostProcessSettings;
using scene::component::Camera;
using scene::component::Environment;
using scene::component::GravitySource;
using scene::component::Light;
using scene::component::Planet;
using scene::component::PlanetCollision;
using scene::component::Spin;

// A field of a component: its scene key, its script type and its accessors.
template<typename Component>
struct Field {
	std::string_view name;
	Type type;
	auto (*get)(const Component&) -> ScriptValue;
	auto (*set)(Component&, const ScriptValue&) -> bool;
	// The exact value of a double member; none, or false, for any other member.
	auto (*getNumber)(const Component&) -> std::optional<double>;
	auto (*setNumber)(Component&, double) -> bool;
};

// The member at the end of a path of members.
template<auto First, auto... Rest, typename Object>
auto reach(Object& ioObject) -> auto& {
	if constexpr (sizeof...(Rest) == 0)
		return ioObject.*First;
	else
		return reach<Rest...>(ioObject.*First);
}

template<typename T>
constexpr auto typeOf(const bool iColor) -> Type {
	if constexpr (std::is_same_v<T, bool>)
		return Type::Bool;
	else if constexpr (std::is_floating_point_v<T>)
		return Type::Float;
	else if constexpr (std::is_integral_v<T>)
		return Type::Int;
	else if constexpr (std::is_same_v<T, std::string> || std::is_enum_v<T>)
		return Type::String;
	else if constexpr (std::is_same_v<T, core::UUID>)
		return Type::Entity;
	else if constexpr (std::is_same_v<T, math::vec2>)
		return Type::Vec2;
	else
		return iColor ? Type::Color : Type::Vec3;
}

template<typename T>
auto toValue(const T& iValue) -> ScriptValue {
	if constexpr (std::is_same_v<T, bool> || std::is_same_v<T, std::string>)
		return iValue;
	else if constexpr (std::is_floating_point_v<T>)
		return static_cast<float>(iValue);
	else if constexpr (std::is_integral_v<T>)
		return static_cast<int64_t>(iValue);
	else if constexpr (std::is_enum_v<T>)
		return std::string{magic_enum::enum_name(iValue)};
	else if constexpr (std::is_same_v<T, core::UUID>)
		return static_cast<uint64_t>(iValue);
	else if constexpr (std::is_same_v<T, math::vec2>)
		return std::array{iValue.x(), iValue.y()};
	else
		return std::array{iValue.x(), iValue.y(), iValue.z()};
}

template<typename T>
auto fromValue(const ScriptValue& iValue, T& oValue) -> bool {
	if constexpr (std::is_same_v<T, bool> || std::is_same_v<T, std::string>) {
		const auto* value = std::get_if<T>(&iValue);
		if (value != nullptr)
			oValue = *value;
		return value != nullptr;
	} else if constexpr (std::is_floating_point_v<T>) {
		const auto* value = std::get_if<float>(&iValue);
		if (value != nullptr)
			oValue = static_cast<T>(*value);
		return value != nullptr;
	} else if constexpr (std::is_integral_v<T>) {
		const auto* value = std::get_if<int64_t>(&iValue);
		if (value != nullptr)
			oValue = std::is_unsigned_v<T> ? static_cast<T>(std::max<int64_t>(*value, 0)) : static_cast<T>(*value);
		return value != nullptr;
	} else if constexpr (std::is_enum_v<T>) {
		const auto* name = std::get_if<std::string>(&iValue);
		const auto value =
				name != nullptr ? magic_enum::enum_cast<T>(*name, magic_enum::case_insensitive) : std::nullopt;
		if (value.has_value())
			oValue = *value;
		return value.has_value();
	} else if constexpr (std::is_same_v<T, core::UUID>) {
		const auto* value = std::get_if<uint64_t>(&iValue);
		if (value != nullptr)
			oValue = core::UUID{*value};
		return value != nullptr;
	} else if constexpr (std::is_same_v<T, math::vec2>) {
		const auto* value = std::get_if<std::array<float, 2>>(&iValue);
		if (value != nullptr)
			oValue = {(*value)[0], (*value)[1]};
		return value != nullptr;
	} else {
		if (const auto* vector = std::get_if<std::array<float, 3>>(&iValue); vector != nullptr) {
			oValue = {(*vector)[0], (*vector)[1], (*vector)[2]};
			return true;
		}
		// A colour field keeps no alpha.
		if (const auto* color = std::get_if<std::array<float, 4>>(&iValue); color != nullptr) {
			oValue = {(*color)[0], (*color)[1], (*color)[2]};
			return true;
		}
		return false;
	}
}

template<typename Component, bool Color, auto... Path>
constexpr auto makeField(const std::string_view iName) -> Field<Component> {
	using Member = std::remove_cvref_t<decltype(reach<Path...>(std::declval<Component&>()))>;
	return {.name = iName,
			.type = typeOf<Member>(Color),
			.get = [](const Component& iComponent) -> ScriptValue {
				auto value = toValue(reach<Path...>(iComponent));
				// A colour is read with an opaque alpha.
				if constexpr (Color) {
					const auto& rgb = std::get<std::array<float, 3>>(value);
					return std::array{rgb[0], rgb[1], rgb[2], 1.f};
				} else
					return value;
			},
			.set = [](Component& ioComponent, const ScriptValue& iValue) -> bool {
				return fromValue(iValue, reach<Path...>(ioComponent));
			},
			.getNumber = [](const Component& iComponent) -> std::optional<double> {
				if constexpr (std::is_same_v<Member, double>)
					return reach<Path...>(iComponent);
				else
					return std::nullopt;
			},
			.setNumber = [](Component& ioComponent, const double iValue) -> bool {
				if constexpr (std::is_same_v<Member, double>) {
					reach<Path...>(ioComponent) = iValue;
					return true;
				} else
					return false;
			}};
}

template<auto... Path>
constexpr auto planet(const std::string_view iName) -> Field<Planet> {
	return makeField<Planet, false, Path...>(iName);
}

template<auto Member>
constexpr auto setting(const std::string_view iName) -> Field<Planet> {
	return makeField<Planet, false, &Planet::settings, Member>(iName);
}

template<auto Member>
constexpr auto settingColor(const std::string_view iName) -> Field<Planet> {
	return makeField<Planet, true, &Planet::settings, Member>(iName);
}

template<auto Member>
constexpr auto gravity(const std::string_view iName) -> Field<GravitySource> {
	return makeField<GravitySource, false, Member>(iName);
}

template<auto Member>
constexpr auto environment(const std::string_view iName) -> Field<Environment> {
	return makeField<Environment, false, Member>(iName);
}

template<auto Member>
constexpr auto light(const std::string_view iName) -> Field<Light> {
	return makeField<Light, false, Member>(iName);
}

// A post-process setting of a camera, held behind accessors.
template<auto Member, bool Color = false>
constexpr auto post(const std::string_view iName) -> Field<Camera> {
	using Setting = std::remove_cvref_t<decltype(std::declval<PostProcessSettings&>().*Member)>;
	return {.name = iName,
			.type = typeOf<Setting>(Color),
			.get = [](const Camera& iCamera) -> ScriptValue {
				auto value = toValue(iCamera.camera.getPostProcess().*Member);
				if constexpr (Color) {
					const auto& rgb = std::get<std::array<float, 3>>(value);
					return std::array{rgb[0], rgb[1], rgb[2], 1.f};
				} else
					return value;
			},
			.set = [](Camera& ioCamera, const ScriptValue& iValue) -> bool {
				auto settings = ioCamera.camera.getPostProcess();
				if (!fromValue(iValue, settings.*Member))
					return false;
				ioCamera.camera.setPostProcess(settings);
				return true;
			},
			// No post process setting is a double: the number path refuses them.
			.getNumber = [](const Camera&) -> std::optional<double> { return std::nullopt; },
			.setNumber = [](Camera&, const double) -> bool { return false; }};
}

// The fields by the keys the scene file gives them.
constexpr auto g_planetFields = std::to_array<Field<Planet>>({
		planet<&Planet::graph>("graph"),
		planet<&Planet::seed>("seed"),
		planet<&Planet::heightResolution>("heightResolution"),
		planet<&Planet::distinctSides>("distinctSides"),
		planet<&Planet::referenceResolution>("referenceResolution"),
		planet<&Planet::eclipses>("eclipses"),
		planet<&Planet::sun>("sun"),
		planet<&Planet::collision, &PlanetCollision::enabled>("collision"),
		planet<&Planet::collision, &PlanetCollision::patchSize>("collisionPatchSize"),
		planet<&Planet::collision, &PlanetCollision::patchResolution>("collisionPatchResolution"),
		setting<&PlanetSettings::radius>("radius"),
		setting<&PlanetSettings::heightScale>("heightScale"),
		setting<&PlanetSettings::seaLevel>("seaLevel"),
		setting<&PlanetSettings::detailAmplitude>("detailAmplitude"),
		setting<&PlanetSettings::detailFrequency>("detailFrequency"),
		setting<&PlanetSettings::detailOctaves>("detailOctaves"),
		setting<&PlanetSettings::detailLacunarity>("detailLacunarity"),
		setting<&PlanetSettings::detailGain>("detailGain"),
		setting<&PlanetSettings::detailMask>("detailMask"),
		setting<&PlanetSettings::microAmplitude>("microAmplitude"),
		setting<&PlanetSettings::microWavelength>("microWavelength"),
		setting<&PlanetSettings::maxLevel>("maxLevel"),
		setting<&PlanetSettings::lodFactor>("lodFactor"),
		setting<&PlanetSettings::chunkResolution>("chunkResolution"),
		setting<&PlanetSettings::geomorphRange>("geomorphRange"),
		setting<&PlanetSettings::seaLiquid>("seaLiquid"),
		setting<&PlanetSettings::ocean>("ocean"),
		setting<&PlanetSettings::waves>("waves"),
		setting<&PlanetSettings::waveHeight>("waveHeight"),
		setting<&PlanetSettings::waveLength>("waveLength"),
		setting<&PlanetSettings::foamDepth>("foamDepth"),
		setting<&PlanetSettings::seabed>("seabed"),
		setting<&PlanetSettings::sea>("sea"),
		settingColor<&PlanetSettings::lowColor>("lowColor"),
		settingColor<&PlanetSettings::highColor>("highColor"),
		settingColor<&PlanetSettings::peakColor>("peakColor"),
		setting<&PlanetSettings::layered>("layered"),
		setting<&PlanetSettings::biomeStrength>("biomeStrength"),
		setting<&PlanetSettings::biomeFrequency>("biomeFrequency"),
		setting<&PlanetSettings::textureFadeStart>("textureFadeStart"),
		setting<&PlanetSettings::textureFadeEnd>("textureFadeEnd"),
		setting<&PlanetSettings::atmosphere>("atmosphere"),
		setting<&PlanetSettings::atmosphereHeight>("atmosphereHeight"),
		setting<&PlanetSettings::rayleighDepth>("rayleighDepth"),
		setting<&PlanetSettings::mieDepth>("mieDepth"),
		setting<&PlanetSettings::scatteringIntensity>("scatteringIntensity"),
		setting<&PlanetSettings::atmosphereContinuous>("atmosphereContinuous"),
		setting<&PlanetSettings::atmosphereVeilObjects>("atmosphereVeilObjects"),
		setting<&PlanetSettings::skyFadeStart>("skyFadeStart"),
		setting<&PlanetSettings::skyFadeEnd>("skyFadeEnd"),
		setting<&PlanetSettings::aerialDistance>("aerialDistance"),
		setting<&PlanetSettings::nightLights>("nightLights"),
		setting<&PlanetSettings::nightIntensity>("nightIntensity"),
		setting<&PlanetSettings::scaledSpaceDistance>("scaledSpaceDistance"),
});

constexpr auto g_gravityFields = std::to_array<Field<GravitySource>>({
		gravity<&GravitySource::type>("type"),
		gravity<&GravitySource::enabled>("enabled"),
		gravity<&GravitySource::strength>("strength"),
		gravity<&GravitySource::radius>("radius"),
		gravity<&GravitySource::range>("range"),
		gravity<&GravitySource::direction>("direction"),
});

constexpr auto g_environmentFields = std::to_array<Field<Environment>>({
		environment<&Environment::intensity>("intensity"),
		makeField<Environment, true, &Environment::ambient>("ambient"),
		environment<&Environment::rotation>("rotation"),
		environment<&Environment::showSky>("showSky"),
		environment<&Environment::filterSky>("filterSky"),
		environment<&Environment::sunDisc>("sunDisc"),
		environment<&Environment::stars>("stars"),
});

constexpr auto g_spinFields = std::to_array<Field<Spin>>({
		makeField<Spin, false, &Spin::enabled>("enabled"),
		makeField<Spin, false, &Spin::axis>("axis"),
		makeField<Spin, false, &Spin::period>("period"),
		makeField<Spin, false, &Spin::angle>("angle"),
});

constexpr auto g_lightFields = std::to_array<Field<Light>>({
		light<&Light::type>("type"),
		light<&Light::enabled>("enabled"),
		makeField<Light, true, &Light::color>("color"),
		light<&Light::intensity>("intensity"),
		light<&Light::range>("range"),
		light<&Light::size>("size"),
		light<&Light::radius>("radius"),
		light<&Light::innerAngle>("innerAngle"),
		light<&Light::outerAngle>("outerAngle"),
		light<&Light::castShadows>("castShadows"),
		light<&Light::shadowDistance>("shadowDistance"),
		light<&Light::cascadeCount>("cascadeCount"),
		light<&Light::cascadeSplitBlend>("cascadeSplitBlend"),
		light<&Light::shadowResolution>("shadowResolution"),
		light<&Light::shadowBias>("shadowBias"),
		light<&Light::angularRadius>("angularRadius"),
		light<&Light::flare>("flare"),
});

constexpr auto g_postFields = std::to_array<Field<Camera>>({
		post<&PostProcessSettings::ev100>("ev100"),
		post<&PostProcessSettings::autoExposure>("autoExposure"),
		post<&PostProcessSettings::autoExposureMin>("autoExposureMin"),
		post<&PostProcessSettings::autoExposureMax>("autoExposureMax"),
		post<&PostProcessSettings::autoExposureSpeed>("autoExposureSpeed"),
		post<&PostProcessSettings::exposure>("exposure"),
		post<&PostProcessSettings::bloom>("bloom"),
		post<&PostProcessSettings::bloomThreshold>("bloomThreshold"),
		post<&PostProcessSettings::bloomKnee>("bloomKnee"),
		post<&PostProcessSettings::bloomIntensity>("bloomIntensity"),
		post<&PostProcessSettings::bloomScatter>("bloomScatter"),
		post<&PostProcessSettings::vignette>("vignette"),
		post<&PostProcessSettings::vignetteIntensity>("vignetteIntensity"),
		post<&PostProcessSettings::vignetteSmoothness>("vignetteSmoothness"),
		post<&PostProcessSettings::vignetteColor, true>("vignetteColor"),
		post<&PostProcessSettings::lutContribution>("lutContribution"),
		post<&PostProcessSettings::chromaticAberration>("chromaticAberration"),
		post<&PostProcessSettings::chromaticAberrationIntensity>("chromaticAberrationIntensity"),
		post<&PostProcessSettings::filmGrain>("filmGrain"),
		post<&PostProcessSettings::filmGrainIntensity>("filmGrainIntensity"),
		post<&PostProcessSettings::filmGrainSize>("filmGrainSize"),
		post<&PostProcessSettings::depthOfField>("depthOfField"),
		post<&PostProcessSettings::focusDistance>("focusDistance"),
		post<&PostProcessSettings::focusRange>("focusRange"),
		post<&PostProcessSettings::bokehRadius>("bokehRadius"),
		post<&PostProcessSettings::motionBlur>("motionBlur"),
		post<&PostProcessSettings::motionBlurIntensity>("motionBlurIntensity"),
		post<&PostProcessSettings::lensFlare>("lensFlare"),
		post<&PostProcessSettings::lensFlareIntensity>("lensFlareIntensity"),
		post<&PostProcessSettings::lensFlareGhosts>("lensFlareGhosts"),
		post<&PostProcessSettings::lensFlareSpacing>("lensFlareSpacing"),
		post<&PostProcessSettings::lensFlareHalo>("lensFlareHalo"),
		post<&PostProcessSettings::lensFlareSize>("lensFlareSize"),
		post<&PostProcessSettings::antiAliasing>("antiAliasing"),
		post<&PostProcessSettings::antiAliasingThreshold>("antiAliasingThreshold"),
		post<&PostProcessSettings::antiAliasingSubpixel>("antiAliasingSubpixel"),
});

template<typename Component, size_t Count>
auto findField(const std::array<Field<Component>, Count>& iFields, const std::string_view iName)
		-> const Field<Component>* {
	const auto found = std::ranges::find(iFields, iName, &Field<Component>::name);
	return found != iFields.end() ? &*found : nullptr;
}

// The reference to a field of a component's table, none for a key the table does not hold.
template<typename Component, size_t Count>
auto resolveIn(const std::array<Field<Component>, Count>& iFields, const EngineComponent iKind,
			   const std::string_view iName) -> std::optional<EngineFieldRef> {
	const auto* field = findField(iFields, iName);
	if (field == nullptr)
		return std::nullopt;
	return EngineFieldRef{.component = iKind, .type = field->type, .name = field->name, .field = field};
}

template<typename Component>
auto fieldOf(const EngineFieldRef& iField) -> const Field<Component>& {
	return *static_cast<const Field<Component>*>(iField.field);
}

template<typename Component>
auto readValueOf(const scene::Entity& iEntity, const EngineFieldRef& iField) -> std::optional<ScriptValue> {
	if (!iEntity.hasComponent<Component>())
		return std::nullopt;
	return fieldOf<Component>(iField).get(iEntity.getComponent<Component>());
}

template<typename Component>
auto readNumberOf(const scene::Entity& iEntity, const EngineFieldRef& iField) -> std::optional<double> {
	if (!iEntity.hasComponent<Component>())
		return std::nullopt;
	return fieldOf<Component>(iField).getNumber(iEntity.getComponent<Component>());
}

// The exact angle of the last tick is read, not the one blended for drawing; the caller checks the component is there.
auto isTickedAngle(const scene::Entity& iEntity, const EngineFieldRef& iField) -> bool {
	return iField.component == EngineComponent::Spin && iField.name == "angle" && iEntity.getComponent<Spin>().m_ticked;
}

// Writes the field through iWrite(field, component), true when it sets the field.
template<typename Component, typename Write>
auto writeMember(const scene::Entity& iEntity, const EngineFieldRef& iField, const Write& iWrite) -> bool {
	return iEntity.hasComponent<Component>() && iWrite(fieldOf<Component>(iField), iEntity.getComponent<Component>());
}

// A new angle is the exact angle of the turn, the next tick goes on from it; a new angle or axis turns the entity now.
template<typename Write>
auto writeSpin(const scene::Entity& iEntity, const EngineFieldRef& iField, const Write& iWrite) -> bool {
	if (!writeMember<Spin>(iEntity, iField, iWrite))
		return false;
	auto& spin = iEntity.getComponent<Spin>();
	if (!std::isfinite(spin.period) || std::abs(spin.period) < Spin::minPeriod)
		spin.period = spin.period < 0.0 ? -Spin::minPeriod : Spin::minPeriod;
	if (iField.name != "angle" && iField.name != "axis")
		return true;
	if (iField.name == "angle") {
		spin.angle = std::isfinite(spin.angle) ? std::fmod(spin.angle, 360.0) : 0.0;
		spin.m_angle = spin.angle;
		spin.m_previousAngle = spin.angle;
	}
	if (iEntity.hasComponent<scene::component::Transform>())
		iEntity.getComponent<scene::component::Transform>().transform.rotation() = spin.getEulerAngles();
	return true;
}

// Writes a field of an engine component through iWrite, then settles the component; false when nothing was written.
template<typename Write>
auto writeEngine(const scene::Entity& iEntity, const EngineFieldRef& iField, const Write& iWrite) -> bool {
	switch (iField.component) {
		case EngineComponent::Planet:
			{
				if (!writeMember<Planet>(iEntity, iField, iWrite))
					return false;
				auto& changed = iEntity.getComponent<Planet>();
				changed.heightResolution =
						std::clamp(changed.heightResolution, Planet::minHeightResolution, Planet::maxHeightResolution);
				if (changed.referenceResolution != 0)
					changed.referenceResolution =
							Planet::getReferenceSide(changed.referenceResolution, changed.heightResolution);
				// A new graph, seed, resolution or shape builds its height map off the frame, as an editor edit would at once.
				changed.requestSurface(iEntity.getScene() != nullptr ? iEntity.getScene()->getTaskScheduler()
																	 : nullptr);
				return true;
			}
		case EngineComponent::GravitySource:
			{
				if (!writeMember<GravitySource>(iEntity, iField, iWrite))
					return false;
				auto& changed = iEntity.getComponent<GravitySource>();
				changed.radius = std::max(changed.radius, GravitySource::minRadius);
				changed.range = std::max(changed.range, 0.f);
				return true;
			}
		case EngineComponent::Environment:
			{
				if (!writeMember<Environment>(iEntity, iField, iWrite))
					return false;
				auto& changed = iEntity.getComponent<Environment>();
				changed.intensity = std::max(changed.intensity, 0.f);
				changed.sunDisc = std::max(changed.sunDisc, 0.f);
				changed.stars = std::max(changed.stars, 0.f);
				return true;
			}
		case EngineComponent::Light:
			{
				if (!writeMember<Light>(iEntity, iField, iWrite))
					return false;
				// The bounds the scene file reads a light with.
				auto& changed = iEntity.getComponent<Light>();
				changed.intensity = std::max(changed.intensity, 0.f);
				changed.size = {std::max(changed.size.x(), scene::component::g_minAreaSize),
								std::max(changed.size.y(), scene::component::g_minAreaSize)};
				changed.radius = std::max(changed.radius, scene::component::g_minAreaSize);
				changed.cascadeCount = std::clamp(changed.cascadeCount, 1u, 4u);
				changed.cascadeSplitBlend = std::clamp(changed.cascadeSplitBlend, 0.f, 1.f);
				changed.shadowResolution = std::clamp(changed.shadowResolution, 256u, 4096u);
				changed.angularRadius = std::clamp(changed.angularRadius, 0.f, scene::component::g_maxAngularRadius);
				changed.flare = std::max(changed.flare, 0.f);
				return true;
			}
		case EngineComponent::Spin:
			return writeSpin(iEntity, iField, iWrite);
		case EngineComponent::Camera:
			return writeMember<Camera>(iEntity, iField, iWrite);
	}
	return false;
}

}// namespace

auto resolveEngineField(const std::string_view iComponent, const std::string_view iField)
		-> std::optional<EngineFieldRef> {
	if (iComponent == Planet::key())
		return resolveIn(g_planetFields, EngineComponent::Planet, iField);
	if (iComponent == GravitySource::key())
		return resolveIn(g_gravityFields, EngineComponent::GravitySource, iField);
	if (iComponent == Environment::key())
		return resolveIn(g_environmentFields, EngineComponent::Environment, iField);
	if (iComponent == Light::key())
		return resolveIn(g_lightFields, EngineComponent::Light, iField);
	if (iComponent == Spin::key())
		return resolveIn(g_spinFields, EngineComponent::Spin, iField);
	if (iComponent == Camera::key())
		return resolveIn(g_postFields, EngineComponent::Camera, iField);
	return std::nullopt;
}

auto defaultValueOf(const ScriptPropertyType iType) -> ScriptValue {
	switch (iType) {
		case ScriptPropertyType::Float:
			return 0.f;
		case ScriptPropertyType::Int:
			return int64_t{0};
		case ScriptPropertyType::String:
			return std::string{};
		case ScriptPropertyType::Bool:
			return false;
		case ScriptPropertyType::Color:
			return std::array<float, 4>{};
		case ScriptPropertyType::Vec2:
			return std::array<float, 2>{};
		case ScriptPropertyType::Vec3:
			return std::array<float, 3>{};
		case ScriptPropertyType::Entity:
			return uint64_t{0};
		case ScriptPropertyType::Numbers:
			return std::vector<double>{};
		case ScriptPropertyType::Strings:
			return std::vector<std::string>{};
	}
	return 0.f;
}

auto readEngineValue(const scene::Entity& iEntity, const EngineFieldRef& iField) -> std::optional<ScriptValue> {
	if (!iEntity)
		return std::nullopt;
	std::optional<ScriptValue> value;
	switch (iField.component) {
		case EngineComponent::Planet:
			value = readValueOf<Planet>(iEntity, iField);
			break;
		case EngineComponent::GravitySource:
			value = readValueOf<GravitySource>(iEntity, iField);
			break;
		case EngineComponent::Environment:
			value = readValueOf<Environment>(iEntity, iField);
			break;
		case EngineComponent::Light:
			value = readValueOf<Light>(iEntity, iField);
			break;
		case EngineComponent::Spin:
			value = readValueOf<Spin>(iEntity, iField);
			break;
		case EngineComponent::Camera:
			value = readValueOf<Camera>(iEntity, iField);
			break;
	}
	if (value && isTickedAngle(iEntity, iField))
		value = ScriptValue{static_cast<float>(iEntity.getComponent<Spin>().m_angle)};
	return value;
}

auto readEngineNumber(const scene::Entity& iEntity, const EngineFieldRef& iField) -> std::optional<double> {
	if (!iEntity)
		return std::nullopt;
	std::optional<double> number;
	switch (iField.component) {
		case EngineComponent::Planet:
			number = readNumberOf<Planet>(iEntity, iField);
			break;
		case EngineComponent::GravitySource:
			number = readNumberOf<GravitySource>(iEntity, iField);
			break;
		case EngineComponent::Environment:
			number = readNumberOf<Environment>(iEntity, iField);
			break;
		case EngineComponent::Light:
			number = readNumberOf<Light>(iEntity, iField);
			break;
		case EngineComponent::Spin:
			number = readNumberOf<Spin>(iEntity, iField);
			break;
		case EngineComponent::Camera:
			number = readNumberOf<Camera>(iEntity, iField);
			break;
	}
	if (number && isTickedAngle(iEntity, iField))
		number = iEntity.getComponent<Spin>().m_angle;
	return number;
}

auto writeEngineValue(const scene::Entity& iEntity, const EngineFieldRef& iField, const ScriptValue& iValue) -> bool {
	if (!iEntity)
		return false;
	return writeEngine(iEntity, iField, [&iValue](const auto& iTarget, auto& ioComponent) -> bool {
		return iTarget.set(ioComponent, iValue);
	});
}

auto writeEngineNumber(const scene::Entity& iEntity, const EngineFieldRef& iField, const double iValue) -> bool {
	if (!iEntity)
		return false;
	return writeEngine(iEntity, iField, [iValue](const auto& iTarget, auto& ioComponent) -> bool {
		return iTarget.setNumber(ioComponent, iValue);
	});
}

auto getEngineField(const scene::Entity& iEntity, const std::string_view iComponent, const std::string_view iField)
		-> std::optional<ScriptProperty> {
	const auto ref = iEntity ? resolveEngineField(iComponent, iField) : std::nullopt;
	if (!ref)
		return std::nullopt;
	auto value = readEngineValue(iEntity, *ref);
	if (!value)
		return std::nullopt;
	ScriptProperty property;
	property.name = std::string{ref->name};
	property.type = ref->type;
	property.value = std::move(*value);
	property.defaultValue = property.value;
	return property;
}

auto getEngineNumber(const scene::Entity& iEntity, const std::string_view iComponent, const std::string_view iField)
		-> std::optional<double> {
	const auto ref = iEntity ? resolveEngineField(iComponent, iField) : std::nullopt;
	return ref ? readEngineNumber(iEntity, *ref) : std::nullopt;
}

auto setEngineField(const scene::Entity& iEntity, const std::string_view iComponent, const ScriptProperty& iField)
		-> bool {
	const auto ref = iEntity ? resolveEngineField(iComponent, iField.name) : std::nullopt;
	return ref && ref->type == iField.type && writeEngineValue(iEntity, *ref, iField.value);
}

auto setEngineNumber(const scene::Entity& iEntity, const std::string_view iComponent, const std::string_view iField,
					 const double iValue) -> bool {
	const auto ref = iEntity ? resolveEngineField(iComponent, iField) : std::nullopt;
	return ref && writeEngineNumber(iEntity, *ref, iValue);
}

}// namespace owl::script
