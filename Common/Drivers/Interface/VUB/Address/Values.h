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


// A reference to a peer: the node's address, with the index of its table entry as a hint. A lookup takes the hinted entry when it holds
// this address, else it searches the table by address, else the reference is refused (notFound). The address decides, so no counter
// can wrap, and a reference to a removed node never names another node. A node that moved to another entry still resolves. Index 255
// is no table entry: a reference with that hint searches by address only (the handle's Everyone() has the all-ones address).
template<std::size_t Width>
struct PeerRef {
	uint8 index = 255;
	Node<Width> address{};


	bool operator==(const PeerRef& other) const = default;
};


// The destination of a request: a peer, or everyone, as a PeerRef of the block's width.
template<std::size_t Width>
using Target = PeerRef<Width>;


// True when the target is the all-ones address: the broadcast target. A node's own address is never all ones (an address block refuses it),
// so an all-ones address names every node, as the wire rule of the broadcast says.
template<std::size_t Width>
constexpr bool IsEveryone(const PeerRef<Width>& target) {
	for (uint8 byte : target.address.address) {
		if (byte != 0xFF) {
			return false;
		}
	}

	return true;
}


}
