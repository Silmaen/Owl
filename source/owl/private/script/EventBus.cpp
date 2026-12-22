/**
 * @file EventBus.cpp
 * @author Silmaen
 * @date 22/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "owlpch.h"

#include "script/EventBus.h"

#include "core/Log.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <ranges>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace owl::script {

auto EventValue::makeBoolean(const bool iValue) -> EventValue {
	EventValue value;
	value.kind = Kind::Boolean;
	value.boolean = iValue;
	return value;
}

auto EventValue::makeNumber(const double iValue) -> EventValue {
	EventValue value;
	value.kind = Kind::Number;
	value.number = iValue;
	return value;
}

auto EventValue::makeString(std::string iValue) -> EventValue {
	EventValue value;
	value.kind = Kind::String;
	value.text = std::move(iValue);
	return value;
}

auto EventValue::makeTable() -> EventValue {
	EventValue value;
	value.kind = Kind::Table;
	return value;
}

void EventValue::set(const std::string& iKey, EventValue iValue) {
	if (kind != Kind::Table)
		*this = makeTable();
	for (size_t index = 0; index < keys.size(); ++index) {
		if (keys[index].kind == Kind::String && keys[index].text == iKey) {
			values[index] = std::move(iValue);
			return;
		}
	}
	keys.push_back(makeString(iKey));
	values.push_back(std::move(iValue));
}

auto EventValue::find(const std::string_view iKey) const -> const EventValue* {
	if (kind != Kind::Table)
		return nullptr;
	for (size_t index = 0; index < keys.size(); ++index)
		if (keys[index].kind == Kind::String && keys[index].text == iKey)
			return &values[index];
	return nullptr;
}

// NOLINTNEXTLINE(misc-no-recursion) as deep as the tables of the payload, bounded by its depth
auto EventValue::count() const -> size_t {
	size_t total = 1;
	for (const auto& key: keys) total += key.count();
	for (const auto& value: values) total += value.count();
	return total;
}

auto EventBus::on(const std::string& iName, Handler iHandler, const void* iOwner) -> uint64_t {
	const uint64_t token = m_nextToken++;
	m_handlers.push_back({.token = token, .name = iName, .handler = std::move(iHandler), .owner = iOwner});
	return token;
}

auto EventBus::off(const uint64_t iToken) -> bool {
	return std::erase_if(m_handlers, [iToken](const Entry& iEntry) -> bool { return iEntry.token == iToken; }) > 0;
}

auto EventBus::offOwner(const void* iOwner) -> size_t {
	if (iOwner == nullptr)
		return 0;
	return std::erase_if(m_handlers, [iOwner](const Entry& iEntry) -> bool { return iEntry.owner == iOwner; });
}

auto EventBus::emit(const std::string& iName, EventValue iPayload) -> bool {
	if (iPayload.count() > maxPayloadValues) {
		OWL_CORE_WARN("Events: Message '{}' dropped, its payload holds more than {} values.", iName, maxPayloadValues)
		return false;
	}
	if (m_delivering) {
		if (m_sentThisEmit >= maxMessagesPerEmit) {
			OWL_CORE_WARN("Events: Message '{}' dropped, one emit already led to {} messages.", iName,
						  maxMessagesPerEmit)
			return false;
		}
		++m_sentThisEmit;
		m_queue.push_back({.name = iName, .payload = std::move(iPayload)});
		return true;
	}
	// Reset even when a handler throws: the next emit must not be queued forever.
	struct DeliveryScope {
		EventBus& bus;
		explicit DeliveryScope(EventBus& iBus) : bus{iBus} {}
		DeliveryScope(const DeliveryScope&) = delete;
		DeliveryScope(DeliveryScope&&) = delete;
		auto operator=(const DeliveryScope&) -> DeliveryScope& = delete;
		auto operator=(DeliveryScope&&) -> DeliveryScope& = delete;
		~DeliveryScope() {
			bus.m_delivering = false;
			bus.m_sentThisEmit = 0;
			bus.m_queue.clear();
		}
	};
	const DeliveryScope scope{*this};
	m_delivering = true;
	m_sentThisEmit = 1;
	m_queue.push_back({.name = iName, .payload = std::move(iPayload)});
	std::vector<uint64_t> tokens;
	while (!m_queue.empty()) {
		const Message message = std::move(m_queue.front());
		m_queue.pop_front();
		tokens.clear();
		for (const auto& entry: m_handlers)
			if (entry.name == message.name)
				tokens.push_back(entry.token);
		for (const auto token: tokens) {
			const auto found = std::ranges::find(m_handlers, token, &Entry::token);
			if (found == m_handlers.end())
				continue;
			// A copy: the handler may add or remove handlers, moving the entries.
			const Handler handler = found->handler;
			handler(token, message.name, message.payload);
		}
	}
	return true;
}

auto EventBus::getTokens(const void* iOwner, const std::string_view iName) const -> std::vector<uint64_t> {
	std::vector<uint64_t> tokens;
	for (const auto& entry: m_handlers)
		if (entry.owner == iOwner && entry.name == iName)
			tokens.push_back(entry.token);
	return tokens;
}

auto EventBus::getName(const uint64_t iToken) const -> std::string {
	const auto found = std::ranges::find(m_handlers, iToken, &Entry::token);
	return found == m_handlers.end() ? std::string{} : found->name;
}

auto EventBus::getHandlerCount(const std::string_view iName) const -> size_t {
	return static_cast<size_t>(
			std::ranges::count_if(m_handlers, [iName](const Entry& iEntry) -> bool { return iEntry.name == iName; }));
}

void EventBus::clear() {
	m_handlers.clear();
	m_queue.clear();
}

}// namespace owl::script
