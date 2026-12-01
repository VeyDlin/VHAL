#pragma once
#include <Drivers/Interface/VUB/Drops.h>
#include <Drivers/Interface/VUB/Meta.h>
#include <Utilities/Result/ResultStatus.h>
#include <span>
#include <type_traits>

namespace VUB {


// The per-peer link query of an outbox. A chain with an address block has the function; any other chain has an empty value and no code.
struct NoPeerLink {
};


template<typename MetaType>
using PeerLinkOf = std::conditional_t<std::is_same_v<MetaType, AddressMeta>, bool (*)(void*, uint8), NoPeerLink>;



// The way a layer sends a packet of its own from Process. The packet is complete at the layer's level: the layer added its header
// to it, and the blocks below the layer add theirs. The stack queues it on the control lane, so it goes ahead of bulk traffic.
// Send returns busy when the control queue is full; the layer keeps the packet and tries again on the next Process. While the connection
// is down under the Fail option, Send returns noConnection, and the layer keeps the packet as well.
//
// The outbox is a template on the meta type of the chain: Outbox is OutboxOf<Meta>, the outbox of a chain without an address block, and a
// chain with an address block gives OutboxOf<AddressMeta>. The send takes the meta it is given, so the peer of an AddressMeta is never cut
// off by a copy into a Meta. A send on an addressed chain names its peer: the send without a meta exists only for a Meta.
//
// SetPeer declares the peer up or down. The stack applies it after the layers have run, as a change of the connection. Only a layer that
// declares reportsPeer = true has an effect: its outbox is the one that reaches the stack. For any other layer the call does nothing.
//
// Deliver hands a packet up the receive path from the layer's own position. The packet is the one the layer would pass up: its header is
// removed, and the blocks above the layer decode it and take it as they take a packet the layer had just taken. It reaches the receive
// handler when they have. A layer that holds packets and releases them from Process declares passesUp = true. Deliver returns
// messageTooLong when the packet is longer than the link's receive buffer, and notSupported for a layer that did not declare passesUp.
//
// LinkUp tells whether the physical link is up, as of this Process. A link that does not report its state is always up. A layer that
// declares usesLinkState = true may ask; the stack gives the query only to such a layer on a link that reports its state, and any other
// layer gets a query that answers true.
//
template<typename MetaType>
class OutboxOf {
public:
	OutboxOf(
		void* ownerObject,
		ResultStatus (*sendFunction)(void*, std::span<const uint8>, const MetaType&),
		void (*peerFunction)(void*, bool),
		ResultStatus (*deliverFunction)(void*, std::span<const uint8>),
		bool (*linkFunction)(void*) = nullptr,
		PeerLinkOf<MetaType> linkPeerFunction = {}) :
		owner(ownerObject), sendFn(sendFunction), peerFn(peerFunction), deliverFn(deliverFunction), linkFn(linkFunction),
		linkPeerFn(linkPeerFunction) {
	}


	// The send of a packet with its meta. The meta is left out only in a chain without an address block: the default is a Meta, the flags
	// alone. On an addressed chain a send names its peer through an AddressMeta, so the default is refused at compile time.
	ResultStatus Send(std::span<const uint8> packet, const MetaType& meta = NoMeta()) const {
		return sendFn(owner, packet, meta);
	}


	bool LinkUp() const {
		if (linkFn == nullptr) {
			return true;
		}

		return linkFn(owner);
	}


	// The link state of a peer: the state of the ports that the peer's packets use. A stack that gives no function for the peer answers
	// LinkUp(). Present only on an outbox of a chain with an address block.
	bool LinkUp(uint8 peer) const requires (std::is_same_v<MetaType, AddressMeta>) {
		if (linkPeerFn == nullptr) {
			return LinkUp();
		}

		return linkPeerFn(owner, peer);
	}


	// A stack gives no peer function to a layer that does not declare its peer, so the call does nothing there.
	void SetPeer(bool up) const {
		if (peerFn != nullptr) {
			peerFn(owner, up);
		}
	}


	// A stack gives no deliver function to a layer that does not declare passesUp, so the call is refused there.
	ResultStatus Deliver(std::span<const uint8> packet) const {
		if (deliverFn == nullptr) {
			return ResultStatus::notSupported;
		}

		return deliverFn(owner, packet);
	}


protected:
	void* owner;


private:
	ResultStatus (*sendFn)(void*, std::span<const uint8>, const MetaType&);
	void (*peerFn)(void*, bool);
	ResultStatus (*deliverFn)(void*, std::span<const uint8>);
	bool (*linkFn)(void*);
	[[no_unique_address]] PeerLinkOf<MetaType> linkPeerFn{};


	// The meta of a send that names none. Only a Meta has such a default: a send on an addressed chain names its peer, so the call is refused.
	static MetaType NoMeta() {
		static_assert(std::is_same_v<MetaType, Meta>,
			"VUB: a send on a chain with an address block names its peer: pass the AddressMeta that holds the peer");
		return MetaType();
	}
};


using Outbox = OutboxOf<Meta>;


// The outbox of a layer that declares usesCounters = true. It is the outbox above with the stack's counters: Counters returns a StackCounters
// (the drop counters, Reliable's resends and peer restarts, and the high-water marks). The stack gives this type to such a layer only, so a
// layer that does not read the counters has no field for them. A layer that declares usesCounters takes const CountingOutbox& in Process.
template<typename MetaType>
class CountingOutboxOf : public OutboxOf<MetaType> {
public:
	CountingOutboxOf(
		void* ownerObject,
		ResultStatus (*sendFunction)(void*, std::span<const uint8>, const MetaType&),
		void (*peerFunction)(void*, bool),
		ResultStatus (*deliverFunction)(void*, std::span<const uint8>),
		bool (*linkFunction)(void*),
		StackCounters (*countersFunction)(void*),
		PeerLinkOf<MetaType> linkPeerFunction = {}) :
		OutboxOf<MetaType>(ownerObject, sendFunction, peerFunction, deliverFunction, linkFunction, linkPeerFunction),
		countersFn(countersFunction) {
	}


	StackCounters Counters() const {
		return countersFn(this->owner);
	}


private:
	StackCounters (*countersFn)(void*);
};


using CountingOutbox = CountingOutboxOf<Meta>;

}
