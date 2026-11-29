#pragma once
#include <Utilities/Buffer/PacketQueue.h>
#include <Utilities/DataTypes.h>
#include <cstddef>
#include <span>


namespace DemoVub {
// Keeps copies of the payloads a stack received until the stack takes them back to send. The receive handler runs inside the stack's
// Process, and the queue is read in the main loop, so the queue is used from one context and needs no volatile.
template<std::size_t PayloadBytes, std::size_t Slots>
class EchoQueue {
	static_assert(PayloadBytes > 0, "an echo slot holds at least one byte");
	static_assert(Slots > 0, "an echo queue has at least one slot");


public:
	// Stores a copy of the payload. Returns false when every slot is taken, or the payload is longer than a slot; the payload is then not
	// stored.
	bool Push(std::span<const uint8> payload) {
		return queue.Push(payload, 0) == ResultStatus::ok;
	}


	// The oldest stored payload. Valid while Count() is above zero.
	std::span<const uint8> Front() const {
		std::span<const uint8> packet;
		uint8 flags = 0;
		queue.Front(packet, flags);
		return packet;
	}


	// Removes the oldest payload.
	void Pop() {
		queue.Pop();
	}


	std::size_t Count() const {
		return queue.Count();
	}


private:
	PacketQueue<PayloadBytes, static_cast<uint16>(Slots), Memory::Inside, RingAccess::callerLocked> queue;
};
}
