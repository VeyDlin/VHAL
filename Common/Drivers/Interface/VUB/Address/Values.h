#pragma once
#include <Utilities/DataTypes.h>
#include <array>
#include <cstddef>


namespace VUB {


// A node's address of Width bytes. An aggregate: VUB::Node<1>{{0x03}} is the node with the address 0x03.
template<std::size_t Width>
struct Node {
	std::array<uint8, Width> address;
};


// A reference to a peer table entry: the index and the generation the entry had when it was added. Remove and Expire bump the
// generation of the index they free, so a reference to a freed entry is refused (notFound) even when a new node takes the index.
struct PeerRef {
	uint8 index = 255;
	uint8 generation = 0;


	bool operator==(const PeerRef& other) const = default;
};


// The destination of a request: a peer, or everyone. The everyone target has the index 255, which is no table entry (the handle's
// Everyone() of a block with Broadcast).
using Target = PeerRef;


}
