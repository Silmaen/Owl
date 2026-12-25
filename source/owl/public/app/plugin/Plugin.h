/**
 * @file Plugin.h
 * @author Silmaen
 * @date 23/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#pragma once

#include "app/plugin/PluginApi.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <vector>

/**
 * @brief
 *  Header-only C++ layer over the C plugin interface (`PluginApi.h`), compiled into the plugin: no engine symbol, no
 *  C++ type crosses the boundary.
 */
namespace owl::app::plugin {

/**
 * @brief
 *  Named fields of a Lua call: the arguments read, or the results written.
 */
class Table final {
public:
	/**
	 * @brief
	 *  Wrap a table of the engine.
	 * @param[in] iHost The functions of the engine.
	 * @param[in] iTable The table.
	 */
	Table(const OwlPluginHost* iHost, OwlTable* iTable) : mp_host{iHost}, mp_table{iTable} {}

	/**
	 * @brief
	 *  Read a number (a boolean as 0 or 1).
	 * @param[in] iKey The field.
	 * @return The number, or nothing when the field holds none.
	 */
	[[nodiscard]] auto getNumber(const char* iKey) const -> std::optional<double> {
		double value = 0.0;
		if (mp_host->tableGetNumber(mp_table, iKey, &value) == 0)
			return std::nullopt;
		return value;
	}

	/**
	 * @brief
	 *  Read a number with a default.
	 * @param[in] iKey The field.
	 * @param[in] iDefault Returned when the field holds no number.
	 * @return The number.
	 */
	[[nodiscard]] auto getNumber(const char* iKey, const double iDefault) const -> double {
		return getNumber(iKey).value_or(iDefault);
	}

	/**
	 * @brief
	 *  Read a text.
	 * @param[in] iKey The field.
	 * @return The text, or nothing when the field holds none.
	 */
	[[nodiscard]] auto getString(const char* iKey) const -> std::optional<std::string> {
		const char* text = mp_host->tableGetString(mp_table, iKey);
		if (text == nullptr)
			return std::nullopt;
		return std::string{text};
	}

	/**
	 * @brief
	 *  Set a number field.
	 * @param[in] iKey The field.
	 * @param[in] iValue The number.
	 */
	void set(const char* iKey, const double iValue) const { mp_host->tableSetNumber(mp_table, iKey, iValue); }

	/**
	 * @brief
	 *  Set a whole number field.
	 * @param[in] iKey The field.
	 * @param[in] iValue The number.
	 */
	void set(const char* iKey, const int64_t iValue) const { mp_host->tableSetInteger(mp_table, iKey, iValue); }

	/**
	 * @brief
	 *  Set a boolean field.
	 * @param[in] iKey The field.
	 * @param[in] iValue The boolean.
	 */
	void set(const char* iKey, const bool iValue) const { mp_host->tableSetBool(mp_table, iKey, iValue ? 1 : 0); }

	/**
	 * @brief
	 *  Set a text field.
	 * @param[in] iKey The field.
	 * @param[in] iValue The text.
	 */
	void set(const char* iKey, const std::string& iValue) const {
		mp_host->tableSetString(mp_table, iKey, iValue.c_str());
	}

	/**
	 * @brief
	 *  Set the message of the Lua error raised when the function fails.
	 * @param[in] iMessage The message.
	 */
	void setError(const std::string& iMessage) const { mp_host->tableSetError(mp_table, iMessage.c_str()); }

private:
	/// The functions of the engine.
	const OwlPluginHost* mp_host;
	/// The table.
	OwlTable* mp_table;
};

/**
 * @brief
 *  A scene of the engine, seen through the plugin interface.
 */
class Scene final {
public:
	/**
	 * @brief
	 *  Wrap a scene of the engine.
	 * @param[in] iHost The functions of the engine.
	 * @param[in] iScene The scene.
	 */
	Scene(const OwlPluginHost* iHost, OwlScene* iScene) : mp_host{iHost}, mp_scene{iScene} {}

	/**
	 * @brief
	 *  Visit the entities that have a component.
	 * @tparam Fn Callable taking an `OwlEntity`.
	 * @param[in] iComponentKey Key of the component (`Transform` for every entity).
	 * @param[in] iVisitor Called once per entity.
	 */
	template<typename Fn>
	void forEach(const char* iComponentKey, Fn&& iVisitor) const {
		auto trampoline = [](void* iUserData, OwlScene* /*iScene*/, const OwlEntity iEntity) -> void {
			(*static_cast<std::remove_reference_t<Fn>*>(iUserData))(iEntity);
		};
		mp_host->forEachEntity(mp_scene, iComponentKey, trampoline, &iVisitor);
	}

	/**
	 * @brief
	 *  Whether an entity has a component.
	 * @param[in] iEntity The entity.
	 * @param[in] iComponentKey Key of the component.
	 * @return True when it has it.
	 */
	[[nodiscard]] auto hasComponent(const OwlEntity iEntity, const char* iComponentKey) const -> bool {
		return mp_host->hasComponent(mp_scene, iEntity, iComponentKey) != 0;
	}

	/**
	 * @brief
	 *  Read the local transform of an entity.
	 * @param[in] iEntity The entity.
	 * @return The transform, or nothing when the entity does not exist.
	 */
	[[nodiscard]] auto getTransform(const OwlEntity iEntity) const -> std::optional<OwlTransform> {
		OwlTransform transform{};
		if (mp_host->getTransform(mp_scene, iEntity, &transform) == 0)
			return std::nullopt;
		return transform;
	}

	/**
	 * @brief
	 *  Write the local transform of an entity.
	 * @param[in] iEntity The entity.
	 * @param[in] iTransform The transform.
	 * @return True when the entity exists.
	 */
	[[nodiscard]] auto setTransform(const OwlEntity iEntity, const OwlTransform& iTransform) const -> bool {
		return mp_host->setTransform(mp_scene, iEntity, &iTransform) != 0;
	}

	/**
	 * @brief
	 *  Read the numbers of a field of a component.
	 * @param[in] iEntity The entity.
	 * @param[in] iComponentKey Key of the component.
	 * @param[in] iField Name of the field.
	 * @return Its numbers; empty when the entity has no such field.
	 */
	[[nodiscard]] auto getField(const OwlEntity iEntity, const char* iComponentKey, const char* iField) const
			-> std::vector<double> {
		std::array<double, 4> values{};
		const uint32_t count = mp_host->getField(mp_scene, iEntity, iComponentKey, iField, values.data());
		return {values.begin(), values.begin() + count};
	}

	/**
	 * @brief
	 *  Read the first number of a field, with a default.
	 * @param[in] iEntity The entity.
	 * @param[in] iComponentKey Key of the component.
	 * @param[in] iField Name of the field.
	 * @param[in] iDefault Returned when the entity has no such field.
	 * @return The number.
	 */
	[[nodiscard]] auto getNumber(const OwlEntity iEntity, const char* iComponentKey, const char* iField,
								 const double iDefault) const -> double {
		const auto values = getField(iEntity, iComponentKey, iField);
		return values.empty() ? iDefault : values.front();
	}

	/**
	 * @brief
	 *  Write the numbers of a field of a component.
	 * @param[in] iEntity The entity.
	 * @param[in] iComponentKey Key of the component.
	 * @param[in] iField Name of the field.
	 * @param[in] iValues Its numbers.
	 * @return True when the field was written.
	 */
	auto setField(const OwlEntity iEntity, const char* iComponentKey, const char* iField,
				  const std::vector<double>& iValues) const -> bool {
		return mp_host->setField(mp_scene, iEntity, iComponentKey, iField, iValues.data(),
								 static_cast<uint32_t>(iValues.size())) != 0;
	}

	/**
	 * @brief
	 *  The scene of the engine.
	 * @return The handle.
	 */
	[[nodiscard]] auto getHandle() const -> OwlScene* { return mp_scene; }

private:
	/// The functions of the engine.
	const OwlPluginHost* mp_host;
	/// The scene.
	OwlScene* mp_scene;
};

/**
 * @brief
 *  What a render layer of a plugin draws with during one frame.
 */
class DrawContext final {
public:
	/**
	 * @brief
	 *  Wrap a draw context of the engine.
	 * @param[in] iHost The functions of the engine.
	 * @param[in] iContext The context.
	 */
	DrawContext(const OwlPluginHost* iHost, OwlDrawContext* iContext) : mp_host{iHost}, mp_context{iContext} {}

	/**
	 * @brief
	 *  Draw a coloured quad.
	 * @param[in] iQuad The quad.
	 */
	void draw(const OwlQuad& iQuad) const { mp_host->drawQuad(mp_context, &iQuad); }

	/**
	 * @brief
	 *  Draw a coloured disc or ring.
	 * @param[in] iCircle The circle.
	 */
	void draw(const OwlCircle& iCircle) const { mp_host->drawCircle(mp_context, &iCircle); }

	/**
	 * @brief
	 *  Name of the layer being drawn.
	 * @return The name.
	 */
	[[nodiscard]] auto getLayerName() const -> std::string_view { return mp_host->getLayerName(mp_context); }

private:
	/// The functions of the engine.
	const OwlPluginHost* mp_host;
	/// The context.
	OwlDrawContext* mp_context;
};

/**
 * @brief
 *  One field of a component declared through `Host::addComponent`.
 */
struct Field {
	/// Name of the field.
	std::string name;
	/// Its type.
	OwlFieldType type = OWL_FIELD_FLOAT;
	/// Default numbers.
	std::array<double, 4> defaultValue{};
	/// Default text of a text field.
	std::string defaultText;
	/// Smallest value, when set.
	std::optional<float> min = std::nullopt;
	/// Largest value, when set.
	std::optional<float> max = std::nullopt;
	/// Drag step, when set.
	std::optional<float> step = std::nullopt;
};

namespace detail {

/**
 * @brief
 *  What a plugin keeps alive behind the user data of its registrations: one owner per plugin handle.
 */
struct Boxes {
	/// The boxed callables, freed when the plugin unloads.
	std::vector<std::shared_ptr<void>> items;
};

/**
 * @brief
 *  The boxes of every plugin compiled into this binary, by plugin handle.
 * @return The map.
 */
inline auto boxes() -> std::map<const OwlPlugin*, Boxes>& {
	static std::map<const OwlPlugin*, Boxes> map;
	return map;
}

/**
 * @brief
 *  Free the boxes of one plugin.
 * @param[in] iHost The functions of the engine given to that plugin.
 */
inline void releaseBoxes(const OwlPluginHost* iHost) { boxes().erase(iHost->plugin); }

}// namespace detail

/**
 * @brief
 *  The engine as a plugin sees it while it loads: registration of what it adds and the log.
 */
class Host final {
public:
	/// A Lua function: reads the arguments, writes the results, returns false (after `setError`) to raise.
	using LuaFunction = std::function<bool(const Table& iArgs, const Table& oResults)>;
	/// A physics step: the scene and the tick duration in seconds.
	using PhysicsStep = std::function<void(const Scene& ioScene, double iDeltaSeconds)>;

	/**
	 * @brief
	 *  Wrap the functions of the engine.
	 * @param[in] iHost The functions.
	 */
	explicit Host(const OwlPluginHost* iHost) : mp_host{iHost} {}

	/**
	 * @brief
	 *  The functions of the engine.
	 * @return The C table.
	 */
	[[nodiscard]] auto getHandle() const -> const OwlPluginHost* { return mp_host; }

	/**
	 * @brief
	 *  Id of the pack carrying the plugin, the prefix of its component keys.
	 * @return The id.
	 */
	[[nodiscard]] auto getPackId() const -> std::string_view { return mp_host->packId; }

	/**
	 * @brief
	 *  Write a message to the log of the engine.
	 * @param[in] iLevel The level.
	 * @param[in] iMessage The message.
	 */
	void log(const OwlLogLevel iLevel, const std::string& iMessage) const {
		mp_host->log(mp_host->plugin, static_cast<uint32_t>(iLevel), iMessage.c_str());
	}

	/**
	 * @brief
	 *  Give the scripts a function, `table.name{...}`.
	 * @param[in] iPath Dotted path of the function.
	 * @param[in] iFunction The function.
	 * @return True on success.
	 */
	[[nodiscard]] auto addLuaFunction(const std::string& iPath, LuaFunction iFunction) const -> bool {
		struct Box {
			const OwlPluginHost* host;
			LuaFunction function;
		};
		auto box = std::make_shared<Box>(Box{.host = mp_host, .function = std::move(iFunction)});
		auto call = [](void* iUserData, const OwlTable* iArgs, OwlTable* oResults) -> int {
			const auto* self = static_cast<const Box*>(iUserData);
			// The engine never writes the arguments: the cast only lets one wrapper type serve both tables.
			const Table args{self->host, const_cast<OwlTable*>(iArgs)};
			const Table results{self->host, oResults};
			return self->function(args, results) ? 1 : 0;
		};
		void* userData = box.get();
		detail::boxes()[mp_host->plugin].items.push_back(std::move(box));
		return mp_host->registerLuaFunction(mp_host->plugin, iPath.c_str(), call, userData) != 0;
	}

	/**
	 * @brief
	 *  Declare a component.
	 * @param[in] iKey Key of the component, starting with the pack id and a dot.
	 * @param[in] iFields The fields.
	 * @return True on success.
	 */
	[[nodiscard]] auto addComponent(const std::string& iKey, const std::vector<Field>& iFields) const -> bool {
		std::vector<OwlFieldDesc> fields;
		fields.reserve(iFields.size());
		for (const auto& field: iFields) {
			OwlFieldDesc desc{};
			desc.name = field.name.c_str();
			desc.type = static_cast<uint32_t>(field.type);
			for (size_t index = 0; index < field.defaultValue.size(); ++index)
				desc.defaultValue[index] = field.defaultValue[index];
			desc.defaultText = field.defaultText.c_str();
			if (field.min) {
				desc.flags |= OWL_FIELD_HAS_MIN;
				desc.min = *field.min;
			}
			if (field.max) {
				desc.flags |= OWL_FIELD_HAS_MAX;
				desc.max = *field.max;
			}
			if (field.step) {
				desc.flags |= OWL_FIELD_HAS_STEP;
				desc.step = *field.step;
			}
			fields.push_back(desc);
		}
		const OwlComponentDesc component{.key = iKey.c_str(),
										 .fields = fields.data(),
										 .fieldCount = static_cast<uint32_t>(fields.size())};
		return mp_host->registerComponent(mp_host->plugin, &component) != 0;
	}

	/**
	 * @brief
	 *  Declare a render layer family whose layers are objects of a class.
	 *
	 * `Layer` is constructed from the name of the layer in the stack and has `void render(const DrawContext&, const
	 * Scene&)`; a `void configure(std::string_view iYaml)` is optional.
	 * @tparam Layer The class of the layers.
	 * @param[in] iType Type key of the family.
	 * @return True on success.
	 */
	template<typename Layer>
	[[nodiscard]] auto addRenderLayer(const std::string& iType) const -> bool {
		struct Family {
			const OwlPluginHost* host;
		};
		struct Instance {
			const OwlPluginHost* host;
			Layer layer;
		};
		auto family = std::make_shared<Family>(Family{.host = mp_host});
		OwlRenderLayerDesc desc{};
		desc.type = iType.c_str();
		desc.userData = family.get();
		desc.create = [](void* iUserData, const char* iName) -> void* {
			return new Instance{.host = static_cast<Family*>(iUserData)->host,// NOLINT(cppcoreguidelines-owning-memory)
								.layer = Layer{std::string{iName}}};
		};
		desc.destroy = [](void* /*iUserData*/, void* iInstance) -> void {
			delete static_cast<Instance*>(iInstance);// NOLINT(cppcoreguidelines-owning-memory)
		};
		desc.configure = [](void* iInstance, const char* iYaml) -> void {
			if constexpr (requires(Layer& ioLayer) { ioLayer.configure(std::string_view{}); })
				static_cast<Instance*>(iInstance)->layer.configure(std::string_view{iYaml});
		};
		desc.render = [](void* iInstance, OwlDrawContext* iContext, OwlScene* iScene) -> void {
			auto* self = static_cast<Instance*>(iInstance);
			self->layer.render(DrawContext{self->host, iContext}, Scene{self->host, iScene});
		};
		detail::boxes()[mp_host->plugin].items.push_back(std::move(family));
		return mp_host->registerRenderLayer(mp_host->plugin, &desc) != 0;
	}

	/**
	 * @brief
	 *  Run a step at every fixed tick of a playing scene, after the physics of the engine.
	 * @param[in] iName Name of the step, unique in the plugin.
	 * @param[in] iStep The step.
	 * @return True on success.
	 */
	[[nodiscard]] auto addPhysicsStep(const std::string& iName, PhysicsStep iStep) const -> bool {
		struct Box {
			const OwlPluginHost* host;
			PhysicsStep step;
		};
		auto box = std::make_shared<Box>(Box{.host = mp_host, .step = std::move(iStep)});
		auto call = [](void* iUserData, OwlScene* ioScene, const double iDeltaSeconds) -> void {
			const auto* self = static_cast<const Box*>(iUserData);
			self->step(Scene{self->host, ioScene}, iDeltaSeconds);
		};
		void* userData = box.get();
		detail::boxes()[mp_host->plugin].items.push_back(std::move(box));
		return mp_host->registerPhysicsStep(mp_host->plugin, iName.c_str(), call, userData) != 0;
	}

private:
	/// The functions of the engine.
	const OwlPluginHost* mp_host;
};

}// namespace owl::app::plugin

/**
 * @brief
 *  Define the entry points of a plugin binary: `LOAD` is a function `bool(const owl::app::plugin::Host&)`.
 * @param NAME Name of the plugin (text).
 * @param VERSION Version of the plugin (text).
 * @param DESCRIPTION One-line description (text).
 * @param LOAD The function registering what the plugin adds.
 */
#define OWL_PLUGIN(NAME, VERSION, DESCRIPTION, LOAD)                                                                   \
	extern "C" OWL_PLUGIN_EXPORT auto owlPluginInfo() -> const OwlPluginInfo* {                                        \
		static const OwlPluginInfo info{OWL_PLUGIN_API_MAJOR, OWL_PLUGIN_API_MINOR, NAME, VERSION, DESCRIPTION};       \
		return &info;                                                                                                  \
	}                                                                                                                  \
	extern "C" OWL_PLUGIN_EXPORT auto owlPluginLoad(const OwlPluginHost* iHost) -> int {                               \
		return LOAD(owl::app::plugin::Host{iHost}) ? 1 : 0;                                                            \
	}                                                                                                                  \
	extern "C" OWL_PLUGIN_EXPORT void owlPluginUnload(const OwlPluginHost* iHost) {                                    \
		owl::app::plugin::detail::releaseBoxes(iHost);                                                                 \
	}

/**
 * @brief
 *  Define a function returning the entry points of a plugin linked into the game (the Web, or any static build),
 *  given to `PluginManager::registerStaticPlugin`; the game declares it as `auto FUNCTION() -> OwlPluginEntryPoints;`.
 * @param FUNCTION Name of the function defined.
 * @param NAME Name of the plugin (text).
 * @param VERSION Version of the plugin (text).
 * @param DESCRIPTION One-line description (text).
 * @param LOAD The function registering what the plugin adds.
 */
#define OWL_STATIC_PLUGIN(FUNCTION, NAME, VERSION, DESCRIPTION, LOAD)                                                  \
	auto FUNCTION() -> OwlPluginEntryPoints;                                                                           \
	auto FUNCTION() -> OwlPluginEntryPoints {                                                                          \
		return OwlPluginEntryPoints{                                                                                   \
				.info = []() -> const OwlPluginInfo* {                                                                 \
					static const OwlPluginInfo info{OWL_PLUGIN_API_MAJOR, OWL_PLUGIN_API_MINOR, NAME, VERSION,         \
													DESCRIPTION};                                                      \
					return &info;                                                                                      \
				},                                                                                                     \
				.load = [](const OwlPluginHost* iHost) -> int { return LOAD(owl::app::plugin::Host{iHost}) ? 1 : 0; }, \
				.unload = [](const OwlPluginHost* iHost) -> void { owl::app::plugin::detail::releaseBoxes(iHost); }};  \
	}
