/**
 * @file GameSessionLobby.cpp
 * @author Silmaen
 * @date 15/11/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "owlpch.h"

#include "GameProtocol.h"
#include "network/GameSession.h"
#include "scene/Entity.h"
#include "scene/Scene.h"
#include "scene/component/LuaScript.h"
#include "scene/component/Replicated.h"
#include "script/ScriptInstance.h"

#include <magic_enum/magic_enum.hpp>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <format>
#include <span>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

namespace owl::network {

namespace {

using protocol::Message;
using scene::component::Replicated;

// Frame duration change that the lobby shows, in milliseconds.
constexpr float g_FrameMsStep = 0.5f;

// Whether a lobby update changes what the lobby shows of a player.
auto sameEntry(const PlayerInfo& iLeft, const PlayerInfo& iRight) -> bool {
	return iLeft.name == iRight.name && iLeft.ready == iRight.ready && iLeft.inputType == iRight.inputType &&
		   iLeft.profile.cpuThreads == iRight.profile.cpuThreads &&
		   std::abs(iLeft.profile.frameMs - iRight.profile.frameMs) < g_FrameMsStep &&
		   iLeft.connected == iRight.connected;
}

// Calls a remote procedure of a script when the script declared it remote (`net.remote`).
void callIfRemote(const scene::component::LuaScript& iScript, const std::string& iName,
				  const std::span<const script::CallValue> iArgs) {
	if (!iScript.instance || !iScript.instance->isValid() || !iScript.instance->hasFunction(iName))
		return;
	if (!iScript.instance->isRemoteFunction(iName)) {
		OWL_CORE_WARN("GameSession: Call of {}, not declared remote by its script (net.remote).", iName)
		return;
	}
	std::ignore = iScript.instance->callFunction(iName, iArgs);
}

// Calls a script function when the script defines it.
void callIfDefined(const scene::component::LuaScript& iScript, const std::string& iName,
				   const std::span<const script::CallValue> iArgs) {
	if (iScript.instance && iScript.instance->isValid() && iScript.instance->hasFunction(iName))
		std::ignore = iScript.instance->callFunction(iName, iArgs);
}

}// namespace

auto GameSession::findPlayer(const PlayerId iPlayer) const -> const PlayerInfo* {
	const auto found = std::ranges::find(m_players, iPlayer, &PlayerInfo::id);
	return found == m_players.end() ? nullptr : &*found;
}

void GameSession::setReady(const bool iReady) {
	m_local.ready = iReady;
	if (m_role == NetRole::Host)
		broadcastRoster();
	else if (m_role == NetRole::Client && m_state != MatchState::Idle)
		m_helloTimer = protocol::g_HelloPeriod;
}

auto GameSession::isEveryoneReady() const -> bool {
	return !m_players.empty() && std::ranges::all_of(m_players, &PlayerInfo::ready);
}

auto GameSession::startMatch(const std::string& iScene, const uint64_t iSeed) -> expected<void, StartError> {
	if (m_role != NetRole::Host) {
		OWL_CORE_WARN("GameSession: Only the host starts a match.")
		return unexpected{StartError::NotHost};
	}
	if (m_state != MatchState::Lobby) {
		OWL_CORE_WARN("GameSession: The match has started already.")
		return unexpected{StartError::NotInLobby};
	}
	if (iScene.empty()) {
		OWL_CORE_WARN("GameSession: No scene to start the match in.")
		return unexpected{StartError::NoScene};
	}
	if (!isEveryoneReady()) {
		OWL_CORE_WARN("GameSession: A player is not ready.")
		return unexpected{StartError::NotReady};
	}
	for (const auto& player: m_players) {
		if (!player.profile.meets(m_rules.minimum)) {
			OWL_CORE_WARN("GameSession: The machine of {} ({} threads, {:.1f} ms a frame) is below the minimum.",
						  player.name, player.profile.cpuThreads, player.profile.frameMs)
			return unexpected{StartError::BelowMinimum};
		}
	}
	m_matchScene = iScene;
	m_matchSeed = iSeed;
	protocol::writeKind(m_writer, Message::Start);
	m_writer.writeString(iScene);
	m_writer.writeU64(iSeed);
	m_writer.writeU8(static_cast<uint8_t>(m_rules.model));
	m_writer.writeU32(m_rules.inputDelay);
	m_writer.writeU32(m_rules.hashInterval);
	mp_server->broadcast(protocol::g_ControlChannel, Delivery::Reliable, m_writer.getBytes());
	m_loadPending = true;
	OWL_CORE_INFO("GameSession: Match starts in {} with {} players.", iScene, m_players.size())
	return {};
}

void GameSession::kick(const PlayerId iPlayer) {
	if (m_role == NetRole::Host && iPlayer != g_HostPlayer)
		m_pendingKicks.push_back(iPlayer);
}

void GameSession::refuse(const PlayerId iPlayer, const RefuseReason iReason) {
	OWL_CORE_INFO("GameSession: Player {} refused ({}).", iPlayer, protocol::describeRefusal(iReason))
	protocol::writeKind(m_writer, Message::Refused);
	m_writer.writeU8(static_cast<uint8_t>(iReason));
	std::ignore = mp_server->send(iPlayer, protocol::g_ControlChannel, Delivery::Reliable, m_writer.getBytes());
	m_pendingKicks.push_back(iPlayer);
}

void GameSession::sendHello() {
	m_helloTimer = 0.f;
	if (mp_client == nullptr)
		return;
	protocol::writeKind(m_writer, Message::Hello);
	protocol::writePlayer(m_writer, m_local);
	std::ignore = mp_client->send(protocol::g_ControlChannel, Delivery::Reliable, m_writer.getBytes());
}

void GameSession::readHello(const PlayerId iFrom, ByteReader& ioReader) {
	// A client of the lobby only: a match fixes the players, a refused client is not one.
	auto player = protocol::readPlayer(ioReader);
	if (!player.has_value() || m_state != MatchState::Lobby || findPlayer(iFrom) == nullptr)
		return;
	if (!m_rules.crossplay && player->inputType != m_local.inputType) {
		refuse(iFrom, RefuseReason::InputType);
		return;
	}
	auto& known = upsertPlayer(iFrom);
	player->id = iFrom;
	player->name = protocol::capPlayerName(std::move(player->name));
	player->connected = known.connected;
	if (!sameEntry(known, *player)) {
		known = std::move(*player);
		m_rosterDirty = true;
	}
}

auto GameSession::upsertPlayer(const PlayerId iPlayer) -> PlayerInfo& {
	if (const auto found = std::ranges::find(m_players, iPlayer, &PlayerInfo::id); found != m_players.end())
		return *found;
	PlayerInfo added;
	added.id = iPlayer;
	added.name = std::format("Player {}", iPlayer);
	m_players.push_back(std::move(added));
	std::ranges::sort(m_players, {}, &PlayerInfo::id);
	return *std::ranges::find(m_players, iPlayer, &PlayerInfo::id);
}

void GameSession::broadcastRoster() {
	if (mp_server == nullptr)
		return;
	if (auto found = std::ranges::find(m_players, g_HostPlayer, &PlayerInfo::id); found != m_players.end())
		*found = m_local;
	protocol::writeKind(m_writer, Message::Roster);
	m_writer.writeU8(static_cast<uint8_t>(m_state));
	m_writer.writeU16(static_cast<uint16_t>(m_players.size()));
	for (const auto& player: m_players) protocol::writePlayer(m_writer, player);
	mp_server->broadcast(protocol::g_ControlChannel, Delivery::Reliable, m_writer.getBytes());
	queueHook("on_lobby_changed");
}

void GameSession::readRoster(ByteReader& ioReader) {
	const auto state = ioReader.readU8();
	const auto count = ioReader.readU16();
	if (!state || !count)
		return;
	std::vector<PlayerInfo> players;
	for (uint16_t index = 0; index < *count; ++index) {
		auto player = protocol::readPlayer(ioReader);
		if (!player.has_value())
			return;
		players.push_back(std::move(*player));
	}
	for (const auto& player: players) {
		if (findPlayer(player.id) == nullptr && player.id != m_localPlayer && !m_players.empty())
			queueHook("on_player_join", {int64_t{player.id}});
	}
	for (const auto& player: m_players) {
		if (std::ranges::find(players, player.id, &PlayerInfo::id) == players.end())
			queueHook("on_player_leave", {int64_t{player.id}});
	}
	m_players = std::move(players);
	if (m_state == MatchState::Idle)
		m_state = magic_enum::enum_cast<MatchState>(*state).value_or(MatchState::Lobby);
	queueHook("on_lobby_changed");
}

void GameSession::queueHook(const std::string& iName, std::vector<script::CallValue> iArgs) {
	m_calls.push_back({.sender = m_localPlayer, .entity = std::nullopt, .function = iName, .args = std::move(iArgs)});
}

void GameSession::dispatchCalls(scene::Scene& ioScene) {
	if (m_calls.empty())
		return;
	// A call may queue others: they run at the next frame.
	const auto calls = std::exchange(m_calls, {});
	for (const auto& call: calls) {
		m_rpcSender = call.sender;
		if (!call.entity.has_value()) {
			callIfDefined(ioScene.getSceneScript(), call.function, call.args);
			callIfDefined(ioScene.getHudScript(), call.function, call.args);
			for (const auto view = ioScene.view<scene::component::LuaScript>(); const auto handle: view) {
				if (const scene::Entity entity{handle, &ioScene}; !ioScene.isPendingDestructionInTree(entity))
					callIfDefined(view.get<scene::component::LuaScript>(handle), call.function, call.args);
			}
		} else if (*call.entity == 0) {
			callIfRemote(ioScene.getSceneScript(), call.function, call.args);
		} else if (const auto entity = ioScene.findEntityByUUID(core::UUID{*call.entity});
				   entity && entity.hasComponent<scene::component::LuaScript>()) {
			callIfRemote(entity.getComponent<scene::component::LuaScript>(), call.function, call.args);
		}
	}
	m_rpcSender.reset();
}

auto GameSession::sendRpc(const RpcTarget iTarget, const PlayerId iTo, const uint64_t iEntity,
						  const std::string& iFunction, const std::span<const script::CallValue> iArgs,
						  const Delivery iDelivery) -> bool {
	if (iArgs.size() > protocol::g_MaxRpcArgs) {
		OWL_CORE_WARN("GameSession: Call of {} with {} arguments, {} at most.", iFunction, iArgs.size(),
					  protocol::g_MaxRpcArgs)
		return false;
	}
	const auto queueLocal = [&]() -> void {
		m_calls.push_back({.sender = m_localPlayer,
						   .entity = iEntity,
						   .function = iFunction,
						   .args = {iArgs.begin(), iArgs.end()}});
	};
	const auto encode = [&]() -> std::span<const uint8_t> {
		protocol::writeKind(m_writer, Message::Rpc);
		m_writer.writeU8(static_cast<uint8_t>(iTarget));
		m_writer.writeU32(iTo);
		m_writer.writeU32(m_localPlayer);
		m_writer.writeU64(iEntity);
		m_writer.writeString(iFunction);
		m_writer.writeU8(static_cast<uint8_t>(iDelivery));
		m_writer.writeU8(static_cast<uint8_t>(iArgs.size()));
		for (const auto& arg: iArgs) protocol::writeValue(m_writer, arg);
		return m_writer.getBytes();
	};
	++m_stats.rpcSent;
	const bool toSelf = iTarget == RpcTarget::Client && iTo == m_localPlayer;
	if (m_role == NetRole::Offline || toSelf || (m_role == NetRole::Host && iTarget == RpcTarget::Server)) {
		queueLocal();
		return true;
	}
	if (iTarget == RpcTarget::All)
		queueLocal();
	const auto bytes = encode();
	if (m_role == NetRole::Host) {
		if (iTarget == RpcTarget::All)
			mp_server->broadcast(protocol::g_RpcChannel, iDelivery, bytes);
		else if (!mp_server->send(iTo, protocol::g_RpcChannel, iDelivery, bytes).has_value()) {
			OWL_CORE_WARN("GameSession: No player {} to call {} on.", iTo, iFunction)
			return false;
		}
		return true;
	}
	return mp_client->send(protocol::g_RpcChannel, iDelivery, bytes).has_value();
}

void GameSession::routeRpc(const PlayerId iFrom, ByteReader& ioReader) {
	const auto target = ioReader.readU8();
	const auto to = ioReader.readU32();
	const auto sender = ioReader.readU32();
	const auto entity = ioReader.readU64();
	auto function = ioReader.readString();
	const auto delivery = ioReader.readU8();
	const auto argc = ioReader.readU8();
	if (!target || !to || !sender || !entity || !function || !delivery || !argc || *argc > protocol::g_MaxRpcArgs ||
		*target > static_cast<uint8_t>(RpcTarget::All))
		return;
	std::vector<script::CallValue> args;
	args.reserve(*argc);
	for (uint8_t index = 0; index < *argc; ++index) {
		auto value = protocol::readValue(ioReader);
		if (!value.has_value())
			return;
		args.push_back(std::move(*value));
	}
	++m_stats.rpcReceived;
	const auto rpcTarget = static_cast<RpcTarget>(*target);
	// The host trusts the link a call came on, not the sender it claims.
	const PlayerId caller = m_role == NetRole::Host ? iFrom : *sender;
	const auto mode = *delivery == 0 ? Delivery::Reliable : Delivery::Unreliable;
	if (m_role == NetRole::Host && (rpcTarget == RpcTarget::All || (rpcTarget == RpcTarget::Client && *to != 0))) {
		protocol::writeKind(m_writer, Message::Rpc);
		m_writer.writeU8(*target);
		m_writer.writeU32(*to);
		m_writer.writeU32(caller);
		m_writer.writeU64(*entity);
		m_writer.writeString(*function);
		m_writer.writeU8(*delivery);
		m_writer.writeU8(*argc);
		for (const auto& arg: args) protocol::writeValue(m_writer, arg);
		if (rpcTarget == RpcTarget::Client) {
			std::ignore = mp_server->send(*to, protocol::g_RpcChannel, mode, m_writer.getBytes());
			return;
		}
		for (const auto client: mp_server->getClients()) {
			if (client != caller)
				std::ignore = mp_server->send(client, protocol::g_RpcChannel, mode, m_writer.getBytes());
		}
	}
	m_calls.push_back({.sender = caller, .entity = entity, .function = std::move(*function), .args = std::move(args)});
}

void GameSession::beginMatch(scene::Scene& ioScene) {
	m_loadPending = false;
	if (!m_matchScene.has_value())
		return;
	m_matchStarting = true;
	ioScene.teleportRequest.pending = true;
	ioScene.teleportRequest.levelName = *m_matchScene;
	ioScene.teleportRequest.targetName.clear();
	ioScene.teleportRequest.initialVelocity = {0.f, 0.f};
	ioScene.teleportRequest.rotationDelta = 0.f;
}

void GameSession::clearMatch() {
	m_currentTick.reset();
	m_playableEnd = 0;
	m_hostHashes.clear();
	m_clientHashes.clear();
	m_subspaceLinks.clear();
	m_playerSubspace.clear();
	m_moves.clear();
	m_localRequest.reset();
	m_currentSubspace = 0;
	m_subspaceMoved = false;
	m_hostLimits.clear();
	m_announced.clear();
	m_interest.clear();
	m_hits.clear();
	m_views.clear();
	m_sceneEntities.clear();
	m_snapshotTimer = 0.f;
	m_tracks.clear();
	m_serverTime = 0.0;
	m_sinceSnapshot = 0.0;
	m_heldBodies.clear();
}

void GameSession::onRuntimeStart(scene::Scene& ioScene) {
	clearMatch();
	ioScene.getSimulationClock().setTickLimit(std::nullopt);
	for (const auto view = ioScene.view<Replicated>(); const auto handle: view)
		m_sceneEntities.insert(protocol::uuidOf(scene::Entity{handle, &ioScene}));
	if (m_matchStarting) {
		m_matchStarting = false;
		m_state = MatchState::Playing;
		m_stats.desyncTick.reset();
		m_stats.stalledFrames = 0;
		if (m_matchSeed != 0)
			ioScene.setRandomSeed(m_matchSeed);
		if (m_role == NetRole::Host)
			broadcastRoster();
		queueHook("on_match_start");
		OWL_CORE_INFO("GameSession: Match started ({}).", magic_enum::enum_name(m_rules.model))
	}
	if (m_state == MatchState::Playing && m_rules.model == NetModel::Lockstep) {
		std::vector<PlayerId> players;
		players.reserve(m_players.size() + 1);
		for (const auto& player: m_players) players.push_back(player.id);
		if (players.empty())
			players.push_back(m_localPlayer);
		m_lockstep.reset(players, m_rules.inputDelay);
	}
}

}// namespace owl::network
