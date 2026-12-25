/**
 * @file PluginManager.h
 * @author Silmaen
 * @date 23/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#pragma once

#include "app/plugin/PluginApi.h"
#include "core/Core.h"
#include "core/expected.h"

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

namespace owl::data::assets::pack {
class ExtensionRegistry;
}// namespace owl::data::assets::pack

namespace owl::app::plugin {

/**
 * @brief
 *  Why a native plugin does not load.
 */
enum struct PluginError : uint8_t {
	NotAllowed,///< The game does not allow native plugins (`AllowNativePlugins`).
	NoBinary,///< The pack has no binary for this platform.
	Unsupported,///< This platform loads no binary at run time (the Web): the game links its plugins.
	OpenFailed,///< The binary does not open (missing, wrong architecture, unresolved symbols).
	NoEntryPoint,///< The binary does not export `owlPluginInfo` and `owlPluginLoad`.
	OtherMajor,///< Built for another major version of the engine.
	NewerMinor,///< Built for a later minor version of the engine.
	NameMismatch,///< Its `OwlPluginInfo::name` differs from the name the manifest gives.
	LoadFailed,///< Its `owlPluginLoad` returned zero.
	AlreadyLoaded///< A plugin of that pack and name is loaded.
};

/**
 * @brief
 *  Human-readable description of a plugin error.
 * @param[in] iError The error.
 * @return A short sentence fragment.
 */
[[nodiscard]] OWL_API auto describe(PluginError iError) -> std::string_view;

/**
 * @brief
 *  Name of the platform of this build, the key of a binary in the `plugins:` entries of a manifest.
 * @return `linux-x64`, `linux-arm64`, `windows-x64`, `android-arm64`, `web` or `unknown`.
 */
[[nodiscard]] OWL_API auto getPluginPlatform() -> std::string_view;

/**
 * @brief
 *  Whether a plugin built for an interface version loads in this engine: same major, minor not above the engine's.
 * @param[in] iMajor `apiMajor` of the plugin.
 * @param[in] iMinor `apiMinor` of the plugin.
 * @return Nothing when it loads, else why not (`OtherMajor`, `NewerMinor`).
 */
[[nodiscard]] OWL_API auto checkApiVersion(uint32_t iMajor, uint32_t iMinor) -> expected<void, PluginError>;

/**
 * @brief
 *  What a plugin binary says of itself.
 */
struct OWL_API PluginInfo {
	/// Name of the plugin.
	std::string name;
	/// Version of the plugin.
	std::string version;
	/// One-line description.
	std::string description;
	/// `OWL_PLUGIN_API_MAJOR` it was built with.
	uint32_t apiMajor = 0;
	/// `OWL_PLUGIN_API_MINOR` it was built with.
	uint32_t apiMinor = 0;
};

/**
 * @brief
 *  A plugin named by a mounted pack: loaded, or why not, and what it added.
 */
struct OWL_API PluginStatus {
	/// Id of the pack.
	std::string packId;
	/// Name of the plugin in the manifest.
	std::string name;
	/// The binary loaded, or looked for; empty for a plugin linked into the game.
	std::filesystem::path binary;
	/// What the binary says of itself (empty when it did not open).
	PluginInfo info;
	/// Whether it is loaded.
	bool loaded = false;
	/// Why it is not loaded; empty when it is.
	std::string issue;
	/// Dotted paths of its Lua functions.
	std::vector<std::string> luaFunctions;
	/// Keys of its components.
	std::vector<std::string> components;
	/// Type keys of its render layer families.
	std::vector<std::string> renderLayers;
	/// Names of its physics steps.
	std::vector<std::string> physicsSteps;
};

/**
 * @brief
 *  Native plugins of the mounted extension packs: loads the binaries their manifests name, gives them the host
 *  functions (`OwlPluginHost`), and takes back what they registered before it unloads them.
 *
 * A plugin adds Lua functions (`script::ScriptEngine::registerHostFunction`), components (saved and inspected like
 * the components of Lua mods, `scene::ScriptedComponents`), render layer families (`renderer::RenderLayerFactory`)
 * and physics steps (`scene::PhysicsSteps`). Nothing loads unless the game allows native plugins: the registry grants
 * the `nativePlugins` permission (`ExtensionRegistry::setNativePluginsAllowed`).
 */
class OWL_API PluginManager final {
public:
	PluginManager(const PluginManager&) = delete;

	PluginManager(PluginManager&&) = delete;

	auto operator=(const PluginManager&) -> PluginManager& = delete;

	auto operator=(PluginManager&&) -> PluginManager& = delete;

	/**
	 * @brief
	 *  An empty manager, looking for missing binaries in `plugins` beside the executable.
	 */
	PluginManager();

	/**
	 * @brief
	 *  Unload every plugin.
	 */
	~PluginManager();

	/**
	 * @brief
	 *  Give the entry points of a plugin linked into the game; a manifest naming it then loads it without a binary
	 *  (the only way on the Web).
	 * @param[in] iName Name of the plugin, as manifests name it.
	 * @param[in] iEntryPoints Its entry points.
	 */
	static void registerStaticPlugin(const std::string& iName, const OwlPluginEntryPoints& iEntryPoints);

	/**
	 * @brief
	 *  Forget every plugin given to `registerStaticPlugin`.
	 */
	static void clearStaticPlugins();

	/**
	 * @brief
	 *  Read what a plugin binary says of itself, without loading it.
	 * @param[in] iBinary The binary.
	 * @return Its information, or why it cannot be read.
	 */
	[[nodiscard]] static auto readInfo(const std::filesystem::path& iBinary) -> expected<PluginInfo, PluginError>;

	/**
	 * @brief
	 *  Add a folder where a binary a pack does not hold is looked for, as `<folder>/<pack id>/<file name>`.
	 * @param[in] iFolder The folder.
	 */
	void addSearchFolder(const std::filesystem::path& iFolder);

	/**
	 * @brief
	 *  The folders where missing binaries are looked for.
	 * @return The folders, in search order.
	 */
	[[nodiscard]] auto getSearchFolders() const -> const std::vector<std::filesystem::path>&;

	/**
	 * @brief
	 *  Load the plugins of the mounted packs that hold the `nativePlugins` permission, and unload those of the packs
	 *  no longer mounted or no longer allowed; a plugin loaded already stays loaded.
	 * @param[in] iExtensions The mounted packs.
	 * @return Number of plugins loaded afterwards.
	 */
	auto sync(const data::assets::pack::ExtensionRegistry& iExtensions) -> size_t;

	/**
	 * @brief
	 *  Load one plugin binary for a pack, whatever the permissions.
	 * @param[in] iPackId Id of the pack, the prefix of its component keys.
	 * @param[in] iName Name of the plugin.
	 * @param[in] iBinary The binary.
	 * @return Nothing on success, else why it did not load.
	 */
	auto load(const std::string& iPackId, const std::string& iName, const std::filesystem::path& iBinary)
			-> expected<void, PluginError>;

	/**
	 * @brief
	 *  Load a plugin from its entry points (a plugin linked into the game) for a pack, whatever the permissions.
	 * @param[in] iPackId Id of the pack.
	 * @param[in] iName Name of the plugin.
	 * @param[in] iEntryPoints Its entry points.
	 * @return Nothing on success, else why it did not load.
	 */
	auto load(const std::string& iPackId, const std::string& iName, const OwlPluginEntryPoints& iEntryPoints)
			-> expected<void, PluginError>;

	/**
	 * @brief
	 *  Unload the plugins of a pack.
	 * @param[in] iPackId Id of the pack.
	 * @return Number of plugins unloaded.
	 */
	auto unload(const std::string& iPackId) -> size_t;

	/**
	 * @brief
	 *  Unload every plugin.
	 */
	void unloadAll();

	/**
	 * @brief
	 *  Number of plugins loaded.
	 * @return The count.
	 */
	[[nodiscard]] auto getLoadedCount() const -> size_t;

	/**
	 * @brief
	 *  The plugins loaded, and those the last `sync` left out with their reason.
	 * @return The plugins, in load order, then the ones left out.
	 */
	[[nodiscard]] auto getPlugins() const -> std::vector<PluginStatus>;

	/**
	 * @brief
	 *  The plugins of one pack.
	 * @param[in] iPackId Id of the pack.
	 * @return Its plugins.
	 */
	[[nodiscard]] auto getPlugins(std::string_view iPackId) const -> std::vector<PluginStatus>;

private:
	/// The loaded plugins, their registrations and the search folders.
	struct Impl;
	/// The plugins and the search folders.
	uniq<Impl> mp_impl;
};

}// namespace owl::app::plugin
