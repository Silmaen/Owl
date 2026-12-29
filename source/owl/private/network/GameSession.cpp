/**
 * @file GameSession.cpp
 * @author Silmaen
 * @date 15/11/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "owlpch.h"

#include "GameProtocol.h"
#include "network/GameSession.h"
#include "scene/RegistryAccess.h"
#include "scene/Scene.h"
#include "scene/component/Replicated.h"

#include <magic_enum/magic_enum.hpp>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <span>
#include <string>
#include <thread>
#include <tuple>
#include <utility>

namespace owl::network {

namespace {

using protocol::Message;

// Weight of the last frame in the mean frame duration.
constexpr float g_FrameWeight = 0.05f;

// Seconds between two lobbies the host sends for lobby updates of its clients (a join or a leave is sent at once).
constexpr float g_RosterPeriod = 0.25f;

auto describeLeave(const LeaveReason iReason) -> std::string {
	switch (iReason) {
		case LeaveReason::Left:
			return "left";
		case LeaveReason::TimedOut:
			return "timed_out";
		case LeaveReason::Kicked:
			return "kicked";
		case LeaveReason::Rejected:
			return "rejected";
		case LeaveReason::Unreachable:
			return "unreachable";
	}
	return "left";
}

}// namespace

GameSession::GameSession(std::string iGameId, const uint32_t iGameVersion, const MatchRules& iRules)
	: m_gameId{std::move(iGameId)}, m_gameVersion{iGameVersion}, m_rules{iRules.clamped()} {
	m_local.name = "Player";
	m_local.profile.cpuThreads = std::thread::hardware_concurrency();
}

GameSession::~GameSession() { leave(); }

void GameSession::setLinkConditions(const LinkConditions& iConditions) {
	m_conditions = iConditions;
	if (mp_conditioned != nullptr)
		mp_conditioned->setConditions(iConditions);
}

void GameSession::setLocalName(const std::string& iName) {
	m_local.name = iName;
	if (m_role == NetRole::Host)
		broadcastRoster();
	else if (m_role == NetRole::Client && m_state != MatchState::Idle)
		m_helloTimer = protocol::g_HelloPeriod;
}

void GameSession::setLocalInputType(const InputType iType) {
	m_local.inputType = iType;
	if (m_role == NetRole::Host)
		broadcastRoster();
	else if (m_role == NetRole::Client && m_state != MatchState::Idle)
		m_helloTimer = protocol::g_HelloPeriod;
}

void GameSession::setTransportFactory(std::function<expected<uniq<Transport>, NetworkError>()> iFactory) {
	m_transportFactory = std::move(iFactory);
	if (m_transportFactory)
		m_transportType = Transport::Type::Custom;
	else if (m_transportType == Transport::Type::Custom)
#ifdef OWL_PLATFORM_WEB
		m_transportType = Transport::Type::WebSocket;
#else
		m_transportType = Transport::Type::Mixed;
#endif
}

auto GameSession::makeTransport() -> expected<uniq<Transport>, NetworkError> {
	auto inner = m_transportType == Transport::Type::Custom && m_transportFactory ? m_transportFactory()
																				  : Transport::create(m_transportType);
	if (!inner.has_value()) {
		OWL_CORE_WARN("GameSession: Transport {} unavailable.", magic_enum::enum_name(m_transportType))
		return unexpected{inner.error()};
	}
	auto conditioned = mkUniq<ConditionedTransport>(std::move(*inner), m_conditions);
	mp_conditioned = conditioned.get();
	return uniq<Transport>{std::move(conditioned)};
}

auto GameSession::makeConfig() const -> SessionConfig {
	return {.gameId = m_gameId,
			.gameVersion = m_gameVersion,
			.maxClients = std::max(1U, m_rules.maxPlayers - 1),
			.handshakeTimeout = 5.f,
			.reconnectGrace = 10.f,
			.reconnectInterval = 1.f};
}

auto GameSession::host(const uint16_t iPort) -> expected<void, NetworkError> {
	leave();
	auto transport = makeTransport();
	if (!transport.has_value())
		return unexpected{transport.error()};
	mp_server = mkUniq<NetServer>(std::move(*transport), makeConfig());
	if (auto started = mp_server->start(iPort); !started.has_value()) {
		OWL_CORE_WARN("GameSession: Server did not start on port {}.", iPort)
		mp_server.reset();
		mp_conditioned = nullptr;
		return unexpected{started.error()};
	}
	m_role = NetRole::Host;
	m_state = MatchState::Lobby;
	m_localPlayer = g_HostPlayer;
	m_local.id = g_HostPlayer;
	m_local.connected = true;
	m_players = {m_local};
	OWL_CORE_INFO("GameSession: Hosting {} on port {}.", m_gameId, getPort())
	queueHook("on_lobby_changed");
	return {};
}

auto GameSession::join(const std::string& iHost, const uint16_t iPort) -> expected<void, NetworkError> {
	leave();
	auto transport = makeTransport();
	if (!transport.has_value())
		return unexpected{transport.error()};
	mp_client = mkUniq<NetClient>(std::move(*transport), makeConfig());
	if (auto connecting = mp_client->connect(iHost, iPort); !connecting.has_value()) {
		OWL_CORE_WARN("GameSession: Cannot join {}:{}.", iHost, iPort)
		mp_client.reset();
		mp_conditioned = nullptr;
		return unexpected{connecting.error()};
	}
	m_role = NetRole::Client;
	m_state = MatchState::Idle;
	OWL_CORE_INFO("GameSession: Joining {}:{}.", iHost, iPort)
	return {};
}

void GameSession::leave() {
	if (mp_server != nullptr)
		mp_server->stop();
	if (mp_client != nullptr)
		mp_client->disconnect();
	if (m_role != NetRole::Offline)
		OWL_CORE_INFO("GameSession: Session closed.")
	mp_server.reset();
	mp_client.reset();
	mp_conditioned = nullptr;
	m_role = NetRole::Offline;
	m_state = MatchState::Idle;
	m_localPlayer = g_HostPlayer;
	m_local.id = g_HostPlayer;
	m_local.ready = false;
	m_players.clear();
	m_matchScene.reset();
	m_loadPending = false;
	m_matchStarting = false;
	m_leavePending = false;
	m_refusal.reset();
	m_stats = {};
	clearMatch();
}

auto GameSession::getPort() const -> uint16_t { return mp_server != nullptr ? mp_server->getPort() : 0; }

void GameSession::sendToServerOrAll(const uint8_t iChannel, const Delivery iDelivery,
									const std::span<const uint8_t> iBytes) {
	if (mp_server != nullptr)
		mp_server->broadcast(iChannel, iDelivery, iBytes);
	else if (mp_client != nullptr)
		std::ignore = mp_client->send(iChannel, iDelivery, iBytes);
}

void GameSession::observeFrame(const float iFrameSeconds) {
	if (!std::isfinite(iFrameSeconds) || iFrameSeconds <= 0.f)
		return;
	const float frameMs = iFrameSeconds * 1000.f;
	m_meanFrameMs = m_meanFrameMs <= 0.f ? frameMs : m_meanFrameMs + (frameMs - m_meanFrameMs) * g_FrameWeight;
	m_local.profile.frameMs = m_meanFrameMs;
}

void GameSession::updateServer(scene::Scene& ioScene, const core::Timestep& iTimeStep) {
	mp_server->onUpdate(iTimeStep);
	bool rosterChanged = false;
	for (const auto& event: mp_server->getEvents()) {
		switch (event.kind) {
			case ServerEvent::Kind::ClientJoined:
				if (m_state == MatchState::Playing) {
					refuse(event.client, RefuseReason::MatchStarted);
				} else if (m_players.size() >= m_rules.maxPlayers) {
					refuse(event.client, RefuseReason::MatchFull);
				} else {
					upsertPlayer(event.client);
					queueHook("on_player_join", {int64_t{event.client}});
					rosterChanged = true;
				}
				break;
			case ServerEvent::Kind::ClientLost:
			case ServerEvent::Kind::ClientResumed:
				if (const auto found = std::ranges::find(m_players, event.client, &PlayerInfo::id);
					found != m_players.end()) {
					found->connected = event.kind == ServerEvent::Kind::ClientResumed;
					rosterChanged = true;
				}
				break;
			case ServerEvent::Kind::ClientLeft:
				if (std::erase_if(m_players, [&event](const PlayerInfo& iPlayer) -> bool {
						return iPlayer.id == event.client;
					}) > 0) {
					m_lockstep.removePlayer(event.client);
					for (auto& link: m_subspaceLinks | std::views::values) link.buffer.removePlayer(event.client);
					std::erase_if(m_moves,
								  [&event](const SubspaceMove& iMove) -> bool { return iMove.player == event.client; });
					m_interest.forget(event.client);
					m_views.erase(event.client);
					m_viewpoints.erase(event.client);
					queueHook("on_player_leave", {int64_t{event.client}});
					rosterChanged = true;
				}
				break;
			case ServerEvent::Kind::Message:
				onClientMessage(ioScene, event.client, event.channel, event.payload);
				break;
		}
	}
	for (const auto player: std::exchange(m_pendingKicks, {})) mp_server->kick(player);
	// The lobby updates of the clients are gathered: a client sending them in a loop does not flood the others.
	m_rosterTimer += iTimeStep.getSeconds();
	if (m_rosterDirty && m_rosterTimer >= g_RosterPeriod)
		rosterChanged = true;
	if (rosterChanged) {
		broadcastRoster();
		m_rosterDirty = false;
		m_rosterTimer = 0.f;
	}
}

void GameSession::onClientMessage(scene::Scene& ioScene, const PlayerId iFrom, const uint8_t iChannel,
								  const std::span<const uint8_t> iBytes) {
	ByteReader reader{iBytes};
	const auto kind = reader.readU8();
	if (!kind.has_value())
		return;
	switch (static_cast<Message>(*kind)) {
		case Message::Hello:
			if (iChannel == protocol::g_ControlChannel)
				readHello(iFrom, reader);
			return;
		case Message::Hash:
			if (iChannel == protocol::g_ControlChannel)
				readClientHash(iFrom, reader);
			return;
		case Message::SubspaceHash:
			if (iChannel == protocol::g_ControlChannel)
				readClientSubspaceHash(iFrom, reader);
			return;
		case Message::SubspaceInput:
			if (iChannel == protocol::g_LockstepChannel)
				readClientSubspaceInput(iFrom, reader);
			return;
		case Message::MoveRequest:
			if (iChannel == protocol::g_LockstepChannel)
				readMoveRequest(ioScene, iFrom, reader);
			return;
		case Message::Rpc:
			if (iChannel == protocol::g_RpcChannel)
				routeRpc(iFrom, reader);
			return;
		case Message::OwnerState:
			readOwnedStates(ioScene, iFrom, reader);
			return;
		case Message::Input:
			if (iChannel == protocol::g_LockstepChannel)
				readClientInput(iFrom, reader);
			return;
		case Message::Roster:
		case Message::Refused:
		case Message::Start:
		case Message::Owner:
		case Message::Spawn:
		case Message::Despawn:
		case Message::ComponentState:
		case Message::Desync:
		case Message::Move:
		case Message::SubspaceClock:
		case Message::Snapshot:
			OWL_CORE_WARN_ONCE("GameSession: Client {} sent a host message.", iFrom)
			return;
	}
}

void GameSession::updateClient(scene::Scene& ioScene, const core::Timestep& iTimeStep) {
	mp_client->onUpdate(iTimeStep);
	for (const auto& event: mp_client->getEvents()) {
		switch (event.kind) {
			case ClientEvent::Kind::Joined:
				m_localPlayer = mp_client->getClientId().value_or(g_HostPlayer);
				m_local.id = m_localPlayer;
				if (m_state == MatchState::Idle)
					m_state = MatchState::Lobby;
				OWL_CORE_INFO("GameSession: Joined as player {}.", m_localPlayer)
				sendHello();
				break;
			case ClientEvent::Kind::Resumed:
				sendHello();
				break;
			case ClientEvent::Kind::Lost:
				break;
			case ClientEvent::Kind::Left:
				OWL_CORE_INFO("GameSession: Left the session ({}).", describeLeave(event.reason))
				queueHook("on_disconnected", {m_refusal.has_value() ? protocol::describeRefusal(*m_refusal)
																	: describeLeave(event.reason)});
				m_leavePending = true;
				break;
			case ClientEvent::Kind::Message:
				onServerMessage(ioScene, event.channel, event.payload);
				break;
		}
	}
	if (m_leavePending) {
		// The hook queued above survives the session.
		auto calls = std::exchange(m_calls, {});
		leave();
		m_calls = std::move(calls);
		return;
	}
	m_helloTimer += m_frameSeconds;
	if (m_state == MatchState::Lobby && m_helloTimer >= protocol::g_HelloPeriod)
		sendHello();
}

void GameSession::onServerMessage(scene::Scene& ioScene, [[maybe_unused]] const uint8_t iChannel,
								  const std::span<const uint8_t> iBytes) {
	ByteReader reader{iBytes};
	const auto kind = reader.readU8();
	if (!kind.has_value())
		return;
	switch (static_cast<Message>(*kind)) {
		case Message::Roster:
			readRoster(reader);
			return;
		case Message::Refused:
			if (const auto reason = reader.readU8(); reason.has_value())
				m_refusal = magic_enum::enum_cast<RefuseReason>(*reason);
			return;
		case Message::Start:
			if (auto scenePath = reader.readString(); scenePath.has_value()) {
				const auto seed = reader.readU64();
				const auto model = reader.readU8();
				const auto delay = reader.readU32();
				const auto interval = reader.readU32();
				if (!seed || !model || !delay || !interval)
					return;
				m_rules.model = magic_enum::enum_cast<NetModel>(*model).value_or(NetModel::Authoritative);
				m_rules.inputDelay = *delay;
				m_rules.hashInterval = *interval;
				m_rules = m_rules.clamped();
				m_matchScene = std::move(*scenePath);
				m_matchSeed = *seed;
				m_loadPending = true;
			}
			return;
		case Message::Owner:
			readOwner(ioScene, reader);
			return;
		case Message::Spawn:
			readSpawn(ioScene, reader);
			return;
		case Message::Despawn:
			readDespawn(ioScene, reader);
			return;
		case Message::ComponentState:
			readComponentState(ioScene, reader);
			return;
		case Message::Desync:
			if (const auto tick = reader.readU64(); tick.has_value())
				reportDesync(*tick);
			return;
		case Message::Rpc:
			routeRpc(g_HostPlayer, reader);
			return;
		case Message::Snapshot:
			readSnapshot(ioScene, reader);
			return;
		case Message::Input:
			{
				const auto tick = reader.readU64();
				if (const auto player = reader.readU32(); tick && player) {
					if (auto input = readPlayerInput(reader); input.has_value())
						m_lockstep.put(*tick, *player, *input);
				}
				return;
			}
		case Message::SubspaceInput:
		case Message::Move:
		case Message::SubspaceClock:
			readSubspaceMessage(ioScene, *kind, reader);
			return;
		case Message::Hello:
		case Message::Hash:
		case Message::SubspaceHash:
		case Message::MoveRequest:
		case Message::OwnerState:
			OWL_CORE_WARN_ONCE("GameSession: The host sent a client message.")
			return;
	}
}

void GameSession::onFrameBegin(scene::Scene& ioScene, const core::Timestep& iTimeStep) {
	OWL_PROFILE_FUNCTION()

	m_frameSeconds = iTimeStep.getSeconds();
	observeFrame(m_frameSeconds);
	if (m_role == NetRole::Host)
		updateServer(ioScene, iTimeStep);
	else if (m_role == NetRole::Client)
		updateClient(ioScene, iTimeStep);
	if (m_loadPending)
		beginMatch(ioScene);
	if (m_role == NetRole::Client && m_state == MatchState::Playing && m_rules.model == NetModel::Authoritative)
		applyTracks(ioScene);
	m_currentSubspace = 0;
	limitTicks(ioScene);
	dispatchCalls(ioScene);
}

void GameSession::onFrameEnd(scene::Scene& ioScene) {
	OWL_PROFILE_FUNCTION()

	m_currentSubspace = 0;
	if (m_role == NetRole::Host && m_state == MatchState::Playing && m_rules.model == NetModel::Lockstep)
		announceSubspaceClocks(ioScene);

	if (m_state == MatchState::Playing && m_rules.model == NetModel::Authoritative) {
		if (m_role == NetRole::Host) {
			recordHits(ioScene);
			sendSnapshots(ioScene);
		} else if (m_role == NetRole::Client) {
			sendOwnedStates(ioScene);
		}
	}
	updateStats(ioScene, m_frameSeconds);
}

void GameSession::updateStats(scene::Scene& ioScene, const float iSeconds) {
	m_stats.role = m_role;
	m_stats.state = m_state;
	m_stats.localPlayer = m_localPlayer;
	m_stats.players = static_cast<uint32_t>(m_players.size());
	m_stats.tick = ioScene.getSimulationClock().getTotalTickCount();
	m_stats.replicatedEntities =
			static_cast<uint32_t>(scene::RegistryAccess::get(ioScene).storage<scene::component::Replicated>().size());
	uint64_t sent = 0;
	uint64_t received = 0;
	uint64_t roundTrip = 0;
	float loss = 0.f;
	uint32_t peers = 0;
	const auto add = [&](const PeerStats& iStats) -> void {
		sent += iStats.bytesSent;
		received += iStats.bytesReceived;
		roundTrip += iStats.roundTripMs;
		loss += iStats.packetLoss;
		++peers;
	};
	if (mp_server != nullptr) {
		for (const auto client: mp_server->getClients()) {
			if (const auto stats = mp_server->getStats(client); stats.has_value())
				add(*stats);
		}
	} else if (mp_client != nullptr) {
		if (const auto stats = mp_client->getStats(); stats.has_value())
			add(*stats);
	}
	m_stats.roundTripMs = peers == 0 ? 0 : static_cast<uint32_t>(roundTrip / peers);
	m_stats.packetLoss = peers == 0 ? 0.f : loss / static_cast<float>(peers);
	m_rateTimer += iSeconds;
	if (m_rateTimer < 0.5f)
		return;
	m_stats.sentPerSecond = static_cast<float>(sent >= m_lastSent ? sent - m_lastSent : 0) / m_rateTimer;
	m_stats.receivedPerSecond =
			static_cast<float>(received >= m_lastReceived ? received - m_lastReceived : 0) / m_rateTimer;
	m_lastSent = sent;
	m_lastReceived = received;
	m_rateTimer = 0.f;
}

}// namespace owl::network
