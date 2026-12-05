/**
 * @file SampleCatalogDialog.h
 * @author Silmaen
 * @date 05/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#pragma once

#include "../SampleCatalog.h"
#include "AsyncProgressModal.h"

#include <core/Core.h>
#include <renderer/gpu/Texture.h>

#include <atomic>
#include <cstddef>
#include <filesystem>
#include <map>
#include <mutex>
#include <optional>
#include <string>

namespace owl::nest::panel {

/**
 * @brief
 *  The **Online Sample Games** dialogue: the catalog of the sample games of this Owl Nest's version, fetched from the
 *  delivery site, with their thumbnail, description and platforms; it downloads the sources of a sample as a new
 *  project, or its game built for any platform, with a progress bar, a cancel button and a checksum check.
 *
 * Downloads run on the task scheduler; the dialogue polls their shared state each frame.
 */
class SampleCatalogDialog final {
public:
	SampleCatalogDialog(const SampleCatalogDialog&) = delete;

	SampleCatalogDialog(SampleCatalogDialog&&) = delete;

	auto operator=(const SampleCatalogDialog&) -> SampleCatalogDialog& = delete;

	auto operator=(SampleCatalogDialog&&) -> SampleCatalogDialog& = delete;

	SampleCatalogDialog() = default;

	~SampleCatalogDialog() = default;

	/**
	 * @brief
	 *  Show the dialogue and fetch the catalog, unless it was fetched already from the same server.
	 * @param[in] iServer The delivery site, `https://host[:port]`.
	 * @param[in] iParentDirectory Folder proposed to hold the downloaded projects.
	 * @param[in] iCacheDirectory Folder of the downloaded thumbnails.
	 */
	void open(const std::string& iServer, const std::filesystem::path& iParentDirectory,
			  const std::filesystem::path& iCacheDirectory);

	/**
	 * @brief
	 *  Check whether the dialogue is shown.
	 * @return True while open.
	 */
	[[nodiscard]] auto isOpen() const -> bool { return m_open; }

	/**
	 * @brief
	 *  Check whether a download is running.
	 * @return True while the catalog, a thumbnail or a file is fetched.
	 */
	[[nodiscard]] auto isBusy() const -> bool;

	/**
	 * @brief
	 *  Draw the dialogue.
	 * @return The project folder to open, when the sources of a sample were unpacked this frame.
	 */
	auto onImGuiRender() -> std::optional<std::filesystem::path>;

private:
	/**
	 * @brief
	 *  What a background download hands back to the dialogue.
	 */
	struct Job {
		/// Progress, cancel request, message and error.
		AsyncProgressState state;
		/// Set by the worker when it is done.
		std::atomic<bool> done{false};
		/// Guards the result fields.
		std::mutex mutex;
		/// The catalog fetched, for the catalog job.
		std::optional<expected<SampleCatalog, SampleCatalogError>> catalog;
		/// The folder or file written, for a file job.
		std::filesystem::path written;
		/// The written folder is a project to open.
		bool isProject = false;
	};

	/**
	 * @brief
	 *  Start fetching the catalog.
	 */
	void startCatalog();

	/**
	 * @brief
	 *  Start fetching the thumbnails of the catalog into the cache.
	 */
	void startThumbnails();

	/**
	 * @brief
	 *  Start downloading the sources of the selected sample.
	 */
	void startSourceDownload();

	/**
	 * @brief
	 *  Start downloading the game of the selected sample built for a platform, into a folder the user picks.
	 * @param[in] iTarget The target name.
	 */
	void startBuildDownload(const std::string& iTarget);

	/**
	 * @brief
	 *  Collect the result of a finished job.
	 * @return The project folder to open, when the job unpacked the sources of a sample.
	 */
	auto pollJob() -> std::optional<std::filesystem::path>;

	/**
	 * @brief
	 *  Draw the cards of the samples.
	 * @param[in] iHeight Height of the column.
	 */
	void renderCards(float iHeight);

	/**
	 * @brief
	 *  Draw the selected sample: preview, description, sources and built games.
	 * @param[in] iWidth Width of the details column.
	 */
	void renderDetails(float iWidth);

	/**
	 * @brief
	 *  Draw the sources section of the selected sample.
	 */
	void renderSources();

	/**
	 * @brief
	 *  Draw the built games section of the selected sample.
	 */
	void renderBuilds();

	/**
	 * @brief
	 *  Draw the progress bar and the cancel button of the running job, or the last message.
	 */
	void renderStatus();

	/**
	 * @brief
	 *  File of the thumbnail of a sample in the cache.
	 * @param[in] iIndex Index of the sample.
	 * @return The file, empty when the sample has no thumbnail.
	 */
	[[nodiscard]] auto getThumbnailFile(size_t iIndex) const -> std::filesystem::path;

	/**
	 * @brief
	 *  Texture of the thumbnail of a sample, loaded once downloaded.
	 * @param[in] iIndex Index of the sample.
	 * @return The texture, null while missing.
	 */
	auto getThumbnail(size_t iIndex) -> shared<renderer::gpu::Texture2D>;

	/// The delivery site.
	std::string m_server;
	/// The folder of the downloaded thumbnails.
	std::filesystem::path m_cacheDirectory;
	/// The catalog shown, none until fetched.
	std::optional<SampleCatalog> m_catalog;
	/// The error of the last catalog fetch.
	std::optional<SampleCatalogError> m_catalogError;
	/// The running job (catalog or file), null when none.
	shared<Job> m_job;
	/// The thumbnails job, null when none.
	shared<Job> m_thumbnailJob;
	/// Thumbnail textures by sample index (null when not loaded yet).
	std::map<size_t, shared<renderer::gpu::Texture2D>> m_thumbnails;
	/// Name of the project the sources are unpacked as.
	std::string m_projectName;
	/// Folder holding the unpacked project.
	std::string m_parentDirectory;
	/// The last message (a success or an error).
	std::string m_message;
	/// The last message is an error.
	bool m_messageIsError = false;
	/// Index of the selected sample.
	size_t m_selected = 0;
	/// True while the dialogue is shown.
	bool m_open = false;
	/// True until the ImGui popup is opened.
	bool m_openRequested = false;
};

}// namespace owl::nest::panel
