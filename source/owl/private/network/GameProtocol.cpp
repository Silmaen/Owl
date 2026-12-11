/**
 * @file GameProtocol.cpp
 * @author Silmaen
 * @date 15/11/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "owlpch.h"

#include "GameProtocol.h"
#include "scene/Entity.h"

#include <magic_enum/magic_enum.hpp>

#include <bit>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <type_traits>
#include <utility>
#include <variant>

namespace owl::network::protocol {

namespace {

enum struct ValueKind : uint8_t { Nil, Boolean, Integer, Number, String };

}// namespace

void writeF64(ByteWriter& ioWriter, const double iValue) { ioWriter.writeU64(std::bit_cast<uint64_t>(iValue)); }

auto readF64(ByteReader& ioReader) -> std::optional<double> {
	const auto bits = ioReader.readU64();
	if (!bits.has_value())
		return std::nullopt;
	return std::bit_cast<double>(*bits);
}

void writeValue(ByteWriter& ioWriter, const script::CallValue& iValue) {
	std::visit(
			[&ioWriter]<typename T>(const T& iHeld) -> void {
				if constexpr (std::is_same_v<T, std::monostate>) {
					ioWriter.writeU8(static_cast<uint8_t>(ValueKind::Nil));
				} else if constexpr (std::is_same_v<T, bool>) {
					ioWriter.writeU8(static_cast<uint8_t>(ValueKind::Boolean));
					ioWriter.writeU8(iHeld ? 1 : 0);
				} else if constexpr (std::is_same_v<T, int64_t>) {
					ioWriter.writeU8(static_cast<uint8_t>(ValueKind::Integer));
					ioWriter.writeU64(std::bit_cast<uint64_t>(iHeld));
				} else if constexpr (std::is_same_v<T, double>) {
					ioWriter.writeU8(static_cast<uint8_t>(ValueKind::Number));
					writeF64(ioWriter, iHeld);
				} else {
					ioWriter.writeU8(static_cast<uint8_t>(ValueKind::String));
					ioWriter.writeString(iHeld);
				}
			},
			iValue);
}

auto readValue(ByteReader& ioReader) -> std::optional<script::CallValue> {
	const auto kind = ioReader.readU8();
	if (!kind.has_value())
		return std::nullopt;
	switch (static_cast<ValueKind>(*kind)) {
		case ValueKind::Nil:
			return script::CallValue{};
		case ValueKind::Boolean:
			if (const auto value = ioReader.readU8(); value.has_value())
				return script::CallValue{*value != 0};
			return std::nullopt;
		case ValueKind::Integer:
			if (const auto value = ioReader.readU64(); value.has_value())
				return script::CallValue{std::bit_cast<int64_t>(*value)};
			return std::nullopt;
		case ValueKind::Number:
			if (const auto value = readF64(ioReader); value.has_value())
				return script::CallValue{*value};
			return std::nullopt;
		case ValueKind::String:
			if (auto value = ioReader.readString(); value.has_value())
				return script::CallValue{std::move(*value)};
			return std::nullopt;
	}
	return std::nullopt;
}

void writeKind(ByteWriter& ioWriter, const Message iKind) {
	ioWriter.clear();
	ioWriter.writeU8(static_cast<uint8_t>(iKind));
}

void writePlayer(ByteWriter& ioWriter, const PlayerInfo& iPlayer) {
	ioWriter.writeU32(iPlayer.id);
	ioWriter.writeString(iPlayer.name);
	ioWriter.writeU8(iPlayer.ready ? 1 : 0);
	ioWriter.writeU8(static_cast<uint8_t>(iPlayer.inputType));
	ioWriter.writeU32(iPlayer.profile.cpuThreads);
	ioWriter.writeF32(iPlayer.profile.frameMs);
	ioWriter.writeU8(iPlayer.connected ? 1 : 0);
}

auto readPlayer(ByteReader& ioReader) -> std::optional<PlayerInfo> {
	const auto id = ioReader.readU32();
	auto name = ioReader.readString();
	const auto ready = ioReader.readU8();
	const auto input = ioReader.readU8();
	const auto threads = ioReader.readU32();
	const auto frameMs = ioReader.readF32();
	const auto connected = ioReader.readU8();
	if (!id || !name || !ready || !input || !threads || !frameMs || !connected)
		return std::nullopt;
	const auto inputType = magic_enum::enum_cast<InputType>(*input);
	return PlayerInfo{.id = *id,
					  .name = std::move(*name),
					  .ready = *ready != 0,
					  .inputType = inputType.value_or(InputType::KeyboardMouse),
					  .profile = {.cpuThreads = *threads, .frameMs = *frameMs},
					  .connected = *connected != 0};
}

auto capPlayerName(std::string iName) -> std::string {
	if (iName.size() <= g_MaxNameBytes)
		return iName;
	size_t size = g_MaxNameBytes;
	while (size > 0 && (static_cast<uint8_t>(iName[size]) & 0xC0U) == 0x80U) --size;
	iName.resize(size);
	return iName;
}

void writeVec3(ByteWriter& ioWriter, const math::vec3& iValue) {
	ioWriter.writeF32(iValue.x());
	ioWriter.writeF32(iValue.y());
	ioWriter.writeF32(iValue.z());
}

auto readVec3(ByteReader& ioReader) -> std::optional<math::vec3> {
	const auto x = ioReader.readF32();
	const auto y = ioReader.readF32();
	const auto z = ioReader.readF32();
	if (!x || !y || !z)
		return std::nullopt;
	return math::vec3{*x, *y, *z};
}

auto describeRefusal(const RefuseReason iReason) -> std::string {
	switch (iReason) {
		case RefuseReason::MatchFull:
			return "match_full";
		case RefuseReason::InputType:
			return "input_type";
		case RefuseReason::MatchStarted:
			return "match_started";
	}
	return "refused";
}

auto uuidOf(const scene::Entity& iEntity) -> uint64_t { return static_cast<uint64_t>(iEntity.getUUID()); }

}// namespace owl::network::protocol
