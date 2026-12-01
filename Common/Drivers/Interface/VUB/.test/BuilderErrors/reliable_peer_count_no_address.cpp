// expect: VUB: a layer's peerCount differs from the address block's peerCount: a layer keeps one record per peer, and a chain without an address block has one peer
#include "SnippetSupport.h"
#include <Drivers/Interface/VUB/Layer/Reliable.h>


// A Reliable with two records in a chain without an address block: a chain without an address block has one peer, so the layer would keep a
// record that no packet can name. The builder refuses it.
using Stack = VUB::Stack<+[] {
	return VUB::Builder()
		.Layer<VUB::ReliableOf<40, 4, false, 2>>().Retries(3).TimeoutMs(200).Window(4).PayloadBytes(40)
		.Link<VUB::PacketEnd<64, 16>>()
		.MaxPayload(40)
		.OnReceive<&SnippetReceive>()
		.Clock<&SnippetClock>();
}>;


static_assert(Stack::count == 2);
