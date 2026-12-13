#pragma once
// The RAM session store of the MQTT client (ClientSessionStore.h), with copies of the outbound topics and payloads, so that a resend after a
// reconnect can send the same PUBLISH again (MQTT 3.1.1 sections 4.1, 4.4 and 4.6). Its keepsSession is true: the client keeps the session
// across a close with Clean Session 0, and resumes it on the next Connect (Client.h, Connect). Nothing is allocated, and no exception is thrown.
//
// The four template arguments size the store, and they are the whole of its RAM: OutboundCount outbound entries, each with its identifier, state,
// quality, retain flag, a copy of the topic of up to MaxTopicLength bytes and a copy of the payload of up to MaxPayloadBytes bytes; and
// InboundCount inbound identifiers of QoS 2, 2 bytes each. An outbound topic or payload that is longer than its bound is refused with
// outOfRange (ClientSessionStore.h, rule 2), so the store never truncates a message that it would resend.
//
// The outbound entries are kept in the order they were added, and RemoveOutbound moves the later entries down one place, so the order of the
// others is kept (rule 3). The inbound identifiers are unordered, and a free one is 0.
//
// The store lives in the client object. It survives a reconnect while the client lives, and it does not survive a reboot: a store that keeps the
// session across a reboot (EBDB) is a later stage, with its own store type.
#include <Protocols/Network/Mqtt/ClientSessionStore.h>
#include <Protocols/Network/Mqtt/Data.h>
#include <Protocols/Network/Mqtt/Packet.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Result/ResultStatus.h>
#include <algorithm>
#include <array>
#include <cstddef>
#include <optional>
#include <span>
#include <string_view>


namespace Mqtt {


// The store of the session. Its three limits are template arguments, so the store's size is known at compile time, and it is a type that the
// builder's SessionStore<Store>() takes (ClientBuilder.h).
template <std::size_t OutboundCount, std::size_t InboundCount, std::size_t MaxTopicLength, std::size_t MaxPayloadBytes>
class MemorySessionStore {
public:
	// The session is kept across a close with Clean Session 0 (ClientSessionStore.h, rule 7).
	static constexpr bool keepsSession = true;

	// The number of inbound QoS 2 identifiers the store holds. A 5.0 client sends it as its Receive Maximum (MQTT 5.0 section 3.1.2.11.3).
	static constexpr std::size_t inboundCapacity = InboundCount;


private:
	// One outbound entry with its copies. A slot below outboundCount is in use, and the slots above it are free.
	struct OutboundSlot {
		uint16 packetIdentifier = 0U;
		OutboundState state = OutboundState::AwaitingAcknowledge;
		QualityOfService quality = QualityOfService::AtLeastOnce;
		bool retain = false;
		std::size_t topicLength = 0U;
		std::size_t payloadLength = 0U;
		std::array<char, MaxTopicLength> topic{};
		std::array<uint8, MaxPayloadBytes> payload{};
	};


	std::array<OutboundSlot, OutboundCount> outbound{};
	std::size_t outboundCount = 0U;

	// The inbound identifiers of QoS 2. A free one is 0.
	std::array<uint16, InboundCount> inbound{};

	// The identity key of the kept session (ClientSessionStore.h, rule 8). A new store starts with 0.
	uint32 identity = 0U;


public:
	// Takes a copy of the entry at the end of the order. A topic or a payload that is longer than its bound returns outOfRange, and that is checked
	// first (rule 2). Identifier 0 and an identifier that is held return invalidParameter, and a full store returns filled.
	ResultStatus AddOutbound(const OutboundEntry& entry) {
		return AddOutboundWithProperties(entry, std::span<const uint8>{});
	}


	// The same, for a PUBLISH of MQTT 5.0 whose property block is propertyBlock (Property Length and the properties, section 3.3.2.3). The stored payload
	// is the block followed by entry.payload, which is the form a resend reads. The block and the payload together are bounded by MaxPayloadBytes.
	ResultStatus AddOutboundWithProperties(const OutboundEntry& entry, std::span<const uint8> propertyBlock) {
		const std::size_t payloadBytes = propertyBlock.size() + entry.payload.size();
		if (entry.topic.size() > MaxTopicLength || payloadBytes > MaxPayloadBytes) {
			return ResultStatus::outOfRange;
		}

		if (entry.packetIdentifier == 0U || FindOutbound(entry.packetIdentifier) != OutboundCount) {
			return ResultStatus::invalidParameter;
		}

		if (outboundCount == OutboundCount) {
			return ResultStatus::filled;
		}

		OutboundSlot& slot = outbound[outboundCount];
		slot.packetIdentifier = entry.packetIdentifier;
		slot.state = entry.state;
		slot.quality = entry.quality;
		slot.retain = entry.retain;
		slot.topicLength = entry.topic.size();
		slot.payloadLength = payloadBytes;
		std::copy(entry.topic.begin(), entry.topic.end(), slot.topic.begin());
		std::copy(propertyBlock.begin(), propertyBlock.end(), slot.payload.begin());
		std::copy(entry.payload.begin(), entry.payload.end(), slot.payload.begin() + static_cast<std::ptrdiff_t>(propertyBlock.size()));
		outboundCount++;
		return ResultStatus::ok;
	}


	std::optional<OutboundState> GetOutboundState(uint16 packetIdentifier) const {
		std::size_t index = FindOutbound(packetIdentifier);
		if (index == OutboundCount) {
			return std::nullopt;
		}

		return outbound[index].state;
	}


	void SetOutboundState(uint16 packetIdentifier, OutboundState state) {
		std::size_t index = FindOutbound(packetIdentifier);
		if (index != OutboundCount) {
			outbound[index].state = state;
		}
	}


	void RemoveOutbound(uint16 packetIdentifier) {
		std::size_t index = FindOutbound(packetIdentifier);
		if (index != OutboundCount) {
			EraseOutbound(index);
		}
	}


	std::size_t GetOutboundCount() const {
		return outboundCount;
	}


	// The entry at index, in the order of AddOutbound. Its topic and payload are views of the store's copies, valid until the next change
	// (rule 5). An index that is not below the count gives an empty entry.
	OutboundEntry GetOutbound(std::size_t index) const {
		OutboundEntry entry;
		if (index < outboundCount) {
			const OutboundSlot& slot = outbound[index];
			entry.packetIdentifier = slot.packetIdentifier;
			entry.quality = slot.quality;
			entry.state = slot.state;
			entry.retain = slot.retain;
			entry.topic = std::string_view(slot.topic.data(), slot.topicLength);
			entry.payload = std::span<const uint8>(slot.payload.data(), slot.payloadLength);
		}

		return entry;
	}


	// Takes an identifier of an inbound QoS 2 PUBLISH. Identifier 0 and an identifier that is held return invalidParameter, and a full store
	// returns filled.
	ResultStatus AddInbound(uint16 packetIdentifier) {
		if (packetIdentifier == 0U || FindInbound(packetIdentifier) != InboundCount) {
			return ResultStatus::invalidParameter;
		}

		std::size_t index = FindFreeInbound();
		if (index == InboundCount) {
			return ResultStatus::filled;
		}

		inbound[index] = packetIdentifier;
		return ResultStatus::ok;
	}


	bool HasInbound(uint16 packetIdentifier) const {
		return FindInbound(packetIdentifier) != InboundCount;
	}


	void RemoveInbound(uint16 packetIdentifier) {
		std::size_t index = FindInbound(packetIdentifier);
		if (index != InboundCount) {
			inbound[index] = 0U;
		}
	}


	void Clear() {
		outboundCount = 0U;
		inbound.fill(0U);
	}


	uint32 GetIdentity() const {
		return identity;
	}


	void SetIdentity(uint32 key) {
		identity = key;
	}


private:
	// The index of the entry that holds identifier, or OutboundCount when none does. The identifier 0 is never held.
	std::size_t FindOutbound(uint16 packetIdentifier) const {
		if (packetIdentifier == 0U) {
			return OutboundCount;
		}

		for (std::size_t index = 0U; index < outboundCount; index++) {
			if (outbound[index].packetIdentifier == packetIdentifier) {
				return index;
			}
		}

		return OutboundCount;
	}


	// Removes the entry at index. The later entries move down one place, so the order of the others is kept.
	void EraseOutbound(std::size_t index) {
		for (std::size_t position = index; position + 1U < outboundCount; position++) {
			outbound[position] = outbound[position + 1U];
		}

		outboundCount--;
	}


	std::size_t FindInbound(uint16 packetIdentifier) const {
		if (packetIdentifier == 0U) {
			return InboundCount;
		}

		for (std::size_t index = 0U; index < InboundCount; index++) {
			if (inbound[index] == packetIdentifier) {
				return index;
			}
		}

		return InboundCount;
	}


	std::size_t FindFreeInbound() const {
		for (std::size_t index = 0U; index < InboundCount; index++) {
			if (inbound[index] == 0U) {
				return index;
			}
		}

		return InboundCount;
	}
};


static_assert(ClientSessionStore<MemorySessionStore<4U, 4U, 32U, 64U>>, "MQTT: MemorySessionStore must satisfy Mqtt::ClientSessionStore");


}
