/**
 * @file GameSessionSubspace.cpp
 * @author Silmaen
 * @date 21/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "owlpch.h"

#include "GameProtocol.h"
#include "network/GameSession.h"
#include "scene/Scene.h"
#include "scene/WorldHash.h"
#include "scene/component/Subspace.h"

#include <algorithm>
#include <cstdint>
#include <limits>
#include <ranges>
#include <tuple>
#include <utility>

namespace owl::network {

namespace {

using protocol::Message;

// Ticks of world hashes the host keeps waiting for the clients' ones, in hash intervals.
constexpr uint64_t g_HashHistory = 8;

// Ticks a lockstep message may be ahead of the inputs the host knows, besides twice the input delay.
constexpr uint64_t g_TickWindow = 64;

// Ticks a clock may run ahead of its first tick to play: the bound of the ticks of a frame.
constexpr uint64_t g_RunAhead = 64;

}// namespace

auto GameSession::linkOf(const uint32_t iSubspace) -> SubspaceLink& {
	const auto [found, created] = m_subspaceLinks.try_emplace(iSubspace);
	if (created)
		found->second.buffer.reset({}, m_rules.inputDelay);
	return found->second;
}

auto GameSession::bufferOf(const uint32_t iSubspace) -> LockstepBuffer& {
	return iSubspace == 0 ? m_lockstep : linkOf(iSubspace).buffer;
}

auto GameSession::getPlayerSubspace(const PlayerId iPlayer) const -> uint32_t {
	const auto found = m_playerSubspace.find(iPlayer);
	return found != m_playerSubspace.end() ? found->second : 0;
}

auto GameSession::getSubspaceTick(const uint32_t iSubspace) const -> std::optional<uint64_t> {
	if (iSubspace == 0)
		return m_currentTick;
	const auto found = m_subspaceLinks.find(iSubspace);
	return found != m_subspaceLinks.end() ? found->second.currentTick : std::nullopt;
}

void GameSession::limitSubspace(scene::Scene& ioScene, const uint32_t iSubspace) {
	auto& clock = ioScene.getSubspaceClock(iSubspace);
	auto& buffer = bufferOf(iSubspace);
	const uint64_t total = clock.getTotalTickCount();
	uint64_t freeBound = std::numeric_limits<uint64_t>::max();
	if (m_role == NetRole::Client) {
		if (const auto announced = m_hostLimits.find(iSubspace); announced != m_hostLimits.end())
			freeBound = announced->second;
		else if (iSubspace != 0)
			freeBound = 0;
	}
	uint64_t end = buffer.getRunEnd(total, total + g_RunAhead, freeBound);
	for (const auto& move: m_moves)
		if (move.to == iSubspace && move.from != move.to && !move.left)
			end = std::min(end, move.toTick);
	if (iSubspace == 0)
		m_playableEnd = end;
	else
		linkOf(iSubspace).playableEnd = end;
	clock.setTickLimit(end);
}

void GameSession::onSubspaceTick(scene::Scene& ioScene, const uint32_t iSubspace, const uint64_t iTick,
								 const bool iFreshInput) {
	if (m_state != MatchState::Playing || m_rules.model != NetModel::Lockstep)
		return;
	auto& link = linkOf(iSubspace);
	link.currentTick = iTick;
	m_currentSubspace = iSubspace;
	processMoves(ioScene, iSubspace, iTick);
	if (iTick > 0 && iTick % m_rules.hashInterval == 0) {
		const uint64_t hash = scene::computeWorldHash(ioScene, iSubspace);
		if (m_role == NetRole::Host) {
			link.hostHashes[iTick] = hash;
			compareSubspaceHashes(iSubspace, iTick);
		} else if (m_role == NetRole::Client) {
			protocol::writeKind(m_writer, Message::SubspaceHash);
			m_writer.writeU32(iSubspace);
			m_writer.writeU64(iTick);
			m_writer.writeU64(hash);
			std::ignore = mp_client->send(protocol::g_ControlChannel, Delivery::Reliable, m_writer.getBytes());
		}
	}
	submitLocalInput(ioScene, iSubspace, iTick, iFreshInput);
	link.buffer.discardBefore(iTick);
}

void GameSession::submitLocalInput(scene::Scene& ioScene, const uint32_t iSubspace, const uint64_t iTick,
								   const bool iFreshInput) {
	const uint64_t target = iTick + m_rules.inputDelay;
	auto& buffer = bufferOf(iSubspace);
	if (!buffer.isActive(m_localPlayer, target) || buffer.get(target, m_localPlayer) != nullptr)
		return;
	if (m_localRequest && m_localRequest->first == iSubspace && target >= m_localRequest->second)
		return;
	PlayerInput input = ioScene.getActions().getStates();
	if (!iFreshInput) {
		for (auto& action: input) {
			action.pressed = false;
			action.released = false;
		}
	}
	protocol::writeKind(m_writer, Message::SubspaceInput);
	m_writer.writeU32(iSubspace);
	m_writer.writeU64(target);
	m_writer.writeU32(m_localPlayer);
	writePlayerInput(m_writer, input);
	sendToServerOrAll(protocol::g_LockstepChannel, Delivery::Reliable, m_writer.getBytes());
	buffer.put(target, m_localPlayer, input);
}

auto GameSession::isSubspaceTickExpected(const PlayerId iFrom, const uint32_t iSubspace, const uint64_t iTick) const
		-> bool {
	if (m_state != MatchState::Playing || m_rules.model != NetModel::Lockstep || findPlayer(iFrom) == nullptr)
		return false;
	const auto link = m_subspaceLinks.find(iSubspace);
	if (link == m_subspaceLinks.end())
		return false;
	const uint64_t history = g_HashHistory * m_rules.hashInterval;
	const uint64_t played = link->second.currentTick.value_or(0);
	const uint64_t oldest = played > history ? played - history : 0;
	return iTick >= oldest && iTick <= link->second.playableEnd + 2ULL * m_rules.inputDelay + g_TickWindow;
}

void GameSession::compareSubspaceHashes(const uint32_t iSubspace, const uint64_t iTick) {
	auto& link = linkOf(iSubspace);
	const auto host = link.hostHashes.find(iTick);
	const auto clients = link.clientHashes.find(iTick);
	if (host == link.hostHashes.end() || clients == link.clientHashes.end())
		return;
	for (const auto& [player, hash]: clients->second) {
		if (hash == host->second)
			continue;
		OWL_CORE_WARN("GameSession: Player {} diverged in subspace {} at tick {} ({:#x} against {:#x}).", player,
					  iSubspace, iTick, hash, host->second)
		if (!m_stats.desyncTick.has_value()) {
			protocol::writeKind(m_writer, Message::Desync);
			m_writer.writeU64(iTick);
			mp_server->broadcast(protocol::g_ControlChannel, Delivery::Reliable, m_writer.getBytes());
		}
		reportDesync(iTick);
		break;
	}
	const uint64_t keep =
			iTick > g_HashHistory * m_rules.hashInterval ? iTick - g_HashHistory * m_rules.hashInterval : 0;
	link.hostHashes.erase(link.hostHashes.begin(), link.hostHashes.lower_bound(keep));
	link.clientHashes.erase(link.clientHashes.begin(), link.clientHashes.lower_bound(keep));
}

void GameSession::readClientSubspaceHash(const PlayerId iFrom, ByteReader& ioReader) {
	const auto subspace = ioReader.readU32();
	const auto tick = ioReader.readU64();
	const auto hash = ioReader.readU64();
	if (!subspace || !tick || !hash || *subspace == 0 || *subspace > scene::component::Subspace::maxId ||
		*tick % m_rules.hashInterval != 0 || !isSubspaceTickExpected(iFrom, *subspace, *tick))
		return;
	linkOf(*subspace).clientHashes[*tick][iFrom] = *hash;
	compareSubspaceHashes(*subspace, *tick);
}

void GameSession::readClientSubspaceInput(const PlayerId iFrom, ByteReader& ioReader) {
	const auto subspace = ioReader.readU32();
	const auto tick = ioReader.readU64();
	const auto player = ioReader.readU32();
	if (!subspace || !tick || !player || *subspace == 0 || *subspace > scene::component::Subspace::maxId ||
		!isSubspaceTickExpected(iFrom, *subspace, *tick))
		return;
	auto& link = linkOf(*subspace);
	if (!link.buffer.isActive(iFrom, *tick))
		return;
	const auto input = readPlayerInput(ioReader);
	if (!input.has_value())
		return;
	protocol::writeKind(m_writer, Message::SubspaceInput);
	m_writer.writeU32(*subspace);
	m_writer.writeU64(*tick);
	m_writer.writeU32(iFrom);
	writePlayerInput(m_writer, *input);
	for (const auto client: mp_server->getClients()) {
		if (client != iFrom)
			std::ignore = mp_server->send(client, protocol::g_LockstepChannel, Delivery::Reliable, m_writer.getBytes());
	}
	link.buffer.put(*tick, iFrom, *input);
}

void GameSession::readMoveRequest(scene::Scene& ioScene, const PlayerId iFrom, ByteReader& ioReader) {
	const auto subspace = ioReader.readU32();
	const auto fromTick = ioReader.readU64();
	if (!subspace || !fromTick)
		return;
	decideMove(ioScene, iFrom, *subspace, *fromTick);
}

void GameSession::decideMove(scene::Scene& ioScene, const PlayerId iPlayer, const uint32_t iSubspace,
							 const uint64_t iFromTick) {
	if (m_state != MatchState::Playing || m_rules.model != NetModel::Lockstep || m_role != NetRole::Host ||
		iSubspace > scene::component::Subspace::maxId || (iPlayer != m_localPlayer && findPlayer(iPlayer) == nullptr))
		return;
	if (std::ranges::any_of(m_moves, [iPlayer](const SubspaceMove& iMove) -> bool { return iMove.player == iPlayer; }))
		return;
	const uint32_t from = getPlayerSubspace(iPlayer);
	const auto last = bufferOf(from).getLastTick(iPlayer);
	const uint64_t fromTick = std::max(iFromTick, last.has_value() ? *last + 1 : 0);
	const bool stay = iSubspace == from;
	const uint32_t to = iSubspace;
	const uint64_t toTick = stay ? fromTick : ioScene.getSubspaceClock(to).getTotalTickCount();
	protocol::writeKind(m_writer, Message::Move);
	m_writer.writeU32(iPlayer);
	m_writer.writeU32(from);
	m_writer.writeU32(to);
	m_writer.writeU64(fromTick);
	m_writer.writeU64(toTick);
	mp_server->broadcast(protocol::g_LockstepChannel, Delivery::Reliable, m_writer.getBytes());
	applyMove(ioScene, iPlayer, from, to, fromTick, toTick);
}

void GameSession::applyMove(scene::Scene& ioScene, const PlayerId iPlayer, const uint32_t iFrom, const uint32_t iTo,
							const uint64_t iFromTick, const uint64_t iToTick) {
	m_subspaceMoved = true;
	std::ignore = ioScene.getSubspaceClock(iFrom);
	std::ignore = ioScene.getSubspaceClock(iTo);
	// A merge moves the entities that follow no player: no input window moves with them.
	if (iPlayer != scene::component::Subspace::noPlayer) {
		bufferOf(iFrom).leaveAt(iPlayer, iFromTick);
		bufferOf(iTo).joinAt(iPlayer, iToTick, m_rules.inputDelay);
	}
	m_moves.push_back({.player = iPlayer,
					   .from = iFrom,
					   .to = iTo,
					   .fromTick = iFromTick,
					   .toTick = iToTick,
					   .left = false,
					   .departure = 0.0});
	if (iPlayer == m_localPlayer)
		m_localRequest.reset();
}

void GameSession::processMoves(scene::Scene& ioScene, const uint32_t iSubspace, const uint64_t iTick) {
	for (auto move = m_moves.begin(); move != m_moves.end();) {
		if (!move->left && move->from == iSubspace && move->fromTick == iTick) {
			std::ignore = ioScene.beginSubspaceTransit(iSubspace, move->player);
			move->left = true;
			move->departure = ioScene.getSubspaceTime(iSubspace);
		}
		if (move->left && move->to == iSubspace && move->toTick == iTick) {
			const double seconds = ioScene.getSubspaceTime(iSubspace) - move->departure;
			std::ignore = ioScene.endSubspaceTransit(move->player, iSubspace, seconds);
			if (move->player == scene::component::Subspace::noPlayer) {
				move = m_moves.erase(move);
				continue;
			}
			m_playerSubspace[move->player] = iSubspace;
			m_lastMove = SubspaceMoveInfo{.player = move->player,
										  .from = move->from,
										  .to = move->to,
										  .fromTick = move->fromTick,
										  .toTick = move->toTick};
			if (move->from != move->to)
				queueHook("on_subspace_change", {int64_t{move->player}, int64_t{move->from}, int64_t{move->to}});
			move = m_moves.erase(move);
			continue;
		}
		++move;
	}
}

auto GameSession::requestSubspace(scene::Scene& ioScene, const uint32_t iSubspace) -> bool {
	if (m_state != MatchState::Playing || m_rules.model != NetModel::Lockstep || m_role == NetRole::Offline ||
		iSubspace > scene::component::Subspace::maxId) {
		OWL_CORE_WARN("GameSession: No subspace change outside a lockstep match.")
		return false;
	}
	if (m_localRequest.has_value() || std::ranges::any_of(m_moves, [this](const SubspaceMove& iMove) -> bool {
			return iMove.player == m_localPlayer;
		}))
		return false;
	const uint32_t from = getPlayerSubspace(m_localPlayer);
	if (iSubspace == from)
		return false;
	const auto last = bufferOf(from).getLastTick(m_localPlayer);
	const uint64_t fromTick = (last.has_value() ? *last : ioScene.getSubspaceClock(from).getTotalTickCount()) + 1;
	if (m_role == NetRole::Host) {
		decideMove(ioScene, m_localPlayer, iSubspace, fromTick);
		return true;
	}
	m_localRequest = std::pair{from, fromTick};
	protocol::writeKind(m_writer, Message::MoveRequest);
	m_writer.writeU32(iSubspace);
	m_writer.writeU64(fromTick);
	std::ignore = mp_client->send(protocol::g_LockstepChannel, Delivery::Reliable, m_writer.getBytes());
	return true;
}

auto GameSession::setSubspaceRate(scene::Scene& ioScene, const uint32_t iSubspace, const double iRate) -> bool {
	if (m_role == NetRole::Client || iSubspace == 0 || iSubspace > scene::component::Subspace::maxId)
		return false;
	ioScene.setSubspaceRate(iSubspace, iRate);
	return true;
}

auto GameSession::mergeSubspace(scene::Scene& ioScene, const uint32_t iFrom, const uint32_t iInto) -> bool {
	if (m_role == NetRole::Client || iFrom == iInto || iFrom > scene::component::Subspace::maxId ||
		iInto > scene::component::Subspace::maxId)
		return false;
	if (m_role == NetRole::Offline || m_state != MatchState::Playing || m_rules.model != NetModel::Lockstep) {
		std::ignore = ioScene.mergeSubspace(iFrom, iInto);
		return true;
	}
	const bool occupied =
			std::ranges::any_of(m_players,
								[this, iFrom](const PlayerInfo& iPlayer) -> bool {
									return getPlayerSubspace(iPlayer.id) == iFrom;
								}) ||
			std::ranges::any_of(m_moves, [iFrom](const SubspaceMove& iMove) -> bool { return iMove.to == iFrom; });
	if (occupied) {
		OWL_CORE_WARN("GameSession: Subspace {} still has a player, it cannot merge.", iFrom)
		return false;
	}
	constexpr uint32_t everyone = scene::component::Subspace::noPlayer;
	if (std::ranges::any_of(m_moves, [](const SubspaceMove& iMove) -> bool { return iMove.player == everyone; }))
		return false;
	// Nobody plays in `from`: the clients never run it past the host, whose next tick is the first one without them.
	const uint64_t fromTick = ioScene.getSubspaceClock(iFrom).getTotalTickCount();
	const uint64_t toTick = ioScene.getSubspaceClock(iInto).getTotalTickCount();
	protocol::writeKind(m_writer, Message::Move);
	m_writer.writeU32(everyone);
	m_writer.writeU32(iFrom);
	m_writer.writeU32(iInto);
	m_writer.writeU64(fromTick);
	m_writer.writeU64(toTick);
	mp_server->broadcast(protocol::g_LockstepChannel, Delivery::Reliable, m_writer.getBytes());
	applyMove(ioScene, everyone, iFrom, iInto, fromTick, toTick);
	return true;
}

void GameSession::announceSubspaceClocks(scene::Scene& ioScene) {
	if (!m_subspaceMoved && !ioScene.usesSubspaces())
		return;
	auto ids = ioScene.getSubspaceIds();
	ids.insert(ids.begin(), 0);
	for (const auto subspace: ids) {
		const uint64_t tick = ioScene.getSubspaceClock(subspace).getTotalTickCount();
		const double rate = ioScene.getSubspaceRate(subspace);
		const std::pair<uint64_t, double> state{tick, rate};
		if (const auto known = m_announced.find(subspace); known != m_announced.end() && known->second == state)
			continue;
		m_announced[subspace] = state;
		protocol::writeKind(m_writer, Message::SubspaceClock);
		m_writer.writeU32(subspace);
		protocol::writeF64(m_writer, rate);
		m_writer.writeU64(tick);
		mp_server->broadcast(protocol::g_LockstepChannel, Delivery::Reliable, m_writer.getBytes());
	}
}

void GameSession::readSubspaceMessage(scene::Scene& ioScene, const uint8_t iKind, ByteReader& ioReader) {
	if (m_state != MatchState::Playing || m_rules.model != NetModel::Lockstep)
		return;
	switch (static_cast<Message>(iKind)) {
		case Message::SubspaceInput:
			{
				const auto subspace = ioReader.readU32();
				const auto tick = ioReader.readU64();
				const auto player = ioReader.readU32();
				if (!subspace || !tick || !player || *subspace == 0 || *subspace > scene::component::Subspace::maxId)
					return;
				if (auto input = readPlayerInput(ioReader); input.has_value())
					linkOf(*subspace).buffer.put(*tick, *player, *input);
				return;
			}
		case Message::Move:
			{
				const auto player = ioReader.readU32();
				const auto from = ioReader.readU32();
				const auto to = ioReader.readU32();
				const auto fromTick = ioReader.readU64();
				const auto toTick = ioReader.readU64();
				if (!player || !from || !to || !fromTick || !toTick || *from > scene::component::Subspace::maxId ||
					*to > scene::component::Subspace::maxId)
					return;
				applyMove(ioScene, *player, *from, *to, *fromTick, *toTick);
				return;
			}
		case Message::SubspaceClock:
			{
				const auto subspace = ioReader.readU32();
				const auto rate = protocol::readF64(ioReader);
				const auto tick = ioReader.readU64();
				if (!subspace || !rate || !tick || *subspace > scene::component::Subspace::maxId)
					return;
				if (*subspace != 0)
					ioScene.setSubspaceRate(*subspace, *rate);
				m_hostLimits[*subspace] = std::max(m_hostLimits[*subspace], *tick);
				return;
			}
		case Message::Hello:
		case Message::Roster:
		case Message::Refused:
		case Message::Start:
		case Message::Owner:
		case Message::Spawn:
		case Message::Despawn:
		case Message::ComponentState:
		case Message::Hash:
		case Message::Desync:
		case Message::SubspaceHash:
		case Message::Rpc:
		case Message::Snapshot:
		case Message::OwnerState:
		case Message::Input:
		case Message::MoveRequest:
			return;
	}
}

}// namespace owl::network
