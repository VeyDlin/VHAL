// expect: a layer of a chain with an address block keeps no per-peer state yet
#include "SnippetSupport.h"
#include <Drivers/Interface/VUB/Address/Address.h>


// A layer with no perPeer: it keeps no state per peer, so an address block would give it a peer it cannot use.
struct SnippetPlainLayer {
	static constexpr std::size_t header = 0;
	static constexpr uint32 fingerprint = 0x534E504C;
	static constexpr bool usesTime = false;
	static constexpr bool makesBulk = false;


	Result<std::size_t> Add(const VUB::Meta&, std::span<const uint8> in, std::span<uint8> out) {
		(void)out;
		return in.size();
	}


	Result<VUB::Taken> Take(const VUB::Meta&, std::span<const uint8>) {
		return VUB::Taken{0, true};
	}


	void Process(uint32, const VUB::Outbox&) {
	}
};


using Stack = VUB::Stack<+[] {
	return VUB::Builder()
		.Layer<SnippetPlainLayer>()
		.Address<VUB::Address<1, 4>>()
		.Link<VUB::PacketEnd<64, 16>>()
		.MaxPayload(40)
		.OnReceive<&SnippetReceive>()
		.Clock<&SnippetClock>();
}>;


static_assert(Stack::count == 3);
