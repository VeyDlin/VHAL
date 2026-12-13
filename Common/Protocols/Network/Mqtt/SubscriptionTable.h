#pragma once
// The subscription table of the MQTT client (MQTT 3.1.1 sections 3.8 and 3.10). It has one slot for each Topic Filter that the client
// subscribed to: the filter, a copy of its bytes, and the handler of that filter. It also holds the acknowledgement that a Subscribe or an
// Unsubscribe waits for. The client builds the table with the Subscriptions() setting of ClientBuilder.h.
//
// With a count of 0 (the default) the table is an empty class with no members, and the client holds it as a [[no_unique_address]] member,
// so a client that only publishes carries no table and no RAM for one. The methods of the table are used only by the code that a
// subscribing client builds.
//
// A slot is active from the moment its SUBSCRIBE is sent, so a PUBLISH that arrives before the SUBACK reaches its handler (MQTT 3.1.1
// section 3.8.4 allows the server to send matching PUBLISH packets before the SUBACK). A slot stays active until the UNSUBACK of its
// UNSUBSCRIBE arrives, because the server may still deliver messages until then (section 3.10.4). The filter is copied into the slot,
// so the caller's string need not outlive the call.
#include <Protocols/Network/Mqtt/Packet.h>
#include <Utilities/DataTypes.h>
#include <algorithm>
#include <array>
#include <cstddef>
#include <string_view>


namespace Mqtt {


// The options of a slot that a client built for MQTT 5.0 keeps for its resubscribe (see SubscribeOptions in Client.h). A 3.1.1 client gives
// NoSlotOptions, which is an empty class, so its slot does not grow.
struct NoSlotOptions {
};


// What a slot's SUBSCRIBE asked for, which the reconnect module resubscribes with (MQTT 3.1.1 section 3.8.3): the quality, and the options of a
// 5.0 client. It is kept only when keeps is true, so a table without the reconnect module has no member for it.
template <bool keeps, typename OptionsType>
struct SlotRequestField {
	QualityOfService quality = QualityOfService::AtMostOnce;
	[[no_unique_address]] OptionsType options{};
};


template <typename OptionsType>
struct SlotRequestField<false, OptionsType> {
};


// One subscription: the Topic Filter, which is stored in filter and has filterLength bytes, the handler, and whether the slot is in use.
// A slot that is not active is free. The handler of an active slot is called for each message that matches its filter. With keepsQuality the
// slot also holds the quality it was subscribed with, and the reconnect module sends that SUBSCRIBE again.
template <typename HandlerType, std::size_t MaxFilterLength, bool keepsQuality = false, typename OptionsType = NoSlotOptions>
struct SubscriptionSlot {
	HandlerType handler{};
	std::array<char, MaxFilterLength> filter{};
	std::size_t filterLength = 0U;
	bool active = false;
	[[no_unique_address]] SlotRequestField<keepsQuality, OptionsType> requested{};


	std::string_view Filter() const {
		return std::string_view(filter.data(), filterLength);
	}
};


// The acknowledgement that Subscribe or Unsubscribe waits for. It is set before the packet is sent, and the packet handler fills in the
// answer when the acknowledgement arrives. A waiting flag of false means that nothing awaits an acknowledgement, so one that arrives is a
// protocol error (MQTT 3.1.1 section 4.8).
struct PendingAcknowledgement {
	bool waiting = false;
	bool arrived = false;
	PacketType type = PacketType::SubscribeAcknowledge;
	uint16 packetIdentifier = 0U;

	// The return code of a SUBACK (section 3.9.3). It is set only for a SUBACK of a SUBSCRIBE with one Topic Filter.
	uint8 returnCode = 0U;
};


// The table with Count slots. Each slot's filter is at most MaxFilterLength bytes. Find returns the slot, or nullptr when there is none.
// Clear drops every subscription. The client calls it at a close of a connection with Clean Session 1, and at a Connect with Clean Session 1
// (MQTT 3.1.1 section 3.1.2.4, MQTT-3.1.2-6). At a close with Clean Session 0 the client calls ClearPending instead: the server keeps the
// subscriptions of that session (MQTT-3.1.2-5), so the slots stay as they are, and only the acknowledgement that a call awaited is dropped.
template <typename HandlerType, std::size_t Count, std::size_t MaxFilterLength, bool keepsQuality = false, typename OptionsType = NoSlotOptions>
struct SubscriptionTable {
	using Slot = SubscriptionSlot<HandlerType, MaxFilterLength, keepsQuality, OptionsType>;

	std::array<Slot, Count> slots{};
	PendingAcknowledgement pending{};


	// The active slot whose filter is equal to filter, character by character (MQTT 3.10.4). Returns nullptr when no slot holds it.
	Slot* FindFilter(std::string_view filter) {
		for (Slot& slot : slots) {
			if (slot.active && slot.Filter() == filter) {
				return &slot;
			}
		}

		return nullptr;
	}


	// A slot that is not active, or nullptr when every slot is in use.
	Slot* FindFreeSlot() {
		for (Slot& slot : slots) {
			if (!slot.active) {
				return &slot;
			}
		}

		return nullptr;
	}


	// Sets the slot to the filter and the handler, and makes it active. The caller checks that the filter fits in MaxFilterLength.
	void Store(Slot& slot, std::string_view filter, HandlerType handler) {
		std::copy(filter.begin(), filter.end(), slot.filter.begin());
		slot.filterLength = filter.size();
		slot.handler = handler;
		slot.active = true;
	}


	// Frees every slot and drops its handler.
	void Clear() {
		for (Slot& slot : slots) {
			slot.handler = nullptr;
			slot.active = false;
		}

		pending = PendingAcknowledgement{};
	}


	// Drops the acknowledgement that a call awaited, and keeps every slot. A slot whose SUBSCRIBE got no SUBACK is kept too, since the server
	// may hold it (MQTT 3.1.1 section 3.8.4), and so is an UNSUBSCRIBE's slot whose UNSUBACK did not come (section 3.10.4).
	void ClearPending() {
		pending = PendingAcknowledgement{};
	}
};


// The table of a client with no subscriptions. It has no members, so the client that holds it has the size of a client without the feature.
template <typename HandlerType, std::size_t MaxFilterLength, bool keepsQuality, typename OptionsType>
struct SubscriptionTable<HandlerType, 0U, MaxFilterLength, keepsQuality, OptionsType> {
};


}
