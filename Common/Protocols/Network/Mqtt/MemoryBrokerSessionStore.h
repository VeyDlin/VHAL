#pragma once
// The RAM session store of the MQTT broker (BrokerSessionStore.h, MQTT 3.1.1 sections 3.1.2.4 and 4.3.3). It keeps up to Sessions sessions. Each one has
// its Client Identifier of up to MaxClientIdentifierLength bytes, up to SubscriptionsPerSession subscriptions with a Topic Filter of up to MaxFilterLength
// bytes and the QoS granted for each, and up to InboundPerSession held QoS 2 identifiers. Nothing is allocated, and no exception is thrown. The broker
// holds it by value, so its size is part of the broker's type. Its keepsSession is true (BrokerSessionStore.h, rule 1).
//
// The four template arguments and the Client Identifier bound are the whole of its RAM. The handle of a session is its index in the array of sessions,
// so a free session is the first one that is not in use, and Create never gives a handle that is in use (rule 4).
//
// The subscriptions are kept in the order they were added, and RemoveSubscription moves the later ones down one place, so the order is kept (rule 6).
// The held inbound identifiers are unordered, and a free one is 0.
//
// The store lives in the broker object. It survives the connections of the broker, and it does not survive a reboot (rule 9).
//
// The size of the store, in bytes, on a 64-bit host with GCC 15 (sizeof, with the Client Identifier bound of 23 bytes):
//   MemoryBrokerSessionStore<1U, 1U, 8U, 1U>      72
//   MemoryBrokerSessionStore<2U, 4U, 32U, 2U>      480, two sessions of 240 bytes
//   MemoryBrokerSessionStore<4U, 8U, 32U, 2U>      1728, four sessions of 432 bytes
// One session is the in-use flag, the identifier (23 bytes) with its length, SubscriptionsPerSession subscriptions of a MaxFilterLength filter with
// its length and its QoS, the subscription count, and InboundPerSession identifiers of 2 bytes, each part padded to its alignment.
// The broker adds 16 bytes to each slot for its attachment, and 16 bytes to Statistics, when the store keeps sessions.
#include <Protocols/Network/Mqtt/BrokerSessionStore.h>
#include <Protocols/Network/Mqtt/Packet.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Result/Result.h>
#include <Utilities/Result/ResultStatus.h>
#include <algorithm>
#include <array>
#include <cstddef>
#include <optional>
#include <string_view>


namespace Mqtt {


template <std::size_t Sessions, std::size_t SubscriptionsPerSession, std::size_t MaxFilterLength, std::size_t InboundPerSession,
	std::size_t MaxClientIdentifierLength = 23U>
class MemoryBrokerSessionStore {
public:
	// The sessions are kept across a close with Clean Session 0 (BrokerSessionStore.h, rule 1).
	static constexpr bool keepsSession = true;


private:
	// One subscription of a session: its filter in fixed storage, the number of bytes in use, and the QoS granted for it.
	struct Subscription {
		std::array<char, MaxFilterLength> filter{};
		std::size_t filterLength = 0U;
		QualityOfService granted = QualityOfService::AtMostOnce;
	};


	// One session. A session that is not active is free, and its other fields are then not used. The subscriptions in use are the first ones, and the
	// inbound identifiers are held in the array, where 0 is free.
	struct Session {
		bool active = false;
		std::array<char, MaxClientIdentifierLength> identifier{};
		std::size_t identifierLength = 0U;
		std::array<Subscription, SubscriptionsPerSession> subscriptions{};
		std::size_t subscriptionCount = 0U;
		std::array<uint16, InboundPerSession> inbound{};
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
		return index;
	}


	// Frees the session and everything it holds (rule 5). A handle that is not in use does nothing.
	void Discard(std::size_t session) {
		Session* entry = ActiveSession(session);
		if (entry == nullptr) {
			return;
		}

		entry->active = false;
		entry->identifierLength = 0U;
		entry->subscriptionCount = 0U;
		entry->inbound.fill(0U);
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
};


static_assert(BrokerSessionStore<MemoryBrokerSessionStore<1U, 1U, 1U, 1U>>, "MQTT: MemoryBrokerSessionStore must satisfy Mqtt::BrokerSessionStore");


}
