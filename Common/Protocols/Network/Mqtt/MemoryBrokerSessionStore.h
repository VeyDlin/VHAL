#pragma once
// The RAM session store of the MQTT broker (BrokerSessionStore.h, MQTT 3.1.1 sections 3.1.2.4, 4.3.3, 4.4 and 4.6). It keeps up to Sessions sessions. Each one has
// its Client Identifier of up to MaxClientIdentifierLength bytes, up to SubscriptionsPerSession subscriptions with a Topic Filter of up to MaxFilterLength
// bytes and the QoS granted for each, up to InboundPerSession held QoS 2 identifiers, and up to MessagesPerSession messages that take MessageBytesPerSession
// bytes together for the copies of their topics and payloads. Nothing is allocated, and no exception is thrown. The broker holds it by value, so its size is
// part of the broker's type. Its keepsSession is true (BrokerSessionStore.h, rule 1).
//
// The template arguments are the whole of its RAM. The handle of a session is its index in the array of sessions, so a free session is the first one that
// is not in use, and Create never gives a handle that is in use (rule 4). The message bound and the byte bound are per session: a message takes its topic and
// its payload from the session's byte storage, and the storage of the session's messages is packed in the order of the messages, so a removal moves the
// later bytes down (rule 12).
//
// The subscriptions are kept in the order they were added, and RemoveSubscription moves the later ones down one place, so the order is kept (rule 6).
// The held inbound identifiers are unordered, and a free one is 0. The messages are kept in the order they were added, and RemoveMessage moves the later
// ones down, so the order of the others is kept (rule 12).
//
// The defaults of the message bounds are 8 messages and 512 bytes per session, so the four-argument form still names a store that keeps messages. The
// message bounds come after MaxClientIdentifierLength, so a store written with the first version's arguments keeps its meaning. A message costs
// 24 bytes of its own on a 64-bit host, and the bytes of its topic and payload come from the session's bytes.
//
// The store lives in the broker object. It survives the connections of the broker, and it does not survive a reboot (rule 9).
//
// The size of the store, in bytes, on a 64-bit host with GCC 15 (sizeof, with the Client Identifier bound of 23 bytes):
//   MemoryBrokerSessionStore<1U, 1U, 8U, 1U>                         792, with the defaults of 8 messages and 512 bytes
//   MemoryBrokerSessionStore<2U, 4U, 32U, 2U>                        1920, two sessions of 960 bytes
//   MemoryBrokerSessionStore<4U, 8U, 32U, 2U>                        4608, four sessions of 1152 bytes
//   MemoryBrokerSessionStore<2U, 4U, 32U, 2U, 23U, 2U, 64U>          736, two messages of 64 bytes
// One session is the in-use flag, the identifier (23 bytes) with its length, SubscriptionsPerSession subscriptions of a MaxFilterLength filter with
// its length and its QoS, the subscription count, InboundPerSession identifiers of 2 bytes, MessagesPerSession messages of two lengths, an identifier,
// a state, a QoS and a RETAIN flag, the message count, and MessageBytesPerSession bytes with their count, each part padded to its alignment. The broker
// adds 16 bytes to each slot for its attachment, and 28 bytes to Statistics (seven counts: the four of the sessions and the three of the messages), when the
// store keeps sessions.
#include <Protocols/Network/Mqtt/BrokerSessionStore.h>
#include <Protocols/Network/Mqtt/Packet.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Result/Result.h>
#include <Utilities/Result/ResultStatus.h>
#include <algorithm>
#include <array>
#include <cstddef>
#include <optional>
#include <span>
#include <string_view>


namespace Mqtt {


// The last-seen time of a session (BrokerSessionStore.h, rule 18). It is a field only when KeepsLastSeen is true, so a store without it has the size it
// had before the time was kept. Without it the store keeps no time, and keepsLastSeen is false.
template <bool Enabled>
struct MemoryLastSeen {
};


template <>
struct MemoryLastSeen<true> {
	uint32 lastSeenMs = 0U;
};


template <std::size_t Sessions, std::size_t SubscriptionsPerSession, std::size_t MaxFilterLength, std::size_t InboundPerSession,
	std::size_t MaxClientIdentifierLength = 23U, std::size_t MessagesPerSession = 8U, std::size_t MessageBytesPerSession = 512U, bool KeepsLastSeen = false>
class MemoryBrokerSessionStore {
public:
	// The sessions are kept across a close with Clean Session 0 (BrokerSessionStore.h, rule 1).
	static constexpr bool keepsSession = true;

	// The last-seen time is kept only when KeepsLastSeen is given (rule 18), which is what SessionExpiry() needs. Without it, the store has no
	// time to give, and the broker refuses SessionExpiry().
	static constexpr bool keepsLastSeen = KeepsLastSeen;


private:
	// One subscription of a session: its filter in fixed storage, the number of bytes in use, and the QoS granted for it.
	struct Subscription {
		std::array<char, MaxFilterLength> filter{};
		std::size_t filterLength = 0U;
		QualityOfService granted = QualityOfService::AtMostOnce;
	};


	// One message of a session: the lengths of its topic and payload, which are stored in the session's bytes, its identifier, its state, its QoS and its
	// RETAIN flag. Its bytes are at the offset that the messages before it take, so the message has no offset of its own.
	struct Message {
		std::size_t topicLength = 0U;
		std::size_t payloadLength = 0U;
		uint16 packetIdentifier = 0U;
		BrokerMessageState state = BrokerMessageState::queued;
		QualityOfService quality = QualityOfService::AtLeastOnce;
		bool retain = false;
	};


	// One session. A session that is not active is free, and its other fields are then not used. The subscriptions in use are the first ones, the inbound
	// identifiers are held in the array, where 0 is free, and the messages in use are the first ones, with their bytes packed at the start of the bytes.
	struct Session {
		bool active = false;
		std::array<char, MaxClientIdentifierLength> identifier{};
		std::size_t identifierLength = 0U;
		std::array<Subscription, SubscriptionsPerSession> subscriptions{};
		std::size_t subscriptionCount = 0U;
		std::array<uint16, InboundPerSession> inbound{};
		std::array<Message, MessagesPerSession> messages{};
		std::size_t messageCount = 0U;
		std::array<uint8, MessageBytesPerSession> messageBytes{};
		std::size_t messageByteCount = 0U;
		[[no_unique_address]] MemoryLastSeen<KeepsLastSeen> lastSeen{};
	};


	std::array<Session, Sessions> sessions{};


public:
	// The handle of the session of the Client Identifier, or nothing when no session holds it.
	std::optional<std::size_t> Find(std::string_view clientIdentifier) const {
		for (std::size_t index = 0U; index < Sessions; index++) {
			if (sessions[index].active && IdentifierOf(sessions[index]) == clientIdentifier) {
				return index;
			}
		}

		return std::nullopt;
	}


	// Makes an empty session for the Client Identifier, in the first session that is not in use (rule 4). The results are the ones of the rules.
	Result<std::size_t> Create(std::string_view clientIdentifier) {
		if (clientIdentifier.size() > MaxClientIdentifierLength) {
			return ResultStatus::outOfRange;
		}

		if (clientIdentifier.empty() || Find(clientIdentifier).has_value()) {
			return ResultStatus::invalidParameter;
		}

		std::size_t index = FindFreeSession();
		if (index == Sessions) {
			return ResultStatus::filled;
		}

		Session& session = sessions[index];
		session.active = true;
		std::copy(clientIdentifier.begin(), clientIdentifier.end(), session.identifier.begin());
		session.identifierLength = clientIdentifier.size();
		session.subscriptionCount = 0U;
		session.inbound.fill(0U);
		session.messageCount = 0U;
		session.messageByteCount = 0U;
		return index;
	}


	// Frees the session and everything it holds (rule 5 and rule 16). A handle that is not in use does nothing.
	void Discard(std::size_t session) {
		Session* entry = ActiveSession(session);
		if (entry == nullptr) {
			return;
		}

		entry->active = false;
		entry->identifierLength = 0U;
		entry->subscriptionCount = 0U;
		entry->inbound.fill(0U);
		entry->messageCount = 0U;
		entry->messageByteCount = 0U;
	}


	// Takes a subscription, or replaces the QoS of the one with the same filter (rule 7). A handle that is not in use returns invalidParameter.
	ResultStatus AddSubscription(std::size_t session, std::string_view filter, QualityOfService granted) {
		Session* entry = ActiveSession(session);
		if (entry == nullptr) {
			return ResultStatus::invalidParameter;
		}

		if (filter.size() > MaxFilterLength) {
			return ResultStatus::outOfRange;
		}

		std::size_t position = FindSubscription(*entry, filter);
		if (position != entry->subscriptionCount) {
			entry->subscriptions[position].granted = granted;
			return ResultStatus::ok;
		}

		if (entry->subscriptionCount == SubscriptionsPerSession) {
			return ResultStatus::filled;
		}

		Subscription& fresh = entry->subscriptions[entry->subscriptionCount];
		std::copy(filter.begin(), filter.end(), fresh.filter.begin());
		fresh.filterLength = filter.size();
		fresh.granted = granted;
		entry->subscriptionCount++;
		return ResultStatus::ok;
	}


	// Removes the subscription with the filter, if there is one. The later subscriptions move down one place (rule 6).
	void RemoveSubscription(std::size_t session, std::string_view filter) {
		Session* entry = ActiveSession(session);
		if (entry == nullptr) {
			return;
		}

		std::size_t position = FindSubscription(*entry, filter);
		if (position == entry->subscriptionCount) {
			return;
		}

		for (std::size_t next = position; next + 1U < entry->subscriptionCount; next++) {
			entry->subscriptions[next] = entry->subscriptions[next + 1U];
		}

		entry->subscriptionCount--;
	}


	// Calls visit(filter, granted) for each subscription of the session, in the order of rule 6. The visitor is any callable with that signature.
	template <typename Visitor>
	void ForEachSubscription(std::size_t session, Visitor&& visit) const {
		const Session* entry = ActiveSession(session);
		if (entry == nullptr) {
			return;
		}

		for (std::size_t position = 0U; position < entry->subscriptionCount; position++) {
			const Subscription& subscription = entry->subscriptions[position];
			visit(std::string_view(subscription.filter.data(), subscription.filterLength), subscription.granted);
		}
	}


	// Holds a QoS 2 identifier of the session (rule 8). Identifier 0, or an identifier that is held, returns invalidParameter, and a full session filled.
	ResultStatus HoldInbound(std::size_t session, uint16 packetIdentifier) {
		Session* entry = ActiveSession(session);
		if (entry == nullptr) {
			return ResultStatus::invalidParameter;
		}

		if (packetIdentifier == 0U || FindInbound(*entry, packetIdentifier) != InboundPerSession) {
			return ResultStatus::invalidParameter;
		}

		std::size_t position = FindFreeInbound(*entry);
		if (position == InboundPerSession) {
			return ResultStatus::filled;
		}

		entry->inbound[position] = packetIdentifier;
		return ResultStatus::ok;
	}


	// Frees a held QoS 2 identifier of the session, if it holds one.
	void ReleaseInbound(std::size_t session, uint16 packetIdentifier) {
		Session* entry = ActiveSession(session);
		if (entry == nullptr) {
			return;
		}

		std::size_t position = FindInbound(*entry, packetIdentifier);
		if (position != InboundPerSession) {
			entry->inbound[position] = 0U;
		}
	}


	bool IsInboundHeld(std::size_t session, uint16 packetIdentifier) const {
		const Session* entry = ActiveSession(session);
		return entry != nullptr && FindInbound(*entry, packetIdentifier) != InboundPerSession;
	}


	// Calls visit(packetIdentifier) for each identifier the session holds, in the order of the array.
	template <typename Visitor>
	void ForEachInbound(std::size_t session, Visitor&& visit) const {
		const Session* entry = ActiveSession(session);
		if (entry == nullptr) {
			return;
		}

		for (uint16 packetIdentifier : entry->inbound) {
			if (packetIdentifier != 0U) {
				visit(packetIdentifier);
			}
		}
	}


	// Takes a copy of a queued message at the end of the session's order (rule 11). The order of the checks is the one of the rule: the handle, QoS 0,
	// the state and identifier, then outOfRange for a message that never fits, then filled for the count or the bytes that are left.
	ResultStatus AddMessage(std::size_t session, const BrokerMessage& message) {
		Session* entry = ActiveSession(session);
		if (entry == nullptr || message.quality == QualityOfService::AtMostOnce || message.state != BrokerMessageState::queued ||
			message.packetIdentifier != 0U) {
			return ResultStatus::invalidParameter;
		}

		std::size_t length = message.topic.size() + message.payload.size();
		if (length > MessageBytesPerSession) {
			return ResultStatus::outOfRange;
		}

		if (entry->messageCount == MessagesPerSession || entry->messageByteCount + length > MessageBytesPerSession) {
			return ResultStatus::filled;
		}

		Message& fresh = entry->messages[entry->messageCount];
		fresh.topicLength = message.topic.size();
		fresh.payloadLength = message.payload.size();
		fresh.packetIdentifier = 0U;
		fresh.state = BrokerMessageState::queued;
		fresh.quality = message.quality;
		fresh.retain = message.retain;

		std::size_t offset = entry->messageByteCount;
		for (std::size_t position = 0U; position < message.topic.size(); position++) {
			entry->messageBytes[offset + position] = static_cast<uint8>(message.topic[position]);
		}

		std::copy(message.payload.begin(), message.payload.end(), entry->messageBytes.begin() + static_cast<std::ptrdiff_t>(offset + message.topic.size()));
		entry->messageByteCount += length;
		entry->messageCount++;
		return ResultStatus::ok;
	}


	std::size_t GetMessageCount(std::size_t session) const {
		const Session* entry = ActiveSession(session);
		if (entry == nullptr) {
			return 0U;
		}

		return entry->messageCount;
	}


	// The message at messageHandle, in the order of AddMessage (rule 12 and rule 13). Its topic and payload are views of the session's bytes. A handle that
	// is not below the count gives an empty message.
	BrokerMessage GetMessage(std::size_t session, std::size_t messageHandle) const {
		BrokerMessage message;
		const Session* entry = ActiveSession(session);
		if (entry == nullptr || messageHandle >= entry->messageCount) {
			return message;
		}

		const Message& stored = entry->messages[messageHandle];
		std::size_t offset = MessageOffset(*entry, messageHandle);
		message.messageHandle = messageHandle;
		message.packetIdentifier = stored.packetIdentifier;
		message.quality = stored.quality;
		message.state = stored.state;
		message.retain = stored.retain;
		message.topic = std::string_view(reinterpret_cast<const char*>(entry->messageBytes.data() + offset), stored.topicLength);
		message.payload = std::span<const uint8>(entry->messageBytes.data() + offset + stored.topicLength, stored.payloadLength);
		return message;
	}


	// Takes a queued message to awaitingAcknowledge or awaitingReceived, with its identifier (rule 14). The identifier must be free among the sent messages.
	ResultStatus MarkMessageSent(std::size_t session, std::size_t messageHandle, uint16 packetIdentifier, BrokerMessageState state) {
		Session* entry = ActiveSession(session);
		if (entry == nullptr || messageHandle >= entry->messageCount) {
			return ResultStatus::invalidParameter;
		}

		Message& stored = entry->messages[messageHandle];
		if (stored.state != BrokerMessageState::queued || (state != BrokerMessageState::awaitingAcknowledge && state != BrokerMessageState::awaitingReceived)) {
			return ResultStatus::invalidParameter;
		}

		if (packetIdentifier == 0U || FindMessage(*entry, packetIdentifier) != entry->messageCount) {
			return ResultStatus::invalidParameter;
		}

		stored.packetIdentifier = packetIdentifier;
		stored.state = state;
		return ResultStatus::ok;
	}


	// The state of the sent message that holds the identifier, or nothing when none does (rule 15).
	std::optional<BrokerMessageState> GetMessageState(std::size_t session, uint16 packetIdentifier) const {
		const Session* entry = ActiveSession(session);
		if (entry == nullptr) {
			return std::nullopt;
		}

		std::size_t position = FindMessage(*entry, packetIdentifier);
		if (position == entry->messageCount) {
			return std::nullopt;
		}

		return entry->messages[position].state;
	}


	// Changes the state of the sent message that holds the identifier (rule 15). The queued state is not set, and an identifier that is not held does nothing.
	void SetMessageState(std::size_t session, uint16 packetIdentifier, BrokerMessageState state) {
		Session* entry = ActiveSession(session);
		if (entry == nullptr || state == BrokerMessageState::queued) {
			return;
		}

		std::size_t position = FindMessage(*entry, packetIdentifier);
		if (position != entry->messageCount) {
			entry->messages[position].state = state;
		}
	}


	// Frees the message that holds the identifier, when one does. The later messages move down one place, and their bytes with them (rule 12).
	void RemoveMessage(std::size_t session, uint16 packetIdentifier) {
		Session* entry = ActiveSession(session);
		if (entry == nullptr) {
			return;
		}

		std::size_t position = FindMessage(*entry, packetIdentifier);
		if (position != entry->messageCount) {
			EraseMessage(*entry, position);
		}
	}


	// The number of messages that are not queued (rule 16).
	std::size_t GetInFlightMessageCount(std::size_t session) const {
		const Session* entry = ActiveSession(session);
		if (entry == nullptr) {
			return 0U;
		}

		std::size_t count = 0U;
		for (std::size_t position = 0U; position < entry->messageCount; position++) {
			if (entry->messages[position].state != BrokerMessageState::queued) {
				count++;
			}
		}

		return count;
	}


	// Calls visit(handle, clientIdentifier) for each session in use, in the order of the handles (rule 17).
	template <typename Visitor>
	void ForEachSession(Visitor&& visit) const {
		for (std::size_t index = 0U; index < Sessions; index++) {
			if (sessions[index].active) {
				visit(index, IdentifierOf(sessions[index]));
			}
		}
	}


	// The clock time that the session was last seen at (BrokerSessionStore.h, rule 18). Without KeepsLastSeen it is 0, and SetLastSeen keeps nothing.
	uint32 GetLastSeen(std::size_t session) const {
		const Session* entry = ActiveSession(session);
		if constexpr (KeepsLastSeen) {
			if (entry == nullptr) {
				return 0U;
			}

			return entry->lastSeen.lastSeenMs;
		} else {
			static_cast<void>(entry);
			return 0U;
		}
	}


	// Sets the clock time that the session was last seen at. A handle that is not in use does nothing.
	void SetLastSeen(std::size_t session, uint32 timeMs) {
		if constexpr (KeepsLastSeen) {
			Session* entry = ActiveSession(session);
			if (entry != nullptr) {
				entry->lastSeen.lastSeenMs = timeMs;
			}
		} else {
			static_cast<void>(session);
			static_cast<void>(timeMs);
		}
	}


private:
	// The session at the handle, when the handle is in range and the session is in use. Otherwise nullptr.
	Session* ActiveSession(std::size_t session) {
		if (session >= Sessions || !sessions[session].active) {
			return nullptr;
		}

		return &sessions[session];
	}


	const Session* ActiveSession(std::size_t session) const {
		if (session >= Sessions || !sessions[session].active) {
			return nullptr;
		}

		return &sessions[session];
	}


	// The first session that is not in use, or Sessions when every one is.
	std::size_t FindFreeSession() const {
		for (std::size_t index = 0U; index < Sessions; index++) {
			if (!sessions[index].active) {
				return index;
			}
		}

		return Sessions;
	}


	static std::string_view IdentifierOf(const Session& session) {
		return std::string_view(session.identifier.data(), session.identifierLength);
	}


	// The position of the subscription with the filter, or the count of the subscriptions when there is none.
	static std::size_t FindSubscription(const Session& session, std::string_view filter) {
		for (std::size_t position = 0U; position < session.subscriptionCount; position++) {
			const Subscription& subscription = session.subscriptions[position];
			if (std::string_view(subscription.filter.data(), subscription.filterLength) == filter) {
				return position;
			}
		}

		return session.subscriptionCount;
	}


	// The position of a held identifier, or InboundPerSession when it is not held. Identifier 0 is never held.
	static std::size_t FindInbound(const Session& session, uint16 packetIdentifier) {
		if (packetIdentifier == 0U) {
			return InboundPerSession;
		}

		for (std::size_t position = 0U; position < InboundPerSession; position++) {
			if (session.inbound[position] == packetIdentifier) {
				return position;
			}
		}

		return InboundPerSession;
	}


	static std::size_t FindFreeInbound(const Session& session) {
		for (std::size_t position = 0U; position < InboundPerSession; position++) {
			if (session.inbound[position] == 0U) {
				return position;
			}
		}

		return InboundPerSession;
	}


	// The position of the message that holds the identifier, or the count of the messages when none does. Identifier 0 is never held, since a queued
	// message has it (rule 15).
	static std::size_t FindMessage(const Session& session, uint16 packetIdentifier) {
		if (packetIdentifier == 0U) {
			return session.messageCount;
		}

		for (std::size_t position = 0U; position < session.messageCount; position++) {
			if (session.messages[position].packetIdentifier == packetIdentifier) {
				return position;
			}
		}

		return session.messageCount;
	}


	// The offset of the message's bytes in the session's bytes: the bytes of the messages before it.
	static std::size_t MessageOffset(const Session& session, std::size_t messageHandle) {
		std::size_t offset = 0U;
		for (std::size_t position = 0U; position < messageHandle; position++) {
			offset += session.messages[position].topicLength + session.messages[position].payloadLength;
		}

		return offset;
	}


	// Removes the message at position: its bytes are taken out of the session's bytes, the later bytes move down, and the later messages move down one place.
	static void EraseMessage(Session& session, std::size_t position) {
		std::size_t offset = MessageOffset(session, position);
		std::size_t length = session.messages[position].topicLength + session.messages[position].payloadLength;
		std::copy(session.messageBytes.begin() + static_cast<std::ptrdiff_t>(offset + length),
			session.messageBytes.begin() + static_cast<std::ptrdiff_t>(session.messageByteCount), session.messageBytes.begin() + static_cast<std::ptrdiff_t>(offset));
		session.messageByteCount -= length;
		for (std::size_t next = position; next + 1U < session.messageCount; next++) {
			session.messages[next] = session.messages[next + 1U];
		}

		session.messageCount--;
	}
};


static_assert(BrokerSessionStore<MemoryBrokerSessionStore<1U, 1U, 1U, 1U>>, "MQTT: MemoryBrokerSessionStore must satisfy Mqtt::BrokerSessionStore");


}
