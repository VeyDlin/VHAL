#include "SimCheck.h"
#include <Drivers/Interface/VUB/Layer/Reliable.h>
#include <type_traits>


// The record count of the layer is its fourth template argument, before the options. One record is the layer of a chain without an address
// block; a layer of an address block keeps one record per peer of the block.
static_assert(VUB::Reliable::peerCount == 1);
static_assert(VUB::ReliableOf<40, 4>::peerCount == 1);
static_assert(VUB::ReliableOf<40, 4, false, 2>::peerCount == 2);
static_assert(VUB::ReliableOf<40, 4, true, 3>::peerCount == 3);


// The options are the fifth argument. With the default count they are unchanged, so the layer type is the one of the default options.
static_assert(std::is_same_v<VUB::ReliableOf<40, 4, false, 1, VUB::ReliableOptions<40, 4>{}>, VUB::ReliableOf<40, 4>>);
static_assert(VUB::ReliableOf<40, 4, false, 2, VUB::ReliableOptions<40, 4>{}>::options.retries == 3);


int main() {
	return SimFinish("TestVubReliablePeers");
}
