#pragma once
// The RAM store of the MQTT broker's retained messages (RetainedStore.h, MQTT 3.1.1 section 3.3.1.3). It holds up to Count messages, each with a
// topic of up to MaxTopicLength bytes and a payload of up to MaxPayloadBytes bytes, in one fixed array. Nothing is allocated, and no exception is
// thrown. The broker holds it by value, so its size is part of the broker's type.
//
// The messages are kept in entries 0 to entryCount minus 1. A Store that removes a message moves the last entry into the hole, so the indices stay
// dense and the broker walks them without a gap. The static_assert at the end of the file checks the store against the concept.
#include <Protocols/Network/Mqtt/Packet.h>
#include <Protocols/Network/Mqtt/RetainedStore.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Result/ResultStatus.h>
#include <algorithm>
#include <array>
#include <cstddef>
#include <span>
#include <string_view>


namespace Mqtt {


template <std::size_t Count, std::size_t MaxTopicLength, std::size_t MaxPayloadBytes>
class MemoryRetainedStore {
public:
	// One stored message: its topic and payload in fixed storage, the number of bytes of each in use, and its quality.
	struct Entry {
		std::array<char, MaxTopicLength> topic{};
		std::size_t topicLength = 0U;
		std::array<uint8, MaxPayloadBytes> payload{};
		std::size_t payloadLength = 0U;
		QualityOfService quality = QualityOfService::AtMostOnce;
	};


private:
	// The entries in use are the first entryCount of them.
	std::array<Entry, Count> entries{};
	std::size_t entryCount = 0U;


public:
	// Keeps the message for the topic, replaces the older one of the same topic, or removes it when the payload is empty. The rules of
	// RetainedStore.h give the results: ok, filled, or outOfRange, and the older message of a refused topic is removed.
	ResultStatus Store(std::string_view topic, std::span<const uint8> payload, QualityOfService quality) {
		std::size_t index = FindIndex(topic);
		if (topic.size() > MaxTopicLength || payload.size() > MaxPayloadBytes) {
			if (index < entryCount) {
				RemoveAt(index);
			}

			return ResultStatus::outOfRange;
		}

		if (payload.empty()) {
			if (index < entryCount) {
				RemoveAt(index);
			}

			return ResultStatus::ok;
		}

		if (index == entryCount) {
			if (entryCount >= Count) {
				return ResultStatus::filled;
			}

			index = entryCount;
			entryCount++;
			Entry& fresh = entries[index];
			std::copy(topic.begin(), topic.end(), fresh.topic.begin());
			fresh.topicLength = topic.size();
		}

		Entry& entry = entries[index];
		std::copy(payload.begin(), payload.end(), entry.payload.begin());
		entry.payloadLength = payload.size();
		entry.quality = quality;
		return ResultStatus::ok;
	}


	std::size_t GetCount() const {
		return entryCount;
	}


	// The message at index, for an index below GetCount(). For an index at or above it, the message is empty.
	RetainedMessage Get(std::size_t index) const {
		RetainedMessage message;
		if (index < entryCount) {
			const Entry& entry = entries[index];
			message.topic = std::string_view(entry.topic.data(), entry.topicLength);
			message.payload = std::span<const uint8>(entry.payload.data(), entry.payloadLength);
			message.quality = entry.quality;
		}

		return message;
	}


	void Clear() {
		entryCount = 0U;
	}


private:
	// The index of the entry whose topic is equal to topic, or entryCount when there is none.
	std::size_t FindIndex(std::string_view topic) const {
		for (std::size_t index = 0U; index < entryCount; index++) {
			const Entry& entry = entries[index];
			if (std::string_view(entry.topic.data(), entry.topicLength) == topic) {
				return index;
			}
		}

		return entryCount;
	}


	// Removes the entry at index. The last entry moves into its place, so the entries stay dense.
	void RemoveAt(std::size_t index) {
		entryCount--;
		if (index != entryCount) {
			entries[index] = entries[entryCount];
		}
	}
};


static_assert(RetainedStore<MemoryRetainedStore<1U, 1U, 1U>>, "MQTT: MemoryRetainedStore must satisfy Mqtt::RetainedStore");


}
