/**
 * @file McpHeadless.h
 * @author Silmaen
 * @date 24/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#pragma once

#include "../session/HeadlessSession.h"
#include "McpServer.h"

#include <app/layer/Layer.h>

#include <cstdint>
#include <filesystem>
#include <string>

namespace owl::nest::mcp {

/**
 * @brief
 *  What `OwlNest --mcp` serves: a project, the scene it opens first and the port.
 */
struct McpHeadlessOptions {
	/// Folder of the project.
	std::filesystem::path project;
	/// Scene opened first; empty for the `firstScene` of the project, a new scene when it has none.
	std::filesystem::path scene{};// NOLINT(readability-redundant-member-init) callers may omit it
	/// Port of the server on 127.0.0.1.
	uint16_t port{McpServerOptions::defaultPort};
	/// File the token is written to; empty: `getDefaultTokenFile()`.
	std::filesystem::path tokenFile{};// NOLINT(readability-redundant-member-init) callers may omit it
};

/**
 * @brief
 *  The scene a project opens first.
 * @param[in] iProject Folder of the project.
 * @return The `firstScene` of its `owl_project.yml` in the project folder, empty when it names none.
 */
[[nodiscard]] auto findStartScene(const std::filesystem::path& iProject) -> std::filesystem::path;

/**
 * @brief
 *  Owl Nest without a window: a headless session of a project served to an agent through MCP.
 */
class McpHeadlessLayer final : public app::layer::Layer {
public:
	McpHeadlessLayer(const McpHeadlessLayer&) = delete;

	McpHeadlessLayer(McpHeadlessLayer&&) = delete;

	auto operator=(const McpHeadlessLayer&) -> McpHeadlessLayer& = delete;

	auto operator=(McpHeadlessLayer&&) -> McpHeadlessLayer& = delete;

	/**
	 * @brief
	 *  Constructor.
	 * @param[in] iOptions The project, its first scene and the port.
	 */
	explicit McpHeadlessLayer(McpHeadlessOptions iOptions);

	/**
	 * @brief
	 *  Destructor.
	 */
	~McpHeadlessLayer() override;

	/**
	 * @brief
	 *  Open the first scene and start the server.
	 */
	void onAttach() override;

	/**
	 * @brief
	 *  Stop the server.
	 */
	void onDetach() override;

	/**
	 * @brief
	 *  Run the messages that came in.
	 * @param[in] iTimeStep Time of the frame.
	 */
	void onUpdate(const core::Timestep& iTimeStep) override;

	/**
	 * @brief
	 *  Why the session or the server could not start, empty while they run.
	 * @return The reason.
	 */
	[[nodiscard]] auto getError() const -> const std::string& { return m_error; }

	/**
	 * @brief
	 *  The session served.
	 * @return The session.
	 */
	[[nodiscard]] auto getSession() -> session::HeadlessSession& { return m_session; }

	/**
	 * @brief
	 *  The server.
	 * @return The server.
	 */
	[[nodiscard]] auto getServer() -> McpServer& { return m_server; }

private:
	/// The project, its first scene and the port.
	McpHeadlessOptions m_options;
	/// The session the commands edit.
	session::HeadlessSession m_session;
	/// The server over the session.
	McpServer m_server;
	/// Why it could not start.
	std::string m_error;
};

}// namespace owl::nest::mcp
