/**
 * @file SessionRoundTrip.h
 * @author Silmaen
 * @date 01/01/2027
 * Copyright (c) 2027 All rights reserved.
 * All modification must get authorization from the author.
 */

#pragma once

#include "core/Timestep.h"

#include <network/NetClient.h>
#include <network/NetServer.h>

#include <gtest/gtest.h>

#include <array>
#include <chrono>
#include <cstdint>
#include <string>
#include <thread>
#include <utility>
#include <vector>

namespace owl::test {

/**
 * @brief
 *  Session configuration shared by the local round-trip tests of the transports.
 * @param[in] iGameId The game identifier both ends announce.
 * @return The configuration of a four-client session.
 */
inline auto roundTripConfig(const std::string& iGameId) -> network::SessionConfig {
	return {.gameId = iGameId,
			.gameVersion = 1,
			.maxClients = 4,
			.handshakeTimeout = 5.f,
			.reconnectGrace = 5.f,
			.reconnectInterval = 1.f};
}

/**
 * @brief
 *  Pump a connected server and client for up to five seconds: the client sends {1, 2, 3} once joined, the server
 *  answers {4} to it.
 * @param[in,out] ioServer The started server, already listening.
 * @param[in,out] ioClient The client, already connecting to that server.
 * @return The pair (the server got {1, 2, 3}, the client got {4}).
 */
inline auto runRoundTrip(network::NetServer& ioServer, network::NetClient& ioClient) -> std::pair<bool, bool> {
	core::Timestep timestep;
	bool serverGotMessage = false;
	bool clientGotMessage = false;
	const std::array<uint8_t, 3> ping{1, 2, 3};
	const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds{5};
	while (std::chrono::steady_clock::now() < deadline && !(serverGotMessage && clientGotMessage)) {
		timestep.update();
		ioClient.onUpdate(timestep);
		for (const auto& event: ioClient.getEvents()) {
			if (event.kind == network::ClientEvent::Kind::Joined) {
				EXPECT_TRUE(ioClient.send(0, network::Delivery::Reliable, ping));
			}
			if (event.kind == network::ClientEvent::Kind::Message)
				clientGotMessage = event.payload == std::vector<uint8_t>{4};
		}
		ioServer.onUpdate(timestep);
		for (const auto& event: ioServer.getEvents()) {
			if (event.kind != network::ServerEvent::Kind::Message)
				continue;
			serverGotMessage = event.payload == std::vector<uint8_t>{1, 2, 3};
			EXPECT_TRUE(ioServer.send(event.client, 1, network::Delivery::Reliable, std::array<uint8_t, 1>{4}));
		}
		std::this_thread::sleep_for(std::chrono::milliseconds{1});
	}
	return {serverGotMessage, clientGotMessage};
}

}// namespace owl::test
