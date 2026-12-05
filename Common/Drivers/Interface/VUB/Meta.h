#pragma once
#include <Utilities/DataTypes.h>
#include <type_traits>

namespace VUB {


// The addresses and flags of a packet, as the blocks see them. The block that makes a packet sets the flags; every block below it
// reads them through the reference it is given. A chain without an address block uses this type alone, so it pays for no peer field.
struct Meta {
	// The packet needs no delivery acknowledgement (the large-data layer marks its parts with it).
	static constexpr uint8 NoAcknowledgeFlag = 0x01;

	// The packet is a copy that a layer below sends again when the connection returns, from the copy the layer keeps. The stack drops the
	// copies with this flag that wait in its queues when the connection returns.
	static constexpr uint8 ResentBelowFlag = 0x02;

	// The packet is a control packet (an acknowledgement, a sync or a ping). A control packet goes on every port that is up.
	static constexpr uint8 ControlFlag = 0x04;


	uint8 flags = 0;
};


// Which destination a packet was addressed to, as the address block reads it. own: this node's address. everyone: the all-ones
// address of a broadcast. mask: the address matched a mask.
enum class Reach : uint8 {
	own,
	everyone,
	mask
};


// The peer index that names no table entry: the sender of a packet that is not in the table, the destination of a broadcast, and the
// answering peer of a final that no node sent.
inline constexpr uint8 NoPeerIndex = 255;


// The meta of a chain with an address block: the flags of Meta, and the peer and the reach. The peer is the table index of the peer:
// the destination when the packet is sent, the sender when it is received; 255 is a sender that is not in the peer table. ttl is the
// count a received packet arrived with, on a chain whose address block carries the count (the Ttl kind); another chain leaves it zero
// and reads none of it.
struct AddressMeta : Meta {
	uint8 peer = 0;

	Reach reach = Reach::own;

	uint8 ttl = 0;
};


// True for the meta of a chain with an address block.
template<typename MetaType>
inline constexpr bool IsAddressMeta = std::is_same_v<MetaType, AddressMeta>;


// The peer of a packet. A Meta has none, so the answer is 0, the index of a chain without an address block; an AddressMeta gives its
// peer. A layer that needs the peer takes an AddressMeta.
inline uint8 PeerOf(const Meta&) {
	return 0;
}


inline uint8 PeerOf(const AddressMeta& meta) {
	return meta.peer;
}


// The peer argument of a call that names a peer. A chain without an address block passes NoPeer, an empty type that takes no register and
// no byte, so its calls compile to the code they had before the peer existed; a chain with an address block passes the peer byte.
struct NoPeer {
};


template<typename MetaType>
using PeerArgOf = std::conditional_t<std::is_same_v<MetaType, Meta>, NoPeer, uint8>;


// The peer argument of a packet's meta: NoPeer for a Meta, and the peer of an AddressMeta.
inline NoPeer PeerArgFrom(const Meta&) {
	return NoPeer{};
}


inline uint8 PeerArgFrom(const AddressMeta& meta) {
	return meta.peer;
}


// The peer argument of a peer index that a hook receives: NoPeer for a Meta, which has no peer, and the index for an AddressMeta.
template<typename MetaType>
PeerArgOf<MetaType> PeerArgAt(uint8 peer) {
	if constexpr (std::is_same_v<MetaType, Meta>) {
		(void)peer;
		return NoPeer{};
	} else {
		return peer;
	}
}


// Sets the peer of a packet's meta. A Meta has no peer, so the call does nothing; an AddressMeta takes it.
inline void SetPeerOf(Meta&, NoPeer) {
}


inline void SetPeerOf(AddressMeta& meta, uint8 peer) {
	meta.peer = peer;
}

}
