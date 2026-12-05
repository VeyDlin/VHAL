#pragma once
#include <Utilities/Buffer/RingBuffer.h>
#include <Utilities/DataTypes.h>
#include <array>
#include <cstddef>
#include <span>


namespace DemoVub {
// Keeps copies of the payloads a stack received until the stack takes them back to send. The receive handler runs inside the stack's
// Process, and the queue is read in the main loop, so the queue is used from one context and needs no volatile.
template<std::size_t PayloadBytes, std::size_t Slots>
class EchoQueue {
	static_assert(PayloadBytes > 0, "an echo slot holds at least one byte");
	static_assert(PayloadBytes <= 255, "an echo slot holds at most 255 bytes, so its length fits one byte");
	static_assert(Slots > 0, "an echo queue has at least one slot");
	static_assert(Slots <= 65535, "an echo queue has at most 65535 slots, the ring's capacity");


private:
	struct Slot {
		std::array<uint8, PayloadBytes> bytes{};
		uint8 length = 0;
	};

	RingBuffer<Slot, static_cast<uint32>(Slots), Memory::Inside, RingAccess::callerLocked> queue;


public:
	// Stores a copy of the payload. Returns false when every slot is taken, or the payload is longer than a slot; the payload is then
	// not stored.
	bool Push(std::span<const uint8> payload) {
		if (payload.size() > PayloadBytes) {
			return false;
		}

		ResultStatus status = queue.Emplace([&](Slot& slot) {
			for (std::size_t index = 0; index < payload.size(); index++) {
				slot.bytes[index] = payload[index];
			}
			slot.length = static_cast<uint8>(payload.size());
		});
		return status == ResultStatus::ok;
	}


	// The oldest stored payload. Valid while Count() is above zero.
	std::span<const uint8> Front() const {
		const Slot* slot = queue.Front();
		return std::span<const uint8>(slot->bytes.data(), slot->length);
	}


	// Removes the oldest payload.
	void Pop() {
		queue.Drop(1);
	}


	std::size_t Count() const {
		return queue.Size();
	}
};
}
