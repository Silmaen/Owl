/**
 * @file EventBus.h
 * @author Silmaen
 * @date 22/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#pragma once

#include "core/Core.h"

#include <cstddef>
#include <cstdint>
#include <deque>
#include <functional>
#include <string>
#include <string_view>
#include <vector>

namespace owl::script {

/**
 * @brief
 *  A plain value carried by a message between scripts: nil, a boolean, a number, a string or a table of them.
 *
 * Each script has its own Lua state: a message is copied out of the state of its sender into this tree, then into the
 * state of each receiver.
 */
struct OWL_API EventValue {// NOLINT(misc-no-recursion) a copy copies the nested tables, bounded by the payload depth
	/// Type of a value.
	enum struct Kind : uint8_t {
		Nil,///< No value.
		Boolean,///< `boolean`.
		Number,///< `number`.
		String,///< `text`.
		Table,///< `keys` and `values`, pair by pair.
	};
	/// Type of the value.
	Kind kind{Kind::Nil};
	/// The boolean, for `Kind::Boolean`.
	bool boolean{false};
	/// The number, for `Kind::Number`.
	double number{0.0};
	/// The string, for `Kind::String`.
	std::string text;
	/// Keys of a table (strings, numbers or booleans), in the order of `values`.
	std::vector<EventValue> keys;
	/// Values of a table, one per key.
	std::vector<EventValue> values;

	/**
	 * @brief
	 *  A boolean value.
	 * @param[in] iValue The boolean.
	 * @return The value.
	 */
	[[nodiscard]] static auto makeBoolean(bool iValue) -> EventValue;

	/**
	 * @brief
	 *  A number value.
	 * @param[in] iValue The number.
	 * @return The value.
	 */
	[[nodiscard]] static auto makeNumber(double iValue) -> EventValue;

	/**
	 * @brief
	 *  A string value.
	 * @param[in] iValue The string.
	 * @return The value.
	 */
	[[nodiscard]] static auto makeString(std::string iValue) -> EventValue;

	/**
	 * @brief
	 *  An empty table.
	 * @return The value.
	 */
	[[nodiscard]] static auto makeTable() -> EventValue;

	/**
	 * @brief
	 *  Set a field of a table, replacing the value of a key it already holds; the value becomes a table first.
	 * @param[in] iKey Name of the field.
	 * @param[in] iValue Value of the field.
	 */
	void set(const std::string& iKey, EventValue iValue);

	/**
	 * @brief
	 *  The field of a table with a string key.
	 * @param[in] iKey Name of the field.
	 * @return The value, nullptr when the value is not a table or has no such field.
	 */
	[[nodiscard]] auto find(std::string_view iKey) const -> const EventValue*;

	/**
	 * @brief
	 *  Number of values in the tree, this one included.
	 * @return The count.
	 */
	[[nodiscard]] auto count() const -> size_t;
};

/**
 * @brief
 *  Named messages between the scripts of a scene: the scene, HUD, entity and mod scripts register handlers with
 *  `events.on` and send with `events.emit`.
 *
 * Delivery order and re-entrancy:
 * - `emit` outside a handler delivers at once, to the handlers of the name in the order they were registered;
 * - `emit` from inside a handler queues the message: it is delivered once the handlers of the current message are
 *   done, in the order sent (breadth first), before the outer `emit` returns;
 * - one outer `emit` delivers at most `maxMessagesPerEmit` messages: the rest is dropped with a warning (two scripts
 *   answering each other forever);
 * - a handler removed while a message is being delivered is not called any more, even for that message; a handler
 *   added then waits for the next message.
 */
class OWL_API EventBus final {
public:
	/// A handler: its own token, the name of the message and its payload.
	using Handler = std::function<void(uint64_t iToken, const std::string& iName, const EventValue& iPayload)>;

	/// Most messages one outer `emit` delivers, the queued ones included.
	static constexpr size_t maxMessagesPerEmit = 256;
	/// Most values one payload holds, the nested ones included.
	static constexpr size_t maxPayloadValues = 4096;

	/**
	 * @brief
	 *  Register a handler for a name.
	 * @param[in] iName Name of the message.
	 * @param[in] iHandler Function called for each message of that name.
	 * @param[in] iOwner Owner of the handler, to remove them all with `offOwner` (the Lua state); may be null.
	 * @return The token of the handler, never 0.
	 */
	auto on(const std::string& iName, Handler iHandler, const void* iOwner = nullptr) -> uint64_t;

	/**
	 * @brief
	 *  Remove a handler.
	 * @param[in] iToken Token returned by `on`.
	 * @return False when no handler has that token.
	 */
	auto off(uint64_t iToken) -> bool;

	/**
	 * @brief
	 *  Remove every handler of an owner.
	 * @param[in] iOwner The owner given to `on`.
	 * @return Number of handlers removed.
	 */
	auto offOwner(const void* iOwner) -> size_t;

	/**
	 * @brief
	 *  Send a message to the handlers of its name (see the class for the order).
	 * @param[in] iName Name of the message.
	 * @param[in] iPayload The payload, given to each handler.
	 * @return False when the message is dropped: too many messages queued by this emit, or a payload too large.
	 */
	auto emit(const std::string& iName, EventValue iPayload) -> bool;

	/**
	 * @brief
	 *  Tokens of the handlers of an owner for a name, in registration order.
	 * @param[in] iOwner The owner given to `on`.
	 * @param[in] iName Name of the message.
	 * @return The tokens.
	 */
	[[nodiscard]] auto getTokens(const void* iOwner, std::string_view iName) const -> std::vector<uint64_t>;

	/**
	 * @brief
	 *  Name a handler listens to.
	 * @param[in] iToken Token returned by `on`.
	 * @return The name, empty when no handler has that token.
	 */
	[[nodiscard]] auto getName(uint64_t iToken) const -> std::string;

	/**
	 * @brief
	 *  Number of handlers of a name.
	 * @param[in] iName Name of the message.
	 * @return The count.
	 */
	[[nodiscard]] auto getHandlerCount(std::string_view iName) const -> size_t;

	/**
	 * @brief
	 *  Number of handlers of every name.
	 * @return The count.
	 */
	[[nodiscard]] auto getHandlerCount() const -> size_t { return m_handlers.size(); }

	/**
	 * @brief
	 *  Whether a message is being delivered: an `emit` now is queued.
	 * @return True inside a handler.
	 */
	[[nodiscard]] auto isDelivering() const -> bool { return m_delivering; }

	/**
	 * @brief
	 *  Remove every handler and every queued message.
	 */
	void clear();

private:
	/// A registered handler.
	struct Entry {
		/// Token returned by `on`.
		uint64_t token{0};
		/// Name it listens to.
		std::string name;
		/// The function.
		Handler handler;
		/// Owner given to `on`.
		const void* owner{nullptr};
	};
	/// A message waiting for delivery.
	struct Message {
		/// Name of the message.
		std::string name;
		/// Its payload.
		EventValue payload;
	};
	/// Handlers in registration order.
	std::vector<Entry> m_handlers;
	/// Messages sent from inside a handler.
	std::deque<Message> m_queue;
	/// Token of the next handler.
	uint64_t m_nextToken{1};
	/// A message is being delivered.
	bool m_delivering{false};
	/// Messages delivered or queued by the current outer emit.
	size_t m_sentThisEmit{0};
};

}// namespace owl::script
