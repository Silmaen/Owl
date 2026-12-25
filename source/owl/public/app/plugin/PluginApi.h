/**
 * @file PluginApi.h
 * @author Silmaen
 * @date 23/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#pragma once

// The stable C boundary between the engine and a native plugin: plain structs and function pointers only, so a
// plugin built by another compiler (MinGW, MSVC, Clang) talks to the engine. It must stay valid C.
// NOLINTBEGIN(performance-enum-size,modernize-use-using,modernize-use-trailing-return-type,modernize-redundant-void-arg,readability-identifier-naming,modernize-use-auto) C declarations

#include <stdint.h>// NOLINT(modernize-deprecated-headers) the header is C

/// Major version of the plugin interface: the major version of the engine; a plugin of another major does not load.
#define OWL_PLUGIN_API_MAJOR 1
/// Minor version of the plugin interface: a plugin built for minor `y` loads in an engine of minor `z >= y`.
#define OWL_PLUGIN_API_MINOR 0

#if defined(_WIN32)
/// Exports an entry point of the plugin binary.
#define OWL_PLUGIN_EXPORT __declspec(dllexport)
#else
/// Exports an entry point of the plugin binary.
#define OWL_PLUGIN_EXPORT __attribute__((visibility("default")))
#endif

/// Name of the exported function returning the `OwlPluginInfo` of a plugin binary.
#define OWL_PLUGIN_INFO_SYMBOL "owlPluginInfo"
/// Name of the exported function the engine calls once to load a plugin binary.
#define OWL_PLUGIN_LOAD_SYMBOL "owlPluginLoad"
/// Name of the exported function the engine calls before it unloads a plugin binary (optional).
#define OWL_PLUGIN_UNLOAD_SYMBOL "owlPluginUnload"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief
 *  The engine's record of one loaded plugin, passed back to every registration (opaque).
 */
typedef struct OwlPlugin OwlPlugin;

/**
 * @brief
 *  A scene of the engine (opaque).
 */
typedef struct OwlScene OwlScene;

/**
 * @brief
 *  Named fields passed to or returned by a Lua function of a plugin (opaque).
 */
typedef struct OwlTable OwlTable;

/**
 * @brief
 *  What a render layer of a plugin draws with during one frame (opaque).
 */
typedef struct OwlDrawContext OwlDrawContext;

/// An entity of a scene: its UUID, 0 for none.
typedef uint64_t OwlEntity;

/**
 * @brief
 *  Level of a message a plugin writes to the log of the engine.
 */
typedef enum OwlLogLevel {
	OWL_LOG_TRACE = 0,///< Per-frame detail.
	OWL_LOG_DEBUG = 1,///< Developer detail.
	OWL_LOG_INFO = 2,///< Milestone a user follows.
	OWL_LOG_WARN = 3,///< Recoverable failure.
	OWL_LOG_ERROR = 4///< Request not fulfilled.
} OwlLogLevel;

/**
 * @brief
 *  Type of a field of a component a plugin declares, the types of the script properties.
 */
typedef enum OwlFieldType {
	OWL_FIELD_FLOAT = 0,///< A number (`defaultValue[0]`).
	OWL_FIELD_INT = 1,///< A whole number (`defaultValue[0]`).
	OWL_FIELD_STRING = 2,///< A text (`defaultText`).
	OWL_FIELD_BOOL = 3,///< A boolean (`defaultValue[0]` not zero).
	OWL_FIELD_COLOR = 4,///< An RGBA colour in 0..1 (`defaultValue[0..3]`).
	OWL_FIELD_VEC2 = 5,///< Two numbers (`defaultValue[0..1]`).
	OWL_FIELD_VEC3 = 6,///< Three numbers (`defaultValue[0..2]`).
	OWL_FIELD_ENTITY = 7///< The UUID of an entity of the scene, 0 for none.
} OwlFieldType;

/// `OwlFieldDesc::flags`: `min` is set.
#define OWL_FIELD_HAS_MIN 1u
/// `OwlFieldDesc::flags`: `max` is set.
#define OWL_FIELD_HAS_MAX 2u
/// `OwlFieldDesc::flags`: `step` is set.
#define OWL_FIELD_HAS_STEP 4u

/**
 * @brief
 *  What a plugin binary says of itself, read before it loads.
 */
typedef struct OwlPluginInfo {
	/// `OWL_PLUGIN_API_MAJOR` the plugin was built with.
	uint32_t apiMajor;
	/// `OWL_PLUGIN_API_MINOR` the plugin was built with.
	uint32_t apiMinor;
	/// Name of the plugin, what the manifest of its pack names it by.
	const char* name;
	/// Version of the plugin (`major.minor.patch`).
	const char* version;
	/// One-line description.
	const char* description;
} OwlPluginInfo;

/**
 * @brief
 *  One field of a component a plugin declares.
 */
typedef struct OwlFieldDesc {
	/// Name of the field, unique in the component.
	const char* name;
	/// Its type (`OwlFieldType`).
	uint32_t type;
	/// Default value of a number, boolean, colour, vector or entity field.
	double defaultValue[4];
	/// Default value of a text field; may be null.
	const char* defaultText;
	/// Which of `min`, `max`, `step` are set (`OWL_FIELD_HAS_*`).
	uint32_t flags;
	/// Smallest value of a number or vector component.
	float min;
	/// Largest value of a number or vector component.
	float max;
	/// Drag step in the inspector.
	float step;
} OwlFieldDesc;

/**
 * @brief
 *  A component a plugin declares: saved with the scenes, copied with the entities, drawn by the inspector.
 */
typedef struct OwlComponentDesc {
	/// Key of the component, starting with the id of the pack and a dot (`demo.native.Glow`).
	const char* key;
	/// The fields, in inspector order.
	const OwlFieldDesc* fields;
	/// Number of fields.
	uint32_t fieldCount;
} OwlComponentDesc;

/**
 * @brief
 *  Local transform of an entity.
 */
typedef struct OwlTransform {
	/// Position.
	float translation[3];
	/// Rotation in radians around X, Y and Z.
	float rotation[3];
	/// Scale.
	float scale[3];
} OwlTransform;

/**
 * @brief
 *  A coloured quad a render layer draws.
 */
typedef struct OwlQuad {
	/// Centre in world units.
	float position[3];
	/// Width and height in world units.
	float size[2];
	/// Rotation around Z in radians.
	float rotation;
	/// RGBA colour in 0..1.
	float color[4];
} OwlQuad;

/**
 * @brief
 *  A coloured disc or ring a render layer draws.
 */
typedef struct OwlCircle {
	/// Centre in world units.
	float position[3];
	/// Radius in world units.
	float radius;
	/// Share of the radius filled from the rim, 1 for a disc.
	float thickness;
	/// Blur of the rim, 0 for a sharp edge.
	float fade;
	/// RGBA colour in 0..1.
	float color[4];
} OwlCircle;

/**
 * @brief
 *  A Lua function of a plugin, called as `table.name{...}` with one table.
 * @param[in] userData What the plugin gave at registration.
 * @param[in] args The fields of the table passed.
 * @param[out] results The fields of the table returned.
 * @return Not zero on success; zero raises a Lua error with the message given to `tableSetError`.
 */
typedef int (*OwlLuaFunction)(void* userData, const OwlTable* args, OwlTable* results);

/**
 * @brief
 *  A physics step of a plugin, run at every fixed tick of a playing scene after the physics of the engine.
 * @param[in] userData What the plugin gave at registration.
 * @param[in,out] scene The scene.
 * @param[in] deltaSeconds Duration of the tick.
 */
typedef void (*OwlPhysicsStep)(void* userData, OwlScene* scene, double deltaSeconds);

/**
 * @brief
 *  Called once per entity by `forEachEntity`.
 * @param[in] userData What the plugin passed to `forEachEntity`.
 * @param[in,out] scene The scene.
 * @param[in] entity The entity.
 */
typedef void (*OwlEntityVisitor)(void* userData, OwlScene* scene, OwlEntity entity);

/**
 * @brief
 *  A render layer family of a plugin: a type key of the renderer stack and its callbacks.
 */
typedef struct OwlRenderLayerDesc {
	/// Type key of the family (`RendererGlow`), what a stack entry or a `renderLayers:` entry names.
	const char* type;
	/// Given to `create` and `destroy`.
	void* userData;
	/**
	 * @brief
	 *  Create the state of one layer of the stack (optional: null gives every layer `userData`).
	 * @param[in] userData The `userData` of the family.
	 * @param[in] name Name of the layer in the stack.
	 * @return The state of the layer.
	 */
	void* (*create)(void* userData, const char* name);
	/**
	 * @brief
	 *  Destroy the state of a layer (optional).
	 * @param[in] userData The `userData` of the family.
	 * @param[in] instance The state `create` returned.
	 */
	void (*destroy)(void* userData, void* instance);
	/**
	 * @brief
	 *  Apply the configuration of the layer, a YAML map as text (optional).
	 * @param[in] instance The state of the layer.
	 * @param[in] yaml The configuration.
	 */
	void (*configure)(void* instance, const char* yaml);
	/**
	 * @brief
	 *  Draw the layer, in the world space of the camera of the frame.
	 * @param[in] instance The state of the layer.
	 * @param[in] context What the layer draws with (`drawQuad`, `drawCircle`).
	 * @param[in,out] scene The scene drawn.
	 */
	void (*render)(void* instance, OwlDrawContext* context, OwlScene* scene);
} OwlRenderLayerDesc;

/**
 * @brief
 *  The functions the engine gives a plugin. Members are only ever appended: a plugin checks `structSize` before using
 *  a member of a later minor version.
 */
typedef struct OwlPluginHost {
	/// `sizeof(OwlPluginHost)` of the engine.
	uint32_t structSize;
	/// `OWL_PLUGIN_API_MAJOR` of the engine.
	uint32_t apiMajor;
	/// `OWL_PLUGIN_API_MINOR` of the engine.
	uint32_t apiMinor;
	/// The plugin, passed back to every registration.
	OwlPlugin* plugin;
	/// Id of the extension pack carrying the plugin.
	const char* packId;

	/**
	 * @brief
	 *  Write a message to the log of the engine.
	 * @param[in] plugin The plugin.
	 * @param[in] level Its level (`OwlLogLevel`).
	 * @param[in] message The message.
	 */
	void (*log)(OwlPlugin* plugin, uint32_t level, const char* message);
	/**
	 * @brief
	 *  Give the scripts a function, `table.name{...}` (`ScriptEngine::registerHostFunction`).
	 * @param[in] plugin The plugin.
	 * @param[in] path Dotted path of the function.
	 * @param[in] function The function.
	 * @param[in] userData Given to the function.
	 * @return Not zero on success.
	 */
	int (*registerLuaFunction)(OwlPlugin* plugin, const char* path, OwlLuaFunction function, void* userData);
	/**
	 * @brief
	 *  Declare a component.
	 * @param[in] plugin The plugin.
	 * @param[in] component The component, copied.
	 * @return Not zero on success; zero for a key without the pack id or already taken.
	 */
	int (*registerComponent)(OwlPlugin* plugin, const OwlComponentDesc* component);
	/**
	 * @brief
	 *  Declare a render layer family.
	 * @param[in] plugin The plugin.
	 * @param[in] layer The family, copied.
	 * @return Not zero on success; zero for a type key already taken.
	 */
	int (*registerRenderLayer)(OwlPlugin* plugin, const OwlRenderLayerDesc* layer);
	/**
	 * @brief
	 *  Run a step at every fixed tick of a playing scene, after the physics of the engine.
	 * @param[in] plugin The plugin.
	 * @param[in] name Name of the step, unique in the plugin.
	 * @param[in] step The step.
	 * @param[in] userData Given to the step.
	 * @return Not zero on success.
	 */
	int (*registerPhysicsStep)(OwlPlugin* plugin, const char* name, OwlPhysicsStep step, void* userData);

	/**
	 * @brief
	 *  Read a number (or a boolean as 0 / 1) of a table.
	 * @param[in] table The table.
	 * @param[in] key The field.
	 * @param[out] value The number.
	 * @return Not zero when the field holds a number.
	 */
	int (*tableGetNumber)(const OwlTable* table, const char* key, double* value);
	/**
	 * @brief
	 *  Read a text of a table.
	 * @param[in] table The table.
	 * @param[in] key The field.
	 * @return The text, valid during the call; null when the field holds no text.
	 */
	const char* (*tableGetString)(const OwlTable* table, const char* key);
	/**
	 * @brief
	 *  Set a number field of a table.
	 * @param[in,out] table The table.
	 * @param[in] key The field.
	 * @param[in] value The number.
	 */
	void (*tableSetNumber)(OwlTable* table, const char* key, double value);
	/**
	 * @brief
	 *  Set a whole number field of a table.
	 * @param[in,out] table The table.
	 * @param[in] key The field.
	 * @param[in] value The number.
	 */
	void (*tableSetInteger)(OwlTable* table, const char* key, int64_t value);
	/**
	 * @brief
	 *  Set a boolean field of a table.
	 * @param[in,out] table The table.
	 * @param[in] key The field.
	 * @param[in] value Not zero for true.
	 */
	void (*tableSetBool)(OwlTable* table, const char* key, int value);
	/**
	 * @brief
	 *  Set a text field of a table.
	 * @param[in,out] table The table.
	 * @param[in] key The field.
	 * @param[in] value The text, copied.
	 */
	void (*tableSetString)(OwlTable* table, const char* key, const char* value);
	/**
	 * @brief
	 *  Set the message of the Lua error raised when the function returns zero.
	 * @param[in,out] table The results of the call.
	 * @param[in] message The message, copied.
	 */
	void (*tableSetError)(OwlTable* table, const char* message);

	/**
	 * @brief
	 *  Visit the entities of a scene that have a component.
	 * @param[in,out] scene The scene.
	 * @param[in] componentKey Key of the component (`Transform` for every entity).
	 * @param[in] visitor Called once per entity; it may change components, not create or destroy entities.
	 * @param[in] userData Given to the visitor.
	 */
	void (*forEachEntity)(OwlScene* scene, const char* componentKey, OwlEntityVisitor visitor, void* userData);
	/**
	 * @brief
	 *  Whether an entity has a component.
	 * @param[in] scene The scene.
	 * @param[in] entity The entity.
	 * @param[in] componentKey Key of the component.
	 * @return Not zero when it has it.
	 */
	int (*hasComponent)(OwlScene* scene, OwlEntity entity, const char* componentKey);
	/**
	 * @brief
	 *  Read the local transform of an entity.
	 * @param[in] scene The scene.
	 * @param[in] entity The entity.
	 * @param[out] transform The transform.
	 * @return Not zero when the entity exists.
	 */
	int (*getTransform)(OwlScene* scene, OwlEntity entity, OwlTransform* transform);
	/**
	 * @brief
	 *  Write the local transform of an entity.
	 * @param[in,out] scene The scene.
	 * @param[in] entity The entity.
	 * @param[in] transform The transform.
	 * @return Not zero when the entity exists.
	 */
	int (*setTransform)(OwlScene* scene, OwlEntity entity, const OwlTransform* transform);
	/**
	 * @brief
	 *  Read a number, boolean, colour, vector or entity field of a component of a plugin or of a Lua mod.
	 * @param[in] scene The scene.
	 * @param[in] entity The entity.
	 * @param[in] componentKey Key of the component.
	 * @param[in] field Name of the field.
	 * @param[out] values Its numbers (one for a number, four for a colour).
	 * @return Number of values written, 0 when the entity has no such field or it holds a text.
	 */
	uint32_t (*getField)(OwlScene* scene, OwlEntity entity, const char* componentKey, const char* field,
						 double values[4]);
	/**
	 * @brief
	 *  Write a number, boolean, colour, vector or entity field of a component.
	 * @param[in,out] scene The scene.
	 * @param[in] entity The entity.
	 * @param[in] componentKey Key of the component.
	 * @param[in] field Name of the field.
	 * @param[in] values Its numbers.
	 * @param[in] count Number of values, at least those of the field type.
	 * @return Not zero when the field was written.
	 */
	int (*setField)(OwlScene* scene, OwlEntity entity, const char* componentKey, const char* field,
					const double* values, uint32_t count);

	/**
	 * @brief
	 *  Draw a coloured quad.
	 * @param[in,out] context The draw context of the frame.
	 * @param[in] quad The quad.
	 */
	void (*drawQuad)(OwlDrawContext* context, const OwlQuad* quad);
	/**
	 * @brief
	 *  Draw a coloured disc or ring.
	 * @param[in,out] context The draw context of the frame.
	 * @param[in] circle The circle.
	 */
	void (*drawCircle)(OwlDrawContext* context, const OwlCircle* circle);
	/**
	 * @brief
	 *  Name of the layer being drawn.
	 * @param[in] context The draw context of the frame.
	 * @return The name, valid during the frame.
	 */
	const char* (*getLayerName)(const OwlDrawContext* context);
} OwlPluginHost;

/**
 * @brief
 *  Returns what the plugin says of itself (`owlPluginInfo`).
 * @return The information, kept by the plugin while it is loaded.
 */
typedef const OwlPluginInfo* (*OwlPluginInfoFunction)(void);

/**
 * @brief
 *  Loads the plugin (`owlPluginLoad`): it registers what it adds through the host.
 * @param[in] host The functions of the engine, valid until the plugin unloads.
 * @return Not zero on success; zero leaves it unloaded and takes back what it registered.
 */
typedef int (*OwlPluginLoadFunction)(const OwlPluginHost* host);

/**
 * @brief
 *  Called before the plugin unloads (`owlPluginUnload`), once the engine took back what it registered.
 * @param[in] host The functions of the engine.
 */
typedef void (*OwlPluginUnloadFunction)(const OwlPluginHost* host);

/**
 * @brief
 *  The entry points of a plugin: the exported functions of a binary, or a plugin linked into the game.
 */
typedef struct OwlPluginEntryPoints {
	/// Returns what the plugin says of itself.
	OwlPluginInfoFunction info;
	/// Loads the plugin.
	OwlPluginLoadFunction load;
	/// Called before it unloads; may be null.
	OwlPluginUnloadFunction unload;
} OwlPluginEntryPoints;

#ifdef __cplusplus
}
#endif

// NOLINTEND(performance-enum-size,modernize-use-using,modernize-use-trailing-return-type,modernize-redundant-void-arg,readability-identifier-naming,modernize-use-auto)
