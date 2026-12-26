/**
 * @file AssetCommands.cpp
 * @author Silmaen
 * @date 26/10/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "AssetCommands.h"

#include "AppContext.h"
#include "CommandRegistry.h"
#include "core/Log.h"

#include <app/Application.h>
#include <app/EngineContext.h>
#include <data/assets/AssetMeta.h>
#include <data/assets/AssetRegistry.h>
#include <data/assets/cook/CookCache.h>
#include <platform/AtomicFile.h>
#include <platform/FileUtils.h>
#include <renderer/MeshCache.h>
#include <renderer/Renderer.h>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <format>
#include <optional>
#include <ranges>
#include <sstream>
#include <string>
#include <system_error>
#include <tuple>
#include <utility>
#include <vector>

namespace owl::nest::commands {

namespace {

using data::assets::AssetMeta;
using data::assets::Importer;
using data::assets::TextureCompression;

auto fail(const CommandError iError, std::string iMessage) -> unexpected<CommandFailure> {
	return unexpected<CommandFailure>{CommandFailure{.error = iError, .message = std::move(iMessage)}};
}

auto getRegistry() -> data::assets::AssetRegistry& { return app::Application::get().getAssetRegistry(); }

// An asset path as the commands receive it: absolute, or relative to an asset directory (editable ones first).
auto resolvePath(const std::string& iPath) -> std::optional<std::filesystem::path> {
	const std::filesystem::path path{iPath};
	std::error_code error;
	if (path.is_absolute())
		return std::filesystem::exists(path, error) ? std::optional{path.lexically_normal()} : std::nullopt;
	auto roots = getRegistry().getEditableDirectories();
	for (const auto& [title, assetsPath]: app::Application::get().getAssetDirectories()) roots.push_back(assetsPath);
	for (const auto& root: roots)
		if (auto full = (root / path).lexically_normal(); std::filesystem::exists(full, error))
			return full;
	return std::nullopt;
}

// A folder to write in: an existing one, or a new one under the first editable asset folder (created by the command).
auto targetFolder(const std::string& iPath) -> std::optional<std::filesystem::path> {
	if (auto found = resolvePath(iPath); found)
		return std::filesystem::is_directory(*found) ? found : std::nullopt;
	const std::filesystem::path path{iPath};
	if (path.empty())
		return std::nullopt;
	if (path.is_absolute())
		return path.lexically_normal();
	auto roots = getRegistry().getEditableDirectories();
	for (const auto& [title, assetsPath]: app::Application::get().getAssetDirectories()) roots.push_back(assetsPath);
	if (roots.empty() || path.lexically_normal().begin()->string() == "..")
		return std::nullopt;
	return (roots.front() / path).lexically_normal();
}

auto isUnder(const std::filesystem::path& iFile, const std::filesystem::path& iFolder) -> bool {
	const auto relative = iFile.lexically_normal().lexically_relative(iFolder.lexically_normal());
	return !relative.empty() && *relative.begin() != "..";
}

// Registered assets of a file, or of every file inside a folder.
auto entriesOf(const std::filesystem::path& iPath) -> std::vector<data::assets::AssetRegistry::Entry> {
	std::vector<data::assets::AssetRegistry::Entry> entries;
	std::error_code error;
	const bool folder = std::filesystem::is_directory(iPath, error);
	for (auto& entry: getRegistry().getEntries()) {
		if (entry.root.empty())
			continue;
		const auto file = (entry.root / entry.path).lexically_normal();
		if (folder ? isUnder(file, iPath) : file == iPath.lexically_normal())
			entries.push_back(std::move(entry));
	}
	std::ranges::sort(entries, {}, &data::assets::AssetRegistry::Entry::path);
	return entries;
}

auto compressionOf(const std::string& iName) -> TextureCompression {
	if (iName == "Uastc")
		return TextureCompression::Uastc;
	if (iName == "Etc1s")
		return TextureCompression::Etc1s;
	return TextureCompression::None;
}

auto cacheOf(const std::filesystem::path& iRoot) -> std::filesystem::path {
	return iRoot / ".owl" / "cache" / "cooked";
}

auto setImportSettings(const shared<scene::Scene>& /*ioScene*/, const CommandArgs& iArgs)
		-> expected<PreparedCommand, CommandFailure> {
	const auto path = resolvePath(iArgs.getText("path"));
	if (!path)
		return fail(CommandError::InvalidArgument,
					std::format("asset.set_import: `{}` not found", iArgs.getText("path")));
	std::vector<AssetMeta> before;
	std::vector<AssetMeta> after;
	for (const auto& entry: entriesOf(*path)) {
		if (entry.meta.importer != Importer::Texture && entry.meta.importer != Importer::Mesh)
			continue;
		auto changed = entry.meta;
		if (entry.meta.importer == Importer::Texture) {
			changed.texture.nearest = iArgs.getBool("nearest", changed.texture.nearest);
			changed.texture.mips = iArgs.getBool("mips", changed.texture.mips);
			if (iArgs.has("compression"))
				changed.texture.compression = compressionOf(iArgs.getText("compression"));
		} else {
			if (const auto lods = iArgs.get<int64_t>("lods"); lods)
				changed.mesh.lods = static_cast<uint32_t>(std::clamp<int64_t>(*lods, 0, 4));
			if (const auto reduction = iArgs.get<double>("lod_reduction"); reduction)
				changed.mesh.lodReduction = std::clamp(static_cast<float>(*reduction), 0.05f, 0.95f);
			if (const auto screen = iArgs.get<double>("lod_screen_size"); screen)
				changed.mesh.lodScreenSize = std::clamp(static_cast<float>(*screen), 0.001f, 1.f);
		}
		if (changed == entry.meta)
			continue;
		before.push_back(entry.meta);
		after.push_back(changed);
	}
	if (after.empty())
		return fail(
				CommandError::NotApplicable,
				std::format("asset.set_import: no texture or mesh with a sidecar changes under `{}`", path->string()));
	const auto count = static_cast<int64_t>(after.size());
	return PreparedCommand{.command = mkUniq<SetImportSettingsCommand>(std::move(before), std::move(after)),
						   .applied = false,
						   .entity = core::UUID{0},
						   .data = {{"assets", count}}};
}

auto renameAsset(const CommandContext& /*iContext*/, const CommandArgs& iArgs)
		-> expected<CommandResult, CommandFailure> {
	const auto path = resolvePath(iArgs.getText("path"));
	const auto name = iArgs.getText("name");
	if (!path)
		return fail(CommandError::InvalidArgument, std::format("asset.rename: `{}` not found", iArgs.getText("path")));
	if (name.empty() || name.find_first_of("/\\") != std::string::npos)
		return fail(CommandError::InvalidArgument, std::format("asset.rename: `{}` is no file name", name));
	const auto target = path->parent_path() / name;
	if (std::error_code error; std::filesystem::exists(target, error))
		return fail(CommandError::NotApplicable, std::format("asset.rename: `{}` already exists", target.string()));
	if (!getRegistry().moveFile(*path, target))
		return fail(CommandError::NotApplicable, std::format("asset.rename: cannot rename `{}`", path->string()));
	return CommandResult{.entity = core::UUID{0},
						 .description = std::format("Rename {} to {}", path->filename().string(), name),
						 .data = {{"path", target.string()}}};
}

auto moveAsset(const CommandContext& /*iContext*/, const CommandArgs& iArgs)
		-> expected<CommandResult, CommandFailure> {
	const auto path = resolvePath(iArgs.getText("path"));
	const auto folder = resolvePath(iArgs.getText("folder"));
	if (!path || !folder)
		return fail(CommandError::InvalidArgument, "asset.move: the file or the folder is not found");
	const auto target = *folder / path->filename();
	if (target == *path || isUnder(*folder, *path))
		return fail(CommandError::NotApplicable, "asset.move: a folder cannot move into itself");
	if (std::error_code error; std::filesystem::exists(target, error))
		return fail(CommandError::NotApplicable, std::format("asset.move: `{}` already exists", target.string()));
	if (!getRegistry().moveFile(*path, target))
		return fail(CommandError::NotApplicable, std::format("asset.move: cannot move `{}`", path->string()));
	return CommandResult{.entity = core::UUID{0},
						 .description = std::format("Move {} to {}", path->filename().string(), folder->string()),
						 .data = {{"path", target.string()}}};
}

auto deleteAsset(const CommandContext& /*iContext*/, const CommandArgs& iArgs)
		-> expected<CommandResult, CommandFailure> {
	const auto path = resolvePath(iArgs.getText("path"));
	if (!path)
		return fail(CommandError::InvalidArgument, std::format("asset.delete: `{}` not found", iArgs.getText("path")));
	if (!getRegistry().deleteFile(*path))
		return fail(CommandError::NotApplicable, std::format("asset.delete: cannot delete `{}`", path->string()));
	return CommandResult{.entity = core::UUID{0},
						 .description = std::format("Delete {}", path->filename().string()),
						 .data = {}};
}

auto cookAssets(const CommandContext& /*iContext*/, const CommandArgs& iArgs)
		-> expected<CommandResult, CommandFailure> {
	const auto path = resolvePath(iArgs.getText("path"));
	if (!path)
		return fail(CommandError::InvalidArgument, std::format("asset.cook: `{}` not found", iArgs.getText("path")));
	const auto entries = entriesOf(*path);
	if (entries.empty())
		return fail(CommandError::NotApplicable,
					std::format("asset.cook: no asset with a sidecar in `{}`", path->string()));
	int64_t failed = 0;
	int64_t cooked = 0;
	int64_t hits = 0;
	for (const auto& entry: entries) {
		data::assets::cook::CookCache cache(cacheOf(entry.root));
		if (!cache.cook(entry.root / entry.path, entry.meta, entry.path))
			++failed;
		cooked += static_cast<int64_t>(cache.getStats().cooked);
		hits += static_cast<int64_t>(cache.getStats().hits);
	}
	if (failed > 0)
		return fail(CommandError::NotApplicable, std::format("asset.cook: {} asset(s) failed, see the log", failed));
	return CommandResult{.entity = core::UUID{0},
						 .description = std::format("Cook {} asset(s), {} from the cache", cooked + hits, hits),
						 .data = {{"cooked", cooked}, {"cached", hits}}};
}

auto clearCookCache(const CommandContext& /*iContext*/, const CommandArgs& /*iArgs*/)
		-> expected<CommandResult, CommandFailure> {
	const auto roots = getRegistry().getEditableDirectories();
	if (roots.empty())
		return fail(CommandError::NotApplicable, "asset.clear_cache: no project is open");
	for (const auto& root: roots) data::assets::cook::CookCache(cacheOf(root)).clear();
	return CommandResult{.entity = core::UUID{0}, .description = "Clear the cook cache", .data = {}};
}

auto upgradeReferences(const CommandContext& /*iContext*/, const CommandArgs& /*iArgs*/)
		-> expected<CommandResult, CommandFailure> {
	auto& registry = getRegistry();
	const auto roots = registry.getEditableDirectories();
	if (roots.empty())
		return fail(CommandError::NotApplicable, "asset.upgrade_references: no project is open");
	int64_t files = 0;
	int64_t failed = 0;
	for (const auto& entry: registry.getEntries()) {
		if (entry.meta.importer != Importer::Document || std::ranges::find(roots, entry.root) == roots.end())
			continue;
		const auto file = entry.root / entry.path;
		const auto text = platform::fileToString(file);
		const auto rewritten = registry.rewriteReferences(text);
		if (rewritten == text)
			continue;
		if (const auto written = platform::writeFileAtomic(file, rewritten); !written) {
			OWL_WARN("Upgrade: Cannot write '{}': {}.", file.string(), platform::describe(written.error()))
			++failed;
			continue;
		}
		++files;
	}
	if (failed > 0)
		return fail(CommandError::NotApplicable,
					std::format("asset.upgrade_references: {} file(s) could not be written, see the log", failed));
	return CommandResult{.entity = core::UUID{0},
						 .description = std::format("Reference assets by GUID in {} file(s)", files),
						 .data = {{"files", files}}};
}

}// namespace

SetImportSettingsCommand::SetImportSettingsCommand(std::vector<AssetMeta> iBefore, std::vector<AssetMeta> iAfter)
	: m_before{std::move(iBefore)}, m_after{std::move(iAfter)} {}

SetImportSettingsCommand::~SetImportSettingsCommand() = default;

void SetImportSettingsCommand::undo(scene::Scene& /*ioScene*/) { apply(m_before); }

void SetImportSettingsCommand::redo(scene::Scene& /*ioScene*/) { apply(m_after); }

auto SetImportSettingsCommand::description() const -> std::string {
	return std::format("Change the import settings of {} asset(s)", m_after.size());
}

void SetImportSettingsCommand::apply(const std::vector<AssetMeta>& iMetas) {
	if (!app::Application::instanced())
		return;
	auto& registry = getRegistry();
	auto& library = appRenderer().getTextureLibrary();
	for (const auto& meta: iMetas) {
		if (!registry.setMeta(meta))
			continue;
		const auto entry = registry.find(meta.guid);
		if (!entry)
			continue;
		if (meta.importer == Importer::Mesh) {
			app::Application::get().getEngineContext().getMeshCache().invalidate(entry->root / entry->path);
			continue;
		}
		const auto name = "nam:" + entry->path;
		const auto mode = meta.texture.nearest ? renderer::gpu::FilterMode::Nearest : renderer::gpu::FilterMode::Linear;
		library.forEach(
				[&name, mode](const std::string& iName, const shared<renderer::gpu::Texture2D>& iTexture) -> void {
					if (iTexture && iName == name)
						iTexture->setFilterMode(mode);
				});
	}
}

namespace {

// Copy a file or a folder (recursively), replacing what is there.
auto copyTree(const std::filesystem::path& iSource, const std::filesystem::path& iDestination) -> std::error_code {
	std::error_code error;
	std::filesystem::copy(iSource, iDestination,
						  std::filesystem::copy_options::recursive | std::filesystem::copy_options::overwrite_existing,
						  error);
	return error;
}

// Move a file or a folder to another place, across file systems too.
auto relocate(const std::filesystem::path& iFrom, const std::filesystem::path& iTo) -> std::error_code {
	std::error_code error;
	std::filesystem::rename(iFrom, iTo, error);
	if (!error)
		return error;
	error = copyTree(iFrom, iTo);
	if (!error)
		std::filesystem::remove_all(iFrom, error);
	return error;
}

}// namespace

ImportAssetsCommand::ImportAssetsCommand(const std::vector<std::filesystem::path>& iSources,
										 std::filesystem::path iFolder)
	: m_folder{std::move(iFolder)} {
	for (const auto& source: iSources)
		m_items.push_back({.source = source, .destination = m_folder / source.filename(), .displaced = {}});
	m_backup =
			std::filesystem::temp_directory_path() / std::format("owl-import-{}", static_cast<uint64_t>(core::UUID{}));
}

ImportAssetsCommand::~ImportAssetsCommand() {
	std::error_code error;
	std::filesystem::remove_all(m_backup, error);
}

auto ImportAssetsCommand::apply() -> std::string {
	std::error_code error;
	m_createdFolder.clear();
	for (auto missing = m_folder; !missing.empty() && !std::filesystem::exists(missing, error);
		 missing = missing.parent_path()) {
		m_createdFolder = missing;
		if (missing == missing.parent_path())
			break;
	}
	std::filesystem::create_directories(m_folder, error);
	for (size_t index = 0; index < m_items.size(); ++index) {
		auto& item = m_items[index];
		if (std::filesystem::exists(item.destination, error)) {
			item.displaced = m_backup / std::format("{}", index) / item.destination.filename();
			std::filesystem::create_directories(item.displaced.parent_path(), error);
			if (const auto moved = relocate(item.destination, item.displaced); moved) {
				item.displaced.clear();
				return std::format("cannot replace {}: {}", item.destination.string(), moved.message());
			}
		}
		if (const auto copied = copyTree(item.source, item.destination); copied)
			return std::format("cannot copy {}: {}", item.source.string(), copied.message());
		registerCopy(item.destination);
	}
	return {};
}

void ImportAssetsCommand::registerCopy(const std::filesystem::path& iPath) {
	// Without a file watcher (headless session) nothing else registers the copies.
	if (!app::Application::instanced())
		return;
	const auto registerFile = [this](const std::filesystem::path& iFile) -> void {
		if (iFile.extension() == data::assets::g_MetaExtension)
			return;
		std::error_code error;
		const auto sidecar = data::assets::metaPathOf(iFile);
		const bool hadSidecar = std::filesystem::exists(sidecar, error);
		const auto guid = getRegistry().registerFile(iFile);
		if (!guid)
			return;
		m_registered.push_back(iFile);
		// A file the registry knew (an overwritten folder) keeps its GUID: its sidecar is written again.
		if (const auto entry = getRegistry().find(*guid); entry && !std::filesystem::exists(sidecar, error))
			std::ignore = data::assets::writeMeta(sidecar, entry->meta);
		if (!hadSidecar && std::filesystem::exists(sidecar, error))
			m_createdSidecars.push_back(sidecar);
	};
	std::error_code error;
	if (!std::filesystem::is_directory(iPath, error)) {
		registerFile(iPath);
		return;
	}
	for (const auto& entry: std::filesystem::recursive_directory_iterator{iPath, error})
		if (entry.is_regular_file(error))
			registerFile(entry.path());
}

void ImportAssetsCommand::undo(scene::Scene& /*ioScene*/) { revert(); }

void ImportAssetsCommand::revert() {
	std::error_code error;
	for (const auto& file: m_registered) getRegistry().forgetFile(file);
	for (const auto& sidecar: m_createdSidecars) std::filesystem::remove(sidecar, error);
	m_registered.clear();
	m_createdSidecars.clear();
	for (auto& item: m_items | std::views::reverse) {
		std::filesystem::remove_all(item.destination, error);
		if (!item.displaced.empty() && std::filesystem::exists(item.displaced, error)) {
			std::ignore = relocate(item.displaced, item.destination);
			if (app::Application::instanced())
				std::ignore = getRegistry().registerFile(item.destination);
		}
	}
	// The folders the import created go with it, when nothing else was put in them.
	for (auto folder = m_folder; !m_createdFolder.empty(); folder = folder.parent_path()) {
		if (!std::filesystem::remove(folder, error) || folder == m_createdFolder || folder == folder.parent_path())
			break;
	}
}

void ImportAssetsCommand::redo(scene::Scene& /*ioScene*/) {
	if (const auto failure = apply(); !failure.empty())
		OWL_WARN("ImportAssetsCommand: {}.", failure)
}

auto ImportAssetsCommand::description() const -> std::string {
	if (m_items.size() == 1)
		return std::format("Import '{}'", m_items.front().source.filename().string());
	return std::format("Import {} assets", m_items.size());
}

auto ImportAssetsCommand::getDestinations() const -> std::vector<std::filesystem::path> {
	std::vector<std::filesystem::path> destinations;
	destinations.reserve(m_items.size());
	for (const auto& item: m_items) destinations.push_back(item.destination);
	return destinations;
}

namespace {

auto importAssets(const shared<scene::Scene>& /*ioScene*/, const CommandArgs& iArgs)
		-> expected<PreparedCommand, CommandFailure> {
	const auto folder = targetFolder(iArgs.getText("folder"));
	if (!folder)
		return fail(CommandError::InvalidArgument, "asset.copy_in: the destination is not a folder of the assets");
	std::vector<std::filesystem::path> sources;
	std::istringstream items{iArgs.getText("sources")};
	for (std::string item; std::getline(items, item, ';');) {
		const std::filesystem::path source{item};
		if (item.empty())
			continue;
		std::error_code error;
		if (!std::filesystem::exists(source, error))
			return fail(CommandError::InvalidArgument, std::format("asset.copy_in: `{}` not found", item));
		sources.push_back(source.lexically_normal());
	}
	if (sources.empty())
		return fail(CommandError::InvalidArgument, "asset.copy_in: `sources` lists no file");
	if (!iArgs.getBool("overwrite")) {
		for (const auto& source: sources) {
			std::error_code error;
			if (const auto target = *folder / source.filename(); std::filesystem::exists(target, error))
				return fail(CommandError::NotApplicable,
							std::format("asset.copy_in: `{}` already exists, set `overwrite` to replace it",
										target.string()));
		}
	}
	auto command = mkUniq<ImportAssetsCommand>(std::move(sources), *folder);
	if (const auto failure = command->apply(); !failure.empty()) {
		command->revert();
		return fail(CommandError::NotApplicable, std::format("asset.copy_in: {}", failure));
	}
	std::string written;
	for (const auto& path: command->getDestinations())
		written += std::format("{}{}", written.empty() ? "" : ";", path.generic_string());
	const auto count = static_cast<int64_t>(command->getDestinations().size());
	return PreparedCommand{.command = std::move(command),
						   .applied = true,
						   .data = {{"count", count}, {"paths", written}}};
}

}// namespace

void addAssetCommands(CommandRegistry& ioRegistry) {
	const ArgSpec pathSpec{.name = "path",
						   .type = ArgType::Text,
						   .required = true,
						   .description = "Asset file or folder, absolute or relative to an asset folder.",
						   .projectPath = true};
	ioRegistry.add(
			{.name = "asset.set_import",
			 .description =
					 "Change the import settings of a texture or a mesh, or of every one of a folder (undoable).",
			 .args = {pathSpec,
					  {.name = "nearest", .type = ArgType::Bool, .description = "Nearest-texel filtering (pixel art)."},
					  {.name = "compression",
					   .type = ArgType::Enum,
					   .description = "Storage in a pack: the source file, or Basis Universal KTX2.",
					   .choices = {"None", "Uastc", "Etc1s"}},
					  {.name = "mips",
					   .type = ArgType::Bool,
					   .description = "Mipmap chain built by the cook (compressed textures)."},
					  {.name = "lods",
					   .type = ArgType::Integer,
					   .description = "Levels of detail of a mesh besides the full one (0 to 4)."},
					  {.name = "lod_reduction",
					   .type = ArgType::Number,
					   .description = "Ratio of the triangles of a mesh level to the previous one."},
					  {.name = "lod_screen_size",
					   .type = ArgType::Number,
					   .description = "Screen height fraction under which the first mesh level is drawn."}},
			 .factory = setImportSettings,
			 .allowedInPlay = true});
	ioRegistry.add({.name = "asset.copy_in",
					.description =
							"Copy files or folders into an asset folder (undoable); an existing file of the same "
							"name is refused unless `overwrite` is true.",
					.args = {{.name = "sources",
							  .type = ArgType::Text,
							  .required = true,
							  .description = "Files and folders to copy, separated by `;`."},
							 {.name = "folder",
							  .type = ArgType::Text,
							  .required = true,
							  .description = "Destination folder.",
							  .projectPath = true},
							 {.name = "overwrite",
							  .type = ArgType::Bool,
							  .description = "Replace the files and folders of the same name.",
							  .defaultValue = false}},
					.factory = importAssets,
					.allowedInPlay = true});
	ioRegistry.add({.name = "asset.rename",
					.description = "Rename an asset file or folder with its sidecars: the references follow its GUID.",
					.args = {pathSpec,
							 {.name = "name",
							  .type = ArgType::Text,
							  .required = true,
							  .description = "New file name, in the same folder."}},
					.factory = {},
					.run = renameAsset,
					.allowedInPlay = true});
	ioRegistry.add({.name = "asset.move",
					.description = "Move an asset file or folder with its sidecars into another folder.",
					.args = {pathSpec,
							 {.name = "folder",
							  .type = ArgType::Text,
							  .required = true,
							  .description = "Destination folder.",
							  .projectPath = true}},
					.factory = {},
					.run = moveAsset,
					.allowedInPlay = true});
	ioRegistry.add({.name = "asset.delete",
					.description = "Delete an asset file or folder with its sidecars (not an undo entry).",
					.args = {pathSpec},
					.factory = {},
					.run = deleteAsset,
					.allowedInPlay = true});
	ioRegistry.add({.name = "asset.cook",
					.description = "Cook an asset, or every asset of a folder, into the project cook cache.",
					.args = {pathSpec},
					.factory = {},
					.run = cookAssets,
					.allowedInPlay = true});
	ioRegistry.add({.name = "asset.clear_cache",
					.description = "Delete every cooked asset of the project cook cache.",
					.args = {},
					.factory = {},
					.run = clearCookCache,
					.allowedInPlay = true});
	ioRegistry.add({.name = "asset.upgrade_references",
					.description = "Rewrite the asset references of every Owl document of the project by GUID.",
					.args = {},
					.factory = {},
					.run = upgradeReferences,
					.allowedInPlay = false});
}

}// namespace owl::nest::commands
