#pragma once
#include <Drivers/Interface/VUB/Bytes.h>
#include <Utilities/Buffer/PacketQueue.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Result/ResultStatus.h>
#include <System/System.h>
#include <algorithm>
#include <array>
#include <cstddef>
#include <cstring>
#include <span>


namespace VUB {


// Holds the critical section of a concurrent requests layer for the life of the object. The layer's tables are shared with the tasks that call
// it, so each access to them is made inside one. Process calls the layer's handlers outside every section. A layer that is not concurrent has
// an empty object, and no call to System::CriticalSection is built.
template<bool Enabled>
class RequestSection {
public:
	RequestSection() {
		if constexpr (Enabled) {
			System::CriticalSection(true);
		}
	}


	~RequestSection() {
		if constexpr (Enabled) {
			System::CriticalSection(false);
		}
	}


	RequestSection(const RequestSection&) = delete;
	RequestSection& operator=(const RequestSection&) = delete;
};


// The front packet of the outgoing queue: a view of its bytes, which stay in the queue until Pop, and the flags of its Meta.
struct OutgoingPacket {
	std::span<const uint8> bytes;
	uint8 flags = 0;
};


// The packets that the requests, the cancels, the fires, the pings and the events of a concurrent layer wait to send, oldest first: a ring of
// Count packets of Bytes bytes, each with its length and the flags of its Meta. Another task adds a packet inside a section, and Process
// sends the front one outside every section and removes it inside one: the sections serialize the pushes and the pops (callerLocked). The
// front is read without a lock, as it always was: only Process removes a packet, and a push writes a free slot only.
template<std::size_t Bytes, std::size_t Count>
class OutgoingQueue {
	static_assert(Count > 0 && Count <= 255, "Pending counts from 1 to 255 packets: the count of Pending is a uint8");

public:
	bool Empty() const {
		return packets.Empty();
	}


	bool Full() const {
		return packets.Full();
	}


	// The front packet. It is valid while the queue is not empty, and until Pop. The queue is not empty.
	OutgoingPacket Front() const {
		OutgoingPacket front;
		(void)packets.Front(front.bytes, front.flags);
		return front;
	}


	// Adds a packet at the back, copying only its bytes. The caller has checked that the queue is not full, inside the same section.
	ResultStatus Push(std::span<const uint8> packet, uint8 flags) {
		return packets.Push(packet, flags);
	}


	// Removes the front packet, after it was sent or refused for good.
	void Pop() {
		packets.Drop(1);
	}


private:
	PacketQueue<Bytes, static_cast<uint16>(Count), Memory::Inside, RingAccess::callerLocked> packets;
};


// The peer of each packet in the queue of an addressed concurrent layer, oldest first: a ring of Count bytes, in step with OutgoingQueue, which
// holds the same packets. The callers lock it as they lock the queue: a push and a pop happen in the same section as the queue's.
template<std::size_t Count>
class PeerQueue {
	static_assert(Count > 0 && Count <= 255, "Pending counts from 1 to 255 packets: the count of Pending is a uint8");

private:
	std::array<uint8, Count> peers{};
	// A packet whose peer was freed is marked here, and DrainOutgoing drops it unsent. The packet stays in the queue until its turn, so
	// the queue is not rewritten: a packet that is pushed after the mark has its own flag clear.
	std::array<bool, Count> dropped{};
	std::size_t head = 0;
	std::size_t tail = 0;
	std::size_t held = 0;


public:
	// Adds the peer of a packet that OutgoingQueue has taken: the queue is not full.
	void Push(uint8 peer) {
		peers[tail] = peer;
		dropped[tail] = false;
		tail = (tail + 1) % Count;
		held++;
	}


	// Marks every queued packet to the peer as dropped. Called in a section, with the queue's lock.
	void DropPeer(uint8 peer) {
		std::size_t slot = head;
		for (std::size_t index = 0; index < held; index++) {
			if (peers[slot] == peer) {
				dropped[slot] = true;
			}

			slot = (slot + 1) % Count;
		}
	}


	// The peer of the front packet. The queue is not empty.
	uint8 Front() const {
		return peers[head];
	}


	// True when the front packet was dropped with its peer. The queue is not empty.
	bool FrontDropped() const {
		return dropped[head];
	}


	// Removes the peer of the front packet, with the packet.
	void Pop() {
		head = (head + 1) % Count;
		held--;
	}
};


// The stand-in of PeerQueue for a layer that has no queue of addressed packets. It is its own type, so it takes no storage.
struct NoPeerQueue {
};


// The waiter of an Await. It lives on the stack of the task that waits, and the slot of its request points at it. The layer's Process writes the
// final into it with deliver, inside a critical section, and sets done; an abandoned wait clears the slot's pointer inside a section, so no write
// after the abandon reaches the task's stack. The typed final is in the derived waiter (AwaitWaiterOf).
struct AwaitWaiter {
	using DeliverFn = void (*)(AwaitWaiter& waiter, ResultStatus result, uint8 status, std::span<const uint8> body);


	DeliverFn deliver = nullptr;
	bool done = false;
	ResultStatus result = ResultStatus::ok;
};


// The waiter of a command with a reply: the typed final that deliver fills.
template<typename FinalType>
struct AwaitWaiterOf : AwaitWaiter {
	FinalType value{};
};


// The pointer a slot of an awaited request keeps. A slot of a layer that is not awaitable has none.
struct AwaitSlot {
	AwaitWaiter* waiter = nullptr;
};


// The stand-ins of the concurrent parts for a layer that is not concurrent. Each is its own type: several empty members of one type each take
// a byte, while members of different empty types can share an address, so a part that is off costs no bytes.
struct NoAwaitSlot {
};


struct NoOutgoing {
};


}
